// Every knob and switch, as saved to disk.
#pragma once
#include "crt.h"
#include "generator.h"
#include <algorithm>
#include <cmath>
#include <istream>
#include <map>
#include <ostream>
#include <string>
#include <type_traits>

// Colours of the front panel, as hue, saturation and value.
struct Theme {
    enum { Stock, Auto, Custom };
    int mode = Stock;
    enum { Title, Sentence, Upper, Lower };
    int letters = Lower;
    // The panel's font. Settings are numbers, so its name is kept as two hashes; 0: the default, Nunito.
    int font[2] = {0, 0};
    int style = 0;  // default (labels bold, the rest not), regular, bold, italic, bold italic
    static void hash(const std::string& name, int* h) {
        unsigned a = 2166136261u, b = 5381;
        for (char c : name) a = (a ^ static_cast<unsigned char>(c)) * 16777619u, b = b * 33 + static_cast<unsigned char>(c);
        h[0] = int(a % 999983) + 1, h[1] = int(b % 999979) + 1;  // six digits survive being written
        if (name == "Nunito") h[0] = h[1] = 0;
    }
    float back[3] = {.585f, .25f, .157f}, accent[3] = {.1135f, .495f, .95f};
};

inline void rgbOf(const float* hsv, double* rgb) {
    for (int i = 0; i < 3; i++) {
        const float k = std::fmod(float(5 - 2 * i) + hsv[0] * 6, 6.f);
        rgb[i] = hsv[2] - hsv[2] * hsv[1] * std::clamp(std::min(k, 4 - k), 0.f, 1.f);
    }
}
inline void hsvOf(const double* c, float* hsv) {  // greys keep the hue that was there
    const double top = std::max({c[0], c[1], c[2]}), d = top - std::min({c[0], c[1], c[2]});
    if (d > 1e-6) {
        double h = top == c[0] ? (c[1] - c[2]) / d : top == c[1] ? 2 + (c[2] - c[0]) / d : 4 + (c[0] - c[1]) / d;
        hsv[0] = float((h < 0 ? h + 6 : h) / 6);
    }
    hsv[1] = top > 0 ? float(d / top) : 0;
    hsv[2] = float(top);
}

struct Settings {
    Theme ui;
    int source = 0, pattern = 0, mode = 0, tube = 1, drive = 0, phosphor = 0, filter = 0;
    bool ac = false, invX = false, invY = false, swap = false, burn = false, store = false, joins = false, panel = true, sync = true, d3 = false;
    float gain = .5f, posX = .5f, posY = .5f, bw = 1, intensity = .5f, bright = .5f, focus = .5f, astig = .5f, rot = .5f,
          persist = 0, halo = .4f, scale = .35f, room = .25f, bend = 0,
          timeDiv = 5 / 11.f, depth = .5f, spin = .6f,
          volume = 1;  // of sound files, on the speakers

    template <class F> void each(F&& f) {
        f("source", source); f("pattern", pattern); f("mode", mode); f("tube", tube); f("drive", drive);
        f("phosphor", phosphor); f("filter", filter); f("ac", ac); f("invX", invX); f("invY", invY); f("swap", swap);
        f("burn", burn); f("store", store); f("joins", joins); f("panel", panel); f("sync", sync); f("gain", gain); f("posX", posX); f("posY", posY); f("bandwidth", bw);
        f("intensity", intensity); f("brightness", bright); f("focus", focus); f("astig", astig); f("rotation", rot); f("persist", persist);
        f("halo", halo); f("scale", scale); f("room", room); f("bend", bend);
        f("time", timeDiv); f("3d", d3); f("depth", depth); f("spin", spin); f("volume", volume);
        f("theme", ui.mode); f("letters", ui.letters); f("fontA", ui.font[0]); f("fontB", ui.font[1]); f("fontStyle", ui.style); f("backHue", ui.back[0]); f("backTint", ui.back[1]); f("backLight", ui.back[2]);
        f("accentHue", ui.accent[0]); f("accentTint", ui.accent[1]); f("accentLight", ui.accent[2]);
    }
    void clamp() {
        auto c = [](int& v, int n) { v = std::clamp(v, 0, n - 1); };
        c(source, 4); c(pattern, Generator::Count); c(mode, 4); c(tube, 3); c(drive, 2); c(phosphor, kPhosphorCount); c(filter, 5); c(ui.mode, 3); c(ui.letters, 4); c(ui.style, 5);
        for (float* v : {&gain, &posX, &posY, &bw, &intensity, &bright, &focus, &astig, &rot, &persist, &halo, &scale, &room, &bend, &timeDiv, &depth, &spin, &volume,
                         &ui.back[0], &ui.back[1], &ui.back[2], &ui.accent[0], &ui.accent[1], &ui.accent[2]})
            *v = std::isfinite(*v) ? std::clamp(*v, 0.f, 1.f) : .5f;
    }

