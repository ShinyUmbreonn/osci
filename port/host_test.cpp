// Loads the built plug-in the way a DAW would, plays through it, opens its window, clicks
// X INV and resizes, and checks that all of it worked. (.mm on macOS)
// An instrument, vst(i), is played instead: its organ, or Vital if there is one (vsti/test/fake_vital.cpp does, too).
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "public.sdk/source/common/memorystream.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <unistd.h>
#else
#import <Cocoa/Cocoa.h>
#endif
using namespace Steinberg;
using namespace Steinberg::Vst;
using Factory = IPluginFactory*(PLUGIN_API*)();

static int fails = 0;
struct Notes : IEventList {  // one at most
    Event e{};
    int n = 0;
    int32 PLUGIN_API getEventCount() override { return n; }
    tresult PLUGIN_API getEvent(int32 i, Event& o) override { if (i >= n) return kResultFalse; o = e; return kResultOk; }
    tresult PLUGIN_API addEvent(Event&) override { return kResultFalse; }
    tresult PLUGIN_API queryInterface(const TUID, void** o) override { *o = nullptr; return kNoInterface; }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};
static void check(bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); fflush(stdout); fails += !ok; }
// Like MuseScore: the window is fixed, and changes only when the plug-in asks for it.
class Frame : public IPlugFrame
#ifdef __linux__
    , public Linux::IRunLoop
#endif
{
public:
    int asked = 0;
    tresult PLUGIN_API resizeView(IPlugView* v, ViewRect* r) override {
        asked++;
        v->checkSizeConstraint(r);
        return v->onSize(r);
    }
#ifdef __linux__
    Linux::ITimerHandler* timer = nullptr;
    tresult PLUGIN_API registerEventHandler(Linux::IEventHandler*, Linux::FileDescriptor) override { return kResultFalse; }
    tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler*) override { return kResultFalse; }
    tresult PLUGIN_API registerTimer(Linux::ITimerHandler* h, Linux::TimerInterval) override { timer = h; return kResultOk; }
    tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler*) override { timer = nullptr; return kResultOk; }
#endif
    tresult PLUGIN_API queryInterface(const TUID id, void** obj) override {
        QUERY_INTERFACE(id, obj, FUnknown::iid, IPlugFrame)
        QUERY_INTERFACE(id, obj, IPlugFrame::iid, IPlugFrame)
#ifdef __linux__
        QUERY_INTERFACE(id, obj, Linux::IRunLoop::iid, Linux::IRunLoop)
#endif
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};
static Frame frame;
enum Mouse { Press, Drag, Release, Right };
static std::string stateOf(IComponent* c) {
    MemoryStream m;
    c->getState(&m);
    return std::string(m.getData(), size_t(m.getSize()));
}

