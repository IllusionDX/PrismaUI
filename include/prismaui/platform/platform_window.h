#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/input/events.h"

namespace pui {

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
    std::function<void(std::vector<std::string>)> on_file_drop;
    std::function<void()> on_wake;
    std::function<void()> on_close;
};

/// Cross-platform window & OS integration abstraction (implemented by Win32, Cocoa, Wayland/X11).
/// Keeps PrismaUI core (`UiSurface`, `Div`, `Scene`, `LayoutTree`) 100% OS-agnostic.
class PlatformWindow {
public:
    virtual ~PlatformWindow() = default;

    virtual bool create_toplevel(const std::string& title, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) = 0;
    virtual bool create_embedded(void* native_parent, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) = 0;
    virtual void set_bounds(int dip_w, int dip_h) = 0;
    virtual void show() = 0;
    virtual void close() = 0;
    virtual void set_cursor(CursorKind kind) = 0;
    virtual void set_capture(bool capture) = 0;
    virtual void set_wintab_enabled(bool /*enabled*/) {}
    virtual void invalidate() = 0;
    virtual void set_animation_timer(bool active) = 0;

    virtual void* native_handle() const = 0;
    virtual int phys_width() const = 0;
    virtual int phys_height() const = 0;
    virtual float dpi_scale() const = 0;
    virtual bool is_open() const = 0;
    virtual bool is_embedded() const = 0;

    virtual WindowAppearance appearance() const = 0;
    virtual std::string clipboard_text() const = 0;
    virtual void set_clipboard_text(std::string_view text) const = 0;

    virtual std::optional<std::string> open_file_dialog(const FileDialogOptions& opts) const = 0;
    virtual std::optional<std::string> save_file_dialog(const FileDialogOptions& opts) const = 0;

    /// Thread-safe wakeup signal to interrupt `wait_events()` from background/audio threads.
    virtual void wake_event_loop() const = 0;

    /// Drains all pending OS events without blocking.
    virtual void pump_events() = 0;

    /// Sleeps the current thread at 0% CPU until the next OS event arrives.
    virtual void wait_events() = 0;

    /// Optional platform-owned event loop (e.g. WebAssembly requestAnimationFrame).
    /// Returns true if the platform drives `tick`, or false to use the default pull loop.
    virtual bool run_custom_loop(std::function<void()> /*tick*/) { return false; }
};

} // namespace pui
