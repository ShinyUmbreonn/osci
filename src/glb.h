// The shapes in a binary glTF file, everything where the scene puts it. No looks, no motion.
#pragma once
#include "morph.h"
#include <memory>
#include <string>
#include <utility>
#include <vector>

bool readGlb(const std::string& file, std::vector<Dot>& points, std::vector<std::vector<size_t>>& faces,
             std::vector<std::pair<size_t, size_t>>& lines, std::string& error);
