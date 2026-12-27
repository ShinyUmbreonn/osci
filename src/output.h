// A stereo stream to the speakers, pulled by a callback on the audio thread.
#pragma once
#include <cstdint>
#include <string>

class Output {
public:
    using Fill = void (*)(void* user, float* stereo, uint32_t frames);
    Output();
    ~Output();
    bool start(int rate, const std::string& sink, Fill fill, void* user);
    void stop();
    void pause(bool p);
    bool silent() const { return silent_; }  // started, but there are no speakers
    struct Impl;
private:
    Impl* d_;
    bool silent_ = false;
};
