#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
#include "prismaui/prismaui.h"

using namespace prismaui;

namespace {

constexpr uint64_t kIdLeftSplitter  = element_id("studio::left_splitter");
constexpr uint64_t kIdRightSplitter = element_id("studio::right_splitter");
constexpr uint64_t kIdCanvas        = element_id("studio::canvas");

struct StudioState {
    float left_width = 230.0f;
    float right_width = 240.0f;
    bool dragging_left = false;
    bool dragging_right = false;

    // External user-owned paint surface (uploads dirty rects into shared GPU texture)
    int doc_w = 1024;
    int doc_h = 768;
    std::vector<uint8_t> doc_rgba;
    TextureHandle gpu_tex{};
    bool tex_initialized = false;

    // Camera & painting state
    float zoom = 0.85f;
    Vec2 pan{0.0f, 0.0f};
    bool pan_initialized = false;
    bool painting = false;
    bool panning = false;
    Vec2 last_doc{};
    Color brush_color = rgb(0x1E2228);
    float brush_radius = 10.0f;

    StudioState() {
        doc_rgba.resize(static_cast<size_t>(doc_w) * doc_h * 4, 255);
    }

    void ensure_texture(GpuContext& gpu) {
        if (tex_initialized) return;
        gpu_tex = gpu.create_rgba8_texture(doc_w, doc_h, doc_rgba.data());
        tex_initialized = gpu_tex.valid();
    }

    void dab(GpuContext& gpu, float x0, float y0, float x1, float y1) {
        float dx = x1 - x0;
        float dy = y1 - y0;
        float dist = std::sqrt(dx * dx + dy * dy);
        int steps = std::max(1, static_cast<int>(std::ceil(dist / std::max(1.0f, brush_radius * 0.25f))));

        int min_x = doc_w, min_y = doc_h, max_x = -1, max_y = -1;
        uint8_t br = static_cast<uint8_t>(std::lround(brush_color.r * 255.0f));
        uint8_t bg = static_cast<uint8_t>(std::lround(brush_color.g * 255.0f));
        uint8_t bb = static_cast<uint8_t>(std::lround(brush_color.b * 255.0f));

        for (int s = 0; s <= steps; ++s) {
            float t = static_cast<float>(s) / static_cast<float>(steps);
            float cx = x0 + dx * t;
            float cy = y0 + dy * t;
            int ix0 = std::max(0, static_cast<int>(std::floor(cx - brush_radius - 1.0f)));
            int iy0 = std::max(0, static_cast<int>(std::floor(cy - brush_radius - 1.0f)));
            int ix1 = std::min(doc_w - 1, static_cast<int>(std::ceil(cx + brush_radius + 1.0f)));
            int iy1 = std::min(doc_h - 1, static_cast<int>(std::ceil(cy + brush_radius + 1.0f)));
            if (ix1 < ix0 || iy1 < iy0) continue;
            min_x = std::min(min_x, ix0); min_y = std::min(min_y, iy0);
            max_x = std::max(max_x, ix1); max_y = std::max(max_y, iy1);

            for (int y = iy0; y <= iy1; ++y) {
                for (int x = ix0; x <= ix1; ++x) {
                    float px = static_cast<float>(x) + 0.5f - cx;
                    float py = static_cast<float>(y) + 0.5f - cy;
                    float d = std::sqrt(px * px + py * py);
                    float a = std::clamp(brush_radius + 0.5f - d, 0.0f, 1.0f);
                    if (a <= 0.001f) continue;
                    uint8_t* p = &doc_rgba[(static_cast<size_t>(y) * doc_w + x) * 4];
                    float inv = 1.0f - a;
                    p[0] = static_cast<uint8_t>(br * a + p[0] * inv);
                    p[1] = static_cast<uint8_t>(bg * a + p[1] * inv);
                    p[2] = static_cast<uint8_t>(bb * a + p[2] * inv);
                    p[3] = 255;
                }
            }
        }

        if (max_x >= min_x && max_y >= min_y && gpu_tex.valid()) {
            int rw = max_x - min_x + 1;
            int rh = max_y - min_y + 1;
            const uint8_t* src = &doc_rgba[(static_cast<size_t>(min_y) * doc_w + min_x) * 4];
            gpu.update_rgba8_texture(gpu_tex, min_x, min_y, rw, rh, src, doc_w * 4);
        }
    }
};

Div swatch_button(uint64_t id, Color col, StudioState& st, const Theme& theme) {
    bool selected = (std::abs(st.brush_color.r - col.r) < 0.01f &&
                     std::abs(st.brush_color.g - col.g) < 0.01f &&
                     std::abs(st.brush_color.b - col.b) < 0.01f);
    return div()
        .id(id)
        .size(28).rounded_md()
        .bg(col)
        .border(selected ? 2.0f : 1.0f, selected ? theme.accent_border : theme.border)
        .hover_border(theme.border_strong)
        .shadow_sm()
        .transition_fast()
        .cursor_pointer()
        .on_mouse_down([&st, col](MouseDownEvent&) { st.brush_color = col; });
}

} // namespace

