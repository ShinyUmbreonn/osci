#include "engine.h"
#include "names.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#else
#include <dlfcn.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif
#endif

using Json = nlohmann::json;
namespace fs = std::filesystem;

static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// --- where things are

static std::string slurp(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}

#ifdef _WIN32
static fs::path known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    const fs::path o = SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) ? fs::path(p) : fs::path();
    CoTaskMemFree(p);
    return o;
}
static fs::path settingsDir() { return known(FOLDERID_RoamingAppData) / "vital"; }
static fs::path usualDir() { return known(FOLDERID_Documents) / "Vital"; }
static std::vector<fs::path> plugins() {  // CLAP names these places
    std::vector<fs::path> p;
    for (REFKNOWNFOLDERID id : {FOLDERID_UserProgramFilesCommon, FOLDERID_ProgramFilesCommon})
        if (const fs::path at = known(id); !at.empty()) p.push_back(at / "CLAP" / "Vital.clap");
    return p;
}
static const clap_plugin_entry* library(const fs::path& path, std::string& error) {
    HMODULE m = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);  // never freed
    if (!m) error = "Vital can't be loaded (error " + std::to_string(GetLastError()) + ")";
    return m ? reinterpret_cast<const clap_plugin_entry*>(reinterpret_cast<void*>(GetProcAddress(m, "clap_entry"))) : nullptr;
}
#else
static fs::path home() { const char* h = getenv("HOME"); return h ? h : ""; }
#ifdef __APPLE__
static fs::path settingsDir() { return home() / "Library/Application Support/vital"; }
static fs::path usualDir() { return home() / "Music/Vital"; }
static std::vector<fs::path> plugins() { return {home() / "Library/Audio/Plug-Ins/CLAP/Vital.clap", "/Library/Audio/Plug-Ins/CLAP/Vital.clap"}; }
#else
static fs::path settingsDir() { return home() / ".vital"; }
static fs::path usualDir() {
    const char* x = getenv("XDG_DATA_HOME");
    return (x && *x ? fs::path(x) : home() / ".local/share") / "vital";
}
static std::vector<fs::path> plugins() { return {home() / ".clap/Vital.clap", "/usr/lib/clap/Vital.clap", "/usr/local/lib/clap/Vital.clap"}; }
#endif
static const clap_plugin_entry* library(const fs::path& path, std::string& error) {
#ifdef __APPLE__
    std::error_code ec;
    if (fs::is_directory(path, ec)) {  // a bundle; never released
        const std::string s = path.string();
        CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(s.data()), CFIndex(s.size()), true);
        CFBundleRef b = url ? CFBundleCreate(nullptr, url) : nullptr;
        if (url) CFRelease(url);
        CFErrorRef why = nullptr;
        if (b && CFBundleLoadExecutableAndReturnError(b, &why)) return static_cast<const clap_plugin_entry*>(CFBundleGetDataPointerForName(b, CFSTR("clap_entry")));
        error = "Vital can't be loaded (error " + std::to_string(why ? CFErrorGetCode(why) : 0) + ")";
        if (why) CFRelease(why);
        return nullptr;
    }
#endif
    void* m = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!m) error = dlerror();
    return m ? static_cast<const clap_plugin_entry*>(dlsym(m, "clap_entry")) : nullptr;
}
#endif

fs::path vitalDir() {  // people can put it elsewhere, which its settings know
    const Json j = Json::parse(slurp(settingsDir() / "Vital.config"), nullptr, false);
    std::error_code ec;
    if (j.is_object() && j.contains("data_directory") && j["data_directory"].is_string())
        if (const fs::path p = pathOf(j["data_directory"].get<std::string>()); fs::is_directory(p, ec)) return p;
#if !defined(_WIN32) && !defined(__APPLE__)
    // The Windows version leaves its sounds here when it runs in Wine.
    if (const fs::path documents = home() / "Documents/Vital"; fs::is_directory(documents, ec)) return documents;
#endif
    return usualDir();
}

