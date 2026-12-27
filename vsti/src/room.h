// The church: eight long echoes feeding each other, duller with every turn.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

class Room {
    static constexpr int Lines = 8;
    struct Line { std::vector<float> m; int at = 0; float low = 0, gain = 0, damp = 0; };
    std::array<Line, Lines> line_;
    struct Pass { std::vector<float> m; int at = 0; float run(float x) { float& o = m[size_t(at)]; const float y = o - .62f * x; o = x + .62f * y; at = (at + 1) % int(m.size()); return y; } };
    std::array<Pass, 4> pass_[2];
    std::vector<float> wait_[2];
    int waitAt_ = 0;
    double rate_ = 48000;
    float size_ = -1, time_ = -1;

public:
    void start(double rate) {
        rate_ = rate;
        size_ = time_ = -1;
        static constexpr int ap[2][4] = {{211, 158, 561, 410}, {223, 149, 587, 397}};
        for (int c = 0; c < 2; c++)
            for (size_t i = 0; i < 4; i++) pass_[c][i].m.assign(size_t(std::max(1., ap[c][i] * rate / 48000)), 0), pass_[c][i].at = 0;
        // Room for the largest: nothing may be allocated while it plays.
        for (Line& l : line_) l.m.reserve(size_t(.15 * rate) + 2);
        for (auto& w : wait_) w.reserve(size_t(.04 * rate) + 2);
    }
    void set(float size, float seconds) {  // size 0..1; a new one starts silent
        if (size != size_) {
            size_ = size;
            time_ = -1;
            static constexpr float ms[Lines] = {31.7f, 37.1f, 41.9f, 47.3f, 53.9f, 60.7f, 68.3f, 77.9f};
            for (size_t i = 0; i < Lines; i++) line_[i].m.assign(size_t(ms[i] * (.45f + 1.35f * size) * .001 * rate_) | 1, 0), line_[i].at = 0, line_[i].low = 0;
            for (auto& w : wait_) w.assign(size_t((.004 + .03 * size) * rate_) + 1, 0);
            waitAt_ = 0;
        }
        if (seconds != time_) {
            time_ = seconds;
            for (Line& l : line_) {
                const float t = float(double(l.m.size()) / rate_);
                l.gain = std::pow(10.f, -3 * t / seconds);
                // High up it rings less than half as long.
                const float high = std::pow(10.f, -3 * t / (seconds * .42f)) / l.gain;
                l.damp = 1 - std::clamp((1 - high) * .75f, 0.f, .9f);
            }
        }
    }
    void run(const float* inL, const float* inR, float* l, float* r, int n, float wet) {  // adds
        for (int i = 0; i < n; i++) {
            float x[2] = {inL[i], inR[i]};
            for (int c = 0; c < 2; c++) {
                std::swap(x[c], wait_[c][size_t(waitAt_)]);
                for (Pass& p : pass_[c]) x[c] = p.run(x[c]);
            }
            waitAt_ = (waitAt_ + 1) % int(wait_[0].size());
            float o[Lines];
            for (size_t k = 0; k < Lines; k++) {
                Line& d = line_[k];
                d.low += (d.m[size_t(d.at)] - d.low) * d.damp;
                o[k] = d.low * d.gain;
            }
            l[i] += wet * (o[0] - o[2] + o[4] - o[6] + .5f * (o[1] - o[5]));
            r[i] += wet * (o[1] - o[3] + o[5] - o[7] + .5f * (o[2] - o[6]));
            for (int s = 1; s < Lines; s *= 2)
                for (int a = 0; a < Lines; a += 2 * s)
                    for (int b = a; b < a + s; b++) { const float p = o[b], q = o[b + s]; o[b] = p + q; o[b + s] = p - q; }
            for (size_t k = 0; k < Lines; k++) {
                Line& d = line_[k];
                d.m[size_t(d.at)] = o[k] * .35355339f + x[k & 1] * .35f;
                if (++d.at == int(d.m.size())) d.at = 0;
            }
        }
    }
};
