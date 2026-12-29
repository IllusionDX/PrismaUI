#include "prismaui/ui/app.h"
#include "prismaui/gfx/image.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>
#if defined(__unix__) || defined(__APPLE__)
#include <poll.h>
#endif
#include "prismaui/core/animation.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/actions.h"
#include "prismaui/input/events.h"
#include "prismaui/layout/flexbox.h"
#include "prismaui/platform/platform_window.h"
#include <unordered_map>
#include "prismaui/text/glyph_cache.h"
#include "prismaui/gfx/vector_asset.h"
#include "prismaui/ui/native_viewport.h"
#include "../gfx/renderer.h"
#include "../platform/platform_factory.h"

namespace prismaui {

void NativeViewportElement::prepaint(Rect bounds, Window& window, PrepaintContext& cx) {
    const Rect clipped = bounds.intersect(cx.clip_rect);
    const bool vis = !clipped.empty();
    void* handle = window.sync_child_viewport_surface(id_, vis ? clipped : bounds, vis);
    if (on_sync_ && handle) {
        on_sync_(handle, vis ? clipped : bounds, cx.dpi_scale);
    }
}

std::vector<AccessibilityNode> build_accessibility_tree(const HitboxRegistry& hitboxes, uint64_t focused_id) {
    const auto& all = hitboxes.all();
    std::vector<AccessibilityNode> flat;
    flat.reserve(all.size());
    for (const auto& hb : all) {
        if (hb.role == Role::None && hb.aria_label.empty() && !hb.is_click_focusable()) continue;
        AccessibilityNode node{};
        node.id = hb.id;
        node.parent_id = hb.parent_id;
        node.role = hb.role;
        node.label = hb.aria_label;
        node.bounds = hb.bounds;
        node.focused = (hb.id != 0 && hb.id == focused_id);
        node.tab_stop = hb.is_sequential_tab_stop();
        node.focusable = hb.is_click_focusable();
        node.tab_index = hb.tab_index;
        flat.push_back(std::move(node));
    }

    auto attach_children = [&](auto& self, AccessibilityNode& parent) -> void {
        for (size_t i = 0; i < flat.size(); ++i) {
            if (flat[i].id != 0 && flat[i].parent_id == parent.id && flat[i].id != parent.id) {
                AccessibilityNode child = flat[i];
                self(self, child);
                parent.children.push_back(std::move(child));
            }
        }
    };

    auto has_semantic_ancestor = [&](uint64_t pid) -> bool {
        uint64_t cur = pid;
        size_t guard = 0;
        while (cur != 0 && guard++ < all.size()) {
            for (const auto& fn : flat) {
                if (fn.id == cur) return true;
            }
            const Hitbox* phb = hitboxes.find_by_id(cur);
            if (!phb || phb->parent_id == cur) break;
            cur = phb->parent_id;
        }
        return false;
    };

    std::vector<AccessibilityNode> roots;
    for (const auto& n : flat) {
        if (!has_semantic_ancestor(n.parent_id)) {
            AccessibilityNode root = n;
            // Attach descendants whose nearest semantic ancestor is `root.id`
            for (const auto& cand : flat) {
                if (cand.id == root.id) continue;
                uint64_t cur = cand.parent_id;
                uint64_t nearest = 0;
                size_t guard = 0;
                while (cur != 0 && guard++ < all.size()) {
                    bool found_sem = false;
                    for (const auto& fn : flat) {
                        if (fn.id == cur) { nearest = cur; found_sem = true; break; }
                    }
                    if (found_sem) break;
                    const Hitbox* phb = hitboxes.find_by_id(cur);
                    if (!phb || phb->parent_id == cur) break;
                    cur = phb->parent_id;
                }
                if (nearest == root.id) {
                    AccessibilityNode child = cand;
                    attach_children(attach_children, child);
                    root.children.push_back(std::move(child));
                }
            }
            roots.push_back(std::move(root));
        }
    }
    return roots;
}

struct UiSurface::Impl final : public Window {
    std::unique_ptr<PlatformWindow> plat;
    std::unique_ptr<Renderer> renderer;
    std::unique_ptr<FontRasterizer> font_rasterizer;
    std::unique_ptr<GlyphCache> glyph_cache;
    std::unique_ptr<VectorCache> vector_cache;
    std::unique_ptr<ImageCache> image_cache_ptr;
    WindowOptions opts{};
    RenderRootFn render_fn;
    FileDropHandler file_drop_fn;
    DeviceLostHandler device_lost_fn;
    CloseRequestHandler close_requested_fn;
    WindowFocusHandler window_focus_fn;
    bool window_focused_val = true;

    struct ScheduledTimer {
        TimerId id = 0;
        std::chrono::steady_clock::time_point next_fire{};
        std::chrono::milliseconds interval{0};
        bool repeating = false;
        bool cancelled = false;
        TimerCallback callback;
    };
    TimerId next_timer_id = 1;
    std::vector<ScheduledTimer> timers;

    LayoutTree layout;
    HitboxRegistry hitboxes;
    DeferredOverlayQueue deferred_queue;
    Scene scene;
    TransitionStore transitions;
    ActionRegistry actions;

    Impl() {
        set_async_wake_callback([this]() {
            if (plat) plat->wake_event_loop();
        });
    }

    Vec2 mouse_pos{-10000.0f, -10000.0f};
    Vec2 last_pointer_pos{};
    bool has_last_pointer_pos = false;
    uint64_t captured_id = 0;
    uint64_t pressed_id = 0;
    uint64_t focused_id_val = 0;
    bool focus_visible_val = false;
    std::unordered_map<uint64_t, TextInputHandler*> frame_input_handlers;
    uint32_t current_device_epoch = 1;
    std::unordered_set<uint64_t> prev_hovered_ids;

    struct ChildViewportSlot {
        void* handle = nullptr;
        Rect last_bounds{};
        bool visible = false;
        uint64_t last_seen_frame = 0;
    };
    uint64_t child_viewport_frame_gen = 0;
    std::unordered_map<uint64_t, ChildViewportSlot> child_viewports;

    ~Impl() override {
        invalidate_async_context();
        if (plat) {
            for (auto& kv : child_viewports) {
                if (kv.second.handle) {
                    plat->destroy_child_viewport_surface(kv.second.handle);
                    kv.second.handle = nullptr;
                }
            }
        }
        child_viewports.clear();
    }

    // Multi-click (double/triple click) tracking
    std::chrono::steady_clock::time_point last_click_time{};
    Vec2 last_click_pos{};
    MouseButton last_click_button = MouseButton::Left;
    uint32_t click_streak = 0;

    float last_dpi_scale = 1.0f;
    bool needs_redraw = true;
    bool quit_requested = false;
    Status last_status = Status::Ok();
    std::chrono::steady_clock::time_point last_frame_time = std::chrono::steady_clock::now();
    PlatformWindowCallbacks active_cbs{};

    void log(LogLevel level, std::string_view message) const override {
        if (opts.log_callback) opts.log_callback(level, message);
    }

    Size viewport_size() const override {
        float s = std::max(0.5f, plat->dpi_scale());
        return {static_cast<float>(plat->phys_width()) / s,
                static_cast<float>(plat->phys_height()) / s};
    }

    float dpi_scale() const override { return plat->dpi_scale(); }
    WindowAppearance appearance() const override { return plat->appearance(); }
    GpuContext& gpu() override { return renderer->gpu(); }
    ImageCache* image_cache() override { return image_cache_ptr.get(); }
    Vec2 mouse_position() const override { return mouse_pos; }

    void set_cursor(CursorKind cursor) override { plat->set_cursor(cursor); }

    void capture_mouse(uint64_t hitbox_id) override {
        captured_id = hitbox_id;
        plat->set_capture(true);
    }

    void release_mouse() override {
        captured_id = 0;
        plat->set_capture(false);
    }

