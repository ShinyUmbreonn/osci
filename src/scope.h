// The instrument itself: settings, drawing, front panel and tube, without a window.
// Shared by the application and the VST3 plug-in. Coordinates are window pixels.
#pragma once
#include "caption.h"
#include "crt.h"
#include "panel.h"
#include "recorder.h"
#include "settings.h"
#include "shape.h"
#include "generator.h"
#include "gl.h"
#include <functional>
#include <string>
#include <vector>

struct Offscreen {
    unsigned fbo = 0, tex = 0;
    Offscreen(int w, int h) {
        glGenFramebuffers(1, &fbo);
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        texStorage(GL_RGBA8, w, h);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    }
    ~Offscreen() { glDeleteTextures(1, &tex); glDeleteFramebuffers(1, &fbo); }
};
bool writePng(const std::string& path, int w, int h, unsigned fbo);
std::string fmt(const char* f, double v);
std::string configFile();
double seconds();  // monotonic clock

// Keeps the look (all settings but source, pattern, panel and sync) the same in every
// running copy, through the settings file. Changes are merged setting by setting.
class ConfigSync {
public:
    using Values = std::map<std::string, std::string>;
    void adopt(Settings&);               // take over the shared look
    bool poll(Settings&);                // call every frame; true when the look changed from outside
    void save(Settings&, bool all);      // push local changes; all: also source, pattern, panel
private:
    Values base_;                        // what this copy and the file last agreed on
    long long stamp_ = 0;
    double next_ = 0;
    bool pull(Settings&, const Values& file);
};

class Scope {
public:
    Settings st;
    Generator gen;
    Crt crt;
    Panel panel;
    Caption caption;
    bool hold = false;                    // the beam goes on drawing the last moment, or a still
    void still(std::vector<Frame> loop, int rate) { if (held_ && !loop.empty()) loop_ = std::move(loop), loopRate_ = rate, loopAt_ = 0; }
    std::vector<std::vector<Frame>> strokes;
    int testSource = 2;     // the value of st.source that selects the generator
    int liveSource = 0;     // and the one to go back to

    void init();            // needs a current GL context
    // more: adds to the second page. next: the page its arrow leads to.
    void addControls(std::function<void()> openFile, std::function<void()> more = {}, int next = -1);  // panel rows from DRAW down
    std::function<void(int)> heading;     // adds to the top of the other pages
    bool keys = false;      // there is a keyboard for everything, not just the panel
    void layout(int w, int h);
    void draw(int fbo, bool exposed);
    // One frame of signal. Finishes a photo when its exposure ends.
    void step(const std::vector<Frame>& in, int rate, double dt);

    bool modelMode() const { return st.source == testSource && st.pattern == Generator::Model; }
    bool drawMode() const { return st.source == testSource && st.pattern == Generator::Draw; }
    bool gameMode() const { return st.source == testSource && st.pattern == Generator::Game; }
    void startDraw() {
        st.source = testSource;
        st.pattern = Generator::Draw;
        if (st.timeMode()) st.mode = 0;
        hold = false;
    }
    void undo();
    void clearDrawing();
    void saveDrawing();     // asks for a name first if there is a keyboard
    void saveDrawing(const std::string& name);  // to ~/Music/osci, as a sound file that also remembers its strokes
    bool loadDrawing(const std::string& name);
    static std::vector<std::string> savedDrawings();  // newest first
    void writeStrokes(std::ostream&) const;
    static std::vector<std::vector<Frame>> readStrokes(const std::string& text);
    void photo();
    bool quiet = false;     // the signal is a test pattern from elsewhere
    bool recording = false; // set it to start or stop filming
    void stopRecording();   // before the GL context goes away
    void fit();
    void say(std::string m);
    const std::string* message();  // null when there is nothing to say

    // Mouse. down() and move() return true when the event was used.
    bool down(float x, float y, int clicks, bool right = false);
    bool move(float x, float y, float dy, bool fine);
    void up();
    void wheel(float x, float y, float d, bool fine);
    bool overTube(float x) const { return x < float(pw - panelW); }

    struct Area { int x, y, w, h; };
    Area tube() const { return tube_; }
    float divs(float px) const;           // so many pixels from the middle of the tube
    int pw = 0, ph = 0, panelW = 0;
    int foot = 0;           // height to leave free under the tube; set it before layout()

private:
    Area tube_{};
    Amplifier amp_;
    std::vector<Beam> beam_;
    float peak_ = 0;  // recent signal peak, full scale = 1
    bool dragging_ = false, drawing_ = false, turning_ = false, placing_ = false, solidWas_ = false;
    float lastX_ = 0, lastY_ = 0;
    Sweep sweep_;
    Relief depth_;
    Recorder rec_;
    std::vector<std::vector<Frame>> before_;  // what CLEAR or LOAD replaced, for UNDO
    bool canRestore_ = false;
    std::string recText_;
    void record(const std::vector<Frame>& in, int rate);
    std::vector<Frame> past_, loop_, again_;  // the latest input, and what is repeated on hold
    int pastRate_ = 0, loopRate_ = 48000;
    size_t loopAt_ = 0;
    double loopCarry_ = 0;
    bool held_ = false;
    void findLoop();
    void replace(std::vector<std::vector<Frame>> s);
    std::string drawingName_;  // last saved or loaded, to suggest the next name from
    std::string message_, photoPath_;
    double messageUntil_ = 0;
    Theme shown_;           // the panel colours in use, whatever chose them
    std::string fontName_ = "Nunito";
    int fontIs_[2] = {0, 0};
    const std::string& themeFont();
    void paintTheme();
    bool gameWas_ = false, textWas_ = false;
    Frame signalAt(float x, float y) const;  // the input that lands under the mouse
    void drawTo(float x, float y);
};
