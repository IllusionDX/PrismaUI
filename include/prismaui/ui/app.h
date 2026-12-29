#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/core/arena.h"
#include "prismaui/core/executor.h"
#include "prismaui/core/state.h"
#include "prismaui/core/status.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/actions.h"
#include "prismaui/input/dnd.h"
#include "prismaui/input/events.h"
#include "prismaui/input/text_input.h"
#include "prismaui/platform/platform_window.h"
#include "prismaui/ui/element.h"
#include "prismaui/ui/retained_view.h"

namespace prismaui {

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
    std::optional<Size> min_size{};
    std::optional<Size> max_size{};
    std::optional<Vec2> initial_position_px{};
    void* owner_native_window = nullptr;
    std::shared_ptr<SharedGpuDevice> shared_device;
    std::shared_ptr<BackgroundExecutor> background_executor;
    Color clear_color = rgb(0x141414);
    PreferredBackend backend = PreferredBackend::Auto;
    WindowDecorations decorations = WindowDecorations::ServerSide;
    WindowKind kind = WindowKind::Normal;
    bool always_on_top = false;
    bool visible = true;
    bool vsync = true;
    bool enable_wintab = false;
    TabletBackendMode tablet_backend = TabletBackendMode::WindowsInk;
    float root_font_size = 16.0f;
    LogCallback log_callback;
};

using TimerId = uint64_t;
using RenderRootFn = std::function<ElementPtr(Window&)>;
using FileDropHandler = std::function<void(const std::vector<std::string>&, Window&)>;
using DeviceLostHandler = std::function<void(Window&)>;
using CloseRequestHandler = std::function<bool(Window&)>;
using WindowFocusHandler = std::function<void(bool active, Window&)>;
using TimerCallback = std::function<void(Window&)>;

// Builds a hierarchical semantic accessibility tree from a frame's `HitboxRegistry` snapshot.
std::vector<AccessibilityNode> build_accessibility_tree(const HitboxRegistry& hitboxes, uint64_t focused_id = 0);

class ImageCache;

class Window {
public:
    Window() : liveness_(std::make_shared<detail::WindowLiveness>(this)) {
        view_registry_.attach_window(this, [this]() { request_redraw(); });
    }
    virtual ~Window() {
        invalidate_async_context();
    }

    virtual Size viewport_size() const = 0;
    virtual float dpi_scale() const = 0;
    virtual float root_font_size() const noexcept { return root_font_size_; }
    virtual void set_root_font_size(float px_val) {
        const float clamped = (px_val > 1.0f) ? px_val : 1.0f;
        if (std::fabs(clamped - root_font_size_) > 1e-4f) {
            root_font_size_ = clamped;
            view_registry_.mark_all_dirty();
            request_redraw();
        }
    }
    virtual WindowAppearance appearance() const { return WindowAppearance::Dark; }
    virtual GpuContext& gpu() = 0;
    virtual ImageCache* image_cache() { return nullptr; }
    virtual Vec2 mouse_position() const = 0;

    virtual void* native_window_handle() const { return nullptr; }
    virtual Rect outer_bounds_px() const {
        Size vp = viewport_size();
        float s = dpi_scale();
        return {0.0f, 0.0f, vp.width * s, vp.height * s};
    }
    virtual void set_outer_position_px(int /*screen_x*/, int /*screen_y*/) {}
    virtual void bring_to_front() {}

    virtual void set_cursor(CursorKind cursor) = 0;
    virtual void capture_mouse(uint64_t hitbox_id) = 0;
    virtual void release_mouse() = 0;
    virtual uint64_t captured_hitbox() const = 0;

    // Enables or disables infinite rotary pointer lock (hides cursor and streams unbounded relative deltas).
    virtual void set_pointer_lock(bool locked) { local_pointer_locked_ = locked; }
    virtual bool is_pointer_locked() const { return local_pointer_locked_; }

    // Native desktop window actions used by custom client-side titlebars and tear-off windows.
    virtual void set_title(std::string_view /*title*/) {}
    virtual void set_min_size(int /*min_dip_w*/, int /*min_dip_h*/) {}
    virtual void set_max_size(int /*max_dip_w*/, int /*max_dip_h*/) {}
    virtual bool is_maximized() const { return false; }
    virtual bool is_window_focused() const { return true; }
    virtual void set_window_icon_rgba8(int /*width*/, int /*height*/, const uint8_t* /*rgba8*/) {}
    virtual void minimize_window() {}
    virtual void toggle_maximize_window() {}
    virtual void start_window_drag() {}