// "0.000499534 secs" says too much for a small knob.
static std::string tidy(const char* raw) {
    std::string s = raw;
    for (auto [from, to] : {std::pair{" semitones", " st"}, std::pair{" secs", " s"}, std::pair{" voices", ""}, std::pair{" cents", " c"}})
        if (const size_t at = s.find(from); at != std::string::npos) s.replace(at, strlen(from), to);
    char* end = nullptr;
    const double v = strtod(s.c_str(), &end);
    const std::string unit = end;
    if (end == s.c_str() || s.find('.') == std::string::npos || (!unit.empty() && (unit[0] == '/' || unit[0] == 'v'))) return s;
    char b[48];
    if (std::abs(v) < .1 && (unit == " s" || unit == "s")) { snprintf(b, sizeof b, "%.3g ms", v * 1000); return b; }
    const double a = std::abs(v);
    snprintf(b, sizeof b, a >= 100 ? "%.0f" : a >= 10 ? "%.1f" : "%.2f", v);
    std::string n = b;
    if (n.find('.') != std::string::npos) {
        while (n.back() == '0') n.pop_back();
        if (n.back() == '.') n.pop_back();
    }
    if (n == "-0") n = "0";
    return n + unit;
}

const void* Engine::extension(const clap_host*, const char* id) {
    static const clap_host_timer_support timer = {
        [](const clap_host* h, uint32_t ms, clap_id* id) {
            auto* e = static_cast<Engine*>(h->host_data);
            *id = e->nextTimer_++;
            e->clocks_.push_back({*id, std::max(ms, 10u), 0});
            return true;
        },
        [](const clap_host* h, clap_id id) { return std::erase_if(static_cast<Engine*>(h->host_data)->clocks_, [&](const Timer& t) { return t.id == id; }) > 0; }};
    return strcmp(id, CLAP_EXT_TIMER_SUPPORT) == 0 ? &timer : nullptr;
}

bool Engine::open(std::string& error) {
    // Never unloaded: it wouldn't survive being loaded a second time in one program.
    static std::mutex once;
    static const clap_plugin_factory* factory = nullptr;
    {
        std::lock_guard g(once);
        std::vector<fs::path> places = plugins();
        if (const char* own = getenv("OSCIVSTI_VITAL")) places = {own};
        std::error_code ec;
        for (const fs::path& path : places) {
            if (factory || !fs::exists(path, ec)) continue;
            const clap_plugin_entry* entry = library(path, error);
            if (!entry || !entry->init(utf8(path).c_str())) { if (error.empty()) error = "Vital didn't start"; continue; }
            factory = static_cast<const clap_plugin_factory*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
        }
    }
    if (!factory) { if (error.empty()) error = "Vital isn't installed (no Vital.clap)"; return false; }
    host_ = {CLAP_VERSION, this, "oscivsti", "", "", "0.1.0", extension, [](const clap_host*) {}, [](const clap_host*) {},
             [](const clap_host* h) { static_cast<Engine*>(h->host_data)->wantsMain_ = true; }};
    p_ = factory->create_plugin(factory, &host_, factory->get_plugin_descriptor(factory, 0)->id);
    if (!p_ || !p_->init(p_)) { p_ = nullptr; error = "Vital didn't start"; return false; }
    params_ = static_cast<const clap_plugin_params*>(p_->get_extension(p_, CLAP_EXT_PARAMS));
    state_ = static_cast<const clap_plugin_state*>(p_->get_extension(p_, CLAP_EXT_STATE));
    timers_ = static_cast<const clap_plugin_timer_support*>(p_->get_extension(p_, CLAP_EXT_TIMER_SUPPORT));
    if (!params_ || !state_) { error = "this Vital can't be controlled"; return false; }

    std::map<std::string, const Name*> names;
    for (const Name& n : kNames) names[n.shown] = &n;
    const uint32_t n = params_->count(p_);
    options_.resize(n);
    for (uint32_t i = 0; i < n; i++) {
        Option& o = options_[i];
        clap_param_info info{};
        params_->get_info(p_, i, &info);
        o.id = info.id;
        o.shown = info.name;
        o.def = float(info.default_value);
        if (auto it = names.find(o.shown); it != names.end()) o.saved = it->second->saved, o.target = it->second->target;
        // A list has few different texts, evenly spread.
        std::vector<std::string> seen;
        for (int k = 0; k <= 400 && seen.size() < 34; k++) {
            char b[128] = "";
            params_->value_to_text(p_, o.id, k / 400., b, sizeof b);
            if (seen.empty() || seen.back() != b) seen.push_back(b);
        }
        if (seen.size() < 34 && seen.size() > 1) o.choices = seen;
        const double lo = atof(say(int(i), 0).c_str()), hi = atof(say(int(i), 1).c_str());
        o.centred = o.choices.empty() && lo < 0 && std::abs(lo + hi) < 1e-3 * hi;
        byShown_[o.shown] = int(i);
        if (!o.saved.empty()) bySaved_[o.saved] = int(i);
    }
    values_ = std::vector<std::atomic<float>>(n);
    stale_ = std::vector<std::atomic<bool>>(n);
    touched_ = std::vector<std::atomic<double>>(n);
    for (auto& t : touched_) t = -1;
    texts_.resize(n);
    toVital_.reserve(4096);
    plain_ = saveNow();
    refresh();
    return true;
}

