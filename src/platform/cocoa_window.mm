#if defined(__APPLE__)

#include "cocoa_window.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include "prismaui/input/actions.h"

namespace {

constexpr short kPrismaWakeSubtype = 0x5055;
constexpr NSInteger kPrismaWakeMagic = 0x50554957;

NSString* ns_string_from_utf8(std::string_view sv) {
    if (sv.empty()) return @"";
    NSString* s = [[NSString alloc] initWithBytes:sv.data()
                                           length:sv.size()
                                         encoding:NSUTF8StringEncoding];
    return s ? s : @"";
}

prismaui::Modifiers cocoa_mods(NSEventModifierFlags flags) {
    prismaui::Modifiers m{};
    m.shift = (flags & NSEventModifierFlagShift) != 0;
    m.ctrl  = (flags & NSEventModifierFlagControl) != 0;
    m.alt   = (flags & NSEventModifierFlagOption) != 0;
    m.super = (flags & NSEventModifierFlagCommand) != 0;
    return m;
}

uint32_t cocoa_key_to_keycode(unsigned short keyCode, NSString* chars) {
    switch (keyCode) {
        // ANSI hardware keycodes for letters and digits (layout- & Shift-independent for Cmd+Shift shortcuts)
        case 0:  return 'A'; case 11: return 'B'; case 8:  return 'C'; case 2:  return 'D';
        case 14: return 'E'; case 3:  return 'F'; case 5:  return 'G'; case 4:  return 'H';
        case 34: return 'I'; case 38: return 'J'; case 40: return 'K'; case 37: return 'L';
        case 46: return 'M'; case 45: return 'N'; case 31: return 'O'; case 35: return 'P';
        case 12: return 'Q'; case 15: return 'R'; case 1:  return 'S'; case 17: return 'T';
        case 32: return 'U'; case 9:  return 'V'; case 13: return 'W'; case 7:  return 'X';
        case 16: return 'Y'; case 6:  return 'Z';
        case 29: return '0'; case 18: return '1'; case 19: return '2'; case 20: return '3';
        case 21: return '4'; case 23: return '5'; case 22: return '6'; case 26: return '7';
        case 28: return '8'; case 25: return '9';
        case 53:  return prismaui::key::Escape;
        case 36:
        case 76:  return prismaui::key::Enter;
        case 48:  return prismaui::key::Tab;
        case 49:  return prismaui::key::Space;
        case 51:  return prismaui::key::Backspace;
        case 117: return prismaui::key::Delete;
        case 115: return prismaui::key::Home;
        case 119: return prismaui::key::End;
        case 123: return prismaui::key::Left;
        case 124: return prismaui::key::Right;
        case 125: return prismaui::key::Down;
        case 126: return prismaui::key::Up;
        case 116: return prismaui::key::PageUp;
        case 121: return prismaui::key::PageDown;
        case 114: return prismaui::key::Insert;
        case 33:  return prismaui::key::BracketLeft;
        case 30:  return prismaui::key::BracketRight;
        case 42:  return prismaui::key::Backslash;
        case 27:  return prismaui::key::Minus;
        case 24:  return prismaui::key::Equal;
        case 43:  return prismaui::key::Comma;
        case 47:  return prismaui::key::Period;
        case 44:  return prismaui::key::Slash;
        case 41:  return prismaui::key::Semicolon;
        case 39:  return prismaui::key::Quote;
        case 50:  return prismaui::key::Backquote;
        case 122: return prismaui::key::F1;
        case 120: return prismaui::key::F2;
        case 99:  return prismaui::key::F3;
        case 118: return prismaui::key::F4;
        case 96:  return prismaui::key::F5;
        case 97:  return prismaui::key::F6;
        case 98:  return prismaui::key::F7;
        case 100: return prismaui::key::F8;
        case 101: return prismaui::key::F9;
        case 109: return prismaui::key::F10;
        case 103: return prismaui::key::F11;
        case 111: return prismaui::key::F12;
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
    if (pressed & (1u << 0)) mask |= prismaui::pointer_buttons::Left;
    if (pressed & (1u << 1)) mask |= prismaui::pointer_buttons::Right;
    if (pressed & (1u << 2)) mask |= prismaui::pointer_buttons::Middle;
    return mask;
}

} // namespace

@interface PrismaMenuTarget : NSObject
@property (nonatomic, assign) std::function<void(std::string_view)>* callback;
- (void)onMenuItem:(NSMenuItem*)sender;
@end

@implementation PrismaMenuTarget
- (void)onMenuItem:(NSMenuItem*)sender {
    if (!self.callback || !(*self.callback)) return;
    NSString* action = sender.representedObject;
    if ([action isKindOfClass:[NSString class]] && action.UTF8String) {
        (*self.callback)(action.UTF8String);
    }
}
@end

@interface PrismaNSWindow : NSWindow
@end

@implementation PrismaNSWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

@interface PrismaWindowDelegate : NSObject <NSWindowDelegate>
@property (nonatomic, assign) prismaui::CocoaWindow* owner;
@end

@implementation PrismaWindowDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender {
    (void)sender;
    if (self.owner) return self.owner->notify_close_requested() ? YES : NO;
    return YES;
}
- (void)windowDidBecomeKey:(NSNotification*)notification {
    (void)notification;
    if (self.owner) self.owner->notify_window_focus(true);
}
- (void)windowDidResignKey:(NSNotification*)notification {
    NSWindow* win = notification.object;
    if (win && [win.contentView respondsToSelector:@selector(resetTransientInputState)]) {
        [win.contentView performSelector:@selector(resetTransientInputState)];
    }
    if (self.owner) {
        self.owner->set_cursor(prismaui::CursorKind::Default);
        self.owner->notify_window_focus(false);
    }
}
- (void)windowWillClose:(NSNotification*)notification {
    NSWindow* win = notification.object;
    if (win) win.delegate = nil;
    prismaui::CocoaWindow* own = self.owner;
    self.owner = nullptr;
    if (own) own->notify_close();
}
- (void)windowDidChangeBackingProperties:(NSNotification*)notification {
    NSWindow* win = notification.object;
    if (!self.owner || !win || !win.contentView) return;
    NSRect b = win.contentView.bounds;
    CGFloat scale = win.backingScaleFactor > 0.0 ? win.backingScaleFactor : 1.0;
    if ([win.contentView.layer isKindOfClass:[CAMetalLayer class]]) {
        CAMetalLayer* ml = static_cast<CAMetalLayer*>(win.contentView.layer);
        ml.contentsScale = scale;
        ml.drawableSize = CGSizeMake(std::max(1.0, std::round(b.size.width * scale)),
                                     std::max(1.0, std::round(b.size.height * scale)));
    }
    self.owner->notify_resize(static_cast<int>(std::lround(b.size.width)),
                              static_cast<int>(std::lround(b.size.height)),
                              static_cast<float>(scale));
}
@end

@interface PrismaNSView : NSView <NSTextInputClient, NSDraggingSource>
@property (nonatomic, assign) prismaui::CocoaWindow* owner;
@property (nonatomic, strong) CAMetalLayer* metalLayer;
@property (nonatomic, strong) NSTrackingArea* trackingArea;
@property (nonatomic, copy) NSString* fallbackMarkedText;
@property (nonatomic, assign) BOOL allowExternalMove;
@property (nonatomic, assign) BOOL tabletInProximity;
@property (nonatomic, assign) uint32_t tabletDeviceID;
@property (nonatomic, assign) prismaui::PointerType tabletPointerType;
@property (nonatomic, assign) NSEventModifierFlags lastModFlags;
- (void)resetTransientInputState;
@end

@implementation PrismaNSView {
    std::vector<uint32_t> _cmdHeldKeys;
}

- (instancetype)initWithFrame:(NSRect)frameRect owner:(prismaui::CocoaWindow*)owner {
    self = [super initWithFrame:frameRect];
    if (self) {
        _owner = owner;
        _tabletDeviceID = 1;
        _tabletPointerType = prismaui::PointerType::Pen;
        _metalLayer = [CAMetalLayer layer];
        _metalLayer.contentsScale = [NSScreen mainScreen] ? [NSScreen mainScreen].backingScaleFactor : 1.0;
        // Assign layer BEFORE `wantsLayer = YES` for proper AppKit layer-hosting semantics.
        self.layer = _metalLayer;
        self.wantsLayer = YES;
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    }
    return self;
}

- (CALayer*)makeBackingLayer {
    if (!_metalLayer) _metalLayer = [CAMetalLayer layer];
    return _metalLayer;
}
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer {
    if (self.owner) self.owner->notify_paint();
}
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }

