#include "window.h"
#include "pluginterfaces/gui/iplugview.h"
#define GL_SILENCE_DEPRECATION
#import <Cocoa/Cocoa.h>
#include <OpenGL/gl3.h>
#include <OpenGL/OpenGL.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <stdexcept>

// Every plug-in needs its own name for this: a program knows only one class of each.
#ifndef OSCI_VIEW
#define OSCI_VIEW OsciEditorView2026
#endif
@interface OSCI_VIEW : NSView {
@public
    std::function<void(WinEvent)> post;
    std::function<void(unsigned)> text;
    std::atomic<bool> cross, typing;
}
@end

@implementation OSCI_VIEW
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (void)drawRect:(NSRect)r {}
- (BOOL)acceptsFirstResponder { return typing; }
- (void)keyDown:(NSEvent*)e {
    NSString* s = e.characters;
    if (!typing || !text || (e.modifierFlags & NSEventModifierFlagCommand)) { [super keyDown:e]; return; }
    for (NSUInteger i = 0; i < s.length; i++) text([s characterAtIndex:i]);
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea* a in [self.trackingAreas copy]) [self removeTrackingArea:a];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                       options:NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect
                                                         owner:self userInfo:nil]];
}
- (void)send:(WinEvent::Kind)k event:(NSEvent*)e steps:(float)d {
    if (!post) return;
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    const CGFloat s = self.window ? self.window.backingScaleFactor : 1;
    WinEvent v{k, float(p.x * s), float(p.y * s), d, (e.modifierFlags & NSEventModifierFlagShift) != 0, false};
    if (k == WinEvent::Down) v.twice = e.clickCount == 2;
    post(v);
}
- (void)mouseDown:(NSEvent*)e { [self send:WinEvent::Down event:e steps:0]; }
- (void)rightMouseDown:(NSEvent*)e { [self send:WinEvent::Right event:e steps:0]; }
- (void)mouseUp:(NSEvent*)e { [self send:WinEvent::Up event:e steps:0]; }
- (void)rightMouseUp:(NSEvent*)e { [self send:WinEvent::Up event:e steps:0]; }
- (void)mouseDragged:(NSEvent*)e { [self send:WinEvent::Move event:e steps:0]; }
- (void)rightMouseDragged:(NSEvent*)e { [self send:WinEvent::Move event:e steps:0]; }
- (void)mouseMoved:(NSEvent*)e {
    [(cross ? [NSCursor crosshairCursor] : [NSCursor arrowCursor]) set];
    [self send:WinEvent::Move event:e steps:0];
}
- (void)scrollWheel:(NSEvent*)e {
    float d = float(e.scrollingDeltaY) * (e.hasPreciseScrollingDeltas ? .1f : 1.f);
    if (d != 0) [self send:WinEvent::Wheel event:e steps:std::clamp(d, -3.f, 3.f)];
}
@end

// The view belongs to the main thread; the drawing thread uses the GL context under its lock.
class MacWindow : public HostWindow {
    OSCI_VIEW* view_ = nil;
    NSOpenGLContext* ctx_ = nil;
    NSTimer* timer_ = nil;
    std::atomic<int> w_{1}, h_{1};
    __weak NSResponder* had_ = nil;       // the keyboard, before
    bool has_ = false;

    void focus() {
        if (view_->typing == has_) return;
        has_ = view_->typing;
        NSWindow* win = view_.window;
        if (has_) had_ = win.firstResponder, [win makeFirstResponder:view_];
        else if (win.firstResponder == view_) [win makeFirstResponder:had_];
    }

    void measure() {
        NSWindow* win = view_.window;
        const CGFloat s = win ? win.backingScaleFactor : NSScreen.mainScreen.backingScaleFactor;
        w_ = std::max(1, int(view_.bounds.size.width * s));
        h_ = std::max(1, int(view_.bounds.size.height * s));
    }

public:
    bool attach(void* parent, int w, int h) override {
        const NSOpenGLPixelFormatAttribute want[] = {NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersion4_1Core, NSOpenGLPFADoubleBuffer,
                                                     NSOpenGLPFAColorSize, 24, 0};
        NSOpenGLPixelFormat* f = [[NSOpenGLPixelFormat alloc] initWithAttributes:want];
        if (!f) return false;
        ctx_ = [[NSOpenGLContext alloc] initWithFormat:f shareContext:nil];
        if (!ctx_) return false;
        view_ = [[OSCI_VIEW alloc] initWithFrame:NSMakeRect(0, 0, w, h)];
        view_->post = [this](WinEvent e) { post(e); };
        view_->text = [this](unsigned c) { postText(c); };
        view_->cross = view_->typing = false;
        view_.wantsBestResolutionOpenGLSurface = YES;
        [(__bridge NSView*)parent addSubview:view_];
        [ctx_ setView:view_];
        [ctx_ update];
        measure();
        timer_ = [NSTimer timerWithTimeInterval:.015 repeats:YES block:^(NSTimer*) { focus(); if (tick) tick(); }];
        [[NSRunLoop mainRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];  // also while a mouse button is down
        return true;
    }
    void resize(int w, int h) override {
        CGLLockContext(ctx_.CGLContextObj);
        [view_ setFrame:NSMakeRect(0, 0, w, h)];
        [ctx_ update];
        measure();
        CGLUnlockContext(ctx_.CGLContextObj);
    }
    double pixelsPerUnit() override { return view_.window ? view_.window.backingScaleFactor : 1; }
    void detach() override {
        [timer_ invalidate];
        timer_ = nil;
        view_->post = nullptr;
        view_->text = nullptr;
        [ctx_ clearDrawable];
        [view_ removeFromSuperview];
        view_ = nil;
        ctx_ = nil;
    }

    void begin() override {
        @autoreleasepool {
        [ctx_ makeCurrentContext];
        GLint one = 1;
        [ctx_ setValues:&one forParameter:NSOpenGLContextParameterSwapInterval];
        }
    }
    void end() override { [NSOpenGLContext clearCurrentContext]; }
    // The main thread must not update the context while a frame is being drawn.
    void startFrame() override { CGLLockContext(CGLGetCurrentContext()); }
    void swap() override {
        @autoreleasepool { [ctx_ flushBuffer]; }
        CGLUnlockContext(CGLGetCurrentContext());
    }
    void size(int& w, int& h) override { w = w_; h = h_; }
    void events(std::vector<WinEvent>& out) override { take(out); }
    void crosshair(bool on) override { view_->cross = on; }
    void typing(bool on) override { view_->typing = on; }
};

std::unique_ptr<HostWindow> HostWindow::create() { return std::make_unique<MacWindow>(); }
const char* HostWindow::type() { return Steinberg::kPlatformTypeNSView; }
