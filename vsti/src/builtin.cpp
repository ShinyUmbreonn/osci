#include "builtin.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <locale>
#include <sstream>

static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static std::string print(const char* f, double v) { char b[48]; snprintf(b, sizeof b, f, v); return b; }
static std::string percent(float v) { return print("%.0f %%", v * 100); }
static std::string onOff(float v) { return v < .5f ? "off" : "on"; }
static std::string decibels(double gain) {
    const double d = 20 * std::log10(std::max(gain, 1e-9));
    return gain < 1e-4 ? "off" : print(std::abs(d) < .05 ? "%.0f dB" : "%+.1f dB", std::abs(d) < .05 ? 0 : d);
}
static std::string time(float s) { return s < .01f ? print("%.1f ms", s * 1000) : s < 1 ? print("%.0f ms", s * 1000) : print("%.1f s", s); }

Builtin::Builtin() {
    const auto list = [](std::vector<std::string> words) { return [words](float v) { return words[size_t(std::lround(v * float(words.size() - 1)))]; }; };
    add({"voice", "Instrument", 0, Voices, false, list({"vital", "organ", "drum"})});

    // In the order of OrganSound::Knob.
    add({"organ_level", "Organ Level", .5f, 0, false, [](float v) { return decibels(4 * v * v); }});
    add({"organ_box", "Organ Swell Box", 1, 0, false, [](float v) { return v > .995f ? "open" : v < .005f ? "shut" : percent(v); }});
    add({"organ_tremulant", "Organ Tremulant", 0, 2, false, onOff});
    add({"organ_trem_speed", "Organ Tremulant Speed", .5f, 0, false, [](float v) { return print("%.1f Hz", 3 + 5 * v); }});
    add({"organ_trem_depth", "Organ Tremulant Depth", .4f, 0, false, percent});
    add({"organ_speech", "Organ Speech", .5f, 0, false, percent});
    add({"organ_wind", "Organ Wind", .35f, 0, false, percent});
    add({"organ_drift", "Organ Out Of Tune", .35f, 0, false, percent});
    add({"organ_split", "Organ Pedal Up To", 24 / 60.f, 0, false, [](float v) {
        static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        const int key = int(std::lround(v * 60)) + 23;
        return std::string(names[key % 12]) + std::to_string(key / 12 - 1);
    }});
    add({"organ_low", "Organ Pedal Alone", 0, 2, false, onOff});
    add({"organ_room", "Organ Room", .35f, 0, false, percent});
    add({"organ_room_time", "Organ Room Time", .62f, 0, false, [](float v) { return time(OrganSound::seconds(v)); }});
    add({"organ_room_size", "Organ Room Size", .6f, 0, false, percent});
    for (const Stop& s : stops()) {
        add({s.key, s.shown, float(s.on), 2, false, onOff});
        add({std::string(s.key) + "_level", s.shown + " Level", .7f, 0, false, [](float v) { return decibels(v * v / .49); }});
    }

    // In the order of DrumSound::Knob.
    const auto step = [](int of, auto say) { return [of, say](float v) { return say(int(std::lround(v * float(of - 1)))); }; };
    const auto number = [](int i) { return std::to_string(i); };
    add({"nes_mode", "Drum Mode", 0, 2, false, list({"long (noise)", "short (metal)"})});
    add({"nes_pitch", "Drum Pitch", 10 / 15.f, 16, false, step(16, number)});
    add({"nes_slide", "Drum Slide", .5f, DrumSound::Slides, true, step(DrumSound::Slides, [](int i) { return i == DrumSound::Slides / 2 ? std::string("0") : print("%+.0f", i - DrumSound::Slides / 2); })});
    add({"nes_volume", "Drum Volume", 1, 16, false, step(16, number)});
    add({"nes_decay", "Drum Decay", 3 / 15.f, 16, false, step(16, [](int i) { return time(DrumSound::length(i)); })});
    add({"nes_keys", "Drum Keys", 0, 2, false, list({"drum kit", "pitch"})});
    add({"nes_channels", "Drum Channels", 1, 2, false, list({"one, like a nes", "eight"})});

    values_ = std::vector<std::atomic<float>>(controls_.size());
    touched_ = std::vector<std::atomic<double>>(controls_.size());
    for (size_t i = 0; i < controls_.size(); i++) values_[i] = controls_[i].def, touched_[i] = -1;
    organ_.use(&values_[1]);
    drum_.use(&values_[1 + OrganSound::Knobs + 2 * stops().size()]);
}