#ifdef _WIN32
static HWND win;
static void* open(int w, int h) {
    WNDCLASSW c{};
    c.lpfnWndProc = DefWindowProcW;
    c.lpszClassName = L"osci-host-test";
    RegisterClassW(&c);
    win = CreateWindowW(c.lpszClassName, L"osci host test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, w + 20, h + 50, nullptr, nullptr, nullptr, nullptr);
    return win;
}
static void pump(double s) {
    auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(s);
    while (std::chrono::steady_clock::now() < end) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(5);
    }
}
static void mouse(Mouse m, int x, int y) {
    static const UINT msg[] = {WM_LBUTTONDOWN, WM_MOUSEMOVE, WM_LBUTTONUP, WM_RBUTTONDOWN};
    PostMessageW(GetWindow(win, GW_CHILD), msg[m], 0, MAKELPARAM(x, y));
    if (m == Right) PostMessageW(GetWindow(win, GW_CHILD), WM_RBUTTONUP, 0, MAKELPARAM(x, y));
}
static bool keys(const char* s) {  // to whoever has the keyboard
    const HWND h = GetFocus();
    for (; *s; s++) PostMessageW(h, WM_CHAR, WPARAM(*s), 0);
    return h == GetWindow(win, GW_CHILD);
}
static const char* kType = kPlatformTypeHWND;
#elif defined(__linux__)
static Display* dpy;
static ::Window win;
static void* open(int w, int h) {
    dpy = XOpenDisplay(nullptr);
    if (!dpy) return nullptr;
    win = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, unsigned(w), unsigned(h), 0, 0, 0);
    XMapWindow(dpy, win);
    XSync(dpy, False);
    return reinterpret_cast<void*>(win);
}
static void pump(double s) {
    for (int i = 0; i < int(s * 100); i++) {
        usleep(10000);
        if (frame.timer) frame.timer->onTimer();
    }
}
static void mouse(Mouse m, int x, int y) {
    ::Window root, parent, *c = nullptr;
    unsigned n = 0;
    XQueryTree(dpy, win, &root, &parent, &c, &n);
    if (!n) return;
    XEvent e{};  // button and motion events agree on these fields
    e.xbutton.type = m == Press || m == Right ? ButtonPress : m == Release ? ButtonRelease : MotionNotify;
    e.xbutton.display = dpy;
    e.xbutton.window = c[0];
    e.xbutton.root = root;
    e.xbutton.time = 1000;
    e.xbutton.x = x; e.xbutton.y = y;
    if (m != Drag) e.xbutton.button = m == Right ? 3 : 1;
    XSendEvent(dpy, c[0], False, 0, &e);
    if (m == Right) e.xbutton.type = ButtonRelease, XSendEvent(dpy, c[0], False, 0, &e);
    XFlush(dpy);
    XFree(c);
}
static bool keys(const char* s) {  // to whoever has the keyboard
    ::Window f = 0, root, parent, *c = nullptr;
    unsigned n = 0;
    int to = 0;
    XGetInputFocus(dpy, &f, &to);
    XQueryTree(dpy, win, &root, &parent, &c, &n);
    const bool ours = n && c[0] == f;
    if (c) XFree(c);
    for (; ours && *s; s++) {
        XEvent e{};
        e.xkey.type = KeyPress;
        e.xkey.display = dpy;
        e.xkey.window = f;
        e.xkey.root = root;
        e.xkey.keycode = XKeysymToKeycode(dpy, *s == '\r' ? 0xFF0D : KeySym(*s));
        XSendEvent(dpy, f, False, 0, &e);
    }
    XFlush(dpy);
    return ours;
}
static const char* kType = kPlatformTypeX11EmbedWindowID;
#else
static NSWindow* win;
static void* open(int w, int h) {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, w, h) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    [win makeKeyAndOrderFront:nil];
    return (__bridge void*)win.contentView;
}
static void pump(double s) { [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:s]]; }
static void mouse(Mouse m, int x, int y) {
    static const NSEventType type[] = {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseDragged, NSEventTypeLeftMouseUp, NSEventTypeRightMouseDown};
    NSView* v = win.contentView.subviews.firstObject;
    NSEvent* e = [NSEvent mouseEventWithType:type[m] location:[v convertPoint:NSMakePoint(x, y) toView:nil] modifierFlags:0 timestamp:0
                                windowNumber:win.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
    m == Press ? [v mouseDown:e] : m == Drag ? [v mouseDragged:e] : m == Right ? [v rightMouseDown:e] : [v mouseUp:e];
}
static bool keys(const char* s) {  // to whoever has the keyboard
    NSResponder* r = win.firstResponder;
    if (r != win.contentView.subviews.firstObject) return false;
    for (; *s; s++) {
        NSString* t = [NSString stringWithFormat:@"%c", *s];
        [r keyDown:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:win.windowNumber
                                     context:nil characters:t charactersIgnoringModifiers:t isARepeat:NO keyCode:0]];
    }
    return true;
}
static const char* kType = kPlatformTypeNSView;
#endif

static void click(int x, int y) { mouse(Press, x, y); mouse(Release, x, y); }

