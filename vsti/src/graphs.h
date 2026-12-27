// Vital's graphs, each on a small tube of its own: a beam traces them, and their dots can be pulled.
#pragma once
#include "crt.h"
#include "panel.h"
#include "probe.h"
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Everything here is 0..1 from the bottom left.
struct Trace {
    struct Point { float x, y, light; };   // no light: on its way to there
    std::vector<Point> points;
    void line(const std::vector<float>& ys, float light = 1, float x0 = 0, float x1 = 1);  // evenly spread
    void to(float x, float y, float light) { points.push_back({x, y, light}); }
    void dot(float x, float y, float size, float light);
};

struct Graph {
    struct Dot { float x, y; bool small = false; };
    std::function<void(Trace&)> draw;
    std::function<std::vector<Dot>()> dots;
    std::function<void(int dot, float dx, float dy)> pull;
    std::function<void(int dot, float d)> roll;               // the wheel
    std::function<void(int dot, float x, float y)> twice;     // -1: beside them all
    std::function<void()> let;                                // done pulling
    std::function<bool()> lit;                                // whether it does anything now

    int held = -1;
    void touch(const Panel::Touch&);

private:
    float x_ = 0, y_ = 0;
    int nearest(float x, float y, float within) const;
};

// Bends the way from 0 to 1, as Vital does.
float bend(float t, float power);

class Tubes {
public:
    std::map<int, Graph> graphs;           // by the panel's number for their place
    void draw(const Panel& panel, int left, int winH, const CrtSettings& look, double dt);

private:
    struct Tube { Crt crt; int shows = -1; };
    std::vector<std::unique_ptr<Tube>> tubes_;
    std::vector<Beam> beam_;
};

// Asks the probe on a thread of its own. The latest question of each kind counts.
class Meter {
public:
    using Values = Probe::Values;
    explicit Meter(Probe& p) : p_(p), thread_([this] { work(); }) {}
    ~Meter();
    // The latest answer, which may still be one to an older question.
    std::vector<float> ask(const std::string& kind, size_t question, std::function<std::vector<float>(Probe&)> how);

private:
    struct Job { size_t asked = 0, answered = 0; std::function<std::vector<float>(Probe&)> how; std::vector<float> answer; };
    Probe& p_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::map<std::string, Job> jobs_;
    bool quit_ = false;
    std::thread thread_;
    void work();
};
