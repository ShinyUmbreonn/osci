// A 3D model as a sound, and nothing else: the beam walks along all its edges and back to where it
// began, many times a second. That loop is what you hear. It keeps to what ordinary audio can
// carry, so it draws the same from any file or sound card.
#pragma once
#include "morph.h"
#include <atomic>
#include <cstdint>
#include <vector>

class Wire {
public:
    std::atomic<float> pitch{.5f};        // knob: the middle suits the model, two octaves either way
    std::atomic<float> spin{0};           // turns per second
    std::atomic<float> tilt{0};           // radians
    std::atomic<bool> solid{true};        // leaves out the back
    void set(const std::vector<Edge>& model);
    void like(const Wire& other);         // same model and settings, from the start
    bool empty() const { return edges_.empty(); }
    float hertz() const { return hertz(pitch); }  // loops per second
    float hertz(float knob) const;
    void turn(double to) { turn_ = to; }
    double turned() const { return turn_; }
    // Appends one loop at this rate.
    void loop(double rate, std::vector<Frame>& out, double hertz = 0);

private:
    struct Side { Dot n[2]; int a, b, faces; float weight, length; };
    struct Step { int to, edge; };        // edge -1: across, where no edge leads
    std::vector<Dot> points_;
    std::vector<Side> edges_;
    std::vector<int> first_, near_;       // the edges at each point
    std::vector<Step> steps_;
    std::vector<int> passes_;             // of each edge, per loop
    std::vector<uint8_t> hidden_, was_;
    int start_ = -1;
    bool routed_ = false, begun_ = false;
    std::atomic<float> natural_{60};
    float fit_ = 1;
    bool flat_ = false;                   // a picture
    double turn_ = 0, carry_ = 0;
    Frame last_{0, 0};
    void thin();
    void look(float ca, float sa, float ct, float st);
    void route();
    Dot show(Dot d, float ca, float sa, float ct, float st) const;
};

// Writes the model as a sound file, 384 kHz for the details; at 48 kHz it still draws. If it turns, for whole turns where that isn't too long.
bool saveWire(const Wire& like, const std::string& to, std::string& error);
