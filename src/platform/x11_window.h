#pragma once

#if defined(__linux__) && defined(PRISMAUI_HAS_X11)

#include <X11/Xlib.h>
#ifdef Status
#undef Status
#endif
#ifdef None
#undef None
#endif
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/platform/platform_window.h"

namespace prismaui {

/// Linux X11 implementation of `PlatformWindow` (standalone top-level + embedded VST3 child Window).
/// Zero singletons / zero global state: owns its X11 Display connection, XIM/XIC context, and wakeup pipe per instance.
class X11Window final : public PlatformWindow {
public:
    X11Window() = default;
    ~X11Window() override;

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
    void set_text_input_rect(Rect cursor_dip) override;
    void invalidate() override;
    void set_animation_timer(bool active) override;

    void* native_handle() const override { return reinterpret_cast<void*>(static_cast<uintptr_t>(window_)); }
    Display* x11_display() const { return display_; }
    ::Window x11_window() const { return window_; }

    int phys_width() const override { return phys_w_; }
    int phys_height() const override { return phys_h_; }
    float dpi_scale() const override { return dpi_scale_; }
    bool is_open() const override { return open_; }
    bool is_embedded() const override { return is_child_; }

    WindowAppearance appearance() const override;
    std::vector<MonitorInfo> monitors() const override;
    std::string clipboard_text() const override;
    void set_clipboard_text(std::string_view text) const override;
    std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const override;
    std::vector<std::string> open_files_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> open_folder_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const override;
    ExternalDragResult start_external_file_drag(const FileDragOptions& drag) override;

    void wake_event_loop() const override;
    void pump_events() override;
    void wait_events() override;
    void wait_events_timeout(int timeout_ms) override;
    void collect_poll_fds(std::vector<int>& out_fds) const override;
    bool has_pending_events() const override;

private:
    bool init_common(int dip_w, int dip_h, ::Window parent, bool embedded,
                     const std::string& title, PlatformWindowCallbacks cbs);
    void detect_dpi();
    void init_xinput2();
    void scan_xi2_devices();
    void handle_xi2_event(const void* cookie_data, int evtype);
    void handle_event(XEvent& ev);
    std::string read_selection_property(::Window win, Atom prop) const;

    struct XiDeviceInfo {
        PointerType type = PointerType::Mouse;
        int pressure_axis = -1;
        double pressure_min = 0.0;
        double pressure_max = 1.0;
        int tangential_axis = -1;
        double tangential_min = -1.0;
        double tangential_max = 1.0;
        int tilt_x_axis = -1;
        double tilt_x_min = -60.0;
        double tilt_x_max = 60.0;
        int tilt_y_axis = -1;
        double tilt_y_min = -60.0;
        double tilt_y_max = 60.0;
        int twist_axis = -1;
        double twist_min = 0.0;
        double twist_max = 360.0;
        float last_pressure = 0.0f;
        float last_tangential = 0.0f;
        float last_tilt_x = 0.0f;
        float last_tilt_y = 0.0f;
        float last_twist = 0.0f;
        bool has_seen_pressure = false;
    };

    Display* display_ = nullptr;
    ::Window window_ = 0;
    XIM xim_ = nullptr;
    XIC xic_ = nullptr;
    Rect ime_cursor_rect_{};
    int xi_opcode_ = -1;
    bool xi2_active_ = false;
    std::unordered_map<int, XiDeviceInfo> xi_devices_;
    Atom wm_delete_ = 0;
    Atom atom_wm_protocols_ = 0;
    Atom atom_clipboard_ = 0;
    Atom atom_utf8_ = 0;
    Atom atom_targets_ = 0;
    Atom atom_clip_prop_ = 0;
    Atom atom_incr_ = 0;

    // XDND v5 atoms & state
    Atom atom_xdnd_aware_ = 0;
    Atom atom_xdnd_enter_ = 0;
    Atom atom_xdnd_position_ = 0;
    Atom atom_xdnd_status_ = 0;
    Atom atom_xdnd_drop_ = 0;
    Atom atom_xdnd_finished_ = 0;
    Atom atom_xdnd_selection_ = 0;
    Atom atom_xdnd_action_copy_ = 0;
    Atom atom_xdnd_action_move_ = 0;
    Atom atom_xdnd_leave_ = 0;
    Atom atom_xdnd_type_list_ = 0;
    Atom atom_uri_list_ = 0;
    Atom atom_xdnd_prop_ = 0;
    std::string owned_xdnd_uri_list_;
    ::Window xdnd_source_ = 0;
    long xdnd_version_ = 5;

    int wake_pipe_[2] = {-1, -1};
    int min_dip_w_ = 0;
    int min_dip_h_ = 0;
    int max_dip_w_ = 0;
    int max_dip_h_ = 0;
    int phys_w_ = 1280;
    int phys_h_ = 760;
    float dpi_scale_ = 1.0f;
    bool open_ = false;
    bool is_child_ = false;
    bool captured_ = false;
    bool anim_timer_ = false;
    CursorKind cursor_ = CursorKind::Default;
    ::Cursor active_xcursor_ = 0;
    ::Cursor hidden_xcursor_ = 0;
    WindowDecorations decorations_ = WindowDecorations::ServerSide;
    WindowKind kind_ = WindowKind::Normal;
    bool always_on_top_ = false;
    std::optional<Vec2> initial_pos_px_{};
    ::Window owner_xid_ = 0;
    int pointer_lock_anchor_x_ = 0;
    int pointer_lock_anchor_y_ = 0;
    bool ignore_next_warp_ = false;
    Vec2 last_mouse_{};
    bool has_last_mouse_ = false;
    mutable std::string owned_clipboard_;
    PlatformWindowCallbacks cbs_{};
};

} // namespace prismaui

#endif // __linux__ && PRISMAUI_HAS_X11
