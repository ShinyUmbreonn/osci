// A host like MuseScore, for an invisible screen: host PLUGIN.so "wait 1; click 1200 80; note 48; shot a.ppm; ..."
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <sstream>
#include <cstdlib>
#include <thread>
using namespace Steinberg;
using namespace Steinberg::Vst;
static int edits = 0, dirty = 0;
static bool quick = false;
class Host : public IPlugFrame, public Linux::IRunLoop, public IComponentHandler, public IComponentHandler2 {
public:
    Linux::ITimerHandler* timer = nullptr;
    ::Window win = 0; Display* d = nullptr;
    tresult PLUGIN_API resizeView(IPlugView* v, ViewRect* r) override { XResizeWindow(d, win, unsigned(r->getWidth()), unsigned(r->getHeight())); return v->onSize(r); }
    tresult PLUGIN_API registerEventHandler(Linux::IEventHandler*, Linux::FileDescriptor) override { return kResultFalse; }
    tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler*) override { return kResultFalse; }
    tresult PLUGIN_API registerTimer(Linux::ITimerHandler* h, Linux::TimerInterval) override { timer = h; return kResultOk; }
    tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler*) override { timer = nullptr; return kResultOk; }
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID, ParamValue) override { edits++; return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32) override { return kResultOk; }
    tresult PLUGIN_API setDirty(TBool) override { dirty++; return kResultOk; }
    tresult PLUGIN_API requestOpenEditor(FIDString) override { return kResultOk; }
    tresult PLUGIN_API startGroupEdit() override { return kResultOk; }
    tresult PLUGIN_API finishGroupEdit() override { return kResultOk; }
    tresult PLUGIN_API queryInterface(const TUID id, void** obj) override {
        QUERY_INTERFACE(id, obj, FUnknown::iid, IPlugFrame)
        QUERY_INTERFACE(id, obj, IPlugFrame::iid, IPlugFrame)
        QUERY_INTERFACE(id, obj, Linux::IRunLoop::iid, Linux::IRunLoop)
        QUERY_INTERFACE(id, obj, IComponentHandler::iid, IComponentHandler)
        QUERY_INTERFACE(id, obj, IComponentHandler2::iid, IComponentHandler2)
        *obj = nullptr; return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};
