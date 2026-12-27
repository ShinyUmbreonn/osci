#include "drum.h"
#include <algorithm>
#include <cmath>

static constexpr double Clock = 1789773;   // of the processor, in Hz (NTSC)
// Its clocks between two shifts, from the lowest noise to the highest.
static constexpr int periods[16] = {4068, 2034, 1016, 762, 508, 380, 254, 202, 160, 128, 96, 64, 32, 16, 8, 4};

float DrumSound::clock(int pitch) { return float(Clock / periods[std::clamp(pitch, 0, 15)]); }

static void shift(uint16_t& b, bool metal) {
    const int in = (b ^ (b >> (metal ? 6 : 1))) & 1;
    b = uint16_t(b >> 1 | in << 14);
}

// The usual drums, as games made them out of nothing else.
struct Drum { int key; bool metal; int pitch, slide, decay; };
static constexpr Drum kit[] = {
    {35, false, 7, -2, 2}, {36, false, 8, -2, 2}, {37, false, 12, 0, 0}, {38, false, 10, 0, 3}, {39, false, 9, 0, 2}, {40, false, 11, -1, 3},
    {41, false, 4, -1, 3}, {43, false, 5, -1, 3}, {45, false, 6, -1, 3}, {47, false, 7, -1, 3}, {48, false, 8, -1, 3}, {50, false, 9, -1, 3},
    {42, false, 14, 0, 0}, {44, false, 13, 0, 0}, {46, false, 14, 0, 5}, {49, false, 12, 0, 12}, {52, false, 11, 0, 12}, {55, false, 13, 0, 7}, {57, false, 11, 0, 14},
    {51, true, 15, 0, 4}, {53, true, 14, 0, 5}, {54, false, 15, 0, 2}, {56, true, 12, 0, 2}, {58, true, 9, 0, 6}, {59, true, 15, 0, 6}};

void DrumSound::start(double rate) { rate_ = rate; hits_ = {}; seed_ = 1; high_ = low_ = 0; }

void DrumSound::on(int key, float velocity) {
    Hit* h = &hits_[0];
    if (choice(Channels, 2)) {
        for (Hit& q : hits_) {
            if (!q.lives) { h = &q; break; }
            if (q.samples > h->samples) h = &q;
        }
    } else quiet();                        // there is one: the new one cuts off the old
    *h = {};
    h->metal = choice(Mode, 2);
    h->pitch = choice(Pitch, 16);
    h->slide = choice(Slide, Slides) - Slides / 2;
    h->decay = choice(Decay, 16);
    const auto* drum = std::find_if(std::begin(kit), std::end(kit), [&](const Drum& d) { return d.key == key; });
    if (!choice(Keys, 2) && drum != std::end(kit)) {
        h->metal = drum->metal; h->pitch = drum->pitch; h->slide = drum->slide; h->decay = drum->decay;
    } else h->pitch = std::clamp(h->pitch + key - 60, 0, 15);
    const float loud = float(choice(Volume, 16)) * std::clamp(velocity, 0.f, 1.f);
    h->volume = int(std::ceil(loud - 1e-4f));
    // The register never stops in there. The short loop starts the same, or its note would change.
    for (int i = 0; i < 977; i++) shift(seed_, false);
    h->bits = h->metal ? 1 : seed_;
    h->lives = h->volume > 0;
}

bool DrumSound::process(float* l, float* r, uint32_t n) {
    const double each = Clock / rate_;
    // What comes after it in the console: no direct current, less above 14 kHz.
    const float a = float(1 - std::exp(-6.283185307 * 37 / rate_)), b = float(1 - std::exp(-6.283185307 * 14000 / rate_));
    bool any = std::abs(high_) > 1e-5f || std::abs(low_) > 1e-5f;
    for (const Hit& h : hits_) any |= h.lives;
    if (!any) { high_ = low_ = 0; return false; }
    for (uint32_t i = 0; i < n; i++) {
        float sum = 0;
        for (Hit& h : hits_) {
            if (!h.lives) continue;
            const double t = h.samples++ / rate_;
            const int step = 15 - int(t * 240) / (h.decay + 1);        // its envelope
            if (step <= 0) { h.lives = false; continue; }
            const int volume = (step * h.volume + 14) / 15;
            const int period = periods[std::clamp(h.pitch + h.slide * int(t * 60), 0, 15)];  // games did this once a picture
            // All that it puts out in the time of this sample.
            double todo = each, on = 0;
            while (todo > 0) {
                if (h.left <= 0) shift(h.bits, h.metal), h.left += period;
                const double d = std::min(todo, h.left);
                if (!(h.bits & 1)) on += d;
                h.left -= d; todo -= d;
            }
            sum += float(on / each) * float(volume) / 15;
        }
        high_ += (sum - high_) * a;
        low_ += (sum - high_ - low_) * b;
        const float x = .8f * low_;
        const float y = std::abs(x) < .7f ? x : std::copysign(.7f + .28f * std::tanh((std::abs(x) - .7f) / .28f), x);  // only many at once get there
        l[i] += y; r[i] += y;
    }
    return true;
}

std::vector<float> DrumSound::hit(const std::atomic<float>* values, double rate, double secs) {
    DrumSound d;
    d.use(values);
    d.start(rate);
    d.on(60, 1);
    std::vector<float> l(size_t(rate * secs), 0.f), r(l);
    d.process(l.data(), r.data(), uint32_t(l.size()));
    return l;
}
