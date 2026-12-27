#ifdef __linux__
#include "window.h"
#include "pluginterfaces/gui/iplugview.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <epoxy/gl.h>
#include <epoxy/glx.h>
#include <stdexcept>

// Xlib's default error handler ends the process. Swallow errors on our own connections
// (a host may destroy the parent first) and pass on everyone else's.
static std::mutex gDisplaysLock;
static std::vector<Display*> gDisplays;
static XErrorHandler gNext = nullptr;
static int onXError(Display* d, XErrorEvent* e) {
    {
        std::lock_guard g(gDisplaysLock);
        if (std::find(gDisplays.begin(), gDisplays.end(), d) != gDisplays.end()) return 0;
    }
    return gNext ? gNext(d, e) : 0;
}

// Everything happens on the drawing thread, over our own connection to the X server.
class X11Window : public HostWindow {
    ::Window parent_ = 0, win_ = 0;
    Display* d = nullptr;
    GLXContext ctx_ = nullptr;
    Colormap map_ = 0;
    Cursor cross_ = 0;
    std::atomic<int> w_{0}, h_{0};
    int nowW_ = 0, nowH_ = 0;
    Time clickT_ = 0;
    int clickX_ = 0, clickY_ = 0;
    ::Window had_ = 0;                    // the keyboard, before
    int hadTo_ = RevertToParent;
    bool typing_ = false;
    std::vector<WinEvent> text_;

public:
    bool attach(void* parent, int w, int h) override {
        parent_ = ::Window(reinterpret_cast<uintptr_t>(parent));
        resize(w, h);
        return true;
    }
    void resize(int w, int h) override { w_ = w; h_ = h; }
    void detach() override {}

    void begin() override {
        d = XOpenDisplay(nullptr);
        if (!d) throw std::runtime_error("no X display");
        {
            std::lock_guard g(gDisplaysLock);
            gDisplays.push_back(d);
            if (XErrorHandler old = XSetErrorHandler(onXError); old != onXError) gNext = old;
        }
        const int fbAttr[] = {GLX_X_RENDERABLE, True, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT,
                              GLX_X_VISUAL_TYPE, GLX_TRUE_COLOR, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
                              GLX_DOUBLEBUFFER, True, None};
        int n = 0;
        GLXFBConfig* cfgs = glXChooseFBConfig(d, DefaultScreen(d), fbAttr, &n);
        XVisualInfo* vi = nullptr;
        GLXFBConfig cfg{};
        for (int i = 0; i < n; i++) {  // an opaque visual: the desktop must not show through
            XVisualInfo* v = glXGetVisualFromFBConfig(d, cfgs[i]);
            if (v && (!vi || (vi->depth == 32 && v->depth == 24))) { if (vi) XFree(vi); vi = v; cfg = cfgs[i]; }
            else if (v) XFree(v);
        }
        if (cfgs) XFree(cfgs);
        if (!vi) throw std::runtime_error("no OpenGL visual");

        XSetWindowAttributes a{};
        a.colormap = map_ = XCreateColormap(d, parent_, vi->visual, AllocNone);
        a.event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask | KeyPressMask;
        int w = w_, h = h_;
        win_ = XCreateWindow(d, parent_, 0, 0, unsigned(w), unsigned(h), 0, vi->depth, InputOutput, vi->visual,
                                   CWColormap | CWEventMask | CWBorderPixel, &a);
        XFree(vi);
        const long info[2] = {0, 1};  // XEMBED version, XEMBED_MAPPED
        Atom xe = XInternAtom(d, "_XEMBED_INFO", False);
        XChangeProperty(d, win_, xe, xe, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(info), 2);
        XMapWindow(d, win_);
        XSync(d, False);

        const int ctxAttr[] = {GLX_CONTEXT_MAJOR_VERSION_ARB, 4, GLX_CONTEXT_MINOR_VERSION_ARB, 1,
                               GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB, None};
        ctx_ = epoxy_has_glx_extension(d, DefaultScreen(d), "GLX_ARB_create_context_profile")
                             ? glXCreateContextAttribsARB(d, cfg, nullptr, True, ctxAttr) : nullptr;
        nowW_ = w; nowH_ = h;
        if (!ctx_ || !glXMakeCurrent(d, win_, ctx_)) throw std::runtime_error("needs OpenGL 4.1");
        if (epoxy_has_glx_extension(d, DefaultScreen(d), "GLX_EXT_swap_control")) glXSwapIntervalEXT(d, win_, 1);
        cross_ = XCreateFontCursor(d, XC_crosshair);
    }
    void end() override {
        if (!d) return;
        typing(false);
        glXMakeCurrent(d, None, nullptr);
        if (ctx_) glXDestroyContext(d, ctx_);
        if (cross_) XFreeCursor(d, cross_);
        if (win_) XDestroyWindow(d, win_);
        if (map_) XFreeColormap(d, map_);
        XCloseDisplay(d);
        std::lock_guard g(gDisplaysLock);
        gDisplays.erase(std::find(gDisplays.begin(), gDisplays.end(), d));
        d = nullptr;
    }
    void swap() override { glXSwapBuffers(d, win_); }
    void size(int& w, int& h) override {
        w = w_; h = h_;
        if (w != nowW_ || h != nowH_) nowW_ = w, nowH_ = h, XResizeWindow(d, win_, unsigned(w), unsigned(h));
    }
    void crosshair(bool on) override { on ? XDefineCursor(d, win_, cross_) : XUndefineCursor(d, win_); }

