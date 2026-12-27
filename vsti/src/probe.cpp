#include "probe.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <nlohmann/json.hpp>
#include <thread>
#include <chrono>

using Json = nlohmann::json;
static constexpr int Rate = 48000, Block = 1024;
static constexpr size_t Loop = 8192;       // of the test signal

static void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        if (i < (j ^= bit)) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; k++) {
                const auto w = std::polar(1., -2 * M_PI * double(k) / double(len)), u = a[i + k], t = w * a[i + k + len / 2];
                a[i + k] = u + t, a[i + k + len / 2] = u - t;
            }
}

// All frequencies at once and equally loud, phased as a sweep so that it stays small: Schroeder's.
static std::vector<int16_t> sweep() {
    std::vector<std::complex<double>> x(Loop);
    for (size_t k = 1; k < Loop / 2; k++) x[k] = std::polar(1., M_PI * double(k) * double(k) / (Loop / 2.));
    fft(x);  // the real part of it, whichever way time runs
    double peak = 0;
    for (auto& v : x) peak = std::max(peak, std::abs(v.real()));
    std::vector<int16_t> o;
    for (auto& v : x) o.push_back(int16_t(std::lround(v.real() / peak * 32000)));
    return o;
}

bool Probe::load(const std::string& plain, const std::string& sound, std::string& error) {
    if (!open_ && !(open_ = e_.open(error))) return false;
    e_.bare = true;
    Json j = Json::parse(plain, nullptr, false), s = Json::parse("{" + (sound.empty() ? "" : "\"t\":" + sound) + "}", nullptr, false);
    if (!j.is_object()) return false;
    Json& t = j["settings"];
    if (s.contains("t") && s["t"].is_array()) t["wavetables"] = s["t"];
    static const std::string signal = base64(sweep());
    t["sample"] = {{"name", "sweep"}, {"length", Loop}, {"sample_rate", Rate}, {"samples", signal}};
    for (auto& [k, v] : t.items()) if (v.is_number() && k.size() > 3 && k.compare(k.size() - 3, 3, "_on") == 0) v = 0;
    for (auto [k, v] : {std::pair{"env_1_delay", 0.}, {"env_1_attack", 0.}, {"env_1_hold", 0.}, {"env_1_sustain", 1.}, {"env_1_release", 0.}, {"oversampling", 0.}, {"velocity_track", 0.},
                        {"sample_loop", 1.}, {"sample_bounce", 0.}, {"sample_keytrack", 0.}, {"sample_random_phase", 0.}, {"stereo_routing", 1.}})
        if (t.contains(k)) t[k] = v;
    e_.deactivate();
    const bool ok = e_.load(j.dump(), error);
    e_.activate(Rate, Block);
    return ok;
}

void Probe::set(Engine::In& in, const std::string& option, float v) const {
    const int i = e_.find(option);
    if (i >= 0) in.values.push_back({{sizeof(clap_event_param_value), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0}, e_.options()[size_t(i)].id, nullptr, -1, -1, -1, -1, double(v)});
}
void Probe::copy(Engine::In& in, const Values& v, const std::string& from) const {
    for (size_t i = 0; i < e_.options().size() && i < v.size(); i++)
        if (const std::string& n = e_.options()[i].shown; n.rfind(from + " ", 0) == 0) set(in, n, v[i]);
}

// Plays a key and gives what comes after skip samples.
std::vector<float> Probe::run(Engine::In& in, int key, size_t skip, size_t take) {
    static const clap_event_transport still = [] { clap_event_transport t{}; t.header = {sizeof t, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0}; t.flags = CLAP_TRANSPORT_HAS_TEMPO; t.tempo = 120; return t; }();
    float l[Block], r[Block];
    std::vector<float> o;
    const auto play = [&] {
        for (int tries = 0; tries < 50; tries++) {
            if (e_.process(l, r, Block, in, &still)) return in.clear(), true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));  // a sound is being loaded
        }
        return false;
    };
    // Options settle first, on nothing.
    if (!play() || !play()) return {};
    in.notes.push_back(Engine::note(0, true, id_, 0, key, 1));
    while (o.size() < skip + take) {
        if (!play()) return {};
        o.insert(o.end(), l, l + Block);
    }
    in.notes.push_back(Engine::note(0, false, id_++, 0, key, 0));
    if (!play() || !play()) return {};
    o.erase(o.begin(), o.begin() + long(skip));
    o.resize(take);
    for (float x : o) if (!std::isfinite(x)) return {};
    return o;
}

static constexpr float Direct = 4 / 14.f, Effects = 3 / 14.f;  // of the 15 places that sounds can go to

