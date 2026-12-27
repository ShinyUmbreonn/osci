// The plug-in's own window inside the host's: one implementation per system.
// attach, resize and detach are called on the host's interface thread, everything else
// on the editor's drawing thread.
#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct WinEvent {
    enum Kind { Down, Right, Up, Move, Wheel, Text } kind;
    float x, y;       // pixels from the top left
    float d = 0;      // wheel steps
    bool fine = false, twice = false;
    std::string text = {};  // UTF-8, or one of the keys Panel::key() knows
};

class HostWindow {
public:
    static std::unique_ptr<HostWindow> create();
    static const char* type();                       // the VST3 name of the parent's kind
    virtual ~HostWindow() = default;
    std::function<void()> tick;                      // called often on the interface thread; not on Linux
    virtual bool attach(void* parent, int w, int h) = 0;
    virtual void resize(int w, int h) = 0;           // in the host's units
    virtual double pixelsPerUnit() { return 1; }     // Macs count in points
    virtual void detach() = 0;                       // after end()

    virtual void begin() = 0;                        // makes the GL context current, or throws
    virtual void end() = 0;
    virtual void startFrame() {}                     // from here to swap() the size holds still
    virtual void swap() = 0;
    virtual void size(int& w, int& h) = 0;           // pixels
    virtual void events(std::vector<WinEvent>& out) = 0;
    virtual void crosshair(bool on) = 0;
    virtual void typing(bool on) = 0;                // takes the keyboard, and gives it back

    void post(const WinEvent& e) { std::lock_guard g(lock_); queue_.push_back(e); }
    // For systems that hand out characters one by one.
    void postText(unsigned c) {
        std::string s;
        if (c == 13 || c == 3) s = "\r";
        else if (c == 8 || c == 127) s = "\b";
        else if (c == 27) s = "\x1b";
        else if (c < 32 || (c >= 0xD800 && c < 0xE000) || (c >= 0xF700 && c < 0xF900)) return;  // halves of rare signs, and Apple's arrow keys
        else if (c < 128) s = char(c);
        else if (c < 0x800) s = {char(0xC0 | c >> 6), char(0x80 | (c & 63))};
        else s = {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
        post({WinEvent::Text, 0, 0, 0, false, false, s});
    }

protected:
    std::mutex lock_;
    std::vector<WinEvent> queue_;
    void take(std::vector<WinEvent>& out) { std::lock_guard g(lock_); out.clear(); out.swap(queue_); }
};