static Host host;
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static bool effect = false;
int main(int c, char** v) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    void* h = dlopen(v[1], RTLD_NOW);
    if (!h) { puts(dlerror()); return 1; }
    reinterpret_cast<bool (*)(void*)>(dlsym(h, "ModuleEntry"))(h);
    auto* f = reinterpret_cast<IPluginFactory* (*)()>(dlsym(h, "GetPluginFactory"))();
    PClassInfo info; f->getClassInfo(0, &info);
    const auto make = [&] { IComponent* k = nullptr; f->createInstance(info.cid, IComponent::iid, reinterpret_cast<void**>(&k)); k->initialize(static_cast<IPlugFrame*>(&host)); return k; };
    double t0 = now();
    IComponent* comp = make();
    IAudioProcessor* proc = nullptr; comp->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&proc));
    IEditController* ctl = nullptr; comp->queryInterface(IEditController::iid, reinterpret_cast<void**>(&ctl));
    IMidiMapping* map = nullptr; ctl->queryInterface(IMidiMapping::iid, reinterpret_cast<void**>(&map));
    ctl->setComponentHandler(&host);
    printf("%s: %d parameters, created in %.0f ms, midi mapping %d\n", info.name, ctl->getParameterCount(), (now() - t0) * 1e3, map != nullptr);
    effect = comp->getBusCount(kAudio, kInput) > 0; if (effect) comp->activateBus(kAudio, kInput, 0, true);
    ProcessSetup s{kRealtime, kSample32, 512, 48000};
    proc->setupProcessing(s); comp->activateBus(kAudio, kOutput, 0, true); comp->activateBus(kEvent, kInput, 0, true); comp->setActive(true); proc->setProcessing(true);
    std::atomic<bool> stop{false}, mute{false}; std::atomic<int> key{-1}; std::atomic<double> peak{0}, late{0}, differs{0}; std::mutex lock; std::vector<std::pair<ParamID, double>> ctrl;
    std::thread audio([&] {
        float l[512], r[512], il[512], ir[512]; float *ch[2] = {l, r}, *ich[2] = {il, ir}; double ph = 0; AudioBusBuffers inb; inb.numChannels = 2; inb.channelBuffers32 = ich;
        int on = -1; double at = now(); int64 pos = 0;
        while (!stop) {
            if (!mute) {
                AudioBusBuffers out; out.numChannels = 2; out.channelBuffers32 = ch;
                EventList ev; ParameterChanges pc;
                if (int k = key; k != on) {
                    Event e{}; if (on >= 0) { e.type = Event::kNoteOffEvent; e.noteOff.pitch = int16(on); e.noteOff.noteId = on; ev.addEvent(e); }
                    if (k >= 0) { e = {}; e.type = Event::kNoteOnEvent; e.noteOn.pitch = int16(k); e.noteOn.velocity = .8f; e.noteOn.noteId = k; ev.addEvent(e); }
                    on = k;
                }
                { std::lock_guard g(lock); for (auto [id, x] : ctrl) { int32 q, i; pc.addParameterData(id, q)->addPoint(0, x, i); } ctrl.clear(); }
                ProcessContext pctx{}; pctx.state = ProcessContext::kTempoValid | ProcessContext::kPlaying; pctx.tempo = 120; pctx.sampleRate = 48000;
                ProcessData d; d.processMode = kRealtime; d.symbolicSampleSize = kSample32; d.numSamples = 512; d.numOutputs = 1; if (effect) { d.numInputs = 1; d.inputs = &inb; for (int q = 0; q < 512; q++) { const double a = key >= 0 ? .3 : 0; ph += 440 * std::exp2((key - 69) / 12.) / 48000; il[q] = float(a * std::sin(6.283185307 * ph)); ir[q] = float(a * std::sin(6.283185307 * ph * 1.5)); } } d.outputs = &out; d.inputEvents = &ev; d.inputParameterChanges = &pc; d.processContext = &pctx;
                const double t = now(); proc->process(d); late = std::max(late.load(), now() - t);
                if (effect) { double q = 0, p = 0; for (int k = 0; k < 512; k++) q = std::max<double>(q, std::fabs(l[k] - il[k])), q = std::max<double>(q, std::fabs(r[k] - ir[k])); differs = std::max(differs.load(), q); }
                for (float x : l) peak = std::max(peak.load(), double(std::fabs(x)));
            }
            pos += 512; at += 512 / 48000.; std::this_thread::sleep_for(std::chrono::duration<double>(std::max(0., at - now())));
        }
    });
    Display* d = XOpenDisplay(nullptr);
    if (!d) { puts("no screen"); _Exit(1); }
    IPlugView* view = nullptr; ::Window win = 0;
    const auto show = [&] {
        view = ctl->createView(ViewType::kEditor); ViewRect r; view->getSize(&r);
        win = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, unsigned(r.getWidth()), unsigned(r.getHeight()), 0, 0, 0);
        host.win = win; host.d = d; XMapWindow(d, win); XSync(d, False);
        view->setFrame(&host); printf("editor %d x %d attached %d\n", r.getWidth(), r.getHeight(), view->attached(reinterpret_cast<void*>(win), kPlatformTypeX11EmbedWindowID) == kResultOk);
    };
    const auto hide = [&] { if (!view) return; view->removed(); view->setFrame(nullptr); view->release(); view = nullptr; XDestroyWindow(d, win); XSync(d, False); };
    const auto run = [&](double secs) { for (double e = now() + secs; now() < e;) { if (host.timer) host.timer->onTimer(); std::this_thread::sleep_for(std::chrono::milliseconds(15)); } };
    show();
    const auto child = [&] { ::Window a, b, *k = nullptr, w = 0; unsigned n = 0; XQueryTree(d, win, &a, &b, &k, &n); if (n) w = k[n - 1]; if (k) XFree(k); return w; };
    const auto mouse = [&](int type, int button, int x, int y) {
        XEvent e{}; ::Window w = child(); e.type = type;
        if (type == MotionNotify) { e.xmotion.window = w; e.xmotion.x = x; e.xmotion.y = y; e.xmotion.display = d; }
        else { e.xbutton.window = w; e.xbutton.button = unsigned(button); e.xbutton.x = x; e.xbutton.y = y; e.xbutton.display = d; static Time t = 1000; e.xbutton.time = t += quick ? 40 : 1000; }
        XSendEvent(d, w, False, NoEventMask, &e); XSync(d, False);
    };
    MemoryStream* keep = nullptr;
    std::stringstream script(c > 2 ? v[2] : "");
    for (std::string line; std::getline(script, line, ';');) {
        std::istringstream i(line); std::string what; i >> what; double x = 0, y = 0, x1 = 0, y1 = 0;
        if (what == "wait") i >> x, run(x);
        else if (what == "click") { i >> x >> y; mouse(MotionNotify, 0, int(x), int(y)); mouse(ButtonPress, 1, int(x), int(y)); run(.06); mouse(ButtonRelease, 1, int(x), int(y)); run(.25); }
        else if (what == "right") { i >> x >> y; mouse(ButtonPress, 3, int(x), int(y)); mouse(ButtonRelease, 3, int(x), int(y)); run(.3); }
        else if (what == "type") {  // real keys go to whoever has the keyboard
            std::string s; std::getline(i >> std::ws, s); ::Window f = 0; int r; XGetInputFocus(d, &f, &r); printf("keyboard is %s\n", f == child() ? "ours" : "elsewhere");
            for (char q : s) { XEvent e{}; e.type = KeyPress; e.xkey.display = d; e.xkey.window = f; e.xkey.root = DefaultRootWindow(d); e.xkey.same_screen = True;
                const KeySym k = q == '~' ? XK_Return : q == '^' ? XK_Escape : KeySym(q); e.xkey.keycode = XKeysymToKeycode(d, k); if (XKeycodeToKeysym(d, KeyCode(e.xkey.keycode), 0) != k) e.xkey.state = ShiftMask;
                XSendEvent(d, f, False, KeyPressMask, &e); XSync(d, False); } run(.3); XGetInputFocus(d, &f, &r); printf("then %s\n", f == child() ? "ours" : "elsewhere"); }
        else if (what == "double") { i >> x >> y; quick = true; for (int k = 0; k < 2; k++) mouse(ButtonPress, 1, int(x), int(y)), mouse(ButtonRelease, 1, int(x), int(y)); quick = false; run(.4); }
        else if (what == "drag") { i >> x >> y >> x1 >> y1; mouse(ButtonPress, 1, int(x), int(y)); for (int k = 1; k <= 10; k++) mouse(MotionNotify, 0, int(x + (x1 - x) * k / 10), int(y + (y1 - y) * k / 10)), run(.03); mouse(ButtonRelease, 1, int(x1), int(y1)); run(.2); }
        else if (what == "wheel") { i >> x >> y >> x1; for (int k = 0; k < std::abs(x1); k++) mouse(ButtonPress, x1 > 0 ? 4 : 5, int(x), int(y)); run(.2); }
        else if (what == "note") { i >> x; key = int(x); }
        else if (what == "cc") { i >> x >> y; ParamID id; if (map->getMidiControllerAssignment(0, 0, CtrlNumber(x), id) == kResultTrue) { std::lock_guard g(lock); ctrl.push_back({id, y}); } }
        else if (what == "param") { std::string id; i >> x >> y; std::lock_guard g(lock); ctrl.push_back({ParamID(x), y}); }
        else if (what == "mute") i >> x, mute = x != 0;
        else if (what == "peak") { printf("peak %.4f, slowest block %.1f ms, edits %d, dirty %d\n", peak.exchange(0), late.exchange(0) * 1e3, edits, dirty); if (effect) printf("  output differs from input by %.6f\n", differs.exchange(0)); }
        else if (what == "save") { keep = new MemoryStream; auto& saved = *keep; printf("saves %d, %lld bytes\n", comp->getState(&saved) == kResultOk, static_cast<long long>(saved.getSize())); }
        else if (what == "load") { auto& saved = *keep; saved.seek(0, IBStream::kIBSeekSet, nullptr); printf("loads %d\n", comp->setState(&saved) == kResultOk); }
        else if (what == "same") {  // a second copy gets the state: are all values the same?
            IComponent* b = make(); IEditController* bc = nullptr; b->queryInterface(IEditController::iid, reinterpret_cast<void**>(&bc));
            auto& saved = *keep; saved.seek(0, IBStream::kIBSeekSet, nullptr); b->setState(&saved); int off = 0;
            for (int k = 0; k < 903; k++) if (const double p = ctl->getParamNormalized(ParamID(1000 + k)), q = bc->getParamNormalized(ParamID(1000 + k)); std::fabs(p - q) > 1e-5) { ParameterInfo pi; ctl->getParameterInfo(k, pi); if (off++ < 5) printf("  differs: %d %g %g\n", k, p, q); }
            printf("a second copy differs in %d of 903\n", off); bc->release(); b->terminate(); b->release();
        }
        else if (what == "get") { i >> x; String128 s8; const double p = ctl->getParamNormalized(ParamID(x)); ctl->getParamStringByValue(ParamID(x), p, s8); printf("param %d = %g '", int(x), p); for (int k = 0; s8[k]; k++) putchar(char(s8[k])); puts("'"); }
        else if (what == "close") hide();
        else if (what == "open") show();
        else if (what == "size") { i >> x >> y; ViewRect r(0, 0, int(x), int(y)); host.resizeView(view, &r); run(.4); }
        else if (what == "shot") {
            std::string to; i >> to; XWindowAttributes a; XGetWindowAttributes(d, win, &a);
            XImage* m = XGetImage(d, child(), 0, 0, unsigned(a.width), unsigned(a.height), AllPlanes, ZPixmap); FILE* o = fopen(to.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", a.width, a.height);
            for (int q = 0; q < a.height; q++) for (int k = 0; k < a.width; k++) { const unsigned long p = XGetPixel(m, k, q); fputc(int(p >> 16 & 255), o); fputc(int(p >> 8 & 255), o); fputc(int(p & 255), o); } fclose(o); XDestroyImage(m);
        }
    }
    hide(); stop = true; audio.join(); proc->setProcessing(false); comp->setActive(false); if (map) map->release(); ctl->release(); proc->release(); comp->terminate(); comp->release(); puts("ended well");
    fflush(stdout); _Exit(0);
}
