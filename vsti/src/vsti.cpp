// osci as an instrument: Vital makes the sound, osci shows it, and Vital's options are more
// pages of osci's panel. The editor is that of osci's own plug-in (../vst/osci_vst.cpp), with those added.
#include "draws.h"
#include "engine.h"
#include "font.h"
#include "pages.h"
#include "scope.h"
#include "window.h"

#include "public.sdk/source/common/pluginview.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/keycodes.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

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
    std::atomic<int> editorW{1160}, editorH{720};

    Draws draws;
    Engine vital;
    std::shared_ptr<Probe> probe = std::make_shared<Probe>();  // for the graphs; starts with the first editor
    std::string trouble;  // why there is no Vital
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
    static constexpr int MinW = 640, MinH = 360;

    explicit Editor(std::shared_ptr<Shared> s) : shared_(std::move(s)) { rect = {0, 0, shared_->editorW, shared_->editorH}; }
    ~Editor() override { stop(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override {
        return type && strcmp(type, HostWindow::type()) == 0 ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API attached(void* parent, FIDString type) override {
        if (isPlatformTypeSupported(type) != kResultTrue) return kResultFalse;
        stop();
        window_ = HostWindow::create();
        window_->tick = [this] { applyDrag(); shared_->vital.tick(); };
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
    void PLUGIN_API onTimer() override { applyDrag(); shared_->vital.tick(); }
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

    static const std::string& fontOf(const Theme& t) {
        static thread_local int is[2] = {-1, -1};
        static thread_local std::string name;
        if (is[0] != t.font[0] || is[1] != t.font[1]) {
            std::copy_n(t.font, 2, is);
            name = kDefaultFont;
            for (auto& n : fontNames()) {
                int k[2];
                Theme::hash(n, k);
                if (std::equal(k, k + 2, is)) { name = n; break; }
            }
        }
        return name;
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
        scope.panel.suffix = "vst(i)";
        scope.init();
        scope.panel.keyboard = true;
        Pages pages(shared_->vital, scope.panel, shared_->probe);
        const bool plays = shared_->trouble.empty();
        if (plays) pages.chooser(0);
        else scope.say(shared_->trouble);
        scope.panel.section("INPUT", 1);
        scope.panel.select("SOURCE", &scope.st.source, {"VITAL", "TEST SIGNAL"});
        scope.panel.select("PATTERN", &scope.st.pattern,
                           std::vector<std::string>(Generator::Names, Generator::Names + Generator::Model));
        DrawsView draws(shared_->draws, scope);
        if (plays) scope.heading = [&](int page) { pages.chooser(page); };
        scope.addControls(nullptr, [&] {
            draws.controls();
            scope.panel.section("SETTINGS");
            scope.panel.toggle("SYNC WITH APP", &scope.st.sync);
            scope.panel.endRow();
        }, plays ? Pages::First : -1);
        if (plays) pages.build();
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
                if (e.kind == WinEvent::Text) { scope.panel.key(e.text); continue; }
                if (e.kind != WinEvent::Wheel) mx = e.x, my = e.y;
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
                case WinEvent::Text: break;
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
            if (plays) {
                pages.sync();
                if (scope.st.panel) pages.draw(w - scope.panelW, h, scope.st.crt(), dt);
                if (std::string m = pages.message(); !m.empty()) scope.say(m);
            }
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

class OsciVsti : public SingleComponentEffect, public IMidiMapping {
    // Host side numbers of the options, and of every MIDI controller on every channel.
    static constexpr ParamID Options = 1000, Midi = 100000, Controls = kCountCtrlNumber;

public:
    static FUnknown* create(void*) { return static_cast<IAudioProcessor*>(new OsciVsti); }
    OBJ_METHODS(OsciVsti, SingleComponentEffect)
    DEFINE_INTERFACES
        DEF_INTERFACE(IMidiMapping)
    END_DEFINE_INTERFACES(SingleComponentEffect)
    REFCOUNT_METHODS(SingleComponentEffect)

    tresult PLUGIN_API initialize(FUnknown* context) override {
        if (tresult r = SingleComponentEffect::initialize(context); r != kResultOk) return r;
        addEventInput(STR16("Notes"), 16);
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

        if (Engine& v = shared_->vital; v.open(shared_->trouble)) {
            for (size_t i = 0; i < v.options().size(); i++) {
                const Option& k = v.options()[i];
                String128 name;
                UString(name, 128).fromAscii(k.shown.c_str());
                parameters.addParameter(name, nullptr, k.choices.empty() ? 0 : int32(k.choices.size()) - 1, k.def, ParameterInfo::kCanAutomate, ParamID(Options + i));
                setParamNormalized(ParamID(Options + i), v.value(int(i)));
            }
            // Hosts keep a project's sounds up to date by what they hear of here.
            v.turned = [this](int i, float x) {
                const ParamID id = ParamID(Options) + ParamID(i);
                setParamNormalized(id, x);
                beginEdit(id); performEdit(id, x); endEdit(id);
            };
            v.loaded = [this] {
                follow();
                if (componentHandler) componentHandler->restartComponent(kParamValuesChanged);
                const ParamID id = Options;  // any will do: something changed
                beginEdit(id); performEdit(id, getParamNormalized(id)); endEdit(id);
                setDirty(true);
            };
        }
        for (int32 c = 0; c < 16; c++)
            for (int32 k = 0; k < int32(Controls); k++)
                parameters.addParameter(STR16("MIDI"), nullptr, 0, k == kPitchBend ? .5 : 0, ParameterInfo::kIsHidden, ParamID(Midi + ParamID(c) * Controls + ParamID(k)));
        std::fill_n(mod_, 16, -1), std::fill_n(bend_, 16, -1);
        in_.notes.reserve(1024); in_.midi.reserve(4096); in_.values.reserve(8192);
        return kResultOk;
    }

    tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16 channel, CtrlNumber k, ParamID& id) override {
        if (bus || channel < 0 || channel >= 16 || k < 0 || k >= int32(Controls)) return kResultFalse;
        id = Midi + ParamID(channel) * Controls + ParamID(k);
        return kResultTrue;
    }
    tresult PLUGIN_API getParamStringByValue(ParamID id, ParamValue v, String128 s) override {
        if (const size_t i = id - Options; id >= Options && i < shared_->vital.options().size()) return UString(s, 128).fromAscii(shared_->vital.say(int(i), v).c_str()), kResultOk;
        return SingleComponentEffect::getParamStringByValue(id, v, s);
    }

    tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32 ni, SpeakerArrangement* out, int32 no) override {
        return ni == 0 && no == 1 && out[0] == SpeakerArr::kStereo ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 s) override { return s == kSample32 ? kResultTrue : kResultFalse; }
    tresult PLUGIN_API setupProcessing(ProcessSetup& s) override {
        shared_->rate = int(s.sampleRate + .5);
        shared_->draws.start(shared_->rate);
        rate_ = s.sampleRate;
        block_ = uint32(std::max(1, s.maxSamplesPerBlock));
        if (active_) shared_->vital.deactivate(), shared_->vital.activate(rate_, block_);
        return SingleComponentEffect::setupProcessing(s);
    }
    tresult PLUGIN_API setActive(TBool on) override {
        active_ = on;
        on ? shared_->vital.activate(rate_, block_) : shared_->vital.deactivate();
        return SingleComponentEffect::setActive(on);
    }
    tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
    uint32 PLUGIN_API getLatencySamples() override { return shared_->vital.latency(); }
    uint32 PLUGIN_API getTailSamples() override { return kInfiniteTail; }
    uint32 PLUGIN_API getProcessContextRequirements() override {
        return IProcessContextRequirements::kNeedTempo | IProcessContextRequirements::kNeedTransportState | IProcessContextRequirements::kNeedProjectTimeMusic;
    }

    tresult PLUGIN_API process(ProcessData& d) override {
        Engine& vital = shared_->vital;
        const int32 most = int32(vital.options().size());
        if (d.inputParameterChanges)
            for (int32 q = 0; q < d.inputParameterChanges->getParameterCount(); q++) {
                IParamValueQueue* l = d.inputParameterChanges->getParameterData(q);
                if (!l) continue;
                const ParamID id = l->getParameterId();
                for (int32 k = 0; k < l->getPointCount(); k++) {
                    int32 at = 0;
                    ParamValue v = 0;
                    if (l->getPoint(k, at, v) != kResultOk) continue;
                    at = std::clamp(at, 0, std::max(0, d.numSamples - 1));
                    if (id >= Options && id < Options + ParamID(most)) {
                        if (in_.values.size() < in_.values.capacity()) vital.change(in_, uint32(at), int(id - Options), std::clamp(v, 0., 1.));
                    } else if (id >= Midi && id < Midi + 16 * Controls && in_.midi.size() < in_.midi.capacity()) {
                        const int c = int((id - Midi) / Controls), n = int((id - Midi) % Controls), x = int(std::lround(std::clamp(v, 0., 1.) * (n == kPitchBend ? 16383 : 127)));
                        if (n == kCtrlModWheel) mod_[c] = x;
                        if (n == kPitchBend) bend_[c] = x;
                        if (n < 128) in_.midi.push_back(Engine::midi(uint32(at), 0xB0 | c, n, x));
                        else if (n == kAfterTouch) in_.midi.push_back(Engine::midi(uint32(at), 0xD0 | c, x, 0));
                        else if (n == kPitchBend) in_.midi.push_back(Engine::midi(uint32(at), 0xE0 | c, x & 127, x >> 7));
                    }
                }
            }
        // A newly loaded sound has its wheels at rest, those of the keyboard may not be.
        if (const int now = vital.version(); now != seen_) {
            seen_ = now;
            for (int c = 0; c < 16; c++) {
                if (mod_[c] >= 0) in_.midi.push_back(Engine::midi(0, 0xB0 | c, 1, mod_[c]));
                if (bend_[c] >= 0) in_.midi.push_back(Engine::midi(0, 0xE0 | c, bend_[c] & 127, bend_[c] >> 7));
            }
        }
        if (d.inputEvents)
            for (int32 k = 0; k < d.inputEvents->getEventCount(); k++) {
                Event e{};
                if (d.inputEvents->getEvent(k, e) != kResultOk) continue;
                const uint32 at = uint32(std::clamp(e.sampleOffset, 0, std::max(0, d.numSamples - 1)));
                if (e.type == Event::kNoteOnEvent && in_.notes.size() < in_.notes.capacity()) in_.notes.push_back(Engine::note(at, e.noteOn.velocity > 0, e.noteOn.noteId, e.noteOn.channel, e.noteOn.pitch, e.noteOn.velocity));
                else if (e.type == Event::kNoteOffEvent && in_.notes.size() < in_.notes.capacity()) in_.notes.push_back(Engine::note(at, false, e.noteOff.noteId, e.noteOff.channel, e.noteOff.pitch, e.noteOff.velocity));
                else if (e.type == Event::kPolyPressureEvent && in_.midi.size() < in_.midi.capacity()) in_.midi.push_back(Engine::midi(at, 0xA0 | (e.polyPressure.channel & 15), e.polyPressure.pitch & 127, int(e.polyPressure.pressure * 127)));
            }
        if (d.numSamples <= 0 || d.numOutputs < 1 || d.outputs[0].numChannels < 2 || !d.outputs[0].channelBuffers32) return kResultOk;  // what came in waits for the next block

        float *l = d.outputs[0].channelBuffers32[0], *r = d.outputs[0].channelBuffers32[1];
        clap_event_transport when{};
        when.header = {sizeof when, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
        if (const ProcessContext* c = d.processContext) {
            if ((c->state & ProcessContext::kTempoValid) && c->tempo > 1 && c->tempo < 2000) when.flags |= CLAP_TRANSPORT_HAS_TEMPO, when.tempo = c->tempo;
            if (c->state & ProcessContext::kProjectTimeMusicValid) when.flags |= CLAP_TRANSPORT_HAS_BEATS_TIMELINE, when.song_pos_beats = clap_beattime(c->projectTimeMusic * CLAP_BEATTIME_FACTOR);
            if (c->state & ProcessContext::kPlaying) when.flags |= CLAP_TRANSPORT_IS_PLAYING;
        }
        const bool ok = vital.process(l, r, uint32_t(d.numSamples), in_, d.processContext ? &when : nullptr);
        if (ok) in_.clear();
        else {
            memset(l, 0, size_t(d.numSamples) * sizeof *l), memset(r, 0, size_t(d.numSamples) * sizeof *r);
            // A sound is being loaded. What was played meanwhile comes right after.
            for (auto& e : in_.notes) e.header.time = 0;
            for (auto& e : in_.midi) e.header.time = 0;
            for (auto& e : in_.values) e.header.time = 0;
        }
        d.outputs[0].silenceFlags = ok ? 0 : 3;
        if (d.processMode != kOffline) {
            uint64_t w = shared_->w.load(std::memory_order_relaxed);
            for (int32 i = 0; i < d.numSamples; i++) shared_->ring[(w + uint64_t(i)) & (Shared::Cap - 1)] = {std::isfinite(l[i]) ? l[i] : 0.f, std::isfinite(r[i]) ? r[i] : 0.f};
            shared_->block.store(uint32_t(d.numSamples), std::memory_order_relaxed);
            shared_->w.store(w + uint64_t(d.numSamples), std::memory_order_release);
        }
        if (shared_->draws.run(l, r, size_t(d.numSamples), d.processMode == kOffline)) d.outputs[0].silenceFlags = 0;
        return kResultOk;
    }

    // First osci's part, its length in front, then Vital's sound.
    tresult PLUGIN_API getState(IBStream* s) override {
        if (!s) return kInvalidArgument;
        std::string text;
        {
            std::lock_guard g(shared_->lock);
            text = shared_->state;
        }
        text = "oscivsti " + std::to_string(text.size()) + "\n" + text + shared_->vital.save();
        int32 done = 0;
        return s->write(text.data(), int32(text.size()), &done) == kResultOk && done == int32(text.size()) ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API setState(IBStream* s) override {
        if (!s) return kInvalidArgument;
        std::string text;
        char buf[16384];
        int32 n = 0;
        while (text.size() < (256u << 20) && s->read(buf, sizeof buf, &n) == kResultOk && n > 0) text.append(buf, size_t(n));
        const size_t line = text.find('\n');
        if (text.rfind("oscivsti ", 0) != 0 || line == std::string::npos) return kResultFalse;
        const size_t size = std::min<size_t>(strtoul(text.c_str() + 9, nullptr, 10), text.size() - line - 1);
        if (std::string error; line + 1 + size < text.size()) {
            if (!shared_->vital.load(text.substr(line + 1 + size), error)) fprintf(stderr, "oscivsti: %s\n", error.c_str());
            follow();
        }
        text = text.substr(line + 1, size);
        shared_->draws.load(text);
        std::lock_guard g(shared_->lock);
        std::istringstream f(text);
        f.imbue(std::locale::classic());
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
    tresult PLUGIN_API terminate() override {
        shared_->vital.turned = {};
        shared_->vital.loaded = {};
        return SingleComponentEffect::terminate();
    }

private:
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    Engine::In in_;
    double rate_ = 48000;
    uint32 block_ = 1024;
    bool active_ = false;
    int seen_ = 0, mod_[16], bend_[16];  // the wheels, -1 before they were touched

    void follow() {  // the host's copy of the values
        for (size_t i = 0; i < shared_->vital.options().size(); i++) setParamNormalized(ParamID(Options + i), shared_->vital.value(int(i)));
    }
};

static const FUID kUID(0x6F736369, 0x76737469, 0x5649544C, 0x20261227);

BEGIN_FACTORY_DEF("osci", "", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(kUID), PClassInfo::kManyInstances, kVstAudioEffectClass, "oscivsti", 0, "Instrument|Synth", "0.1.0",
           kVstVersionString, OsciVsti::create)
END_FACTORY
