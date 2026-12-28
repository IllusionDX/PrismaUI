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

namespace pui {

enum class WindowDecorations : uint8_t {
    ServerSide = 0, // Standard OS window frame & titlebar
    ClientSide = 1  // Custom frameless / CSD window with native resize & snap hit-testing
};

enum class WindowKind : uint8_t {
    Normal = 0,
    FloatingUtility = 1, // Tool palette / plugin utility window
    PopUp = 2            // Borderless popup / splash surface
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
    std::vector<AccessibilityNode> children;
};

struct FileFilter {
    std::string label;      // e.g. "Images"
    std::string extensions; // semicolon-separated globs, e.g. "*.png;*.jpg;*.psd"
};

struct FileDialogOptions {
    std::string title;
    std::string default_name;
    std::vector<FileFilter> filters;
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
    std::function<void()> on_wake;
    std::function<void()> on_close;
};

/// Cross-platform window & OS integration abstraction (implemented by Win32, Cocoa, Wayland/X11, Wasm).
class PlatformWindow {
public:
    virtual ~PlatformWindow() = default;

    virtual void configure_window_style(WindowDecorations /*decorations*/,
                                        WindowKind /*kind*/,
                                        bool /*always_on_top*/) {}

    virtual bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) = 0;
    virtual bool create_embedded(void* native_parent, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) = 0;
    virtual void set_bounds(int dip_w, int dip_h) = 0;
    virtual void show() = 0;
    virtual void close() = 0;
    virtual void minimize() {}
    virtual void toggle_maximize() {}
    virtual void start_system_move() {}

    virtual void set_cursor(CursorKind kind) = 0;
    virtual void set_capture(bool capture) = 0;
    virtual void set_pointer_lock(bool locked) { pointer_locked_ = locked; }
    virtual bool is_pointer_locked() const { return pointer_locked_; }
    virtual void set_wintab_enabled(bool /*enabled*/) {}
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

    virtual std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const = 0;
    virtual std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const = 0;

    virtual void wake_event_loop() const = 0;
    virtual void pump_events() = 0;
    virtual void wait_events() = 0;

    /// Appends pollable POSIX file descriptors (e.g. X11 socket, Wayland fd, wakeup pipe)
    /// so `App::run()` can multiplex N windows simultaneously without starving windows 2..N.
    virtual void collect_poll_fds(std::vector<int>& /*out_fds*/) const {}

    /// Optional platform-owned event loop (e.g. WebAssembly requestAnimationFrame).
    virtual bool run_custom_loop(std::function<void()> /*tick*/) { return false; }

protected:
    bool pointer_locked_ = false;
};

} // namespace pui
