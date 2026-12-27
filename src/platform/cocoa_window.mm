#if defined(__APPLE__)

#include "cocoa_window.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include <cmath>
#include "prismaui/input/actions.h"

namespace {

pui::Modifiers cocoa_mods(NSEventModifierFlags flags) {
    pui::Modifiers m{};
    m.shift = (flags & NSEventModifierFlagShift) != 0;
    // Map Command (or Control) to ctrl for cross-platform `secondary-*` shortcuts
    m.ctrl  = ((flags & NSEventModifierFlagCommand) != 0) || ((flags & NSEventModifierFlagControl) != 0);
    m.alt   = (flags & NSEventModifierFlagOption) != 0;
    return m;
}

uint32_t cocoa_key_to_keycode(unsigned short keyCode, NSString* chars) {
    switch (keyCode) {
        case 53:  return pui::key::Escape;
        case 36:
        case 76:  return pui::key::Enter;
        case 48:  return pui::key::Tab;
        case 49:  return pui::key::Space;
        case 51:  return pui::key::Backspace;
        case 117: return pui::key::Delete;
        case 115: return pui::key::Home;
        case 119: return pui::key::End;
        case 123: return pui::key::Left;
        case 124: return pui::key::Right;
        case 125: return pui::key::Down;
        case 126: return pui::key::Up;
        default: break;
    }
    if (chars && chars.length > 0) {
        unichar ch = [chars characterAtIndex:0];
        if (ch >= 'a' && ch <= 'z') return static_cast<uint32_t>('A' + (ch - 'a'));
        if (ch >= 'A' && ch <= 'Z') return static_cast<uint32_t>(ch);
        if (ch >= '0' && ch <= '9') return static_cast<uint32_t>(ch);
    }
    return 0;
}

uint32_t cocoa_pressed_buttons_mask() {
    NSUInteger pressed = [NSEvent pressedMouseButtons];
    uint32_t mask = 0;
    if (pressed & (1u << 0)) mask |= pui::pointer_buttons::Left;
    if (pressed & (1u << 1)) mask |= pui::pointer_buttons::Right;
    if (pressed & (1u << 2)) mask |= pui::pointer_buttons::Middle;
    return mask;
}

} // namespace

@interface PrismaWindowDelegate : NSObject <NSWindowDelegate>
@property (nonatomic, assign) pui::CocoaWindow* owner;
@end

@implementation PrismaWindowDelegate
- (void)windowWillClose:(NSNotification*)notification {
    (void)notification;
    if (self.owner) self.owner->notify_close();
}
- (void)windowDidChangeBackingProperties:(NSNotification*)notification {
    NSWindow* win = notification.object;
    if (!self.owner || !win || !win.contentView) return;
    NSRect b = win.contentView.bounds;
    CGFloat scale = win.backingScaleFactor > 0.0 ? win.backingScaleFactor : 1.0;
    self.owner->notify_resize(static_cast<int>(std::lround(b.size.width)),
                              static_cast<int>(std::lround(b.size.height)),
                              static_cast<float>(scale));
}
@end

@interface PrismaNSView : NSView
@property (nonatomic, assign) pui::CocoaWindow* owner;
@property (nonatomic, strong) CAMetalLayer* metalLayer;
@property (nonatomic, strong) NSTrackingArea* trackingArea;
@end

@implementation PrismaNSView

- (instancetype)initWithFrame:(NSRect)frameRect owner:(pui::CocoaWindow*)owner {
    self = [super initWithFrame:frameRect];
    if (self) {
        _owner = owner;
        self.wantsLayer = YES;
        _metalLayer = [CAMetalLayer layer];
        _metalLayer.contentsScale = [NSScreen mainScreen] ? [NSScreen mainScreen].backingScaleFactor : 1.0;
        self.layer = _metalLayer;
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    }
    return self;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (self.trackingArea) {
        [self removeTrackingArea:self.trackingArea];
    }
    NSTrackingAreaOptions opts = NSTrackingMouseMoved | NSTrackingActiveInKeyWindow |
                                 NSTrackingInVisibleRect | NSTrackingMouseEnteredAndExited;
    self.trackingArea = [[NSTrackingArea alloc] initWithRect:self.bounds options:opts owner:self userInfo:nil];
    [self addTrackingArea:self.trackingArea];
}

