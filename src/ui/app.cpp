#include "prismaui/ui/app.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <vector>
#include "prismaui/core/animation.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/actions.h"
#include "prismaui/input/events.h"
#include "prismaui/layout/flexbox.h"
#include "prismaui/platform/platform_window.h"
#include "prismaui/text/glyph_cache.h"
#include "../gfx/renderer.h"
#include "../platform/platform_factory.h"

namespace pui {

struct UiSurface::Impl final : public Window {
    std::unique_ptr<PlatformWindow> plat;
    std::unique_ptr<Renderer> renderer;
    std::unique_ptr<FontRasterizer> font_rasterizer;
    std::unique_ptr<GlyphCache> glyph_cache;
    WindowOptions opts{};
    RenderRootFn render_fn;
    FileDropHandler file_drop_fn;

    LayoutTree layout;
    HitboxRegistry hitboxes;
    Scene scene;
    TransitionStore transitions;
    ActionRegistry actions;

    std::mutex task_mutex;
    std::vector<std::function<void()>> pending_tasks;

    Vec2 mouse_pos{};
    uint64_t captured_id = 0;
    uint64_t pressed_id = 0;
    uint64_t focused_id_val = 0;
    bool focus_visible_val = false;
    float last_dpi_scale = 1.0f;
    bool needs_redraw = true;
    Status last_status = Status::Ok();
    std::chrono::steady_clock::time_point last_frame_time = std::chrono::steady_clock::now();

    void log(LogLevel level, std::string_view message) const override {
        if (opts.log_callback) opts.log_callback(level, message);
    }

    Size viewport_size() const override {
        float s = plat->dpi_scale();
        return {static_cast<float>(plat->phys_width()) / s,
                static_cast<float>(plat->phys_height()) / s};
    }

    float dpi_scale() const override { return plat->dpi_scale(); }
    WindowAppearance appearance() const override { return plat->appearance(); }
    GpuContext& gpu() override { return renderer->gpu(); }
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
    void set_focus(uint64_t id) override { focused_id_val = id; needs_redraw = true; }
    void request_redraw() override { needs_redraw = true; }
    void quit() override { plat->close(); }

    void post_to_ui(std::function<void()> task) override {
        if (!task) return;
        {
            std::lock_guard<std::mutex> lock(task_mutex);
            pending_tasks.push_back(std::move(task));
        }
        if (plat) plat->wake_event_loop();
    }

    void drain_tasks() {
        std::vector<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(task_mutex);
            if (pending_tasks.empty()) return;
            batch.swap(pending_tasks);
        }
        for (auto& fn : batch) {
            if (fn) fn();
        }
        needs_redraw = true;
    }

    void bind_key(KeyBinding binding) override { actions.bind_key(std::move(binding)); }
    void on_action(std::string action_name, ActionHandler handler) override {
        actions.on_action(std::move(action_name), std::move(handler));
    }
    bool dispatch_action(std::string_view action_name) override {
        bool ok = actions.dispatch_action(action_name, *this);
        if (ok) needs_redraw = true;
        return ok;
    }

    void on_file_drop(FileDropHandler handler) override { file_drop_fn = std::move(handler); }
    std::string clipboard_text() const override { return plat->clipboard_text(); }
    void set_clipboard_text(std::string_view text) override { plat->set_clipboard_text(text); }
    std::optional<std::string> open_file_dialog(const FileDialogOptions& opts_dlg) const override {
        return plat->open_file_dialog(opts_dlg);
    }
    std::optional<std::string> save_file_dialog(const FileDialogOptions& opts_dlg) const override {
        return plat->save_file_dialog(opts_dlg);
    }

