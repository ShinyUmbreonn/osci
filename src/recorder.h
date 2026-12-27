// Films the tube to an MP4 with ffmpeg. Time runs on the audio that drew the picture,
// so sound and image can't drift apart.
#pragma once
#include "audio.h"
#include "platform.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class Recorder {
public:
    static constexpr int W = 1350, H = 1080, Fps = 60;
    ~Recorder();
    // name: of the file, without its ending; empty for the time. Needs the GL context, as do push() and stop().
    bool start(int rate, std::string& error, const std::string& name = "");
    // Adds the audio of one display frame, and films it if a video frame is due.
    // draw(fbo) paints W x H. False: the recording broke off.
    bool push(const std::vector<Frame>& in, float level, const std::function<void(int)>& draw);
    void stop(bool keep = true);               // the file is finished in the background
    bool busy() const { return on_ || finishing_; }
    bool active() const { return on_; }
    int rate() const { return rate_; }
    double time() const { return rate_ ? double(samples_) / rate_ : 0; }
    bool result(std::string& text);            // true once, when a file is done

private:
    struct Shot { std::vector<uint8_t> px; int repeat; };
    bool on_ = false;
    int rate_ = 0;
    Child encoder_;
    uint64_t samples_ = 0, frames_ = 0;
    unsigned fbo_ = 0, tex_ = 0, pbo_[3]{};
    unsigned yuvFbo_ = 0, yuv_ = 0, toYuv_ = 0, vao_ = 0;
    std::string why_;                          // it failed
    int due_[3]{};                             // repeats of the frame waiting in each buffer
    int slot_ = 0;
    FILE* audio_ = nullptr;
    std::string out_, video_, sound_, result_;
    std::thread writer_, finisher_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<Shot> queue_;
    bool closing_ = false;
    std::atomic<bool> failed_{false}, done_{false}, finishing_{false};
    void collect(int slot);
    void write();
    void release();
};