    void typing(bool on) override {
        if (on == typing_) return;
        typing_ = on;
        if (on) {
            XGetInputFocus(d, &had_, &hadTo_);
            XSetInputFocus(d, win_, RevertToParent, CurrentTime);
        } else {
            ::Window now = 0;
            int to = 0;
            XGetInputFocus(d, &now, &to);
            if (now == win_ && had_) XSetInputFocus(d, had_, hadTo_, CurrentTime);  // unless somebody else took it
        }
        XFlush(d);
    }

    void events(std::vector<WinEvent>& out) override {
        out.clear();
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == ButtonPress) {
                const auto& b = e.xbutton;
                WinEvent v{WinEvent::Down, float(b.x), float(b.y), 0, (b.state & ShiftMask) != 0, false};
                if (b.button == 4 || b.button == 5) v.kind = WinEvent::Wheel, v.d = b.button == 4 ? 1.f : -1.f;
                else if (b.button == 3) v.kind = WinEvent::Right;
                else if (b.button != 1) continue;
                else {
                    v.twice = b.time - clickT_ < 350 && std::abs(b.x - clickX_) + std::abs(b.y - clickY_) < 6;
                    clickT_ = v.twice ? 0 : b.time;
                    clickX_ = b.x; clickY_ = b.y;
                }
                out.push_back(v);
            } else if (e.type == KeyPress) {
                char s[16];
                KeySym k = 0;
                const int n = XLookupString(&e.xkey, s, sizeof s, &k, nullptr);
                if (k == XK_KP_Enter) postText(13);
                else if (!(e.xkey.state & (ControlMask | Mod1Mask))) for (int i = 0; i < n; i++) postText(static_cast<unsigned char>(s[i]));
            } else if (e.type == ButtonRelease && (e.xbutton.button == 1 || e.xbutton.button == 3))
                out.push_back({WinEvent::Up, float(e.xbutton.x), float(e.xbutton.y)});
            else if (e.type == MotionNotify)
                out.push_back({WinEvent::Move, float(e.xmotion.x), float(e.xmotion.y), 0, (e.xmotion.state & ShiftMask) != 0});
        }
        take(text_);
        out.insert(out.end(), text_.begin(), text_.end());
    }
};

std::unique_ptr<HostWindow> HostWindow::create() { return std::make_unique<X11Window>(); }
const char* HostWindow::type() { return Steinberg::kPlatformTypeX11EmbedWindowID; }
#endif
