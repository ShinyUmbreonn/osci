// Runs the engine without a host or a window: every file in Vital's folder, modulation, saving.
#include "../src/engine.h"
#include "../src/pages.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
namespace fs = std::filesystem;
static int fails = 0;
static void check(bool ok, const std::string& what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str()); fails += !ok; }
static Engine v;
static std::vector<float> L, R;
static double play(int key = 48, double secs = 1) {  // rms of a note
    Engine::In in;
    const uint32_t n = 512;
    L.clear(); R.clear();
    float l[n], r[n];
    in.midi.push_back(Engine::midi(0, 0xB0, 120, 0));
    in.notes.push_back(Engine::note(1, true, 5, 0, key, .8));
    double e = 0;
    const int blocks = int(secs * 48000 / n);
    for (int b = 0; b < blocks; b++) {
        if (b == blocks - 10) in.notes.push_back(Engine::note(0, false, 5, 0, key, 0));
        if (!v.process(l, r, n, in, nullptr)) return -1;
        in.clear();
        for (uint32_t i = 0; i < n; i++) e += double(l[i]) * l[i] + double(r[i]) * r[i], L.push_back(l[i]), R.push_back(r[i]);
    }
    return std::sqrt(e / double(2 * L.size()));
}
int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string e;
    if (!v.open(e)) { printf("no Vital: %s\n", e.c_str()); return 1; }
    v.activate(48000, 512);
    check(play() > .01, "plays a note");
    std::map<std::string, std::vector<std::string>> files;
    for (auto& f : fs::recursive_directory_iterator(vitalDir())) files[utf8(f.path().extension())].push_back(utf8(f.path()));
    const auto each = [&](const char* ext, const char* what, auto load) {
        int good = 0, silent = 0; std::string bad;
        double worst = 0;
        for (auto& f : files[ext]) {
            const auto t = std::chrono::steady_clock::now();
            e.clear();
            if (!load(f)) { bad += "\n        " + utf8(pathOf(f).filename()) + ": " + e; continue; }
            worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
            good++;
            if (play() < 1e-4) silent++, bad += "\n        silent: " + utf8(pathOf(f).filename());
        }
        printf("      %s: %d of %zu load, %d silent, slowest %.0f ms%s\n", what, good, files[ext].size(), silent, worst, bad.c_str());
    };
    each(".vital", "presets", [&](const std::string& f) { return v.loadPreset(f, e); });
    v.init();
    each(".vitaltable", "wavetables", [&](const std::string& f) { return v.loadTable(0, f, e) && v.sound().table[0] == utf8(pathOf(f).stem()); });
    v.init();
    each(".vitallfo", "lfo shapes", [&](const std::string& f) { return v.loadShape(2, f, e) && v.sound().shape[2] == utf8(pathOf(f).stem()); });
    v.init();
    v.turn(v.find("Oscillator 1 Switch"), 0); v.turn(v.find("Sample Switch"), 1); v.tick();
    each(".wav", "samples", [&](const std::string& f) { return v.loadSample(f, e) && v.sound().sample == utf8(pathOf(f).stem()); });
    check(v.value(v.find("Sample Switch")) == 1, "a loaded sample leaves the options alone");

    v.init();
    check(v.connect(3, "lfo_1", "osc_1_level", e), "connects");
    check(v.sound().wire[3].source == "lfo_1" && v.sound().wire[3].target == "osc_1_level", "  and says so");
    const int amount = v.findSaved("modulation_4_amount");
    check(std::abs(v.value(amount) - .625f) < 1e-3, "  with some amount: " + v.text(amount));
    v.turn(amount, 1); v.tick();
    play(60, 2);
    double lo = 1e9, hi = 0;
    for (size_t i = 4800; i + 4800 < L.size(); i += 2400) { double s = 0; for (size_t k = 0; k < 2400; k++) s += L[i + k] * L[i + k]; lo = std::min(lo, s); hi = std::max(hi, s); }
    check(hi > lo * 3, "  and the loudness moves");
    check(v.connect(3, "", "", e) && v.sound().wire[3].source.empty(), "disconnects");

    v.init();
    const int cut = v.find("Volume");
    v.turn(cut, .5); const std::string s = v.save();
    v.init(); check(v.value(cut) != .5f, "starts over"); v.load(s, e); check(v.value(cut) == .5f, "keeps what was turned last, in what it saves");
    check(!v.load("{\"a\":1}", e) && !v.load("junk", e), "refuses junk");
    check(!v.load("{\"synth_version\":\"1.6.4\",\"settings\":{\"lfos\":[3]}}", e), "  of other kinds, too");
    { std::string t = v.save(); const size_t at = t.find("\"volume\":"); t.replace(at + 9, t.find_first_of(",}", at) - at - 9, "null"); check(v.load(t, e), "mends a lost number"); }

    Builtin own; Panel panel; Pages pages(v, own, panel, std::make_shared<Probe>());
    pages.build();
    printf("      message: '%s'\n      options without a page:", pages.message().c_str());
    for (auto& m : pages.missing()) printf(" [%s]", m.c_str());
    printf("\n");
    std::set<std::string> odd;
    for (size_t i = 0; i < v.options().size(); i++) for (double x : {0., .3, 1.}) if (const std::string t = v.say(int(i), x); t.size() > 12 && v.options()[i].choices.empty()) odd.insert(t);
    printf("      long words:"); for (auto& t : odd) printf(" [%s]", t.c_str()); printf("\n");
    printf(fails ? "%d FAILED\n" : "all fine\n", fails);
    fflush(stdout); _Exit(fails != 0);
}
