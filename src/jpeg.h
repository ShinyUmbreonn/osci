// A small JPEG encoder: baseline, colour at half size each way, the standard tables.
#pragma once
#include <cstdint>
#include <vector>

// yuv: w x h of brightness, then w x h/2 with Cb and Cr in turn, full range, BT.601.
// w and h are multiples of 16. quality: 1..100. Appends to out.
void jpeg(const uint8_t* yuv, int w, int h, int quality, std::vector<uint8_t>& out);