std::vector<float> Probe::wave(const Values& v, int osc, float frame) {
    Engine::In in;
    for (int n = 1; n <= 3; n++) {  // the others may be what bends it
        const std::string o = "Oscillator " + std::to_string(n) + " ";
        copy(in, v, "Oscillator " + std::to_string(n));
        set(in, o + "Switch", 1);
        set(in, o + "Destination", Direct);
        set(in, o + "Level", n == osc ? .8f : 0);
        for (const char* k : {"Transpose", "Tune", "Pan"}) set(in, o + k, .5f);
        for (const char* k : {"Phase Randomization", "Unison Voices", "Distortion Spread", "Frequency Morph Spread", "Transpose Quantize"}) set(in, o + k, 0);
        set(in, o + "Midi Track", 1);
    }
    set(in, "Oscillator " + std::to_string(osc) + " Wave Frame", frame);
    constexpr double Period = Rate / 32.70319566257483;
    std::vector<float> o = run(in, 24, 0, size_t(Period * 3) + 3), w;
    for (int n = 1; n <= 3; n++) set(in, "Oscillator " + std::to_string(n) + " Switch", 0);
    run(in, 24, 0, 1);
    if (o.empty()) return o;
    for (int i = 0; i < Points; i++) {
        const double at = Period * (2 + double(i) / (Points - 1));
        const size_t k = size_t(at);
        w.push_back(float(o[k] + (o[k + 1] - o[k]) * (at - double(k))));
    }
    return w;
}

std::vector<float> Probe::spectrum(Engine::In& in) {
    const std::vector<float> o = run(in, 60, Loop, Loop);
    if (o.empty()) return o;
    std::vector<std::complex<double>> a(o.begin(), o.end());
    fft(a);
    std::vector<float> m(Loop / 2);
    for (size_t k = 0; k < m.size(); k++) m[k] = float(std::abs(a[k]));
    return m;
}

std::vector<float> Probe::response(const Values& v, const std::string& of) {
    Engine::In in;
    const auto test = [&](float to, float level) {
        set(in, "Sample Switch", 1);
        set(in, "Sample Destination", to);
        set(in, "Sample Level", level);
    };
    std::vector<float>& flat = plain_[of[0] == 'F' && of[1] == 'i' && of != "Filter fx" ? "voice" : "effects"];
    constexpr float Quiet = .25f;  // so that nothing distorts
    if (flat.empty()) {
        test(&flat == &plain_["voice"] ? Direct : Effects, Quiet);
        flat = spectrum(in);
        if (flat.empty()) return {};
    }
    test(of == "Filter 1" ? 0 : of == "Filter 2" ? 1 / 14.f : Effects, Quiet);
    copy(in, v, of);
    set(in, of + " Switch", 1);
    set(in, of + " Mod Depth", 0);
    if (of == "Filter 1" || of == "Filter 2") set(in, of + " FILTER Input", 0), set(in, of + " Key Track", .5f);
    if (of == "Distortion") set(in, "Distortion Drive", .5f), set(in, "Distortion Type", 0), set(in, "Distortion Mix", 1);
    if (of == "Delay") {
        set(in, "Delay Feedback", .5f), set(in, "Delay Mix", 1), set(in, "Delay Style", 0);
        for (const char* k : {"Delay Sync", "Delay Sync 2"}) set(in, k, 0);
        for (const char* k : {"Delay Frequency", "Delay Frequency 2"}) set(in, k, 1);
    }
    const std::vector<float> m = spectrum(in);
    set(in, of + " Switch", 0);
    set(in, "Sample Switch", 0);
    run(in, 60, 0, 1);
    if (m.empty()) return m;
    std::vector<float> o;
    for (int i = 0; i < Points; i++) {
        const double key = Low + (High - Low) * i / (Points - 1), next = key + (High - Low) / (Points - 1);
        const auto bin = [](double k) { return 440 * std::pow(2, (k - 69) / 12) * Loop / Rate; };
        const double a = std::clamp(bin(key), 1., Loop / 2. - 2), b = std::clamp(bin(next), 1., Loop / 2. - 2);
        const size_t from = size_t(a);
        double most;
        const auto at = [&](size_t k) { return double(m[k]) / std::max(1e-9, double(flat[k])); };
        if (b - a < 1.5) most = at(from) + (at(from + 1) - at(from)) * (a - double(from));
        else { most = 0; for (size_t k = from; k < size_t(b); k++) most += at(k) * at(k); most = std::sqrt(most / double(size_t(b) - from)); }
        o.push_back(float(20 * std::log10(std::max(most, 1e-6))));
    }
    return o;
}

std::vector<float> Probe::through(const Values& v) {
    Engine::In in;
    std::vector<float> side[2];
    for (int on = 0; on < 2; on++) {
        set(in, "Sample Switch", 1);
        set(in, "Sample Destination", Effects);
        set(in, "Sample Level", 1);
        copy(in, v, "Distortion");
        set(in, "Distortion Switch", float(on));
        set(in, "Distortion Filter Order", 0);
        side[on] = run(in, 60, Loop, Loop);
        if (side[on].empty()) return {};
    }
    set(in, "Distortion Switch", 0);
    set(in, "Sample Switch", 0);
    run(in, 60, 0, 1);
    std::vector<float> o;
    for (size_t i = 0; i < Loop; i++) o.push_back(side[0][i]), o.push_back(side[1][i]);
    return o;
}
