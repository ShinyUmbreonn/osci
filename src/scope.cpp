#include "scope.h"
#include "font.h"
#include "platform.h"
#include <algorithm>
#include <cairo.h>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>

namespace fs = std::filesystem;

double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string configFile() {
    return (configDir() / "settings").string();
}

std::string fmt(const char* f, double v) {
    char b[64];
    snprintf(b, sizeof b, f, v);
    return b;
}
static std::string timeText(double s) { return s < 1 ? fmt("%.0f ms", s * 1e3) : fmt("%.1f s", s); }

bool writePng(const std::string& path, int w, int h, unsigned fbo) {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    int stride = cairo_image_surface_get_stride(s);
    std::vector<unsigned char> px(size_t(stride) * size_t(h));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < h; y++)
        memcpy(cairo_image_surface_get_data(s) + (h - 1 - y) * stride, &px[size_t(y * stride)], size_t(stride));
    cairo_surface_mark_dirty(s);
    bool ok = cairo_surface_write_to_png(s, path.c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(s);
    return ok;
}

static ConfigSync::Values valuesOf(Settings& s) {
    ConfigSync::Values v;
    s.each([&](const char* n, auto& x) {
        std::ostringstream o;
        o.imbue(std::locale::classic());
        o << float(x);
        v[n] = o.str();
    });
    return v;
}
static bool isLook(const std::string& k) { return k != "source" && k != "pattern" && k != "panel" && k != "sync" && k != "volume"; }
static ConfigSync::Values readValues() {
    ConfigSync::Values v;
    std::ifstream f(configFile());
    std::string k, x;
    while (f >> k >> x) v[k] = x;
    return v;
}
static long long fileStamp() {
    std::error_code ec;
    auto t = fs::last_write_time(configFile(), ec);
    return ec ? 0 : (long long)t.time_since_epoch().count();
}

bool ConfigSync::pull(Settings& st, const Values& file) {
    Values now = valuesOf(st);
    bool changed = false;
    for (auto& [k, v] : file) {
        auto it = now.find(k);
        if (it == now.end() || !isLook(k)) continue;
        auto b = base_.find(k);
        if ((b == base_.end() || b->second != v) && it->second != v) it->second = v, changed = true;
        base_[k] = v;
    }
    if (!changed) return false;
    std::stringstream t;
    for (auto& [k, v] : now) if (isLook(k)) t << k << ' ' << v << '\n';
    t.imbue(std::locale::classic());
    st.read(t);
    return true;
}

void ConfigSync::adopt(Settings& st) {
    base_.clear();
    stamp_ = fileStamp();
    pull(st, readValues());
}

bool ConfigSync::poll(Settings& st) {
    double t = seconds();
    if (t < next_) return false;
    next_ = t + .1;
    bool changed = false;
    if (long long s = fileStamp(); s && s != stamp_) stamp_ = s, changed = pull(st, readValues());
    save(st, false);
    return changed;
}

void ConfigSync::save(Settings& st, bool all) {
    Values now = valuesOf(st);
    bool dirty = all;
    for (auto& [k, v] : now) if (isLook(k)) if (auto b = base_.find(k); b == base_.end() || b->second != v) dirty = true;
    if (!dirty) return;
    const std::string path = configFile(), dir = fs::path(path).parent_path().string();
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (FileLock lock(dir, all); lock.ok()) {  // busy: the next poll tries again
        Values file = readValues();
        for (auto& [k, v] : now) {
            bool mine = isLook(k) ? !base_.count(k) || base_[k] != v || !file.count(k) : k != "sync" && (all || !file.count(k));
            if (mine) file[k] = v;
        }
        const std::string tmp = path + ".new";
        std::ofstream f(tmp);
        for (auto& [k, v] : file) f << k << ' ' << v << '\n';
        f.close();
        if (f) fs::rename(tmp, path, ec);
        if (f && !ec) {
            pull(st, file);  // someone else's changes since the last poll
            for (auto& [k, v] : file) if (isLook(k)) base_[k] = v;
            stamp_ = fileStamp();
        }
    }
}

