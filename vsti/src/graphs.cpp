#include "graphs.h"
#include <algorithm>
#include <chrono>
#include <cmath>

float bend(float t, float power) { return std::abs(power) < .01f ? t : std::expm1(power * t) / std::expm1(power); }

void Trace::line(const std::vector<float>& ys, float light, float x0, float x1) {
    for (size_t i = 0; i < ys.size(); i++) to(x0 + (x1 - x0) * float(i) / float(std::max<size_t>(1, ys.size() - 1)), ys[i], i ? light : 0);
}
void Trace::dot(float x, float y, float size, float light) {  // size in divisions, so mark it as such
    points.push_back({x, y, 0});
    points.push_back({size, light, -1});
}

// --- pulling

int Graph::nearest(float x, float y, float within) const {
    int best = -1;
    if (!dots) return best;
    const std::vector<Dot> d = dots();
    for (size_t i = 0; i < d.size(); i++) {
        const float r = std::hypot(d[i].x - x, (d[i].y - y) * .6f) + (d[i].small ? .02f : 0);
        if (r < within) within = r, best = int(i);
    }
    return best;
}

static constexpr float Edge = .06f;        // of the glass, around the picture
static float inside(float v) { return (v - Edge) / (1 - 2 * Edge); }

void Graph::touch(const Panel::Touch& t) {
    using T = Panel::Touch;
    const float x = inside(t.x), y = inside(t.y);
    switch (t.what) {
    case T::Press: held = nearest(x, y, 9); break;
    case T::Twice: held = -1; if (twice) twice(nearest(x, y, .06f), std::clamp(x, 0.f, 1.f), std::clamp(y, 0.f, 1.f)); return;
    case T::Drag: if (held >= 0 && pull) pull(held, (x - x_) * (t.fine ? .15f : 1), (y - y_) * (t.fine ? .15f : 1)); break;
    case T::Release: if (held >= 0 && let) let(); held = -1; return;
    case T::Wheel: if (roll) if (const int i = nearest(x, y, 9); i >= 0) roll(i, t.d * (t.fine ? .004f : .025f)); return;
    }
    x_ = x; y_ = y;
}

// --- tubes

void Tubes::draw(const Panel& panel, int left, int winH, const CrtSettings& look, double dt) {
    size_t n = 0;
    for (const Panel::Place& at : panel.areas()) {
        const auto it = graphs.find(at.id);
        if (it == graphs.end()) continue;
        if (n == tubes_.size()) tubes_.push_back(std::make_unique<Tube>()), tubes_.back()->crt.init();
        Tube& tube = *tubes_[n++];
        Crt& crt = tube.crt;
        const float unit = float(panel.width()) / Panel::W * 30 * 1.07f;  // pixels in a division
        crt.halfW = std::max(1.f, float(at.w) / 2 / unit);
        crt.halfH = std::max(1.f, float(at.h) / 2 / unit);
        crt.resize(at.w, at.h);
        if (tube.shows != at.id) crt.erase(), tube.shows = at.id;

        const Graph& g = it->second;
        Trace t;
        g.draw(t);
        const bool lit = !g.lit || g.lit();
        if (g.dots) {
            const std::vector<Graph::Dot> d = g.dots();
            for (size_t i = 0; i < d.size(); i++) t.dot(d[i].x, d[i].y, d[i].small ? .055f : .1f, int(i) == g.held ? 2.f : 1.f);
        }
        // Equal charge on every bit of the way, whatever its length.
        const auto X = [&](float x) { return (Edge + (1 - 2 * Edge) * x) * 2 * crt.halfW * 1.07f - crt.halfW * 1.07f; };
        const auto Y = [&](float y) { return (Edge + (1 - 2 * Edge) * std::clamp(y, -.04f, 1.04f)) * 2 * crt.halfH * 1.07f - crt.halfH * 1.07f; };
        beam_.clear();
        float px = 0, py = 0;
        const auto go = [&](float x, float y, float light) {
            beam_.push_back({x, y, 0, light * std::hypot(x - px, y - py)});
            px = x; py = y;
        };
        for (const Trace::Point& p : t.points) {
            const float dim = lit ? 1 : .3f;
            if (p.light >= 0) { go(X(p.x), Y(p.y), p.light * dim); continue; }
            const float cx = px, cy = py;  // a dot around where the beam is
            for (float r = p.x; r > .02f; r -= .045f)
                for (int k = 0; k <= 12; k++) go(cx + r * std::cos(float(k) * .5236f), cy + r * std::sin(float(k) * .5236f), k ? p.y * 1.3f * dim : 0);
        }
        for (Beam& b : beam_) b.current *= float(beam_.size()) * .22f;
        CrtSettings s = look;
        s.singleEnded = s.burn = s.store = false;
        s.tube = LawBox;
        s.intensity = .5f; s.focus = s.astig = .5f; s.rotation = s.persistence = s.bend = 0;
        s.bright = 1;
        crt.step(beam_, float(dt), s);
        crt.draw(0, left + at.x, winH - at.y - at.h, at.w, at.h, s, false);
    }
}

// --- measuring

std::vector<float> Meter::ask(const std::string& kind, size_t question, std::function<std::vector<float>(Probe&)> how) {
    question |= 1;  // never nothing
    std::lock_guard g(lock_);
    Job& j = jobs_[kind];
    if (j.asked != question) j.asked = question, j.how = std::move(how), wake_.notify_one();
    return j.answer;
}

void Meter::work() {
    std::unique_lock g(lock_);
    while (!quit_) {
        auto it = std::find_if(jobs_.begin(), jobs_.end(), [](auto& j) { return j.second.asked != j.second.answered; });
        if (it == jobs_.end()) { wake_.wait(g); continue; }
        const size_t question = it->second.asked;
        const auto how = it->second.how;
        g.unlock();
        std::vector<float> a = how(p_);
        g.lock();
        if (a.empty()) { wake_.wait_for(g, std::chrono::milliseconds(50)); continue; }  // the probe is busy or not there yet
        it->second.answer = std::move(a);
        it->second.answered = question;
    }
}

Meter::~Meter() {
    { std::lock_guard g(lock_); quit_ = true; }
    wake_.notify_one();
    thread_.join();
}
