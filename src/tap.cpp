#include "audio.h"
#include <algorithm>

void Tap::read(const Frame* ring, uint64_t cap, uint64_t head, uint32_t blk, double rate, double dt,
               std::vector<Frame>& out) {
    out.clear();
    double avail = double(head - r);
    block = std::max(double(blk), block + (blk - block) * std::min(1.0, dt));
    double target = block * 1.15 + rate * 0.003;

    if (avail > std::min(target + rate * 0.15, double(cap) * 0.5)) {  // stalled: jump to now
        r = head - uint64_t(std::min(target, avail));
        avail = double(head - r);
    }
    if (avail < 1) idle += dt; else idle = 0;
    if (!live()) {  // nothing connected: the inputs sit at ground
        out.assign(size_t(rate * dt), Frame{0, 0});
        return;
    }
    double want = rate * dt * (1 + std::clamp((avail - target) / rate * 5, -0.08, 0.25)) + carry;
    size_t n = size_t(std::clamp(want, 0.0, avail));
    carry = std::clamp(want - double(n), 0.0, 1.0);
    out.resize(n);
    for (size_t i = 0; i < n; i++) out[i] = ring[(r + i) & (cap - 1)];
    r += n;
}