    bool init_backends() {
        renderer = create_platform_renderer(*plat, opts.backend);
        if (!renderer) {
            last_status = Status::error(StatusCode::GraphicsError, "Failed to initialize any renderer backend");
            log(LogLevel::Error, last_status.message);
            return false;
        }
        log(LogLevel::Info, std::string("Renderer initialized: ") + renderer->gpu().backend_name());
        font_rasterizer = create_platform_font_rasterizer();
        if (font_rasterizer) {
            glyph_cache = std::make_unique<GlyphCache>(*font_rasterizer, renderer->gpu(), 1024);
        } else {
            log(LogLevel::Warning, "No platform font rasterizer available; text rendering disabled");
        }
        last_status = Status::Ok();
        return true;
    }

    void handle_device_lost(const Status& err) {
        last_status = err;
        log(LogLevel::Warning, "GPU device lost; degrading cleanly to Software backend");
        if (renderer && renderer->gpu().backend_kind() == GpuBackendKind::Software) return;
        auto soft = create_platform_renderer(*plat, PreferredBackend::Software);
        if (!soft) {
            last_status = Status::error(StatusCode::GraphicsError, "Fallback to Software backend failed");
            log(LogLevel::Error, last_status.message);
            return;
        }
        renderer = std::move(soft);
        if (font_rasterizer) {
            glyph_cache = std::make_unique<GlyphCache>(*font_rasterizer, renderer->gpu(), 1024);
        }
        needs_redraw = true;
        log(LogLevel::Info, std::string("Recovered with backend: ") + renderer->gpu().backend_name());
    }

