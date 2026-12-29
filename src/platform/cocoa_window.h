#pragma once

#if defined(__APPLE__)

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include "prismaui/platform/platform_window.h"

namespace prismaui {

/// Native macOS Cocoa implementation of `PlatformWindow` (`NSWindow` + `NSView`).
/// Supports both standalone desktop windows and embedded plugin views (`create_embedded`
/// attaching directly to a host DAW `NSView*` for VST3/AU with zero singletons).
/// Includes native Retina backing scale, `NSEvent` stylus/tablet pressure/tilt/eraser,
/// drag-and-drop, clipboard, native file panels, and 0%-CPU idle event sleep.
class CocoaWindow final : public PlatformWindow {
public:
    CocoaWindow();
    ~CocoaWindow() override;

    void configure_window_style(WindowDecorations decorations, WindowKind kind, bool always_on_top) override;
    void configure_window_placement(std::optional<Vec2> initial_pos_px, void* owner_native_handle) override;
    bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    bool create_embedded(void* native_parent, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    void set_bounds(int dip_w, int dip_h) override;
    void show() override;
    void close() override;
    void set_title(std::string_view title) override;
    void set_min_size(int min_dip_w, int min_dip_h) override;
    void set_max_size(int max_dip_w, int max_dip_h) override;
    bool is_maximized() const override;
    void set_window_icon_rgba8(int width, int height, const uint8_t* rgba8) override;
    void minimize() override;
    void toggle_maximize() override;
    void start_system_move() override;
    void set_cursor(CursorKind kind) override;
    void set_capture(bool capture) override;
    void set_text_input_rect(Rect cursor_dip) override { ime_cursor_rect_ = cursor_dip; }
    Rect text_input_rect() const noexcept { return ime_cursor_rect_; }
    const PlatformTextInputBridge& text_input_bridge() const noexcept { return cbs_.text_input; }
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
    std::optional<ClipboardImage> clipboard_image_rgba8() const override;
    bool set_clipboard_image_rgba8(int width, int height, const uint8_t* rgba8) const override;
    std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const override;
    std::vector<std::string> open_files_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> open_folder_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const override;
    ExternalDragResult start_external_file_drag(const FileDragOptions& drag) override;
    void set_system_menus(const std::vector<MenuSpec>& menus,
                          std::function<void(std::string_view action_name)> on_action) override;

    void wake_event_loop() const override;
    void pump_events() override;
    void wait_events() override;
    void wait_events_timeout(int timeout_ms) override;

    // Internal hooks invoked by Objective-C++ `PrismaNSView` / window delegate
    void notify_resize(int dip_w, int dip_h, float scale);
    void notify_paint();
    void notify_wake();
    bool notify_close_requested();
    void notify_window_focus(bool active);
    void notify_close();
    void reapply_cursor();
    void dispatch_mouse_down(Vec2 pos, MouseButton btn, Modifiers mods);
    void dispatch_mouse_move(Vec2 pos, uint32_t buttons, Modifiers mods);
    void dispatch_mouse_up(Vec2 pos, MouseButton btn, Modifiers mods);
    void dispatch_wheel(Vec2 pos, float delta_x, float delta_y, Modifiers mods);
    void dispatch_pointer(PointerEvent& ev);
    void dispatch_key(uint32_t key_code, bool pressed, Modifiers mods, std::string_view text);
    bool dispatch_key_only(uint32_t key_code, bool pressed, Modifiers mods);
    void dispatch_text_utf8(std::string_view utf8);
    void dispatch_ime_composition(ImeCompositionEvent& ev);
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
    WindowDecorations decorations_ = WindowDecorations::ServerSide;
    WindowKind kind_ = WindowKind::Normal;
    bool always_on_top_ = false;
    std::optional<Vec2> initial_pos_px_{};
    void* owner_native_handle_ = nullptr;
    CursorKind cursor_ = CursorKind::Default;
    Vec2 last_mouse_{};
    bool has_last_mouse_ = false;
    Rect ime_cursor_rect_{0.0f, 0.0f, 1.5f, 16.0f};
    PlatformWindowCallbacks cbs_{};
};

} // namespace prismaui

#endif // __APPLE__