- (void)syncBackingScaleAndSize {
    if (!self.owner) return;
    CGFloat scale = (self.window && self.window.backingScaleFactor > 0.0)
                        ? self.window.backingScaleFactor
                        : ([NSScreen mainScreen] ? [NSScreen mainScreen].backingScaleFactor : 1.0);
    NSSize sz = self.bounds.size;
    self.metalLayer.contentsScale = scale;
    self.metalLayer.drawableSize = CGSizeMake(std::max(1.0, std::round(sz.width * scale)),
                                              std::max(1.0, std::round(sz.height * scale)));
    self.owner->notify_resize(static_cast<int>(std::lround(sz.width)),
                              static_cast<int>(std::lround(sz.height)),
                              static_cast<float>(scale));
}

- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    [self syncBackingScaleAndSize];
}

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    if (self.window) [self syncBackingScaleAndSize];
}

- (void)resetTransientInputState {
    _tabletInProximity = NO;
    if (self.owner && !_cmdHeldKeys.empty()) {
        auto keys = std::move(_cmdHeldKeys);
        _cmdHeldKeys.clear();
        for (uint32_t kc : keys) {
            self.owner->dispatch_key_only(kc, false, prismaui::Modifiers{});
        }
    }
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (self.trackingArea) {
        [self removeTrackingArea:self.trackingArea];
    }
    NSTrackingAreaOptions opts = NSTrackingMouseMoved | NSTrackingActiveInActiveApp |
                                 NSTrackingInVisibleRect | NSTrackingMouseEnteredAndExited |
                                 NSTrackingCursorUpdate;
    self.trackingArea = [[NSTrackingArea alloc] initWithRect:self.bounds options:opts owner:self userInfo:nil];
    [self addTrackingArea:self.trackingArea];
}

- (void)cursorUpdate:(NSEvent*)ev {
    (void)ev;
    if (self.owner) {
        // Re-apply current PrismaUI cursor after AppKit resets it on window edges/dialogs.
        self.owner->reapply_cursor();
    }
}

- (void)mouseEntered:(NSEvent*)ev {
    if (!self.owner) return;
    self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
}

- (void)mouseExited:(NSEvent*)ev {
    _tabletInProximity = NO;
    if (!self.owner) return;
    self.owner->dispatch_mouse_move({-10000.0f, -10000.0f}, 0u, cocoa_mods(ev.modifierFlags));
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

- (prismaui::Vec2)localPos:(NSEvent*)ev {
    NSPoint p = [self convertPoint:ev.locationInWindow fromView:nil];
    return {static_cast<float>(p.x), static_cast<float>(p.y)};
}

- (void)updateTabletProximityFromEvent:(NSEvent*)ev {
    _tabletInProximity = ev.isEnteringProximity;
    if (_tabletInProximity) {
        _tabletDeviceID = static_cast<uint32_t>(ev.pointingDeviceID != 0 ? ev.pointingDeviceID : 1);
        _tabletPointerType = (ev.pointingDeviceType == NSPointingDeviceTypeEraser)
                                 ? prismaui::PointerType::Eraser
                                 : prismaui::PointerType::Pen;
    } else {
        _tabletPointerType = prismaui::PointerType::Pen;
    }
}

- (void)tabletProximity:(NSEvent*)ev {
    [self updateTabletProximityFromEvent:ev];
}

- (prismaui::PointerSample)sampleFromTabletEvent:(NSEvent*)sampleEv forceZeroPressure:(BOOL)zeroPressure {
    prismaui::PointerSample s{};
    s.position = [self localPos:sampleEv];
    if (sampleEv.type == NSEventTypeTabletPoint || sampleEv.subtype == NSEventSubtypeTabletPoint) {
        s.pressure = zeroPressure ? 0.0f : std::clamp(sampleEv.pressure, 0.0f, 1.0f);
        s.tangential_pressure = std::clamp(sampleEv.tangentialPressure, -1.0f, 1.0f);
        // AppKit `tilt` spans [-1, +1] with +Y pointing toward the top of the tablet;
        // invert Y and scale to [-90, +90] degrees to match W3C / WM_POINTER / X11 / Wayland conventions.
        s.tilt_x = std::clamp(static_cast<float>(sampleEv.tilt.x * 90.0), -90.0f, 90.0f);
        s.tilt_y = std::clamp(static_cast<float>(-sampleEv.tilt.y * 90.0), -90.0f, 90.0f);
        s.twist  = std::clamp(sampleEv.rotation, 0.0f, 360.0f);
    } else {
        s.pressure = zeroPressure ? 0.0f : 1.0f;
    }
    s.timestamp_us = static_cast<uint64_t>(sampleEv.timestamp * 1000000.0);
    return s;
}

- (BOOL)tryEmitTabletEvent:(NSEvent*)ev action:(prismaui::PointerAction)action button:(prismaui::MouseButton)btn {
    // AppKit throws NSInternalInconsistencyException if `.subtype` is accessed on standalone
    // NSEventTypeTabletPoint or NSEventTypeTabletProximity events.
    const BOOL isStandaloneTablet = (ev.type == NSEventTypeTabletPoint || ev.type == NSEventTypeTabletProximity);
    NSEventSubtype sub = NSEventSubtypeMouseEvent;
    if (!isStandaloneTablet) {
        sub = ev.subtype;
        if (sub == NSEventSubtypeTabletProximity) {
            [self updateTabletProximityFromEvent:ev];
        } else if (sub == NSEventSubtypeMouseEvent) {
            _tabletInProximity = NO;
        }
    }
    const BOOL isTabletPoint = (ev.type == NSEventTypeTabletPoint) ||
                               (!isStandaloneTablet && sub == NSEventSubtypeTabletPoint);
    if (!isTabletPoint && !_tabletInProximity) return NO;

    const BOOL isUpOrCancel = (action == prismaui::PointerAction::Up ||
                               action == prismaui::PointerAction::Cancel);
    prismaui::PointerEvent pe{};
    pe.pointer_id = _tabletDeviceID != 0 ? _tabletDeviceID : 1u;
    pe.pointer_type = _tabletPointerType;
    pe.action = action;
    pe.is_primary = true;
    pe.button = btn;
    pe.buttons_mask = cocoa_pressed_buttons_mask();
    if (isUpOrCancel) {
        if (btn == prismaui::MouseButton::Left)        pe.buttons_mask &= ~prismaui::pointer_buttons::Left;
        else if (btn == prismaui::MouseButton::Right)  pe.buttons_mask &= ~prismaui::pointer_buttons::Right;
        else if (btn == prismaui::MouseButton::Middle) pe.buttons_mask &= ~prismaui::pointer_buttons::Middle;
    }
    if (isTabletPoint) {
        const NSEventButtonMask bmask = ev.buttonMask;
        if (!isUpOrCancel && (bmask & NSEventButtonMaskPenTip)) {
            pe.buttons_mask |= prismaui::pointer_buttons::Left;
        }
        if (bmask & NSEventButtonMaskPenLowerSide) pe.buttons_mask |= prismaui::pointer_buttons::Barrel;
        if (bmask & NSEventButtonMaskPenUpperSide) pe.buttons_mask |= prismaui::pointer_buttons::Right;
    }
    if (pe.pointer_type == prismaui::PointerType::Eraser) {
        pe.buttons_mask |= prismaui::pointer_buttons::Eraser;
    }

    const BOOL zeroPressure = isUpOrCancel || ((pe.buttons_mask & prismaui::pointer_buttons::Left) == 0);
    pe.sample = [self sampleFromTabletEvent:ev forceZeroPressure:zeroPressure];
    pe.coalesced.push_back(pe.sample);
    pe.mods = cocoa_mods(ev.modifierFlags);
    self.owner->dispatch_pointer(pe);
    return YES;
}

- (void)tabletPoint:(NSEvent*)ev {
    if (!self.owner) return;
    [self tryEmitTabletEvent:ev action:prismaui::PointerAction::Move button:prismaui::MouseButton::Left];
}

- (void)mouseDown:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Down button:prismaui::MouseButton::Left]) {
        self.owner->dispatch_mouse_down([self localPos:ev], prismaui::MouseButton::Left, cocoa_mods(ev.modifierFlags));
    }
}
- (void)rightMouseDown:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Down button:prismaui::MouseButton::Right]) {
        self.owner->dispatch_mouse_down([self localPos:ev], prismaui::MouseButton::Right, cocoa_mods(ev.modifierFlags));
    }
}
- (void)otherMouseDown:(NSEvent*)ev {
    if (!self.owner || ev.buttonNumber != 2) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Down button:prismaui::MouseButton::Middle]) {
        self.owner->dispatch_mouse_down([self localPos:ev], prismaui::MouseButton::Middle, cocoa_mods(ev.modifierFlags));
    }
}