    PlatformWindowCallbacks make_callbacks() {
        PlatformWindowCallbacks cbs{};
        cbs.on_resize = [this](int pw, int ph, float new_dpi) {
            if (renderer) renderer->resize(pw, ph);
            if (glyph_cache && std::abs(new_dpi - last_dpi_scale) > 0.001f) {
                glyph_cache->clear();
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
        cbs.on_mouse_down = [this](MouseDownEvent& ev) {
            mouse_pos = ev.position;
            pressed_id = 0;
            if (const Hitbox* hb = hitboxes.top_hit(ev.position)) {
                if (ev.button == MouseButton::Left) {
                    pressed_id = hb->id;
                    if (hb->tab_stop && hb->id != 0) focused_id_val = hb->id;
                    else focused_id_val = 0;
                    focus_visible_val = false; // Mouse clicks never show keyboard focus ring
                }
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
                if (!ev.handled && hb->on_mouse_down) hb->on_mouse_down(ev);
            } else if (ev.button == MouseButton::Left) {
                focused_id_val = 0;
                focus_visible_val = false;
            }
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_mouse_move = [this](MouseMoveEvent& ev) {
            mouse_pos = ev.position;
            const Hitbox* target = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(ev.position);
            if (target) {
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
                }
                if (!ev.handled && target->on_mouse_move) target->on_mouse_move(ev);
            }
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_mouse_up = [this](MouseUpEvent& ev) {
            mouse_pos = ev.position;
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
                const Hitbox* top = hitboxes.top_hit(ev.position);
                if (top && top->id == pressed_id && top->on_click) {
                    ClickEvent ce{ev.position, ev.mods, false};
                    top->on_click(ce, *this);
                }
            }
            pressed_id = 0;
            if (captured_id != 0) release_mouse();
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_pointer = [this](PointerEvent& ev) {
            if (ev.is_primary) mouse_pos = ev.sample.position;
            const Hitbox* target = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(ev.sample.position);
            if (target && target->on_pointer) {
                target->on_pointer(ev);
            }
            // Fall through to standard mouse/click handlers for primary pen/touch on regular UI controls
            if (!ev.handled && ev.is_primary) {
                if (ev.action == PointerAction::Down) {
                    pressed_id = target ? target->id : 0;
                    if (target && target->tab_stop && target->id != 0) focused_id_val = target->id;
                    else focused_id_val = 0;
                    focus_visible_val = false;
                    if (target && target->on_mouse_down) {
                        MouseDownEvent me{ev.sample.position, ev.button, ev.mods, false};
                        target->on_mouse_down(me);
                    }
                } else if (ev.action == PointerAction::Move) {
                    if (target && target->on_mouse_move) {
                        MouseMoveEvent me{};
                        me.position = ev.sample.position;
                        me.left_down = (ev.buttons_mask & pointer_buttons::Left) != 0;
                        me.right_down = (ev.buttons_mask & pointer_buttons::Right) != 0;
                        me.middle_down = (ev.buttons_mask & pointer_buttons::Middle) != 0;
                        me.mods = ev.mods;
                        target->on_mouse_move(me);
                    }
                } else if (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel) {
                    if (target && target->on_mouse_up) {
                        MouseUpEvent me{ev.sample.position, ev.button, ev.mods, false};
                        target->on_mouse_up(me);
                    }
                    if (ev.action == PointerAction::Up && ev.button == MouseButton::Left && pressed_id != 0) {
                        const Hitbox* top = hitboxes.top_hit(ev.sample.position);
                        if (top && top->id == pressed_id && top->on_click) {
                            ClickEvent ce{ev.sample.position, ev.mods, false};
                            top->on_click(ce, *this);
                        }
                    }
                    pressed_id = 0;
                    if (captured_id != 0) release_mouse();
                }
            } else if (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel) {
                if (captured_id != 0) release_mouse();
            }
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_mouse_wheel = [this](MouseWheelEvent& ev) {
            mouse_pos = ev.position;
            if (const Hitbox* hb = hitboxes.top_wheel_hit(ev.position)) {
                hb->on_mouse_wheel(ev);
            }
            needs_redraw = true;
            if (plat->is_embedded()) plat->invalidate();
        };
        cbs.on_key = [this](KeyEvent& ev) {
            if (!ev.pressed) return;
            if (ev.key_code == key::Escape) {
                if (const Hitbox* dh = hitboxes.top_dismiss_hit()) {
                    dh->on_dismiss();
                    needs_redraw = true;
                    if (plat->is_embedded()) plat->invalidate();
                    return;
                }
            }
            if (focused_id_val != 0) {
                if (const Hitbox* hb = hitboxes.find_by_id(focused_id_val)) {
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
            if (actions.handle_key(ev, *this)) {
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
                return;
            }
            if (ev.key_code == key::Tab) {
                focused_id_val = hitboxes.next_focus_id(focused_id_val, ev.mods.shift);
                focus_visible_val = (focused_id_val != 0);
                needs_redraw = true;
                if (plat->is_embedded()) plat->invalidate();
                return;
            }
            if ((ev.key_code == key::Enter || ev.key_code == key::Space) && focused_id_val != 0) {
                if (const Hitbox* hb = hitboxes.find_by_id(focused_id_val)) {
                    if (hb->on_click) {
                        ClickEvent ce{{hb->bounds.x, hb->bounds.y}, ev.mods, true};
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
                        }
                    }
                }
            }
        };
        return cbs;
    }

    void render_frame() {
        if (!render_fn || !renderer || !plat) return;
        drain_tasks();
        needs_redraw = false;

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - last_frame_time).count();
        last_frame_time = now;
        dt = std::clamp(dt, 0.0005f, 0.05f);

        Size vp = viewport_size();
        ElementPtr root = render_fn(*this);
        if (!root) return;

        layout.clear();
        LayoutContext lcx{layout, glyph_cache.get(), plat->dpi_scale()};
        LayoutNodeId root_id = root->request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, vp);

        hitboxes.clear();
        Rect vp_rect{0.0f, 0.0f, vp.width, vp.height};
        PrepaintContext pcx{layout, hitboxes, mouse_pos, captured_id, focused_id_val, focus_visible_val, vp_rect, {0.0f, 0.0f}, glyph_cache.get(), plat->dpi_scale()};
        root->prepaint(layout.bounds(root_id), *this, pcx);

        if (const Hitbox* active = captured_id ? hitboxes.find_by_id(captured_id) : hitboxes.top_hit(mouse_pos)) {
            plat->set_cursor(active->cursor);
        } else {
            plat->set_cursor(CursorKind::Default);
        }

        transitions.begin_frame();
        scene.clear(vp_rect);
        PaintContext paint_cx{layout, renderer->gpu(), plat->dpi_scale(), mouse_pos, dt, &transitions, glyph_cache.get(), {0.0f, 0.0f}};
        root->paint(layout.bounds(root_id), scene, paint_cx);
        transitions.end_frame();

        renderer->render(scene, opts.clear_color, plat->dpi_scale());
        Status present_st = renderer->present(opts.vsync);
        if (present_st.code == StatusCode::DeviceLost) {
            handle_device_lost(present_st);
            if (renderer) {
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
    impl_->render_fn = std::move(render_root);
    impl_->plat = create_platform_window();
    if (!impl_->plat || !impl_->plat->create_toplevel(options.title, options.width, options.height, impl_->make_callbacks())) {
        impl_->last_status = Status::error(StatusCode::PlatformError, "Failed to create top-level platform window");
        impl_->log(LogLevel::Error, impl_->last_status.message);
        return false;
    }
    if (options.enable_wintab) impl_->plat->set_wintab_enabled(true);
    if (!impl_->init_backends()) return false;
    impl_->plat->show();
    impl_->render_frame();
    return true;
}

bool UiSurface::attach_to_parent(void* native_parent, const WindowOptions& options, RenderRootFn render_root) {
    impl_->opts = options;
    impl_->render_fn = std::move(render_root);
    impl_->plat = create_platform_window();
    if (!impl_->plat || !impl_->plat->create_embedded(native_parent, options.width, options.height, impl_->make_callbacks())) {
        impl_->last_status = Status::error(StatusCode::PlatformError, "Failed to attach embedded platform window");
        impl_->log(LogLevel::Error, impl_->last_status.message);
        return false;
    }
    if (options.enable_wintab) impl_->plat->set_wintab_enabled(true);
    if (!impl_->init_backends()) return false;
    impl_->render_frame();
    return true;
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
        if (impl_->needs_redraw || impl_->transitions.has_active_animations()) {
            impl_->render_frame();
        } else {
            impl_->plat->wait_events();
        }
    }
    return 0;
}

bool UiSurface::is_open() const { return impl_->plat && impl_->plat->is_open(); }
bool UiSurface::needs_redraw() const { return impl_->needs_redraw; }
bool UiSurface::has_active_animations() const { return impl_->transitions.has_active_animations(); }
void UiSurface::pump_events() { if (impl_->plat) impl_->plat->pump_events(); }
void UiSurface::wait_events() { if (impl_->plat) impl_->plat->wait_events(); }
Status UiSurface::last_status() const { return impl_->last_status; }
Window* UiSurface::window() { return impl_.get(); }

UiSurface* App::open_window(const WindowOptions& options, RenderRootFn render_root) {
    auto surf = std::make_unique<UiSurface>();
    if (!surf->create_standalone(options, std::move(render_root))) {
        return nullptr;
    }
    UiSurface* ptr = surf.get();
    surfaces_.push_back(std::move(surf));
    return ptr;
}

int App::run() {
    while (!surfaces_.empty()) {
        // Pump thread message queue once via the first open surface
        surfaces_.front()->pump_events();

        // Remove closed windows
        surfaces_.erase(
            std::remove_if(surfaces_.begin(), surfaces_.end(),
                           [](const std::unique_ptr<UiSurface>& s) { return !s || !s->is_open(); }),
            surfaces_.end());
        if (surfaces_.empty()) break;

        bool any_active = false;
        for (auto& s : surfaces_) {
            s->drain_tasks();
            if (s->needs_redraw() || s->has_active_animations()) {
                s->render_frame();
                if (s->has_active_animations() || s->needs_redraw()) any_active = true;
            }
        }
        if (!any_active && !surfaces_.empty()) {
            surfaces_.front()->wait_events();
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

} // namespace pui
