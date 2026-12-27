// Makes a song draw a picture or a 3D model. The lines are joined into one path; the beam runs
// along it many times a second, and the song pushes it back and forth on the way: moving along
// a line does not blur it.
#pragma once
#include "audio.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct sf_private_tag;

struct Dot { float x = 0, y = 0, z = 0; };  // -1..1, y up, z towards the viewer
using Line = std::vector<Dot>;

// An edge between two faces, or a loose line.
struct Edge {
    Dot a, b;
    Dot n[2];                             // which way its faces look, if they are known
    int faces = 0;
    float weight = 1;                     // brightness
};

// All edges of an OBJ or STL model, scaled to a ball of radius 1.
std::vector<Edge> loadModel(const std::string& path, std::string& error);

// What the knobs stand for.
inline constexpr int kGrids[][2] = {{1, 1}, {2, 1}, {2, 2}, {3, 2}, {3, 3}, {4, 3}, {5, 4}, {6, 5}, {8, 6}};
inline const int* gridOf(float knob) { return kGrids[std::lround(knob * float(std::size(kGrids) - 1))]; }
inline float spinOf(float knob) { const float s = (knob - .5f) * 2; return std::abs(s) < .03f ? 0 : s * std::abs(s); }
inline float tiltOf(float knob) { return std::abs(knob - .5f) < .01f ? 0 : (knob - .5f) * 3.1415927f; }

// Everything the beam may touch: points spread evenly over all the lines, in random order.
struct Chain;
struct Path {
    using Dash = std::array<Dot, 4>;
    std::vector<float> x, y, z;           // where
    std::vector<Dash> dash;               // the bit of line drawn there
    std::vector<uint32_t> edge;           // for models: the edge each point belongs to
    std::vector<Edge> edges;
    Dot middle;                           // their mean: where the beam rests on average
    float radius = 0;                     // of the ball around it all
    int cols = 1, rows = 1;               // copies of it, side by side
    explicit Path(const std::vector<Line>& lines, int cols = 1, int rows = 1);
    explicit Path(std::vector<Edge> model, int cols = 1, int rows = 1);
    size_t copies() const { return size_t(cols * rows); }
    size_t size() const { return x.size(); }

private:
    void lay(const std::vector<Chain>& chains, double step);
};

// The beam hops to another point of the picture about 192000 times a second. Each time it takes
// the one that brings the average position closest to the song, and what it misses is made up for
// by the next hops. That pushes the picture's own noise above what can be heard: the signal is on
// the lines at every moment, and yet it sounds like the song.
class Morph {
public:
    static constexpr float Scale = .85f;  // of the picture
    std::atomic<float> amount{.3f};       // 0: evenly lit picture, 1: cleanest song
    std::atomic<float> spin{0};           // turns per second
    std::atomic<float> tilt{0};           // radians
    void set(std::shared_ptr<const Path> p) { std::lock_guard g(lock_); next_ = std::move(p); }
    std::shared_ptr<const Path> path() { std::lock_guard g(lock_); return next_; }
    bool active() { return path() != nullptr; }

    std::atomic<bool> solid{true};        // hides the back of a model

    // The beam's signal needs a rate this many times the song's. Files get by with less.
    static int factor(int rate, bool file = false);
    void start(int rate, bool file = false);
    // song: n frames. beam: n * factor. heard: what of the beam's signal ears can hear, n frames,
    // so that no tweeter has to deal with the rest.
    void run(const Frame* song, size_t n, Frame* beam, Frame* heard);
    // Goes on to a later place in the song, given its loudness there.
    void jump(double seconds, float loudness);
    double turned() const { return angle_; }
    static float loudness(float before, Frame f, int rate);
    void like(Morph& other);              // same picture and settings

private:
    static constexpr int Taps = 32, Block = 1024, Low = 192;
    int hold_ = 4;                        // samples spent on each point
    std::mutex lock_;
    std::shared_ptr<const Path> next_, path_;
    int rate_ = 48000, hops_ = 2;         // hops per frame of the song
    float shape_[Taps + 1]{}, low_[Low]{};
    float ex_[Taps]{}, ey_[Taps]{};       // latest misses
    float px_[Low]{}, py_[Low]{};         // latest positions
    unsigned at_ = 0, ago_ = 0;
    Frame past_[4]{};
    float env_ = 0, dcx_ = 0, dcy_ = 0;
    // How the song is laid onto the picture: the middle, and a 2 by 2 matrix. As the picture turns
    // these jump, so what is used glides after them (twice, for a soft start and end).
    static constexpr int Fits = 6;
    float aim_[Fits]{}, glide_[Fits]{}, fitNow_[Fits]{}, back_[4]{};  // back_: from there to the song
    bool snap_ = true;
    double turn_ = 0;
    std::atomic<double> angle_{0};        // the same, for others
    // The points as seen now, block by block. Of each point, all copies in turn.
    std::vector<float> sx_, sy_, seen_;
    std::vector<unsigned> drawn_;
    size_t block_ = 0;
    float cost_[Block]{};
    unsigned hop_ = 0;
    float cx_ = 0, cy_ = 0, ux_ = .7071f, uy_ = .7071f, a1_ = 0, a2_ = 0;  // middle, longer axis, room along both
    float ca_ = 1, sa_ = 0, ct_ = 1, st_ = 0, fit_ = 1, fill_ = 1;
    const Path* fitted_ = nullptr;
    float fitTilt_ = 0;
    bool fitSpins_ = false;
    bool flat_ = true, culled_ = false;
    std::vector<uint8_t> hidden_;         // per edge
    void cull();
    Dot show(Dot d) const;
    void project(size_t block);
    Dot place(Dot d, size_t copy) const;  // where a copy has it
    friend std::vector<Frame> stillOf(Morph&, const std::vector<Edge>&, int, double);
    void measure();
    void undo();                          // finds back_
};

// Reads a sound file faster than it plays, drawing or as it is. Pieces of the song are worked on
// side by side.
class Song {
public:
    ~Song();
    bool open(const std::string& path, Morph* drawing, bool file, std::string& error);
    int rate() const { return rate_; }
    int over() const { return over_; }    // frames of the beam for each one of the song
    int64_t frames() const { return frames_; }
    // Appends up to n frames of the song, and what the beam does meanwhile. Returns how many.
    size_t read(size_t n, std::vector<Frame>& sound, std::vector<Frame>& beam);

private:
    struct Piece { std::vector<Frame> sound, beam; };
    sf_private_tag* file_ = nullptr;
    int rate_ = 0, over_ = 1, channels_ = 0;
    int64_t frames_ = 0, at_ = 0;
    bool end_ = false, draws_ = false, forFile_ = false;
    std::unique_ptr<Morph> like_;
    float loud_ = 0;
    std::vector<Frame> tail_;             // the end of the piece before
    std::deque<std::future<Piece>> work_;
    Piece now_;
    size_t used_ = 0;
    void feed();
};

// The bare picture, as it is at that angle: a loop of the beam's signal, without any song. With
// nothing to follow, the beam can walk along the lines (edges: the same picture) instead of hopping.
std::vector<Frame> stillOf(Morph& like, const std::vector<Edge>& edges, int rate, double angle);

// Writes the whole song, drawing, as a sound file. Settings are taken from the given one.
bool saveMorph(const std::string& song, Morph& like, const std::string& to, std::string& error);
