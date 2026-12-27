// Shows the tube in a web browser: a small server for this computer or the home network.
// It only shows. Nothing can be changed from a browser, and nobody outside the network is let in.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class Web {
public:
    static constexpr int W = 1280, H = 1024, Fps = 60;  // multiples of 16
    enum Reach { Off, Here, Home };       // this computer only; or its network, too
    ~Web() { close(); }
    bool open(Reach reach, std::string& error);
    void close();                         // the pictures' textures stay for the next time
    std::string address() const;          // for the browser; empty when off
    int watching() const { return watching_; }
    // Every frame, with the GL context. draw(fbo) paints W x H, and is only called for somebody to see it.
    void frame(double now, const std::function<void(int)>& draw);

private:
    struct Guest;
    Reach reach_ = Off;
    std::string host_;
    int port_ = 0;
    intptr_t door_ = -1;
    std::thread server_;
    std::atomic<bool> quit_{false};
    std::atomic<int> watching_{0};
    std::atomic<bool> hungry_{false};     // somebody has shown the last picture
    std::mutex lock_;
    std::vector<uint8_t> raw_;            // the latest picture, not yet encoded
    bool fresh_ = false;
    void serve();
    void answer(Guest&);

    unsigned fbo_ = 0, tex_ = 0, yuvFbo_ = 0, yuv_ = 0, toYuv_ = 0, vao_ = 0, pbo_[2]{};
    bool filled_[2]{};
    int slot_ = 0;
    double due_ = 0;
    void prepare();
};
