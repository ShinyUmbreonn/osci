#include "recorder.h"
#include "platform.h"
#include "crt.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "gl.h"
#include <filesystem>

namespace fs = std::filesystem;

static constexpr size_t Bytes = size_t(Recorder::W) * Recorder::H * 3 / 2;

// Turns the picture upside up and into the encoder's colours (NV12, BT.709, 16..235): brightness
// for every pixel, below it colour for every four, u and v in turn.
static const char* kYuvFs = R"(#version 410 core
uniform sampler2D t; uniform ivec2 size; out vec4 o;
vec3 at(int x, int y){ return texelFetch(t, ivec2(clamp(x,0,size.x-1), size.y-1-y), 0).rgb; }
void main(){
  ivec2 p = ivec2(gl_FragCoord.xy);
  if (p.y < size.y) { o = vec4((16. + 219.*dot(at(p.x,p.y), vec3(.2126,.7152,.0722)))/255.); return; }
  int x = p.x & ~1, y = (p.y-size.y)*2;
  vec3 c = vec3(0);
  for (int j=0;j<2;j++) c += (at(x-1,y+j) + 2.*at(x,y+j) + at(x+1,y+j))/8.;
  float l = dot(c, vec3(.2126,.7152,.0722));
  o = vec4((128. + 224.*((p.x&1)==0 ? (c.b-l)/1.8556 : (c.r-l)/1.5748))/255.);
}
)";

// NVIDIA's encoder, if it is there and works. Asked once, by trying.
static bool nvenc() {
    static const bool yes = [] {
        if (getenv("OSCI_NO_NVENC")) return false;
        Child c;
        return c.start({ffmpegPath(), "-nostdin", "-loglevel", "quiet", "-f", "lavfi", "-i", "color=black:size=640x512:rate=60", "-frames:v", "3",
                        "-pix_fmt", "nv12", "-c:v", "h264_nvenc", "-preset", "p4", "-f", "null", "-"}, false) && c.wait();
    }();
    return yes;
}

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

bool Recorder::start(int rate, std::string& error, const std::string& title) {
    if (on_) return true;
    if (finisher_.joinable()) finisher_.join();
    fs::path dir = videoDir() / "osci";
    std::error_code ec;
    fs::create_directories(dir, ec);
    char name[64];
    time_t t = ::time(nullptr);
    strftime(name, sizeof name, "osci-%Y%m%d-%H%M%S", localtime(&t));
    const std::string wanted = title.empty() ? name : title;
    std::string base = wanted;
    for (int i = 2; fs::exists(dir / (base + ".mp4")); i++) base = wanted + (title.empty() ? "-" : " ") + std::to_string(i);
    out_ = (dir / (base + ".mp4")).string();
    video_ = (dir / ("." + base + ".video.mp4")).string();
    sound_ = (dir / ("." + base + ".f32")).string();
    audio_ = fopen(sound_.c_str(), "wb");
    if (!audio_) { error = "can't write to " + dir.string(); return false; }

    why_ = "recording failed";
    glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    texStorage(GL_RGBA8, W, H);
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_, 0);
    if (!toYuv_) toYuv_ = buildProgram(kFullscreenVs, kYuvFs);
    glGenVertexArrays(1, &vao_);
    glGenTextures(1, &yuv_);
    glBindTexture(GL_TEXTURE_2D, yuv_);
    texStorage(GL_R8, W, H * 3 / 2);
    glGenFramebuffers(1, &yuvFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, yuvFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, yuv_, 0);
    glGenBuffers(3, pbo_);
    for (unsigned b : pbo_) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, b);
        glBufferData(GL_PIXEL_PACK_BUFFER, GLsizeiptr(Bytes), nullptr, GL_STREAM_READ);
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
    // Here rather than in start(), so that the picture doesn't wait for it.
    std::vector<std::string> a{ffmpegPath(), "-nostdin", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "nv12", "-s",
                               std::to_string(W) + "x" + std::to_string(H), "-r", std::to_string(Fps), "-color_range", "tv", "-colorspace", "bt709", "-i", "pipe:0"};
    if (nvenc()) a.insert(a.end(), {"-c:v", "h264_nvenc", "-preset", "p4", "-tune", "hq", "-rc", "vbr", "-cq", "23", "-b:v", "0", "-spatial-aq", "1", "-profile:v", "high"});
    else a.insert(a.end(), {"-pix_fmt", "yuv420p", "-c:v", "libx264", "-preset", "veryfast", "-crf", "16"});
    a.insert(a.end(), {"-color_range", "tv", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", video_});
    if (!encoder_.start(a, true)) why_ = "recording needs ffmpeg", failed_ = true;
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
    Shot s{std::vector<uint8_t>(Bytes), due_[i]};
    due_[i] = 0;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[i]);
    if (void* p = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, GLsizeiptr(Bytes), GL_MAP_READ_BIT)) {
        memcpy(s.px.data(), p, s.px.size());
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    std::unique_lock g(lock_);
    // An encoder that falls 1.5 seconds behind (slow to start, say) holds the picture up rather than lose sync.
    wake_.wait_for(g, std::chrono::seconds(20), [this] { return queue_.size() < Fps * 3 / 2 || failed_; });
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
    const uint64_t want = samples_ * Fps / uint64_t(rate_);
    if (want > frames_) {
        draw(int(fbo_));
        glBindFramebuffer(GL_FRAMEBUFFER, yuvFbo_);
        glViewport(0, 0, W, H * 3 / 2);
        glDisable(GL_BLEND);
        glUseProgram(toYuv_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glUniform1i(glGetUniformLocation(toYuv_, "t"), 0);
        glUniform2i(glGetUniformLocation(toYuv_, "size"), W, H);
        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[slot_]);
        glReadPixels(0, 0, W, H * 3 / 2, GL_RED, GL_UNSIGNED_BYTE, nullptr);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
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
    glDeleteFramebuffers(1, &yuvFbo_);
    glDeleteTextures(1, &yuv_);
    glDeleteVertexArrays(1, &vao_);
}

void Recorder::stop(bool keep) {
    if (!on_) return;
    on_ = false;
    if (!keep) why_ = "cancelled", failed_ = true;
    for (int i = 0; i < 3; i++) collect((slot_ + i) % 3);
    release();
    if (fclose(audio_)) failed_ = true;
    audio_ = nullptr;
    { std::lock_guard g(lock_); closing_ = true; }
    wake_.notify_all();
    finishing_ = true;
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
        result_ = ok ? "saved " + fs::path(out_).filename().string() : any || failed_ ? why_ : "nothing recorded";
        done_ = true;
        finishing_ = false;
    });
}

bool Recorder::result(std::string& text) {
    if (!done_.exchange(false)) return false;
    text = result_;
    return true;
}
