// The organ and the drum, without a host, a window or a Vital.
#include "../src/builtin.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

static int fails = 0;
static void check(bool ok, const std::string& what) { if (!ok) fails++; printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str()); fflush(stdout); }
static clap_event_note note(bool on, double at, int key) { return {{sizeof(clap_event_note), uint32_t(at), CLAP_CORE_EVENT_SPACE_ID, uint16_t(on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0}, key, 0, 0, int16_t(key), .8}; }
static clap_event_midi control(double at, int k, int v) { return {{sizeof(clap_event_midi), uint32_t(at), CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0}, 0, {0xB0, uint8_t(k), uint8_t(v)}}; }

struct Heard {
    std::vector<float> l;
    float peak = 0;
    bool sane = true;
    float loud(double from, double to) const { float m = 0; for (size_t i = size_t(from); i < size_t(to) && i < l.size(); i++) m = std::max(m, std::abs(l[i])); return m; }
};
static Heard play(Builtin& b, const std::vector<clap_event_note>& notes, const std::vector<clap_event_midi>& midi, double frames, uint32_t block = 480) {
    Heard h;
    for (uint32_t at = 0; at < uint32_t(frames); at += block) {
        std::vector<float> l(block, 0.f), r(l);
        std::vector<clap_event_note> n;
        std::vector<clap_event_midi> m;
        for (auto e : notes) if (e.header.time >= at && e.header.time < at + block) e.header.time -= at, n.push_back(e);
        for (auto e : midi) if (e.header.time >= at && e.header.time < at + block) e.header.time -= at, m.push_back(e);
        b.process(l.data(), r.data(), block, n, m);
        for (size_t i = 0; i < block; i++) h.sane = h.sane && std::isfinite(l[i]) && std::isfinite(r[i]), h.peak = std::max({h.peak, std::abs(l[i]), std::abs(r[i])});
        h.l.insert(h.l.end(), l.begin(), l.end());
    }
    return h;
}
// How much of the frequency f there is.
static double tone(const std::vector<float>& x, size_t from, size_t n, double f, double rate) {
    double re = 0, im = 0;
    for (size_t i = 0; i < n; i++) {
        const double w = (.5 - .5 * std::cos(6.283185307 * double(i) / double(n))) * x[from + i], a = 6.283185307 * f * double(i) / rate;
        re += w * std::cos(a); im += w * std::sin(a);
    }
    return std::hypot(re, im);
}

int main() {
    Builtin b;
    const auto set = [&](const std::string& n, float v) { const int i = b.find(n); if (i < 0) check(false, "no " + n); else b.turn(i, v); };
    for (const double rate : {44100., 48000., 96000., 192000.}) {
        b.play(Builtin::Organ);
        set("Organ Room", 0);
        std::string silent, off, stays;
        for (const Stop& s : stops()) {
            for (const Stop& o : stops()) set(o.shown, &o == &s);
            b.activate(rate);
            const int key = s.division == Stop::Pedal ? 47 : 57;
            const Heard h = play(b, {note(true, .02 * rate, key), note(false, 1.2 * rate, key)}, {}, 2 * rate);
            if (h.peak < .005f || !h.sane) silent += std::string(" ") + s.key;
            if (h.loud(1.9 * rate, 2 * rate) > 1e-3f) stays += std::string(" ") + s.key;
            // In tune: the first rank is where it should be, not a third of a semitone beside it.
            if (s.mixture) continue;
            const double pure = std::round(4 * std::exp2(s.ranks[0] / 12.)) / 4;   // 3/2, 3, 5 times and so on
            const double f = 440 * std::exp2((key - 69) / 12.) * pure;
            const size_t from = size_t(.45 * rate), n = size_t(.7 * rate);
            const double at = tone(h.l, from, n, f, rate), low = tone(h.l, from, n, f * .98, rate), high = tone(h.l, from, n, f * 1.02, rate);
            if (f > 100 && at < 3 * std::max(low, high)) off += std::string(" ") + s.key;
        }
        const std::string at = " at " + std::to_string(int(rate));
        check(silent.empty(), "all stops sound" + at + silent);
        check(off.empty(), "  in tune" + off);
        check(stays.empty(), "  and stop" + stays);
        set("Organ Room", .35f);
        for (const Stop& o : stops()) set(o.shown, 1);
        b.activate(rate);
        std::vector<clap_event_note> many;
        for (int k = 30; k < 90; k += 3) many.push_back(note(true, 0, k)), many.push_back(note(false, rate, k));
        std::stable_sort(many.begin(), many.end(), [](auto& x, auto& y) { return x.header.time < y.header.time; });
        const Heard h = play(b, many, {}, 7 * rate);
        check(h.sane && h.peak > .3f && h.peak <= 1.001f, "twenty keys with everything pulled");
        check(h.loud(1.3 * rate, 1.5 * rate) > .01f, "  ring on in the room");
        check(h.loud(6.5 * rate, 7 * rate) < 1e-3f, "  until it's quiet");

        b.play(Builtin::Drum);
        std::string dumb, endless;
        set("Drum Decay", 0);
        for (int keys = 0; keys < 2; keys++)
            for (int metal = 0; metal < 2; metal++)
                for (int pitch = 0; pitch < 16; pitch += keys ? 1 : 15)
                    for (int key = keys ? 60 : 35; key <= 60; key++) {
                        set("Drum Keys", float(keys));
                        set("Drum Mode", float(metal));
                        set("Drum Pitch", float(pitch) / 15);
                        b.activate(rate);
                        const Heard d = play(b, {note(true, 0, key)}, {}, 1.3 * rate);
                        const std::string which = " " + std::to_string(keys) + std::to_string(metal) + "/" + std::to_string(pitch) + "/" + std::to_string(key);
                        if (d.peak < .01f || d.peak > 1 || !d.sane) dumb += which;
                        if (d.loud(1.2 * rate, 1.3 * rate) > 1e-3f) endless += which;
                    }
        check(dumb.empty(), "every kind of noise drums" + at + dumb);
        check(endless.empty(), "  and ends" + endless);
    }

    Builtin c;
    c.play(Builtin::Organ);
    c.activate(48000);
    const auto held = play(c, {note(true, 0, 60), note(false, 9600, 60)}, {control(100, 64, 127), control(48000, 64, 0)}, 96000);
    check(held.loud(40000, 47000) > .03f && held.loud(94000, 96000) < held.loud(40000, 47000) / 3, "the sustain pedal holds");
    c.activate(48000);
    const auto one = play(c, {note(true, 700, 60), note(false, 30000, 60)}, {}, 48000, 480), two = play(c, {}, {}, 480);
    c.activate(48000);
    const auto again = play(c, {note(true, 700, 60), note(false, 30000, 60)}, {}, 48000, 480);
    check(one.l == again.l, "sounds the same every time");
    c.activate(48000);
    play(c, {note(true, 0, 60)}, {}, 9600);
    c.play(Builtin::Drum);
    check(play(c, {}, {}, 480000).loud(470000, 480000) < 1e-4f, "another instrument, and the held key is let go");

    c.turn(c.find("Organ Room Size"), .123456f);
    c.turn(c.find("Pedal Trombone 16"), 1);
    c.play(Builtin::Organ);
    Builtin d;
    d.load(c.save());
    bool same = true;
    for (size_t i = 0; i < c.controls().size(); i++) same = same && c.value(int(i)) == d.value(int(i));
    check(same && d.voice() == Builtin::Organ, "saves everything");
    d.load("junk 4 organ_level nan");
    check(d.value(1) == d.controls()[1].def, "junk leaves it as it comes");
    int heard = 0;
    d.turned = [&](int, float) { heard++; };
    d.turn(3, 1); d.turn(3, .5f); d.turn(4, 1); d.tick();
    check(heard == 2, "tells the host");
    printf(fails ? "%d FAILED\n" : "all fine\n", fails);
    return fails != 0;
}
