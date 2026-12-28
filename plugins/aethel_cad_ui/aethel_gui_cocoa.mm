#import <Cocoa/Cocoa.h>
#include "aethel_cad_ui.hpp"

#ifndef AETHEL_COCOA_VIEW_CLASS
#define AETHEL_COCOA_VIEW_CLASS AethelCadView
#endif

@interface AETHEL_COCOA_VIEW_CLASS : NSView {
    aethel_ui::AethelCadUi *_ui;
    NSTimer *_timer;
}
- (instancetype)initWithFrame:(NSRect)frame ui:(aethel_ui::AethelCadUi *)ui;
- (void)stopTimer;
@end

@implementation AETHEL_COCOA_VIEW_CLASS

- (instancetype)initWithFrame:(NSRect)frame ui:(aethel_ui::AethelCadUi *)ui {
    self = [super initWithFrame:frame];
    if (self) {
        _ui = ui;
        _timer = [NSTimer scheduledTimerWithTimeInterval:(1.0 / 30.0)
                                                  target:self
                                                selector:@selector(onTick:)
                                                userInfo:nil
                                                 repeats:YES];
        [[NSRunLoop mainRunLoop] addTimer:_timer forMode:NSRunLoopCommonModes];
    }
    return self;
}

- (void)stopTimer {
    if (_timer) {
        [_timer invalidate];
        _timer = nil;
    }
    _ui = nullptr;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }

- (void)onTick:(NSTimer *)timer {
    (void)timer;
    if (_ui && !self.hidden) {
        _ui->render(0.033f);
        [self setNeedsDisplay:YES];
    }
}

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    if (!_ui) return;
    const int bw = static_cast<int>(std::lround(self.bounds.size.width));
    const int bh = static_cast<int>(std::lround(self.bounds.size.height));
    if (bw >= 64 && bh >= 64 && (bw != _ui->width() || bh != _ui->height())) {
        _ui->set_viewport_size(bw, bh);
        _ui->render(0.0f);
    }
    const auto &cv = _ui->canvas();
    const int w = cv.width();
    const int h = cv.height();
    if (w <= 0 || h <= 0) return;

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef prov = CGDataProviderCreateWithData(
        nullptr, cv.data(), static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, nullptr);
    CGImageRef img = CGImageCreate(
        static_cast<size_t>(w), static_cast<size_t>(h), 8, 32,
        static_cast<size_t>(w) * 4u, cs,
        kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst,
        prov, nullptr, false, kCGRenderingIntentDefault);

    CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
    if (ctx && img) {
        const auto &bg = _ui->palette().bg;
        CGContextSaveGState(ctx);
        CGContextSetRGBFillColor(ctx, bg.r / 255.0, bg.g / 255.0, bg.b / 255.0, 1.0);
        CGContextFillRect(ctx, self.bounds);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        // Un-flip for CGContextDrawImage since isFlipped == YES; draws native 2x Retina backing cleanly centered
        CGContextTranslateCTM(ctx, 0.0, self.bounds.size.height);
        CGContextScaleCTM(ctx, 1.0, -1.0);
        const CGRect dst = CGRectMake(
            static_cast<CGFloat>(_ui->fit_off_x()),
            self.bounds.size.height - static_cast<CGFloat>(_ui->fit_off_y() + _ui->fit_height()),
            static_cast<CGFloat>(_ui->fit_width()),
            static_cast<CGFloat>(_ui->fit_height()));
        CGContextDrawImage(ctx, dst, img);
        CGContextRestoreGState(ctx);
    }

    if (img) CGImageRelease(img);
    if (prov) CGDataProviderRelease(prov);
    if (cs) CGColorSpaceRelease(cs);
}

- (void)mouseDown:(NSEvent *)event {
    if (!_ui) return;
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    _ui->on_mouse_down(static_cast<float>(p.x), static_cast<float>(p.y), shift, false);
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

- (void)rightMouseDown:(NSEvent *)event {
    if (!_ui) return;
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    _ui->on_mouse_down(static_cast<float>(p.x), static_cast<float>(p.y), shift, true);
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)event {
    if (!_ui) return;
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    _ui->on_mouse_move(static_cast<float>(p.x), static_cast<float>(p.y), shift);
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

- (void)mouseMoved:(NSEvent *)event {
    if (!_ui) return;
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    _ui->on_mouse_move(static_cast<float>(p.x), static_cast<float>(p.y), shift);
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event {
    (void)event;
    if (!_ui) return;
    _ui->on_mouse_up();
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

- (void)scrollWheel:(NSEvent *)event {
    if (!_ui) return;
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    const float delta = static_cast<float>([event scrollingDeltaY]) * 0.25f;
    _ui->on_mouse_wheel(static_cast<float>(p.x), static_cast<float>(p.y), delta, shift);
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

@end

namespace aethel_ui {

void *cocoa_create_view(void *parent_nsview, AethelCadUi *ui) {
    if (!parent_nsview || !ui) return nullptr;
    NSView *parent = (__bridge NSView *)parent_nsview;
    NSRect rect = NSMakeRect(0, 0, ui->width(), ui->height());
    AETHEL_COCOA_VIEW_CLASS *view = [[AETHEL_COCOA_VIEW_CLASS alloc] initWithFrame:rect ui:ui];
    view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [parent addSubview:view];
    ui->render(0.0f);
    [view setNeedsDisplay:YES];
    return (__bridge_retained void *)view;
}

void cocoa_destroy_view(void *view_handle) {
    if (!view_handle) return;
    AETHEL_COCOA_VIEW_CLASS *view = (__bridge_transfer AETHEL_COCOA_VIEW_CLASS *)view_handle;
    [view stopTimer];
    [view removeFromSuperview];
}

void cocoa_show_view(void *view_handle, bool show) {
    if (!view_handle) return;
    AETHEL_COCOA_VIEW_CLASS *view = (__bridge AETHEL_COCOA_VIEW_CLASS *)view_handle;
    [view setHidden:!show];
}

void cocoa_resize_view(void *view_handle, uint32_t w, uint32_t h) {
    if (!view_handle) return;
    AETHEL_COCOA_VIEW_CLASS *view = (__bridge AETHEL_COCOA_VIEW_CLASS *)view_handle;
    [view setFrameSize:NSMakeSize(w, h)];
}

void cocoa_request_redraw(void *view_handle) {
    if (!view_handle) return;
    AETHEL_COCOA_VIEW_CLASS *view = (__bridge AETHEL_COCOA_VIEW_CLASS *)view_handle;
    [view setNeedsDisplay:YES];
}

} // namespace aethel_ui
