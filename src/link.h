// An osci that plays something lets the others on this computer copy its beam. The sound alone
// wouldn't do: what draws a picture is far above anything speakers or "playing now" pass on.
#pragma once
#include "audio.h"
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

class Link {
public:
    Link() = default;
    Link(const Link&) = delete;
    ~Link();

    // The one that plays. If several do, the last to start is copied.
    void announce(const std::string& title, int rate, bool quiet);  // not on the audio thread
    // Audio thread: n frames the speakers get now, from a ring.
    void send(const Frame* ring, uint64_t cap, uint64_t from, uint32_t n);

    // Those that copy.
    bool live();                          // somebody is playing
    void read(double dt, std::vector<Frame>& out);
    int rate() const;
    bool quiet() const;                   // a test pattern, near full scale
    std::string title() const;

private:
    struct Board;
    Board* b_ = nullptr;
    void* map_ = nullptr;                 // Windows
    uint32_t me_ = 0;
    double next_ = 0;
    bool was_ = false;
    Tap tap_;
    bool open(bool create);
};
