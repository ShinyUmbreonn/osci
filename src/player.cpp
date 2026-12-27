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
    path_ = path;
    sink_ = sink;
    over_ = 1;
    if (morph.active()) {
        morph.start(rate_);
        over_ = Morph::factor(rate_);
        beam_.resize(size_t(Cap) * 2);
    }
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
    over_ = Generator::rate(pattern) / Generator::Rate;
    if (over_ > 1) beam_.assign(size_t(Cap) * 2, Frame{0, 0});
    reset();
    level_ = .1f;  // -20 dB: the patterns are near full scale and mostly harsh buzzes
    pattern_ = pattern;
    if (!start(sink)) { close(); error_ = "cannot open the speakers"; return false; }
    gen_ = &gen;
    decoder_ = std::thread([this] { generate(); });
    return true;
}

void Player::draw(std::shared_ptr<const Path> p) {
    const bool was = morph.active(), is = p != nullptr;
    morph.set(std::move(p));
    if (was == is || !file_) return;
    // The beam needs another rate, so everything starts over where it was.
    const double at = position();
    const bool still = paused_;
    if (!open(std::string(path_), std::string(sink_))) return;
    seek(at);
    if (still) pause(true);
}

bool Player::start(const std::string& sink) {
    link_.announce(title, beamRate(), level_ < 1);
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
        size_t n = buf.size();
        if (over_ > 1) {                  // the speakers get the average
            n = 1024;
            buf.resize(n * size_t(over_), Frame{0, 0});
            const uint64_t cap = beam_.size();
            for (size_t i = 0; i < buf.size(); i++) beam_[(w * uint64_t(over_) + i) & (cap - 1)] = buf[i];
            for (size_t i = 0; i < n; i++) {
                Frame f{0, 0};
                for (size_t j = 0; j < size_t(over_); j++) { const Frame& g = buf[i * size_t(over_) + j]; f.l += g.l / float(over_); f.r += g.r / float(over_); }
                ring_[(w + i) & (Cap - 1)] = f;
            }
        } else for (size_t i = 0; i < n; i++) ring_[(w + i) & (Cap - 1)] = buf[i];
        w_.store(w + n, std::memory_order_release);
    }
}

void Player::decode() {
    constexpr int Chunk = 1024;
    std::vector<float> buf(size_t(Chunk * channels_));
    std::vector<Frame> part(Chunk), heard(Chunk), fine(size_t(Chunk * over_));
    const uint64_t beamCap = beam_.size();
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
        // With a picture only a little, so that knobs act at once.
        uint64_t lead = std::min<uint64_t>(Cap / 4, uint64_t(rate_));
        if (over_ > 1) lead = std::min(beamCap / uint64_t(4 * over_), std::max<uint64_t>(uint64_t(rate_) / 10, 3 * block_.load()));
        if (eof_ || w - head > lead) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        sf_count_t n = sf_readf_float(file_, buf.data(), Chunk);
        if (n <= 0) { eof_ = true; continue; }
        for (sf_count_t i = 0; i < n; i++) {
            const float* f = &buf[size_t(i * channels_)];
            float l = f[0], r = f[channels_ > 1 ? 1 : 0];
            part[size_t(i)] = {std::isfinite(l) ? l : 0.f, std::isfinite(r) ? r : 0.f};
        }
        if (over_ > 1) {
            morph.run(part.data(), size_t(n), fine.data(), heard.data());
            part.swap(heard);
            for (size_t i = 0; i < size_t(n * over_); i++) beam_[(w * uint64_t(over_) + i) & (beamCap - 1)] = fine[i];
        }
        for (sf_count_t i = 0; i < n; i++) ring_[(w + uint64_t(i)) & (Cap - 1)] = part[size_t(i)];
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
    if (over_ > 1) link_.send(beam_.data(), beam_.size(), p * uint64_t(over_), got * uint32_t(over_));
    else link_.send(ring_.data(), Cap, p, got);
    p_.store(p + got, std::memory_order_release);
    block_.store(n, std::memory_order_relaxed);
}

void Player::pause(bool p) {
    if (!playing_ || p == paused_) return;
    paused_ = p;
    if (!p) link_.announce(title, beamRate(), level_ < 1);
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
    const uint64_t p = p_.load(std::memory_order_acquire), k = skip_, o = uint64_t(over_);
    if (k != skipSeen_ && p >= k) { skipSeen_ = k; tap_.r = k * o; }  // drop what the seek left behind
    const auto& ring = over_ > 1 ? beam_ : ring_;
    tap_.read(ring.data(), ring.size(), p * o, block_ * uint32_t(over_), beamRate(), dt, out);
}
