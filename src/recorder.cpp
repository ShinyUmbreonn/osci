#include "recorder.h"
#include "platform.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "gl.h"
#include <filesystem>

namespace fs = std::filesystem;

Recorder::~Recorder() {
    if (writer_.joinable()) {  // stop() was never called: no GL here, keep what was sent
        { std::lock_guard g(lock_); closing_ = true; }
        wake_.notify_all();
        writer_.join();
        encoder_.endInput();
        encoder_.wait();
        if (audio_) fclose(audio_);
    }
    if (finisher_.joinable()) finisher_.join();
}

bool Recorder::start(int rate, std::string& error) {
    if (on_) return true;
    if (finisher_.joinable()) finisher_.join();
    fs::path dir = videoDir() / "osci";
    std::error_code ec;
    fs::create_directories(dir, ec);
    char name[64];
    time_t t = ::time(nullptr);
    strftime(name, sizeof name, "osci-%Y%m%d-%H%M%S", localtime(&t));
    std::string base = name;
    for (int i = 2; fs::exists(dir / (base + ".mp4")); i++) base = std::string(name) + "-" + std::to_string(i);
    out_ = (dir / (base + ".mp4")).string();
    video_ = (dir / ("." + base + ".video.mp4")).string();
    sound_ = (dir / ("." + base + ".f32")).string();
    audio_ = fopen(sound_.c_str(), "wb");
    if (!audio_) { error = "can't write to " + dir.string(); return false; }

    const bool ok = encoder_.start({ffmpegPath(), "-nostdin", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgr0", "-s",
                  std::to_string(W) + "x" + std::to_string(H), "-r", std::to_string(Fps), "-i", "pipe:0", "-vf",
                  "vflip,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p", "-c:v", "libx264", "-preset", "veryfast",
                  "-crf", "16", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", video_}, true);
    if (!ok) {
        fclose(audio_);
        audio_ = nullptr;
        fs::remove(sound_, ec);
        error = "recording needs ffmpeg";
        return false;
    }

    glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    texStorage(GL_RGBA8, W, H);
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_, 0);
    glGenBuffers(3, pbo_);
    for (unsigned b : pbo_) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, b);
        glBufferData(GL_PIXEL_PACK_BUFFER, W * H * 4, nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    rate_ = rate;
    samples_ = frames_ = 0;
    slot_ = 0;
    std::fill(due_, due_ + 3, 0);
    closing_ = false;
    failed_ = done_ = false;
    queue_.clear();
    on_ = true;
    writer_ = std::thread([this] { write(); });
    return true;
}

void Recorder::write() {
    for (;;) {
        Shot s;
        {
            std::unique_lock g(lock_);
            wake_.wait(g, [this] { return closing_ || !queue_.empty(); });
            if (queue_.empty()) return;
            s = std::move(queue_.front());
            queue_.pop_front();
        }
        wake_.notify_all();
        for (int i = 0; i < s.repeat && !failed_; i++)
            if (!encoder_.write(s.px.data(), s.px.size())) failed_ = true;
    }
}

void Recorder::collect(int i) {
    if (!due_[i]) return;
    Shot s{std::vector<uint8_t>(size_t(W) * H * 4), due_[i]};
    due_[i] = 0;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[i]);
    if (void* p = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, W * H * 4, GL_MAP_READ_BIT)) {
        memcpy(s.px.data(), p, s.px.size());
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    std::unique_lock g(lock_);
    // An encoder that falls 1.5 seconds behind (slow to start, say) holds the picture up rather than lose sync.
    wake_.wait(g, [this] { return queue_.size() < Fps * 3 / 2 || failed_; });
    queue_.push_back(std::move(s));
    g.unlock();
    wake_.notify_all();
}

bool Recorder::push(const std::vector<Frame>& in, float level, const std::function<void(int)>& draw) {
    if (!on_) return false;
    static thread_local std::vector<float> buf;
    buf.clear();
    for (const Frame& f : in) {
        buf.push_back(std::clamp(f.l * level, -1.f, 1.f));
        buf.push_back(std::clamp(f.r * level, -1.f, 1.f));
    }
    if (fwrite(buf.data(), sizeof(float), buf.size(), audio_) != buf.size()) failed_ = true;
    samples_ += in.size();
    uint64_t want = uint64_t(time() * Fps);
    if (want > frames_) {
        draw(int(fbo_));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[slot_]);
        glReadPixels(0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        due_[slot_] = int(want - frames_);
        frames_ = want;
        slot_ = (slot_ + 1) % 3;
        collect(slot_);  // the oldest, long since ready
    }
    return !failed_;
}

void Recorder::release() {
    glDeleteBuffers(3, pbo_);
    glDeleteFramebuffers(1, &fbo_);
    glDeleteTextures(1, &tex_);
}

void Recorder::stop() {
    if (!on_) return;
    on_ = false;
    for (int i = 0; i < 3; i++) collect((slot_ + i) % 3);
    release();
    if (fclose(audio_)) failed_ = true;
    audio_ = nullptr;
    { std::lock_guard g(lock_); closing_ = true; }
    wake_.notify_all();
    finisher_ = std::thread([this, any = frames_ > 0] {
        writer_.join();
        encoder_.endInput();
        bool ok = encoder_.wait() && !failed_ && any;
        if (ok) {
            Child join;
            ok = join.start({ffmpegPath(), "-nostdin", "-loglevel", "error", "-y", "-i", video_, "-f", "f32le", "-ar", std::to_string(rate_),
                           "-ac", "2", "-i", sound_, "-c:v", "copy", "-c:a", "aac", "-b:a", "320k", "-ar", "48000", "-movflags",
                           "+faststart", out_}, false) && join.wait();
        }
        std::error_code ec;
        fs::remove(video_, ec);
        fs::remove(sound_, ec);
        if (!ok) fs::remove(out_, ec);
        result_ = ok ? "saved " + fs::path(out_).filename().string() : any ? "recording failed" : "nothing recorded";
        done_ = true;
    });
}

bool Recorder::result(std::string& text) {
    if (!done_.exchange(false)) return false;
    text = result_;
    return true;
}
