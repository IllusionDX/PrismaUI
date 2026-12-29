#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/input/events.h"
#include "prismaui/input/tablet.h"
#include "prismaui/input/text_input.h"

namespace prismaui {

enum class WindowDecorations : uint8_t {
    ServerSide = 0, // Standard OS window frame and titlebar
    ClientSide = 1  // Frameless / client-side decorated window with native resize and snap hit-testing
};

enum class WindowKind : uint8_t {
    Normal = 0,
    FloatingUtility = 1, // Floating tool palette or detached inspector window
    PopUp = 2            // Borderless popup or tear-off menu surface
};

struct MonitorInfo {
    std::string name;
    Rect bounds_px{};
    Rect work_area_px{};
    float dpi_scale = 1.0f;
    bool is_primary = false;
};

struct AccessibilityNode {
    uint64_t id = 0;
    uint64_t parent_id = 0;
    Role role = Role::None;
    std::string label;
    Rect bounds{};
    bool focused = false;
    bool tab_stop = false;
    bool focusable = false;
    int32_t tab_index = 0;
    std::vector<AccessibilityNode> children;
};

struct FileFilter {
    std::string label;      // Display label, e.g. "Images"
    std::string extensions; // Semicolon-separated globs, e.g. "*.png;*.jpg;*.psd"
};

struct FileDialogOptions {
    std::string title;
    std::string default_name;
    std::vector<FileFilter> filters;
};

struct ClipboardImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba8;

    bool valid() const noexcept {
        return width > 0 && height > 0 &&
               rgba8.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    }
};

struct MenuItemSpec {
    enum class Kind : uint8_t {
        Action = 0,
        Separator = 1,
        Submenu = 2
    };

    Kind kind = Kind::Action;
    std::string label;
    std::string action_name;
    std::string shortcut; // e.g. "secondary-s", "secondary-shift-z"
    bool enabled = true;
    std::vector<MenuItemSpec> submenu;

    static MenuItemSpec action(std::string label, std::string action_name,
                               std::string shortcut = {}, bool enabled = true) {
        MenuItemSpec m{};
        m.kind = Kind::Action;
        m.label = std::move(label);
        m.action_name = std::move(action_name);
        m.shortcut = std::move(shortcut);
        m.enabled = enabled;
        return m;
    }

    static MenuItemSpec separator() {
        MenuItemSpec m{};
        m.kind = Kind::Separator;
        return m;
    }

    static MenuItemSpec sub(std::string label, std::vector<MenuItemSpec> items, bool enabled = true) {
        MenuItemSpec m{};
        m.kind = Kind::Submenu;
        m.label = std::move(label);
        m.enabled = enabled;
        m.submenu = std::move(items);
        return m;
    }
};

struct MenuSpec {
    std::string title;
    std::vector<MenuItemSpec> items;
};

// Platform-side bridge connecting OS text services (macOS `NSTextInputClient`, Win32 IMM32/TSF,
// Linux XIM/Wayland) to the active focused `TextInputHandler` without coupling platform code to `Window`.
struct PlatformTextInputBridge {
    std::function<bool()> has_active_handler;
    std::function<bool()> accepts_text_input;
    std::function<size_t()> text_byte_length;
    std::function<std::string(TextRange, TextRange*)> text_for_range;
    std::function<std::optional<TextSelection>(bool)> selected_text_range;
    std::function<void(TextSelection)> set_selected_text_range;
    std::function<std::optional<TextRange>()> marked_text_range;
    std::function<void(std::optional<TextRange>, std::string_view)> replace_text_in_range;
    std::function<void(std::optional<TextRange>, std::string_view, std::optional<TextRange>)> replace_and_mark_text_in_range;
    std::function<void()> unmark_text;
    std::function<std::optional<Rect>(TextRange)> bounds_for_range;
    std::function<std::optional<size_t>(Vec2)> character_index_for_point;

    bool active() const { return has_active_handler && has_active_handler(); }
};

struct PlatformWindowCallbacks {
    std::function<void(int phys_w, int phys_h, float dpi_scale)> on_resize;
    std::function<void()> on_paint;
    std::function<void(MouseDownEvent&)> on_mouse_down;
    std::function<void(MouseMoveEvent&)> on_mouse_move;
    std::function<void(MouseUpEvent&)> on_mouse_up;
    std::function<void(MouseWheelEvent&)> on_mouse_wheel;
    std::function<void(PointerEvent&)> on_pointer;
    std::function<void(KeyEvent&)> on_key;
    std::function<void(TextInputEvent&)> on_text_input;
    std::function<void(ImeCompositionEvent&)> on_ime_composition;
    std::function<void(std::vector<std::string>)> on_file_drop;
    std::function<WindowControlArea(Vec2 dip_pos)> on_window_control_test;
    std::function<void(bool active)> on_window_focus;
    std::function<bool()> on_close_requested; // Return false to veto OS window close (e.g. unsaved prompt)
    std::function<void()> on_wake;
    std::function<void()> on_close;
    PlatformTextInputBridge text_input;
};

// Cross-platform window and OS integration interface (Win32, Cocoa, Wayland/X11, WebAssembly).
class PlatformWindow {
public:
    virtual ~PlatformWindow() = default;

    virtual void configure_window_style(WindowDecorations /*decorations*/,
                                        WindowKind /*kind*/,
                                        bool /*always_on_top*/) {}

    // Configures optional initial screen-space coordinates and transient owner handle (`HWND` / X11 `Window`)
    // prior to `create_toplevel()` so floating tool palettes stay stacked above their owner window.
    virtual void configure_window_placement(std::optional<Vec2> /*initial_pos_px*/,
                                            void* /*owner_native_handle*/) {}