    uint64_t captured_hitbox() const override { return captured_id; }
    uint64_t focused_id() const override { return focused_id_val; }

    void set_pointer_lock(bool locked) override {
        local_pointer_locked_ = locked;
        if (plat) plat->set_pointer_lock(locked);
    }
    bool is_pointer_locked() const override {
        return plat ? plat->is_pointer_locked() : local_pointer_locked_;
    }
    void* native_window_handle() const override {
        return plat ? plat->native_handle() : nullptr;
    }
    Rect outer_bounds_px() const override {
        return plat ? plat->outer_bounds_px() : Window::outer_bounds_px();
    }
    void set_outer_position_px(int screen_x, int screen_y) override {
        if (plat) plat->set_outer_position_px(screen_x, screen_y);
    }
    void bring_to_front() override {
        if (plat) plat->bring_to_front();
    }
    void* sync_child_viewport_surface(uint64_t elem_id, Rect bounds_dip, bool visible) override {
        if (!plat || elem_id == 0) return nullptr;
        auto& slot = child_viewports[elem_id];
        if (!slot.handle) {
            slot.handle = plat->create_child_viewport_surface(bounds_dip);
            slot.last_bounds = bounds_dip;
            slot.visible = true;
        }
        if (slot.handle) {
            const bool changed = (slot.visible != visible) ||
                std::fabs(slot.last_bounds.x - bounds_dip.x) > 0.05f ||
                std::fabs(slot.last_bounds.y - bounds_dip.y) > 0.05f ||
                std::fabs(slot.last_bounds.w - bounds_dip.w) > 0.05f ||
                std::fabs(slot.last_bounds.h - bounds_dip.h) > 0.05f;
            if (changed) {
                plat->update_child_viewport_surface(slot.handle, bounds_dip, visible);
                slot.last_bounds = bounds_dip;
                slot.visible = visible;
            }
            slot.last_seen_frame = child_viewport_frame_gen;
        }
        return slot.handle;
    }
    void set_title(std::string_view title) override { if (plat) plat->set_title(title); }
    void set_min_size(int min_dip_w, int min_dip_h) override { if (plat) plat->set_min_size(min_dip_w, min_dip_h); }
    void set_max_size(int max_dip_w, int max_dip_h) override { if (plat) plat->set_max_size(max_dip_w, max_dip_h); }
    bool is_maximized() const override { return plat ? plat->is_maximized() : false; }
    bool is_window_focused() const override { return window_focused_val; }
    void set_window_icon_rgba8(int width, int height, const uint8_t* rgba8) override {
        if (plat) plat->set_window_icon_rgba8(width, height, rgba8);
    }
    void minimize_window() override { if (plat) plat->minimize(); }
    void toggle_maximize_window() override { if (plat) plat->toggle_maximize(); }
    void start_window_drag() override { if (plat) plat->start_system_move(); }
    std::vector<MonitorInfo> monitors() const override {
        return plat ? plat->monitors() : Window::monitors();
    }
    std::vector<AccessibilityNode> accessibility_tree() const override {
        return build_accessibility_tree(hitboxes, focused_id_val);
    }

    bool register_font_bytes(const uint8_t* data, size_t size, std::string alias) override {
        if (!font_rasterizer) return false;
        bool ok = font_rasterizer->register_font_bytes(data, size, std::move(alias));
        if (ok) {
            if (glyph_cache) glyph_cache->clear();
            needs_redraw = true;
        }
        return ok;
    }

    void set_text_input_rect(Rect cursor_dip) override {
        local_ime_rect_ = cursor_dip;
        if (plat) plat->set_text_input_rect(cursor_dip);
    }

    void register_text_input_handler(uint64_t focus_id, TextInputHandler* handler) override {
        if (focus_id != 0 && handler != nullptr) {
            frame_input_handlers[focus_id] = handler;
        }
    }

    TextInputHandler* resolve_input_handler(uint64_t target_id) const {
        if (target_id == 0) return nullptr;
        auto it = frame_input_handlers.find(target_id);
        if (it != frame_input_handlers.end() && it->second != nullptr) {
            return it->second;
        }
        if (const Hitbox* hb = hitboxes.find_by_id(target_id)) {
            return hb->text_input_handler;
        }
        return nullptr;
    }

    TextInputHandler* active_text_input_handler() const override {
        return resolve_input_handler(focused_id_val);
    }

    void sync_active_text_input_caret_rect() {
        TextInputHandler* handler = active_text_input_handler();
        if (!handler || !handler->accepts_text_input()) return;
        TextRange query_range{0, 0};
        if (auto marked = handler->marked_text_range()) {
            query_range = *marked;
        } else if (auto sel = handler->selected_text_range()) {
            query_range = {sel->head(), sel->head()};
        }
        if (auto rect = handler->bounds_for_range(query_range)) {
            set_text_input_rect(*rect);
        }
    }

    void apply_focus_change(uint64_t new_id, bool keyboard_visible) {
        if (focused_id_val == new_id) {
            focus_visible_val = keyboard_visible;
            return;
        }
        uint64_t old_id = focused_id_val;
        focused_id_val = new_id;
        focus_visible_val = keyboard_visible;

        if (old_id != 0) {
            if (TextInputHandler* old_handler = resolve_input_handler(old_id)) {
                if (old_handler->marked_text_range().has_value()) {
                    old_handler->unmark_text(*this);
                }
            }
            if (const Hitbox* old_hb = hitboxes.find_by_id(old_id)) {
                if (old_hb->on_blur) old_hb->on_blur(*this);
            }
        }
        if (new_id != 0) {
            if (const Hitbox* new_hb = hitboxes.find_by_id(new_id)) {
                if (new_hb->on_focus) new_hb->on_focus(*this);
            }
        }
        needs_redraw = true;
    }

    void set_focus(uint64_t id) override {
        apply_focus_change(id, focus_visible_val);
    }

    void set_tablet_backend(TabletBackendMode mode) override {
        if (plat) plat->set_tablet_backend(mode);
    }

    TabletBackendMode tablet_backend() const override {
        return plat ? plat->tablet_backend() : TabletBackendMode::WindowsInk;
    }

    void request_redraw() override {
        if (!quit_requested) needs_redraw = true;
    }
    void quit() override {
        quit_requested = true;
        needs_redraw = false;
        if (plat) plat->close();
    }

    void drain_tasks() {
        if (drain_ui_tasks() > 0) {
            needs_redraw = true;
        }
    }

    TimerId set_timeout(uint32_t delay_ms, TimerCallback cb) override {
        if (!cb) return 0;
        TimerId id = next_timer_id++;
        auto dur = std::chrono::milliseconds(delay_ms);
        timers.push_back({id, std::chrono::steady_clock::now() + dur, dur, false, false, std::move(cb)});
        if (plat) plat->wake_event_loop();
        return id;
    }

    TimerId set_interval(uint32_t interval_ms, TimerCallback cb) override {
        if (!cb) return 0;
        TimerId id = next_timer_id++;
        auto dur = std::chrono::milliseconds(std::max<uint32_t>(1u, interval_ms));
        timers.push_back({id, std::chrono::steady_clock::now() + dur, dur, true, false, std::move(cb)});
        if (plat) plat->wake_event_loop();
        return id;
    }

    void cancel_timer(TimerId id) override {
        for (auto& t : timers) {
            if (t.id == id) t.cancelled = true;
        }
    }

    bool fire_due_timers() {
        if (timers.empty()) return false;
        const auto now = std::chrono::steady_clock::now();
        bool fired = false;
        // Index-based loop so callbacks can safely add or cancel timers
        for (size_t i = 0; i < timers.size(); ++i) {
            if (timers[i].cancelled || timers[i].next_fire > now) continue;
            auto cb = timers[i].callback;
            if (timers[i].repeating) {
                timers[i].next_fire = now + timers[i].interval;
            } else {
                timers[i].cancelled = true;
            }
            if (cb) {
                cb(*this);
                fired = true;
            }
        }
        timers.erase(
            std::remove_if(timers.begin(), timers.end(),
                           [](const ScheduledTimer& t) { return t.cancelled; }),
            timers.end());
        if (fired) needs_redraw = true;
        return fired;
    }