- (void)mouseDragged:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Move button:prismaui::MouseButton::Left]) {
        self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
    }
}
- (void)rightMouseDragged:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Move button:prismaui::MouseButton::Right]) {
        self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
    }
}
- (void)otherMouseDragged:(NSEvent*)ev {
    if (!self.owner || ev.buttonNumber != 2) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Move button:prismaui::MouseButton::Middle]) {
        self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
    }
}
- (void)mouseMoved:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Move button:prismaui::MouseButton::Left]) {
        self.owner->dispatch_mouse_move([self localPos:ev], cocoa_pressed_buttons_mask(), cocoa_mods(ev.modifierFlags));
    }
}

- (void)mouseUp:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Up button:prismaui::MouseButton::Left]) {
        self.owner->dispatch_mouse_up([self localPos:ev], prismaui::MouseButton::Left, cocoa_mods(ev.modifierFlags));
    }
}
- (void)rightMouseUp:(NSEvent*)ev {
    if (!self.owner) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Up button:prismaui::MouseButton::Right]) {
        self.owner->dispatch_mouse_up([self localPos:ev], prismaui::MouseButton::Right, cocoa_mods(ev.modifierFlags));
    }
}
- (void)otherMouseUp:(NSEvent*)ev {
    if (!self.owner || ev.buttonNumber != 2) return;
    if (![self tryEmitTabletEvent:ev action:prismaui::PointerAction::Up button:prismaui::MouseButton::Middle]) {
        self.owner->dispatch_mouse_up([self localPos:ev], prismaui::MouseButton::Middle, cocoa_mods(ev.modifierFlags));
    }
}

- (void)scrollWheel:(NSEvent*)ev {
    if (!self.owner) return;
    float dx = ev.hasPreciseScrollingDeltas ? static_cast<float>(ev.scrollingDeltaX * 0.1)
                                            : static_cast<float>(ev.scrollingDeltaX);
    float dy = ev.hasPreciseScrollingDeltas ? static_cast<float>(ev.scrollingDeltaY * 0.1)
                                            : static_cast<float>(ev.scrollingDeltaY);
    self.owner->dispatch_wheel([self localPos:ev], dx, dy, cocoa_mods(ev.modifierFlags));
}

- (void)keyDown:(NSEvent*)ev {
    if (!self.owner) return;
    const prismaui::Modifiers mods = cocoa_mods(ev.modifierFlags);
    const uint32_t kc = cocoa_key_to_keycode(ev.keyCode, ev.charactersIgnoringModifiers);
    if ([self hasMarkedText] && !mods.ctrl && !mods.super) {
        [self interpretKeyEvents:@[ev]];
        return;
    }
    if (mods.super && kc != 0) {
        // AppKit omits keyUp while Command is held; track so flagsChanged synthesizes keyUp on Cmd release.
        if (std::find(_cmdHeldKeys.begin(), _cmdHeldKeys.end(), kc) == _cmdHeldKeys.end()) {
            _cmdHeldKeys.push_back(kc);
        }
    }
    const bool key_consumed = self.owner->dispatch_key_only(kc, true, mods);
    if (!key_consumed && !mods.ctrl && !mods.super) {
        [self interpretKeyEvents:@[ev]];
    }
}

