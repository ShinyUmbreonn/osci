// A pipe organ. Every pipe is a wave of its own, made from the partials its kind has, that speaks,
// drifts, shares its wind with the others and stands somewhere in the church.
#pragma once
#include "room.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

struct Tone;                               // what its pipes sound like
struct Stop {
    enum Division { Great, Swell, Choir, Solo, Pedal, Divisions } division;
    enum Sort { Principals, Flutes, Strings, Reeds } sort;
    const char* key;                       // in saved projects
    std::string shown;                     // for the host
    const char* label;
    const Tone* tone;
    std::vector<int> ranks;                // semitones above the key
    float gain;
    bool on = false;                       // to begin with
    bool mixture = false;                  // the pitches of these fall back where they would get too high
    float cents = 0;                       // beside the others; of two equal ranks only the second
    int family = 0;                        // the number of its tone
};
const std::vector<Stop>& stops();

class OrganSound {
public:
    // Its knobs. After them two for every stop: pulled, and how loud.
    enum Knob { Level, Box, Tremulant, TremSpeed, TremDepth, Speech, Wind, Drift, Split, Low, RoomMix, RoomTime, RoomSize, Knobs };
    void start(double rate);               // not while playing
    void use(const std::atomic<float>* values) { v_ = values; }
    void on(int key);
    void off(int key);
    void controller(int number, int value);
    void bend(float semitones) { bend_ = semitones; }
    void quiet();                          // lets go of every key
    bool process(float* l, float* r, uint32_t n);   // adds
    // One turn of the lowest pipe that sounds, as the stops are pulled: for a picture.
    static std::vector<float> wave(const std::atomic<float>* values, int points);
    static float seconds(float v);         // how long the room rings

private:
    static constexpr int Most = 2048, Chunk = 32;
    struct Pipe {
        const float *steady = nullptr, *onset = nullptr;
        uint32_t at = 0, apart = 0;        // turns; how far the right ear hears behind the left one
        double step = 0;                   // turns per sample
        float left = 0, right = 0;
        float e1 = 0, e2 = 0, rise = 0, fall = 0;
        float speaks = 0, settle = 0;      // from the onset to the steady wave
        float wander = 0, own = 0;         // pitch: drifting, and how well it was tuned
        float chiff = 0, low = 0, band = 0, f = 0, puff = 0;
        uint32_t seed = 1;
        int stop = -1, key = 0;
        bool held = false;
    };
    const std::atomic<float>* v_ = nullptr;
    double rate_ = 48000;
    std::vector<Pipe> pipes_ = std::vector<Pipe>(Most);
    std::array<int, 128> down_{};          // how often each key is held
    std::array<bool, 128> kept_{};         // by the sustain pedal
    std::array<std::array<bool, 128>, 160> sounds_{};   // stop, key
    bool pedal_ = false;
    float bend_ = 0, foot_ = 1;            // the foot: controller 11 closes the swell box
    uint32_t count_ = 1;
    size_t next_ = 0;                      // where to look for a silent pipe
    double tremble_ = 0;
    float air_ = 0, flow_ = 0, share_ = 1, box_ = 1, dull_[2]{}, hiss_[2]{}, out_ = 0;
    uint32_t noise_ = 77;
    Room room_;
    int rings_ = 0;                        // samples until the room is silent
    std::vector<float> busL_[3], busR_[3]; // great, what the swell box holds, pedal

    bool wants(const Stop&, size_t i, int key) const;
    void check(int key);                   // starts and stops the pipes of a key
    void speak(size_t stop, int key);
    void render(Pipe&, float* l, float* r, int n, float pitch, float loud);
};