Engine::~Engine() {
    if (!p_) return;
    deactivate();
    p_->destroy(p_);
}

int Engine::find(const std::string& shown) const { auto i = byShown_.find(shown); return i == byShown_.end() ? -1 : i->second; }
int Engine::findSaved(const std::string& saved) const { auto i = bySaved_.find(saved); return i == bySaved_.end() ? -1 : i->second; }

std::string Engine::say(int i, double v) {
    char b[128] = "";
    params_->value_to_text(p_, options_[size_t(i)].id, v, b, sizeof b);
    return tidy(b);
}

std::string Engine::text(int i) { std::lock_guard g(lock_); return texts_[size_t(i)]; }
Sound Engine::sound() { std::lock_guard g(lock_); return sound_; }

void Engine::turn(int i, float v) {
    values_[size_t(i)] = v;
    touched_[size_t(i)] = now();
    std::lock_guard g(lock_);
    if (!turned_.empty() && turned_.back().first == i) turned_.back().second = v;
    else turned_.push_back({i, v});
}

void Engine::post(std::function<void()> job, bool quiet) { std::lock_guard g(lock_); jobs_.push_back({std::move(job), quiet}); }

// --- the sound

static bool mend(Json& sound, const Json& plain);

std::string Engine::saveNow() {
    std::string s;
    clap_ostream out{&s, [](const clap_ostream* o, const void* b, uint64_t n) -> int64_t {
                         static_cast<std::string*>(o->ctx)->append(static_cast<const char*>(b), n);
                         return int64_t(n);
                     }};
    if (!state_->save(p_, &out)) s.clear();
    while (!s.empty() && !s.back()) s.pop_back();
    return s;
}

bool Engine::loadNow(const std::string& s) {
    struct Reader { const std::string* s; size_t at; } r{&s, 0};
    clap_istream in{&r, [](const clap_istream* i, void* b, uint64_t n) -> int64_t {
                        auto* r = static_cast<Reader*>(i->ctx);
                        n = std::min<uint64_t>(n, r->s->size() - r->at);
                        memcpy(b, r->s->data() + r->at, n);
                        r->at += n;
                        return int64_t(n);
                    }};
    return state_->load(p_, &in);
}

// With busy_ held: hands over what was turned while no sound was asked for.
void Engine::flush() {
    if (toVital_.empty()) return;
    std::vector<clap_event_param_value> e;
    for (auto [i, v] : toVital_) e.push_back({{sizeof(clap_event_param_value), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0}, options_[size_t(i)].id, nullptr, -1, -1, -1, -1, v});
    toVital_.clear();
    clap_input_events in{&e, [](const clap_input_events* l) { return uint32_t(static_cast<decltype(e)*>(l->ctx)->size()); },
                         [](const clap_input_events* l, uint32_t i) -> const clap_event_header* { return &(*static_cast<decltype(e)*>(l->ctx))[i].header; }};
    clap_output_events out{nullptr, [](const clap_output_events*, const clap_event_header*) { return true; }};
    params_->flush(p_, &in, &out);
}

