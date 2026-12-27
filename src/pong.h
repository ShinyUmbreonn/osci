// Pong, as strokes for the test generator: you on the left, the computer on the right.
#pragma once
#include "audio.h"
#include <random>
#include <string>
#include <vector>

class Pong {
public:
    static constexpr float W = .98f, H = .78f, Paddle = .13f;  // half the field, half a paddle
    void step(float dt, float you);  // you: where your paddle should be
    void strokes(std::vector<std::vector<Frame>>& out) const;
    int pitch() const { return blip_ > 0 ? times_ : 1; }        // loops per 1/60 s: the sound of a hit
    int score(int side) const { return score_[side]; }
private:
    float x_ = 0, y_ = 0, vx_ = 0, vy_ = 0, left_ = 0, right_ = 0;
    float wait_ = 1.2f, aim_ = 0, blip_ = 0, over_ = 0;
    int score_[2]{}, times_ = 1, serve_ = 1;
    std::minstd_rand dice_{std::random_device{}()};
    float random(float a, float b) { return std::uniform_real_distribution<float>(a, b)(dice_); }
    void sound(int times, float seconds) { times_ = times; blip_ = seconds; }
};