    // Tektronix 5103N with D10 display: P31, 3.5 kV single-beam tube, 8 x 10 div internal
    // graticule, 2 MHz amplifiers (far above audio). Set up as in the "Oscilloscope
    // Music" videos: dark room, scale lights off, beam turned down to a fine line.
    // The green filter stands in for the camera's rendering of P31.
    void tek5103N() {
        tube = 1; drive = 0; phosphor = 0; filter = 3;
        ac = burn = store = false;
        bw = 1; bright = focus = astig = rot = .5f;
        intensity = .40f; persist = 0; halo = .10f; scale = 0; room = .01f; bend = 0;
    }

    float zoom = 1;                       // while tracing, on top of the gain; not kept
    float divPerFS() const { return 4 * std::pow(10.f, (gain - .5f) * 2.4f); }
    float bandwidth() const { return bw >= .995f ? 1e7f : 1000 * std::pow(500.f, bw); }
    float brightness() const { return std::pow(10.f, (bright - .5f) * 2.4f); }
    float persistence() const { return persist < .02f ? 0 : .2f * std::pow(300.f, (persist - .02f) / .98f); }

    bool timeMode() const { return mode >= 2; }
    bool solid() const { return d3 && !timeMode(); }
    float secPerDiv() const {
        static const float s[] = {20e-6f, 50e-6f, 1e-4f, 2e-4f, 5e-4f, 1e-3f, 2e-3f, 5e-3f, .01f, .02f, .05f, .1f};
        return s[int(std::lround(timeDiv * 11))];
    }

    AmpSettings amp() const {
        AmpSettings a;
        a.divPerUnit = divPerFS() * zoom;
        a.posX = timeMode() || solid() || zoom != 1 ? 0 : (posX - .5f) * 10;  // their knobs have other jobs then
        a.posY = solid() || zoom != 1 ? 0 : (posY - .5f) * 8;
        a.bandwidth = bandwidth();
        a.ac = ac; a.invX = invX; a.invY = invY; a.swap = swap; a.midSide = mode == 1; a.joins = joins;
        return a;
    }
    CrtSettings crt() const {
        CrtSettings c;
        c.phosphor = phosphor; c.tube = tube; c.filter = filter; c.singleEnded = drive == 1; c.burn = burn; c.store = store;
        c.intensity = intensity; c.bright = brightness(); c.focus = focus; c.astig = astig;
        c.rotation = (rot - .5f) * 10 * float(M_PI) / 180;
        c.persistence = persistence();
        c.halo = halo; c.scale = scale; c.room = room; c.bend = bend;
        return c;
    }

    void read(std::istream& f) {  // NAME VALUE lines; unknown names are skipped
        std::map<std::string, float> kv;
        std::string k;
        float v;
        while (f >> k >> v) kv[k] = v;
        each([&](const char* n, auto& x) {
            if (auto it = kv.find(n); it != kv.end()) x = static_cast<std::remove_reference_t<decltype(x)>>(it->second);
        });
        clamp();
    }
    void write(std::ostream& f) {
        each([&](const char* n, auto& x) { f << n << ' ' << float(x) << '\n'; });
    }
};
