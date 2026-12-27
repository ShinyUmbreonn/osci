// Signal path between the input jack and the deflection plates:
// test generator, coupling, band-limited interpolation, amplifier bandwidth.
#pragma once
#include "audio.h"
#include "pong.h"
#include "wire.h"
#include <atomic>
#include <mutex>
#include <vector>

struct Beam { float x, y, age, current; };  // divisions, seconds before frame end, relative current

class Generator {
public:
    static constexpr int Rate = 192000;
    // The beam's rate. A model has details worth more than the usual one.
    static int rate(int which) { return which == Model ? 4 * Rate : Rate; }
    static const char* const Names[];
    static const int Count;
    static constexpr int Draw = 5;  // the pattern that traces setDrawing()'s strokes
    static constexpr int Game = 6;  // Pong
    static constexpr int Model = 7; // traces setModel()'s edges; the plug-in has no way to open one
    std::atomic<float> paddle{0};    // yours, in signal units
    void render(int which, double dt, std::vector<Frame>& out);
    // Strokes in signal units; may be called while another thread renders.
    void setDrawing(const std::vector<std::vector<Frame>>& strokes);
    void setModel(const std::vector<Edge>& m) { std::lock_guard g(lock_); wire.set(m); }
    bool hasModel() { std::lock_guard g(lock_); return !wire.empty(); }
    void likeModel(Wire& copy) { std::lock_guard g(lock_); copy.like(wire); copy.turn(wire.turned()); }
    Wire wire;                       // its knobs may be turned at any time
    std::vector<Frame> loop() { std::lock_guard g(lock_); return loop_; }
private:
    std::mutex lock_;
    std::vector<Frame> loop_;  // one 60 Hz pass over the drawing
    size_t at_ = 0;
    Pong pong_;
    std::vector<Frame> game_;  // the pass being played
    std::vector<std::vector<Frame>> lines_;
    size_t gameAt_ = 0;
    std::vector<Frame> around_;  // once around the model
    size_t aroundAt_ = 0;
    int passes_ = 0;
    double t_ = 0, carry_ = 0;
};

struct AmpSettings {
    float divPerUnit = 4;   // deflection for a full-scale signal
    float posX = 0, posY = 0;
    float bandwidth = 1e6;  // Hz, -3 dB
    bool ac = false, invX = false, invY = false, swap = false, midSide = false;
    bool joins = false;     // leave the beam on between the strokes of a drawing
};

// The input that puts an undistorted beam at (x, y) divisions.
Frame inputFor(float x, float y, const AmpSettings&);

class Amplifier {
public:
    Amplifier();
    // Appends upsampled beam positions to out; T is the frame duration.
    void run(const std::vector<Frame>& in, int rate, double T, const AmpSettings&, std::vector<Beam>& out);
private:
    static constexpr int Taps = 24, Hist = 32;
    int factor_ = 0;
    std::vector<float> kernel_;
    float hx_[Hist * 2]{}, hy_[Hist * 2]{}, hz_[Hist * 2]{};
    int pos_ = 0;
    double dcX_ = 0, dcY_ = 0;
    float lx_ = 0, ly_ = 0;
    void design(int factor);
};
