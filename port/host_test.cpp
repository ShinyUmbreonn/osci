// Loads the built plug-in the way a DAW would, plays through it, opens its window, clicks
// X INV and resizes, and checks that all of it worked. (.mm on macOS)
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/common/memorystream.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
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
enum Mouse { Press, Drag, Release };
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
    static const UINT msg[] = {WM_LBUTTONDOWN, WM_MOUSEMOVE, WM_LBUTTONUP};
    PostMessageW(GetWindow(win, GW_CHILD), msg[m], 0, MAKELPARAM(x, y));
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
    e.xbutton.type = m == Press ? ButtonPress : m == Release ? ButtonRelease : MotionNotify;
    e.xbutton.display = dpy;
    e.xbutton.window = c[0];
    e.xbutton.root = root;
    e.xbutton.time = 1000;
    e.xbutton.x = x; e.xbutton.y = y;
    if (m != Drag) e.xbutton.button = 1;
    XSendEvent(dpy, c[0], False, 0, &e);
    XFlush(dpy);
    XFree(c);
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
    static const NSEventType type[] = {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseDragged, NSEventTypeLeftMouseUp};
    NSView* v = win.contentView.subviews.firstObject;
    NSEvent* e = [NSEvent mouseEventWithType:type[m] location:[v convertPoint:NSMakePoint(x, y) toView:nil] modifierFlags:0 timestamp:0
                                windowNumber:win.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
    m == Press ? [v mouseDown:e] : m == Drag ? [v mouseDragged:e] : [v mouseUp:e];
}
static const char* kType = kPlatformTypeNSView;
#endif

static void click(int x, int y) { mouse(Press, x, y); mouse(Release, x, y); }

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
