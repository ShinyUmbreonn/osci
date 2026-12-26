// The part of Audio that is the same everywhere.
#include "audio.h"
#include <cmath>

void Audio::take(const float* src, uint32_t n, int channels) {  // realtime thread: no locks, no allocation
    uint64_t w = w_.load(std::memory_order_relaxed);
    const int rc = channels > 1 ? 1 : 0;
    for (uint32_t i = 0; i < n; i++, src += channels) {
        float l = src[0], r = src[rc];
        ring_[(w + i) & (Cap - 1)] = {std::isfinite(l) ? l : 0.f, std::isfinite(r) ? r : 0.f};
    }
    w_.store(w + n, std::memory_order_release);
    block_.store(n, std::memory_order_relaxed);
}

void Audio::read(double dt, std::vector<Frame>& out) {
    tap_.read(ring_.data(), Cap, w_.load(std::memory_order_acquire), block_, rate_, dt, out);
}