    int next_timer_wait_ms() const {
        if (timers.empty()) return -1;
        const auto now = std::chrono::steady_clock::now();
        int best_ms = -1;
        for (const auto& t : timers) {
            if (t.cancelled) continue;
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(t.next_fire - now).count();
            int clamped = rem <= 0 ? 0 : static_cast<int>(std::min<long long>(rem, 60000));
            if (best_ms < 0 || clamped < best_ms) best_ms = clamped;
        }
        return best_ms;
    }

    void bind_key(KeyBinding binding) override { actions.bind_key(std::move(binding)); }
    void unbind_key(std::string_view keystrokes, std::string_view context_expr) override {
        actions.unbind_key(keystrokes, context_expr);
    }
    void on_action(std::string action_name, ActionHandler handler) override {
        actions.on_action(std::move(action_name), std::move(handler));
    }
    bool dispatch_action(std::string_view action_name) override {
        bool ok = actions.dispatch_action(action_name, *this);
        if (ok) needs_redraw = true;
        return ok;
    }
    bool has_pending_key_chords() const override { return actions.has_pending_chords(); }
    std::string format_pending_key_chords() const override { return actions.format_pending_chords(); }
    void reset_pending_key_chords() override { actions.reset_pending_chords(); }
    ExternalDragResult start_external_file_drag(const FileDragOptions& drag) override {
        if (!plat || !drag.valid()) return ExternalDragResult::Unsupported;
        if (captured_id != 0) release_mouse();
        pressed_id = 0;
        ExternalDragResult res = plat->start_external_file_drag(drag);
        needs_redraw = true;
        return res;
    }
    void set_menus(std::vector<MenuSpec> menus) override {
        if (!plat) return;
        plat->set_system_menus(menus, [this](std::string_view action_name) {
            dispatch_action(action_name);
        });
    }

    void on_file_drop(FileDropHandler handler) override { file_drop_fn = std::move(handler); }
    void on_device_lost(DeviceLostHandler handler) override { device_lost_fn = std::move(handler); }
    void on_close_requested(CloseRequestHandler handler) override { close_requested_fn = std::move(handler); }
    void on_window_focus(WindowFocusHandler handler) override { window_focus_fn = std::move(handler); }
    std::string clipboard_text() const override { return plat->clipboard_text(); }
    void set_clipboard_text(std::string_view text) override { plat->set_clipboard_text(text); }
    std::optional<ClipboardImage> clipboard_image_rgba8() const override {
        return plat ? plat->clipboard_image_rgba8() : std::nullopt;
    }
    bool set_clipboard_image_rgba8(int width, int height, const uint8_t* rgba8) const override {
        return plat ? plat->set_clipboard_image_rgba8(width, height, rgba8) : false;
    }
    std::optional<std::string> open_file_dialog(const FileDialogOptions& opts_dlg) const override {
        return plat->open_file_dialog(opts_dlg);
    }
    std::vector<std::string> open_files_dialog(const FileDialogOptions& opts_dlg) const override {
        return plat->open_files_dialog(opts_dlg);
    }
    std::optional<std::string> open_folder_dialog(const FileDialogOptions& opts_dlg) const override {
        return plat->open_folder_dialog(opts_dlg);
    }
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts_dlg) const override {
        return plat->save_file_dialog(opts_dlg);
    }

    bool init_backends() {
        renderer = create_platform_renderer(*plat, opts.backend, opts.shared_device);
        if (!renderer) {
            last_status = Status::error(StatusCode::GraphicsError, "Failed to initialize any renderer backend");
            log(LogLevel::Error, last_status.message);
            return false;
        }
        renderer->gpu().set_device_epoch(current_device_epoch);
        log(LogLevel::Info, std::string("Renderer initialized: ") + renderer->gpu().backend_name());
        font_rasterizer = create_platform_font_rasterizer();
        if (font_rasterizer) {
            glyph_cache = std::make_unique<GlyphCache>(*font_rasterizer, renderer->gpu(), 1024);
        } else {
            log(LogLevel::Warning, "No platform font rasterizer available; text rendering disabled");
        }
        vector_cache = std::make_unique<VectorCache>(renderer->gpu(), 128);
        image_cache_ptr = std::make_unique<ImageCache>(renderer->gpu());
        last_status = Status::Ok();
        return true;
    }

    void handle_device_lost(const Status& err) {
        last_status = err;
        log(LogLevel::Warning, "GPU device lost; degrading cleanly to Software backend");
        if (renderer && renderer->gpu().backend_kind() == GpuBackendKind::Software) return;

        glyph_cache.reset();
        vector_cache.reset();
        auto soft = create_platform_renderer(*plat, PreferredBackend::Software);
        if (!soft) {
            last_status = Status::error(StatusCode::GraphicsError, "Fallback to Software backend failed");
            log(LogLevel::Error, last_status.message);
            return;
        }
        ++current_device_epoch;
        // Cached display-list slices may reference texture handles from the lost device epoch.
        view_registry_.mark_all_dirty();
        soft->gpu().set_device_epoch(current_device_epoch);
        renderer = std::move(soft);
        if (font_rasterizer) {
            glyph_cache = std::make_unique<GlyphCache>(*font_rasterizer, renderer->gpu(), 1024);
        }
        vector_cache = std::make_unique<VectorCache>(renderer->gpu(), 128);
        image_cache_ptr = std::make_unique<ImageCache>(renderer->gpu());
        if (device_lost_fn) {
            device_lost_fn(*this);
        }
        needs_redraw = true;
        log(LogLevel::Info, std::string("Recovered with backend: ") + renderer->gpu().backend_name());
    }

    std::vector<KeyContext> resolve_active_key_context_chain() const {
        if (focused_id_val != 0) {
            if (const Hitbox* fhb = hitboxes.find_by_id(focused_id_val)) {
                if (!fhb->key_context_chain.empty()) return fhb->key_context_chain;
                if (!fhb->key_context.empty()) return {fhb->key_context};
            }
        }
        std::vector<const Hitbox*> stack;
        hitboxes.hits_at(mouse_pos, stack);
        for (const Hitbox* hb : stack) {
            if (!hb->key_context_chain.empty()) return hb->key_context_chain;
            if (!hb->key_context.empty()) return {hb->key_context};
        }
        return {};
    }

