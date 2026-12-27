// osci as a VST3 effect: passes the track through untouched (unless told to draw with it) and
// shows it on the same scope as the application. The editor owns its window, GL context and drawing thread, so it
// neither needs nor blocks the host's event loop.
#include "draws.h"
#include "scope.h"
#include "window.h"

#include "public.sdk/source/common/pluginview.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/keycodes.h"
#include "pluginterfaces/gui/iplugview.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <locale>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

using namespace Steinberg;
using namespace Steinberg::Vst;

// Track audio on its way to the editor, and the look, which outlives the editor.
struct Shared {
    static constexpr uint64_t Cap = 1u << 18;
    std::vector<Frame> ring = std::vector<Frame>(Cap);
    std::atomic<uint64_t> w{0};
    std::atomic<uint32_t> block{0};
    std::atomic<int> rate{48000};

    std::mutex lock;      // never taken by the audio thread
    std::string state;    // settings, then the drawing
    int version = 0;      // goes up when the host loads a state
    std::atomic<int> editorW{1100}, editorH{700};
    Draws draws;
};

static std::string saveState(Scope& s, Shared& shared) {
    std::ostringstream f;
    f.imbue(std::locale::classic());
    s.st.write(f);
    f << "editorW " << shared.editorW << "\neditorH " << shared.editorH << '\n';
    s.writeStrokes(f);
    f << shared.draws.save();
    return f.str();
}

static void loadState(Scope& s, const std::string& text) {
    std::istringstream f(text);
    f.imbue(std::locale::classic());
    s.st.read(f);
    s.st.source = std::min(s.st.source, 1);
    s.strokes = Scope::readStrokes(text);
    s.gen.setDrawing(s.strokes);
    s.panel.invalidate();
}

// Resizing from within: some hosts (MuseScore) give the editor a fixed window, but will
// change it when asked. The drawing thread sees the drag, and the interface thread asks.
class Editor : public CPluginView
#ifdef __linux__
    , public Linux::ITimerHandler