    virtual bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) = 0;
    virtual bool create_embedded(void* native_parent, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) = 0;
    virtual void set_bounds(int dip_w, int dip_h) = 0;
    virtual Rect outer_bounds_px() const {
        return {0.0f, 0.0f, static_cast<float>(phys_width()), static_cast<float>(phys_height())};
    }
    virtual void set_outer_position_px(int /*screen_x*/, int /*screen_y*/) {}
    virtual void bring_to_front() {}

    virtual void show() = 0;
    virtual void close() = 0;
    virtual void set_title(std::string_view /*title*/) {}
    virtual void set_min_size(int /*min_dip_w*/, int /*min_dip_h*/) {}
    virtual void set_max_size(int /*max_dip_w*/, int /*max_dip_h*/) {}
    virtual bool is_maximized() const { return false; }
    virtual void set_window_icon_rgba8(int /*width*/, int /*height*/, const uint8_t* /*rgba8*/) {}
    virtual void minimize() {}
    virtual void toggle_maximize() {}
    virtual void start_system_move() {}

    // Optional child surface hooks for external swapchain hosts (`NativeViewportElement`).
    virtual void* create_child_viewport_surface(Rect /*bounds_dip*/) { return nullptr; }
    virtual void update_child_viewport_surface(void* /*child_handle*/, Rect /*bounds_dip*/, bool /*visible*/) {}
    virtual void destroy_child_viewport_surface(void* /*child_handle*/) {}

    virtual void set_cursor(CursorKind kind) = 0;
    virtual void set_capture(bool capture) = 0;
    virtual void set_pointer_lock(bool locked) { pointer_locked_ = locked; }
    virtual bool is_pointer_locked() const { return pointer_locked_; }
    virtual void set_tablet_backend(TabletBackendMode mode) {
        tablet_backend_ = mode;
        set_wintab_enabled(mode != TabletBackendMode::WindowsInk);
    }
    virtual TabletBackendMode tablet_backend() const { return tablet_backend_; }
    virtual void set_wintab_enabled(bool enabled) {
        tablet_backend_ = enabled ? TabletBackendMode::WinTab : TabletBackendMode::WindowsInk;
    }
    virtual void set_text_input_rect(Rect /*cursor_dip*/) {}
    virtual void invalidate() = 0;
    virtual void set_animation_timer(bool active) = 0;

    virtual void* native_handle() const = 0;
    virtual int phys_width() const = 0;
    virtual int phys_height() const = 0;
    virtual float dpi_scale() const = 0;
    virtual bool is_open() const = 0;
    virtual bool is_embedded() const = 0;

    virtual WindowAppearance appearance() const = 0;
    virtual std::vector<MonitorInfo> monitors() const {
        MonitorInfo m{};
        m.name = "Primary";
        m.bounds_px = {0.0f, 0.0f, static_cast<float>(phys_width()), static_cast<float>(phys_height())};
        m.work_area_px = m.bounds_px;
        m.dpi_scale = dpi_scale();
        m.is_primary = true;
        return {m};
    }

    virtual std::string clipboard_text() const = 0;
    virtual void set_clipboard_text(std::string_view text) const = 0;
    virtual std::optional<ClipboardImage> clipboard_image_rgba8() const { return std::nullopt; }
    virtual bool set_clipboard_image_rgba8(int /*width*/, int /*height*/, const uint8_t* /*rgba8*/) const { return false; }

    virtual std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const = 0;
    virtual std::vector<std::string> open_files_dialog(const FileDialogOptions& opts) const {
        if (auto single = open_file_dialog(opts)) return {*single};
        return {};
    }
    virtual std::optional<std::string> open_folder_dialog(const FileDialogOptions& /*opts*/) const {
        return std::nullopt;
    }
    virtual std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const = 0;

    // Initiates an outbound OS drag-and-drop session exporting local filesystem paths to external
    // applications (Windows OLE `CF_HDROP`, macOS `NSDraggingSession`, X11 `XdndSelection` `text/uri-list`).
    virtual ExternalDragResult start_external_file_drag(const FileDragOptions& /*drag*/) {
        return ExternalDragResult::Unsupported;
    }

    // Optional native top-level menu bar (used on macOS NSMenu and desktop shells).
    virtual void set_system_menus(const std::vector<MenuSpec>& /*menus*/,
                                  std::function<void(std::string_view action_name)> /*on_action*/) {}

    virtual void wake_event_loop() const = 0;
    virtual void pump_events() = 0;
    virtual void wait_events() = 0;
    virtual void wait_events_timeout(int timeout_ms) {
        (void)timeout_ms;
        wait_events();
    }

    // Appends pollable POSIX file descriptors (X11 socket, Wayland fd, wakeup pipe)
    // so `App::run()` can multiplex N windows simultaneously without starving secondary surfaces.
    virtual void collect_poll_fds(std::vector<int>& /*out_fds*/) const {}

    // Returns true if the platform queue already holds userspace-buffered events (e.g. X11 XPending
    // or Wayland pending queue) so `App::run()` pumps them instead of blocking in `poll()`.
    virtual bool has_pending_events() const { return false; }

    // Wayland `wl_display_prepare_read` / `read_events` / `cancel_read` hooks for multi-window `poll()`.
    virtual bool prepare_poll() { return true; }
    virtual void finish_poll(bool /*fd_ready*/) {}

    // Optional platform-owned event loop (used by WebAssembly `requestAnimationFrame`).
    virtual bool run_custom_loop(std::function<void()> /*tick*/) { return false; }

protected:
    bool pointer_locked_ = false;
    TabletBackendMode tablet_backend_ = TabletBackendMode::WindowsInk;
};

} // namespace prismaui