- (void)setFrameSize:(NSSize)newSize {
    [super setFrameSize:newSize];
    if (!self.owner) return;
    CGFloat scale = (self.window && self.window.backingScaleFactor > 0.0)
                        ? self.window.backingScaleFactor
                        : ([NSScreen mainScreen] ? [NSScreen mainScreen].backingScaleFactor : 1.0);
    self.metalLayer.contentsScale = scale;
    self.metalLayer.drawableSize = CGSizeMake(std::max(1.0, std::round(newSize.width * scale)),
                                              std::max(1.0, std::round(newSize.height * scale)));
    self.owner->notify_resize(static_cast<int>(std::lround(newSize.width)),
                              static_cast<int>(std::lround(newSize.height)),
                              static_cast<float>(scale));
}

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    if (self.owner) self.owner->notify_paint();
}

- (pui::Vec2)localPos:(NSEvent*)ev {
    NSPoint p = [self convertPoint:ev.locationInWindow fromView:nil];
    return {static_cast<float>(p.x), static_cast<float>(p.y)};
}

- (BOOL)tryEmitTabletEvent:(NSEvent*)ev action:(pui::PointerAction)action button:(pui::MouseButton)btn {
    if (ev.subtype != NSEventSubtypeTabletPoint) return NO;
    pui::PointerEvent pe{};
    pe.pointer_id = static_cast<uint32_t>(ev.pointingDeviceID);
    pe.pointer_type = (ev.pointingDeviceType == NSPointingDeviceTypeEraser)
                          ? pui::PointerType::Eraser
                          : pui::PointerType::Pen;
    pe.action = action;
    pe.is_primary = true;
    pe.button = btn;
    pe.buttons_mask = cocoa_pressed_buttons_mask();
    if (pe.pointer_type == pui::PointerType::Eraser) pe.buttons_mask |= pui::pointer_buttons::Eraser;
    pe.sample.position = [self localPos:ev];
    pe.sample.pressure = std::clamp(ev.pressure, 0.0f, 1.0f);
    pe.sample.tilt_x = static_cast<float>(ev.tilt.x * 60.0);
    pe.sample.tilt_y = static_cast<float>(ev.tilt.y * 60.0);
    pe.sample.twist  = ev.rotation;
    pe.sample.timestamp_us = static_cast<uint64_t>(ev.timestamp * 1000000.0);
    pe.coalesced.push_back(pe.sample);
    pe.mods = cocoa_mods(ev.modifierFlags);
    self.owner->dispatch_pointer(pe);
    return YES;
}

- (void)mouseDown:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:pui::PointerAction::Down button:pui::MouseButton::Left]) {
        self.owner->dispatch_mouse_down([self localPos:ev], pui::MouseButton::Left, cocoa_mods(ev.modifierFlags));
    }
}
- (void)rightMouseDown:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:pui::PointerAction::Down button:pui::MouseButton::Right]) {
        self.owner->dispatch_mouse_down([self localPos:ev], pui::MouseButton::Right, cocoa_mods(ev.modifierFlags));
    }
}
- (void)otherMouseDown:(NSEvent*)ev {
    if (!self.owner) return;
    self.owner->dispatch_mouse_down([self localPos:ev], pui::MouseButton::Middle, cocoa_mods(ev.modifierFlags));
}

- (void)mouseDragged:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:pui::PointerAction::Move button:pui::MouseButton::Left]) {
        self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
    }
}
- (void)rightMouseDragged:(NSEvent*)ev { [self mouseDragged:ev]; }
- (void)otherMouseDragged:(NSEvent*)ev { [self mouseDragged:ev]; }
- (void)mouseMoved:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:pui::PointerAction::Move button:pui::MouseButton::Left]) {
        self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
    }
}

- (void)mouseUp:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:pui::PointerAction::Up button:pui::MouseButton::Left]) {
        self.owner->dispatch_mouse_up([self localPos:ev], pui::MouseButton::Left, cocoa_mods(ev.modifierFlags));
    }
}
- (void)rightMouseUp:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:pui::PointerAction::Up button:pui::MouseButton::Right]) {
        self.owner->dispatch_mouse_up([self localPos:ev], pui::MouseButton::Right, cocoa_mods(ev.modifierFlags));
    }
}
- (void)otherMouseUp:(NSEvent*)ev {
    if (!self.owner) return;
    self.owner->dispatch_mouse_up([self localPos:ev], pui::MouseButton::Middle, cocoa_mods(ev.modifierFlags));
}

