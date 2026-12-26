// Live stereo capture into a lock-free ring: PipeWire on Linux, miniaudio elsewhere.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

struct pw_thread_loop;
struct pw_stream;
struct ma_device;

struct Frame { float l, r, z = 1; };  // z: beam 1 on, 0 off between strokes, -1 off; only drawings use it

// Reads a ring written in bursts at an even pace, steering to keep a small steady
// backlog so that a coarse audio quantum doesn't show up as brightness flicker.
struct Tap {
    uint64_t r = 0;
    double carry = 0, idle = 1, block = 1024;
    bool live() const { return idle < 0.25; }
    void read(const Frame* ring, uint64_t cap, uint64_t head, uint32_t blk, double rate, double dt,
              std::vector<Frame>& out);
};

class Audio {
public:
    enum Source { Monitor = 0, Mic = 1 };
    Audio();
    ~Audio();
    // target: PipeWire node name/serial, or "" to follow the default device.
    bool open(Source s, const std::string& target);
    void close();

    // Fetch about dt seconds of signal.
    void read(double dt, std::vector<Frame>& out);

    // True when the audio graph has settled on a rate other than the one we negotiated.
    bool rateChanged(double dt);

    int rate() const { return rate_.load(std::memory_order_relaxed); }
    bool live() const { return tap_.live(); }
    const std::string& error() const { return error_; }

    // Audio thread
    void take(const float* interleaved, uint32_t frames, int channels);
    void onProcess();
    void onFormat(int rate, int channels);
    pw_stream* stream = nullptr;
    ma_device* device = nullptr;

private:
    static constexpr uint64_t Cap = 1u << 18;
    std::vector<Frame> ring_;
    std::atomic<uint64_t> w_{0};
    std::atomic<int> rate_{48000};
    std::atomic<int> graphRate_{0};
    int wantRate_ = 0, triedRate_ = 0;
    double mismatch_ = 0;
    std::atomic<uint32_t> block_{0};
    int channels_ = 2;
    Tap tap_;
    pw_thread_loop* loop_ = nullptr;
    std::string error_;
};
