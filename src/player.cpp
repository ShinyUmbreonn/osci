#include "player.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <sndfile.h>

Player::Player() : ring_(Cap) {}
Player::~Player() { close(); }

void Player::close() {
    out_.stop();
    playing_ = false;
    quit_ = true;
    if (decoder_.joinable()) decoder_.join();
    if (file_) sf_close(file_);
    file_ = nullptr;
    gen_ = nullptr;
}

void Player::reset() {
    w_ = p_ = skip_ = 0;
    skipSeen_ = 0;
    base_ = 0;
    seekTo_ = -1;
    block_ = 0;
    eof_ = quit_ = paused_ = false;
    tap_ = {};
    level_ = 1;
    gain_ = volume_;
}

bool Player::open(const std::string& path, const std::string& sink) {
    close();
    error_.clear();
    SF_INFO info{};
    file_ = sf_open(path.c_str(), SFM_READ, &info);
    if (!file_) { error_ = sf_strerror(nullptr); return false; }
    auto fail = [&](const char* m) { close(); error_ = m; return false; };
    if (info.channels < 1 || info.channels > 64 || info.samplerate < 4000 || info.samplerate > 768000 || info.frames <= 0)
        return fail("unsupported audio format");
    channels_ = info.channels;
    rate_ = info.samplerate;
    frames_ = info.frames;
    reset();
    if (!start(sink)) return fail("cannot open the speakers");
    decoder_ = std::thread([this] { decode(); });
    return true;
}

bool Player::openTest(Generator& gen, int pattern, const std::string& sink) {
    close();
    error_.clear();
    channels_ = 2;
    rate_ = Generator::Rate;
    frames_ = 0;
    reset();
    level_ = .1f;  // -20 dB: the patterns are near full scale and mostly harsh buzzes
    pattern_ = pattern;
    if (!start(sink)) { close(); error_ = "cannot open the speakers"; return false; }
    gen_ = &gen;
    decoder_ = std::thread([this] { generate(); });
    return true;
}

bool Player::start(const std::string& sink) {
    playing_ = out_.start(rate_, sink, [](void* me, float* out, uint32_t n) { static_cast<Player*>(me)->fill(out, n); }, this);
    return playing_;
}

void Player::generate() {
    std::vector<Frame> buf;
    while (!quit_) {
        uint64_t w = w_.load();
        // A short lead, so a new pattern shows and sounds at once.
        if (w - p_.load() > std::min<uint64_t>(Cap / 4, std::max<uint64_t>(uint64_t(rate_) / 20, 2 * block_.load()))) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        gen_->render(pattern_, 1024.0 / rate_, buf);
        for (size_t i = 0; i < buf.size(); i++) ring_[(w + i) & (Cap - 1)] = buf[i];
        w_.store(w + buf.size(), std::memory_order_release);
    }
}

void Player::decode() {
    constexpr int Chunk = 4096;
    std::vector<float> buf(size_t(Chunk * channels_));
    while (!quit_) {
        int64_t s = seekTo_.exchange(-1);
        uint64_t w = w_.load();
        if (s >= 0) {
            int64_t at = sf_seek(file_, s, SEEK_SET);
            if (at >= 0) {
                base_ = at - int64_t(w);
                eof_ = false;
                skip_ = w;
            }
        }
        // Stay at most a quarter ring ahead, so the beam's recent past isn't overwritten.
        uint64_t head = std::max(p_.load(), skip_.load());
        if (eof_ || w - head > std::min<uint64_t>(Cap / 4, uint64_t(rate_))) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        sf_count_t n = sf_readf_float(file_, buf.data(), Chunk);
        if (n <= 0) { eof_ = true; continue; }
        for (sf_count_t i = 0; i < n; i++) {
            const float* f = &buf[size_t(i * channels_)];
            float l = f[0], r = f[channels_ > 1 ? 1 : 0];
            ring_[(w + uint64_t(i)) & (Cap - 1)] = {std::isfinite(l) ? l : 0.f, std::isfinite(r) ? r : 0.f};
        }
        w_.store(w + uint64_t(n), std::memory_order_release);
    }
}

void Player::fill(float* out, uint32_t n) {  // realtime thread: no locks, no allocation
    uint64_t p = std::max(p_.load(std::memory_order_relaxed), skip_.load(std::memory_order_acquire));
    uint64_t w = w_.load(std::memory_order_acquire);
    uint32_t got = uint32_t(std::min<uint64_t>(n, w - std::min(p, w)));
    const float to = gen_ ? 1.f : volume_.load(std::memory_order_relaxed), most = 100.f / float(rate_);
    for (uint32_t i = 0; i < n; i++) {
        gain_ = std::abs(to - gain_) <= most ? to : gain_ + (to > gain_ ? most : -most);
        Frame f = i < got ? ring_[(p + i) & (Cap - 1)] : Frame{0, 0};
        out[2 * i] = std::clamp(level_ * gain_ * f.l, -1.f, 1.f);
        out[2 * i + 1] = std::clamp(level_ * gain_ * f.r, -1.f, 1.f);
    }
    p_.store(p + got, std::memory_order_release);
    block_.store(n, std::memory_order_relaxed);
}

void Player::pause(bool p) {
    if (!playing_ || p == paused_) return;
    paused_ = p;
    out_.pause(p);
}

void Player::seek(double s) {
    if (file_) seekTo_ = std::clamp<int64_t>(int64_t(s * rate_), 0, std::max<int64_t>(0, frames_ - 1));
}

double Player::position() const {
    if (!rate_) return 0;
    int64_t s = seekTo_;
    if (s < 0) s = int64_t(std::max(p_.load(), skip_.load())) + base_;
    return double(std::clamp<int64_t>(s, 0, frames_)) / rate_;
}

bool Player::finished() const { return file_ && eof_ && w_ > 0 && seekTo_ < 0 && p_ >= w_; }

void Player::read(double dt, std::vector<Frame>& out) {
    uint64_t p = p_.load(std::memory_order_acquire), k = skip_;
    if (k != skipSeen_ && p >= k) { skipSeen_ = k; tap_.r = k; }  // drop what the seek left behind
    tap_.read(ring_.data(), Cap, p, block_, rate_, dt, out);
}
