// The cathode-ray tube: electron gun, deflection, phosphor, storage mesh, glass.
#pragma once
#include "generator.h"
#include <string>
#include <vector>

struct Phosphor {
    const char* name;
    const char* note;
    struct Part { float share, tau, x, y, Y; } part[3];  // energy share, 1/e time, CIE chromaticity, luminance
    float lowX, lowY;    // chromaticity at low brightness (0 = same); P31 shifts
    float burn;          // relative burn susceptibility, AN115 fig 3-33
};
extern const Phosphor kPhosphors[];
extern const int kPhosphorCount;

enum Tube { CrossedPlates = 0, Gundert = 1, LawBox = 2 };
extern const char* const kTubeNames[];
extern const char* const kFilterNames[];

struct CrtSettings {
    int phosphor = 0, tube = Gundert, filter = 0;
    bool singleEnded = false, burn = false;
    bool store = false;     // bistable storage target
    float intensity = .5f, focus = .5f, astig = .5f;  // 0..1 knobs
    float bright = 1;       // light gain; leaves the spot, storage and burn alone
    float rotation = 0;     // radians
    float persistence = 0;  // seconds, 0 = natural phosphor decay
    float halo = .4f, scale = .35f, room = .25f;
    float bend = 0;         // faceplate curvature, 0 flat .. 1
};

// Linear RGB of the lit phosphor, and what the filter lets through.
void beamColor(int phosphor, float rgb[3]);
extern const float kFilterColors[][3];

class Crt {
public:
    static constexpr float HalfW = 5, HalfH = 4;  // graticule: 10 x 8 divisions
    // Smaller tubes have fewer divisions, in any proportion.
    float halfW = HalfW, halfH = HalfH;
    void init();
    void resize(int w, int h);
    void erase();      // clear phosphor and storage mesh
    void newTube();    // also forget burns
    // Advance the screen by dt seconds.
    void step(const std::vector<Beam>& beam, float dt, const CrtSettings&);
    // Draw the glass into a rect of the bound framebuffer. exposed: use the camera exposure.
    void draw(int fbo, int x, int y, int w, int h, const CrtSettings&, bool exposed);

    // Where the beam must be aimed (div) to land on a point of the glass, given as 0..1 from its top left.
    static void aim(float u, float v, const CrtSettings&, float& x, float& y);

    // Text printed behind the trace: red letters, green cursor (see Caption); 0 for none.
    unsigned caption = 0;
    bool cursor = false;
    float ink[3] = {0, 0, 0};  // the light of its letters
    bool inkGlows = false;     // it is scattered in the glass as the beam's is

    void startExposure(float seconds) { shutter_ = seconds; exposed_ = 0; exposing_ = true; }
    bool exposing() const { return exposing_; }
    int width() const { return w_; }
    int height() const { return h_; }

private:
    struct Tex { unsigned id = 0; int w = 0, h = 0; };
    int w_ = 0, h_ = 0, cur_ = 0;
    Tex deposit_, light_, eye_, expo_, mixed_, state_[2], burn_[2];
    std::vector<Tex> mip_;
    unsigned fbo_ = 0, vao_ = 0, empty_ = 0, vbo_ = 0;
    unsigned pBeam_ = 0, pEmit_ = 0, pDown_ = 0, pUp_ = 0, pGlass_ = 0, pCopy_ = 0, pInk_ = 0;
    size_t vboCap_ = 0;
    Beam last_{0, 0, 0, 0};
    std::vector<Beam> buf_;
    float shutter_ = 0, exposed_ = 0;
    bool exposing_ = false, lit_ = false;
    void bloom(unsigned src);
    void blank(std::initializer_list<unsigned> tex);
};

unsigned buildProgram(const char* vs, const char* fs);
extern const char* const kFullscreenVs;