- (void)flagsChanged:(NSEvent*)ev {
    if (!self.owner) return;
    const NSEventModifierFlags cur = ev.modifierFlags;
    const NSEventModifierFlags prev = self.lastModFlags;
    self.lastModFlags = cur;
    const prismaui::Modifiers mods = cocoa_mods(cur);

    if ((prev & NSEventModifierFlagCommand) != 0 && (cur & NSEventModifierFlagCommand) == 0 && !_cmdHeldKeys.empty()) {
        auto keys = std::move(_cmdHeldKeys);
        _cmdHeldKeys.clear();
        for (uint32_t kc : keys) {
            self.owner->dispatch_key_only(kc, false, mods);
        }
    }

    auto emit_mod = [&](NSEventModifierFlags bit, uint32_t kc) {
        const bool was = (prev & bit) != 0;
        const bool now = (cur & bit) != 0;
        if (was != now) self.owner->dispatch_key_only(kc, now, mods);
    };
    emit_mod(NSEventModifierFlagShift,   prismaui::key::Shift);
    emit_mod(NSEventModifierFlagControl, prismaui::key::Control);
    emit_mod(NSEventModifierFlagOption,  prismaui::key::Alt);
    emit_mod(NSEventModifierFlagCommand, prismaui::key::Super);
}

- (BOOL)hasMarkedText {
    if (!self.owner) return NO;
    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.marked_text_range) {
        auto mr = br.marked_text_range();
        return (mr.has_value() && !mr->empty()) ? YES : NO;
    }
    return (self.fallbackMarkedText != nil && self.fallbackMarkedText.length > 0) ? YES : NO;
}

- (NSRange)markedRange {
    if (!self.owner) return NSMakeRange(NSNotFound, 0);
    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.marked_text_range && br.text_for_range && br.text_byte_length) {
        auto mr = br.marked_text_range();
        if (!mr.has_value() || mr->empty()) return NSMakeRange(NSNotFound, 0);
        const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
        const size_t u16_s = prismaui::utf8_to_utf16_offset(full, mr->min());
        const size_t u16_e = prismaui::utf8_to_utf16_offset(full, mr->max());
        return NSMakeRange(static_cast<NSUInteger>(u16_s),
                           static_cast<NSUInteger>(u16_e >= u16_s ? (u16_e - u16_s) : 0));
    }
    if (self.fallbackMarkedText != nil && self.fallbackMarkedText.length > 0) {
        return NSMakeRange(0, self.fallbackMarkedText.length);
    }
    return NSMakeRange(NSNotFound, 0);
}

- (NSRange)selectedRange {
    if (!self.owner) return NSMakeRange(NSNotFound, 0);
    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.selected_text_range && br.text_for_range && br.text_byte_length) {
        auto sel = br.selected_text_range(false);
        if (!sel.has_value()) return NSMakeRange(NSNotFound, 0);
        const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
        const size_t u16_s = prismaui::utf8_to_utf16_offset(full, sel->range.min());
        const size_t u16_e = prismaui::utf8_to_utf16_offset(full, sel->range.max());
        return NSMakeRange(static_cast<NSUInteger>(u16_s),
                           static_cast<NSUInteger>(u16_e >= u16_s ? (u16_e - u16_s) : 0));
    }
    return NSMakeRange(0, 0);
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange {
    if (!self.owner) return;
    NSString* plain = [string isKindOfClass:[NSAttributedString class]]
                          ? [(NSAttributedString*)string string]
                          : ([string isKindOfClass:[NSString class]] ? (NSString*)string : @"");
    const char* raw_utf8 = plain ? [plain UTF8String] : "";
    const std::string_view utf8_sv(raw_utf8 ? raw_utf8 : "");

    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.replace_and_mark_text_in_range) {
        std::optional<prismaui::TextRange> rep{};
        if (replacementRange.location != NSNotFound && br.text_for_range && br.text_byte_length) {
            const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
            const size_t b0 = prismaui::utf16_to_utf8_offset(full, replacementRange.location);
            const size_t b1 = prismaui::utf16_to_utf8_offset(full, replacementRange.location + replacementRange.length);
            rep = prismaui::TextRange{b0, b1};
        }
        std::optional<prismaui::TextRange> sub_sel{};
        if (selectedRange.location != NSNotFound) {
            const size_t sb0 = prismaui::utf16_to_utf8_offset(utf8_sv, selectedRange.location);
            const size_t sb1 = prismaui::utf16_to_utf8_offset(utf8_sv, selectedRange.location + selectedRange.length);
            sub_sel = prismaui::TextRange{sb0, sb1};
        }
        br.replace_and_mark_text_in_range(rep, utf8_sv, sub_sel);
        return;
    }

    self.fallbackMarkedText = plain;
    prismaui::ImeCompositionEvent ev{};
    ev.preedit_text.assign(utf8_sv);
    if (selectedRange.location != NSNotFound) {
        ev.selection_start = prismaui::utf16_to_utf8_offset(utf8_sv, selectedRange.location);
        ev.selection_end = prismaui::utf16_to_utf8_offset(utf8_sv, selectedRange.location + selectedRange.length);
    }
    self.owner->dispatch_ime_composition(ev);
}

