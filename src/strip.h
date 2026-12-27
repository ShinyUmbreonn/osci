// Playback controls under the tube, for sound files. Drawn in the panel's colours and font.
#pragma once
#include "panel.h"
#include <functional>
#include <string>

class Strip {
public:
    struct State {
        bool playing;
        double at, length;  // seconds
    };
    std::function<void()> back, toggle, next;
    std::function<void(double)> seek;     // 0..1
    float* volume = nullptr;              // 0..1

    static int height(int winH) { return winH * 38 / 828 > 28 ? winH * 38 / 828 : 28; }
    // At the bottom left of the window.
    void draw(const Panel&, int fbo, int w, int h, const State&);

    // Coordinates in pixels from the strip's top left corner.
    void press(float x, float y);
    void drag(float x);
    void release() { held_ = None; }
    bool held() const { return held_ != None; }
    void hover(float x, float y) { hot_ = at(x, y); }
    void wheel(float d);

private:
    enum Part { None, Back, Toggle, Next, Seek, Mute, Volume };
    Part held_ = None, hot_ = None;
    float loud_ = 1;                      // to return to after muting
    int w_ = 0, h_ = 0;
    std::string seen_;                    // what the texture shows
    unsigned tex_ = 0, prog_ = 0, vao_ = 0;
    float unit() const { return float(h_) / 38; }
    float wide() const { return float(w_) / unit(); }
    float seekEnd() const { return wide() - 154; }
    float volumeAt() const { return wide() - 74; }
    Part at(float x, float y) const;
};
