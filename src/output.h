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
    struct Impl;
private:
    Impl* d_;
};