void Scope::init() {
    loadGl();
    crt.init();
    panel.init();
}

void Scope::say(std::string m) { message_ = std::move(m); messageUntil_ = seconds() + 4; }
const std::string* Scope::message() {
    static const std::string typing = keys ? "type, drag, scroll to size. enter: done" : "type it in the app. drag, scroll to size";
    if (caption.typing) return &typing;
    if (!message_.empty() && seconds() < messageUntil_) return &message_;
    if (!rec_.active()) return nullptr;
    char b[32];
    snprintf(b, sizeof b, "REC  %d:%02d", int(rec_.time()) / 60, int(rec_.time()) % 60);
    recText_ = panel.cased(b);
    return &recText_;
}

void Scope::writeStrokes(std::ostream& f) const {
    f << "strokes " << strokes.size() << '\n';
    for (auto& k : strokes) {
        f << "points " << k.size() << '\n';
        for (auto& p : k) f << p.l << ' ' << p.r << '\n';
    }
}

std::vector<std::vector<Frame>> Scope::readStrokes(const std::string& text) {
    std::vector<std::vector<Frame>> out;
    size_t at = text.rfind("strokes ", 0) == 0 ? 0 : text.find("\nstrokes ");
    if (at == std::string::npos) return out;
    std::istringstream d(text.substr(at));
    d.imbue(std::locale::classic());
    std::string word;
    size_t n = 0, m = 0;
    d >> word >> n;
    while (n-- > 0 && d >> word >> m) {
        std::vector<Frame> k;
        float l, r;
        while (m-- > 0 && d >> l >> r) if (std::isfinite(l) && std::isfinite(r)) k.push_back({l, r});
        if (!k.empty()) out.push_back(std::move(k));
    }
    return out;
}

static fs::path drawingDir() {
    return homeDir() / "Music" / "osci";
}

// File names in UTF-8, on Windows too.
static fs::path drawingPath(const std::string& name) { return drawingDir() / fs::path(std::u8string(name.begin(), name.end()) + u8".wav"); }
static std::string nameOf(const fs::path& p) { auto s = p.stem().u8string(); return std::string(s.begin(), s.end()); }