    // Synchronizes a Flexbox-positioned child OS surface (`HWND` / X11 `Window` / `wl_subsurface`).
    virtual void* sync_child_viewport_surface(uint64_t /*element_id*/, Rect /*bounds_dip*/, bool /*visible*/) {
        return nullptr;
    }

    // Enumerates connected displays with physical bounds, work area, and per-monitor DPI scale.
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

    virtual std::vector<AccessibilityNode> accessibility_tree() const { return {}; }

    virtual uint64_t focused_id() const { return local_focused_id_; }
    virtual void set_focus(uint64_t id) {
        local_focused_id_ = id;
        request_redraw();
    }

    FocusHandle create_focus_handle() {
        return FocusHandle{0x4000000000000000ull | (next_focus_handle_id_++), 0, true};
    }

    // Registers an in-memory `.ttf` / `.otf` font buffer scoped to this window's FontRasterizer.
    virtual bool register_font_bytes(const uint8_t* /*data*/, size_t /*size*/, std::string /*alias*/ = {}) {
        return false;
    }

    bool register_font_bytes(std::span<const uint8_t> font_data, std::string alias = {}) {
        return register_font_bytes(font_data.data(), font_data.size(), std::move(alias));
    }

    // Updates the focused text input caret rectangle (in DIPs) for OS IME candidate window placement.
    virtual void set_text_input_rect(Rect cursor_dip) { local_ime_rect_ = cursor_dip; }
    virtual Rect text_input_rect() const { return local_ime_rect_; }

    // Registers a bidirectional `TextInputHandler` for a focusable element during the current frame.
    virtual void register_text_input_handler(uint64_t focus_id, TextInputHandler* handler) {
        if (focus_id != 0 && handler != nullptr) {
            local_input_handlers_[focus_id] = handler;
        }
    }
    void register_text_input_handler(FocusHandle handle, TextInputHandler* handler) {
        if (handle.valid()) register_text_input_handler(handle.id, handler);
    }
    virtual TextInputHandler* active_text_input_handler() const {
        if (local_focused_id_ == 0) return nullptr;
        auto it = local_input_handlers_.find(local_focused_id_);
        return it != local_input_handlers_.end() ? it->second : nullptr;
    }

    virtual FrameArena& frame_arena() { return frame_arena_; }
    virtual StateStore& state_store() { return state_store_; }
    virtual EntityStore& entity_store() { return entity_store_; }
    virtual const EntityStore& entity_store() const { return entity_store_; }
    virtual ViewRegistry& view_registry() { return view_registry_; }
    virtual const ViewRegistry& view_registry() const { return view_registry_; }
    virtual DragController& drag_controller() { return drag_controller_; }
    virtual const DragController& drag_controller() const { return drag_controller_; }
    const DragPayload* active_drag() const { return drag_controller().active_payload(); }

    // Retained per-element state (`use_state<T>` and automatic callsite `use_state_here<T>`).
    template <typename T>
    T& use_state(uint64_t id, T initial_value = T{}) {
        return state_store().get_or_init<T>(id, std::move(initial_value), false);
    }

    template <typename T>
    T& use_state(std::string_view stable_name, T initial_value = T{}) {
        return state_store().get_or_init<T>(element_id(stable_name), std::move(initial_value), false);
    }

