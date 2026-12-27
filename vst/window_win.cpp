#ifdef _WIN32
#include "window.h"
#include "gl.h"
#include "pluginterfaces/gui/iplugview.h"
#include <windowsx.h>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

// The window belongs to the host's interface thread, which also receives its messages;
// only the GL context lives on the drawing thread.
class Win32Window : public HostWindow {
    HWND win_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC ctx_ = nullptr;
    std::atomic<int> w_{1}, h_{1};
    std::atomic<bool> cross_{false}, typing_{false};
    HWND had_ = nullptr;                  // the keyboard, before
    bool has_ = false;
    void focus() {
        if (typing_ == has_) return;
        has_ = typing_;
        if (has_) had_ = SetFocus(win_);
        else if (GetFocus() == win_ && IsWindow(had_)) SetFocus(had_);
    }
    LONG clickT_ = -10000;
    int clickX_ = 0, clickY_ = 0;

    static HINSTANCE module() {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&Win32Window::proc), &m);
        return m;
    }
    static constexpr const wchar_t* Class = L"osci-vst3-editor";

    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        auto* me = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!me) return DefWindowProcW(h, m, wp, lp);
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const bool shift = GetKeyState(VK_SHIFT) < 0;
        switch (m) {
        case WM_LBUTTONDOWN: {
            const LONG t = GetMessageTime();
            const bool twice = t - me->clickT_ < 350 && std::abs(x - me->clickX_) + std::abs(y - me->clickY_) < 6;
            me->clickT_ = twice ? t - 10000 : t;
            me->clickX_ = x; me->clickY_ = y;
            SetCapture(h);
            me->post({WinEvent::Down, float(x), float(y), 0, shift, twice});
            return 0;
        }
        case WM_RBUTTONDOWN:
            SetCapture(h);
            me->post({WinEvent::Right, float(x), float(y)});
            return 0;
        case WM_LBUTTONUP: case WM_RBUTTONUP:
            ReleaseCapture();
            me->post({WinEvent::Up, float(x), float(y)});
            return 0;
        case WM_MOUSEMOVE: me->post({WinEvent::Move, float(x), float(y), 0, shift}); return 0;
        case WM_MOUSEWHEEL: {
            POINT p{x, y};
            ScreenToClient(h, &p);
            me->post({WinEvent::Wheel, float(p.x), float(p.y), float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA, shift});
            return 0;
        }
        case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, me->cross_ ? IDC_CROSS : IDC_ARROW)); return TRUE;
        case WM_TIMER: me->focus(); if (me->tick) me->tick(); return 0;
        case WM_GETDLGCODE: return me->has_ ? DLGC_WANTALLKEYS : 0;
        case WM_CHAR: if (me->has_) me->postText(unsigned(wp)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: ValidateRect(h, nullptr); return 0;
        }
        return DefWindowProcW(h, m, wp, lp);
    }

public:
    bool attach(void* parent, int w, int h) override {
        WNDCLASSW c{};
        c.style = CS_OWNDC;
        c.lpfnWndProc = proc;
        c.hInstance = module();
        c.lpszClassName = Class;
        RegisterClassW(&c);  // fails harmlessly for the second editor
        w_ = w; h_ = h;
        win_ = CreateWindowExW(WS_EX_NOPARENTNOTIFY, Class, L"osci", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                               0, 0, w, h, static_cast<HWND>(parent), nullptr, module(), nullptr);
        if (!win_) return false;
        SetWindowLongPtrW(win_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetTimer(win_, 1, 15, nullptr);
        dc_ = GetDC(win_);
        PIXELFORMATDESCRIPTOR f{};
        f.nSize = sizeof f;
        f.nVersion = 1;
        f.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        f.iPixelType = PFD_TYPE_RGBA;
        f.cColorBits = 24;
        SetPixelFormat(dc_, ChoosePixelFormat(dc_, &f), &f);
        return true;
    }
    void resize(int w, int h) override {
        w_ = w; h_ = h;
        SetWindowPos(win_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void detach() override {
        if (!IsWindow(win_)) return;  // the host destroyed the parent first
        KillTimer(win_, 1);
        SetWindowLongPtrW(win_, GWLP_USERDATA, 0);
        ReleaseDC(win_, dc_);
        DestroyWindow(win_);
        UnregisterClassW(Class, module());  // refused while another editor is open
    }

    void begin() override {
        HGLRC old = wglCreateContext(dc_);
        if (!old || !wglMakeCurrent(dc_, old)) throw std::runtime_error("no OpenGL");
        using Create = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
        using Interval = BOOL(WINAPI*)(int);
        auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(wglGetProcAddress("wglCreateContextAttribsARB")));
        const int want[] = {0x2091, 4, 0x2092, 1, 0x9126, 1, 0};  // 4.1, core profile
        ctx_ = create ? create(dc_, nullptr, want) : nullptr;
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(old);
        if (!ctx_ || !wglMakeCurrent(dc_, ctx_)) throw std::runtime_error("needs OpenGL 4.1");
        if (auto f = reinterpret_cast<Interval>(reinterpret_cast<void*>(wglGetProcAddress("wglSwapIntervalEXT")))) f(1);
    }
    void end() override {
        wglMakeCurrent(nullptr, nullptr);
        if (ctx_) wglDeleteContext(ctx_);
        ctx_ = nullptr;
    }
    void swap() override { SwapBuffers(dc_); }
    void size(int& w, int& h) override { w = w_; h = h_; }
    void events(std::vector<WinEvent>& out) override { take(out); }
    void crosshair(bool on) override { cross_ = on; }
    void typing(bool on) override { typing_ = on; }
};

std::unique_ptr<HostWindow> HostWindow::create() { return std::make_unique<Win32Window>(); }
const char* HostWindow::type() { return Steinberg::kPlatformTypeHWND; }
#endif
