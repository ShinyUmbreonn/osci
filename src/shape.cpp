#include "shape.h"
#include <algorithm>
#include <cmath>

void Sweep::run(std::vector<Beam>& b, double span, float secPerDiv, bool dual, float posY) {
    if (b.empty()) return;
    const float h = float(span / double(b.size())), step = h / secPerDiv, fall = std::exp(-h / .3f);
    const int traces = dual ? 2 : 1;
    const float scale = dual ? .5f : 1, off[2] = {dual ? 2.f : 0.f, -2.f};
    out_.clear();
    for (auto& t : trace_) t.clear();
    // Traces are drawn one after the other, with the beam off on the way.
    auto flush = [&] {
        for (int k = 0; k < traces; k++) {
            if (trace_[k].empty()) continue;
            Beam from = end_[k];
            from.current = 0;
            out_.push_back(from);
            out_.insert(out_.end(), trace_[k].begin(), trace_[k].end());
            end_[k] = trace_[k].back();
            trace_[k].clear();
        }
    };
    for (Beam& p : b) {
        bool first = false;
        p.y -= posY;
        peakL_ = std::max(peakL_ * fall, std::abs(p.x));
        peakR_ = std::max(peakR_ * fall, std::abs(p.y));
        // Trigger on what is shown: the left channel (the right, if that is silent) or the mean.
        const bool left = peakL_ > .05f * peakR_;
        const float v = !dual ? (p.x + p.y) / 2 : left ? p.x : p.y;
        peakT_ = std::max(peakT_ * fall, std::abs(v));
        if (t_ < 0) {
            const float dip = .3f * peakT_;
            // Rising through zero after a clear dip.
            if (v < -dip) armed_ = true;
            wait_ += h;
            if ((armed_ && v >= 0) || wait_ > .05) {  // or run free
                // start between two points, where the crossing really was
                t_ = armed_ && v > last_ && last_ < 0 ? step * v / (v - last_) : 0;
                armed_ = false;
                first = true;
            }
        }
        last_ = v;
        if (t_ < 0) continue;
        const float y[2] = {dual ? p.x : (p.x + p.y) / 2, p.y};
        for (int k = 0; k < traces; k++) {
            Beam q{t_ - 5, std::clamp(y[k] * scale + off[k] + posY, -30.f, 30.f), p.age, p.current};
            if (first) end_[k] = q;
            trace_[k].push_back(q);
        }
        t_ += step;
        if (t_ > 10) {
            flush();
            t_ = -1;
            wait_ = 0;
        }
    }
    flush();
    // The screen shares the frame's energy among the points it is given.
    const float share = float(out_.size()) / float(b.size() * size_t(traces));
    for (Beam& q : out_) q.current *= share;
    b.swap(out_);
}

void Relief::run(std::vector<Beam>& b, double span, float depth, float spin) {
    if (b.empty()) return;
    const float h = float(span / double(b.size())), fast = 1 - std::exp(-h / .00002f), slow = 1 - std::exp(-h / .5f);
    yaw = std::remainder(yaw + spin * float(span), 2 * float(M_PI));
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    constexpr float Eye = 16;
    for (Beam& p : b) {
        env_ += (std::hypot(p.x, p.y) - env_) * fast;
        mean_ += (env_ - mean_) * slow;
        const float z = std::clamp(depth * (env_ - mean_), -8.f, 8.f);
        const float x1 = p.x * cy + z * sy, z1 = z * cy - p.x * sy;
        const float y2 = p.y * cp - z1 * sp, z2 = p.y * sp + z1 * cp;
        const float s = Eye / std::max(Eye - z2, 4.f);
        p.x = std::clamp(x1 * s, -30.f, 30.f);
        p.y = std::clamp(y2 * s, -30.f, 30.f);
    }
}
