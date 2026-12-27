#pragma once
#include <cairo.h>
#include <string>
#include <vector>

// Fonts by name: "Nunito" (the default, built in, see fonts/), "vector" (cairo's own, made of
// pen strokes), "system", or any installed one. Falls back to one that has the text's letters.
void useFont(cairo_t* c, const std::string& text, const std::string& name, bool italic, bool bold);
const std::vector<std::string>& fontNames();  // those three, then what is installed
inline const char* const kDefaultFont = "Nunito";
