#include "jpeg.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

namespace {
constexpr uint8_t kZigzag[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                                 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
// Annex K of the standard: quantisers, row by row, and codes (how many of each length, then what they stand for).
constexpr uint8_t kQuant[2][64] = {
    {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
     18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99},
    {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
     99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99}};
constexpr uint8_t kDcCount[2][16] = {{0, 1, 5, 1, 1, 1, 1, 1, 1}, {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1}};
constexpr uint8_t kDc[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr uint8_t kAcCount[2][16] = {{0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 125}, {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 119}};
constexpr uint8_t kAc[2][162] = {
    {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
     0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
     0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
     0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
     0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
     0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
     0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa},
    {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
     0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
     0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
     0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
     0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
     0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
     0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa}};

struct Codes {
    uint16_t code[256]{};
    uint8_t bits[256]{};
    Codes(const uint8_t* count, const uint8_t* what) {
        unsigned c = 0;
        for (int n = 0; n < 16; n++, c <<= 1)
            for (int i = 0; i < count[n]; i++, c++, what++) code[*what] = uint16_t(c), bits[*what] = uint8_t(n + 1);
    }
};

struct Writer {
    std::vector<uint8_t>& out;
    uint64_t hold = 0;
    int held = 0;
    void put(unsigned v, int n) {
        hold = hold << n | v;
        for (held += n; held >= 8; held -= 8) {
            const uint8_t b = uint8_t(hold >> (held - 8));
            out.push_back(b);
            if (b == 0xFF) out.push_back(0);
        }
    }
};

// Eight transforms side by side, along the first index (Arai, Agui and Nakajima). The scale is left to the quantiser.
inline void transform(float (*d)[8]) {
    for (int i = 0; i < 8; i++) {
        const float s07 = d[0][i] + d[7][i], d07 = d[0][i] - d[7][i], s16 = d[1][i] + d[6][i], d16 = d[1][i] - d[6][i];
        const float s25 = d[2][i] + d[5][i], d25 = d[2][i] - d[5][i], s34 = d[3][i] + d[4][i], d34 = d[3][i] - d[4][i];
        const float a = s07 + s34, b = s07 - s34, c = s16 + s25, e = ((s16 - s25) + b) * .707106781f;
        d[0][i] = a + c; d[4][i] = a - c;
        d[2][i] = b + e; d[6][i] = b - e;
        const float f = d34 + d25, g = (d25 + d16) * .707106781f, h = d16 + d07;
        const float z5 = (f - h) * .382683433f, z2 = .541196100f * f + z5, z4 = 1.306562965f * h + z5;
        const float p = d07 + g, q = d07 - g;
        d[5][i] = q + z2; d[3][i] = q - z2;
        d[1][i] = p + z4; d[7][i] = p - z4;
    }
}

inline void turn(const float (*a)[8], float (*b)[8]) {
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) b[j][i] = a[i][j];
}
}

void jpeg(const uint8_t* yuv, int w, int h, int quality, std::vector<uint8_t>& out) {
    static const Codes dc[2] = {{kDcCount[0], kDc}, {kDcCount[1], kDc}}, ac[2] = {{kAcCount[0], kAc[0]}, {kAcCount[1], kAc[1]}};
    static constexpr float kScale[8] = {1, 1.387039845f, 1.306562965f, 1.175875602f, 1, .785694958f, .541196100f, .275899379f};
    uint8_t quant[2][64];
    float inverse[2][64];                      // turned, as the coefficients come out
    const int percent = quality < 50 ? 5000 / std::max(1, quality) : 200 - 2 * std::min(100, quality);
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < 64; i++) {
            quant[t][i] = uint8_t(std::clamp((kQuant[t][i] * percent + 50) / 100, 1, 255));
            inverse[t][i] = 1 / (float(quant[t][i]) * kScale[i / 8] * kScale[i % 8] * 8);
        }

    const auto bytes = [&](std::initializer_list<int> l) { for (int b : l) out.push_back(uint8_t(b)); };
    bytes({0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0xFF, 0xDB, 0, 132});
    for (int t = 0; t < 2; t++) { bytes({t}); for (int i : kZigzag) bytes({quant[t][i]}); }
    bytes({0xFF, 0xC0, 0, 17, 8, h >> 8, h & 255, w >> 8, w & 255, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1, 0xFF, 0xC4, 0x01, 0xA2});
    for (int t = 0; t < 2; t++) {
        bytes({t}); out.insert(out.end(), kDcCount[t], kDcCount[t] + 16); out.insert(out.end(), kDc, kDc + 12);
        bytes({16 | t}); out.insert(out.end(), kAcCount[t], kAcCount[t] + 16); out.insert(out.end(), kAc[t], kAc[t] + 162);
    }
    bytes({0xFF, 0xDA, 0, 12, 3, 1, 0, 2, 0x11, 3, 0x11, 0, 63, 0});

    Writer to{out};
    int before[3] = {0, 0, 0};
    const auto block = [&](const uint8_t* p, int step, int part) {
        const int t = part > 0;
        alignas(32) float a[8][8], b[8][8];
        for (int y = 0; y < 8; y++, p += w)
            for (int x = 0; x < 8; x++) a[y][x] = float(p[x * step]) - 128;
        transform(a);
        turn(a, b);
        transform(b);
        turn(b, a);
        alignas(32) int32_t q[64];
        const float* f = &a[0][0];
        for (int i = 0; i < 64; i++) { const float v = f[i] * inverse[t][i]; q[i] = int32_t(v + (v < 0 ? -.5f : .5f)); }
        const auto size = [](int v) { return int(std::bit_width(unsigned(std::abs(v)))); };
        const int step0 = q[0] - before[part], n0 = size(step0);
        before[part] = q[0];
        to.put(dc[t].code[n0], dc[t].bits[n0]);
        if (n0) to.put(unsigned(step0 < 0 ? step0 + (1 << n0) - 1 : step0), n0);
        int any = 0;
        for (int i = 1; i < 64; i++) any |= q[i];
        int last = 0;
        if (any)
            for (int i = 1; i < 64; i++) {
                const int v = q[kZigzag[i]];
                if (!v) continue;
                int run = i - last - 1;
                last = i;
                for (; run > 15; run -= 16) to.put(ac[t].code[0xF0], ac[t].bits[0xF0]);
                const int n = size(v), s = run << 4 | n;
                to.put(ac[t].code[s], ac[t].bits[s]);
                to.put(unsigned(v < 0 ? v + (1 << n) - 1 : v), n);
            }
        if (last < 63) to.put(ac[t].code[0], ac[t].bits[0]);
    };
    const uint8_t* colour = yuv + size_t(w) * size_t(h);
    for (int y = 0; y < h; y += 16)
        for (int x = 0; x < w; x += 16) {
            const uint8_t* p = yuv + size_t(y) * size_t(w) + x;
            block(p, 1, 0); block(p + 8, 1, 0);
            block(p + 8 * w, 1, 0); block(p + 8 * w + 8, 1, 0);
            const uint8_t* c = colour + size_t(y / 2) * size_t(w) + x;
            block(c, 2, 1); block(c + 1, 2, 2);
        }
    if (to.held) to.put((1u << (8 - to.held)) - 1, 8 - to.held);
    bytes({0xFF, 0xD9});
}
