#include "draws.h"
#include "platform.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <locale>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#else
#include <cerrno>
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define environ (*_NSGetEnviron())
#else
extern char** environ;
#endif
#endif

namespace fs = std::filesystem;
static fs::path pathOf(const std::string& s) { return std::u8string(s.begin(), s.end()); }

// --- sound

void Draws::start(int rate) {
    rate = std::clamp(rate, 8000, 768000);
    rate_ = rate;
    over_ = Morph::factor(rate);
    beam_.assign(Block * size_t(over_), {});
    morph.start(rate);
    mix_ = 0;
    silent_ = 0;
}

void Draws::work(size_t n, bool offline) {
    const bool want = drawing_.load(std::memory_order_acquire);
    const float step = 1 / (.02f * float(rate_));
    const int quiet = rate_ / 20;
    // Hopping between points hisses a little. In silence nobody should have to hear that.
    for (size_t i = 0; i < n; i++) {
        silent_ = std::max(std::abs(song_[i].l), std::abs(song_[i].r)) > 1e-5f ? 0 : std::min(silent_ + 1, 1 << 30);
        mix_ = std::clamp(mix_ + (want && silent_ < quiet ? step : -step), 0.f, 1.f);
        part_[i] = mix_;
    }
    if (part_[0] == 0 && mix_ == 0 && silent_ > int(n) && (offline || !watched)) return;  // no one to draw for
    morph.run(song_.data(), n, beam_.data(), heard_.data());
    if (offline || !want) return;
    const uint64_t w = w_.load(std::memory_order_relaxed), c = n * uint64_t(over_);
    for (uint64_t i = 0; i < c; i++) ring_[(w + i) & (Cap - 1)] = beam_[i];
    block_.store(uint32_t(c), std::memory_order_relaxed);
    w_.store(w + c, std::memory_order_release);
}

void Draws::read(Tap& tap, double dt, std::vector<Frame>& out) const {
    tap.read(ring_.data(), Cap, w_.load(std::memory_order_acquire), block_, beamRate(), dt, out);
}

// --- what is drawn

void Draws::apply() {
    morph.amount = look_.morph;
    morph.solid = look_.solid;
    morph.spin = spinOf(look_.spin);
    morph.tilt = tiltOf(look_.tilt);
    const auto p = morph.path();
    drawing_.store(look_.on && p && p->size(), std::memory_order_release);
}

void Draws::rebuild() {
    auto p = model_.empty() ? std::make_shared<const Path>(lines_, grid_[0], grid_[1]) : std::make_shared<const Path>(model_, grid_[0], grid_[1]);
    if (ring_.empty()) ring_.resize(Cap);
    if (p->size()) morph.set(std::move(p));
    else morph.set(nullptr);
    apply();
}

Draws::Look Draws::look(int& version, std::string& file, bool& model) {
    std::lock_guard g(lock_);
    version = version_;
    file = file_;
    model = isModel_;
    return look_;
}

bool Draws::set(const Look& l, bool tracing, int version) {
    std::lock_guard g(lock_);
    if (version != version_) return false;
    look_ = l;
    const int* grid = tracing ? kGrids[0] : gridOf(l.copies);  // traced one at a time
    if (grid != grid_) grid_ = grid, rebuild();
    else apply();
    return true;
}

void Draws::trace(const std::string& picture, std::vector<Line> lines) {
    std::lock_guard g(lock_);
    file_ = picture;
    isModel_ = false;
    model_.clear();
    lines_ = std::move(lines);
    rebuild();
}

void Draws::show(const std::string& file, std::vector<Edge> model) {
    std::lock_guard g(lock_);
    file_ = file;
    isModel_ = true;
    lines_.clear();
    model_ = std::move(model);
    rebuild();
}

std::vector<Edge> Draws::edges() {
    std::lock_guard g(lock_);
    if (!model_.empty()) return model_;
    std::vector<Edge> v;
    for (const Line& l : lines_) for (size_t i = 1; i < l.size(); i++) v.push_back({l[i - 1], l[i]});
    return v;
}

