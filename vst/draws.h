// "A song that draws" for the plug-ins: what passes through draws a picture or a 3D model on the
// scope, and still sounds like itself. Switched off, the audio is not touched at all.
#pragma once
#include "audio.h"
#include "morph.h"
#include "scope.h"
#include "tracer.h"
#include "window.h"
#include <atomic>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class Draws {
public:
    struct Look {
        bool on = false, solid = true;
        float morph = .3f, spin = .5f, tilt = .5f, copies = 0;  // knobs
    };

    // Not while audio runs.
    void start(int rate);
    // Audio thread. Both may be the same channel. False: nothing to do, nothing changed.
    template <class T> bool run(T* l, T* r, size_t n, bool offline) {
        if (!drawing_.load(std::memory_order_acquire) && mix_ == 0) return false;
        for (size_t at = 0; at < n; at += Block) {
            const size_t c = std::min(n - at, Block);
            for (size_t i = 0; i < c; i++) {
                const float a = float(l[at + i]), b = float(r[at + i]);
                song_[i] = {std::isfinite(a) ? a : 0.f, std::isfinite(b) ? b : 0.f};
            }
            work(c, offline);
            for (size_t i = 0; i < c; i++) {
                if (part_[i] == 0) continue;
                const T a = l[at + i], b = r[at + i], k = T(part_[i]);
                if (l == r) l[at + i] = a + (T(heard_[i].l + heard_[i].r) / 2 - a) * k;
                else l[at + i] = a + (T(heard_[i].l) - a) * k, r[at + i] = b + (T(heard_[i].r) - b) * k;
            }
        }
        return true;
    }

    // Everybody else.
    bool drawing() const { return drawing_; }
    int rate() const { return rate_; }
    int beamRate() const { return rate_ * over_; }
    void read(Tap& tap, double dt, std::vector<Frame>& out) const;  // while drawing()
    Look look(int& version, std::string& file, bool& model);
    bool set(const Look&, bool tracing, int version);  // false: the host has loaded something else since
    void trace(const std::string& picture, std::vector<Line> lines);
    void show(const std::string& file, std::vector<Edge> model);
    bool empty() { std::lock_guard g(lock_); return model_.empty() && lines_.empty(); }
    std::vector<Edge> edges();
    Morph morph;
    std::atomic<int> watched{0};          // open editors

    std::string save();                   // text, to go behind the settings and strokes
    void load(const std::string& state);

private:
    static constexpr size_t Block = 1024;
    static constexpr uint64_t Cap = 1u << 19;
    std::atomic<int> rate_{48000}, over_{16};
    std::atomic<bool> drawing_{false};
    std::vector<Frame> song_ = std::vector<Frame>(Block), heard_ = std::vector<Frame>(Block), beam_, ring_;
    std::vector<float> part_ = std::vector<float>(Block);
    std::atomic<uint64_t> w_{0};
    std::atomic<uint32_t> block_{0};
    float mix_ = 0;                       // how much of the output is the drawing
    int silent_ = 0;                      // frames
    void work(size_t n, bool offline);

    std::mutex lock_;                     // never taken by the audio thread
    Look look_;
    int version_ = 0;
    std::string file_;
    bool isModel_ = false;
    std::vector<Edge> model_;
    std::vector<Line> lines_;
    const int* grid_ = kGrids[0];
    void rebuild();
    void apply();
};

// Its page and its mouse, for as long as an editor is open. Drawing thread.
class DrawsView {
public:
    DrawsView(Draws& d, Scope& s) : draws_(d), scope_(s) { draws_.watched++; }
    ~DrawsView() { draws_.watched--; }
    void controls();                      // for Scope::addControls
    void frame(bool live);                // before the signal is read. live: the scope shows what passes through
    bool drawing() const { return live_ && draws_.drawing(); }
    void read(double dt, std::vector<Frame>& out) { draws_.read(tap_, dt, out); }
    bool flowing() const { return tap_.live(); }
    int rate() const { return draws_.beamRate(); }
    bool mouse(const WinEvent& e);        // true: used
    bool crosshair() const { return tracer_.on; }
    void draw();                          // over the scope

private:
    struct Pick { std::mutex lock; bool done = false; std::string file, error; };
    Draws& draws_;
    Scope& scope_;
    Tracer tracer_;
    Tap tap_;
    Draws::Look look_;
    int version_ = -1, see_ = 0;
    bool live_ = true, onWas_ = false, traceWas_ = false, drawWas_ = false, model_ = false;
    std::string file_, picture_;          // what is shown, what is on the tracing paper
    std::shared_ptr<Pick> pick_;
    void pick(bool model);
    void open(const std::string& file);
    // On hold it stays, clean and at the angle it had.
    std::future<std::vector<Frame>> posing_;
    bool stillWas_ = false;
    double angle_ = 0;
    struct Pose { const void* what = nullptr; float tilt = 0; bool solid = false; bool operator==(const Pose&) const = default; } posed_;
    void pose();
};