- (void)scrollWheel:(NSEvent*)ev {
    if (!self.owner) return;
    float dy = ev.hasPreciseScrollingDeltas ? static_cast<float>(ev.scrollingDeltaY * 0.1)
                                            : static_cast<float>(ev.scrollingDeltaY);
    self.owner->dispatch_wheel([self localPos:ev], dy, cocoa_mods(ev.modifierFlags));
}

- (void)keyDown:(NSEvent*)ev {
    if (!self.owner) return;
    uint32_t kc = cocoa_key_to_keycode(ev.keyCode, ev.charactersIgnoringModifiers);
    const char* utf8 = ev.characters ? [ev.characters UTF8String] : "";
    self.owner->dispatch_key(kc, true, cocoa_mods(ev.modifierFlags), utf8 ? utf8 : "");
}

- (void)keyUp:(NSEvent*)ev {
    if (!self.owner) return;
    uint32_t kc = cocoa_key_to_keycode(ev.keyCode, ev.charactersIgnoringModifiers);
    self.owner->dispatch_key(kc, false, cocoa_mods(ev.modifierFlags), {});
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    (void)sender;
    return NSDragOperationCopy;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    if (!self.owner) return NO;
    NSPasteboard* pb = [sender draggingPasteboard];
    NSArray<NSURL*>* urls = [pb readObjectsForClasses:@[[NSURL class]]
                                              options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    std::vector<std::string> paths;
    for (NSURL* url in urls) {
        if (url.path && url.path.UTF8String) {
            paths.emplace_back(url.path.UTF8String);
        }
    }
    if (!paths.empty()) {
        self.owner->dispatch_file_drop(std::move(paths));
        return YES;
    }
    return NO;
}

@end

namespace pui {

struct CocoaWindow::ObjcState {
    NSWindow* window = nil;
    PrismaNSView* view = nil;
    PrismaWindowDelegate* delegate = nil;
    NSTimer* anim_timer = nil;
};

CocoaWindow::CocoaWindow() : objc_(std::make_unique<ObjcState>()) {}

CocoaWindow::~CocoaWindow() {
    close();
}

void* CocoaWindow::native_handle() const {
    return (__bridge void*)objc_->view;
}

void* CocoaWindow::metal_layer() const {
    return (__bridge void*)objc_->view.metalLayer;
}

bool CocoaWindow::create_toplevel(const std::string& title, int dip_w, int dip_h,
                                  PlatformWindowCallbacks cbs) {
    @autoreleasepool {
        cbs_ = std::move(cbs);
        is_child_ = false;

        NSApplication* app = [NSApplication sharedApplication];
        if (app.activationPolicy == NSApplicationActivationPolicyProhibited) {
            [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        }

        NSRect frame = NSMakeRect(0, 0, std::max(1, dip_w), std::max(1, dip_h));
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        objc_->window = [[NSWindow alloc] initWithContentRect:frame
                                                    styleMask:style
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        if (!objc_->window) return false;

        objc_->window.title = [NSString stringWithUTF8String:title.c_str()];
        [objc_->window center];

        objc_->delegate = [[PrismaWindowDelegate alloc] init];
        objc_->delegate.owner = this;
        objc_->window.delegate = objc_->delegate;

        objc_->view = [[PrismaNSView alloc] initWithFrame:frame owner:this];
        objc_->window.contentView = objc_->view;
        [objc_->window makeFirstResponder:objc_->view];

        CGFloat scale = objc_->window.backingScaleFactor > 0.0 ? objc_->window.backingScaleFactor : 1.0;
        dpi_scale_ = static_cast<float>(scale);
        phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w * dpi_scale_)));
        phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h * dpi_scale_)));
        objc_->view.metalLayer.contentsScale = scale;
        objc_->view.metalLayer.drawableSize = CGSizeMake(phys_w_, phys_h_);

        open_ = true;
        return true;
    }
}