#endif
{
public:
    static constexpr int MinW = 420, MinH = 320;

    explicit Editor(std::shared_ptr<Shared> s) : shared_(std::move(s)) { rect = {0, 0, shared_->editorW, shared_->editorH}; }
    ~Editor() override { stop(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override {
        return type && strcmp(type, HostWindow::type()) == 0 ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API attached(void* parent, FIDString type) override {
        if (isPlatformTypeSupported(type) != kResultTrue) return kResultFalse;
        stop();
        window_ = HostWindow::create();
        window_->tick = [this] { applyDrag(); };
        wantW_ = wantH_ = 0;
        if (!window_->attach(parent, std::max<int>(1, rect.getWidth()), std::max<int>(1, rect.getHeight()))) {
            window_.reset();
            return kResultFalse;
        }
        quit_ = false;
        thread_ = std::thread([this] {
            try {
                show(*window_);
            } catch (const std::exception& e) {
                fprintf(stderr, "osci: %s\n", e.what());
            }
            window_->end();
        });
        return CPluginView::attached(parent, type);
    }
    tresult PLUGIN_API removed() override {
        stop();
        return CPluginView::removed();
    }
    tresult PLUGIN_API onSize(ViewRect* r) override {
        if (!r) return kInvalidArgument;
        rect = *r;
        shared_->editorW = std::max<int>(MinW, r->getWidth());
        shared_->editorH = std::max<int>(MinH, r->getHeight());
        if (window_) window_->resize(std::max<int>(1, r->getWidth()), std::max<int>(1, r->getHeight()));
        return kResultTrue;
    }
    tresult PLUGIN_API setFrame(IPlugFrame* f) override {
#ifdef __linux__
        if (loop_) loop_->unregisterTimer(this);
        loop_ = nullptr;
        if (f) {
            Linux::IRunLoop* l = nullptr;
            if (f->queryInterface(Linux::IRunLoop::iid, reinterpret_cast<void**>(&l)) == kResultOk && l) {
                loop_ = owned(l);
                if (l->registerTimer(this, 15) != kResultOk) loop_ = nullptr;
            }
        }
        grip_ = loop_ != nullptr;
#else
        grip_ = f != nullptr;
#endif
        return CPluginView::setFrame(f);
    }
#ifdef __linux__
    void PLUGIN_API onTimer() override { applyDrag(); }
    DELEGATE_REFCOUNT(CPluginView)
    tresult PLUGIN_API queryInterface(const TUID id, void** obj) override {
        QUERY_INTERFACE(id, obj, Linux::ITimerHandler::iid, Linux::ITimerHandler)
        return CPluginView::queryInterface(id, obj);
    }
#endif
    // Hosts that keep the keyboard to themselves pass it on here.
    tresult PLUGIN_API onKeyDown(char16 key, int16 code, int16 modifiers) override {
        if (!typing_ || !window_ || (modifiers & (kCommandKey | kControlKey))) return kResultFalse;
        const unsigned c = code == KEY_RETURN || code == KEY_ENTER ? 13 : code == KEY_BACK ? 8 : code == KEY_ESCAPE ? 27 : code == KEY_SPACE ? 32 : code >= KEY_NUMPAD0 && code <= KEY_NUMPAD9 ? unsigned('0' + code - KEY_NUMPAD0) : key;
        window_->postText(c);
        return kResultTrue;
    }
    tresult PLUGIN_API canResize() override { return kResultTrue; }
    tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override {
        r->right = r->left + std::max<int>(MinW, r->getWidth());
        r->bottom = r->top + std::max<int>(MinH, r->getHeight());
        return kResultTrue;
    }

private:
    std::shared_ptr<Shared> shared_;
    std::atomic<bool> quit_{false};
    std::unique_ptr<HostWindow> window_;
    std::thread thread_;
    std::atomic<bool> typing_{false};
    std::atomic<bool> grip_{false};             // the host can be asked for another size
    std::atomic<int> wantW_{0}, wantH_{0};      // the size being dragged to, in window pixels
#ifdef __linux__
    IPtr<Linux::IRunLoop> loop_;
#endif

    void applyDrag() {  // interface thread
        const int w = wantW_.exchange(0), h = wantH_.exchange(0);
        if (!w || !h || !plugFrame || !window_) return;
        const double unit = window_->pixelsPerUnit();
        ViewRect r(0, 0, int(w / unit + .5), int(h / unit + .5));
        checkSizeConstraint(&r);
        if (r.getWidth() != rect.getWidth() || r.getHeight() != rect.getHeight()) plugFrame->resizeView(this, &r);
    }

    static int dot(int h) { return std::max(2, h / 350); }
    static void drawGrip(int w, int unit, const double* c) {  // dots along the corner
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glEnable(GL_SCISSOR_TEST);
        glClearColor(float(c[0]), float(c[1]), float(c[2]), 1);
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3 - i; k++) {
                glScissor(w - (2 * i + 2) * unit, (2 * k + 1) * unit, unit, unit);
                glClear(GL_COLOR_BUFFER_BIT);
            }
        glDisable(GL_SCISSOR_TEST);
    }

    void stop() {
        quit_ = true;
        if (thread_.joinable()) thread_.join();
        if (window_) window_->detach();
        window_.reset();
    }

    void show(HostWindow& win) {
        win.begin();
        Scope scope;
        scope.testSource = 1;
        scope.panel.suffix = "vst";
        scope.init();
        scope.panel.section("INPUT", 1);
        scope.panel.select("SOURCE", &scope.st.source, {"TRACK", "TEST SIGNAL"});
        scope.panel.select("PATTERN", &scope.st.pattern,
                           std::vector<std::string>(Generator::Names, Generator::Names + Generator::Model));
        scope.panel.toggle("SYNC WITH APP", &scope.st.sync);
        scope.panel.endRow();
        scope.panel.keyboard = true;
        DrawsView draws(shared_->draws, scope);
        scope.addControls(nullptr, [&] { draws.controls(); });

        Tap tap;
        ConfigSync sync;
        bool synced = false;
        std::vector<Frame> in;
        std::vector<WinEvent> events;
        int version = -1, fpsN = 0;
        float mx = 0, my = 0;
        bool crosshair = false, resizing = false;
        float grabX = 0, grabY = 0;
        int w = 1, h = 1;
        double last = seconds(), fpsT = last, saveT = last;
        while (!quit_) {
            {
                std::lock_guard g(shared_->lock);
                if (version != shared_->version) version = shared_->version, loadState(scope, shared_->state), synced = false;
            }
            // Switching sync on, or opening a project that has it on, takes the app's look.
            if (scope.st.sync && !synced) sync.adopt(scope.st), scope.panel.invalidate();
            else if (scope.st.sync && sync.poll(scope.st)) scope.panel.invalidate();
            synced = scope.st.sync;
            if (synced) scope.caption.sync();
            win.events(events);
            for (const WinEvent& e : events) {
                const float dy = e.y - my;
                if (e.kind != WinEvent::Wheel && e.kind != WinEvent::Text) mx = e.x, my = e.y;
                if (e.kind == WinEvent::Down && grip_ && e.x > float(w - 9 * dot(h)) && e.y > float(h - 9 * dot(h))) {
                    resizing = true;
                    grabX = float(w) - e.x;
                    grabY = float(h) - e.y;
                    continue;
                }
                if (resizing) {
                    if (e.kind == WinEvent::Up) resizing = false;
                    if (e.kind == WinEvent::Up || e.kind == WinEvent::Move) wantW_ = std::max(1, int(e.x + grabX)), wantH_ = std::max(1, int(e.y + grabY));
                    continue;
                }
                if (draws.mouse(e)) continue;
                switch (e.kind) {
                case WinEvent::Text: scope.panel.key(e.text); break;
                case WinEvent::Wheel: scope.wheel(e.x, e.y, e.d, e.fine); break;
                case WinEvent::Right: scope.down(e.x, e.y, 1, true); break;
                case WinEvent::Down:
                    if (!scope.down(e.x, e.y, e.twice ? 2 : 1) && e.twice) scope.st.panel = !scope.st.panel;
                    break;
                case WinEvent::Up: scope.up(); break;
                case WinEvent::Move: scope.move(e.x, e.y, dy, e.fine); break;
                }
            }
            win.startFrame();
            win.size(w, h);
            scope.layout(w, h);
            win.typing(typing_ = scope.panel.asking() || scope.panel.picking());
            if (bool c = (scope.drawMode() || draws.crosshair()) && scope.overTube(mx); c != crosshair) crosshair = c, win.crosshair(c);

            double t = seconds(), dt = std::clamp(t - last, 1e-4, .1);
            last = t;
            const bool test = scope.st.source == scope.testSource;
            draws.frame(!test);
            const bool drawn = draws.drawing();
            const int rate = test ? Generator::Rate : drawn ? draws.rate() : shared_->rate.load();
            if (scope.hold) in.clear();
            else if (test) scope.gen.render(scope.st.pattern, dt, in);
            else if (drawn) draws.read(dt, in);
            else tap.read(shared_->ring.data(), Shared::Cap, shared_->w.load(std::memory_order_acquire), shared_->block, rate, dt, in);
            scope.step(in, rate, dt);
            scope.draw(0, false);
            draws.draw();
            if (grip_) drawGrip(w, dot(h), scope.panel.tone(Panel::Rule));
            win.swap();

            fpsN++;
            if (t - fpsT >= .5) {
                bool ok = test || (drawn ? draws.flowing() : tap.live());
                auto* msg = scope.message();
                std::string s = scope.hold ? "HOLD" : !test ? (ok ? "LIVE" : "NO SIGNAL") : !scope.drawMode() ? "TEST SIGNAL" :
                                scope.strokes.empty() ? "DRAW ON THE SCREEN" : "DRAWING";
                scope.panel.setStatus(scope.panel.cased(s), msg ? *msg : fmt("%.1f kHz", (test ? rate : shared_->rate.load()) / 1e3) + fmt("   %.0f fps", fpsN / (t - fpsT)), ok);
                fpsT = t;
                fpsN = 0;
            }
            if (t - saveT > .25) saveT = t, publish(scope, version);
            // Without vsync (hidden window, some drivers) don't spin.
            if (double left = 1 / 300. - (seconds() - t); left > 0)
                std::this_thread::sleep_for(std::chrono::duration<double>(left));
        }
        scope.stopRecording();
        publish(scope, version);
    }

    void publish(Scope& s, int version) {
        std::string text = saveState(s, *shared_);
        std::lock_guard g(shared_->lock);
        if (version == shared_->version) shared_->state = std::move(text);  // else the host just loaded a newer one
    }
};

class Osci : public SingleComponentEffect {
public:
    static FUnknown* create(void*) { return static_cast<IAudioProcessor*>(new Osci); }

    tresult PLUGIN_API initialize(FUnknown* context) override {
        if (tresult r = SingleComponentEffect::initialize(context); r != kResultOk) return r;
        addAudioInput(STR16("In"), SpeakerArr::kStereo);
        addAudioOutput(STR16("Out"), SpeakerArr::kStereo);
        // Start with the look the application was last left in.
        Settings s;
        std::ifstream f(configFile());
        f.imbue(std::locale::classic());
        s.read(f);
        s.source = 0;
        s.panel = s.sync = true;
        std::ostringstream o;
        o.imbue(std::locale::classic());
        s.write(o);
        shared_->state = o.str();
        return kResultOk;
    }

    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in, int32 ni, SpeakerArrangement* out, int32 no) override {
        if (ni != 1 || no != 1 || in[0] != out[0] || (in[0] != SpeakerArr::kStereo && in[0] != SpeakerArr::kMono)) return kResultFalse;
        return SingleComponentEffect::setBusArrangements(in, ni, out, no);
    }
    tresult PLUGIN_API canProcessSampleSize(int32 s) override { return s == kSample32 || s == kSample64 ? kResultTrue : kResultFalse; }
    tresult PLUGIN_API setupProcessing(ProcessSetup& s) override {
        shared_->rate = int(s.sampleRate + .5);
        shared_->draws.start(shared_->rate);
        return SingleComponentEffect::setupProcessing(s);
    }
    tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }

    tresult PLUGIN_API process(ProcessData& d) override {
        if (d.numSamples <= 0 || d.numOutputs < 1 || d.outputs[0].numChannels < 1) return kResultOk;
        return d.symbolicSampleSize == kSample64 ? pass<double>(d, d.numInputs ? d.inputs[0].channelBuffers64 : nullptr, d.outputs[0].channelBuffers64)
                                                 : pass<float>(d, d.numInputs ? d.inputs[0].channelBuffers32 : nullptr, d.outputs[0].channelBuffers32);
    }

    tresult PLUGIN_API getState(IBStream* s) override {
        if (!s) return kInvalidArgument;
        std::string text;
        {
            std::lock_guard g(shared_->lock);
            text = shared_->state;
        }
        int32 done = 0;
        return s->write(text.data(), int32(text.size()), &done) == kResultOk && done == int32(text.size()) ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API setState(IBStream* s) override {
        if (!s) return kInvalidArgument;
        std::string text;
        char buf[4096];
        int32 n = 0;
        while (text.size() < (64u << 20) && s->read(buf, sizeof buf, &n) == kResultOk && n > 0) text.append(buf, size_t(n));
        if (text.empty()) return kResultFalse;
        shared_->draws.load(text);
        std::lock_guard g(shared_->lock);
        std::istringstream f(text);
        std::string k;
        double v;
        while (f >> k >> v) {  // settings, up to the drawing
            if (k == "strokes") break;
            if (k == "editorW" && v >= Editor::MinW && v < 16384) shared_->editorW = int(v);
            if (k == "editorH" && v >= Editor::MinH && v < 16384) shared_->editorH = int(v);
        }
        shared_->state = std::move(text);
        shared_->version++;
        return kResultOk;
    }

    IPlugView* PLUGIN_API createView(FIDString name) override {
        return name && strcmp(name, ViewType::kEditor) == 0 ? new Editor(shared_) : nullptr;
    }

private:
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();

    template <class T> tresult pass(ProcessData& d, T** in, T** out) {
        const int32 ni = in ? d.inputs[0].numChannels : 0, no = d.outputs[0].numChannels;
        const size_t bytes = size_t(d.numSamples) * sizeof(T);
        if (ni > 0) {  // before the copy: buffers may be shared
            const T *l = in[0], *r = in[ni > 1 ? 1 : 0];
            uint64_t w = shared_->w.load(std::memory_order_relaxed);
            if (d.processMode != kOffline && l && r) {
                for (int32 i = 0; i < d.numSamples; i++) {
                    float a = float(l[i]), b = float(r[i]);
                    shared_->ring[(w + uint64_t(i)) & (Shared::Cap - 1)] = {std::isfinite(a) ? a : 0.f, std::isfinite(b) ? b : 0.f};
                }
                shared_->block.store(uint32_t(d.numSamples), std::memory_order_relaxed);
                shared_->w.store(w + uint64_t(d.numSamples), std::memory_order_release);
            }
        }
        for (int32 c = 0; c < no; c++) {
            if (!out[c]) continue;
            if (c < ni && in[c]) { if (out[c] != in[c]) memcpy(out[c], in[c], bytes); }
            else memset(out[c], 0, bytes);
        }
        if (no > 0 && out[0] && (no < 2 || out[1]) && shared_->draws.run(out[0], out[no > 1 ? 1 : 0], size_t(d.numSamples), d.processMode == kOffline)) return d.outputs[0].silenceFlags = 0, kResultOk;
        d.outputs[0].silenceFlags = ni > 0 ? d.inputs[0].silenceFlags : (1ull << no) - 1;
        return kResultOk;
    }
};

static const FUID kOsciUID(0x6F736369, 0x58594352, 0x5476A1D3, 0x20261226);

BEGIN_FACTORY_DEF("osci", "", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(kOsciUID), PClassInfo::kManyInstances, kVstAudioEffectClass, "osci", 0, "Fx|Analyzer", "0.4.5",
           kVstVersionString, Osci::create)
END_FACTORY
