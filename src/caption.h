// Text on the glass, behind the trace: a song's name, say. Kept in a file beside the
// settings, so that the plug-in shows what was typed in the application.
#pragma once
#include <cmath>
#include <string>
#include <vector>

class Caption {
public:
    static constexpr int W = 1600, H = 1280;  // texture covering the faceplate
    bool typing = false;                      // goes on and off through the panel's TEXT button
    struct Look {
        std::string font;                     // empty: the panel's
        int style = 0;                        // bold, regular, bold italic, italic
        bool outline = false;
        int glow = 0;                         // off, like the beam in its color, like the beam in its own
        float bright = .5f, size = .5777f, tilt = .5f;  // knobs
        float color[3] = {.58f, .022f, 1};    // hue, saturation, value
        bool operator==(const Look&) const = default;
    } look;
    static float scaleOf(float size) { return .15f * std::pow(26.667f, size); }
    void ink(float* rgb, int phosphor) const;  // linear light, brightness included
    void center() { x_ = y_ = .5f; dirty_ = true; }

    void type(const std::string& s);          // UTF-8, pasted text included
    void backspace();
    void set(const std::string& s);
    void move(float dx, float dy);            // in tube widths and heights
    void grow(float steps);
    void sync();                              // call often: stores it once typed, and picks up another copy's
    Caption copy() const { Caption c = *this; c.tex_ = 0; c.dirty_ = true; c.typing = false; return c; }  // with a texture of its own
    void drop();                              // gives that back
    bool empty() const { return text_.empty(); }
    unsigned texture();                       // red: text, green: cursor. 0: nothing to show. Needs the GL context

private:
    std::string text_;
    float x_ = .5f, y_ = .5f;                 // centre, 0..1 from the top left
    unsigned tex_ = 0;
    Look drawn_;
    bool dirty_ = true, wasTyping_ = false;
    long long stamp_ = 0;
    double next_ = 0;
    void paint();
};
