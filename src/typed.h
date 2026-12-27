// Finds the setting of a knob that shows what was typed.
#pragma once
#include <functional>
#include <string>

// shows: what the knob says at 0..1. Takes numbers with or without their unit, and the words the
// knob itself uses. False: it can't show that.
bool findTyped(const std::function<std::string(float)>& shows, std::string typed, float now, float usual, float& at);