int Builtin::find(const std::string& shown) const {
    for (size_t i = 0; i < controls_.size(); i++) if (controls_[i].shown == shown) return int(i);
    return -1;
}
void Builtin::turn(int i, float v) {
    values_[size_t(i)] = v;
    touched_[size_t(i)] = now();
    std::lock_guard g(lock_);
    if (!turned_.empty() && turned_.back().first == i) turned_.back().second = v;
    else turned_.push_back({i, v});
}
void Builtin::change(int i, float v) {
    if (now() - touched_[size_t(i)] >= .5) values_[size_t(i)] = v;  // else our own knob, coming back late from the host
}
void Builtin::tick() {
    std::vector<std::pair<int, float>> t;
    { std::lock_guard g(lock_); t.swap(turned_); }
    if (turned) for (auto [i, v] : t) turned(i, v);
}

std::string Builtin::save() const {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.precision(9);
    for (size_t i = 0; i < controls_.size(); i++) o << controls_[i].key << ' ' << value(int(i)) << '\n';
    return o.str();
}
void Builtin::load(const std::string& text) {
    for (size_t i = 0; i < controls_.size(); i++) values_[i] = controls_[i].def;
    std::istringstream f(text);
    f.imbue(std::locale::classic());
    std::string k;
    float v;
    while (f >> k >> v)
        for (size_t i = 0; i < controls_.size(); i++) if (controls_[i].key == k && std::isfinite(v)) values_[i] = std::clamp(v, 0.f, 1.f);
}

void Builtin::activate(double rate) {
    organ_.start(rate);
    drum_.start(rate);
    was_ = -1;
}

bool Builtin::process(float* l, float* r, uint32_t n, const std::vector<clap_event_note>& notes, const std::vector<clap_event_midi>& midi) {
    const int is = voice();
    if (is != was_) {  // the last notes of the other one ring on
        if (was_ == Organ) organ_.quiet();
        was_ = is;
    }
    bool any = false;
    // Between what happens.
    size_t a = 0, b = 0;
    for (uint32_t at = 0; at < n;) {
        const auto due = [&](const auto& e) { return e.header.time <= at; };
        for (; b < midi.size() && due(midi[b]); b++) {
            const uint8_t* d = midi[b].data;
            if ((d[0] & 0xF0) == 0xB0) {
                if (is == Organ || d[1] == 11 || d[1] == 64) organ_.controller(d[1], d[2]);
                if (d[1] == 120) drum_.quiet();
            }
            if ((d[0] & 0xF0) == 0xE0) organ_.bend(float((d[2] << 7 | d[1]) - 8192) / 4096);
        }
        for (; a < notes.size() && due(notes[a]); a++) {
            const bool on = notes[a].header.type == CLAP_EVENT_NOTE_ON;
            if (is == Organ) on ? organ_.on(notes[a].key) : organ_.off(notes[a].key);
            else if (is == Drum && on) drum_.on(notes[a].key, float(notes[a].velocity));
        }
        uint32_t to = n;
        if (a < notes.size()) to = std::min(to, notes[a].header.time);
        if (b < midi.size()) to = std::min(to, midi[b].header.time);
        any |= organ_.process(l + at, r + at, to - at);
        any |= drum_.process(l + at, r + at, to - at);
        at = to;
    }
    return any;
}