    uint32_t update_click_streak(Vec2 pos, MouseButton btn) {
        auto now = std::chrono::steady_clock::now();
        float dx = pos.x - last_click_pos.x;
        float dy = pos.y - last_click_pos.y;
        auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_click_time).count();
        if (click_streak > 0 && btn == last_click_button && elapsed_ms <= 400 && (dx * dx + dy * dy) <= 36.0f) {
            ++click_streak;
        } else {
            click_streak = 1;
        }
        last_click_time = now;
        last_click_pos = pos;
        last_click_button = btn;
        return click_streak;
    }

    PlatformWindowCallbacks make_callbacks() {
        PlatformWindowCallbacks cbs{};
        cbs.on_resize = [this](int pw, int ph, float new_dpi) {
            if (renderer) renderer->resize(pw, ph);
            if (std::abs(new_dpi - last_dpi_scale) > 0.001f) {
                if (glyph_cache) glyph_cache->clear();
                if (vector_cache) vector_cache->clear();
                last_dpi_scale = new_dpi;
            }
            needs_redraw = true;
        };
        cbs.on_paint = [this]() {
            render_frame();
        };
        cbs.on_wake = [this]() {
            drain_tasks();
            if (plat->is_embedded() && needs_redraw) plat->invalidate();
        };
        cbs.on_file_drop = [this](std::vector<std::string> paths) {
            if (file_drop_fn) file_drop_fn(paths, *this);
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_window_control_test = [this](Vec2 dip_pos) -> WindowControlArea {
            if (const Hitbox* top = hitboxes.top_hit(dip_pos)) {
                return top->window_control;
            }
            return WindowControlArea::None;
        };
        cbs.on_window_focus = [this](bool active) {
            window_focused_val = active;
            if (!active) {
                if (captured_id != 0) release_mouse();
                pressed_id = 0;
            }
            if (window_focus_fn) window_focus_fn(active, *this);
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_close_requested = [this]() -> bool {
            if (close_requested_fn) return close_requested_fn(*this);
            return true;
        };
        cbs.on_mouse_down = [this](MouseDownEvent& ev) {
            mouse_pos = ev.position;
            pressed_id = 0;
            ev.click_count = update_click_streak(ev.position, ev.button);

            if (ev.button == MouseButton::Left) {
                drag_controller_.handle_mouse_down(ev.position, ev.mods, hitboxes);
            }

            std::vector<const Hitbox*> stack;
            hitboxes.hits_at(ev.position, stack);

            if (!stack.empty()) {
                ev.phase = EventPhase::Capture;
                for (int i = static_cast<int>(stack.size()) - 1; i >= 0; --i) {
                    const Hitbox* hb = stack[static_cast<size_t>(i)];
                    if (hb->on_mouse_down_capture) {
                        hb->on_mouse_down_capture(ev);
                        if (ev.handled) break;
                    }
                }

                uint64_t next_focus = 0;
                for (const Hitbox* hb : stack) {
                    if (ev.button == MouseButton::Left && pressed_id == 0 &&
                        (hb->on_click || hb->on_mouse_down || hb->on_pointer || hb->is_click_focusable())) {
                        pressed_id = hb->id;
                    }
                    if (ev.button == MouseButton::Left && next_focus == 0 && hb->is_click_focusable() && hb->id != 0) {
                        next_focus = hb->id;
                    }
                }

                if (!ev.handled && ev.button == MouseButton::Left) {
                    const Hitbox* top_hb = stack.front();
                    if (top_hb->window_control == WindowControlArea::Drag && !top_hb->on_click && !top_hb->on_mouse_down) {
                        if (ev.click_count == 2) {
                            plat->toggle_maximize();
                        } else {
                            plat->start_system_move();
                        }
                        ev.handled = true;
                    }
                }
                if (!ev.handled) {
                    ev.phase = EventPhase::Bubble;
                    for (const Hitbox* hb : stack) {
                        if (hb->on_pointer) {
                            PointerEvent pe{};
                            pe.pointer_id = 0;
                            pe.pointer_type = PointerType::Mouse;
                            pe.action = PointerAction::Down;
                            pe.is_primary = true;
                            pe.button = ev.button;
                            pe.buttons_mask = (ev.button == MouseButton::Left) ? pointer_buttons::Left
                                            : (ev.button == MouseButton::Right) ? pointer_buttons::Right : pointer_buttons::Middle;
                            pe.sample.position = ev.position;
                            pe.sample.pressure = 1.0f;
                            pe.coalesced.push_back(pe.sample);
                            pe.mods = ev.mods;
                            hb->on_pointer(pe);
                            ev.handled = pe.handled;
                        }
                        if (!ev.handled && hb->on_mouse_down) {
                            hb->on_mouse_down(ev);
                        }
                        if (ev.handled || hb->on_click) break;
                    }
                }

                if (ev.button == MouseButton::Left) {
                    apply_focus_change(next_focus, false);
                }
            } else if (ev.button == MouseButton::Left) {
                apply_focus_change(0, false);
            }
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_mouse_move = [this](MouseMoveEvent& ev) {
            mouse_pos = ev.position;
            bool handler_fired = false;

            if (drag_controller_.handle_mouse_move(ev.position, ev.left_down, ev.mods, hitboxes, *this)) {
                pressed_id = 0;
                plat->set_cursor(drag_controller_.hovered_drop_target_id() != 0 ? CursorKind::Hand : CursorKind::Default);
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
                return;
            }

            if (captured_id != 0) {
                if (const Hitbox* target = hitboxes.find_by_id(captured_id)) {
                    if (target->on_pointer) {
                        PointerEvent pe{};
                        pe.pointer_id = 0;
                        pe.pointer_type = PointerType::Mouse;
                        pe.action = PointerAction::Move;
                        pe.is_primary = true;
                        if (ev.left_down)   pe.buttons_mask |= pointer_buttons::Left;
                        if (ev.right_down)  pe.buttons_mask |= pointer_buttons::Right;
                        if (ev.middle_down) pe.buttons_mask |= pointer_buttons::Middle;
                        pe.sample.position = ev.position;
                        pe.sample.pressure = ev.left_down ? 1.0f : 0.0f;
                        pe.coalesced.push_back(pe.sample);
                        pe.mods = ev.mods;
                        target->on_pointer(pe);
                        ev.handled = pe.handled;
                        handler_fired = true;
                    }
                    if (!ev.handled && target->on_mouse_move) {
                        target->on_mouse_move(ev);
                        handler_fired = true;
                    }
                }
            } else {
                std::vector<const Hitbox*> stack;
                hitboxes.hits_at(ev.position, stack);
                for (const Hitbox* target : stack) {
                    if (target->on_pointer) {
                        PointerEvent pe{};
                        pe.pointer_id = 0;
                        pe.pointer_type = PointerType::Mouse;
                        pe.action = PointerAction::Move;
                        pe.is_primary = true;
                        if (ev.left_down)   pe.buttons_mask |= pointer_buttons::Left;
                        if (ev.right_down)  pe.buttons_mask |= pointer_buttons::Right;
                        if (ev.middle_down) pe.buttons_mask |= pointer_buttons::Middle;
                        pe.sample.position = ev.position;
                        pe.sample.pressure = ev.left_down ? 1.0f : 0.0f;
                        pe.coalesced.push_back(pe.sample);
                        pe.mods = ev.mods;
                        target->on_pointer(pe);
                        ev.handled = pe.handled;
                        handler_fired = true;
                    }
                    if (!ev.handled && target->on_mouse_move) {
                        target->on_mouse_move(ev);
                        handler_fired = true;
                    }
                    if (ev.handled) break;
                }
            }

            hitboxes.resolve_hover(mouse_pos, captured_id);
            const auto& curr_hovered = hitboxes.hovered_ids();
            const bool hover_changed = (curr_hovered != prev_hovered_ids);

            if (hover_changed) {
                for (uint64_t old_id : prev_hovered_ids) {
                    if (curr_hovered.find(old_id) == curr_hovered.end()) {
                        if (const Hitbox* h = hitboxes.find_by_id(old_id)) {
                            if (h->on_mouse_leave) h->on_mouse_leave();
                        }
                    }
                }
                for (uint64_t new_id : curr_hovered) {
                    if (prev_hovered_ids.find(new_id) == prev_hovered_ids.end()) {
                        if (const Hitbox* h = hitboxes.find_by_id(new_id)) {
                            if (h->on_mouse_enter) h->on_mouse_enter();
                        }
                    }
                }
                prev_hovered_ids = curr_hovered;
            }

            if (const Hitbox* active = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(mouse_pos)) {
                plat->set_cursor(active->cursor);
            } else {
                plat->set_cursor(CursorKind::Default);
            }

            if (hover_changed || captured_id != 0 || handler_fired) {
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
            }
        };
        cbs.on_mouse_up = [this](MouseUpEvent& ev) {
            mouse_pos = ev.position;
            if (ev.button == MouseButton::Left &&
                drag_controller_.handle_mouse_up(ev.position, ev.mods, hitboxes, *this)) {
                pressed_id = 0;
                if (captured_id != 0) release_mouse();
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
                return;
            }

            const Hitbox* target = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(ev.position);
            if (target) {
                if (target->on_pointer) {
                    PointerEvent pe{};
                    pe.pointer_id = 0;
                    pe.pointer_type = PointerType::Mouse;
                    pe.action = PointerAction::Up;
                    pe.is_primary = true;
                    pe.button = ev.button;
                    pe.sample.position = ev.position;
                    pe.sample.pressure = 0.0f;
                    pe.coalesced.push_back(pe.sample);
                    pe.mods = ev.mods;
                    target->on_pointer(pe);
                    ev.handled = pe.handled;
                }
                if (!ev.handled && target->on_mouse_up) target->on_mouse_up(ev);
            }

            if (ev.button == MouseButton::Left && pressed_id != 0) {
                std::vector<const Hitbox*> stack;
                hitboxes.hits_at(ev.position, stack);
                for (const Hitbox* hb : stack) {
                    if (hb->id == pressed_id && hb->on_click) {
                        ClickEvent ce{ev.position, ev.mods, false, std::max(1u, click_streak)};
                        hb->on_click(ce, *this);
                        break;
                    }
                }
            }
            pressed_id = 0;
            if (captured_id != 0) release_mouse();
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_pointer = [this](PointerEvent& ev) {
            Vec2 delta{};
            if (ev.is_primary) {
                delta = has_last_pointer_pos ? (ev.sample.position - last_pointer_pos) : Vec2{};
                last_pointer_pos = ev.sample.position;
                has_last_pointer_pos = true;
                mouse_pos = ev.sample.position;
            }

            std::vector<const Hitbox*> stack;
            if (captured_id != 0) {
                if (const Hitbox* cap = hitboxes.find_by_id(captured_id)) {
                    stack.push_back(cap);
                }
            } else {
                hitboxes.hits_at(ev.sample.position, stack);
            }

            for (const Hitbox* hb : stack) {
                if (hb->on_pointer) {
                    hb->on_pointer(ev);
                    if (ev.handled) break;
                }
            }

            if (ev.is_primary) {
                if (ev.action == PointerAction::Down) {
                    const uint32_t streak = update_click_streak(ev.sample.position, ev.button);
                    uint64_t next_focus = 0;
                    uint64_t next_pressed = 0;
                    for (const Hitbox* hb : stack) {
                        if (ev.button == MouseButton::Left && next_pressed == 0 &&
                            (hb->on_click || hb->on_mouse_down || hb->on_pointer || hb->is_click_focusable())) {
                            next_pressed = hb->id;
                        }
                        if (ev.button == MouseButton::Left && next_focus == 0 &&
                            hb->is_click_focusable() && hb->id != 0) {
                            next_focus = hb->id;
                        }
                    }
                    pressed_id = next_pressed;
                    if (ev.button == MouseButton::Left) {
                        apply_focus_change(next_focus, false);
                    }

                    if (!ev.handled) {
                        if (ev.button == MouseButton::Left) {
                            drag_controller_.handle_mouse_down(ev.sample.position, ev.mods, hitboxes);
                        }
                        MouseDownEvent me{ev.sample.position, ev.button, ev.mods, streak, false, EventPhase::Capture};
                        for (int i = static_cast<int>(stack.size()) - 1; i >= 0; --i) {
                            const Hitbox* hb = stack[static_cast<size_t>(i)];
                            if (hb->on_mouse_down_capture) {
                                hb->on_mouse_down_capture(me);
                                if (me.handled) break;
                            }
                        }
                        if (!me.handled && ev.button == MouseButton::Left && !stack.empty()) {
                            const Hitbox* top_hb = stack.front();
                            if (top_hb->window_control == WindowControlArea::Drag &&
                                !top_hb->on_click && !top_hb->on_mouse_down) {
                                if (streak == 2) plat->toggle_maximize();
                                else plat->start_system_move();
                                me.handled = true;
                            }
                        }
                        if (!me.handled) {
                            me.phase = EventPhase::Bubble;
                            for (const Hitbox* hb : stack) {
                                if (hb->on_mouse_down) {
                                    hb->on_mouse_down(me);
                                }
                                if (me.handled || hb->on_click) break;
                            }
                        }
                    }
                } else if (ev.action == PointerAction::Move) {
                    const bool left_down = (ev.buttons_mask & pointer_buttons::Left) != 0;
                    if (!ev.handled &&
                        drag_controller_.handle_mouse_move(ev.sample.position, left_down, ev.mods, hitboxes, *this)) {
                        pressed_id = 0;
                        plat->set_cursor(drag_controller_.hovered_drop_target_id() != 0 ? CursorKind::Hand : CursorKind::Default);
                        needs_redraw = true;
                        if (plat->is_embedded()) plat->invalidate();
                        return;
                    }
                    if (!ev.handled) {
                        MouseMoveEvent me{};
                        me.position = ev.sample.position;
                        me.delta = delta;
                        me.left_down = left_down;
                        me.right_down = (ev.buttons_mask & pointer_buttons::Right) != 0;
                        me.middle_down = (ev.buttons_mask & pointer_buttons::Middle) != 0;
                        me.mods = ev.mods;
                        for (const Hitbox* hb : stack) {
                            if (hb->on_mouse_move) {
                                hb->on_mouse_move(me);
                                if (me.handled) break;
                            }
                        }
                    }
                } else if (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel) {
                    if (!ev.handled && ev.action == PointerAction::Up && ev.button == MouseButton::Left &&
                        drag_controller_.handle_mouse_up(ev.sample.position, ev.mods, hitboxes, *this)) {
                        pressed_id = 0;
                        if (captured_id != 0) release_mouse();
                        needs_redraw = true;
                        if (plat->is_embedded()) plat->invalidate();
                        return;
                    }
                    if (!ev.handled) {
                        MouseUpEvent me{ev.sample.position, ev.button, ev.mods, false};
                        for (const Hitbox* hb : stack) {
                            if (hb->on_mouse_up) {
                                hb->on_mouse_up(me);
                                if (me.handled) break;
                            }
                        }
                        if (ev.action == PointerAction::Up && ev.button == MouseButton::Left && pressed_id != 0) {
                            std::vector<const Hitbox*> release_stack;
                            hitboxes.hits_at(ev.sample.position, release_stack);
                            for (const Hitbox* hb : release_stack) {
                                if (hb->id == pressed_id && hb->on_click) {
                                    ClickEvent ce{ev.sample.position, ev.mods, false, std::max(1u, click_streak)};
                                    hb->on_click(ce, *this);
                                    break;
                                }
                            }
                        }
                    }
                    pressed_id = 0;
                    if (captured_id != 0) release_mouse();
                }

                // Keep hover highlights, enter/leave callbacks, and cursor feedback synchronized with stylus motion.
                hitboxes.resolve_hover(mouse_pos, captured_id);
                const auto& curr_hovered = hitboxes.hovered_ids();
                if (curr_hovered != prev_hovered_ids) {
                    for (uint64_t old_id : prev_hovered_ids) {
                        if (curr_hovered.find(old_id) == curr_hovered.end()) {
                            if (const Hitbox* h = hitboxes.find_by_id(old_id)) {
                                if (h->on_mouse_leave) h->on_mouse_leave();
                            }
                        }
                    }
                    for (uint64_t new_id : curr_hovered) {
                        if (prev_hovered_ids.find(new_id) == prev_hovered_ids.end()) {
                            if (const Hitbox* h = hitboxes.find_by_id(new_id)) {
                                if (h->on_mouse_enter) h->on_mouse_enter();
                            }
                        }
                    }
                    prev_hovered_ids = curr_hovered;
                }
                if (const Hitbox* active = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(mouse_pos)) {
                    plat->set_cursor(active->cursor);
                } else {
                    plat->set_cursor(CursorKind::Default);
                }
            } else if (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel) {
                if (captured_id != 0) release_mouse();
            }

            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_mouse_wheel = [this](MouseWheelEvent& ev) {
            mouse_pos = ev.position;
            std::vector<const Hitbox*> stack;
            hitboxes.hits_at(ev.position, stack);
            if (stack.empty()) return;

            bool fired = false;
            ev.phase = EventPhase::Capture;
            for (int i = static_cast<int>(stack.size()) - 1; i >= 0; --i) {
                const Hitbox* hb = stack[static_cast<size_t>(i)];
                if (hb->on_mouse_wheel_capture) {
                    hb->on_mouse_wheel_capture(ev);
                    fired = true;
                    if (ev.handled) break;
                }
            }
            if (!ev.handled) {
                ev.phase = EventPhase::Bubble;
                for (const Hitbox* hb : stack) {
                    if (hb->on_mouse_wheel) {
                        hb->on_mouse_wheel(ev);
                        fired = true;
                        if (ev.handled) break;
                    }
                }
            }
            if (fired) {
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
            }
        };
        cbs.on_key = [this](KeyEvent& ev) {
            if (ev.pressed && ev.key_code == key::Escape) {
                if (drag_controller_.is_dragging()) {
                    drag_controller_.cancel();
                    needs_redraw = true;
                    if (plat->is_embedded()) plat->invalidate();
                    return;
                }
                if (!actions.has_pending_chords()) {
                    if (const Hitbox* dh = hitboxes.top_dismiss_hit()) {
                        dh->on_dismiss();
                        needs_redraw = true;
                        if (plat->is_embedded()) plat->invalidate();
                        return;
                    }
                }
            }
            if (focused_id_val != 0) {
                std::vector<const Hitbox*> chain;
                hitboxes.ancestor_chain(focused_id_val, chain);

                ev.phase = EventPhase::Capture;
                for (size_t i = 0; i < chain.size(); ++i) {
                    if (chain[i]->on_key_capture) {
                        chain[i]->on_key_capture(ev, *this);
                        if (ev.handled) {
                            needs_redraw = true;
                            if (plat->is_embedded()) plat->invalidate();
                            return;
                        }
                    }
                }

                ev.phase = EventPhase::Bubble;
                for (int i = static_cast<int>(chain.size()) - 1; i >= 0; --i) {
                    const Hitbox* hb = chain[static_cast<size_t>(i)];
                    if (hb->on_key) {
                        hb->on_key(ev, *this);
                        if (ev.handled) {
                            needs_redraw = true;
                            if (plat->is_embedded()) plat->invalidate();
                            return;
                        }
                    }
                }
            }
            if (!ev.pressed) return;
            if (actions.handle_key_chain(ev, *this, resolve_active_key_context_chain())) {
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
                return;
            }
            if (ev.key_code == key::Tab) {
                uint64_t next_id = hitboxes.next_focus_id(focused_id_val, ev.mods.shift);
                apply_focus_change(next_id, next_id != 0);
                if (plat->is_embedded()) plat->invalidate();
                return;
            }
            if ((ev.key_code == key::Enter || ev.key_code == key::Space) && focused_id_val != 0) {
                if (const Hitbox* hb = hitboxes.find_by_id(focused_id_val)) {
                    if (hb->on_click) {
                        ClickEvent ce{{hb->bounds.x, hb->bounds.y}, ev.mods, true, 1};
                        hb->on_click(ce, *this);
                        needs_redraw = true;
                        if (plat->is_embedded()) plat->invalidate();
                    }
                }
            }
        };
        cbs.on_text_input = [this](TextInputEvent& ev) {
            if (focused_id_val != 0) {
                if (const Hitbox* hb = hitboxes.find_by_id(focused_id_val)) {
                    if (hb->on_text_input) {
                        hb->on_text_input(ev, *this);
                        if (ev.handled) {
                            needs_redraw = true;
                            if (plat->is_embedded()) plat->invalidate();
                            return;
                        }
                    }
                }
                if (TextInputHandler* handler = active_text_input_handler()) {
                    if (handler->accepts_text_input() && ev.codepoint >= 0x20u && ev.codepoint != 0x7Fu) {
                        std::string encoded = utf8_encode_codepoint(ev.codepoint);
                        if (!encoded.empty()) {
                            handler->replace_text_in_range(std::nullopt, encoded, *this);
                            ev.handled = true;
                            needs_redraw = true;
                            if (plat->is_embedded()) plat->invalidate();
                        }
                    }
                }
            }
        };
        cbs.on_ime_composition = [this](ImeCompositionEvent& ev) {
            if (focused_id_val != 0) {
                if (const Hitbox* hb = hitboxes.find_by_id(focused_id_val)) {
                    if (hb->on_ime_composition) {
                        hb->on_ime_composition(ev, *this);
                        if (ev.handled) {
                            needs_redraw = true;
                            if (plat->is_embedded()) plat->invalidate();
                            return;
                        }
                    }
                }
                if (TextInputHandler* handler = active_text_input_handler()) {
                    if (handler->accepts_text_input()) {
                        if (ev.canceled) {
                            if (handler->marked_text_range().has_value()) {
                                handler->replace_text_in_range(std::nullopt, "", *this);
                            }
                        } else if (ev.committed) {
                            handler->replace_text_in_range(std::nullopt, ev.committed_text, *this);
                        } else if (!ev.preedit_text.empty()) {
                            handler->replace_and_mark_text_in_range(
                                std::nullopt,
                                ev.preedit_text,
                                TextRange{ev.selection_start, ev.selection_end},
                                *this);
                        } else if (handler->marked_text_range().has_value()) {
                            handler->replace_text_in_range(std::nullopt, "", *this);
                        }
                        ev.handled = true;
                        sync_active_text_input_caret_rect();
                        needs_redraw = true;
                        if (plat->is_embedded()) plat->invalidate();
                    }
                }
            }
        };
        cbs.text_input.has_active_handler = [this]() -> bool {
            return active_text_input_handler() != nullptr;
        };
        cbs.text_input.accepts_text_input = [this]() -> bool {
            TextInputHandler* h = active_text_input_handler();
            return h != nullptr && h->accepts_text_input();
        };
        cbs.text_input.text_byte_length = [this]() -> size_t {
            TextInputHandler* h = active_text_input_handler();
            return h ? h->text_byte_length() : 0;
        };
        cbs.text_input.text_for_range = [this](TextRange range, TextRange* adjusted) -> std::string {
            TextInputHandler* h = active_text_input_handler();
            return h ? h->text_for_range(range, adjusted) : std::string{};
        };
        cbs.text_input.selected_text_range = [this](bool ignore_disabled) -> std::optional<TextSelection> {
            TextInputHandler* h = active_text_input_handler();
            return h ? h->selected_text_range(ignore_disabled) : std::nullopt;
        };
        cbs.text_input.set_selected_text_range = [this](TextSelection sel) {
            if (TextInputHandler* h = active_text_input_handler()) {
                h->set_selected_text_range(sel, *this);
                sync_active_text_input_caret_rect();
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
            }
        };
        cbs.text_input.marked_text_range = [this]() -> std::optional<TextRange> {
            TextInputHandler* h = active_text_input_handler();
            return h ? h->marked_text_range() : std::nullopt;
        };
        cbs.text_input.replace_text_in_range = [this](std::optional<TextRange> rep, std::string_view text) {
            if (TextInputHandler* h = active_text_input_handler()) {
                h->replace_text_in_range(rep, text, *this);
                sync_active_text_input_caret_rect();
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
            }
        };
        cbs.text_input.replace_and_mark_text_in_range = [this](std::optional<TextRange> rep,
                                                               std::string_view text,
                                                               std::optional<TextRange> sel_sub) {
            if (TextInputHandler* h = active_text_input_handler()) {
                h->replace_and_mark_text_in_range(rep, text, sel_sub, *this);
                sync_active_text_input_caret_rect();
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
            }
        };
        cbs.text_input.unmark_text = [this]() {
            if (TextInputHandler* h = active_text_input_handler()) {
                h->unmark_text(*this);
                sync_active_text_input_caret_rect();
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
            }
        };
        cbs.text_input.bounds_for_range = [this](TextRange range) -> std::optional<Rect> {
            TextInputHandler* h = active_text_input_handler();
            return h ? h->bounds_for_range(range) : std::nullopt;
        };
        cbs.text_input.character_index_for_point = [this](Vec2 pt) -> std::optional<size_t> {
            TextInputHandler* h = active_text_input_handler();
            return h ? h->character_index_for_point(pt) : std::nullopt;
        };
        return cbs;
    }

    void build_and_record_scene(float dt) {
        Size vp = viewport_size();
        frame_arena_.reset();
        ++child_viewport_frame_gen;
        state_store_.begin_frame();
        if (glyph_cache) glyph_cache->begin_frame();

        {
            ElementPtr root = render_fn(*this);
            if (!root) {
                state_store_.end_frame();
                return;
            }

            layout.clear();
            layout.set_root_font_size(root_font_size());
            LayoutContext lcx{layout, glyph_cache.get(), plat->dpi_scale(), image_cache_ptr.get(), root_font_size()};
            LayoutNodeId root_id = root->request_layout(kInvalidLayoutNode, lcx);
            layout.compute(root_id, vp);

            hitboxes.clear();
            frame_input_handlers.clear();
            deferred_queue.clear();
            Rect vp_rect{0.0f, 0.0f, vp.width, vp.height};
            PrepaintContext pcx{
                layout,
                hitboxes,
                mouse_pos,
                captured_id,
                focused_id_val,
                focus_visible_val,
                vp_rect,
                {0.0f, 0.0f},
                glyph_cache.get(),
                plat->dpi_scale(),
                0,
                {},
                &deferred_queue,
                vp_rect
            };
            root->prepaint(layout.bounds(root_id), *this, pcx);
            pcx.flush_deferred(*this);
            sync_active_text_input_caret_rect();

            hitboxes.resolve_hover(mouse_pos, captured_id);
            prev_hovered_ids = hitboxes.hovered_ids();

            if (drag_controller_.is_dragging()) {
                plat->set_cursor(drag_controller_.hovered_drop_target_id() != 0 ? CursorKind::Hand : CursorKind::Default);
            } else if (const Hitbox* active = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(mouse_pos)) {
                plat->set_cursor(active->cursor);
            } else {
                plat->set_cursor(CursorKind::Default);
            }

            transitions.begin_frame();
            scene.clear(vp_rect);
            PaintContext paint_cx{
                layout,
                renderer->gpu(),
                plat->dpi_scale(),
                mouse_pos,
                dt,
                &transitions,
                glyph_cache.get(),
                {0.0f, 0.0f},
                &hitboxes,
                &deferred_queue,
                drag_controller_.hovered_drop_target_id(),
                vector_cache.get(),
                image_cache_ptr.get()
            };
            root->paint(layout.bounds(root_id), scene, paint_cx);
            paint_cx.flush_deferred(scene);
            drag_controller_.paint_ghost(scene, glyph_cache.get(), plat->dpi_scale());
            transitions.end_frame();
        }

        if (plat && !child_viewports.empty()) {
            // Hide child swapchain surfaces whose host element was not visited in this frame
            // so inactive tab viewports do not remain visible above newly mounted UI panels.
            for (auto& kv : child_viewports) {
                auto& slot = kv.second;
                if (slot.handle && slot.visible && slot.last_seen_frame != child_viewport_frame_gen) {
                    plat->update_child_viewport_surface(slot.handle, slot.last_bounds, false);
                    slot.visible = false;
                }
            }
        }
        state_store_.end_frame();
    }

    void render_frame() {
        if (quit_requested || !render_fn || !renderer || !plat) return;
        drain_tasks();
        needs_redraw = false;

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - last_frame_time).count();
        last_frame_time = now;
        dt = std::clamp(dt, 0.0005f, 0.05f);

        build_and_record_scene(dt);

        renderer->render(scene, opts.clear_color, plat->dpi_scale());
        Status present_st = renderer->present(opts.vsync);
        if (present_st.code == StatusCode::DeviceLost) {
            handle_device_lost(present_st);
            if (renderer) {
                build_and_record_scene(0.016f);
                renderer->render(scene, opts.clear_color, plat->dpi_scale());
                renderer->present(opts.vsync);
            }
        } else if (!present_st.ok()) {
            last_status = present_st;
            log(LogLevel::Error, present_st.message);
        }

        if (plat->is_embedded()) {
            plat->set_animation_timer(transitions.has_active_animations() || needs_redraw);
        }
    }
};

UiSurface::UiSurface() : impl_(std::make_unique<Impl>()) {}
UiSurface::~UiSurface() = default;

bool UiSurface::create_standalone(const WindowOptions& options, RenderRootFn render_root) {
    impl_->opts = options;
    if (options.root_font_size > 0.0f) {
        impl_->set_root_font_size(options.root_font_size);
    }
    if (options.background_executor) {
        impl_->set_background_executor(options.background_executor);
    }
    impl_->render_fn = std::move(render_root);
    impl_->plat = create_platform_window();
    if (impl_->plat) {
        impl_->plat->configure_window_style(options.decorations, options.kind, options.always_on_top);
        impl_->plat->configure_window_placement(options.initial_position_px, options.owner_native_window);
    }
    impl_->active_cbs = impl_->make_callbacks();
    if (!impl_->plat || !impl_->plat->create_toplevel(options.title, options.width, options.height, impl_->active_cbs)) {
        impl_->last_status = Status::error(StatusCode::PlatformError, "Failed to create top-level platform window");
        impl_->log(LogLevel::Error, impl_->last_status.message);
        return false;
    }
    impl_->last_dpi_scale = impl_->plat->dpi_scale();
    if (options.min_size.has_value()) {
        impl_->plat->set_min_size(static_cast<int>(options.min_size->width),
                                  static_cast<int>(options.min_size->height));
    }
    if (options.max_size.has_value()) {
        impl_->plat->set_max_size(static_cast<int>(options.max_size->width),
                                  static_cast<int>(options.max_size->height));
    }
    const TabletBackendMode effective_tablet =
        (options.tablet_backend != TabletBackendMode::WindowsInk)
            ? options.tablet_backend
            : (options.enable_wintab ? TabletBackendMode::WinTab : TabletBackendMode::WindowsInk);
    if (effective_tablet != TabletBackendMode::WindowsInk) {
        impl_->plat->set_tablet_backend(effective_tablet);
    }
    if (!impl_->init_backends()) return false;
    if (options.visible) {
        impl_->plat->show();
    }
    impl_->render_frame();
    return true;
}

bool UiSurface::attach_to_parent(void* native_parent, const WindowOptions& options, RenderRootFn render_root) {
    impl_->opts = options;
    if (options.root_font_size > 0.0f) {
        impl_->set_root_font_size(options.root_font_size);
    }
    if (options.background_executor) {
        impl_->set_background_executor(options.background_executor);
    }
    impl_->render_fn = std::move(render_root);
    impl_->plat = create_platform_window();
    impl_->active_cbs = impl_->make_callbacks();
    if (!impl_->plat || !impl_->plat->create_embedded(native_parent, options.width, options.height, impl_->active_cbs)) {
        impl_->last_status = Status::error(StatusCode::PlatformError, "Failed to attach embedded platform window");
        impl_->log(LogLevel::Error, impl_->last_status.message);
        return false;
    }
    impl_->last_dpi_scale = impl_->plat->dpi_scale();
    if (options.min_size.has_value()) {
        impl_->plat->set_min_size(static_cast<int>(options.min_size->width),
                                  static_cast<int>(options.min_size->height));
    }
    if (options.max_size.has_value()) {
        impl_->plat->set_max_size(static_cast<int>(options.max_size->width),
                                  static_cast<int>(options.max_size->height));
    }
    const TabletBackendMode effective_tablet =
        (options.tablet_backend != TabletBackendMode::WindowsInk)
            ? options.tablet_backend
            : (options.enable_wintab ? TabletBackendMode::WinTab : TabletBackendMode::WindowsInk);
    if (effective_tablet != TabletBackendMode::WindowsInk) {
        impl_->plat->set_tablet_backend(effective_tablet);
    }
    if (!impl_->init_backends()) return false;
    impl_->render_frame();
    return true;
}

void UiSurface::show() {
    if (impl_ && impl_->plat) impl_->plat->show();
}

void UiSurface::resize_embedded(int dip_w, int dip_h) {
    if (impl_->plat) impl_->plat->set_bounds(dip_w, dip_h);
}

void UiSurface::drain_tasks() { impl_->drain_tasks(); }
void UiSurface::render_frame() { impl_->render_frame(); }

int UiSurface::run_loop() {
    if (!impl_->plat) return 1;
    auto tick = [this]() {
        if (!impl_->plat || !impl_->plat->is_open()) return;
        impl_->plat->pump_events();
        if (!impl_->plat->is_open()) return;
        impl_->drain_tasks();
        impl_->fire_due_timers();
        if (impl_->needs_redraw || impl_->transitions.has_active_animations()) {
            impl_->render_frame();
        }
    };
    if (impl_->plat->run_custom_loop(tick)) {
        return 0;
    }
    while (impl_->plat->is_open()) {
        impl_->plat->pump_events();
        if (!impl_->plat->is_open()) break;
        impl_->drain_tasks();
        impl_->fire_due_timers();
        if (impl_->needs_redraw || impl_->transitions.has_active_animations()) {
            impl_->render_frame();
        } else {
            int wait_ms = impl_->next_timer_wait_ms();
            if (wait_ms >= 0) {
                impl_->plat->wait_events_timeout(wait_ms);
            } else {
                impl_->plat->wait_events();
            }
        }
    }
    return 0;
}

bool UiSurface::is_open() const { return impl_->plat && impl_->plat->is_open(); }
bool UiSurface::needs_redraw() const { return !impl_->quit_requested && impl_->needs_redraw; }
bool UiSurface::has_active_animations() const { return !impl_->quit_requested && impl_->transitions.has_active_animations(); }
void UiSurface::pump_events() { if (impl_->plat) impl_->plat->pump_events(); }
void UiSurface::wait_events() { if (impl_->plat) impl_->plat->wait_events(); }
void UiSurface::wait_events_timeout(int timeout_ms) { if (impl_->plat) impl_->plat->wait_events_timeout(timeout_ms); }
bool UiSurface::fire_due_timers() { return impl_->fire_due_timers(); }
int UiSurface::next_timer_wait_ms() const { return impl_->next_timer_wait_ms(); }
void UiSurface::collect_poll_fds(std::vector<int>& out_fds) const {
    if (impl_->plat) impl_->plat->collect_poll_fds(out_fds);
}
bool UiSurface::run_custom_loop(std::function<void()> tick) {
    return impl_->plat ? impl_->plat->run_custom_loop(std::move(tick)) : false;
}
Status UiSurface::last_status() const { return impl_->last_status; }
std::shared_ptr<SharedGpuDevice> UiSurface::shared_gpu_device() const {
    return impl_->renderer ? impl_->renderer->gpu().shared_device() : nullptr;
}
Window* UiSurface::window() { return impl_.get(); }

void UiSurface::dispatch_key_event(KeyEvent ev) {
    if (impl_ && impl_->active_cbs.on_key) {
        impl_->active_cbs.on_key(ev);
    }
}

void UiSurface::dispatch_pointer_event(PointerEvent ev) {
    if (impl_ && impl_->active_cbs.on_pointer) {
        impl_->active_cbs.on_pointer(ev);
    }
}

UiSurface* App::open_window(const WindowOptions& options, RenderRootFn render_root) {
    WindowOptions eff_opts = options;
    if (share_gpu_device_ && !eff_opts.shared_device && shared_device_) {
        eff_opts.shared_device = shared_device_;
    }
    if (!eff_opts.background_executor) {
        eff_opts.background_executor = shared_background_executor();
    }
    auto surf = std::make_unique<UiSurface>();
    if (!surf->create_standalone(eff_opts, std::move(render_root))) {
        return nullptr;
    }
    if (share_gpu_device_ && !shared_device_) {
        shared_device_ = surf->shared_gpu_device();
    }
    UiSurface* ptr = surf.get();
    surfaces_.push_back(std::move(surf));
    return ptr;
}

UiSurface* App::open_floating_window(UiSurface& owner, WindowOptions options, RenderRootFn render_root) {
    if (!options.owner_native_window && owner.window()) {
        options.owner_native_window = owner.window()->native_window_handle();
    }
    if (options.kind == WindowKind::Normal) {
        options.kind = WindowKind::FloatingUtility;
    }
    if (!options.shared_device) {
        options.shared_device = owner.shared_gpu_device();
        if (!options.shared_device && share_gpu_device_) {
            options.shared_device = shared_device_;
        }
    }
    return open_window(options, std::move(render_root));
}

int App::run() {
    if (surfaces_.empty()) return 0;

    auto step_all = [this]() -> bool {
        // Index-based iteration avoids vector iterator invalidation when an input callback
        // opens a tear-off floating window during `pump_events()` or `drain_tasks()`.
        for (size_t i = 0; i < surfaces_.size(); ++i) {
            if (surfaces_[i] && surfaces_[i]->is_open()) {
                surfaces_[i]->pump_events();
            }
        }

        surfaces_.erase(
            std::remove_if(surfaces_.begin(), surfaces_.end(),
                           [](const std::unique_ptr<UiSurface>& s) { return !s || !s->is_open(); }),
            surfaces_.end());
        if (surfaces_.empty()) return false;

        bool any_active = false;
        for (size_t i = 0; i < surfaces_.size(); ++i) {
            auto& s = surfaces_[i];
            if (!s) continue;
            s->drain_tasks();
            s->fire_due_timers();
            if (s->needs_redraw() || s->has_active_animations()) {
                s->render_frame();
                if (s->has_active_animations() || s->needs_redraw()) any_active = true;
            }
        }
        return any_active;
    };

    if (surfaces_.front()->run_custom_loop([&]() { (void)step_all(); })) {
        return 0;
    }

    std::vector<int> fds;
    while (!surfaces_.empty()) {
        bool any_active = step_all();
        if (surfaces_.empty()) break;

        if (!any_active) {
            int min_timer_ms = -1;
            fds.clear();
            for (const auto& s : surfaces_) {
                s->collect_poll_fds(fds);
                int tw = s->next_timer_wait_ms();
                if (tw >= 0 && (min_timer_ms < 0 || tw < min_timer_ms)) {
                    min_timer_ms = tw;
                }
            }
#if defined(__unix__) || defined(__APPLE__)
            if (!fds.empty()) {
                std::vector<struct pollfd> pfds;
                pfds.reserve(fds.size());
                for (int fd : fds) {
                    if (fd >= 0) pfds.push_back({fd, POLLIN, 0});
                }
                if (!pfds.empty()) {
                    ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), min_timer_ms);
                    continue;
                }
            }
#endif
            if (min_timer_ms >= 0) {
                surfaces_.front()->wait_events_timeout(min_timer_ms);
            } else {
                surfaces_.front()->wait_events();
            }
        }
    }
    return 0;
}

int run_app(const WindowOptions& options, RenderRootFn render_root) {
    App app;
    if (!app.open_window(options, std::move(render_root))) {
        return 1;
    }
    return app.run();
}

} // namespace prismaui