// Traced lines go into the project themselves; of models only the file name.
std::string Draws::save() {
    std::lock_guard g(lock_);
    if (file_.empty()) return "";
    std::ostringstream f;
    f.imbue(std::locale::classic());
    f << "draws " << look_.on << ' ' << look_.solid << ' ' << look_.morph << ' ' << look_.spin << ' ' << look_.tilt << ' ' << look_.copies << ' ' << isModel_ << '\n';
    f << file_ << '\n' << lines_.size() << '\n';
    f.precision(5);
    for (const Line& l : lines_) {
        f << l.size();
        for (Dot d : l) f << ' ' << d.x << ' ' << d.y;
        f << '\n';
    }
    return f.str();
}

void Draws::load(const std::string& state) {
    Look l;
    std::string file;
    std::vector<Line> lines;
    std::vector<Edge> model;
    bool is = false;
    if (const size_t at = state.find("\ndraws "); at != std::string::npos) {
        std::istringstream f(state.substr(at + 7));
        f.imbue(std::locale::classic());
        f >> l.on >> l.solid >> l.morph >> l.spin >> l.tilt >> l.copies >> is;
        for (float* v : {&l.morph, &l.spin, &l.tilt, &l.copies}) *v = std::isfinite(*v) ? std::clamp(*v, 0.f, 1.f) : .5f;
        f >> std::ws;
        std::getline(f, file);
        size_t n = 0, m = 0;
        for (f >> n; f && n-- > 0 && f >> m;) {
            Line k;
            for (Dot d; m-- > 0 && f >> d.x >> d.y;) if (std::isfinite(d.x + d.y)) k.push_back(d);
            if (!k.empty()) lines.push_back(std::move(k));
        }
        std::string error;
        if (is) model = loadModel(file, error);
        if (!error.empty()) fprintf(stderr, "osci: %s: %s\n", file.c_str(), error.c_str());
    }
    std::lock_guard g(lock_);
    look_ = l;
    file_ = std::move(file);
    isModel_ = is;
    lines_ = std::move(lines);
    model_ = std::move(model);
    grid_ = gridOf(l.copies);
    version_++;
    rebuild();
}

// --- picking a file

// The system's own file window, from a thread of its own.
static std::string askFile(bool model, const std::string& from, std::string& error) {
#ifdef _WIN32
    (void)error;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t file[4096] = L"";
    const std::wstring dir = pathOf(from).wstring();
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.lpstrFilter = model ? L"3D models\0*.glb;*.obj;*.stl\0" : L"Pictures\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga\0";
    o.lpstrFile = file;
    o.nMaxFile = 4096;
    o.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    o.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    const bool ok = GetOpenFileNameW(&o);
    CoUninitialize();
    const auto s = ok ? fs::path(file).u8string() : std::u8string();
    return {s.begin(), s.end()};
#else
    std::vector<std::vector<std::string>> ways;
#ifdef __APPLE__
    (void)from;
    ways.push_back({"osascript", "-e", std::string("POSIX path of (choose file with prompt \"") + (model ? "a 3D model: glb, obj or stl" : "a picture") + "\")"});
#else
    const std::string kind = model ? "3D models" : "Pictures", which = model ? "*.glb *.obj *.stl *.GLB *.OBJ *.STL" : "*.png *.jpg *.jpeg *.bmp *.gif *.tga *.PNG *.JPG *.JPEG *.BMP *.GIF *.TGA";
    ways.push_back({"zenity", "--file-selection", "--title=osci", "--filename=" + from + "/", "--file-filter=" + kind + " | " + which});
    ways.push_back({"kdialog", "--getopenfilename", from, kind + " (" + which + ")"});
    const char* desk = getenv("XDG_CURRENT_DESKTOP");
    if (desk && std::string(desk).find("KDE") != std::string::npos) std::swap(ways[0], ways[1]);
#endif
    for (auto& way : ways) {
        int out[2];
        if (pipe(out)) break;
        for (int fd : out) fcntl(fd, F_SETFD, FD_CLOEXEC);
        std::vector<char*> argv;
        for (auto& a : way) argv.push_back(a.data());
        argv.push_back(nullptr);
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_adddup2(&fa, out[1], 1);
        pid_t pid = -1;
        const int rc = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&fa);
        close(out[1]);
        std::string got;
        if (!rc) {
            char buf[1024];
            for (ssize_t n; (n = ::read(out[0], buf, sizeof buf)) != 0;) {
                if (n > 0) got.append(buf, size_t(n));
                else if (errno != EINTR) break;
            }
        }
        close(out[0]);
        if (rc) continue;
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        if (WIFEXITED(status) && WEXITSTATUS(status) == 127) continue;  // not installed
        while (!got.empty() && got.back() == '\n') got.pop_back();
        return got;
    }
    error = "picking files needs zenity or kdialog";
    return "";