- (void)unmarkText {
    if (!self.owner) return;
    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.unmark_text) {
        br.unmark_text();
        return;
    }
    if (self.fallbackMarkedText != nil) {
        self.fallbackMarkedText = nil;
        prismaui::ImeCompositionEvent ev{};
        self.owner->dispatch_ime_composition(ev);
    }
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
    return @[];
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (!self.owner || range.location == NSNotFound) return nil;
    const auto& br = self.owner->text_input_bridge();
    if (!br.active() || !br.text_for_range || !br.text_byte_length) return nil;

    const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
    const size_t b0 = prismaui::utf16_to_utf8_offset(full, range.location);
    const size_t b1 = prismaui::utf16_to_utf8_offset(full, range.location + range.length);
    prismaui::TextRange adjusted{};
    const std::string slice = br.text_for_range({b0, b1}, &adjusted);
    if (actualRange) {
        const size_t a0 = prismaui::utf8_to_utf16_offset(full, adjusted.min());
        const size_t a1 = prismaui::utf8_to_utf16_offset(full, adjusted.max());
        *actualRange = NSMakeRange(static_cast<NSUInteger>(a0),
                                   static_cast<NSUInteger>(a1 >= a0 ? (a1 - a0) : 0));
    }
    NSString* ns = [NSString stringWithUTF8String:slice.c_str()];
    return ns ? [[NSAttributedString alloc] initWithString:ns] : nil;
}

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    if (!self.owner) return;
    NSString* plain = [string isKindOfClass:[NSAttributedString class]]
                          ? [(NSAttributedString*)string string]
                          : ([string isKindOfClass:[NSString class]] ? (NSString*)string : @"");
    const char* raw_utf8 = plain ? [plain UTF8String] : "";
    const std::string_view utf8_sv(raw_utf8 ? raw_utf8 : "");

    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.replace_text_in_range) {
        std::optional<prismaui::TextRange> rep{};
        if (replacementRange.location != NSNotFound && br.text_for_range && br.text_byte_length) {
            const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
            const size_t b0 = prismaui::utf16_to_utf8_offset(full, replacementRange.location);
            const size_t b1 = prismaui::utf16_to_utf8_offset(full, replacementRange.location + replacementRange.length);
            rep = prismaui::TextRange{b0, b1};
        }
        br.replace_text_in_range(rep, utf8_sv);
        return;
    }

    if (self.fallbackMarkedText != nil && self.fallbackMarkedText.length > 0) {
        self.fallbackMarkedText = nil;
        prismaui::ImeCompositionEvent ev{};
        ev.committed_text.assign(utf8_sv);
        ev.committed = true;
        self.owner->dispatch_ime_composition(ev);
        if (ev.handled) return;
    }
    self.owner->dispatch_text_utf8(utf8_sv);
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    if (!self.owner || !self.window) return NSNotFound;
    const auto& br = self.owner->text_input_bridge();
    if (!br.active() || !br.character_index_for_point || !br.text_for_range || !br.text_byte_length) {
        return NSNotFound;
    }
    NSRect screen_r = NSMakeRect(point.x, point.y, 0.0, 0.0);
    NSRect win_r = [self.window convertRectFromScreen:screen_r];
    NSPoint local_pt = [self convertPoint:win_r.origin fromView:nil];
    auto byte_idx = br.character_index_for_point({static_cast<float>(local_pt.x), static_cast<float>(local_pt.y)});
    if (!byte_idx.has_value()) return NSNotFound;
    const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
    return static_cast<NSUInteger>(prismaui::utf8_to_utf16_offset(full, *byte_idx));
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (!self.owner || !self.window) return NSZeroRect;
    prismaui::Rect dip_r = self.owner->text_input_rect();
    const auto& br = self.owner->text_input_bridge();
    if (br.active() && br.bounds_for_range && br.text_for_range && br.text_byte_length &&
        range.location != NSNotFound) {
        const std::string full = br.text_for_range({0, br.text_byte_length()}, nullptr);
        const size_t b0 = prismaui::utf16_to_utf8_offset(full, range.location);
        const size_t b1 = prismaui::utf16_to_utf8_offset(full, range.location + range.length);
        if (actualRange) {
            const size_t a0 = prismaui::utf8_to_utf16_offset(full, b0);
            const size_t a1 = prismaui::utf8_to_utf16_offset(full, b1);
            *actualRange = NSMakeRange(static_cast<NSUInteger>(a0),
                                       static_cast<NSUInteger>(a1 >= a0 ? (a1 - a0) : 0));
        }
        if (auto resolved = br.bounds_for_range({b0, b1})) {
            dip_r = *resolved;
        }
    } else if (actualRange) {
        *actualRange = range;
    }
    NSRect view_rect = NSMakeRect(dip_r.x, dip_r.y, std::max(1.0f, dip_r.w), std::max(1.0f, dip_r.h));
    NSRect win_rect = [self convertRect:view_rect toView:nil];
    return [self.window convertRectToScreen:win_rect];
}

- (void)doCommandBySelector:(SEL)selector {
    (void)selector;
}

- (void)keyUp:(NSEvent*)ev {
    if (!self.owner) return;
    uint32_t kc = cocoa_key_to_keycode(ev.keyCode, ev.charactersIgnoringModifiers);
    self.owner->dispatch_key(kc, false, cocoa_mods(ev.modifierFlags), {});
}

- (NSDragOperation)draggingSession:(NSDraggingSession*)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    (void)session;
    (void)context;
    return self.allowExternalMove ? (NSDragOperationCopy | NSDragOperationMove) : NSDragOperationCopy;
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

namespace prismaui {

struct CocoaWindow::ObjcState {
    NSWindow* window = nil;
    PrismaNSView* view = nil;
    PrismaWindowDelegate* delegate = nil;
    PrismaMenuTarget* menu_target = nil;
    std::function<void(std::string_view)> menu_action_cb;
    NSTimer* anim_timer = nil;
};

CocoaWindow::CocoaWindow() : objc_(std::make_unique<ObjcState>()) {}

CocoaWindow::~CocoaWindow() {
    close();
}

void CocoaWindow::configure_window_style(WindowDecorations decorations, WindowKind kind, bool always_on_top) {
    decorations_ = decorations;
    kind_ = kind;
    always_on_top_ = always_on_top;
}

void CocoaWindow::configure_window_placement(std::optional<Vec2> initial_pos_px, void* owner_native_handle) {
    initial_pos_px_ = initial_pos_px;
    owner_native_handle_ = owner_native_handle;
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
        static std::atomic<bool> s_app_finished_launching{false};
        if (!s_app_finished_launching.exchange(true)) {
            [app finishLaunching];
        }

        NSRect frame = NSMakeRect(0, 0, std::max(1, dip_w), std::max(1, dip_h));
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        if (kind_ == WindowKind::PopUp) {
            style = NSWindowStyleMaskBorderless;
        } else if (decorations_ == WindowDecorations::ClientSide) {
            style |= NSWindowStyleMaskFullSizeContentView;
        }
        objc_->window = [[PrismaNSWindow alloc] initWithContentRect:frame
                                                          styleMask:style
                                                            backing:NSBackingStoreBuffered
                                                              defer:NO];
        if (!objc_->window) return false;
        // Under ARC, default `releasedWhenClosed = YES` causes a double-release crash on close.
        objc_->window.releasedWhenClosed = NO;

        objc_->window.title = ns_string_from_utf8(title);
        if (decorations_ == WindowDecorations::ClientSide && kind_ != WindowKind::PopUp) {
            objc_->window.titlebarAppearsTransparent = YES;
            objc_->window.titleVisibility = NSWindowTitleHidden;
        }
        if (always_on_top_ || kind_ == WindowKind::FloatingUtility) {
            objc_->window.level = NSFloatingWindowLevel;
        }
        if (initial_pos_px_.has_value()) {
            NSScreen* primary = [NSScreen screens].firstObject ? [NSScreen screens].firstObject : [NSScreen mainScreen];
            CGFloat pscale = (primary && primary.backingScaleFactor > 0.0) ? primary.backingScaleFactor : 1.0;
            CGFloat primary_h = primary ? primary.frame.size.height : 1080.0;
            CGFloat pt_x = static_cast<CGFloat>(initial_pos_px_->x) / pscale;
            CGFloat pt_y = primary_h - (static_cast<CGFloat>(initial_pos_px_->y) / pscale);
            [objc_->window setFrameTopLeftPoint:NSMakePoint(pt_x, pt_y)];
        } else {
            [objc_->window center];
        }
        if (owner_native_handle_) {
            NSWindow* owner_win = (__bridge NSWindow*)owner_native_handle_;
            if ([owner_win isKindOfClass:[NSWindow class]]) {
                [owner_win addChildWindow:objc_->window ordered:NSWindowAbove];
            }
        }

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
        if (objc_->menu_target) {
            objc_->menu_target.callback = nullptr;
            objc_->menu_target = nil;
        }
        if (cursor_hidden_) {
            [NSCursor unhide];
            cursor_hidden_ = false;
        }
    }
}

void CocoaWindow::set_title(std::string_view title) {
    @autoreleasepool {
        if (objc_->window) {
            NSString* s = [[NSString alloc] initWithBytes:title.data()
                                                   length:title.size()
                                                 encoding:NSUTF8StringEncoding];
            if (s) objc_->window.title = s;
        }
    }
}