int run_studio_demo(PreferredBackend preferred) {
    StudioState st;

    int selected_brush = 1;
    int selected_layer = 0;
    bool dark_theme = true;
    bool actions_bound = false;
    bool menu_open = false;
    Vec2 menu_anchor{};
    float brush_scroll_y = 0.0f;
    float brush_max_scroll = 0.0f;
    float layer_scroll_y = 0.0f;
    float layer_max_scroll = 0.0f;

    WindowOptions opts{};
    opts.title = "PrismaUI Studio Demo";
    opts.width = 1360;
    opts.height = 820;
    opts.min_size = Size{640.0f, 420.0f};
    opts.decorations = WindowDecorations::ClientSide;
    opts.clear_color = Theme::dark().bg_surface;
    opts.backend = preferred;

    static constexpr std::string_view kLogoSvg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
        R"(<polygon points="12,2 22,19 2,19" fill="#3B82F6"/>)"
        R"(<polygon points="12,6 18,17 6,17" fill="#93C5FD" fill-opacity="0.75"/>)"
        R"(</svg>)";
    static constexpr std::string_view kMinSvg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12">)"
        R"(<rect x="1" y="6" width="10" height="1.2" fill="#FFFFFF"/>)"
        R"(</svg>)";
    static constexpr std::string_view kMaxSvg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12">)"
        R"(<rect x="1.5" y="1.5" width="9" height="9" fill="none" stroke="#FFFFFF" stroke-width="1.2"/>)"
        R"(</svg>)";
    static constexpr std::string_view kRestoreSvg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12">)"
        R"(<rect x="3.2" y="1.4" width="7.2" height="7.2" fill="none" stroke="#FFFFFF" stroke-width="1.1"/>)"
        R"(<rect x="1.4" y="3.4" width="7.2" height="7.2" fill="#1E1E24" stroke="#FFFFFF" stroke-width="1.1"/>)"
        R"(</svg>)";
    static constexpr std::string_view kCloseSvg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 12">)"
        R"(<path d="M2 2 L10 10 M10 2 L2 10" stroke="#FFFFFF" stroke-width="1.3" stroke-linecap="round"/>)"
        R"(</svg>)";

    return run_app(opts, [&](Window& win) -> ElementPtr {
        if (!actions_bound) {
            actions_bound = true;
            dark_theme = (win.appearance() == WindowAppearance::Dark);
            win.bind_key(KeyBinding("secondary-q", "app::quit"));
            win.bind_key(KeyBinding("secondary-t", "app::toggle_theme"));
            win.bind_key(KeyBinding("secondary-0", "canvas::reset_view"));
            win.on_action("app::quit", [](Window& w) { w.quit(); });
            win.on_action("app::toggle_theme", [&](Window& w) { dark_theme = !dark_theme; w.notify(); });
            win.on_action("canvas::reset_view", [&](Window& w) { st.zoom = 1.0f; st.pan_initialized = false; w.notify(); });
            win.on_action("canvas::clear", [&](Window& w) {
                std::fill(st.doc_rgba.begin(), st.doc_rgba.end(), 255);
                if (st.gpu_tex.valid()) {
                    w.gpu().update_rgba8_texture(st.gpu_tex, 0, 0, st.doc_w, st.doc_h, st.doc_rgba.data(), st.doc_w * 4);
                }
                w.notify();
            });
            win.set_menus({
                {"File", {
                    MenuItemSpec::action("Clear Canvas", "canvas::clear"),
                    MenuItemSpec::separator(),
                    MenuItemSpec::action("Quit", "app::quit", "secondary-q")
                }},
                {"View", {
                    MenuItemSpec::action("Reset View", "canvas::reset_view", "secondary-0"),
                    MenuItemSpec::action("Toggle Theme", "app::toggle_theme", "secondary-t")
                }}
            });
        }
        const Theme theme = dark_theme ? Theme::dark() : Theme::light();
        const bool win_focused = win.is_window_focused();
        const bool is_max = win.is_maximized();
        const Color caption_icon_col = win_focused ? theme.text : theme.text_muted;

        auto root = div()
            .flex().flex_col().size_full().bg(theme.bg_surface)
            .border(is_max ? 0.0f : 1.0f, win_focused ? theme.border : theme.border_subtle)
            // Custom Client-Side Titlebar (replaces OS default titlebar: drag handle, Snap Layouts, custom buttons)
            .child(
                div().flex().flex_row().w_full().h(36)
                    .bg(win_focused ? theme.bg_elevated : theme.bg_panel)
                    .border_b(1.0f, theme.border_subtle)
                    .pl(12.0f).items_center().gap_2()
                    // Left app identity (also draggable)
                    .child(
                        div().flex().flex_row().items_center().gap_2().h_full()
                            .window_control(WindowControlArea::Drag)
                            .child(svg_string("app-logo", kLogoSvg).size(16))
                            .child(text("PrismaUI Studio").size(13).bold().color(caption_icon_col))
                    )
                    // Flexible center window drag handle (double-click to maximize, Aero Snap supported)
                    .child(div().flex_1().h_full().window_control(WindowControlArea::Drag))
                    // Utility controls right inside the custom titlebar
                    .child(
                        div().id("theme-toggle").role(Role::Button).aria_label("Toggle dark or light theme")
                            .tab_stop(true).px_3().h(22).rounded_md()
                            .flex().flex_row().items_center().justify_center()
                            .bg(theme.bg_control).border_1(theme.border)
                            .hover([&](StyleRef& s) { s.bg(theme.bg_hover).border_color(theme.border_strong); })
                            .transition().cursor_pointer()
                            .text_size(11).text_color(theme.text)
                            .child(dark_theme ? "Theme: Dark (Ctrl+T)" : "Theme: Light (Ctrl+T)")
                            .on_click([&](ClickEvent&, Window& w) {
                                w.dispatch_action("app::toggle_theme");
                            })
                    )
                    .child(
                        div().id("backend-badge").px_3().h(22).rounded_md().mr(8.0f)
                            .flex().flex_row().items_center().justify_center()
                            .bg(theme.bg_control).border_1(theme.border_subtle)
                            .text_size(11).text_color(theme.text_muted)
                            .child(win.gpu().backend_name())
                    )
                    // Custom Window Caption Controls (Minimize / Maximize with Win11 Snap Layouts / Close)
                    .child(
                        div().id("win-minimize").role(Role::Button).aria_label("Minimize")
                            .w(44).h_full().flex().flex_row().items_center().justify_center()
                            .hover_bg(theme.bg_hover).transition_fast()
                            .child(svg_string("cap-min", kMinSvg).size(11).tint(caption_icon_col))
                            .on_click([](ClickEvent&, Window& w) { w.minimize_window(); })
                    )
                    .child(
                        div().id("win-maximize").role(Role::Button).aria_label(is_max ? "Restore" : "Maximize")
                            .window_control(WindowControlArea::Maximize)
                            .w(44).h_full().flex().flex_row().items_center().justify_center()
                            .hover_bg(theme.bg_hover).transition_fast()
                            .child(svg_string(is_max ? "cap-restore" : "cap-max", is_max ? kRestoreSvg : kMaxSvg)
                                       .size(11).tint(caption_icon_col))
                            .on_click([](ClickEvent&, Window& w) { w.toggle_maximize_window(); })
                    )
                    .child(
                        div().id("win-close").role(Role::Button).aria_label("Close")
                            .w(46).h_full().flex().flex_row().items_center().justify_center()
                            .hover_bg(rgb(0xC42B1C)).transition_fast()
                            .child(svg_string("cap-close", kCloseSvg).size(11).tint(caption_icon_col))
                            .on_click([](ClickEvent&, Window& w) { w.quit(); })
                    )
            )
            // Main 3-column studio workspace (Left Panel | Splitter | Custom Canvas | Splitter | Right Panel)
            .child(
                div().flex().flex_row().flex_1().w_full()
                    // Left panel: Swatches & Tool Cards
                    .child(
                        div().flex().flex_col().w(st.left_width).min_w(160).max_w(480).h_full()
                            .bg(theme.bg_panel).p_3().gap_3().overflow_hidden()
                            .child(
                                div().flex().flex_row().items_center().w_full().h(26).px_2().rounded_md()
                                    .bg(theme.bg_elevated).border_1(theme.border_subtle)
                                    .child(text("Color & Brushes").size(12).bold().color(theme.text))
                            )
                            .child(
                                div().flex().flex_row().w_full().gap_2().justify_between()
                                    .child(swatch_button(3001, rgb(0x1E2228), st, theme))
                                    .child(swatch_button(3002, theme.danger, st, theme))
                                    .child(swatch_button(3003, theme.accent, st, theme))
                                    .child(swatch_button(3004, theme.success, st, theme))
                                    .child(swatch_button(3005, theme.warning, st, theme))
                            )
                            .child([&]() {
                                // Scrollable brush list built purely from low-level `div()` primitives
                                auto list = div().id("brush-list").flex().flex_col().flex_1().w_full().rounded_lg()
                                    .bg_gradient_v(theme.bg_elevated, theme.bg_surface)
                                    .border_1(theme.border_subtle).p_2().gap_2().shadow_md()
                                    .overflow_y_scroll().scroll_y(brush_scroll_y)
                                    .on_layout([&](Rect b, float ch) {
                                        brush_max_scroll = std::max(0.0f, ch - b.h);
                                        brush_scroll_y = std::clamp(brush_scroll_y, 0.0f, brush_max_scroll);
                                    })
                                    .on_mouse_wheel([&](MouseWheelEvent& ev) {
                                        brush_scroll_y = std::clamp(brush_scroll_y - ev.delta_y * 42.0f, 0.0f, brush_max_scroll);
                                        ev.handled = true;
                                    });
                                static const char* kBrushes[] = {
                                    "Soft Pencil", "Round Ink Brush", "Airbrush", "G-Pen",
                                    "Flat Marker", "Textured Charcoal", "Watercolor Wet", "Oil Impasto",
                                    "Pixel Pen", "Calligraphy", "Blending Stump", "Soft Eraser",
                                    "Hard Eraser", "Spray Spatter", "Chalk Pastel", "Hatching Pen"
                                };
                                for (int i = 0; i < 16; ++i) {
                                    bool sel = (i == selected_brush);
                                    list.child(
                                        div().id(2000ull + static_cast<uint64_t>(i))
                                            .role(Role::Button).flex().flex_row().items_center().px_2().w_full().h(28).rounded_md()
                                            .bg(sel ? theme.accent : theme.bg_control)
                                            .hover([&](StyleRef& s) { s.bg(sel ? theme.accent_hover : theme.bg_hover); })
                                            .border(sel ? 1.0f : 0.0f, theme.accent_border)
                                            .transition_fast().cursor_pointer()
                                            .text_size(12).font_bold(sel)
                                            .text_color(sel ? theme.text_on_accent : theme.text)
                                            .child(kBrushes[i])
                                            .on_click([&, i](ClickEvent&, Window& w) {
                                                selected_brush = i;
                                                w.notify();
                                            })
                                    );
                                }
                                return list;
                            }())
                    )
                    // Left horizontal splitter (pixel-snapped, exponential hover highlight, ZERO flicker)
                    .child(
                        div().id(kIdLeftSplitter).w(3).h_full()
                            .bg(st.dragging_left ? theme.accent : theme.border_subtle)
                            .hover_bg(theme.accent_border)
                            .transition_fast()
                            .cursor_ew_resize()
                            .on_mouse_down([&](MouseDownEvent&) {
                                st.dragging_left = true;
                                win.capture_mouse(kIdLeftSplitter);
                            })
                            .on_mouse_move([&](MouseMoveEvent& e) {
                                if (st.dragging_left)
                                    st.left_width = std::clamp(st.left_width + e.delta.x, 160.0f, 480.0f);
                            })
                            .on_mouse_up([&](MouseUpEvent&) {
                                st.dragging_left = false;
                            })
                    )
                    // First-class custom Canvas element (prepaint + paint lambdas)
                    .child(
                        canvas(
                            // PREPAINT: hit-testing, painting, pan & zoom
                            [&](Rect bounds, Window& w, PrepaintContext& cx) {
                                if (!st.pan_initialized && bounds.w > 1.0f && bounds.h > 1.0f) {
                                    st.pan.x = (bounds.w - st.doc_w * st.zoom) * 0.5f;
                                    st.pan.y = (bounds.h - st.doc_h * st.zoom) * 0.5f;
                                    st.pan_initialized = true;
                                }

                                Hitbox hb{};
                                hb.id = kIdCanvas;
                                hb.bounds = bounds;
                                hb.cursor = st.panning ? CursorKind::Hand : CursorKind::Crosshair;
                                HitboxCallbacks& hcb = hb.ensure_callbacks();
                                hcb.on_mouse_down = [&, bounds](MouseDownEvent& e) {
                                    if (e.button == MouseButton::Right) {
                                        menu_open = true;
                                        menu_anchor = e.position;
                                        w.notify();
                                    } else if (e.button == MouseButton::Middle) {
                                        st.panning = true;
                                        w.capture_mouse(kIdCanvas);
                                    } else if (e.button == MouseButton::Left) {
                                        st.painting = true;
                                        w.capture_mouse(kIdCanvas);
                                        st.ensure_texture(w.gpu());
                                        float dx = (e.position.x - bounds.x - st.pan.x) / st.zoom;
                                        float dy = (e.position.y - bounds.y - st.pan.y) / st.zoom;
                                        st.last_doc = {dx, dy};
                                        st.dab(w.gpu(), dx, dy, dx, dy);
                                    }
                                };
                                hcb.on_mouse_move = [&, bounds](MouseMoveEvent& e) {
                                    if (st.panning) {
                                        if (!e.middle_down) { st.panning = false; return; }
                                        st.pan = st.pan + e.delta;
                                    } else if (st.painting) {
                                        if (!e.left_down) { st.painting = false; return; }
                                        float dx = (e.position.x - bounds.x - st.pan.x) / st.zoom;
                                        float dy = (e.position.y - bounds.y - st.pan.y) / st.zoom;
                                        st.dab(w.gpu(), st.last_doc.x, st.last_doc.y, dx, dy);
                                        st.last_doc = {dx, dy};
                                    }
                                };
                                hcb.on_mouse_up = [&](MouseUpEvent&) {
                                    st.painting = false;
                                    st.panning = false;
                                };
                                hcb.on_mouse_wheel = [&, bounds](MouseWheelEvent& e) {
                                    float old_zoom = st.zoom;
                                    float factor = e.delta_y > 0.0f ? 1.15f : (1.0f / 1.15f);
                                    st.zoom = std::clamp(st.zoom * factor, 0.1f, 16.0f);
                                    float lx = e.position.x - bounds.x;
                                    float ly = e.position.y - bounds.y;
                                    st.pan.x = lx - (lx - st.pan.x) * (st.zoom / old_zoom);
                                    st.pan.y = ly - (ly - st.pan.y) * (st.zoom / old_zoom);
                                };
                                cx.hitboxes.insert(std::move(hb));
                            },
                            // PAINT: zero-copy GPU texture + analytical drop shadow in the exact same atomic frame!
                            [&](Rect bounds, Scene& scene, PaintContext& cx) {
                                st.ensure_texture(cx.gpu);
                                QuadPrimitive bg{};
                                bg.bounds = bounds;
                                bg.background = theme.bg_canvas;
                                bg.background_end = theme.bg_surface;
                                bg.gradient = GradientDirection::Vertical;
                                scene.paint_quad(bg);

                                Rect doc_rect{
                                    bounds.x + st.pan.x,
                                    bounds.y + st.pan.y,
                                    st.doc_w * st.zoom,
                                    st.doc_h * st.zoom
                                };
                                // Soft analytical drop shadow behind the document canvas
                                scene.paint_shadow({doc_rect, Corners::all(2.0f), {{0.0f, 10.0f}, 28.0f, 0.0f, {0, 0, 0, 0.55f}}});

                                if (st.gpu_tex.valid()) {
                                    scene.paint_texture(doc_rect, st.gpu_tex, {0, 0, 1, 1}, st.zoom >= 4.0f);
                                }
                                QuadPrimitive frame{};
                                frame.bounds = doc_rect;
                                frame.border_color = theme.border;
                                frame.border_width = 1.0f;
                                scene.paint_quad(frame);
                            }
                        ).flex_grow(1.0f).h_full().min_w(200)
                    )
                    // Right horizontal splitter
                    .child(
                        div().id(kIdRightSplitter).w(3).h_full()
                            .bg(st.dragging_right ? theme.accent : theme.border_subtle)
                            .hover_bg(theme.accent_border)
                            .transition_fast()
                            .cursor_ew_resize()
                            .on_mouse_down([&](MouseDownEvent&) {
                                st.dragging_right = true;
                                win.capture_mouse(kIdRightSplitter);
                            })
                            .on_mouse_move([&](MouseMoveEvent& e) {
                                if (st.dragging_right)
                                    st.right_width = std::clamp(st.right_width - e.delta.x, 160.0f, 480.0f);
                            })
                            .on_mouse_up([&](MouseUpEvent&) {
                                st.dragging_right = false;
                            })
                    )
                    // Right panel: Layers & Navigator
                    .child(
                        div().flex().flex_col().w(st.right_width).min_w(160).max_w(480).h_full()
                            .bg(theme.bg_panel).p_3().gap_3().overflow_hidden()
                            .child(
                                div().flex().flex_col().w_full().h(130).rounded_lg().p_2()
                                    .bg(theme.bg_canvas).border_1(theme.border_subtle).shadow_sm()
                                    .child(text("Navigator").size(11).color(theme.text_muted))
                            )
                            .child([&]() {
                                auto layers = div().id("layer-list").flex().flex_col().flex_1().w_full().rounded_lg()
                                    .bg_gradient_v(theme.bg_elevated, theme.bg_surface)
                                    .border_1(theme.border_subtle).p_2().gap_1().shadow_md()
                                    .overflow_y_scroll().scroll_y(layer_scroll_y)
                                    .on_layout([&](Rect b, float ch) {
                                        layer_max_scroll = std::max(0.0f, ch - b.h);
                                        layer_scroll_y = std::clamp(layer_scroll_y, 0.0f, layer_max_scroll);
                                    })
                                    .on_mouse_wheel([&](MouseWheelEvent& ev) {
                                        layer_scroll_y = std::clamp(layer_scroll_y - ev.delta_y * 42.0f, 0.0f, layer_max_scroll);
                                        ev.handled = true;
                                    });
                                layers.child(div().px_2().py_1().child(text("Layers (Scroll)").size(11).bold().color(theme.text_muted)));
                                for (int i = 0; i < 20; ++i) {
                                    bool sel = (i == selected_layer);
                                    std::string label = (i == 19) ? "Paper" : ("Layer " + std::to_string(20 - i));
                                    layers.child(
                                        div().id(4000ull + static_cast<uint64_t>(i))
                                            .role(Role::Button).flex().flex_row().items_center().px_2().w_full().h(30).rounded_md()
                                            .bg(sel ? theme.accent : theme.bg_control)
                                            .hover([&](StyleRef& s) { s.bg(sel ? theme.accent_hover : theme.bg_hover); })
                                            .border(sel ? 1.0f : 0.0f, theme.accent_border)
                                            .transition_fast().cursor_pointer()
                                            .text_size(12).font_bold(sel)
                                            .text_color(sel ? theme.text_on_accent : theme.text)
                                            .child(label)
                                            .on_click([&, i](ClickEvent&, Window& w) {
                                                selected_layer = i;
                                                w.notify();
                                            })
                                    );
                                }
                                return layers;
                            }())
                    )
            )
            // Bottom status bar
            .child(
                div().flex().flex_row().items_center().px_3().w_full().h(24).bg(theme.bg_panel)
                    .border_1(theme.border_subtle)
                    .child(text("Left-click: Paint  |  Right-click: Context Menu  |  Middle-drag: Pan  |  Wheel: Zoom").size(11).color(theme.text_muted))
            );

        if (menu_open) {
            // Floating context menu built purely from low-level `div()` primitives (no built-in widget!)
            auto dismiss = [&]() { menu_open = false; win.notify(); };
            auto menu_item = [&](const char* id, const char* label, const char* shortcut, const char* action, bool danger = false) {
                return div().id(id).role(Role::MenuItem).tab_stop(true)
                    .flex().flex_row().items_center().justify_between()
                    .w_full().h(26).px_2().gap_4().rounded_sm().cursor_pointer()
                    .hover([&](StyleRef& s) { s.bg(danger ? theme.danger.mul_alpha(0.22f) : theme.accent); })
                    .on_click([&, action](ClickEvent&, Window& w) { w.dispatch_action(action); menu_open = false; w.notify(); })
                    .child(text(label).size(12).color(danger ? theme.danger : theme.text))
                    .child(text(shortcut).size(11).color(theme.text_muted));
            };
            root.child(
                div().id("menu-backdrop").inset_0().on_dismiss(dismiss)
                    .on_mouse_down([&](MouseDownEvent& ev) { ev.handled = true; dismiss(); })
            ).child(
                div().id("menu-card").role(Role::Menu).absolute().left(menu_anchor.x).top(menu_anchor.y)
                    .clamp_to_parent(true).w(220).p_1().gap(2).rounded_lg()
                    .bg(theme.bg_elevated).border_1(theme.border).shadow_lg()
                    .on_mouse_down([](MouseDownEvent& ev) { ev.handled = true; })
                    .child(menu_item("m-reset", "Reset View", "Ctrl+0", "canvas::reset_view"))
                    .child(menu_item("m-theme", "Toggle Dark / Light", "Ctrl+T", "app::toggle_theme"))
                    .child(div().w_full().h(1).my(3).bg(theme.border_subtle))
                    .child(menu_item("m-clear", "Clear Canvas", "", "canvas::clear", true))
                    .child(div().w_full().h(1).my(3).bg(theme.border_subtle))
                    .child(menu_item("m-quit", "Quit", "Ctrl+Q", "app::quit"))
            );
        }

        return std::move(root).into_any();
    });
}

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR lpCmdLine, int) {
    PreferredBackend preferred = PreferredBackend::Auto;
    if (lpCmdLine && std::strstr(lpCmdLine, "--software")) {
        preferred = PreferredBackend::Software;
    } else if (lpCmdLine && (std::strstr(lpCmdLine, "--gl") || std::strstr(lpCmdLine, "--opengl"))) {
        preferred = PreferredBackend::OpenGL3;
    }
    return run_studio_demo(preferred);
}
#else
int main(int argc, char** argv) {
    PreferredBackend preferred = PreferredBackend::Auto;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--software") == 0) {
            preferred = PreferredBackend::Software;
        } else if (std::strcmp(argv[i], "--gl") == 0 || std::strcmp(argv[i], "--opengl") == 0) {
            preferred = PreferredBackend::OpenGL3;
        } else if (std::strcmp(argv[i], "--webgl") == 0) {
            preferred = PreferredBackend::WebGL2;
        } else if (std::strcmp(argv[i], "--webgpu") == 0) {
            preferred = PreferredBackend::WebGPU;
        } else if (std::strcmp(argv[i], "--metal") == 0) {
            preferred = PreferredBackend::Metal;
        }
    }
    return run_studio_demo(preferred);
}
#endif