std::string Engine::save() {
    if (!p_) return "";
    std::vector<std::pair<int, float>> turned;
    { std::lock_guard g(lock_); turned = turned_; }  // stays in the list: the host still has to hear of it
    std::lock_guard g(busy_);
    toVital_.insert(toVital_.end(), turned.begin(), turned.end());
    flush();
    std::string s = saveNow();
    if (Json j = Json::parse(s, nullptr, false); mend(j, Json::parse(plain_, nullptr, false))) s = j.dump();
    return s;
}

// Vital counts y downwards.
static Sound::Line lineOf(const Json& l) {
    Sound::Line o;
    if (!l.is_object() || !l.contains("points") || !l.contains("powers") || !l.contains("num_points")) return o;
    const Json &p = l["points"], &w = l["powers"];
    for (size_t i = 0; i < l["num_points"].get<size_t>() && i * 2 + 1 < p.size() && i < w.size(); i++)
        o.x.push_back(p[i * 2].get<float>()), o.y.push_back(1 - p[i * 2 + 1].get<float>()), o.power.push_back(w[i].get<float>());
    o.smooth = l.contains("smooth") && l["smooth"].is_boolean() && l["smooth"].get<bool>();
    return o;
}

static std::vector<float> peaksOf(const Json& s) {
    std::vector<float> o;
    if (!s.contains("samples") || !s["samples"].is_string()) return o;
    std::vector<uint8_t> d;
    uint32_t bits = 0; int have = 0;
    for (const char c : s["samples"].get_ref<const std::string&>()) {
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 71 : c >= '0' && c <= '9' ? c + 4 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        bits = bits << 6 | uint32_t(v);
        if ((have += 6) >= 8) have -= 8, d.push_back(uint8_t(bits >> have));
    }
    const size_t n = d.size() / 2, parts = 300;
    for (size_t k = 0; n && k < parts; k++) {
        float lo = 1, hi = -1;
        for (size_t i = k * n / parts; i <= std::min(n - 1, (k + 1) * n / parts); i++) {
            const float v = float(int16_t(d[i * 2] | d[i * 2 + 1] << 8)) / 32768;
            lo = std::min(lo, v), hi = std::max(hi, v);
        }
        o.push_back(lo), o.push_back(hi);
    }
    return o;
}

