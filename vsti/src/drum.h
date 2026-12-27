// The noise channel of the NES: a shift register of 15 bits, 16 speeds, 16 steps of volume.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

class DrumSound {
public:
    enum Knob { Mode, Pitch, Slide, Volume, Decay, Keys, Channels, Knobs };
    static constexpr int Slides = 9, Most = 8;
    void start(double rate);
    void use(const std::atomic<float>* values) { v_ = values; }
    void on(int key, float velocity);
    void quiet() { for (Hit& h : hits_) h.lives = false; }
    bool process(float* l, float* r, uint32_t n);   // adds

    static float clock(int pitch);         // how often the register shifts, in Hz
    static float length(int decay) { return 15 * float(decay + 1) / 240; }
    // The beginning of a hit, for a picture.
    static std::vector<float> hit(const std::atomic<float>* values, double rate, double secs);

private:
    struct Hit {
        bool lives = false;
        uint16_t bits = 1;
        bool metal = false;
        int pitch = 0, slide = 0, decay = 0, volume = 0;
        uint32_t samples = 0;
        double left = 0;                   // of the processor's clock until the register shifts
    };
    const std::atomic<float>* v_ = nullptr;
    double rate_ = 48000;
    std::array<Hit, Most> hits_{};
    uint16_t seed_ = 1;
    float high_ = 0, low_ = 0;
    int choice(Knob k, int of) const { return int(v_[k] * float(of - 1) + .5f); }
};