void CocoaWindow::set_min_size(int min_dip_w, int min_dip_h) {
    @autoreleasepool {
        if (objc_->window) {
            objc_->window.contentMinSize = NSMakeSize(std::max(1, min_dip_w), std::max(1, min_dip_h));
        }
    }
}

void CocoaWindow::set_max_size(int max_dip_w, int max_dip_h) {
    @autoreleasepool {
        if (objc_->window) {
            CGFloat mw = max_dip_w > 0 ? static_cast<CGFloat>(max_dip_w) : FLT_MAX;
            CGFloat mh = max_dip_h > 0 ? static_cast<CGFloat>(max_dip_h) : FLT_MAX;
            objc_->window.contentMaxSize = NSMakeSize(mw, mh);
        }
    }
}

bool CocoaWindow::is_maximized() const {
    @autoreleasepool {
        return objc_->window ? (objc_->window.isZoomed == YES) : false;
    }
}

void CocoaWindow::set_window_icon_rgba8(int width, int height, const uint8_t* rgba8) {
    if (is_child_ || !rgba8 || width <= 0 || height <= 0) return;
    @autoreleasepool {
        NSBitmapImageRep* rep = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:nullptr
                          pixelsWide:width
                          pixelsHigh:height
                       bitsPerSample:8
                     samplesPerPixel:4
                            hasAlpha:YES
                            isPlanar:NO
                      colorSpaceName:NSDeviceRGBColorSpace
                        bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                         bytesPerRow:static_cast<NSInteger>(width) * 4
                        bitsPerPixel:32];
        if (rep && rep.bitmapData) {
            std::memcpy(rep.bitmapData, rgba8, static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
            NSImage* img = [[NSImage alloc] initWithSize:NSMakeSize(width, height)];
            [img addRepresentation:rep];
            [NSApp setApplicationIconImage:img];
        }
    }
}

void CocoaWindow::minimize() {
    @autoreleasepool {
        if (objc_->window) [objc_->window miniaturize:nil];
    }
}

void CocoaWindow::toggle_maximize() {
    @autoreleasepool {
        if (objc_->window) [objc_->window zoom:nil];
    }
}

void CocoaWindow::start_system_move() {
    @autoreleasepool {
        if (objc_->window && [NSApp currentEvent]) {
            [objc_->window performWindowDragWithEvent:[NSApp currentEvent]];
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

void CocoaWindow::set_capture(bool) {}

void CocoaWindow::invalidate() {
    @autoreleasepool {
        if (objc_->view) [objc_->view setNeedsDisplay:YES];
    }
}

void CocoaWindow::set_animation_timer(bool active) {
    anim_timer_ = active;
    @autoreleasepool {
        if (active && !objc_->anim_timer && is_child_) {
            __weak PrismaNSView* weak_view = objc_->view;
            objc_->anim_timer = [NSTimer timerWithTimeInterval:(1.0 / 120.0)
                                                       repeats:YES
                                                         block:^(NSTimer*) {
                PrismaNSView* v = weak_view;
                if (v) [v setNeedsDisplay:YES];
            }];
            [[NSRunLoop currentRunLoop] addTimer:objc_->anim_timer forMode:NSRunLoopCommonModes];
        } else if (!active && objc_->anim_timer) {
            [objc_->anim_timer invalidate];
            objc_->anim_timer = nil;
        }
    }
}

void CocoaWindow::present_cgimage_bgra8(const uint32_t* pixels, int w, int h) {
    if (!objc_->view || !pixels || w <= 0 || h <= 0) return;
    @autoreleasepool {
        const size_t byte_count = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
        CFDataRef copied = CFDataCreate(kCFAllocatorDefault,
                                        reinterpret_cast<const UInt8*>(pixels),
                                        static_cast<CFIndex>(byte_count));
        if (!copied) return;
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef prov = CGDataProviderCreateWithCFData(copied);
        CFRelease(copied);
        CGBitmapInfo info = static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little) | static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipFirst);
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

std::optional<ClipboardImage> CocoaWindow::clipboard_image_rgba8() const {
    @autoreleasepool {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        NSData* data = [pb dataForType:NSPasteboardTypePNG];
        if (!data) data = [pb dataForType:NSPasteboardTypeTIFF];
        if (!data) return std::nullopt;

        NSImage* ns_img = [[NSImage alloc] initWithData:data];
        CGImageRef cg = [ns_img CGImageForProposedRect:nullptr context:nil hints:nil];
        if (!cg) return std::nullopt;

        const int w = static_cast<int>(CGImageGetWidth(cg));
        const int h = static_cast<int>(CGImageGetHeight(cg));
        if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return std::nullopt;

        ClipboardImage out{};
        out.width = w;
        out.height = h;
        out.rgba8.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);

        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(
            out.rgba8.data(), static_cast<size_t>(w), static_cast<size_t>(h),
            8, static_cast<size_t>(w) * 4u, cs,
            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Big));
        CGColorSpaceRelease(cs);
        if (!ctx) return std::nullopt;

        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cg);
        CGContextRelease(ctx);

        // Unpremultiply RGB back to straight RGBA8 so consumers get exact colors
        for (size_t i = 0; i < out.rgba8.size(); i += 4) {
            uint8_t a = out.rgba8[i + 3];
            if (a > 0 && a < 255) {
                out.rgba8[i + 0] = static_cast<uint8_t>(std::min<int>(255, (out.rgba8[i + 0] * 255) / a));
                out.rgba8[i + 1] = static_cast<uint8_t>(std::min<int>(255, (out.rgba8[i + 1] * 255) / a));
                out.rgba8[i + 2] = static_cast<uint8_t>(std::min<int>(255, (out.rgba8[i + 2] * 255) / a));
            }
        }
        return out;
    }
}

bool CocoaWindow::set_clipboard_image_rgba8(int width, int height, const uint8_t* rgba8) const {
    if (!rgba8 || width <= 0 || height <= 0) return false;
    @autoreleasepool {
        NSBitmapImageRep* rep = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:nullptr
                          pixelsWide:width
                          pixelsHigh:height
                       bitsPerSample:8
                     samplesPerPixel:4
                            hasAlpha:YES
                            isPlanar:NO
                      colorSpaceName:NSDeviceRGBColorSpace
                        bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                         bytesPerRow:static_cast<NSInteger>(width) * 4
                        bitsPerPixel:32];
        if (!rep || !rep.bitmapData) return false;
        std::memcpy(rep.bitmapData, rgba8, static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
        NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        if (!png) return false;
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        return [pb setData:png forType:NSPasteboardTypePNG] == YES;
    }
}

std::optional<std::string> CocoaWindow::open_file_dialog(const FileDialogOptions& opts) const {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = NO;
        if (!opts.title.empty()) panel.title = ns_string_from_utf8(opts.title);
        if ([panel runModal] == NSModalResponseOK && panel.URL && panel.URL.path.UTF8String) {
            return std::string(panel.URL.path.UTF8String);
        }
        return std::nullopt;
    }
}

