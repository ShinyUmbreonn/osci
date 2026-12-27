// Capture and playback for Windows and macOS (experimental).
#ifndef __linux__
#include "audio.h"
#include "output.h"
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#include <miniaudio.h>
#include <algorithm>
#include <cctype>

#ifdef _WIN32
// Stands in for speakers where there are none: keeps time, makes no sound.
static ma_context* nowhere() {
    static ma_context c;
    static const ma_backend none = ma_backend_null;
    static const bool ok = ma_context_init(&none, 1, nullptr, &c) == MA_SUCCESS;
    return ok ? &c : nullptr;
}
#endif

// One context for the program's lifetime.
static ma_context* context() {
    static ma_context c;
    static const bool ok = ma_context_init(nullptr, 0, nullptr, &c) == MA_SUCCESS;
    return ok ? &c : nullptr;
}
static std::string lower(std::string s) {
    for (char& c : s) c = char(tolower((unsigned char)c));
    return s;
}
// The device whose name contains one of the words. The answer is overwritten by the next call.
static const ma_device_id* find(bool playback, const std::vector<std::string>& words) {
    static ma_device_id id;
    ma_device_info *out = nullptr, *in = nullptr;
    ma_uint32 no = 0, ni = 0;
    if (!context() || ma_context_get_devices(context(), &out, &no, &in, &ni) != MA_SUCCESS) return nullptr;
    for (ma_uint32 i = 0; i < (playback ? no : ni); i++) {
        const ma_device_info& d = (playback ? out : in)[i];
        for (auto& w : words)
            if (lower(d.name).find(lower(w)) != std::string::npos) return id = d.id, &id;
    }
    return nullptr;
}

Audio::Audio() : ring_(Cap) {}
Audio::~Audio() { close(); }
void Audio::onProcess() {}
void Audio::onFormat(int, int) {}
bool Audio::rateChanged(double) { return false; }

void Audio::close() {
    if (!device) return;
    ma_device_uninit(device);
    delete device;
    device = nullptr;
}

bool Audio::open(Source s, const std::string& target) {
    close();
    error_.clear();
    if (!context()) { error_ = "no audio system"; return false; }
    const ma_device_id* id = nullptr;
    ma_device_type type = ma_device_type_capture;
#ifdef _WIN32
    if (s == Monitor) type = ma_device_type_loopback;
    if (!target.empty()) id = find(s == Monitor, {target});
#else  // macOS has no way to listen in on the speakers without a virtual device
    if (!target.empty()) id = find(false, {target});
    else if (s == Monitor) {
        id = find(false, {"blackhole", "loopback", "soundflower"});
        if (!id) { error_ = "NEEDS BLACKHOLE (OR OPEN A FILE)"; return false; }
    }
#endif
    ma_device_config c = ma_device_config_init(type);
    c.capture.pDeviceID = id;
    c.capture.format = ma_format_f32;
    c.capture.channels = 2;
    c.sampleRate = 0;  // the device's own, no resampling
    c.pUserData = this;
    c.dataCallback = [](ma_device* d, void*, const void* in, ma_uint32 n) {
        if (in) static_cast<Audio*>(d->pUserData)->take(static_cast<const float*>(in), n, int(d->capture.channels));
    };
    device = new ma_device;
    if (ma_device_init(context(), &c, device) != MA_SUCCESS) {
        delete device;
        device = nullptr;
        error_ = s == Mic ? "NO MICROPHONE" : "NO SOUND DEVICE";
        return false;
    }
    rate_ = int(device->sampleRate);
    tap_.r = w_.load();
    if (ma_device_start(device) != MA_SUCCESS) { close(); error_ = "NO SOUND DEVICE"; return false; }
    return true;
}

struct Output::Impl {
    ma_device device{};
    bool on = false;
    Fill fill = nullptr;
    void* user = nullptr;
};
Output::Output() : d_(new Impl) {}
Output::~Output() { stop(); delete d_; }
void Output::stop() {
    if (d_->on) ma_device_uninit(&d_->device);
    d_->on = false;
}
bool Output::start(int rate, const std::string& sink, Fill fill, void* user) {
    stop();
    silent_ = false;
#ifndef _WIN32
    if (!context()) return false;
#endif
    d_->fill = fill;
    d_->user = user;
    ma_device_config c = ma_device_config_init(ma_device_type_playback);
    c.playback.pDeviceID = sink.empty() ? nullptr : find(true, {sink});
    c.playback.format = ma_format_f32;
    c.playback.channels = 2;
    c.sampleRate = ma_uint32(rate);
    c.noClip = MA_TRUE;
    c.pUserData = d_;
    c.dataCallback = [](ma_device* d, void* out, const void*, ma_uint32 n) {
        auto* o = static_cast<Impl*>(d->pUserData);
        o->fill(o->user, static_cast<float*>(out), n);
    };
    auto open = [&](ma_context* on) {
        if (!on || ma_device_init(on, &c, &d_->device) != MA_SUCCESS) return false;
        d_->on = true;
        if (ma_device_start(&d_->device) != MA_SUCCESS) { stop(); return false; }
        return true;
    };
    if (open(context())) return true;
#ifdef _WIN32
    c.playback.pDeviceID = nullptr;
    return silent_ = open(nowhere());
#else
    return false;
#endif
}
void Output::pause(bool p) {
    if (!d_->on) return;
    if (p) ma_device_stop(&d_->device); else ma_device_start(&d_->device);
}
#endif