void Engine::refresh() {
    const Json j = Json::parse(saveNow(), nullptr, false);
    Sound s;
    const auto word = [](const Json& o, const char* k) { return o.is_object() && o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
    if (j.is_object() && j.contains("settings")) {
        const Json& t = j["settings"];
        s.name = word(j, "preset_name");
        for (int i = 0; i < 4; i++) s.macro[i] = word(j, ("macro" + std::to_string(i + 1)).c_str());
        if (t.contains("wavetables")) for (size_t i = 0; i < 3 && i < t["wavetables"].size(); i++) s.table[i] = word(t["wavetables"][i], "name");
        if (t.contains("lfos")) for (size_t i = 0; i < 8 && i < t["lfos"].size(); i++) s.shape[i] = word(t["lfos"][i], "name"), s.line[i] = lineOf(t["lfos"][i]);
        if (t.contains("sample")) s.sample = word(t["sample"], "name"), s.peaks = peaksOf(t["sample"]);
        for (const char* k : {"wavetables", "custom_warps"}) if (t.contains(k)) s.tables += t[k].dump();
        if (t.contains("modulations")) for (size_t i = 0; i < Wires && i < t["modulations"].size(); i++) s.wire[i] = {word(t["modulations"][i], "source"), word(t["modulations"][i], "destination")}, s.map[i] = lineOf(t["modulations"][i].value("line_mapping", Json()));
    }
    std::vector<std::string> words(options_.size());
    for (size_t i = 0; i < options_.size(); i++) {
        double v = 0;
        params_->get_value(p_, options_[i].id, &v);
        values_[i] = float(v);
        stale_[i] = false;
        words[i] = say(int(i), v);
    }
    std::lock_guard g(lock_);
    texts_ = std::move(words);
    sound_ = std::move(s);
    version_++;
}

// At anything it doesn't expect, Vital opens a window of its own and stops until somebody clicks it, the whole
// host with it. So a sound is looked through first. Numbers that got lost are put back: Vital itself saves the
// tempo as nothing when a host has none. False: beyond repair.
static bool mend(Json& j, const Json& plain) {
    if (!j.is_object() || !j.contains("settings") || !j["settings"].is_object()) return false;
    for (const char* k : {"author", "comments", "preset_name", "preset_style", "macro1", "macro2", "macro3", "macro4"}) if (j.contains(k) && !j[k].is_string()) j[k] = "";
    if (!j.contains("synth_version") || !j["synth_version"].is_string()) return false;
    Json& s = j["settings"];
    for (auto& [k, v] : plain["settings"].items()) if (v.is_number() && s.contains(k) && !s[k].is_number()) s[k] = v;
    const auto numbers = [](const Json& o, const char* k, size_t n) {
        return o.contains(k) && o[k].is_array() && o[k].size() >= n && std::all_of(o[k].begin(), o[k].end(), [](const Json& x) { return x.is_number(); });
    };
    const auto array = [&](const char* k) { return !s.contains(k) || s[k].is_array(); };
    if (!array("lfos") || !array("wavetables") || !array("modulations") || !array("custom_warps") || !array("random_values")) return false;
    if (s.contains("lfos"))
        for (const Json& l : s["lfos"]) {
            if (!l.is_object() || !l.contains("num_points") || !l["num_points"].is_number()) return false;
            const double n = l["num_points"].get<double>();
            if (n < 1 || n > 1000 || !numbers(l, "points", size_t(n) * 2) || !numbers(l, "powers", size_t(n)) || (l.contains("name") && !l["name"].is_string())) return false;
        }
    if (s.contains("modulations"))
        for (const Json& m : s["modulations"])
            for (const char* k : {"source", "destination"}) if (!m.is_object() || !m.contains(k) || !m[k].is_string()) return false;
    if (s.contains("wavetables"))
        for (const Json& w : s["wavetables"]) {
            if (!w.is_object() || !w.contains("groups") || !w["groups"].is_array() || (w.contains("name") && !w["name"].is_string())) return false;
            for (const Json& g : w["groups"]) {
                if (!g.is_object() || !g.contains("components") || !g["components"].is_array()) return false;
                for (const Json& c : g["components"]) if (!c.is_object() || !c.contains("type") || !(c["type"].is_string() || c["type"].is_number_integer()) || !c.contains("keyframes") || !c["keyframes"].is_array()) return false;
            }
        }
    if (s.contains("sample")) {
        const Json& m = s["sample"];
        if (!m.is_object() || !m.contains("samples") || !m["samples"].is_string() || !m.contains("length") || !m["length"].is_number() || !m.contains("sample_rate") || !m["sample_rate"].is_number()) return false;
    }
    return true;
}

bool Engine::load(const std::string& s, std::string& error) {
    if (!p_) { error = "no Vital"; return false; }
    Json j = Json::parse(s, nullptr, false);
    if (!mend(j, Json::parse(plain_, nullptr, false))) { error = "that isn't a sound Vital can load"; return false; }
    { std::lock_guard g(lock_); turned_.clear(); }
    bool ok;
    {
        std::lock_guard g(busy_);
        toVital_.clear();
        ok = loadNow(j.dump());
        if (!bare) refresh();
    }
    if (!ok) error = "Vital can't load that";
    return ok;
}

bool Engine::loadPreset(const std::string& path, std::string& error) {
    Json j = Json::parse(slurp(pathOf(path)), nullptr, false);
    if (!j.is_object()) { error = "that file is broken"; return false; }
    j["preset_name"] = utf8(pathOf(path).stem());
    return load(j.dump(), error);
}

void Engine::init() { std::string e; load(plain_, e); }

bool Engine::savePreset(std::string& name, std::string& error) {
    Json j = Json::parse(save(), nullptr, false);
    if (!j.is_object()) { error = "Vital didn't answer"; return false; }
    std::string base = name.empty() ? "oscivsti" : name;
    for (char& c : base) if (strchr("/\\:*?\"<>|", c)) c = ' ';
    // "Pad 3" goes on as "Pad 4", not as "Pad 3 2".
    int n = 1;
    if (const size_t at = base.find_last_not_of("0123456789"); at != std::string::npos && at + 1 < base.size() && at > 0 && base[at] == ' ' && base.size() - at < 5) n = atoi(base.c_str() + at + 1), base.resize(at);
    const fs::path dir = vitalDir() / "User" / "Presets";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path to;
    do name = base + " " + std::to_string(++n), to = dir / pathOf(name + ".vital"); while (fs::exists(to, ec));
    j["preset_name"] = name;
    std::ofstream f(to, std::ios::binary);
    f << j.dump();
    f.close();
    if (!f) { error = "can't write to " + utf8(dir); return false; }
    std::lock_guard g(lock_);
    sound_.name = name;
    return true;
}

bool Engine::loadTable(int osc, const std::string& path, std::string& error) {
    Json t = Json::parse(slurp(pathOf(path)), nullptr, false), j = Json::parse(save(), nullptr, false);
    if (!t.is_object() || !t.contains("groups") || !j.is_object()) { error = "that isn't a wavetable"; return false; }
    t["name"] = utf8(pathOf(path).stem());
    j["settings"]["wavetables"][size_t(osc)] = std::move(t);
    return load(j.dump(), error);
}

bool Engine::loadShape(int lfo, const std::string& path, std::string& error) {
    Json t = Json::parse(slurp(pathOf(path)), nullptr, false), j = Json::parse(save(), nullptr, false);
    if (!t.is_object() || !t.contains("points") || !j.is_object()) { error = "that isn't an LFO shape"; return false; }
    t["name"] = utf8(pathOf(path).stem());
    j["settings"]["lfos"][size_t(lfo)] = std::move(t);
    return load(j.dump(), error);
}

bool Engine::drawShape(int lfo, const Sound::Line& line, std::string& error) {
    Json j = Json::parse(save(), nullptr, false);
    if (!j.is_object()) { error = "Vital didn't answer"; return false; }
    Json& l = j["settings"]["lfos"][size_t(lfo)];
    std::vector<float> p;
    for (size_t i = 0; i < line.x.size(); i++) p.push_back(line.x[i]), p.push_back(1 - line.y[i]);
    l["num_points"] = line.x.size(); l["points"] = p; l["powers"] = line.power; l["smooth"] = line.smooth;
    return load(j.dump(), error);
}

std::string base64(const std::vector<int16_t>& v) {
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const auto* p = reinterpret_cast<const uint8_t*>(v.data());
    const size_t n = v.size() * 2;
    std::string o;
    o.reserve(n * 4 / 3 + 4);
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t x = uint32_t(p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0));
        o += k[x >> 18]; o += k[x >> 12 & 63];
        o += i + 1 < n ? k[x >> 6 & 63] : '=';
        o += i + 2 < n ? k[x & 63] : '=';
    }
    return o;
}

