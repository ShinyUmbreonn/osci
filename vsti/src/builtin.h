// The instruments that need nothing installed, and which instrument plays: Vital is one of three.
#pragma once
#include "drum.h"
#include "organ.h"
#include <atomic>
#include <clap/clap.h>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct Control {
    std::string key, shown;                // in saved projects; for the host
    float def = 0;                         // all of them go from 0 to 1
    int choices = 0;                       // 2 and more: a list or a switch
    bool centred = false;
    std::function<std::string(float)> say;
};

class Builtin {
public:
    enum Voice { Vital, Organ, Drum, Voices };
    Builtin();
    const std::vector<Control>& controls() const { return controls_; }
    int find(const std::string& shown) const;  // -1: there is none
    float value(int i) const { return values_[size_t(i)].load(std::memory_order_relaxed); }
    const std::atomic<float>* values() const { return values_.data(); }
    int voice() const { return int(value(0) * (Voices - 1) + .5f); }
    void turn(int i, float v);             // panel
    void play(int voice) { turn(0, float(voice) / (Voices - 1)); }
    void change(int i, float v);           // the host turned it

    // Main.
    void tick();
    std::function<void(int, float)> turned;    // on the panel
    std::string save() const;
    void load(const std::string&);
    void activate(double rate);

    // Audio. Adds to what is there; false: silent.
    bool process(float* l, float* r, uint32_t n, const std::vector<clap_event_note>& notes, const std::vector<clap_event_midi>& midi);

private:
    std::vector<Control> controls_;
    std::vector<std::atomic<float>> values_;
    std::vector<std::atomic<double>> touched_;
    std::mutex lock_;                      // never taken by audio
    std::vector<std::pair<int, float>> turned_;
    OrganSound organ_;
    DrumSound drum_;
    int was_ = -1;
    void add(Control c) { controls_.push_back(std::move(c)); }
};