std::vector<std::string> CocoaWindow::open_files_dialog(const FileDialogOptions& opts) const {
    std::vector<std::string> results;
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = YES;
        if (!opts.title.empty()) panel.title = ns_string_from_utf8(opts.title);
        if ([panel runModal] == NSModalResponseOK) {
            for (NSURL* url in panel.URLs) {
                if (url.path && url.path.UTF8String) results.emplace_back(url.path.UTF8String);
            }
        }
    }
    return results;
}

std::optional<std::string> CocoaWindow::open_folder_dialog(const FileDialogOptions& opts) const {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = NO;
        panel.canChooseDirectories = YES;
        panel.allowsMultipleSelection = NO;
        if (!opts.title.empty()) panel.title = ns_string_from_utf8(opts.title);
        if ([panel runModal] == NSModalResponseOK && panel.URL && panel.URL.path.UTF8String) {
            return std::string(panel.URL.path.UTF8String);
        }
        return std::nullopt;
    }
}

std::optional<std::string> CocoaWindow::save_file_dialog(const FileDialogOptions& opts) const {
    @autoreleasepool {
        NSSavePanel* panel = [NSSavePanel savePanel];
        if (!opts.title.empty()) panel.title = ns_string_from_utf8(opts.title);
        if (!opts.default_name.empty()) {
            panel.nameFieldStringValue = ns_string_from_utf8(opts.default_name);
        }
        if ([panel runModal] == NSModalResponseOK && panel.URL && panel.URL.path.UTF8String) {
            return std::string(panel.URL.path.UTF8String);
        }
        return std::nullopt;
    }
}

ExternalDragResult CocoaWindow::start_external_file_drag(const FileDragOptions& drag) {
    NSWindow* host_win = objc_->window ? objc_->window : (objc_->view ? objc_->view.window : nil);
    if (!objc_->view || !host_win || !drag.valid()) return ExternalDragResult::Cancelled;
    @autoreleasepool {
        NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
        const CGFloat ix = has_last_mouse_ ? static_cast<CGFloat>(last_mouse_.x) : 16.0;
        const CGFloat iy = has_last_mouse_ ? static_cast<CGFloat>(last_mouse_.y) : 16.0;
        NSUInteger idx = 0;
        for (const auto& p : drag.paths) {
            if (p.empty()) continue;
            NSString* ns_path = [[NSString alloc] initWithBytes:p.data()
                                                         length:p.size()
                                                       encoding:NSUTF8StringEncoding];
            if (!ns_path) continue;
            NSURL* file_url = [NSURL fileURLWithPath:ns_path];
            if (!file_url) continue;
            NSDraggingItem* item = [[NSDraggingItem alloc] initWithPasteboardWriter:file_url];
            NSImage* icon = [[NSWorkspace sharedWorkspace] iconForFile:ns_path];
            if (!icon) {
                icon = [[NSImage alloc] initWithSize:NSMakeSize(32.0, 32.0)];
            }
            NSRect frame = NSMakeRect(ix + static_cast<CGFloat>(idx * 6), iy + static_cast<CGFloat>(idx * 6), 32.0, 32.0);
            [item setDraggingFrame:frame contents:icon];
            [items addObject:item];
            ++idx;
        }
        if (items.count == 0) return ExternalDragResult::Cancelled;

        NSEvent* cur = [NSApp currentEvent];
        const bool valid_mouse_ev = cur != nil &&
            (cur.type == NSEventTypeLeftMouseDown ||
             cur.type == NSEventTypeLeftMouseDragged ||
             cur.type == NSEventTypeRightMouseDown ||
             cur.type == NSEventTypeRightMouseDragged);
        if (!valid_mouse_ev || !host_win.isVisible) {
            return ExternalDragResult::Cancelled;
        }

        objc_->view.allowExternalMove = drag.allow_move ? YES : NO;
        [objc_->view beginDraggingSessionWithItems:items event:cur source:objc_->view];
        return drag.allow_move ? ExternalDragResult::Moved : ExternalDragResult::Copied;
    }
}

void CocoaWindow::wake_event_loop() const {
    if (is_child_) {
        __weak PrismaNSView* weak_view = objc_->view;
        dispatch_async(dispatch_get_main_queue(), ^{
            PrismaNSView* v = weak_view;
            if (v && v.owner) {
                v.owner->notify_wake();
            }
        });
        return;
    }
    @autoreleasepool {
        NSEvent* ev = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                         location:NSZeroPoint
                                    modifierFlags:0
                                        timestamp:0
                                     windowNumber:0
                                          context:nil
                                          subtype:kPrismaWakeSubtype
                                            data1:kPrismaWakeMagic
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
            if (ev.type == NSEventTypeApplicationDefined &&
                ev.subtype == kPrismaWakeSubtype &&
                ev.data1 == kPrismaWakeMagic) {
                if (cbs_.on_wake) cbs_.on_wake();
            } else {
                [NSApp sendEvent:ev];
            }
        }
        [NSApp updateWindows];
    }
}

void CocoaWindow::set_system_menus(const std::vector<MenuSpec>& menus,
                                   std::function<void(std::string_view action_name)> on_action) {
    if (is_child_) return; // Never overwrite host DAW menu bar when embedded as VST3/AU!
    @autoreleasepool {
        objc_->menu_action_cb = std::move(on_action);
        if (!objc_->menu_target) {
            objc_->menu_target = [[PrismaMenuTarget alloc] init];
        }
        objc_->menu_target.callback = &objc_->menu_action_cb;

        auto parse_shortcut = [](const std::string& sc, NSEventModifierFlags& out_mods) -> NSString* {
            out_mods = 0;
            if (sc.empty()) return @"";
            std::string lower;
            for (char c : sc) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            size_t pos = 0;
            std::string key_tok;
            while (pos < lower.size()) {
                size_t dash = lower.find('-', pos);
                std::string tok = lower.substr(pos, dash == std::string::npos ? std::string::npos : dash - pos);
                if (tok == "secondary" || tok == "cmd" || tok == "super") out_mods |= NSEventModifierFlagCommand;
                else if (tok == "ctrl")  out_mods |= NSEventModifierFlagControl;
                else if (tok == "shift") out_mods |= NSEventModifierFlagShift;
                else if (tok == "alt" || tok == "opt") out_mods |= NSEventModifierFlagOption;
                else key_tok = tok;
                if (dash == std::string::npos) break;
                pos = dash + 1;
            }
            return key_tok.empty() ? @"" : [NSString stringWithUTF8String:key_tok.c_str()];
        };

        std::function<void(NSMenu*, const std::vector<MenuItemSpec>&)> populate;
        populate = [&](NSMenu* target_menu, const std::vector<MenuItemSpec>& items) {
            for (const auto& it : items) {
                if (it.kind == MenuItemSpec::Kind::Separator) {
                    [target_menu addItem:[NSMenuItem separatorItem]];
                } else if (it.kind == MenuItemSpec::Kind::Submenu) {
                    NSString* title = [NSString stringWithUTF8String:it.label.c_str()];
                    NSMenuItem* parent_item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
                    parent_item.enabled = it.enabled ? YES : NO;
                    NSMenu* sub = [[NSMenu alloc] initWithTitle:title];
                    sub.autoenablesItems = NO;
                    populate(sub, it.submenu);
                    parent_item.submenu = sub;
                    [target_menu addItem:parent_item];
                } else {
                    NSEventModifierFlags mods = 0;
                    NSString* key_eq = parse_shortcut(it.shortcut, mods);
                    NSString* title = [NSString stringWithUTF8String:it.label.c_str()];
                    NSMenuItem* mi = [[NSMenuItem alloc] initWithTitle:title
                                                                action:@selector(onMenuItem:)
                                                         keyEquivalent:key_eq];
                    mi.keyEquivalentModifierMask = mods;
                    mi.target = objc_->menu_target;
                    mi.representedObject = [NSString stringWithUTF8String:it.action_name.c_str()];
                    mi.enabled = it.enabled ? YES : NO;
                    [target_menu addItem:mi];
                }
            }
        };

        NSMenu* main_bar = [[NSMenu alloc] initWithTitle:@""];
        for (const auto& menu : menus) {
            NSString* mtitle = [NSString stringWithUTF8String:menu.title.c_str()];
            NSMenuItem* top_item = [[NSMenuItem alloc] initWithTitle:mtitle action:nil keyEquivalent:@""];
            NSMenu* sub = [[NSMenu alloc] initWithTitle:mtitle];
            sub.autoenablesItems = NO;
            populate(sub, menu.items);
            top_item.submenu = sub;
            [main_bar addItem:top_item];
        }
        [NSApp setMainMenu:main_bar];
    }
}

