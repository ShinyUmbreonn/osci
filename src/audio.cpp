#ifdef __linux__
#include "audio.h"
#include "output.h"
#include <algorithm>
#include <cmath>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

static void cbProcess(void* d) { static_cast<Audio*>(d)->onProcess(); }

static void cbParam(void* d, uint32_t id, const spa_pod* param) {
    if (!param || id != SPA_PARAM_Format) return;
    uint32_t type, sub;
    if (spa_format_parse(param, &type, &sub) < 0) return;
    if (type != SPA_MEDIA_TYPE_audio || sub != SPA_MEDIA_SUBTYPE_raw) return;
    spa_audio_info_raw info{};
    if (spa_format_audio_raw_parse(param, &info) < 0) return;
    static_cast<Audio*>(d)->onFormat(info.rate, info.channels);
}

static const pw_stream_events kEvents = [] {
    pw_stream_events e{};
    e.version = PW_VERSION_STREAM_EVENTS;
    e.param_changed = cbParam;
    e.process = cbProcess;
    return e;
}();

Audio::Audio() : ring_(Cap) {
    pw_init(nullptr, nullptr);
    loop_ = pw_thread_loop_new("osci-audio", nullptr);
    if (!loop_ || pw_thread_loop_start(loop_) < 0) error_ = "cannot start PipeWire loop";
}

Audio::~Audio() {
    close();
    if (loop_) {
        pw_thread_loop_stop(loop_);
        pw_thread_loop_destroy(loop_);
    }
    pw_deinit();
}

void Audio::close() {
    if (!loop_ || !stream) return;
    pw_thread_loop_lock(loop_);
    pw_stream_destroy(stream);
    stream = nullptr;
    pw_thread_loop_unlock(loop_);
}

bool Audio::open(Source s, const std::string& target) {
    close();
    if (!loop_) return false;
    error_.clear();
    graphRate_ = 0;
    pw_thread_loop_lock(loop_);
    auto* props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
                                    PW_KEY_MEDIA_ROLE, "Music", PW_KEY_NODE_NAME, "osci",
                                    PW_KEY_APP_NAME, "osci", nullptr);
    if (s == Monitor) pw_properties_set(props, PW_KEY_STREAM_CAPTURE_SINK, "true");
    if (!target.empty()) pw_properties_set(props, PW_KEY_TARGET_OBJECT, target.c_str());
    stream = pw_stream_new_simple(pw_thread_loop_get_loop(loop_), "osci", props, &kEvents, this);
    int rc = -1;
    if (stream) {
        uint8_t buf[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
        spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32;
        info.channels = 2;
        info.rate = uint32_t(wantRate_);  // 0 = whatever the graph runs at, no resampling
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        const spa_pod* params[1] = {spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info)};
        rc = pw_stream_connect(stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                               pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                               PW_STREAM_FLAG_RT_PROCESS),
                               params, 1);
    }
    if (rc < 0) error_ = "no PipeWire";
    tap_.r = w_.load();
    pw_thread_loop_unlock(loop_);
    return rc >= 0;
}

void Audio::onFormat(int rate, int channels) {
    if (rate > 0) rate_ = rate;
    channels_ = std::max(1, channels);
}

void Audio::onProcess() {  // realtime thread: no locks, no allocation
    pw_buffer* b = pw_stream_dequeue_buffer(stream);
    if (!b) return;
    const spa_data& d = b->buffer->datas[0];
    if (d.data && d.chunk) {
        uint32_t off = std::min(d.chunk->offset, d.maxsize);
        uint32_t size = std::min(d.chunk->size, d.maxsize - off);
        auto* src = reinterpret_cast<const float*>(static_cast<const uint8_t*>(d.data) + off);
        uint32_t n = size / (sizeof(float) * channels_);
        take(src, n, channels_);
    }
    pw_stream_queue_buffer(stream, b);
    pw_time t{};
    if (pw_stream_get_time_n(stream, &t, sizeof t) == 0 && t.rate.num == 1) graphRate_ = int(t.rate.denom);
}