// A WAV file: 16, 24 or 32 bits, or floats.
bool Engine::loadSample(const std::string& path, std::string& error) {
    const std::string d = slurp(pathOf(path));
    const auto u = [&](size_t at, int n) { uint32_t v = 0; for (int i = n; i-- > 0;) v = v << 8 | (at + size_t(i) < d.size() ? uint8_t(d[at + size_t(i)]) : 0); return v; };
    uint32_t kind = 0, channels = 0, rate = 0, bits = 0;
    size_t from = 0, size = 0;
    if (d.size() > 44 && d.compare(0, 4, "RIFF") == 0 && d.compare(8, 4, "WAVE") == 0)
        for (size_t at = 12; at + 8 <= d.size();) {
            const size_t n = u(at + 4, 4);
            if (d.compare(at, 4, "fmt ") == 0) {
                kind = u(at + 8, 2); channels = u(at + 10, 2); rate = u(at + 12, 4); bits = u(at + 22, 2);
                if (kind == 0xFFFE) kind = u(at + 32, 2);
            } else if (d.compare(at, 4, "data") == 0) { from = at + 8; size = std::min(n, d.size() - from); break; }
            at += 8 + n + (n & 1);
        }
    const bool real = kind == 3 && bits == 32;
    if (!size || !channels || !rate || !(real || (kind == 1 && (bits == 16 || bits == 24 || bits == 32)))) { error = "that WAV can't be read"; return false; }
    const size_t each = bits / 8, frames = size / (each * channels);
    std::vector<int16_t> side[2];
    for (size_t c = 0; c < 2 && c < channels; c++) {
        side[c].resize(frames);
        for (size_t i = 0; i < frames; i++) {
            const size_t at = from + (i * channels + c) * each;
            if (real) { const uint32_t w = u(at, 4); float f; memcpy(&f, &w, 4); side[c][i] = int16_t(std::lround(std::clamp(f, -1.f, 1.f) * 32767)); }
            else side[c][i] = int16_t(u(at + each - 2, 2));
        }
    }
    Json j = Json::parse(save(), nullptr, false);
    if (!j.is_object()) { error = "Vital didn't answer"; return false; }
    Json s = {{"name", utf8(pathOf(path).stem())}, {"length", frames}, {"sample_rate", rate}, {"samples", base64(side[0])}};
    if (channels > 1) s["samples_stereo"] = base64(side[1]);
    j["settings"]["sample"] = std::move(s);
    return load(j.dump(), error);
}