void CocoaWindow::wait_events() {
    wait_events_timeout(anim_timer_ ? 8 : -1);
}

void CocoaWindow::wait_events_timeout(int timeout_ms) {
    @autoreleasepool {
        NSDate* until = (timeout_ms < 0)
                            ? [NSDate distantFuture]
                            : [NSDate dateWithTimeIntervalSinceNow:static_cast<double>(timeout_ms) / 1000.0];
        NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                         untilDate:until
                                            inMode:NSDefaultRunLoopMode
                                           dequeue:YES];
        if (ev) {
            if (ev.type == NSEventTypeApplicationDefined &&
                ev.subtype == kPrismaWakeSubtype &&
                ev.data1 == kPrismaWakeMagic) {
                if (cbs_.on_wake) cbs_.on_wake();
            } else {
                [NSApp sendEvent:ev];
            }
        }
        [NSApp updateWindows];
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

void CocoaWindow::notify_wake() {
    if (cbs_.on_wake) cbs_.on_wake();
}

void CocoaWindow::reapply_cursor() {
    const CursorKind cur = cursor_;
    cursor_ = (cur == CursorKind::Default) ? CursorKind::Hand : CursorKind::Default;
    set_cursor(cur);
}

bool CocoaWindow::notify_close_requested() {
    if (cbs_.on_close_requested) return cbs_.on_close_requested();
    return true;
}

void CocoaWindow::notify_window_focus(bool active) {
    if (cbs_.on_window_focus) cbs_.on_window_focus(active);
}

void CocoaWindow::notify_close() {
    open_ = false;
    if (cbs_.on_close) cbs_.on_close();
}

void CocoaWindow::dispatch_mouse_down(Vec2 pos, MouseButton btn, Modifiers mods) {
    last_mouse_ = pos;
    has_last_mouse_ = true;
    if (cbs_.on_mouse_down) {
        MouseDownEvent ev{};
        ev.position = pos;
        ev.button = btn;
        ev.mods = mods;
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
        MouseUpEvent ev{};
        ev.position = pos;
        ev.button = btn;
        ev.mods = mods;
        cbs_.on_mouse_up(ev);
    }
}

void CocoaWindow::dispatch_wheel(Vec2 pos, float delta_x, float delta_y, Modifiers mods) {
    if (cbs_.on_mouse_wheel) {
        MouseWheelEvent ev{};
        ev.position = pos;
        ev.delta_x = delta_x;
        ev.delta_y = delta_y;
        ev.mods = mods;
        cbs_.on_mouse_wheel(ev);
    }
}

void CocoaWindow::dispatch_pointer(PointerEvent& ev) {
    last_mouse_ = ev.sample.position;
    has_last_mouse_ = true;
    if (cbs_.on_pointer) cbs_.on_pointer(ev);
}

bool CocoaWindow::dispatch_key_only(uint32_t key_code, bool pressed, Modifiers mods) {
    if (key_code != 0 && cbs_.on_key) {
        KeyEvent ev{key_code, pressed, mods, false};
        cbs_.on_key(ev);
        return ev.handled;
    }
    return false;
}

void CocoaWindow::dispatch_text_utf8(std::string_view text) {
    if (!cbs_.on_text_input || text.empty()) return;
    size_t i = 0;
    const auto* b = reinterpret_cast<const uint8_t*>(text.data());
    while (i < text.size()) {
        uint32_t cp = b[i];
        size_t step = 1;
        if ((cp & 0xE0u) == 0xC0u && i + 1 < text.size() && (b[i + 1] & 0xC0u) == 0x80u) {
            cp = ((b[i] & 0x1Fu) << 6) | (b[i + 1] & 0x3Fu);
            step = 2;
        } else if ((cp & 0xF0u) == 0xE0u && i + 2 < text.size() && (b[i + 1] & 0xC0u) == 0x80u && (b[i + 2] & 0xC0u) == 0x80u) {
            cp = ((b[i] & 0x0Fu) << 12) | ((b[i + 1] & 0x3Fu) << 6) | (b[i + 2] & 0x3Fu);
            step = 3;
        } else if ((cp & 0xF8u) == 0xF0u && i + 3 < text.size() && (b[i + 1] & 0xC0u) == 0x80u && (b[i + 2] & 0xC0u) == 0x80u && (b[i + 3] & 0xC0u) == 0x80u) {
            cp = ((b[i] & 0x07u) << 18) | ((b[i + 1] & 0x3Fu) << 12) | ((b[i + 2] & 0x3Fu) << 6) | (b[i + 3] & 0x3Fu);
            step = 4;
        }
        i += step;
        if (cp >= 0x20u && cp != 0x7Fu) {
            TextInputEvent tev{cp, false};
            cbs_.on_text_input(tev);
        }
    }
}

void CocoaWindow::dispatch_ime_composition(ImeCompositionEvent& ev) {
    if (cbs_.on_ime_composition) {
        cbs_.on_ime_composition(ev);
    }
}

void CocoaWindow::dispatch_key(uint32_t key_code, bool pressed, Modifiers mods, std::string_view text) {
    const bool consumed = dispatch_key_only(key_code, pressed, mods);
    if (!consumed && pressed && !mods.ctrl && !mods.alt && !mods.super && !text.empty()) {
        dispatch_text_utf8(text);
    }
}

void CocoaWindow::dispatch_file_drop(std::vector<std::string> paths) {
    if (cbs_.on_file_drop) cbs_.on_file_drop(std::move(paths));
}

} // namespace prismaui

#endif // __APPLE__