    template <typename T>
    T& use_state_here(T initial_value = T{}, uint64_t key_salt = 0,
                      std::source_location loc = std::source_location::current()) {
        return state_store().get_or_init<T>(source_location_id(loc, key_salt), std::move(initial_value), false);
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

    // Retained view subtree creation, mounting, and granular paint/subtree invalidation.
    template <RetainedViewLike V, typename... Args>
    ViewHandle<V> create_view(Args&&... args) {
        view_registry().attach_window(this, [this]() { request_redraw(); });
        return view_registry().create<V>(std::forward<Args>(args)...);
    }

    template <RetainedViewLike V>
    V* get_view(ViewHandle<V> handle) const {
        return view_registry().get<V>(handle);
    }

    template <RetainedViewLike V>
    bool destroy_view(ViewHandle<V> handle) {
        return view_registry().destroy<V>(handle);
    }

    template <RetainedViewLike V>
    RetainedViewElement retained_view(ViewHandle<V> handle) {
        view_registry().attach_window(this, [this]() { request_redraw(); });
        return RetainedViewElement(&view_registry(), handle.id, handle.generation);
    }

    template <RetainedViewLike V>
    void invalidate_view_paint(ViewHandle<V> handle) {
        if (V* v = get_view(handle)) v->invalidate_paint();
    }

    template <RetainedViewLike V>
    void invalidate_view(ViewHandle<V> handle) {
        if (V* v = get_view(handle)) v->invalidate_subtree();
    }

    // Binds a `ViewHandle<V>` to an `Entity<E>` so entity updates invalidate only that subtree (or paint slice).
    // The RAII `Subscription` is owned by the view and automatically unsubscribes when the view is destroyed.
    template <RetainedViewLike V, typename E>
    void bind_view_to_entity(ViewHandle<V> view_handle, Entity<E> entity_handle, bool paint_only = false) {
        if (!view_handle.valid()) return;
        Subscription sub = observe<E>(entity_handle, [vh = view_handle, paint_only](const E&, Window& win) {
            if (paint_only) {
                win.invalidate_view_paint(vh);
            } else {
                win.invalidate_view(vh);
            }
        });
        view_registry().attach_subscription(view_handle.id, std::move(sub));
    }

    // Reactive Entity model (`Entity<T>`, `WeakEntity<T>`, RAII `Subscription`, typed `EventEmitter`).
    template <typename T, typename... Args>
    Entity<T> create_entity(Args&&... args) {
        return entity_store().create<T>(std::forward<Args>(args)...);
    }

    template <typename T>
    WeakEntity<T> downgrade_entity(Entity<T> handle) const {
        return entity_store().downgrade<T>(handle);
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
    [[nodiscard]] Subscription observe(Entity<T> handle,
                                       std::type_identity_t<std::function<void(const T&, Window&)>> callback) {
        return entity_store().observe<T>(handle, std::move(callback));
    }

    template <typename T, typename E>
    bool emit_event(Entity<T> handle, const E& event) {
        bool ok = entity_store().emit<T, E>(handle, *this, event);
        if (ok) request_redraw();
        return ok;
    }

    template <typename T, typename E>
    [[nodiscard]] Subscription subscribe_event(
        Entity<T> handle,
        std::type_identity_t<std::function<void(const T&, const E&, Window&)>> callback) {
        return entity_store().subscribe<T, E>(handle, std::move(callback));
    }

    bool unobserve(SubscriptionId sub_id) {
        return entity_store().unobserve(sub_id);
    }

    template <typename T>
    bool destroy_entity(Entity<T> handle) {
        return entity_store().destroy<T>(handle);
    }

    // Integrated async executors (`BackgroundExecutor`, `DedicatedExecutor`, `ForegroundExecutor`, `AsyncWindowContext`).
    AsyncWindowContext async_context() const noexcept {
        return AsyncWindowContext(liveness_);
    }

    ForegroundExecutor foreground_executor() const noexcept {
        return ForegroundExecutor(liveness_);
    }

    BackgroundExecutor& background_executor() {
        if (!background_executor_) {
            background_executor_ = std::make_shared<BackgroundExecutor>();
        }
        return *background_executor_;
    }

    std::shared_ptr<BackgroundExecutor> shared_background_executor() {
        if (!background_executor_) {
            background_executor_ = std::make_shared<BackgroundExecutor>();
        }
        return background_executor_;
    }

    void set_background_executor(std::shared_ptr<BackgroundExecutor> executor) {
        background_executor_ = std::move(executor);
    }

    template <typename Fn>
    auto spawn_background(Fn&& fn, TaskPriority priority = TaskPriority::Normal) {
        return background_executor().spawn(std::forward<Fn>(fn), priority);
    }

    template <typename Fn>
    auto spawn_foreground(Fn&& fn) {
        return foreground_executor().spawn(std::forward<Fn>(fn));
    }

    Task<void> spawn_after_ui(uint32_t delay_ms, std::function<void(Window&)> fn) {
        return foreground_executor().spawn_after(delay_ms, std::move(fn));
    }

    std::unique_ptr<DedicatedExecutor> create_dedicated_executor() const {
        return std::make_unique<DedicatedExecutor>();
    }

    virtual void set_tablet_backend(TabletBackendMode /*mode*/) {}
    virtual TabletBackendMode tablet_backend() const { return TabletBackendMode::WindowsInk; }
    virtual void request_redraw() = 0;
    void notify() { request_redraw(); }
    virtual void quit() {}

    virtual void post_to_ui(std::function<void()> task) {
        if (liveness_) {
            liveness_->enqueue(std::move(task));
        }
    }

    size_t drain_ui_tasks() {
        if (!liveness_) return 0;
        std::vector<std::function<void()>> batch;
        if (liveness_->drain(batch) == 0) return 0;
        for (auto& fn : batch) {
            if (fn) fn();
        }
        return batch.size();
    }

    // Event-loop-integrated timers (zero background threads, 0% CPU idle between ticks).
    virtual TimerId set_timeout(uint32_t /*delay_ms*/, TimerCallback /*cb*/) { return 0; }
    virtual TimerId set_interval(uint32_t /*interval_ms*/, TimerCallback /*cb*/) { return 0; }
    virtual void cancel_timer(TimerId /*id*/) {}

    virtual void bind_key(KeyBinding /*binding*/) {}
    virtual void unbind_key(std::string_view /*keystrokes*/, std::string_view /*context_expr*/ = {}) {}
    virtual void on_action(std::string /*action_name*/, ActionHandler /*handler*/) {}
    virtual bool dispatch_action(std::string_view /*action_name*/) { return false; }
    virtual bool has_pending_key_chords() const { return false; }
    virtual std::string format_pending_key_chords() const { return {}; }
    virtual void reset_pending_key_chords() {}
    virtual void set_menus(std::vector<MenuSpec> /*menus*/) {}

    virtual ExternalDragResult start_external_file_drag(const FileDragOptions& /*drag*/) {
        return ExternalDragResult::Unsupported;
    }
    ExternalDragResult start_file_drag(std::span<const std::string> file_paths, bool allow_move = false) {
        FileDragOptions opts{};
        opts.paths.assign(file_paths.begin(), file_paths.end());
        opts.allow_move = allow_move;
        return start_external_file_drag(opts);
    }
    ExternalDragResult start_file_drag(std::initializer_list<std::string> file_paths, bool allow_move = false) {
        FileDragOptions opts{};
        opts.paths.assign(file_paths.begin(), file_paths.end());
        opts.allow_move = allow_move;
        return start_external_file_drag(opts);
    }

    virtual void on_file_drop(FileDropHandler /*handler*/) {}
    virtual void on_device_lost(DeviceLostHandler /*handler*/) {}
    virtual void on_close_requested(CloseRequestHandler /*handler*/) {}
    virtual void on_window_focus(WindowFocusHandler /*handler*/) {}

    virtual std::string clipboard_text() const { return {}; }
    virtual void set_clipboard_text(std::string_view /*text*/) {}
    virtual std::optional<ClipboardImage> clipboard_image_rgba8() const { return std::nullopt; }
    virtual bool set_clipboard_image_rgba8(int /*width*/, int /*height*/, const uint8_t* /*rgba8*/) const { return false; }

    virtual std::optional<std::string> open_file_dialog(const FileDialogOptions& /*opts*/) const { return std::nullopt; }
    virtual std::vector<std::string> open_files_dialog(const FileDialogOptions& /*opts*/) const { return {}; }
    virtual std::optional<std::string> open_folder_dialog(const FileDialogOptions& /*opts*/) const { return std::nullopt; }
    virtual std::optional<std::string> save_file_dialog(const FileDialogOptions& /*opts*/) const { return std::nullopt; }

    virtual void log(LogLevel /*level*/, std::string_view /*message*/) const {}

protected:
    void set_async_wake_callback(std::function<void()> wake_fn) {
        if (liveness_) {
            liveness_->set_wake_callback(std::move(wake_fn));
        }
    }

    void invalidate_async_context() noexcept {
        if (liveness_) {
            liveness_->invalidate();
        }
    }

    std::shared_ptr<detail::WindowLiveness> liveness_;
    std::shared_ptr<BackgroundExecutor> background_executor_;
    FrameArena frame_arena_{64 * 1024};
    StateStore state_store_{};
    EntityStore entity_store_{};
    ViewRegistry view_registry_{};
    DragController drag_controller_{};
    uint64_t next_focus_handle_id_ = 1;
    uint64_t local_focused_id_ = 0;
    Rect local_ime_rect_{};
    std::unordered_map<uint64_t, TextInputHandler*> local_input_handlers_{};
    bool local_pointer_locked_ = false;
    float root_font_size_ = 16.0f;
};

template <RetainedViewLike V>
inline RetainedViewElement retained_view(Window& window, ViewHandle<V> handle) {
    return window.retained_view(handle);
}

inline bool FocusHandle::is_focused(const Window& window) const {
    return valid() && window.focused_id() == id;
}

inline void FocusHandle::focus(Window& window) const {
    if (valid()) window.set_focus(id);
}

template <typename T, typename MutFn>
inline bool AsyncWindowContext::update_entity(WeakEntity<T> weak, MutFn&& fn) const {
    if (weak.expired()) return false;
    auto fn_ptr = std::make_shared<std::decay_t<MutFn>>(std::forward<MutFn>(fn));
    return update([weak = std::move(weak), fn_ptr = std::move(fn_ptr)](Window& w) {
        if (auto ent = weak.upgrade()) {
            w.update_entity(*ent, *fn_ptr);
        }
    });
}

template <typename T, typename ReadFn>
inline bool AsyncWindowContext::read_entity(WeakEntity<T> weak, ReadFn&& fn) const {
    if (weak.expired()) return false;
    auto fn_ptr = std::make_shared<std::decay_t<ReadFn>>(std::forward<ReadFn>(fn));
    return update([weak = std::move(weak), fn_ptr = std::move(fn_ptr)](Window& w) {
        if (auto ent = weak.upgrade()) {
            if (const T* ptr = w.read_entity(*ent)) {
                (*fn_ptr)(*ptr, w);
            }
        }
    });
}

template <typename T, typename E>
inline bool AsyncWindowContext::emit_event(WeakEntity<T> weak, E event) const {
    if (weak.expired()) return false;
    auto ev_ptr = std::make_shared<std::decay_t<E>>(std::move(event));
    return update([weak = std::move(weak), ev_ptr = std::move(ev_ptr)](Window& w) {
        if (auto ent = weak.upgrade()) {
            w.emit_event(*ent, *ev_ptr);
        }
    });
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

    template <RetainedViewLike V, typename... Args>
    bool create_standalone_retained(const WindowOptions& options, ViewHandle<V>* out_handle, Args&&... args) {
        ViewHandle<V> vh{};
        bool ok = create_standalone(options, [&, tup = std::make_tuple(std::forward<Args>(args)...)](Window& w) mutable -> ElementPtr {
            if (!vh.valid()) {
                vh = std::apply([&](auto&&... unpacked) {
                    return w.create_view<V>(std::forward<decltype(unpacked)>(unpacked)...);
                }, std::move(tup));
                if (out_handle) *out_handle = vh;
            }
            return w.retained_view(vh).size_full().into_any();
        });
        return ok;
    }

    void show();
    void resize_embedded(int dip_w, int dip_h);
    void drain_tasks();
    void render_frame();
    int run_loop();

    bool is_open() const;
    bool needs_redraw() const;
    bool has_active_animations() const;
    void pump_events();
    void wait_events();
    void wait_events_timeout(int timeout_ms);
    bool fire_due_timers();
    int next_timer_wait_ms() const;
    void collect_poll_fds(std::vector<int>& out_fds) const;
    bool has_pending_events() const;
    bool prepare_poll();
    void finish_poll(bool fd_ready);
    bool run_custom_loop(std::function<void()> tick);
    Status last_status() const;
    std::shared_ptr<SharedGpuDevice> shared_gpu_device() const;
    Window* window();

    // Injects a synthetic key or pointer event directly through the surface's event pipeline.
    void dispatch_key_event(KeyEvent ev);
    void dispatch_pointer_event(PointerEvent ev);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class App {
public:
    App() = default;
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // When enabled (default), windows opened through this `App` instance share a single `SharedGpuDevice`
    // so textures, glyph atlases, and offscreen canvas render targets work across floating windows zero-copy.
    void set_share_gpu_device(bool enabled) noexcept { share_gpu_device_ = enabled; }
    bool share_gpu_device() const noexcept { return share_gpu_device_; }
    std::shared_ptr<SharedGpuDevice> shared_gpu_device() const noexcept { return shared_device_; }
    BackgroundExecutor& background_executor() {
        if (!background_executor_) {
            background_executor_ = std::make_shared<BackgroundExecutor>();
        }
        return *background_executor_;
    }
    std::shared_ptr<BackgroundExecutor> shared_background_executor() {
        if (!background_executor_) {
            background_executor_ = std::make_shared<BackgroundExecutor>();
        }
        return background_executor_;
    }

    UiSurface* open_window(const WindowOptions& options, RenderRootFn render_root);

    // Opens a native floating OS window (`HWND` / X11 `Window` / `xdg_toplevel`) owned by `owner`
    // and sharing `owner`'s GPU device so canvas/brush textures can be sampled directly without copies.
    UiSurface* open_floating_window(UiSurface& owner, WindowOptions options, RenderRootFn render_root);

    int run();

    size_t window_count() const { return surfaces_.size(); }

private:
    struct ManagedSurface {
        std::unique_ptr<UiSurface> surface;
        UiSurface* owner = nullptr;
    };

    bool share_gpu_device_ = true;
    std::shared_ptr<SharedGpuDevice> shared_device_;
    std::shared_ptr<BackgroundExecutor> background_executor_;
    std::vector<ManagedSurface> surfaces_;
};

int run_app(const WindowOptions& options, RenderRootFn render_root);

inline int run_view(const WindowOptions& options, View& root_view) {
    return run_app(options, [&](Window& w) { return root_view.render(w); });
}

} // namespace prismaui