bool Engine::connect(int wire, const std::string& source, const std::string& target, std::string& error) {
    Json j = Json::parse(save(), nullptr, false);
    if (!j.is_object() || !j["settings"].contains("modulations")) { error = "Vital didn't answer"; return false; }
    Json& all = j["settings"]["modulations"];
    while (all.size() < Wires) all.push_back({{"source", ""}, {"destination", ""}});
    Json& m = all[size_t(wire)];
    const bool was = m.contains("source") && m["source"] != "";
    m["source"] = source;
    m["destination"] = target;
    const std::string amount = "modulation_" + std::to_string(wire + 1) + "_amount";
    if (source.empty()) m = {{"source", ""}, {"destination", ""}}, j["settings"][amount] = 0;
    else if (!was && j["settings"].value(amount, 0.) == 0) j["settings"][amount] = .25;  // so that it does something
    return load(j.dump(), error);
}

// --- main

void Engine::tick() {
    if (!p_) return;
    std::vector<std::pair<int, float>> turned;
    std::vector<std::pair<std::function<void()>, bool>> jobs;
    { std::lock_guard g(lock_); turned.swap(turned_); jobs.swap(jobs_); }
    if (!turned.empty()) {
        for (auto [i, v] : turned) {
            std::string s = say(i, v);
            std::lock_guard g(lock_);
            texts_[size_t(i)] = std::move(s);
            words_++;
        }
        {
            std::lock_guard g(busy_);
            toVital_.insert(toVital_.end(), turned.begin(), turned.end());
            if (!active_ || now() - heard_ > .2) flush();  // nobody plays, so the audio thread won't
        }
        if (this->turned) for (auto [i, v] : turned) this->turned(i, v);
    }
    if (anyStale_.exchange(false))
        for (size_t i = 0; i < stale_.size(); i++)
            if (stale_[i].exchange(false)) {
                std::string s = say(int(i), value(int(i)));
                std::lock_guard g(lock_);
                texts_[i] = std::move(s);
                words_++;
            }
    bool changed = false;
    for (auto& [job, quiet] : jobs) job(), changed |= !quiet;
    if (changed && loaded) loaded();
    if (wantsMain_.exchange(false)) p_->on_main_thread(p_);
    if (timers_) {
        const double t = now();
        for (Timer c : std::vector<Timer>(clocks_)) {
            if (t < c.due) continue;
            for (Timer& k : clocks_) if (k.id == c.id) k.due = t + c.ms / 1000.;
            timers_->on_timer(p_, c.id);
        }
    }
}