bool CocoaWindow::create_embedded(void* native_parent, int dip_w, int dip_h,
                                  PlatformWindowCallbacks cbs) {
    if (!native_parent) return false;
    @autoreleasepool {
        cbs_ = std::move(cbs);
        is_child_ = true;

        NSView* parent = (__bridge NSView*)native_parent;
        NSRect frame = NSMakeRect(0, 0, std::max(1, dip_w), std::max(1, dip_h));
        objc_->view = [[PrismaNSView alloc] initWithFrame:frame owner:this];
        objc_->view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [parent addSubview:objc_->view];

        CGFloat scale = (parent.window && parent.window.backingScaleFactor > 0.0)
                            ? parent.window.backingScaleFactor
                            : ([NSScreen mainScreen] ? [NSScreen mainScreen].backingScaleFactor : 1.0);
        dpi_scale_ = static_cast<float>(scale);
        phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w * dpi_scale_)));
        phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h * dpi_scale_)));
        objc_->view.metalLayer.contentsScale = scale;
        objc_->view.metalLayer.drawableSize = CGSizeMake(phys_w_, phys_h_);

        open_ = true;
        return true;
    }
}

void CocoaWindow::set_bounds(int dip_w, int dip_h) {
    @autoreleasepool {
        if (objc_->window) {
            [objc_->window setContentSize:NSMakeSize(std::max(1, dip_w), std::max(1, dip_h))];
        } else if (objc_->view) {
            [objc_->view setFrameSize:NSMakeSize(std::max(1, dip_w), std::max(1, dip_h))];
        }
    }
}

void CocoaWindow::show() {
    @autoreleasepool {
        if (objc_->window) {
            [objc_->window makeKeyAndOrderFront:nil];
            [NSApp activateIgnoringOtherApps:YES];
        }
    }
}

void CocoaWindow::close() {
    @autoreleasepool {
        open_ = false;
        set_animation_timer(false);
        if (objc_->view) {
            objc_->view.owner = nullptr;
            if (is_child_) [objc_->view removeFromSuperview];
            objc_->view = nil;
        }
        if (objc_->window) {
            objc_->window.delegate = nil;
            [objc_->window close];
            objc_->window = nil;
        }
        if (objc_->delegate) {
            objc_->delegate.owner = nullptr;
            objc_->delegate = nil;
        }
        if (cursor_hidden_) {
            [NSCursor unhide];
            cursor_hidden_ = false;
        }
    }
}

void CocoaWindow::set_cursor(CursorKind kind) {
    if (cursor_ == kind) return;
    cursor_ = kind;
    @autoreleasepool {
        if (kind == CursorKind::Hidden) {
            if (!cursor_hidden_) {
                [NSCursor hide];
                cursor_hidden_ = true;
            }
            return;
        }
        if (cursor_hidden_) {
            [NSCursor unhide];
            cursor_hidden_ = false;
        }
        NSCursor* c = [NSCursor arrowCursor];
        switch (kind) {
            case CursorKind::Hand:      c = [NSCursor pointingHandCursor]; break;
            case CursorKind::IBeam:     c = [NSCursor IBeamCursor]; break;
            case CursorKind::ResizeEW:  c = [NSCursor resizeLeftRightCursor]; break;
            case CursorKind::ResizeNS:  c = [NSCursor resizeUpDownCursor]; break;
            case CursorKind::Crosshair: c = [NSCursor crosshairCursor]; break;
            default:                    c = [NSCursor arrowCursor]; break;
        }
        [c set];
    }
}

void CocoaWindow::set_capture(bool) {
    // Cocoa delivers mouseDragged/mouseUp to the initial mouseDown view automatically
}

void CocoaWindow::invalidate() {
    @autoreleasepool {
        if (objc_->view) [objc_->view setNeedsDisplay:YES];
    }
}

void CocoaWindow::set_animation_timer(bool active) {
    anim_timer_ = active;
    @autoreleasepool {
        if (active && !objc_->anim_timer && is_child_) {
            PrismaNSView* view = objc_->view;
            objc_->anim_timer = [NSTimer scheduledTimerWithTimeInterval:(1.0 / 120.0)
                                                                repeats:YES
                                                                  block:^(NSTimer*) {
                if (view) [view setNeedsDisplay:YES];
            }];
        } else if (!active && objc_->anim_timer) {
            [objc_->anim_timer invalidate];
            objc_->anim_timer = nil;
        }
    }
}

