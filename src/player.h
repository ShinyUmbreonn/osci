// Plays an audio file (or a test pattern) to the speakers while the beam draws the same decoded
// samples, untouched by resampling, volume or lossy streaming.
#pragma once
#include "audio.h"
#include "output.h"
#include "generator.h"
#include "link.h"
#include "morph.h"
#include <atomic>
#include <string>
#include <thread>
#include <vector>

struct sf_private_tag;

class Player {
public:
    Player();
    ~Player();
    bool open(const std::string& path, const std::string& sink);
    // What a file draws instead of itself; null for nothing.
    void draw(std::shared_ptr<const Path> p);
    // Plays the generator's patterns. It belongs to the player's thread until close().
    bool openTest(Generator& gen, int pattern, const std::string& sink);
    void setPattern(int p) { pattern_ = p; }
    int pattern() const { return pattern_; }
    bool testing() const { return gen_ != nullptr; }
    void close();
    void pause(bool p);
    void seek(double seconds);
    void setVolume(float v) { volume_ = v * v; }  // files only, on the speakers; 0..1

    void read(double dt, std::vector<Frame>& out);
    Morph morph;
    std::string title;                    // what other copies of osci call it
    bool silent() const { return out_.silent(); }
    bool isOpen() const { return file_ != nullptr; }
    bool finished() const;
    int rate() const { return rate_; }
    int beamRate() const { return rate_ * over_; }
    double lead() const { return rate_ ? double(w_ - std::min<uint64_t>(p_, w_)) / rate_ : 0; }  // seconds made but not yet played
    double position() const;  // seconds
    double duration() const { return rate_ ? double(frames_) / rate_ : 0; }
    const std::string& error() const { return error_; }

private:
    static constexpr uint64_t Cap = 1u << 20;
    std::vector<Frame> ring_;             // for the speakers, and for the beam unless it has its own
    std::vector<Frame> beam_;             // over_ frames for each of ring_
    int over_ = 1;
    std::string path_, sink_;
    // Ring indices only ever grow; a seek moves the play head to fresh data.
    std::atomic<uint64_t> w_{0}, p_{0}, skip_{0};
    std::atomic<int64_t> seekTo_{-1}, base_{0};  // base_: file frame minus ring index
    std::atomic<uint32_t> block_{0};
    std::atomic<bool> eof_{false}, quit_{false};
    uint64_t skipSeen_ = 0;
    Tap tap_;
    sf_private_tag* file_ = nullptr;
    Generator* gen_ = nullptr;
    std::atomic<int> pattern_{0};
    float level_ = 1;  // speakers only; the beam always sees the full signal
    std::atomic<float> volume_{1};
    float gain_ = 1;   // follows it without clicks
    int channels_ = 0, rate_ = 0;
    int64_t frames_ = 0;
    bool paused_ = false;
    std::thread decoder_;
    Output out_;
    Link link_;
    bool playing_ = false;
    void fill(float* stereo, uint32_t frames);
    std::string error_;
    void decode();
    void generate();
    void reset();
    bool start(const std::string& sink);
};
