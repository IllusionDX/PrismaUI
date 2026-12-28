#pragma once

#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)

#include <wayland-client.h>
#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
#include <wayland-cursor.h>
#endif
#ifdef PRISMAUI_HAS_EGL
#include <wayland-egl.h>
#endif
#ifdef PRISMAUI_HAS_WAYLAND_XDG
#include "xdg-shell-client-protocol.h"
#endif

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/platform/platform_window.h"

namespace prismaui {

/// Linux Wayland implementation of `PlatformWindow` (`wl_display` + `xdg_wm_base` + `wl_shm` + `wl_seat`).
/// Zero singletons / zero global state: owns its Wayland display connection, SHM buffer, and wakeup pipe per instance.
class WaylandWindow final : public PlatformWindow {
public:
    WaylandWindow() = default;
    ~WaylandWindow() override;

    bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    bool create_embedded(void* native_parent, int dip_w, int dip_h,
                         PlatformWindowCallbacks cbs) override;
    void set_bounds(int dip_w, int dip_h) override;
    void* create_child_viewport_surface(Rect bounds_dip) override;
    void update_child_viewport_surface(void* child_handle, Rect bounds_dip, bool visible) override;
    void destroy_child_viewport_surface(void* child_handle) override;
    void show() override;
    void close() override;
    void set_title(std::string_view title) override;
    void set_min_size(int min_dip_w, int min_dip_h) override;
    void set_max_size(int max_dip_w, int max_dip_h) override;
    bool is_maximized() const override { return maximized_; }
    void minimize() override;
    void toggle_maximize() override;
    void start_system_move() override;
    void set_cursor(CursorKind kind) override;
    void set_capture(bool capture) override;
    void invalidate() override;
    void set_animation_timer(bool active) override;

    void* native_handle() const override { return surface_; }
    wl_display* wl_display_handle() const { return display_; }
    wl_surface* wl_surface_handle() const { return surface_; }

#ifdef PRISMAUI_HAS_EGL
    wl_egl_window* ensure_egl_window();
#endif

    /// Presents a BGRA8 software framebuffer via `wl_shm` (partial damage supported).
    bool present_shm_bgra8(const uint32_t* pixels, int w, int h,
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
    std::vector<std::string> open_files_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> open_folder_dialog(const FileDialogOptions& opts) const override;
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const override;

    void wake_event_loop() const override;
    void pump_events() override;
    void wait_events() override;
    void wait_events_timeout(int timeout_ms) override;
    void collect_poll_fds(std::vector<int>& out_fds) const override;

    // Protocol listener hooks (public for C listener structs)
    void on_registry_global(wl_registry* reg, uint32_t name, const char* iface, uint32_t version);
    void on_seat_capabilities(uint32_t caps);
    void on_pointer_enter(uint32_t serial, wl_fixed_t sx, wl_fixed_t sy);
    void on_pointer_motion(wl_fixed_t sx, wl_fixed_t sy);
    void on_pointer_button(uint32_t serial, uint32_t button, uint32_t state);
    void on_pointer_axis(uint32_t axis, wl_fixed_t value);
    void on_keyboard_focus(bool active);
    void on_keyboard_key(uint32_t key, uint32_t state);
    void on_keyboard_modifiers(uint32_t mods_depressed);
    void on_surface_scale(int32_t factor);
    void on_xdg_configure(int32_t width, int32_t height);
    void on_xdg_close();

private:
    void release_shm();
    bool ensure_shm_buffer(int w, int h);
    void update_surface_size(int dip_w, int dip_h);
    void apply_wayland_cursor();

    wl_display* display_ = nullptr;
    wl_registry* registry_ = nullptr;
    wl_compositor* compositor_ = nullptr;
    wl_shm* shm_ = nullptr;
    wl_seat* seat_ = nullptr;
    wl_pointer* pointer_ = nullptr;
    wl_keyboard* keyboard_ = nullptr;
    wl_surface* surface_ = nullptr;
    wl_subcompositor* subcompositor_ = nullptr;
    wl_subsurface* subsurface_ = nullptr;
    std::unordered_map<wl_surface*, wl_subsurface*> child_subsurfaces_;

#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
    wl_cursor_theme* cursor_theme_ = nullptr;
    wl_surface* cursor_surface_ = nullptr;
#endif

#ifdef PRISMAUI_HAS_WAYLAND_XDG
    xdg_wm_base* xdg_wm_base_ = nullptr;
    xdg_surface* xdg_surface_ = nullptr;
    xdg_toplevel* xdg_toplevel_ = nullptr;
#endif

#ifdef PRISMAUI_HAS_EGL
    wl_egl_window* egl_window_ = nullptr;
#endif

    // Anonymous SHM buffer for CPU SoftwareBackend presentation
    wl_buffer* shm_buffer_ = nullptr;
    uint32_t* shm_data_ = nullptr;
    size_t shm_size_ = 0;
    int shm_w_ = 0;
    int shm_h_ = 0;

    int wake_pipe_[2] = {-1, -1};
    int dip_w_ = 1280;
    int dip_h_ = 760;
    int phys_w_ = 1280;
    int phys_h_ = 760;
    float dpi_scale_ = 1.0f;
    bool open_ = false;
    bool is_child_ = false;
    bool anim_timer_ = false;
    bool configured_ = false;
    bool maximized_ = false;

    CursorKind cursor_ = CursorKind::Default;
    uint32_t last_pointer_enter_serial_ = 0;
    uint32_t last_button_serial_ = 0;
    uint32_t buttons_mask_ = 0;
    Vec2 last_mouse_{};
    bool has_last_mouse_ = false;
    Modifiers mods_{};
    PlatformWindowCallbacks cbs_{};
};

} // namespace prismaui

#endif // __linux__ && PRISMAUI_HAS_WAYLAND