void CocoaWindow::present_cgimage_bgra8(const uint32_t* pixels, int w, int h) {
    if (!objc_->view || !pixels || w <= 0 || h <= 0) return;
    @autoreleasepool {
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef prov = CGDataProviderCreateWithData(
            nullptr, pixels, static_cast<size_t>(w) * h * 4, nullptr);
        CGBitmapInfo info = kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst;
        CGImageRef img = CGImageCreate(
            static_cast<size_t>(w), static_cast<size_t>(h), 8, 32,
            static_cast<size_t>(w) * 4, cs, info, prov, nullptr, false, kCGRenderingIntentDefault);
        if (img) {
            objc_->view.layer.contents = (__bridge id)img;
            CGImageRelease(img);
        }
        CGDataProviderRelease(prov);
        CGColorSpaceRelease(cs);
    }
}

WindowAppearance CocoaWindow::appearance() const {
    @autoreleasepool {
        NSAppearance* app = [NSApp effectiveAppearance];
        NSAppearanceName match = [app bestMatchFromAppearancesWithNames:@[
            NSAppearanceNameDarkAqua, NSAppearanceNameAqua
        ]];
        return [match isEqualToString:NSAppearanceNameAqua]
                   ? WindowAppearance::Light
                   : WindowAppearance::Dark;
    }
}

std::string CocoaWindow::clipboard_text() const {
    @autoreleasepool {
        NSString* str = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        return (str && str.UTF8String) ? std::string(str.UTF8String) : std::string{};
    }
}

void CocoaWindow::set_clipboard_text(std::string_view text) const {
    @autoreleasepool {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        NSString* s = [[NSString alloc] initWithBytes:text.data()
                                               length:text.size()
                                             encoding:NSUTF8StringEncoding];
        if (s) [pb setString:s forType:NSPasteboardTypeString];
    }
}

std::optional<std::string> CocoaWindow::open_file_dialog(const FileDialogOptions& opts) const {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = NO;
        if (!opts.title.empty()) panel.title = [NSString stringWithUTF8String:opts.title.c_str()];
        if ([panel runModal] == NSModalResponseOK && panel.URL && panel.URL.path.UTF8String) {
            return std::string(panel.URL.path.UTF8String);
        }
        return std::nullopt;
    }
}

std::optional<std::string> CocoaWindow::save_file_dialog(const FileDialogOptions& opts) const {
    @autoreleasepool {
        NSSavePanel* panel = [NSSavePanel savePanel];
        if (!opts.title.empty()) panel.title = [NSString stringWithUTF8String:opts.title.c_str()];
        if (!opts.default_name.empty()) {
            panel.nameFieldStringValue = [NSString stringWithUTF8String:opts.default_name.c_str()];
        }
        if ([panel runModal] == NSModalResponseOK && panel.URL && panel.URL.path.UTF8String) {
            return std::string(panel.URL.path.UTF8String);
        }
        return std::nullopt;
    }
}

void CocoaWindow::wake_event_loop() const {
    @autoreleasepool {
        NSEvent* ev = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                         location:NSZeroPoint
                                    modifierFlags:0
                                        timestamp:0
                                     windowNumber:0
                                          context:nil
                                          subtype:0
                                            data1:0
                                            data2:0];
        [NSApp postEvent:ev atStart:NO];
    }
}

void CocoaWindow::pump_events() {
    @autoreleasepool {
        for (;;) {
            NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                             untilDate:[NSDate distantPast]
                                                inMode:NSDefaultRunLoopMode
                                               dequeue:YES];
            if (!ev) break;
            if (ev.type == NSEventTypeApplicationDefined) {
                if (cbs_.on_wake) cbs_.on_wake();
            } else {
                [NSApp sendEvent:ev];
            }
        }
    }
}