#endif
}

// The file window may outlive the editor, and even the plug-in: stay loaded.
static void stay() {
#ifdef _WIN32
    HMODULE m;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&stay), &m);
#else
    Dl_info i;
    if (dladdr(reinterpret_cast<void*>(&stay), &i) && i.dli_fname) dlopen(i.dli_fname, RTLD_LAZY | RTLD_NODELETE);
#endif
}

void DrawsView::pick(bool model) {
    if (pick_) return scope_.say("a file window is open already");
    pick_ = std::make_shared<Pick>();
    stay();
    const auto dir = file_.empty() ? homeDir().u8string() : pathOf(file_).parent_path().u8string();
    std::thread([p = pick_, model, from = std::string(dir.begin(), dir.end())] {
        std::string error, file = askFile(model, from, error);
        std::lock_guard g(p->lock);
        p->file = std::move(file);
        p->error = std::move(error);
        p->done = true;
    }).detach();
}

void DrawsView::open(const std::string& file) {
    std::string e = file.substr(std::min(file.size(), file.find_last_of('.'))), error;
    for (char& c : e) c = char(tolower(static_cast<unsigned char>(c)));
    if (e == ".obj" || e == ".stl" || e == ".glb") {
        auto model = loadModel(file, error);
        if (model.empty()) return scope_.say(error.empty() ? "nothing in that model" : error);
        draws_.show(file, std::move(model));
        model_ = true;
        tracer_.on = false;
        if (look_.spin == .5f) look_.spin = .6f;
        if (look_.tilt == .5f) look_.tilt = .6f;
    } else {
        if (!tracer_.load(file, error)) return scope_.say(error);
        model_ = false;
        look_.spin = look_.tilt = .5f;
        tracer_.on = tracer_.empty();
        if (tracer_.on) scope_.st.panel = true, scope_.panel.show(1);
        else scope_.say("drawing " + tracer_.name());
        tracer_.changed();
        picture_ = file;
        draws_.trace(file, tracer_.lines());
    }
    file_ = file;
    look_.on = onWas_ = true;
    scope_.st.source = scope_.liveSource;
    scope_.panel.invalidate();
}

// --- the page

void DrawsView::controls() {
    Panel& p = scope_.panel;
    p.section("A SONG THAT DRAWS");
    p.button("PICTURE", [this] { pick(false); });
    p.button("3D MODEL", [this] { pick(true); });
    p.endRow();
    p.toggle("TRACE", &tracer_.on);
    p.toggle("ON", &look_.on);
    p.toggle("SOLID", &look_.solid);
    p.endRow();
    p.knob("MORPH", &look_.morph, .3f, [this] { return look_.morph <= 0 ? std::string("PICTURE") : look_.morph >= 1 ? std::string("SONG") : fmt("%.0f %%", look_.morph * 100); });
    p.knob("SPIN", &look_.spin, .5f, [this] { return spinOf(look_.spin) == 0 ? std::string("STILL") : fmt("%+.2f/s", spinOf(look_.spin)); }, true);
    p.knob("TILT", &look_.tilt, .5f, [this] { return fmt("%+.0f°", tiltOf(look_.tilt) * 57.29578); }, true);
    p.knob("COPIES", &look_.copies, 0, [this] { const int* g = gridOf(look_.copies); return g[0] * g[1] == 1 ? std::string("ONE") : std::to_string(g[0]) + " x " + std::to_string(g[1]); });
    p.section("TRACING");
    p.select("TOOL", &tracer_.tool, {"LINES", "CURVES"}, [this] {
        return std::string(!tracer_.loaded() ? "open a picture first" : tracer_.drawing() ? "right click ends it" : "click to add points, drag to move them");
    });
    p.select("PICTURE", &see_, {"FAINT", "HALF", "CLEAR", "HIDDEN"});
    p.button("UNDO", [this] { tracer_.undo(); });
    p.button("CLEAR", [this] { tracer_.clear(); });
    p.endRow();
}

