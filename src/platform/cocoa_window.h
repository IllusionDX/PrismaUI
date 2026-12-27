#pragma once

#if defined(__APPLE__)

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include "prismaui/platform/platform_window.h"

namespace pui {

/// Native macOS Cocoa implementation of `PlatformWindow` (`NSWindow` + `NSView`).
/// Supports both standalone desktop windows and embedded plugin views (`create_embedded`
/// attaching directly to a host DAW `NSView*` for VST3/AU with zero singletons).
/// Includes native Retina backing scale, `NSEvent` stylus/tablet pressure/tilt/eraser,
/// drag-and-drop, clipboard, native file panels, and 0%-CPU idle event sleep.
class CocoaWindow final : public PlatformWindow {
public:
    CocoaWindow();
    ~CocoaWindow() override;

    bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    bool create_embedded(void* native_parent, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    void set_bounds(int dip_w, int dip_h) override;
    void show() override;
    void close() override;
    void set_cursor(CursorKind kind) override;
    void set_capture(bool capture) override;
    void invalidate() override;
    void set_animation_timer(bool active) override;

    void* native_handle() const override; // returns `NSView*`
    void* metal_layer() const;            // returns `CAMetalLayer*` attached to the NSView

    /// Presents a BGRA8 software framebuffer via `CGImage` onto the view's `CALayer`.
    void present_cgimage_bgra8(const uint32_t* pixels, int w, int h);

    int phys_width() const override { return phys_w_; }
    int phys_height() const override { return phys_h_; }
    float dpi_scale() const override { return dpi_scale_; }
    bool is_open() const override { return open_; }
    bool is_embedded() const override { return is_child_; }

    WindowAppearance appearance() const override;
    std::string clipboard_text() const override;
    void set_clipboard_text(std::string_view text) const override;
    std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const override;

    void wake_event_loop() const override;
    void pump_events() override;
    void wait_events() override;

    // Internal hooks invoked by Objective-C++ `PrismaNSView` / window delegate
    void notify_resize(int dip_w, int dip_h, float scale);
    void notify_paint();
    void notify_close();
    void dispatch_mouse_down(Vec2 pos, MouseButton btn, Modifiers mods);
    void dispatch_mouse_move(Vec2 pos, uint32_t buttons, Modifiers mods);
    void dispatch_mouse_up(Vec2 pos, MouseButton btn, Modifiers mods);
    void dispatch_wheel(Vec2 pos, float delta_y, Modifiers mods);
    void dispatch_pointer(PointerEvent& ev);
    void dispatch_key(uint32_t key_code, bool pressed, Modifiers mods, std::string_view text);
    void dispatch_file_drop(std::vector<std::string> paths);

private:
    struct ObjcState;
    std::unique_ptr<ObjcState> objc_;

    int phys_w_ = 1280;
    int phys_h_ = 760;
    float dpi_scale_ = 1.0f;
    bool open_ = false;
    bool is_child_ = false;
    bool anim_timer_ = false;
    bool cursor_hidden_ = false;
    CursorKind cursor_ = CursorKind::Default;
    Vec2 last_mouse_{};
    bool has_last_mouse_ = false;
    PlatformWindowCallbacks cbs_{};
};

} // namespace pui

#endif // __APPLE__