void CocoaWindow::wait_events() {
    @autoreleasepool {
        NSDate* until = anim_timer_ ? [NSDate dateWithTimeIntervalSinceNow:0.008] : [NSDate distantFuture];
        NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                         untilDate:until
                                            inMode:NSDefaultRunLoopMode
                                           dequeue:YES];
        if (ev) {
            if (ev.type == NSEventTypeApplicationDefined) {
                if (cbs_.on_wake) cbs_.on_wake();
            } else {
                [NSApp sendEvent:ev];
            }
        }
    }
}

void CocoaWindow::notify_resize(int dip_w, int dip_h, float scale) {
    dpi_scale_ = std::max(1.0f, scale);
    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h * dpi_scale_)));
    if (cbs_.on_resize) cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
}

void CocoaWindow::notify_paint() {
    if (cbs_.on_paint) cbs_.on_paint();
}

void CocoaWindow::notify_close() {
    open_ = false;
    if (cbs_.on_close) cbs_.on_close();
}

void CocoaWindow::dispatch_mouse_down(Vec2 pos, MouseButton btn, Modifiers mods) {
    last_mouse_ = pos;
    has_last_mouse_ = true;
    if (cbs_.on_mouse_down) {
        MouseDownEvent ev{pos, btn, mods, false};
        cbs_.on_mouse_down(ev);
    }
}

void CocoaWindow::dispatch_mouse_move(Vec2 pos, uint32_t buttons, Modifiers mods) {
    Vec2 delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
    last_mouse_ = pos;
    has_last_mouse_ = true;
    if (cbs_.on_mouse_move) {
        MouseMoveEvent ev{};
        ev.position = pos;
        ev.delta = delta;
        ev.left_down   = (buttons & pointer_buttons::Left) != 0;
        ev.right_down  = (buttons & pointer_buttons::Right) != 0;
        ev.middle_down = (buttons & pointer_buttons::Middle) != 0;
        ev.mods = mods;
        cbs_.on_mouse_move(ev);
    }
}

void CocoaWindow::dispatch_mouse_up(Vec2 pos, MouseButton btn, Modifiers mods) {
    if (cbs_.on_mouse_up) {
        MouseUpEvent ev{pos, btn, mods, false};
        cbs_.on_mouse_up(ev);
    }
}

void CocoaWindow::dispatch_wheel(Vec2 pos, float delta_y, Modifiers mods) {
    if (cbs_.on_mouse_wheel) {
        MouseWheelEvent ev{pos, delta_y, mods, false};
        cbs_.on_mouse_wheel(ev);
    }
}

void CocoaWindow::dispatch_pointer(PointerEvent& ev) {
    last_mouse_ = ev.sample.position;
    has_last_mouse_ = true;
    if (cbs_.on_pointer) cbs_.on_pointer(ev);
}

void CocoaWindow::dispatch_key(uint32_t key_code, bool pressed, Modifiers mods, std::string_view text) {
    if (key_code != 0 && cbs_.on_key) {
        KeyEvent ev{key_code, pressed, mods, false};
        cbs_.on_key(ev);
    }
    if (pressed && !mods.ctrl && !mods.alt && !text.empty() && cbs_.on_text_input) {
        // Decode first UTF-8 scalar
        const auto* b = reinterpret_cast<const uint8_t*>(text.data());
        uint32_t cp = b[0];
        if ((cp & 0xE0u) == 0xC0u && text.size() >= 2) {
            cp = ((b[0] & 0x1Fu) << 6) | (b[1] & 0x3Fu);
        } else if ((cp & 0xF0u) == 0xE0u && text.size() >= 3) {
            cp = ((b[0] & 0x0Fu) << 12) | ((b[1] & 0x3Fu) << 6) | (b[2] & 0x3Fu);
        } else if ((cp & 0xF8u) == 0xF0u && text.size() >= 4) {
            cp = ((b[0] & 0x07u) << 18) | ((b[1] & 0x3Fu) << 12) | ((b[2] & 0x3Fu) << 6) | (b[3] & 0x3Fu);
        }
        if (cp >= 0x20u && cp != 0x7Fu) {
            TextInputEvent tev{cp, false};
            cbs_.on_text_input(tev);
        }
    }
}

void CocoaWindow::dispatch_file_drop(std::vector<std::string> paths) {
    if (cbs_.on_file_drop) cbs_.on_file_drop(std::move(paths));
}

} // namespace pui

#endif // __APPLE__
