#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "prismaui/core/arena.h"
#include "prismaui/core/state.h"
#include "prismaui/core/status.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/actions.h"
#include "prismaui/input/dnd.h"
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
    WindowDecorations decorations = WindowDecorations::ServerSide;
    WindowKind kind = WindowKind::Normal;
    bool always_on_top = false;
    bool vsync = true;
    bool enable_wintab = false;
    LogCallback log_callback;
};

using RenderRootFn = std::function<ElementPtr(Window&)>;
using FileDropHandler = std::function<void(const std::vector<std::string>&, Window&)>;
using DeviceLostHandler = std::function<void(Window&)>;

/// Builds a hierarchical semantic accessibility tree from a frame's `HitboxRegistry` snapshot.
std::vector<AccessibilityNode> build_accessibility_tree(const HitboxRegistry& hitboxes, uint64_t focused_id = 0);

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

    /// Enables/disables infinite rotary pointer lock (hides cursor and streams unbounded relative mouse deltas).
    virtual void set_pointer_lock(bool locked) { local_pointer_locked_ = locked; }
    virtual bool is_pointer_locked() const { return local_pointer_locked_; }

    /// Native desktop window actions (used by custom CSD titlebar controls).
    virtual void minimize_window() {}
    virtual void toggle_maximize_window() {}
    virtual void start_window_drag() {}

    /// Enumerates connected displays with physical bounds, work area, and per-monitor DPI scale.
    virtual std::vector<MonitorInfo> monitors() const {
        Size vp = viewport_size();
        float s = dpi_scale();
        MonitorInfo m{};
        m.name = "Primary";
        m.bounds_px = {0.0f, 0.0f, vp.width * s, vp.height * s};
        m.work_area_px = m.bounds_px;
        m.dpi_scale = s;
        m.is_primary = true;
        return {m};
    }

    /// Returns the semantic accessibility tree built from the active frame's `Role` / `aria_label` elements.
    virtual std::vector<AccessibilityNode> accessibility_tree() const { return {}; }

    virtual uint64_t focused_id() const { return local_focused_id_; }
    virtual void set_focus(uint64_t id) {
        local_focused_id_ = id;
        request_redraw();
    }

    FocusHandle create_focus_handle() {
        return FocusHandle{0x4000000000000000ull | (next_focus_handle_id_++)};
    }

    /// Registers an in-memory `.ttf` / `.otf` font buffer scoped to this window's FontRasterizer.
    virtual bool register_font_bytes(const uint8_t* /*data*/, size_t /*size*/, std::string /*alias*/ = {}) {
        return false;
    }

    /// Updates the focused text input caret/selection rectangle (in DIPs) for OS IME candidate window placement.
    virtual void set_text_input_rect(Rect cursor_dip) { local_ime_rect_ = cursor_dip; }
    virtual Rect text_input_rect() const { return local_ime_rect_; }

    virtual FrameArena& frame_arena() { return frame_arena_; }
    virtual StateStore& state_store() { return state_store_; }
    virtual EntityStore& entity_store() { return entity_store_; }
    virtual const EntityStore& entity_store() const { return entity_store_; }
    virtual DragController& drag_controller() { return drag_controller_; }
    virtual const DragController& drag_controller() const { return drag_controller_; }
    const DragPayload* active_drag() const { return drag_controller().active_payload(); }

    // ---- Retained per-element state (`use_state<T>`) ----
    template <typename T>
    T& use_state(uint64_t id, T initial_value = T{}) {
        return state_store().get_or_init<T>(id, std::move(initial_value), false);
    }

    template <typename T>
    T& use_state(std::string_view stable_name, T initial_value = T{}) {
        return state_store().get_or_init<T>(element_id(stable_name), std::move(initial_value), false);
    }

    template <typename T, typename InitFn>
    T& use_state_with(uint64_t id, InitFn&& init_fn) {
        return state_store().get_or_init_with<T>(id, std::forward<InitFn>(init_fn), false);
    }

    template <typename T, typename InitFn>
    T& use_state_with(std::string_view stable_name, InitFn&& init_fn) {
        return state_store().get_or_init_with<T>(element_id(stable_name), std::forward<InitFn>(init_fn), false);
    }

    template <typename T>
    T& use_persisted_state(uint64_t id, T initial_value = T{}) {
        return state_store().get_or_init<T>(id, std::move(initial_value), true);
    }

    template <typename T>
    T& use_persisted_state(std::string_view stable_name, T initial_value = T{}) {
        return state_store().get_or_init<T>(element_id(stable_name), std::move(initial_value), true);
    }

    // ---- Reactive Entity model (`Entity<T>`, `observe`, `notify_entity`) ----
    template <typename T, typename... Args>
    Entity<T> create_entity(Args&&... args) {
        return entity_store().create<T>(std::forward<Args>(args)...);
    }

    template <typename T>
    const T* read_entity(Entity<T> handle) const {
        return entity_store().read<T>(handle);
    }

    template <typename T, typename MutFn>
    bool update_entity(Entity<T> handle, MutFn&& fn) {
        bool ok = entity_store().update<T>(handle, *this, std::forward<MutFn>(fn));
        if (ok) request_redraw();
        return ok;
    }

    template <typename T>
    bool notify_entity(Entity<T> handle) {
        bool ok = entity_store().notify<T>(handle, *this);
        if (ok) request_redraw();
        return ok;
    }

    template <typename T>
    SubscriptionId observe(Entity<T> handle, std::function<void(const T&, Window&)> callback) {
        return entity_store().observe<T>(handle, std::move(callback));
    }

    bool unobserve(SubscriptionId sub_id) {
        return entity_store().unobserve(sub_id);
    }

    template <typename T>
    bool destroy_entity(Entity<T> handle) {
        return entity_store().destroy<T>(handle);
    }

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

protected:
    FrameArena frame_arena_{64 * 1024};
    StateStore state_store_{};
    EntityStore entity_store_{};
    DragController drag_controller_{};
    uint64_t next_focus_handle_id_ = 1;
    uint64_t local_focused_id_ = 0;
    Rect local_ime_rect_{};
    bool local_pointer_locked_ = false;
};

inline bool FocusHandle::is_focused(const Window& window) const {
    return valid() && window.focused_id() == id;
}

inline void FocusHandle::focus(Window& window) const {
    if (valid()) window.set_focus(id);
}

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
