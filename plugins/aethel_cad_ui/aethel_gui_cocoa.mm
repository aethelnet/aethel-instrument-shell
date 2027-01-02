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
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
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

- (void)viewWillMoveToSuperview:(NSView *)newSuperview {
    if (!newSuperview) {
        [self stopTimer];
    }
    [super viewWillMoveToSuperview:newSuperview];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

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
    if (self.window) [self.window makeFirstResponder:self];
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    const bool shift = ([event modifierFlags] & NSEventModifierFlagShift) != 0;
    _ui->on_mouse_down(static_cast<float>(p.x), static_cast<float>(p.y), shift, false);
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
}

- (void)keyDown:(NSEvent *)event {
    if (!_ui) { [super keyDown:event]; return; }
    const NSEventModifierFlags mods = [event modifierFlags];
    const bool shift = (mods & NSEventModifierFlagShift) != 0;
    const bool ctrl  = (mods & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) != 0;
    const unsigned short vk = [event keyCode];
    uint32_t kc = aethel_ui::Key_None;
    char ch = 0;
    switch (vk) {
        case 51:  kc = aethel_ui::Key_Backspace; break;
        case 48:  kc = aethel_ui::Key_Tab;       break;
        case 36:
        case 76:  kc = aethel_ui::Key_Return;    break;
        case 53:  kc = aethel_ui::Key_Escape;    break;
        case 123: kc = aethel_ui::Key_Left;      break;
        case 124: kc = aethel_ui::Key_Right;     break;
        case 126: kc = aethel_ui::Key_Up;        break;
        case 125: kc = aethel_ui::Key_Down;      break;
        case 115: kc = aethel_ui::Key_Home;      break;
        case 119: kc = aethel_ui::Key_End;       break;
        case 117: kc = aethel_ui::Key_Delete;    break;
        default: {
            NSString *chars = ctrl ? [event charactersIgnoringModifiers] : [event characters];
            if (chars && [chars length] > 0) {
                unichar u = [chars characterAtIndex:0];
                if (u >= 32 && u <= 126) {
                    ch = static_cast<char>(u);
                    if (ctrl && ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            break;
        }
    }
    if ((kc != aethel_ui::Key_None || ch != 0) && _ui->on_key_down(kc, ch, ctrl, shift)) {
        _ui->render(0.0f);
        [self setNeedsDisplay:YES];
        return;
    }
    [super keyDown:event];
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

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    if ([pb stringForType:NSPasteboardTypeFileURL] != nil) {
        return NSDragOperationCopy;
    }
    return NSDragOperationNone;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    if (!_ui) return NO;
    NSPasteboard *pb = [sender draggingPasteboard];
    NSString *urlStr = [pb stringForType:NSPasteboardTypeFileURL];
    if (!urlStr) return NO;
    NSURL *url = [NSURL URLWithString:urlStr];
    NSString *path = url ? [url path] : nil;
    if (!path || [path length] == 0) return NO;
    const char *utf8 = [path UTF8String];
    if (!utf8 || !*utf8) return NO;
    const bool ok = _ui->on_file_drop(std::string(utf8));
    _ui->render(0.0f);
    [self setNeedsDisplay:YES];
    return ok ? YES : NO;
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

std::string cocoa_get_clipboard() {
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    // Finder Cmd+C puts a bare filename on String and the real file path on FileURL — check FileURL first!
    if (NSString *urlStr = [pb stringForType:NSPasteboardTypeFileURL]) {
        if (NSURL *url = [NSURL URLWithString:urlStr]) {
            if (NSString *path = [url path]) {
                const char *utf8 = [path UTF8String];
                if (utf8 && *utf8) return std::string(utf8);
            }
        }
    }
    NSString *s = [pb stringForType:NSPasteboardTypeString];
    if (!s) return {};
    const char *utf8 = [s UTF8String];
    return utf8 ? std::string(utf8) : std::string{};
}

void cocoa_set_clipboard(const std::string &text) {
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    [pb clearContents];
    NSString *s = [NSString stringWithUTF8String:text.c_str()];
    if (s) [pb setString:s forType:NSPasteboardTypeString];
}

} // namespace aethel_ui
