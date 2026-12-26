#include "platform.h"
#include "gl.h"
#include <cstdlib>
#include <stdexcept>

namespace fs = std::filesystem;

static fs::path env(const char* name) {
    const char* v = getenv(name);
    return v && *v ? fs::path(v) : fs::path();
}

#ifdef _WIN32
#define X(T, N) PFNGL##T##PROC gl##N;
OSCI_GL(X)
#undef X
void loadGl() {
#define X(T, N) \
    gl##N = reinterpret_cast<PFNGL##T##PROC>(reinterpret_cast<void*>(wglGetProcAddress("gl" #N))); \
    if (!gl##N) throw std::runtime_error("needs OpenGL 4.1 (missing gl" #N ")");
    OSCI_GL(X)
#undef X
}

fs::path homeDir() { auto h = env("USERPROFILE"); return h.empty() ? fs::path(".") : h; }
fs::path configDir() { auto a = env("APPDATA"); return (a.empty() ? homeDir() : a) / "osci"; }
fs::path videoDir() { return homeDir() / "Videos"; }

FileLock::FileLock(const fs::path& dir, bool wait) {
    const std::wstring name = (dir / "lock").wstring();
    for (int i = 0; i < (wait ? 200 : 1); i++) {  // a file nobody else may open meanwhile
        HANDLE h = CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h != INVALID_HANDLE_VALUE) { h_ = intptr_t(h); return; }
        if (wait) Sleep(5);
    }
}
FileLock::~FileLock() { if (ok()) CloseHandle(HANDLE(h_)); }

static std::wstring wide(const std::string& s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_ACP, 0, s.c_str(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), int(s.size()), w.data(), int(w.size()));
    return w;
}
bool Child::start(const std::vector<std::string>& args, bool feed) {
    std::wstring line;  // none of our arguments contain quotes or end in a backslash
    for (auto& a : args) line += L'"' + wide(a) + L"\" ";
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE r = nullptr, w = nullptr;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (feed) {
        if (!CreatePipe(&r, &w, &sa, 1 << 20)) { CloseHandle(nul); return false; }
        SetHandleInformation(w, HANDLE_FLAG_INHERIT, 0);
    }
    // Hand over exactly these handles, not everything a host happens to have open.
    HANDLE give[2] = {nul, r};
    SIZE_T n = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &n);
    std::vector<char> mem(n);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = feed ? r : nul;
    si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = nul;
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(mem.data());
    PROCESS_INFORMATION pi{};
    bool ok = InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &n);
    if (ok) {
        ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give,
                                       (feed ? 2 : 1) * sizeof(HANDLE), nullptr, nullptr) &&
             CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                            nullptr, nullptr, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(nul);
    if (r) CloseHandle(r);
    if (!ok) { if (w) CloseHandle(w); return false; }
    CloseHandle(pi.hThread);
    process_ = intptr_t(pi.hProcess);
    in_ = feed ? intptr_t(w) : -1;
    return true;
}
bool Child::write(const void* data, size_t bytes) {
    auto* p = static_cast<const char*>(data);
    while (bytes) {
        DWORD n = 0;
        if (!WriteFile(HANDLE(in_), p, DWORD(std::min<size_t>(bytes, 1 << 20)), &n, nullptr) || !n) return false;
        p += n;
        bytes -= n;
    }
    return true;
}
void Child::endInput() { if (in_ != -1) CloseHandle(HANDLE(in_)); in_ = -1; }
bool Child::wait() {
    if (process_ == -1) return false;
    DWORD code = 1;
    WaitForSingleObject(HANDLE(process_), INFINITE);
    GetExitCodeProcess(HANDLE(process_), &code);
    CloseHandle(HANDLE(process_));
    process_ = -1;
    return code == 0;
}
std::string ffmpegPath() { return "ffmpeg"; }

#else  // ---------------------------------------------------------------- Linux, macOS
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define environ (*_NSGetEnviron())
#else
extern char** environ;
#endif

fs::path homeDir() { auto h = env("HOME"); return h.empty() ? fs::path(".") : h; }
fs::path configDir() { auto x = env("XDG_CONFIG_HOME"); return (x.empty() ? homeDir() / ".config" : x) / "osci"; }
fs::path videoDir() {
#ifdef __APPLE__
    return homeDir() / "Movies";
#else
    return homeDir() / "Videos";
#endif
}

FileLock::FileLock(const fs::path& dir, bool wait) {
    int fd = open(dir.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    if (flock(fd, wait ? LOCK_EX : LOCK_EX | LOCK_NB)) close(fd);
    else h_ = fd;
}
FileLock::~FileLock() { if (ok()) close(int(h_)); }

bool Child::start(const std::vector<std::string>& args, bool feed) {
    int sv[2] = {-1, -1};
    if (feed) {  // a socket, because writing to a broken pipe would kill a host
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return false;
        for (int fd : sv) fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(sv[1], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    }
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (feed) posix_spawn_file_actions_adddup2(&fa, sv[0], 0);
    else posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    pid_t pid = -1;
    int rc = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (feed) close(sv[0]);
    if (rc) { if (feed) close(sv[1]); return false; }
    process_ = pid;
    in_ = sv[1];
    return true;
}
bool Child::write(const void* data, size_t bytes) {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    auto* p = static_cast<const char*>(data);
    while (bytes) {
        ssize_t n = send(int(in_), p, bytes, flags);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        bytes -= size_t(n);
    }
    return true;
}
void Child::endInput() { if (in_ != -1) close(int(in_)); in_ = -1; }
bool Child::wait() {
    if (process_ == -1) return false;
    int st = 0;
    const pid_t pid = pid_t(process_);
    process_ = -1;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return false;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}
std::string ffmpegPath() {
#ifdef __APPLE__  // programs started from the Finder don't see Homebrew's folders
    for (const char* p : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"}) if (access(p, X_OK) == 0) return p;
#endif
    return "ffmpeg";
}
#endif