// vst(i): turns a filter on, types a value for it, plays a note.
static void instrument(IComponent* c, IAudioProcessor* p, IEditController* k, IPluginFactory* f, const TUID cid) {
    std::atomic<bool> quit{false};
    std::atomic<int> want{0};
    std::atomic<float> peak{0};
    std::thread audio([&] {
        int plays = 0;
        while (!quit) {
            float l[512], r[512], *out[] = {l, r};
            AudioBusBuffers o;
            o.numChannels = 2;
            o.channelBuffers32 = out;
            ProcessData d;
            d.numSamples = 512;
            d.symbolicSampleSize = kSample32;
            d.processMode = kRealtime;
            d.numOutputs = 1;
            d.outputs = &o;
            Notes notes;
            if (const int n = want; n != plays) {
                Event e{};
                e.type = n ? Event::kNoteOnEvent : Event::kNoteOffEvent;
                const int pitch = n ? n : plays;
                if (n) e.noteOn = {0, int16(pitch), 0, .8f, 0, 7}; else e.noteOff = {0, int16(pitch), 0, 7, 0};
                notes.e = e;
                notes.n = 1;
                plays = n;
                d.inputEvents = &notes;
            }
            p->process(d);
            for (int j = 0; j < 512; j++) if (std::abs(l[j]) > peak) peak = std::abs(l[j]);
            std::this_thread::sleep_for(std::chrono::microseconds(10667));
        }
    });
    const auto until = [&](auto done) { for (int i = 0; i < 160 && !done(); i++) pump(.25); return bool(done()); };
    const auto has = [&](const char* s) { return stateOf(c).find(s) != std::string::npos; };
    const bool vital = has("\"settings\"");
    printf("      %s\n", vital ? "there is a Vital" : "no Vital, so the organ");
    want = 57;
    check(until([&] { return peak > .01f; }), "plays a note");
    void* parent = open(1100, 700);
    const double u = 700 / 828.;
    for (int round = 0; round < 2; round++) {
        IPlugView* v = k->createView(ViewType::kEditor);
        check(v && v->isPlatformTypeSupported(kType) == kResultTrue, "has an editor");
        ViewRect r(0, 0, 1100, 700);
        v->onSize(&r);
        v->setFrame(&frame);
        check(v->attached(parent, kType) == kResultOk, "opens its window");
        pump(3);
        for (int i = 0; i < (vital ? 6 : 2); i++) click(1081, int(97.7 * u)), pump(1);  // the arrow to the next page, as far as the filters or the stops
        if (!vital) {
            const char* on = round ? "\nbourdon16 0\n" : "\nbourdon16 1\n";
            check(!has(on), "before");
            click(int(1100 - 218 * u), int(502 * u));
            check(until([&] { return has(on); }), "pulls a stop, and pushes it in");
            mouse(Right, int(1100 - 218 * u), int(502 * u));
            bool typed = false;
            for (int i = 0; i < 120 && !typed; i++) pump(.25), typed = keys(round ? "0\r" : "6\r");
            check(typed, "gets the keyboard");
            const auto level = [&] { const std::string s = stateOf(c), k = "\nbourdon16_level "; const size_t at = s.find(k); return at == std::string::npos ? -1 : atof(s.c_str() + at + k.size()); };
            check(until([&] { return std::abs(level() - (round ? .7 : .985)) < .01; }), "a right click takes a typed value");
            printf("      %g\n", level());
            v->setFrame(nullptr);
            v->removed();
            v->release();
            check(true, "closes");
            continue;
        }
        const char* on = round ? "\"filter_1_on\":0" : "\"filter_1_on\":1";
        check(!has(on), "before");
        click(int(1100 - 253 * u), int(150.6 * u));
        check(until([&] { return has(on); }), "turns Vital's options");
        mouse(Right, int(1100 - 195 * u), int(554 * u));
        bool typed = false;
        for (int i = 0; i < 120 && !typed; i++) pump(.25), typed = keys(round ? "75\r" : "25\r");
        check(typed, "gets the keyboard");
        check(until([&] { return has(round ? "\"filter_1_resonance\":0.75" : "\"filter_1_resonance\":0.25"); }), "a right click takes a typed value");
        pump(2);
        v->setFrame(nullptr);
        v->removed();
        v->release();
        check(true, "closes");
    }
    want = 0;
    pump(vital ? 2 : 6);
    peak = 0;
    pump(.5);
    check(peak < .01f, "stops playing");
    quit = true;
    audio.join();
    {   // another copy takes over the sound
        IComponent* b = nullptr;
        f->createInstance(cid, IComponent::iid, (void**)&b);
        b->initialize(nullptr);
        std::string state = stateOf(c);
        MemoryStream m(state.data(), TSize(state.size()));
        check(b->setState(&m) == kResultOk && (vital ? stateOf(b).find("\"filter_1_resonance\":0.75") != std::string::npos : stateOf(b) == state), "a saved sound loads");
        if (const size_t own = state.find("\nown "); vital && own != std::string::npos) {  // from before there was an organ
            const size_t line = state.find('\n', own + 1);
            state.erase(own + 1, line - own + size_t(atoi(state.c_str() + own + 5)));
            MemoryStream old(state.data(), TSize(state.size()));
            check(b->setState(&old) == kResultOk && stateOf(b).find("\nvoice 0\n") != std::string::npos && stateOf(b).find("\"filter_1_resonance\":0.75") != std::string::npos, "one from before the organ, too");
        }
        b->terminate();
        b->release();
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
#ifdef _WIN32
    HMODULE m = LoadLibraryA(argv[1]);
    check(m != nullptr, "loads");
    if (!m) { printf("error %lu\n", GetLastError()); return 1; }
    if (auto f = reinterpret_cast<bool (*)()>(reinterpret_cast<void*>(GetProcAddress(m, "InitDll")))) f();
    auto get = reinterpret_cast<Factory>(reinterpret_cast<void*>(GetProcAddress(m, "GetPluginFactory")));
#elif defined(__linux__)
    void* m = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    check(m != nullptr, "loads");
    if (!m) { puts(dlerror()); return 1; }
    auto entry = reinterpret_cast<bool (*)(void*)>(dlsym(m, "ModuleEntry"));
    check(entry && entry(m), "ModuleEntry");
    auto get = reinterpret_cast<Factory>(dlsym(m, "GetPluginFactory"));
#else
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8*)argv[1], (CFIndex)strlen(argv[1]), true);
    CFBundleRef b = CFBundleCreate(nullptr, url);
    check(b && CFBundleLoadExecutable(b), "loads");
    if (!b) return 1;
    auto entry = (bool (*)(CFBundleRef))CFBundleGetFunctionPointerForName(b, CFSTR("bundleEntry"));
    check(entry && entry(b), "bundleEntry");
    auto get = (Factory)CFBundleGetFunctionPointerForName(b, CFSTR("GetPluginFactory"));