void Engine::activate(double rate, uint32_t block) {
    if (!p_) return;
    std::lock_guard g(busy_);
    if (active_) return;
    active_ = p_->activate(p_, rate, 1, std::max(block, 1u));
}

void Engine::deactivate() {
    if (!p_) return;
    std::lock_guard g(busy_);
    if (running_) p_->stop_processing(p_);
    if (active_) p_->deactivate(p_);
    running_ = active_ = false;
}

uint32_t Engine::latency() {
    auto* l = p_ ? static_cast<const clap_plugin_latency*>(p_->get_extension(p_, CLAP_EXT_LATENCY)) : nullptr;
    return l ? l->get(p_) : 0;
}

// --- audio

clap_event_note Engine::note(uint32_t at, bool on, int id, int channel, int key, double velocity) {
    return {{sizeof(clap_event_note), at, CLAP_CORE_EVENT_SPACE_ID, uint16_t(on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0}, id, 0, int16_t(channel), int16_t(key), velocity};
}
clap_event_midi Engine::midi(uint32_t at, int a, int b, int c) {
    return {{sizeof(clap_event_midi), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0}, 0, {uint8_t(a), uint8_t(b), uint8_t(c)}};
}

void Engine::change(In& in, uint32_t at, int i, double v) {
    if (now() - touched_[size_t(i)] < .5) return;  // our own knob, coming back late from the host
    in.values.push_back({{sizeof(clap_event_param_value), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0}, options_[size_t(i)].id, nullptr, -1, -1, -1, -1, v});
    if (values_[size_t(i)].exchange(float(v)) != float(v)) stale_[size_t(i)] = true, anyStale_ = true;
}

bool Engine::process(float* left, float* right, uint32_t frames, In& in, const clap_event_transport* when) {
    std::unique_lock g(busy_, std::try_to_lock);
    if (!g || !p_ || !active_) return false;
    if (!running_) running_ = p_->start_processing(p_);
    if (!running_) return false;
    heard_ = now();
    for (auto [i, v] : toVital_) in.values.push_back({{sizeof(clap_event_param_value), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0}, options_[size_t(i)].id, nullptr, -1, -1, -1, -1, v});
    toVital_.clear();
    // Vital wants them in order of time; options before the notes they are meant for.
    static thread_local std::vector<const clap_event_header*> order;
    order.clear();
    for (auto& e : in.values) order.push_back(&e.header);
    for (auto& e : in.midi) order.push_back(&e.header);
    for (auto& e : in.notes) order.push_back(&e.header);
    for (size_t i = 1; i < order.size(); i++)  // few, and nearly sorted
        for (size_t k = i; k && order[k]->time < order[k - 1]->time; k--) std::swap(order[k], order[k - 1]);
    clap_input_events events{&order, [](const clap_input_events* l) { return uint32_t(static_cast<decltype(order)*>(l->ctx)->size()); },
                             [](const clap_input_events* l, uint32_t i) { return (*static_cast<decltype(order)*>(l->ctx))[i]; }};
    clap_output_events none{nullptr, [](const clap_output_events*, const clap_event_header*) { return true; }};
    float* sides[2] = {left, right};
    clap_audio_buffer out{sides, nullptr, 2, 0, 0};
    clap_process pr{};
    pr.steady_time = -1;
    pr.frames_count = frames;
    pr.transport = when;
    pr.audio_outputs = &out;
    pr.audio_outputs_count = 1;
    pr.in_events = &events;
    pr.out_events = &none;
    return p_->process(p_, &pr) != CLAP_PROCESS_ERROR;
}