// What every system takes as a file name.
static std::string fileName(std::string s) {
    std::erase_if(s, [](char c) { return (static_cast<unsigned char>(c) < 0x20) || strchr("/\\:*?\"<>|", c); });
    if (s.size() > 120) {
        size_t n = 120;
        while (n && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) n--;
        s.resize(n);
    }
    const size_t a = s.find_first_not_of(" ."), b = s.find_last_not_of(" .");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// The name itself, or with a number if it is taken: saving never replaces a drawing.
static std::string freeName(std::string base) {
    std::error_code ec;
    if (!base.empty() && !fs::exists(drawingPath(base), ec)) return base;
    int n = 2;
    if (base.empty()) base = "drawing", n = 1;
    else if (size_t at = base.find_last_not_of("0123456789"); at != std::string::npos && at > 0 && at + 1 < base.size() && base[at] == ' ') base.resize(at);
    while (fs::exists(drawingPath(base + " " + std::to_string(n)), ec)) n++;
    return base + " " + std::to_string(n);
}

void Scope::saveDrawing() {
    if (strokes.empty()) return say("nothing drawn yet");
    if (!panel.keyboard) return saveDrawing("");
    panel.ask(freeName(drawingName_), [this](const std::string& name) { saveDrawing(name); });
}

// Two seconds of the figure as 192 kHz stereo, which loops without a seam. The strokes
// travel in a chunk of their own, which other programs skip.
void Scope::saveDrawing(const std::string& wanted) {
    if (strokes.empty()) return say("nothing drawn yet");
    std::error_code ec;
    fs::create_directories(drawingDir(), ec);
    const std::string name = freeName(fileName(wanted));

    std::ostringstream t;
    t.imbue(std::locale::classic());
    writeStrokes(t);
    std::string text = t.str();
    if (text.size() & 1) text += '\n';
    std::vector<Frame> loop = gen.loop();
    float peak = .8f;
    for (auto& f : loop) peak = std::max({peak, std::abs(f.l), std::abs(f.r)});
    std::vector<float> data;
    for (int i = 0; i < 120; i++) for (auto& f : loop) data.push_back(f.l * .8f / peak), data.push_back(f.r * .8f / peak);

    std::ofstream f(drawingPath(name), std::ios::binary);
    auto u32 = [&](size_t v) { uint32_t x = uint32_t(v); f.write(reinterpret_cast<char*>(&x), 4); };
    auto u16 = [&](unsigned v) { uint16_t x = uint16_t(v); f.write(reinterpret_cast<char*>(&x), 2); };
    const size_t bytes = data.size() * 4;
    f.write("RIFF", 4); u32(4 + 24 + 8 + text.size() + 8 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(3); u16(2); u32(Generator::Rate); u32(Generator::Rate * 8); u16(8); u16(32);
    f.write("osci", 4); u32(text.size()); f.write(text.data(), std::streamsize(text.size()));
    f.write("data", 4); u32(bytes); f.write(reinterpret_cast<char*>(data.data()), std::streamsize(bytes));
    f.close();
    if (f) drawingName_ = name;
    say(f ? "saved " + name : "couldn't save the drawing");
}

static std::string strokeChunk(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    char id[4];
    uint32_t n = 0;
    f.seekg(12);
    for (int i = 0; i < 16 && f.read(id, 4) && f.read(reinterpret_cast<char*>(&n), 4); i++) {
        if (!memcmp(id, "osci", 4) && n < (64u << 20)) {
            std::string s(n, 0);
            f.read(s.data(), n);
            s.resize(size_t(f.gcount()));
            return s;
        }
        f.seekg(std::streamoff(n) + (n & 1), std::ios::cur);
    }
    return {};
}

std::vector<std::string> Scope::savedDrawings() {
    std::vector<std::pair<fs::file_time_type, std::string>> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(drawingDir(), ec))
        if (e.path().extension() == ".wav" && !strokeChunk(e.path()).empty()) v.push_back({e.last_write_time(ec), nameOf(e.path())});
    std::sort(v.rbegin(), v.rend());
    std::vector<std::string> names;
    for (auto& [t, n] : v) names.push_back(n);
    return names;
}

void Scope::replace(std::vector<std::vector<Frame>> s) {
    if (!strokes.empty()) before_ = std::move(strokes), canRestore_ = true;
    strokes = std::move(s);
    drawing_ = false;
    gen.setDrawing(strokes);
}

bool Scope::loadDrawing(const std::string& name) {
    auto s = readStrokes(strokeChunk(drawingPath(name)));
    if (s.empty()) return say("can't read " + name), false;
    replace(std::move(s));
    startDraw();
    drawingName_ = name;
    say("loaded " + name);
    return true;
}

void Scope::stopRecording() {
    recording = false;
    rec_.stop();
}

void Scope::record(const std::vector<Frame>& in, int rate) {
    std::string text;
    if (rec_.result(text)) say(text);
    if (recording != rec_.active()) {
        if (!recording) return rec_.stop();
        if (!rec_.start(rate, text)) { recording = false; say(text); panel.invalidate(); return; }
    }
    if (!recording) return;
    if (rate != rec_.rate()) {  // one file, one sample rate
        stopRecording();
        panel.invalidate();
        return;
    }
    // Patterns are near full scale and harsh: as quiet as on the speakers.
    const float level = st.source == testSource || quiet ? .1f : 1.f;
    if (!rec_.push(in, level, [&](int fbo) { crt.draw(fbo, 0, 0, Recorder::W, Recorder::H, st.crt(), false); })) {
        stopRecording();
        panel.invalidate();
    }
}

void Scope::photo() {
    if (crt.exposing()) return;
    fs::path dir = homeDir() / "Pictures" / "osci";
    std::error_code ec;
    fs::create_directories(dir, ec);
    char name[64];
    time_t t = time(nullptr);
    strftime(name, sizeof name, "osci-%Y%m%d-%H%M%S.png", localtime(&t));
    photoPath_ = (dir / name).string();
    crt.startExposure(.125f);
}

void Scope::undo() {
    drawing_ = false;
    if (canRestore_) strokes = std::move(before_), canRestore_ = false;
    else if (!strokes.empty()) strokes.pop_back();
    gen.setDrawing(strokes);
}
void Scope::clearDrawing() {
    replace({});
    drawingName_.clear();
}

void Scope::fit() {
    if (peak_ < .003f) return;
    st.gain = std::clamp(.5f + std::log10(3.8f / peak_ / 4) / 2.4f, 0.f, 1.f);
    st.posX = st.posY = .5f;
}

void Scope::addControls(std::function<void()> openFile, std::function<void()> more, int next) {
    panel.button("DRAW", [this] { startDraw(); });
    panel.button("UNDO", [this] { undo(); });
    panel.button("CLEAR", [this] { clearDrawing(); });
    panel.toggle("JOINS", &st.joins);
    panel.endRow();
    panel.button("SAVE", [this] { saveDrawing(); });
    panel.menu("LOAD", savedDrawings, [this](const std::string& n) { loadDrawing(n); });
    panel.endRow();
    panel.select("AXES", &st.mode, {"X=L  Y=R", "X=SIDE  Y=MID", "WAVE  L / R", "WAVE  L+R"});
    panel.toggle("AC", &st.ac);
    panel.toggle("X INV", &st.invX);
    panel.toggle("Y INV", &st.invY);
    panel.toggle("SWAP", &st.swap);
    panel.toggle("HOLD", &hold);
    panel.toggle("3D", &st.d3);
    panel.endRow();
    panel.knob("GAIN", &st.gain, .5f, [this] { return fmt("%.2g FS/div", 1 / st.divPerFS()); });
    panel.knob("X POS", &st.posX, .5f, [this] { return fmt("%+.1f div", (st.posX - .5) * 10); }, true);
    panel.alt("DEPTH", &st.depth, .5f, [this] { return fmt("%.0f %%", st.depth * 100); }, [this] { return st.solid(); });
    panel.alt("TIME", &st.timeDiv, 5 / 11.f, [this] {
        float s = st.secPerDiv();
        return s < .99e-3f ? fmt("%.0f µs/div", s * 1e6) : fmt("%.0f ms/div", s * 1e3);
    }, [this] { return st.timeMode(); });
    panel.knob("Y POS", &st.posY, .5f, [this] { return fmt("%+.1f div", (st.posY - .5) * 8); }, true);
    panel.alt("SPIN", &st.spin, .5f, [this] { return std::abs(st.spin - .5f) < .02f ? std::string("STILL") : fmt("%+.0f %%", (st.spin - .5) * 200); },
              [this] { return st.solid(); }, true);
    panel.knob("BANDWIDTH", &st.bw, 1, [this] {
        return st.bw >= .995f ? std::string("FULL") : fmt(st.bandwidth() < 1e4f ? "%.1f kHz" : "%.0f kHz", st.bandwidth() / 1e3);
    });
    panel.section("BEAM");
    panel.knob("INTENSITY", &st.intensity, .5f, [this] { return fmt("%.0f %%", st.intensity * 100); });
    panel.knob("BRIGHT", &st.bright, .5f, [this] { return fmt("x%.2g", st.brightness()); });
    panel.knob("FOCUS", &st.focus, .5f, [this] { return fmt("%+.0f", (st.focus - .5) * 200); }, true);
    panel.knob("ASTIG", &st.astig, .5f, [this] { return fmt("%+.0f", (st.astig - .5) * 200); }, true);
    panel.knob("TRACE ROT", &st.rot, .5f, [this] { return fmt("%+.1f°", (st.rot - .5) * 10); }, true);
    panel.section("DEFLECTION");
    panel.select("TUBE", &st.tube, {kTubeNames[0], kTubeNames[1], kTubeNames[2]}, [this] {
        static const char* n[] = {"two plate pairs, uncorrected", "US 2,834,902   astigmatism corrected",
                                  "US 2,179,097   coincident X and Y"};
        return std::string(n[st.tube]);
    });
    panel.select("DRIVE", &st.drive, {"PUSH-PULL", "SINGLE-ENDED"});
    panel.section("SCREEN");
    {
        std::vector<std::string> names;
        for (int i = 0; i < kPhosphorCount; i++) names.push_back(kPhosphors[i].name);
        panel.select("PHOSPHOR", &st.phosphor, names, [this] { return std::string(kPhosphors[st.phosphor].note); });
    }
    panel.select("FILTER", &st.filter, std::vector<std::string>(kFilterNames, kFilterNames + 5));
    panel.knob("PERSIST", &st.persist, 0, [this] { return st.store ? std::string("STORE") : st.persistence() > 0 ? timeText(st.persistence()) : std::string("NATURAL"); });
    panel.knob("BEND", &st.bend, 0, [this] { return st.bend > 0 ? fmt("%.0f %%", st.bend * 100) : std::string("FLAT"); });
    panel.knob("HALO", &st.halo, .4f, [this] { return fmt("%.0f %%", st.halo * 100); });
    panel.knob("SCALE", &st.scale, .35f, [this] { return fmt("%.0f %%", st.scale * 100); });
    panel.knob("ROOM", &st.room, .25f, [this] { return fmt("%.0f %%", st.room * 100); });
    panel.endRow();
    panel.toggle("STORE", &st.store);
    panel.toggle("BURN", &st.burn);
    panel.button("NEW TUBE", [this] { crt.newTube(); });
    panel.button("ERASE", [this] { crt.erase(); });
    panel.toggle("TEXT", &caption.typing);
    panel.endRow();
    if (openFile) panel.button("OPEN FILE", openFile);
    panel.button("FIT", [this] { fit(); });
    panel.button("5103N", [this] { st.tek5103N(); });
    panel.button("PHOTO", [this] { photo(); });
    panel.toggle("REC", &recording);
    panel.endRow();

    panel.page(1);
    if (heading) heading(1);
    panel.section("THEME", next, 0);
    panel.select("COLORS", &st.ui.mode, {"STOCK", "AUTO", "CUSTOM"}, [this] {
        static const char* n[] = {"slate and amber", "follows the beam and the filter", "click a color to change it"};
        return std::string(n[st.ui.mode]);
    });
    auto color = [this](const char* label, int which) {
        panel.color(label, [this, which](float* v) { std::copy_n(which ? shown_.accent : shown_.back, 3, v); },
                    [this, which](const float* v) {
                        if (st.ui.mode != Theme::Custom) shown_.mode = Theme::Custom, shown_.letters = st.ui.letters, std::copy_n(st.ui.font, 2, shown_.font), shown_.style = st.ui.style, st.ui = shown_;
                        std::copy_n(v, 3, which ? st.ui.accent : st.ui.back);
                        paintTheme();
                    });
    };
    color("BACKGROUND", 0);
    color("HIGHLIGHTS", 1);
    panel.section("LABELS");
    panel.choose("FONT", fontNames, [this] { return themeFont(); }, [this](const std::string& n) { Theme::hash(n, st.ui.font); });
    panel.select("STYLE", &st.ui.style, {"DEFAULT", "REGULAR", "BOLD", "ITALIC", "BOLD ITALIC"});
    panel.select("LETTERS", &st.ui.letters, {"Title Case", "Sentence case", "SCREAMING", "its just an oscilloscope"});
    panel.letters = &st.ui.letters;
    if (more) more();

    panel.page(2);  // on view while the text behind the beam is being edited
    if (heading) heading(2);
    panel.section("TEXT", -1, 0);
    Caption::Look& look = caption.look;
    panel.choose("FONT", fontNames, [&look] { return look.font.empty() ? std::string(kDefaultFont) : look.font; }, [&look](const std::string& n) { look.font = n == kDefaultFont ? "" : n; });
    panel.select("STYLE", &look.style, {"BOLD", "REGULAR", "BOLD ITALIC", "ITALIC"});
    panel.color("COLOR", [&look](float* v) { std::copy_n(look.color, 3, v); }, [&look](const float* v) { std::copy_n(v, 3, look.color); });
    panel.select("GLOW", &look.glow, {"OFF", "BEAM COLOR", "OWN COLOR"});
    panel.knob("BRIGHT", &look.bright, .5f, [&look] { return fmt("%.0f %%", look.bright * 100); });
    panel.knob("SIZE", &look.size, .5777f, [&look] { return fmt("x%.2g", Caption::scaleOf(look.size)); });
    panel.knob("TILT", &look.tilt, .5f, [&look] { return fmt("%+.0f°", (look.tilt - .5) * 180); }, true);
    panel.endRow();
    panel.toggle("OUTLINE", &look.outline);
    panel.button("CENTER", [this] { caption.center(); });
    panel.button("CLEAR", [this] { caption.set(""); });
    panel.button("RESET", [this] { caption.look = {}; caption.center(); });
    panel.endRow();
    panel.page(0);
}

const std::string& Scope::themeFont() {
    if (!std::equal(fontIs_, fontIs_ + 2, st.ui.font)) {
        std::copy_n(st.ui.font, 2, fontIs_);
        fontName_ = kDefaultFont;
        for (auto& n : fontNames()) {
            int h[2];
            Theme::hash(n, h);
            if (std::equal(h, h + 2, fontIs_)) { fontName_ = n; break; }
        }
    }
    return fontName_;
}

void Scope::paintTheme() {
    panel.setFont(themeFont(), st.ui.style);
    double back[3] = {.118, .137, .157}, accent[3] = {.95, .80, .48};
    if (st.ui.mode == Theme::Custom) {
        rgbOf(st.ui.back, back);
        rgbOf(st.ui.accent, accent);
        shown_ = st.ui;  // as it is: greys have no hue to work back from
        return panel.colors(back, accent);
    }
    if (st.ui.mode == Theme::Auto) {  // the filter, dark, and the beam as seen through it
        float beam[3];
        beamColor(st.phosphor, beam);
        const float* f = kFilterColors[st.filter];
        float top = 1e-6f;
        for (int i = 0; i < 3; i++) top = std::max(top, beam[i] * f[i]);
        for (int i = 0; i < 3; i++) {
            back[i] = st.filter ? .2 * std::pow(f[i], 1 / 2.2) : 0;
            accent[i] = std::pow(std::max(0.f, beam[i] * f[i] / top), 1 / 2.2);
        }
    }
    hsvOf(back, shown_.back);
    hsvOf(accent, shown_.accent);
    st.ui.mode == Theme::Stock ? panel.colors(nullptr, nullptr) : panel.colors(back, accent);
}

void Scope::layout(int w, int h) {
    if (caption.typing != textWas_) panel.show(caption.typing ? 2 : 0);
    else if (caption.typing && panel.shown() != 2) caption.typing = false;  // left by the arrow
    textWas_ = caption.typing;
    pw = w; ph = h;
    panelW = 0;
    if (st.panel) {
        panelW = std::min(int(float(h) * Panel::W / Panel::H), w / 2);
        panel.resize(panelW, h);
    }
    int aw = w - panelW, pad = st.panel ? std::max(8, h / 45) : 0;
    int tw = std::min(aw - 2 * pad, (h - foot - 2 * pad) * 5 / 4), th = tw * 4 / 5;
    tube_ = {(aw - tw) / 2, (h - foot - th) / 2, tw, th};
    crt.resize(tw, th);
    if (!drawMode()) drawing_ = false;
}

void Scope::draw(int fbo, bool exposed) {
    glBindFramebuffer(GL_FRAMEBUFFER, unsigned(fbo));
    glViewport(0, 0, pw, ph);
    float k = .3f + .7f * std::sqrt(st.room);
    glClearColor(.052f * k, .055f * k, .060f * k, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    crt.caption = caption.texture();
    caption.ink(crt.ink, st.phosphor), crt.inkGlows = caption.look.glow;
    crt.cursor = caption.typing && std::fmod(seconds(), 1.) < .55;  // on screen only, not in photos and films
    crt.draw(fbo, tube_.x, ph - tube_.y - tube_.h, tube_.w, tube_.h, st.crt(), exposed);
    crt.cursor = false;
    paintTheme();
    if (st.panel) panel.draw(fbo, pw - panelW, ph);
}

// The last moment of the signal as a loop, cut where its ends fit best: figures repeat themselves.
void Scope::findLoop() {
    loop_.clear();
    loopAt_ = 0;
    loopRate_ = std::max(1, pastRate_);
    const size_t n = past_.size(), least = size_t(loopRate_ / 80), look = size_t(loopRate_ / 200), step = std::max<size_t>(1, look / 64);
    if (n < 2 * least + look) { loop_ = past_; return; }
    size_t best = least;
    float lowest = 1e30f;
    for (size_t lag = least; lag + look < n; lag += std::max<size_t>(1, size_t(loopRate_ / 48000))) {
        float e = 0;
        for (size_t i = n - look; i < n; i += step) {
            const Frame &a = past_[i], &b = past_[i - lag];
            e += (a.l - b.l) * (a.l - b.l) + (a.r - b.r) * (a.r - b.r);
        }
        if (e < lowest) lowest = e, best = lag;
    }
    loop_.assign(past_.end() - long(best), past_.end());
    const size_t blend = size_t(loopRate_ / 1000);  // what is left of the gap is closed within a millisecond
    for (size_t i = 0; i < blend && blend < best; i++) {
        Frame& f = loop_[best - blend + i];
        const Frame& g = past_[n - best - blend + i];
        const float u = float(i + 1) / float(blend);
        f.l += (g.l - f.l) * u; f.r += (g.r - f.r) * u;
    }
}

void Scope::step(const std::vector<Frame>& input, int rate, double dt) {
    if (hold) {
        if (!held_) findLoop(), held_ = true;
        rate = loopRate_;
        const double want = dt * rate + loopCarry_;
        again_.resize(size_t(want));
        loopCarry_ = want - double(again_.size());
        for (Frame& f : again_) {
            if (loopAt_ >= loop_.size()) loopAt_ = 0;
            f = loop_.empty() ? Frame{0, 0, -1} : loop_[loopAt_++];
        }
    } else {
        held_ = false;
        if (rate != pastRate_) past_.clear(), pastRate_ = rate;
        past_.insert(past_.end(), input.begin(), input.end());
        if (const size_t most = size_t(rate) / 10; past_.size() > 2 * most) past_.erase(past_.begin(), past_.end() - long(most));
    }
    const std::vector<Frame>& in = hold ? again_ : input;
    bool exposing = crt.exposing();
    crt.caption = caption.texture();
    caption.ink(crt.ink, st.phosphor), crt.inkGlows = caption.look.glow;
    if (gameMode() && !gameWas_) say(keys ? "mouse or arrow keys, space pauses" : "move the mouse to play");
    gameWas_ = gameMode();
    AmpSettings a = st.amp();
    beam_.clear();
    amp_.run(in, rate, dt, a, beam_);
    float now = 0;
    for (const Beam& b : beam_) now = std::max({now, std::abs(b.x - a.posX), std::abs(b.y - a.posY)});
    peak_ = std::max(peak_ * float(std::exp(-dt / 2)), now / a.divPerUnit);
    if (st.solid() && !solidWas_) say("3D is experimental: right-drag to turn it");
    solidWas_ = st.solid();
    const double span = double(in.size()) / rate;
    if (st.timeMode()) sweep_.run(beam_, span, st.secPerDiv(), st.mode == 2, a.posY);
    else if (st.solid() && !drawing_)  // flat while a stroke is being drawn, to keep it under the pointer
        depth_.run(beam_, span, st.depth * 4, std::abs(st.spin - .5f) < .02f ? 0 : (st.spin - .5f) * 5);
    crt.step(beam_, float(dt), st.crt());
    if (!hold) record(in, rate);
    else if (rec_.active() && !recording) rec_.stop();
    if (exposing && !crt.exposing() && !photoPath_.empty()) {
        Offscreen o(tube_.w, tube_.h);
        crt.draw(int(o.fbo), 0, 0, tube_.w, tube_.h, st.crt(), true);
        say(writePng(photoPath_, tube_.w, tube_.h, o.fbo) ? "saved " + fs::path(photoPath_).filename().string() : "photo failed");
        photoPath_.clear();
    }
}

float Scope::divs(float px) const {
    if (!tube_.w) return 1;
    float x0, y0, x1, y1;
    Crt::aim(.5f, .5f, st.crt(), x0, y0);
    Crt::aim(.5f + px / float(tube_.w), .5f, st.crt(), x1, y1);
    return std::hypot(x1 - x0, y1 - y0);
}

Frame Scope::signalAt(float px, float py) const {
    float x, y;
    Crt::aim((px - float(tube_.x)) / float(tube_.w), (py - float(tube_.y)) / float(tube_.h), st.crt(), x, y);
    return inputFor(std::clamp(x, -5.3f, 5.3f), std::clamp(y, -4.3f, 4.3f), st.amp());
}

void Scope::drawTo(float px, float py) {
    Frame f = signalAt(px, py);
    auto& s = strokes.back();
    if (!s.empty() && std::hypot(f.l - s.back().l, f.r - s.back().r) * st.divPerFS() < .01f) return;
    s.push_back(f);
    gen.setDrawing(strokes);
}

bool Scope::down(float x, float y, int clicks, bool right) {
    lastX_ = x; lastY_ = y;
    if (caption.typing && overTube(x) && !panel.typing()) return right || (placing_ = true);
    if (right && st.panel && !overTube(x)) return panel.pressRight(x - float(pw - panelW), y);
    if (right) return turning_ = overTube(x) && st.solid();
    if (st.panel && overTube(x) && panel.close()) return true;
    if (st.panel && !overTube(x)) {
        dragging_ = true;
        panel.press(x - float(pw - panelW), y, clicks);
    } else if (drawMode()) {
        drawing_ = true;
        canRestore_ = false;
        startDraw();
        strokes.emplace_back();
        drawTo(x, y);
    } else if (st.solid() && clicks < 2) turning_ = true;
    else return false;
    return true;
}

bool Scope::move(float x, float y, float dy, bool fine) {
    const float dx = x - lastX_, ty = y - lastY_;
    if (gameMode() && overTube(x) && !turning_ && (dx || ty)) gen.paddle = signalAt(x, y).r;
    lastX_ = x; lastY_ = y;
    if (placing_) caption.move(dx / float(tube_.w), ty / float(tube_.h));
    else if (turning_) {
        depth_.yaw += dx * .008f;
        depth_.pitch = std::clamp(depth_.pitch + ty * .008f, -1.5f, 1.5f);
    } else if (drawing_ && !strokes.empty()) drawTo(x, y);
    else if (dragging_) panel.drag(x - float(pw - panelW), y, dy, fine);
    else {
        if (st.panel) panel.hover(x - float(pw - panelW), y);
        return false;
    }
    return true;
}

void Scope::up() {
    dragging_ = drawing_ = turning_ = placing_ = false;
    panel.release();
}

void Scope::wheel(float x, float y, float d, bool fine) {
    if (st.panel && !overTube(x)) panel.wheel(x - float(pw - panelW), y, d, fine);
    else if (caption.typing) caption.grow(fine ? d * .25f : d), panel.invalidate();
    else {
        st.gain = std::clamp(st.gain + d * (fine ? .004f : .02f), 0.f, 1.f);
        panel.invalidate();
    }
}
