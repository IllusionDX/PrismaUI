#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "prismaui/core/status.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/actions.h"
#include "prismaui/input/events.h"
#include "prismaui/platform/platform_window.h"
#include "prismaui/ui/element.h"

namespace pui {

enum class PreferredBackend : uint8_t {
    Auto = 0,
    D3D11 = 1,
    Software = 2,
    OpenGL3 = 3,
    WebGL2 = 4,
    WebGPU = 5,
    Metal = 6,
    Vulkan = 7
};

struct WindowOptions {
    std::string title = "PrismaUI";
    int width = 1280;
    int height = 760;
    Color clear_color = rgb(0x141414);
    PreferredBackend backend = PreferredBackend::Auto;
    bool vsync = true;
    bool enable_wintab = false;
    LogCallback log_callback;
};

using RenderRootFn = std::function<ElementPtr(Window&)>;
using FileDropHandler = std::function<void(const std::vector<std::string>&, Window&)>;
using DeviceLostHandler = std::function<void(Window&)>;

class Window {
public:
    virtual ~Window() = default;

    virtual Size viewport_size() const = 0;
    virtual float dpi_scale() const = 0;
    virtual WindowAppearance appearance() const { return WindowAppearance::Dark; }
    virtual GpuContext& gpu() = 0;
    virtual Vec2 mouse_position() const = 0;

    virtual void set_cursor(CursorKind cursor) = 0;
    virtual void capture_mouse(uint64_t hitbox_id) = 0;
    virtual void release_mouse() = 0;
    virtual uint64_t captured_hitbox() const = 0;

    virtual uint64_t focused_id() const { return 0; }
    virtual void set_focus(uint64_t /*id*/) {}

    virtual void request_redraw() = 0;
    void notify() { request_redraw(); }
    virtual void quit() {}

    virtual void post_to_ui(std::function<void()> /*task*/) {}

    virtual void bind_key(KeyBinding /*binding*/) {}
    virtual void on_action(std::string /*action_name*/, ActionHandler /*handler*/) {}
    virtual bool dispatch_action(std::string_view /*action_name*/) { return false; }

    virtual void on_file_drop(FileDropHandler /*handler*/) {}
    virtual void on_device_lost(DeviceLostHandler /*handler*/) {}
    virtual std::string clipboard_text() const { return {}; }
    virtual void set_clipboard_text(std::string_view /*text*/) {}
    virtual std::optional<std::string> open_file_dialog(const FileDialogOptions& /*opts*/) const { return std::nullopt; }
    virtual std::optional<std::string> save_file_dialog(const FileDialogOptions& /*opts*/) const { return std::nullopt; }

    virtual void log(LogLevel /*level*/, std::string_view /*message*/) const {}
};

class View {
public:
    virtual ~View() = default;
    virtual ElementPtr render(Window& window) = 0;
};

class UiSurface {
public:
    UiSurface();
    ~UiSurface();

    UiSurface(const UiSurface&) = delete;
    UiSurface& operator=(const UiSurface&) = delete;

    bool create_standalone(const WindowOptions& options, RenderRootFn render_root);
    bool attach_to_parent(void* native_parent, const WindowOptions& options, RenderRootFn render_root);

    void resize_embedded(int dip_w, int dip_h);
    void drain_tasks();
    void render_frame();
    int run_loop();

    bool is_open() const;
    bool needs_redraw() const;
    bool has_active_animations() const;
    void pump_events();
    void wait_events();
    void collect_poll_fds(std::vector<int>& out_fds) const;
    bool run_custom_loop(std::function<void()> tick);
    Status last_status() const;
    Window* window();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class App {
public:
    App() = default;
    ~App() = default;

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    UiSurface* open_window(const WindowOptions& options, RenderRootFn render_root);
    int run();

    size_t window_count() const { return surfaces_.size(); }

private:
    std::vector<std::unique_ptr<UiSurface>> surfaces_;
};

int run_app(const WindowOptions& options, RenderRootFn render_root);

inline int run_view(const WindowOptions& options, View& root_view) {
    return run_app(options, [&](Window& w) { return root_view.render(w); });
}

} // namespace pui