bool Audio::rateChanged(double dt) {
    int g = graphRate_;
    if (g == rate()) triedRate_ = 0;
    if (g < 8000 || g > 768000 || g == rate() || g == triedRate_) { mismatch_ = 0; return false; }
    if ((mismatch_ += dt) < 1) return false;
    mismatch_ = 0;
    wantRate_ = triedRate_ = g;  // ask once per rate, so a refusal can't make us loop
    return true;
}

// ---------------------------------------------------------------------------
struct Output::Impl {
    pw_thread_loop* loop = nullptr;
    pw_stream* stream = nullptr;
    Fill fill = nullptr;
    void* user = nullptr;
};

static void cbFill(void* v) {
    auto* o = static_cast<Output::Impl*>(v);
    pw_buffer* b = pw_stream_dequeue_buffer(o->stream);
    if (!b) return;
    spa_data& d = b->buffer->datas[0];
    if (d.data) {
        constexpr uint32_t Stride = 2 * sizeof(float);
        uint32_t n = d.maxsize / Stride;
        if (b->requested) n = std::min(n, uint32_t(b->requested));
        o->fill(o->user, static_cast<float*>(d.data), n);
        d.chunk->offset = 0;
        d.chunk->stride = Stride;
        d.chunk->size = n * Stride;
    }
    pw_stream_queue_buffer(o->stream, b);
}
static const pw_stream_events kOutEvents = [] {
    pw_stream_events e{};
    e.version = PW_VERSION_STREAM_EVENTS;
    e.process = cbFill;
    return e;
}();

Output::Output() : d_(new Impl) {
    pw_init(nullptr, nullptr);
    d_->loop = pw_thread_loop_new("osci-player", nullptr);
    if (d_->loop && pw_thread_loop_start(d_->loop) < 0) { pw_thread_loop_destroy(d_->loop); d_->loop = nullptr; }
}
Output::~Output() {
    stop();
    if (d_->loop) { pw_thread_loop_stop(d_->loop); pw_thread_loop_destroy(d_->loop); }
    pw_deinit();
    delete d_;
}
void Output::stop() {
    if (!d_->stream) return;
    pw_thread_loop_lock(d_->loop);
    pw_stream_destroy(d_->stream);
    d_->stream = nullptr;
    pw_thread_loop_unlock(d_->loop);
}
bool Output::start(int rate, const std::string& sink, Fill fill, void* user) {
    stop();
    if (!d_->loop) return false;
    d_->fill = fill;
    d_->user = user;
    pw_thread_loop_lock(d_->loop);
    auto* props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback", PW_KEY_MEDIA_ROLE,
                                    "Music", PW_KEY_NODE_NAME, "osci-player", PW_KEY_APP_NAME, "osci", nullptr);
    pw_properties_setf(props, PW_KEY_NODE_RATE, "1/%d", rate);  // ask the graph for the file's rate
    if (!sink.empty()) pw_properties_set(props, PW_KEY_TARGET_OBJECT, sink.c_str());
    d_->stream = pw_stream_new_simple(pw_thread_loop_get_loop(d_->loop), "osci", props, &kOutEvents, d_);
    int rc = -1;
    if (d_->stream) {
        uint8_t buf[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
        spa_audio_info_raw fmt{};
        fmt.format = SPA_AUDIO_FORMAT_F32;
        fmt.channels = 2;
        fmt.rate = uint32_t(rate);
        fmt.position[0] = SPA_AUDIO_CHANNEL_FL;
        fmt.position[1] = SPA_AUDIO_CHANNEL_FR;
        const spa_pod* params[1] = {spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &fmt)};
        rc = pw_stream_connect(d_->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                               pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                               PW_STREAM_FLAG_RT_PROCESS),
                               params, 1);
    }
    pw_thread_loop_unlock(d_->loop);
    return rc >= 0;
}
void Output::pause(bool p) {
    if (!d_->stream) return;
    pw_thread_loop_lock(d_->loop);
    pw_stream_set_active(d_->stream, !p);
    pw_thread_loop_unlock(d_->loop);
}
#endif
