#pragma once

#ifdef __EMSCRIPTEN__

#include <emscripten.h>
#include <emscripten/html5.h>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include "prismaui/platform/platform_window.h"

namespace prismaui {

/// WebAssembly / Emscripten implementation of `PlatformWindow`.
/// Mounts on an HTML5 `<canvas>` element (`#canvas` by default or a custom CSS selector in `create_embedded`).
/// Zero singletons / zero global state: multiple independent canvases can coexist on the same page.
class WasmWindow final : public PlatformWindow {
public:
    WasmWindow() = default;
    ~WasmWindow() override;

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

    void* native_handle() const override { return const_cast<char*>(canvas_selector_.c_str()); }
    const std::string& canvas_selector() const { return canvas_selector_; }

    /// Presents a BGRA8 software framebuffer to the HTML5 2D canvas (dirty-rect blit).
    void present_canvas2d_bgra8(const uint32_t* pixels, int w, int h,
                                int dx, int dy, int dw, int dh);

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
    bool run_custom_loop(std::function<void()> tick) override;

    // Emscripten HTML5 event hooks (public for C callbacks)
    EM_BOOL on_mouse_cb(int type, const EmscriptenMouseEvent* e);
    EM_BOOL on_wheel_cb(const EmscriptenWheelEvent* e);
    EM_BOOL on_touch_cb(int type, const EmscriptenTouchEvent* e);
    void on_pen_pointer_cb(int action, uint32_t pointer_id, int is_eraser, uint32_t buttons_mask,
                           float x, float y, float pressure, float tangential,
                           float tilt_x, float tilt_y, float twist, double time_ms,
                           int shift, int ctrl, int alt, int meta);
    EM_BOOL on_key_cb(int type, const EmscriptenKeyboardEvent* e);
    EM_BOOL on_resize_cb(const EmscriptenUiEvent* e);
    void on_raf_tick();

private:
    bool init_canvas(const std::string& selector, const std::string& title,
                     int dip_w, int dip_h, bool embedded, PlatformWindowCallbacks cbs);
    void sync_canvas_size();

    std::string canvas_selector_ = "#canvas";
    int dip_w_ = 1280;
    int dip_h_ = 760;
    int phys_w_ = 1280;
    int phys_h_ = 760;
    float dpi_scale_ = 1.0f;
    bool open_ = false;
    bool is_child_ = false;
    bool loop_registered_ = false;
    CursorKind cursor_ = CursorKind::Default;
    Vec2 last_mouse_{};
    bool has_last_mouse_ = false;
    bool pen_active_ = false;
    mutable std::string local_clipboard_;
    std::function<void()> tick_fn_;
    PlatformWindowCallbacks cbs_{};
};

} // namespace prismaui

#endif // __EMSCRIPTEN__