void DrawsView::frame(bool live) {
    Settings& st = scope_.st;
    live_ = live;
    if (pick_) {
        std::unique_lock g(pick_->lock);
        if (pick_->done) {
            const std::string file = pick_->file, error = pick_->error;
            g.unlock();
            pick_.reset();
            if (!error.empty()) scope_.say(error);
            else if (!file.empty()) open(file);
        }
    }
    int version = version_;
    std::string file;
    bool model = false;
    const Draws::Look l = draws_.look(version, file, model);
    if (version != version_) {            // first of all, or a project was opened
        version_ = version;
        look_ = l;
        onWas_ = l.on;
        file_ = file;
        model_ = model;
        tracer_ = Tracer();
        traceWas_ = false;
        picture_ = model ? "" : file;
        std::string error;                // the lines are there without the picture, too
        if (!picture_.empty()) tracer_.load(picture_, error);
        else if (model && draws_.empty()) scope_.say("can't find that 3d model any more");
        tracer_.changed();                // what the project had stays
        scope_.panel.invalidate();
    }
    if (look_.on && !onWas_ && draws_.empty() && !tracer_.loaded()) look_.on = false, scope_.say("pick a picture or 3d model first"), scope_.panel.invalidate();
    onWas_ = look_.on;
    tracer_.opacity = std::array{.4f, .7f, 1.f, 0.f}[size_t(see_)];
    if (tracer_.on && !traceWas_ && !tracer_.loaded()) tracer_.on = false, pick(false);
    if (tracer_.on && !traceWas_ && model_) model_ = false, look_.spin = look_.tilt = .5f, draws_.trace(file_ = picture_, tracer_.lines());
    if (tracer_.on && st.panel && scope_.panel.shown() != 1) tracer_.on = false;  // the page was left
    if (!tracer_.on) tracer_.finish();
    if (tracer_.on != traceWas_ || tracer_.drawing() != drawWas_) scope_.panel.invalidate();
    traceWas_ = tracer_.on;
    drawWas_ = tracer_.drawing();
    if (tracer_.changed() && !model_) draws_.trace(picture_, tracer_.lines());
    draws_.set(look_, tracer_.on, version_);
    // While tracing the beam runs right under the traced lines.
    float want = 1;
    if (tracer_.on && drawing()) want = scope_.divs(tracer_.unit()) / st.divPerFS() / Morph::Scale;
    st.zoom = std::isfinite(want) ? std::clamp(want, .05f, 50.f) : 1;
    pose();
}

void DrawsView::pose() {
    const bool on = scope_.hold && drawing();
    if (on && !stillWas_) angle_ = draws_.morph.turned(), posed_ = {};
    stillWas_ = on;
    if (posing_.valid() && posing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto s = posing_.get();
        if (on) scope_.still(std::move(s), rate());
    }
    if (!on || posing_.valid()) return;
    const Pose now{draws_.morph.path().get(), draws_.morph.tilt, draws_.morph.solid};
    if (now == posed_) return;
    posed_ = now;
    auto m = std::make_shared<Morph>();
    m->like(draws_.morph);
    posing_ = std::async(std::launch::async, [m, edges = draws_.edges(), rate = draws_.rate(), a = angle_] { return stillOf(*m, edges, rate, a); });
}

bool DrawsView::mouse(const WinEvent& e) {
    if (e.kind == WinEvent::Up) tracer_.release();
    if (!tracer_.on || !scope_.overTube(e.x)) return false;
    if (e.kind == WinEvent::Right) tracer_.finish();
    else if (e.kind == WinEvent::Down) { if (!scope_.panel.close()) tracer_.press(e.x, e.y, e.twice ? 2 : 1); }
    else if (e.kind == WinEvent::Move && (!scope_.panel.picking() || tracer_.holding())) tracer_.move(e.x, e.y);
    else return false;
    return true;
}

void DrawsView::draw() {
    if (!tracer_.on) return;
    const auto a = scope_.tube();
    tracer_.draw(scope_.panel, 0, scope_.ph, a.x, a.y, a.w, a.h);
}
