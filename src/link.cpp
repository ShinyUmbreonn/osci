#include "link.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <random>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// Lies in memory shared by all copies of osci. Everything in it is written by one of them at a time.
struct Link::Board {
    static constexpr uint64_t Cap = 1u << 19;  // over half a second at 768 kHz
    std::atomic<uint64_t> w;                   // frames ever written
    std::atomic<int64_t> beat;                 // when that was last done
    std::atomic<uint32_t> owner, block;
    std::atomic<int32_t> rate, quiet;
    char title[256];
    Frame ring[Cap];
};
static_assert(std::atomic<uint64_t>::is_always_lock_free && sizeof(Frame) == 12);

static int64_t ticks() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static constexpr int64_t Silent = 400;         // ms; longer than any sound card's block

bool Link::open(bool create) {
    if (b_) return true;
    const char* own = getenv("OSCI_LINK");     // keeps tests to themselves
    std::string name = "osci-link-1" + std::string(own ? own : "");
#ifdef _WIN32
    name = "Local\\" + name;
    HANDLE h = create ? CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, DWORD(sizeof(Board)), name.c_str())
                      : OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
    if (!h) return false;
    void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Board));
    if (!p) { CloseHandle(h); return false; }
    map_ = h;
#else
    name = "/" + name + "-" + std::to_string(getuid());
    const int fd = shm_open(name.c_str(), O_RDWR | (create ? O_CREAT : 0), 0600);
    if (fd < 0) return false;
    struct stat s{};
    bool ok = fstat(fd, &s) == 0 && s.st_uid == getuid();
    if (ok && size_t(s.st_size) < sizeof(Board)) ok = create && ftruncate(fd, sizeof(Board)) == 0;
    void* p = ok ? mmap(nullptr, sizeof(Board), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    close(fd);
    if (p == MAP_FAILED) return false;
#endif
    b_ = static_cast<Board*>(p);
    if (!me_) me_ = std::random_device{}() | 1;
    return true;
}

Link::~Link() {
    if (!b_) return;
#ifdef _WIN32
    UnmapViewOfFile(b_);
    CloseHandle(map_);
#else
    munmap(b_, sizeof(Board));
#endif
}

void Link::announce(const std::string& title, int rate, bool quiet) {
    if (!open(true)) return;
    // Has the memory there before the audio thread needs it.
    for (size_t i = 0; i < Board::Cap; i += 4096 / sizeof(Frame)) { volatile float* f = &b_->ring[i].l; *f = *f; }
    b_->owner = me_;
    b_->rate = rate;
    b_->quiet = quiet;
    size_t n = std::min(title.size(), sizeof b_->title - 1);
    while (n < title.size() && n && (title[n] & 0xC0) == 0x80) n--;  // no half letters
    memcpy(b_->title, title.data(), n);
    b_->title[n] = 0;
}

void Link::send(const Frame* ring, uint64_t cap, uint64_t from, uint32_t n) {
    if (!b_ || !n || b_->owner.load(std::memory_order_relaxed) != me_) return;
    const uint64_t w = b_->w.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < n; i++) b_->ring[(w + i) & (Board::Cap - 1)] = ring[(from + i) & (cap - 1)];
    b_->block.store(n, std::memory_order_relaxed);
    b_->beat.store(ticks(), std::memory_order_relaxed);
    b_->w.store(w + n, std::memory_order_release);
}

bool Link::live() {
    const int64_t now = ticks();
    if (!b_) {
        if (double(now) < next_) return false;
        next_ = double(now) + 500;
        if (!open(false)) return false;
    }
    const int64_t ago = now - b_->beat.load(std::memory_order_relaxed);
    const bool is = b_->owner != me_ && ago >= -Silent && ago < Silent && rate() >= 4000;
    if (is && !was_) tap_ = {}, tap_.r = b_->w;
    return was_ = is;
}

void Link::read(double dt, std::vector<Frame>& out) {
    tap_.read(b_->ring, Board::Cap, b_->w.load(std::memory_order_acquire), std::min<uint32_t>(b_->block, Board::Cap / 4), rate(), dt, out);
}

int Link::rate() const { return b_ ? std::min<int>(b_->rate, 800000) : 0; }
bool Link::quiet() const { return b_ && b_->quiet; }
std::string Link::title() const {
    char t[sizeof b_->title];
    memcpy(t, b_->title, sizeof t);
    t[sizeof t - 1] = 0;
    return t;
}
