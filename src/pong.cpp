#include "pong.h"
#include <algorithm>
#include <cmath>

static constexpr float Ball = .022f, Win = 11;

void Pong::step(float dt, float you) {
    blip_ -= dt;
    left_ = std::clamp(you, -H + Paddle, H - Paddle);
    // The computer follows the ball at a limited speed, and not quite to the middle.
    const float target = vx_ > 0 ? y_ + aim_ : 0, reach = (vx_ > 0 ? 1.05f : .5f) * dt;
    right_ = std::clamp(right_ + std::clamp(target - right_, -reach, reach), -H + Paddle, H - Paddle);
    if (over_ > 0) {
        if ((over_ -= dt) <= 0) score_[0] = score_[1] = 0, wait_ = 1;
        return;
    }
    if (wait_ > 0) {
        if ((wait_ -= dt) <= 0) vx_ = .95f * float(serve_), vy_ = random(-.6f, .6f), aim_ = random(-.1f, .1f);
        return;
    }
    x_ += vx_ * dt;
    y_ += vy_ * dt;
    if (std::abs(y_) > H - Ball && y_ * vy_ > 0) {
        y_ = std::copysign(2 * (H - Ball) - std::abs(y_), y_);
        vy_ = -vy_;
        sound(2, .05f);
    }
    const float side = vx_ > 0 ? 1.f : -1.f, paddle = side > 0 ? right_ : left_, face = W - .05f - Ball;
    if (x_ * side >= face && (x_ - vx_ * dt) * side < face) {
        // where it crossed the paddle's face, not where it ended up
        const float at = y_ - vy_ * (x_ * side - face) / std::abs(vx_), off = (at - paddle) / (Paddle + Ball);
        if (std::abs(off) <= 1) {
            const float speed = std::min(std::abs(vx_) * 1.06f, 2.6f);
            x_ = face * side;
            vx_ = -side * speed;
            vy_ = std::clamp(vy_ * .25f + off * speed * .95f, -2.f, 2.f);
            aim_ = random(-.115f, .115f);
            sound(4, .07f);
        }
    }
    if (std::abs(x_) > .99f - Ball) {
        const int won = x_ > 0 ? 0 : 1;
        serve_ = won ? -1 : 1;  // towards whoever missed
        x_ = y_ = vx_ = vy_ = 0;
        wait_ = 1;
        sound(3, .35f);
        if (float(++score_[won]) >= Win) over_ = 3.5f;
    }
}

void Pong::strokes(std::vector<std::vector<Frame>>& out) const {
    out.clear();
    for (int i = 0; i < 7; i++) {
        const float y = H - .08f - float(i) * (2 * H - .16f - .1f) / 6;
        out.push_back({{0, y}, {0, y - .1f}});
    }
    // Once around the field from below the net, so that the jumps are short.
    out.push_back({{0, -H}, {W, -H}});
    out.push_back({{W - .05f, right_ - Paddle}, {W - .05f, right_ + Paddle}});
    out.push_back({{W, H}, {-W, H}});
    out.push_back({{-W + .05f, left_ + Paddle}, {-W + .05f, left_ - Paddle}});
    out.push_back({{-W, -H}, {0, -H}});
    if (over_ <= 0 && (wait_ <= 0 || std::fmod(wait_, .3f) < .2f)) {
        const float b = Ball;
        out.push_back({{x_ - b, y_ - b}, {x_ + b, y_ - b}, {x_ + b, y_ + b}, {x_ - b, y_ + b}, {x_ - b, y_ - b}, {x_ + b, y_ + b}});
    }
    // digits on a grid one wide and two high
    static const std::vector<std::pair<float, float>> digit[] = {
        {{0, 0}, {1, 0}, {1, 2}, {0, 2}, {0, 0}}, {{.5f, 0}, {.5f, 2}}, {{0, 2}, {1, 2}, {1, 1}, {0, 1}, {0, 0}, {1, 0}},
        {{0, 2}, {1, 2}, {1, 1}, {0, 1}, {1, 1}, {1, 0}, {0, 0}}, {{0, 2}, {0, 1}, {1, 1}, {1, 2}, {1, 0}},
        {{1, 2}, {0, 2}, {0, 1}, {1, 1}, {1, 0}, {0, 0}}, {{1, 2}, {0, 2}, {0, 0}, {1, 0}, {1, 1}, {0, 1}}, {{0, 2}, {1, 2}, {1, 0}},
        {{0, 1}, {0, 2}, {1, 2}, {1, 0}, {0, 0}, {0, 1}, {1, 1}}, {{1, 1}, {0, 1}, {0, 2}, {1, 2}, {1, 0}, {0, 0}}};
    for (int s = 0; s < 2; s++) {
        if (over_ > 0 && float(score_[s]) >= Win && std::fmod(over_, .5f) < .2f) continue;  // the winner's blinks
        const std::string n = std::to_string(score_[s]);
        for (size_t i = 0; i < n.size(); i++) {
            const float x = (s ? .3f : -.3f) - .045f + (float(i) - float(n.size() - 1) / 2) * .14f;
            std::vector<Frame> k;
            for (auto& [u, v] : digit[n[i] - '0']) k.push_back({x + u * .09f, H - .3f + v * .09f});
            out.push_back(std::move(k));
        }
    }
}