#endif
    IPluginFactory* f = get();
    PClassInfo ci;
    f->getClassInfo(0, &ci);
    IComponent* c = nullptr;
    IAudioProcessor* p = nullptr;
    IEditController* k = nullptr;
    f->createInstance(ci.cid, IComponent::iid, (void**)&c);
    check(c && c->initialize(nullptr) == kResultOk, "initialises");
    c->queryInterface(IAudioProcessor::iid, (void**)&p);
    c->queryInterface(IEditController::iid, (void**)&k);
    ProcessSetup s{kRealtime, kSample32, 512, 48000};
    p->setupProcessing(s);
    c->setActive(true);
    p->setProcessing(true);
    if (!c->getBusCount(kAudio, kInput)) {
        instrument(c, p, k, f, ci.cid);
        p->setProcessing(false);
        c->setActive(false);
        k->release();
        p->release();
        c->terminate();
        c->release();
        f->release();
        printf(fails ? "%d FAILED\n" : "all fine\n", fails);
        fflush(stdout);
        _Exit(fails != 0);  // a Vital is never unloaded
    }
    std::atomic<bool> quit{false};
    std::atomic<int> bad{0}, blocks{0};
    std::thread audio([&] {
        float il[512], ir[512], ol[512], outr[512], *in[] = {il, ir}, *out[] = {ol, outr};
        for (double n = 0; !quit; blocks++) {
            for (int j = 0; j < 512; j++, n++) il[j] = float(.6 * sin(6.2831853 * 300 * n / 48000)), ir[j] = float(.6 * sin(6.2831853 * 200 * n / 48000));
            AudioBusBuffers a, o;
            a.numChannels = o.numChannels = 2;
            a.channelBuffers32 = in;
            o.channelBuffers32 = out;
            ProcessData d;
            d.numSamples = 512;
            d.symbolicSampleSize = kSample32;
            d.processMode = kRealtime;
            d.numInputs = d.numOutputs = 1;
            d.inputs = &a;
            d.outputs = &o;
            p->process(d);
            if (memcmp(il, ol, sizeof il) || memcmp(ir, outr, sizeof ir)) bad++;
            std::this_thread::sleep_for(std::chrono::microseconds(10667));
        }
    });

    void* parent = open(1100, 700);
    for (int round = 0; round < 2; round++) {
        IPlugView* v = k->createView(ViewType::kEditor);
        check(v && v->isPlatformTypeSupported(kType) == kResultTrue, "has an editor");
        ViewRect r(0, 0, 1100, 700);
        v->onSize(&r);
        v->setFrame(&frame);
        check(v->attached(parent, kType) == kResultOk, "opens its window");
        const bool before = stateOf(c).find("invX 1") != std::string::npos;
        // X INV: second of six buttons in the row under AXES, on a 300 x 828 panel at the right edge
        const double u = 700 / 828.;
        pump(1);
        click(int(1100 - 300 * u + (14 + 272 * 1.5 / 6) * u), int(267 * u));
        bool changed = false;
        for (int i = 0; i < 120 && !changed; i++) {  // drawing without a graphics card takes its time
            pump(.25);
            changed = (stateOf(c).find("invX 1") != std::string::npos) != before;
        }
        check(changed, "draws, and a click arrives");
        // GAIN, by typing. 0.1 or 0.5 of full scale per division.
        mouse(Right, int(1100 - 300 * u + 46 * u), int(322 * u));
        bool typed = false;
        for (int i = 0; i < 120 && !typed; i++) pump(.25), typed = keys(round ? "0.5\r" : "0.1\r");
        check(typed, "gets the keyboard");
        const char* want = round ? "gain 0.37" : "gain 0.66";
        for (int i = 0; i < 120 && stateOf(c).find(want) == std::string::npos; i++) pump(.25);
        check(stateOf(c).find(want) != std::string::npos, "a right click takes a typed value");
        mouse(Press, 1096, 696);
        for (int d = 10; d <= 200; d += 10) { mouse(Drag, 1096 - d, 696 - d); pump(.02); }
        mouse(Release, 896, 496);
        ViewRect now;
        for (int i = 0; i < 120 && now.getWidth() != 900; i++) { pump(.25); v->getSize(&now); }
        check(frame.asked > 0 && now.getWidth() == 900 && now.getHeight() == 500, "dragging the corner resizes it");
        printf("      %d x %d after %d requests\n", int(now.getWidth()), int(now.getHeight()), frame.asked);
        pump(argc > 2 ? std::stod(argv[2]) : .5);
        v->setFrame(nullptr);
        v->removed();
        v->release();
        check(true, "closes");
        IPlugView* again = k->createView(ViewType::kEditor);
        ViewRect size;
        again->getSize(&size);
        again->release();
        check(size.getWidth() == 900 && size.getHeight() == 500 && stateOf(c).find("editorW 900") != std::string::npos, "remembers its size");
    }
    quit = true;
    audio.join();
    check(blocks > 100 && bad == 0, "sound unchanged");
    {   // drawing a triangle, and not
        const std::string plain = stateOf(c);
        const auto play = [&](const std::string& state, double& differs, double& peak) {
            MemoryStream m(const_cast<char*>(state.data()), TSize(state.size()));
            const bool ok = c->setState(&m) == kResultOk;
            for (int i = 0; i < 100; i++) {
                float il[512], ir[512], ol[512], outr[512], *in[] = {il, ir}, *out[] = {ol, outr};
                for (int j = 0; j < 512; j++) il[j] = float(.6 * sin(6.2831853 * 300 * (i * 512 + j) / 48000)), ir[j] = float(.6 * sin(6.2831853 * 200 * (i * 512 + j) / 48000));
                AudioBusBuffers a, o;
                a.numChannels = o.numChannels = 2;
                a.channelBuffers32 = in;
                o.channelBuffers32 = out;
                ProcessData d;
                d.numSamples = 512;
                d.symbolicSampleSize = kSample32;
                d.processMode = kOffline;
                d.numInputs = d.numOutputs = 1;
                d.inputs = &a;
                d.outputs = &o;
                p->process(d);
                if (i == 50) differs = peak = 0;
                for (int j = 0; j < 512; j++) differs = std::max(differs, double(std::abs(il[j] - ol[j]))), peak = std::max(peak, double(std::abs(ol[j])));
            }
            return ok;
        };
        double differs = 0, peak = 0;
        const std::string shape = "draws 1 1 0.3 0.5 0.5 0 0\nnone.png\n1\n4 -0.5 -0.5 0.5 -0.5 0 0.5 -0.5 -0.5\n";
        check(play(plain + shape, differs, peak) && differs > .01 && peak > .3 && peak < .9 && stateOf(c).find("\nnone.png\n") != std::string::npos, "a sound that draws");
        check(play(plain, differs, peak) && differs == 0, "and is left alone again");
    }
    p->setProcessing(false);
    c->setActive(false);
    k->release();
    p->release();
    c->terminate();
    c->release();
    f->release();
    printf(fails ? "%d FAILED\n" : "all fine\n", fails);
    return fails != 0;
}
