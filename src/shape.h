// span: the seconds of signal in b, which is not quite the time since the last frame.
// What happens to the beam between the amplifiers and the plates in the other display modes.
#pragma once
#include "generator.h"
#include <vector>

// Triggered time base: X becomes a ramp and the channels are drawn against it.
class Sweep {
public:
    // In: x = left, y = right, in divisions. Out: one trace (their mean) or two, one above the other.
    void run(std::vector<Beam>& b, double span, float secPerDiv, bool dual, float posY);
private:
    float last_ = 0;            // trigger signal, one point ago
    float t_ = -1;              // divisions into the sweep; < 0: waiting for a trigger
    float peakL_ = 0, peakR_ = 0, peakT_ = 0;
    bool armed_ = false;
    double wait_ = 0;
    Beam end_[2]{};             // where each trace left off
    std::vector<Beam> out_, trace_[2];
};

// Experimental: loudness (followed within 20 us, or a line drawn there and back splits in two) pushes the beam out of the screen, and the
// resulting wire figure is turned and drawn in perspective.
class Relief {
public:
    float yaw = 0, pitch = .45f;
    void run(std::vector<Beam>& b, double span, float depth, float spin);
private:
    float env_ = 0, mean_ = 0;
};
