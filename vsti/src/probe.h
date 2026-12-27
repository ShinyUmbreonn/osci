// A second Vital that nobody hears. What the graphs show is measured on it: a test signal goes in with
// the same options as the real one's, and what comes out is looked at.
#pragma once
#include "engine.h"
#include <map>
#include <string>
#include <vector>

class Probe {
public:
    static constexpr int Points = 256;     // of every curve
    static constexpr float Low = 8, High = 136;  // the keys that a response spans

    // On main, before anything else, and again when the wavetables changed.
    bool load(const std::string& plain, const std::string& sound, std::string& error);

    // From one thread. By the real one's options, 0..1. Empty: not now.
    using Values = std::vector<float>;
    std::vector<float> wave(const Values& v, int osc, float frame);  // one period, full scale is 1
    std::vector<float> response(const Values& v, const std::string& of);     // dB over keys. of: "Filter 1", "EQ", "Delay" and so on
    std::vector<float> through(const Values& v);                     // the distortion: in, out, in, out...

private:
    Engine e_;
    bool open_ = false;
    int id_ = 0;
    std::map<std::string, std::vector<float>> plain_;  // what comes out with nothing in the way
    std::vector<float> run(Engine::In& in, int key, size_t skip, size_t take);
    void set(Engine::In& in, const std::string& option, float v) const;
    void copy(Engine::In& in, const Values& v, const std::string& from) const;
    std::vector<float> spectrum(Engine::In& in);
};
