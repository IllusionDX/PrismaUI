#pragma once

#ifdef _WIN32

#include <windows.h>
#include <memory>
#include <string>
#include <string_view>
#include "prismaui/platform/platform_window.h"

namespace prismaui {

class Win32Window final : public PlatformWindow {
public:
    Win32Window();
    ~Win32Window() override;

    void configure_window_style(WindowDecorations decorations, WindowKind kind, bool always_on_top) override;
    void configure_window_placement(std::optional<Vec2> initial_pos_px, void* owner_native_handle) override;
    bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    bool create_embedded(void* native_parent, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    void set_bounds(int dip_w, int dip_h) override;
    Rect outer_bounds_px() const override;
    void set_outer_position_px(int screen_x, int screen_y) override;
    void bring_to_front() override;
    void* create_child_viewport_surface(Rect bounds_dip) override;
    void update_child_viewport_surface(void* child_handle, Rect bounds_dip, bool visible) override;
    void destroy_child_viewport_surface(void* child_handle) override;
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
    void set_pointer_lock(bool locked) override;
    void set_tablet_backend(TabletBackendMode mode) override;
    void set_wintab_enabled(bool enabled) override;
    void set_text_input_rect(Rect cursor_dip) override;
    void invalidate() override;
    void set_animation_timer(bool active) override;

    void* native_handle() const override { return hwnd_; }
    int phys_width() const override { return phys_w_; }
    int phys_height() const override { return phys_h_; }
    float dpi_scale() const override { return dpi_scale_; }
    bool is_open() const override { return open_; }
    bool is_embedded() const override { return is_child_; }

    WindowAppearance appearance() const override;
    std::vector<MonitorInfo> monitors() const override;
    std::string clipboard_text() const override;
    void set_clipboard_text(std::string_view text) const override;
    std::optional<ClipboardImage> clipboard_image_rgba8() const override;
    bool set_clipboard_image_rgba8(int width, int height, const uint8_t* rgba8) const override;

    std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const override;
    std::vector<std::string> open_files_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> open_folder_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const override;
    ExternalDragResult start_external_file_drag(const FileDragOptions& drag) override;
    void wake_event_loop() const override;

    void pump_events() override;
    void wait_events() override;
    void wait_events_timeout(int timeout_ms) override;

private:
    struct WinTabState;
    static LRESULT CALLBACK static_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handle_msg(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    bool handle_wm_pointer(HWND hwnd, UINT msg, WPARAM wParam);
    bool drain_wintab_packets(HWND hwnd);
    bool is_wintab_context_active() const noexcept;
    bool should_suppress_win32_mouse(HWND hwnd);
    void apply_cursor();
    void apply_ime_rect();
    void release_held_inputs_on_focus_loss(HWND hwnd);

    HWND hwnd_ = nullptr;
    HICON owned_icon_ = nullptr;
    HCURSOR zoom_in_cursor_ = nullptr;
    HCURSOR zoom_out_cursor_ = nullptr;
    int min_dip_w_ = 0;
    int min_dip_h_ = 0;
    int max_dip_w_ = 0;
    int max_dip_h_ = 0;
    int phys_w_ = 1280;
    int phys_h_ = 760;
    float dpi_scale_ = 1.0f;
    bool open_ = false;
    bool is_child_ = false;
    bool timer_active_ = false;
    bool wintab_enabled_ = false;
    bool wintab_in_proximity_ = false;
    bool tracking_mouse_leave_ = false;
    bool tracking_nc_mouse_leave_ = false;
    bool cursor_hidden_ = false;
    bool releasing_capture_ = false;
    uint32_t held_mouse_buttons_ = 0;
    std::vector<uint32_t> held_keys_;
    uint64_t last_wintab_packet_us_ = 0;
    TabletPacketCoalescer wintab_coalescer_{};
    std::unique_ptr<WinTabState> wintab_;
    CursorKind cursor_ = CursorKind::Default;
    uint16_t pending_high_surrogate_ = 0;
    Vec2 last_mouse_{};
    bool has_last_mouse_ = false;
    Rect ime_cursor_rect_{};
    WindowDecorations decorations_ = WindowDecorations::ServerSide;
    WindowKind kind_ = WindowKind::Normal;
    bool always_on_top_ = false;
    std::optional<Vec2> initial_pos_px_{};
    HWND owner_hwnd_ = nullptr;
    POINT pointer_lock_anchor_screen_{};
    PlatformWindowCallbacks cbs_{};
};

} // namespace prismaui

#endif // _WIN32
