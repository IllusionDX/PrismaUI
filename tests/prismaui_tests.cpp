#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <vector>

#include "prismaui/prismaui.h"
#include "../src/gfx/software_backend.h"
#include "../src/platform/platform_factory.h"
#if defined(_WIN32) || defined(__linux__)
#include "../src/gfx/vulkan_backend.h"
#endif
#ifdef _WIN32
#include "../src/gfx/d3d11_backend.h"
#include "../src/gfx/gl3_backend.h"
#include "../src/platform/dwrite_rasterizer.h"
#endif

using namespace prismaui;

namespace {

int g_failed = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
        ++g_failed;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)
#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

class HeadlessWindow : public Window {
public:
    explicit HeadlessWindow(GpuContext& gpu) : gpu_(gpu) {}
    Size viewport_size() const override { return {800, 600}; }
    float dpi_scale() const override { return 1.0f; }
    GpuContext& gpu() override { return gpu_; }
    Vec2 mouse_position() const override { return mouse_; }
    void set_cursor(CursorKind c) override { cursor_ = c; }
    void capture_mouse(uint64_t id) override { captured_ = id; }
    void release_mouse() override { captured_ = 0; }
    uint64_t captured_hitbox() const override { return captured_; }
    void request_redraw() override {}

    void post_to_ui(std::function<void()> task) override {
        if (!task) return;
        std::lock_guard<std::mutex> lock(ui_task_mtx_);
        ui_tasks_.push_back(std::move(task));
    }

    size_t drain_ui_tasks() {
        std::vector<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(ui_task_mtx_);
            batch.swap(ui_tasks_);
        }
        for (auto& fn : batch) {
            if (fn) fn();
        }
        return batch.size();
    }

    TimerId set_timeout(uint32_t delay_ms, TimerCallback cb) override {
        if (!cb) return 0;
        TimerId id = next_timer_id_++;
        timers_.push_back({id, std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms), false, std::move(cb)});
        return id;
    }

    void cancel_timer(TimerId id) override {
        for (auto& t : timers_) {
            if (t.id == id) t.cancelled = true;
        }
    }

    size_t fire_due_timers() {
        size_t fired = 0;
        const auto now = std::chrono::steady_clock::now();
        for (size_t i = 0; i < timers_.size(); ++i) {
            if (timers_[i].cancelled || timers_[i].due > now) continue;
            timers_[i].cancelled = true;
            auto cb = timers_[i].cb;
            if (cb) {
                cb(*this);
                ++fired;
            }
        }
        return fired;
    }

    void* sync_child_viewport_surface(uint64_t elem_id, Rect bounds_dip, bool visible) override {
        auto& slot = child_surfaces_[elem_id];
        if (!slot.handle) {
            slot.handle = reinterpret_cast<void*>(static_cast<uintptr_t>(0xBEEF0000ull + elem_id));
        }
        slot.bounds = bounds_dip;
        slot.visible = visible;
        return slot.handle;
    }

    struct MockChildSurface {
        void* handle = nullptr;
        Rect bounds{};
        bool visible = false;
    };

    ExternalDragResult start_external_file_drag(const FileDragOptions& drag) override {
        last_file_drag_ = drag;
        ++external_drag_calls_;
        return mock_external_drag_result_;
    }

    Vec2 mouse_{};
    CursorKind cursor_ = CursorKind::Default;
    uint64_t captured_ = 0;
    std::unordered_map<uint64_t, MockChildSurface> child_surfaces_;
    FileDragOptions last_file_drag_{};
    uint32_t external_drag_calls_ = 0;
    ExternalDragResult mock_external_drag_result_ = ExternalDragResult::Copied;
private:
    struct MockTimer {
        TimerId id = 0;
        std::chrono::steady_clock::time_point due{};
        bool cancelled = false;
        TimerCallback cb;
    };
    GpuContext& gpu_;
    std::mutex ui_task_mtx_;
    std::vector<std::function<void()>> ui_tasks_;
    TimerId next_timer_id_ = 1;
    std::vector<MockTimer> timers_;
};

void test_frame_arena() {
    FrameArena arena(256);
    int* a = arena.create<int>(42);
    double* b = arena.create<double>(3.14);
    CHECK(*a == 42);
    CHECK_NEAR(*b, 3.14, 1e-6);
    CHECK(arena.bytes_used() >= sizeof(int) + sizeof(double));
    arena.reset();
    CHECK(arena.bytes_used() == 0);
}

void test_flexbox_three_column_studio_layout() {
    LayoutTree tree;
    FlexStyle root_s{};
    root_s.direction = FlexDirection::Row;
    root_s.width = Length::percent(100.0f);
    root_s.height = Length::percent(100.0f);
    auto root = tree.add_node(root_s);

    FlexStyle left_s{};  left_s.width = Length::px(200); left_s.height = Length::percent(100);
    FlexStyle sp1_s{};   sp1_s.width = Length::px(3);    sp1_s.height = Length::percent(100);
    FlexStyle mid_s{};   mid_s.flex_grow = 1.0f;         mid_s.height = Length::percent(100);
    FlexStyle sp2_s{};   sp2_s.width = Length::px(3);    sp2_s.height = Length::percent(100);
    FlexStyle right_s{}; right_s.width = Length::px(240); right_s.height = Length::percent(100);

    auto left  = tree.add_node(left_s, root);
    auto sp1   = tree.add_node(sp1_s, root);
    auto mid   = tree.add_node(mid_s, root);
    auto sp2   = tree.add_node(sp2_s, root);
    auto right = tree.add_node(right_s, root);

    tree.compute(root, {1000.0f, 600.0f});

    CHECK_NEAR(tree.bounds(left).x, 0.0f, 0.01f);
    CHECK_NEAR(tree.bounds(left).w, 200.0f, 0.01f);
    CHECK_NEAR(tree.bounds(sp1).x, 200.0f, 0.01f);
    CHECK_NEAR(tree.bounds(mid).x, 203.0f, 0.01f);
    CHECK_NEAR(tree.bounds(mid).w, 554.0f, 0.01f); // 1000 - 200 - 3 - 3 - 240
    CHECK_NEAR(tree.bounds(sp2).x, 757.0f, 0.01f);
    CHECK_NEAR(tree.bounds(right).x, 760.0f, 0.01f);
    CHECK_NEAR(tree.bounds(right).w, 240.0f, 0.01f);
}

void test_flexbox_gap_padding_and_justify() {
    LayoutTree tree;
    FlexStyle root_s{};
    root_s.direction = FlexDirection::Row;
    root_s.width = Length::px(400);
    root_s.height = Length::px(100);
    root_s.padding = Edges::all(10);
    root_s.gap = 20;
    root_s.justify_content = JustifyContent::Center;
    root_s.align_items = AlignItems::Center;
    auto root = tree.add_node(root_s);

    FlexStyle c_s{};
    c_s.width = Length::px(50);
    c_s.height = Length::px(40);
    auto c1 = tree.add_node(c_s, root);
    auto c2 = tree.add_node(c_s, root);

    tree.compute(root, {400, 100});
    // inner_w = 380, used = 50 + 20 + 50 = 120, free = 260, start = 10 + 130 = 140
    CHECK_NEAR(tree.bounds(c1).x, 140.0f, 0.01f);
    CHECK_NEAR(tree.bounds(c1).y, 30.0f, 0.01f); // 10 + (80 - 40)/2
    CHECK_NEAR(tree.bounds(c2).x, 210.0f, 0.01f);
}

void test_div_and_custom_canvas_atomic_paint_and_z_order() {
    SoftwareBackend backend;
    backend.resize(400, 200);
    HeadlessWindow win(backend);

    // Create an external 4x4 bright green texture via the shared GpuContext
    std::vector<uint8_t> green(4 * 4 * 4);
    for (size_t i = 0; i < 16; ++i) {
        green[i * 4 + 0] = 0x20; // R
        green[i * 4 + 1] = 0xE0; // G
        green[i * 4 + 2] = 0x40; // B
        green[i * 4 + 3] = 0xFF; // A
    }
    TextureHandle tex = backend.create_rgba8_texture(4, 4, green.data());
    CHECK(tex.valid());

    bool prepaint_called = false;
    bool paint_called = false;
    Rect canvas_bounds{};

    auto root = div()
        .flex().flex_row().size_full().bg(rgb(0x141414))
        .child(div().id(1).w(100).h_full().bg(rgb(0xC03030)))
        .child(div().id(2).w(4).h_full().bg(rgb(0x5B8DD6))) // splitter highlight
        .child(
            canvas(
                [&](Rect b, Window&, PrepaintContext& cx) {
                    prepaint_called = true;
                    canvas_bounds = b;
                    Hitbox hb{};
                    hb.id = 3;
                    hb.bounds = b;
                    hb.cursor = CursorKind::Crosshair;
                    cx.hitboxes.insert(std::move(hb));
                },
                [&](Rect b, Scene& scene, PaintContext&) {
                    paint_called = true;
                    scene.paint_texture(b, tex);
                }
            ).flex_grow(1.0f).h_full()
        );

    LayoutTree layout;
    LayoutContext lcx{layout};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {400, 200});

    HitboxRegistry hitboxes;
    PrepaintContext pcx{layout, hitboxes, {200, 100}, 0};
    root.prepaint(layout.bounds(root_id), win, pcx);

    Scene scene;
    scene.clear({0, 0, 400, 200});
    PaintContext paint_cx{layout, backend.gpu(), 1.0f, {200, 100}};
    root.paint(layout.bounds(root_id), scene, paint_cx);

    backend.render(scene, rgb(0x141414), 1.0f);

    CHECK(prepaint_called);
    CHECK(paint_called);
    CHECK_NEAR(canvas_bounds.x, 104.0f, 0.01f);
    CHECK_NEAR(canvas_bounds.w, 296.0f, 0.01f);

    // Hitbox Z-order & cursor
    const Hitbox* hit_canvas = hitboxes.top_hit({200, 100});
    CHECK(hit_canvas != nullptr && hit_canvas->id == 3 && hit_canvas->cursor == CursorKind::Crosshair);
    const Hitbox* hit_splitter = hitboxes.top_hit({102, 100});
    CHECK(hit_splitter != nullptr && hit_splitter->id == 2);

    // Exact atomic pixel verification (BGRA8 = 0xAARRGGBB):
    // Left panel = #C03030, Splitter = #5B8DD6, Custom Canvas external texture = #20E040!
    CHECK(backend.pixel_bgra(50, 100) == 0xFFC03030u);
    CHECK(backend.pixel_bgra(102, 100) == 0xFF5B8DD6u);
    CHECK(backend.pixel_bgra(200, 100) == 0xFF20E040u);

    backend.destroy_texture(tex);
    CHECK(!tex.valid());
}

void test_shadows_gradients_and_independent_corners() {
    const Theme theme = Theme::dark();
    SoftwareBackend backend;
    backend.resize(200, 120);
    HeadlessWindow win(backend);

    auto root = div()
        .flex().size_full().bg(rgb(0xFFFFFF)).items_center().justify_center()
        .child(
            div().w(100).h(60)
                .bg_gradient_v(theme.accent, theme.success)
                .rounded_corners(12.0f, 0.0f, 12.0f, 0.0f)
                .shadow_md()
        );

    LayoutTree layout;
    LayoutContext lcx{layout};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {200, 120});

    HitboxRegistry hitboxes;
    PrepaintContext pcx{layout, hitboxes, {}, 0};
    root.prepaint(layout.bounds(root_id), win, pcx);

    Scene scene;
    scene.clear({0, 0, 200, 120});
    PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}};
    root.paint(layout.bounds(root_id), scene, paint_cx);

    backend.render(scene, rgb(0xFFFFFF), 1.0f);

    // Shadow should darken pixels right below the card (card y is 30..90, so y=94 is in the shadow)
    uint32_t below_card = backend.pixel_bgra(100, 94);
    uint8_t below_r = static_cast<uint8_t>((below_card >> 16) & 0xFF);
    CHECK(below_r < 245); // darkened by analytical drop shadow on white background

    // Vertical gradient: top inside card (y=35) is bluer than bottom (y=85) which is greener
    uint32_t top_px = backend.pixel_bgra(100, 35);
    uint32_t bot_px = backend.pixel_bgra(100, 85);
    uint8_t top_b = static_cast<uint8_t>(top_px & 0xFF);
    uint8_t bot_g = static_cast<uint8_t>((bot_px >> 8) & 0xFF);
    uint8_t top_g = static_cast<uint8_t>((top_px >> 8) & 0xFF);
    CHECK(top_b > 180);
    CHECK(bot_g > top_g);
}

void test_exponential_damping_converges_and_sleeps() {
    const Theme theme = Theme::dark();
    TransitionStore store;
    constexpr uint64_t kBtn = 42;

    // Initial frame seeds immediately without animation
    store.begin_frame();
    Color c0 = store.damp_color(kBtn, theme.bg_control, 18.0f, 0.016f);
    store.end_frame();
    CHECK(!store.has_active_animations());
    CHECK_NEAR(c0.r, theme.bg_control.r, 0.001f);

    // Target changes -> starts animating smoothly
    store.begin_frame();
    Color c1 = store.damp_color(kBtn, theme.accent, 18.0f, 0.016f);
    store.end_frame();
    CHECK(store.has_active_animations());
    CHECK(c1.b > theme.bg_control.b && c1.b < theme.accent.b);

    // After enough steps, converges and reports idle (sleep at 0% CPU/GPU)
    Color last = c1;
    for (int i = 0; i < 60; ++i) {
        store.begin_frame();
        last = store.damp_color(kBtn, theme.accent, 18.0f, 0.016f);
        store.end_frame();
    }
    CHECK(!store.has_active_animations());
    CHECK_NEAR(last.b, theme.accent.b, 0.001f);
}

void test_msdf_atlas_lookup_and_median_rendering() {
    SoftwareBackend backend;
    backend.resize(120, 120);
    HeadlessWindow win(backend);

    // Build a synthetic pre-baked 64x32 MSDF atlas (2 icons: 32x32 square on left, 32x32 circle on right).
    // In MSDF, signed distance is mapped to [0..1] where 0.5 is the edge and px_range = 4.0.
    constexpr int kAtlasW = 64, kAtlasH = 32;
    constexpr float kPxRange = 4.0f;
    std::vector<uint8_t> pixels(kAtlasW * kAtlasH * 4, 255);
    for (int y = 0; y < kAtlasH; ++y) {
        for (int x = 0; x < 32; ++x) {
            // Left icon: centered 16x16 square (x in [8..24], y in [8..24])
            float dx = std::abs((x + 0.5f) - 16.0f) - 8.0f;
            float dy = std::abs((y + 0.5f) - 16.0f) - 8.0f;
            float sd = -(std::max(dx, dy)); // positive inside, negative outside
            float norm = std::clamp(0.5f + sd / kPxRange, 0.0f, 1.0f);
            uint8_t v = static_cast<uint8_t>(std::lround(norm * 255.0f));
            // Deliberately perturb R up and B down on interior while keeping median == v to test median3!
            size_t idx = (static_cast<size_t>(y) * kAtlasW + x) * 4;
            pixels[idx + 0] = static_cast<uint8_t>(std::min(255, static_cast<int>(v) + 12));
            pixels[idx + 1] = v;
            pixels[idx + 2] = static_cast<uint8_t>(std::max(0, static_cast<int>(v) - 12));
            pixels[idx + 3] = 255;
        }
        for (int x = 32; x < 64; ++x) {
            // Right icon: circle of radius 8 centered at (48, 16)
            float rx = (x + 0.5f) - 48.0f;
            float ry = (y + 0.5f) - 16.0f;
            float sd = 8.0f - std::sqrt(rx * rx + ry * ry);
            float norm = std::clamp(0.5f + sd / kPxRange, 0.0f, 1.0f);
            uint8_t v = static_cast<uint8_t>(std::lround(norm * 255.0f));
            size_t idx = (static_cast<size_t>(y) * kAtlasW + x) * 4;
            pixels[idx + 0] = v;
            pixels[idx + 1] = v;
            pixels[idx + 2] = v;
            pixels[idx + 3] = 255;
        }
    }

    MsdfAtlas atlas;
    bool loaded = atlas.load_from_rgba8(
        backend.gpu(), kAtlasW, kAtlasH, pixels.data(), kPxRange,
        {
            {1, "square", {0.0f, 0.0f, 0.5f, 1.0f}},
            {2, "circle", {0.5f, 0.0f, 0.5f, 1.0f}}
        });
    CHECK(loaded);
    CHECK(atlas.icon_count() == 2);
    CHECK(atlas.icon(1).valid());
    CHECK(atlas.icon("square").valid());
    CHECK(atlas.icon("circle").valid());
    CHECK(!atlas.icon("missing").valid());

    // Render upscaled 64x64 MSDF icon (2x atlas resolution) tinted #FF4080 on #101010 background
    auto root = div()
        .flex().size_full().bg(rgb(0x101010)).items_center().justify_center()
        .child(icon(atlas.icon("square")).size(64).color(rgb(0xFF4080)));

    LayoutTree layout;
    LayoutContext lcx{layout};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {120, 120});

    Scene scene;
    scene.clear({0, 0, 120, 120});
    PaintContext pcx{layout, backend.gpu(), 1.0f, {}};
    root.paint(layout.bounds(root_id), scene, pcx);
    backend.render(scene, rgb(0x101010), 1.0f);

    // Center of icon (60, 60) must be solidly tinted #FF4080
    CHECK(backend.pixel_bgra(60, 60) == 0xFFFF4080u);
    // Corner of icon quad (30, 30) is outside the square SDF -> untouched background #101010
    CHECK(backend.pixel_bgra(30, 30) == 0xFF101010u);
}

class MockFontRasterizer final : public FontRasterizer {
public:
    int rasterize_calls = 0;

    FontMetrics measure_font(const FontKey& font, float /*dpi_scale*/) override {
        return {font.size_px * 0.8f, font.size_px * 0.2f, font.size_px * 1.25f};
    }

    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override {
        ++rasterize_calls;
        RasterizedGlyph g{};
        g.metrics.advance_x = font.size_px * 0.6f;
        if (codepoint <= 0x20u) return g;
        int w = std::max(1, static_cast<int>(std::lround(font.size_px * 0.5f * dpi_scale)));
        int h = std::max(1, static_cast<int>(std::lround(font.size_px * 0.7f * dpi_scale)));
        g.metrics.width_px = w;
        g.metrics.height_px = h;
        g.metrics.bearing_x_px = 0.0f;
        g.metrics.bearing_y_px = static_cast<float>(h);
        g.alpha8.assign(static_cast<size_t>(w) * h, 255);
        return g;
    }
};

void test_glyph_cache_dpi_exact_and_reuse() {
    SoftwareBackend backend;
    backend.resize(200, 80);
    HeadlessWindow win(backend);

    MockFontRasterizer mock;
    GlyphCache cache(mock, backend.gpu(), 256);
    FontKey font{"TestSans", 16.0f, false};

    // Layout "ABA" at 1.0x DPI -> 'A' and 'B' rasterized once each
    TextLayout l1 = cache.layout_text("ABA", font, 1.0f);
    CHECK(mock.rasterize_calls == 2);
    CHECK(cache.cached_glyph_count() == 2);
    CHECK(l1.glyphs.size() == 3);

    // Repeating at 1.0x DPI hits cache (0 new rasterizations)
    (void)cache.layout_text("AABB", font, 1.0f);
    CHECK(mock.rasterize_calls == 2);

    // Switching to 2.0x DPI rasterizes at exact 2x physical size and caches separately
    const CachedGlyph& g1 = cache.get_glyph(font, 'A', 1.0f);
    const CachedGlyph& g2 = cache.get_glyph(font, 'A', 2.0f);
    CHECK(mock.rasterize_calls == 3);
    CHECK(g2.metrics.width_px == g1.metrics.width_px * 2);
    CHECK(g2.metrics.height_px == g1.metrics.height_px * 2);

    // End-to-end TextElement paint into SoftwareBackend
    auto root = div()
        .flex().size_full().bg(rgb(0x101010)).p(10)
        .child(text("A").family("TestSans").size(16.0f).color(rgb(0x40D0FF)));

    LayoutTree layout;
    LayoutContext lcx{layout, &cache, 1.0f};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {200, 80});

    Scene scene;
    scene.clear({0, 0, 200, 80});
    PaintContext pcx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, &cache};
    root.paint(layout.bounds(root_id), scene, pcx);
    backend.render(scene, rgb(0x101010), 1.0f);

    // Glyph 'A' starts at x=10, y=10 + (ascent - h) -> pixel (12, 16) must be tinted #40D0FF
    CHECK(backend.pixel_bgra(12, 16) == 0xFF40D0FFu);
}

#ifdef _WIN32
void test_dwrite_rasterizer_dpi_scaling() {
    DWriteFontRasterizer dw;
    CHECK(dw.is_valid());
    FontKey font{"Segoe UI", 14.0f, false};
    RasterizedGlyph g1 = dw.rasterize_glyph(font, 'A', 1.0f);
    RasterizedGlyph g2 = dw.rasterize_glyph(font, 'A', 2.0f);
    CHECK(g1.metrics.width_px > 0 && g1.metrics.height_px > 0);
    CHECK(g2.metrics.width_px > g1.metrics.width_px);
    CHECK(g2.metrics.height_px > g1.metrics.height_px);
    bool has_ink = false;
    for (uint8_t a : g2.alpha8) {
        if (a > 128) { has_ink = true; break; }
    }
    CHECK(has_ink);
}

void test_d3d11_pipeline_initializes_on_desktop() {
    // Creates a tiny hidden Win32 window and verifies D3D11Backend + FL10 instanced shaders compile & init!
    HWND dummy = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(dummy != nullptr);
    D3D11Backend d3d;
    bool ok = d3d.initialize(dummy, 64, 64);
    CHECK(ok);

    // Verify instanced batching: 100 TextureQuads + 20 MsdfIcons -> exactly 2 DrawInstanced calls!
    std::vector<uint8_t> px(4 * 4 * 4, 255);
    TextureHandle tex = d3d.create_rgba8_texture(4, 4, px.data());
    CHECK(tex.valid());
    Scene sc;
    sc.clear({0, 0, 64, 64});
    for (int i = 0; i < 100; ++i) {
        sc.paint_texture({static_cast<float>(i % 32), 0.0f, 8.0f, 8.0f}, tex, {0, 0, 1, 1}, true, rgb(0xFFFFFF));
    }
    for (int i = 0; i < 20; ++i) {
        sc.paint_msdf_icon({static_cast<float>(i % 32), 16.0f, 16.0f, 16.0f}, tex, {0, 0, 1, 1}, rgb(0x5B8DD6), 4.0f);
    }
    d3d.render(sc, rgb(0x141414), 1.0f);
    CHECK(d3d.last_draw_call_count() == 2u);
    d3d.destroy_texture(tex);
    DestroyWindow(dummy);
}

void test_ui_surface_post_to_ui_from_worker_thread() {
    HWND host = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 120, 80, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(host != nullptr);
    UiSurface surface;
    WindowOptions opts{};
    opts.width = 120;
    opts.height = 80;
    opts.backend = PreferredBackend::Software;
    bool attached = surface.attach_to_parent(host, opts, [](Window&) {
        return div().size_full().bg(rgb(0x141414)).into_any();
    });
    CHECK(attached && surface.window() != nullptr);

    int counter = 0;
    std::thread worker([&]() {
        surface.window()->post_to_ui([&]() { counter += 42; });
    });
    worker.join();
    surface.drain_tasks();
    CHECK(counter == 42);
    DestroyWindow(host);
}

void test_gl3_backend_init_and_batched_rendering() {
    HWND dummy = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(dummy != nullptr);
    GL3Backend gl3;
    if (gl3.initialize(dummy, 128, 128)) {
        CHECK(gl3.is_initialized());
        CHECK(gl3.backend_kind() == GpuBackendKind::OpenGL3);

        std::vector<uint8_t> px(4 * 4 * 4, 255);
        TextureHandle tex = gl3.create_rgba8_texture(4, 4, px.data());
        CHECK(tex.valid());

        Scene sc;
        sc.clear({0, 0, 128, 128});
        // 10 rounded quads + shadow -> 1 batch
        for (int i = 0; i < 10; ++i) {
            sc.paint_quad({{static_cast<float>(i * 4), 0.0f, 32.0f, 24.0f}, rgb(0x282830), rgb(0x18181E),
                           GradientDirection::Vertical, rgb(0x40404C), 1.0f, Corners::all(6.0f), true});
        }
        // 100 text glyph TextureQuads -> 1 batch
        for (int i = 0; i < 100; ++i) {
            sc.paint_texture({static_cast<float>(i % 64), 32.0f, 8.0f, 8.0f}, tex, {0, 0, 1, 1}, true, rgb(0xFFFFFF));
        }
        // 20 MSDF icons -> 1 batch
        for (int i = 0; i < 20; ++i) {
            sc.paint_msdf_icon({static_cast<float>(i % 64), 64.0f, 16.0f, 16.0f}, tex, {0, 0, 1, 1}, rgb(0x5B8DD6), 4.0f);
        }

        gl3.render(sc, rgb(0x141414), 1.0f);
        CHECK(gl3.last_draw_call_count() == 3u);
        CHECK(!gl3.has_gl_error());
        gl3.destroy_texture(tex);
    } else {
        // Headless Windows Server runners without a GPU OpenGL 3.x ICD expose only GDI Generic 1.1;
        // verify failed initialization cleans up partial WGL state and guards subsequent calls.
        CHECK(!gl3.is_initialized());
        CHECK(gl3.native_device() == nullptr);
        const uint8_t px[16] = {};
        TextureHandle tex = gl3.create_rgba8_texture(2, 2, px);
        CHECK(!tex.valid());
        Scene sc;
        sc.clear({0, 0, 128, 128});
        gl3.render(sc, rgb(0x141414), 1.0f);
        CHECK(!gl3.present(false).ok());
    }
    DestroyWindow(dummy);
}
#endif

void test_actions_and_keybindings() {
    SoftwareBackend backend;
    HeadlessWindow win(backend);
    ActionRegistry reg;

    int open_count = 0;
    int undo_count = 0;
    reg.bind_key(KeyBinding("secondary-o", "editor::open"));
    reg.bind_key(KeyBinding("ctrl-shift-z", "editor::redo", "canvas"));
    reg.on_action("editor::open", [&](Window&) { ++open_count; });
    reg.on_action("editor::redo", [&](Window&) { ++undo_count; });

    // Secondary+O (Cmd+O on macOS, Ctrl+O on Windows/Linux) dispatches global action
    Modifiers secondary_mods{};
#ifdef __APPLE__
    secondary_mods.super = true;
#else
    secondary_mods.ctrl = true;
#endif
    KeyEvent secondary_o{'O', true, secondary_mods};
    CHECK(reg.handle_key(secondary_o, win));
    CHECK(open_count == 1);

    // Ctrl+Shift+Z only dispatches in "canvas" context
    KeyEvent ctrl_shift_z{'Z', true, {true, true, false}};
    CHECK(!reg.handle_key(ctrl_shift_z, win, "sidebar"));
    CHECK(undo_count == 0);
    CHECK(reg.handle_key(ctrl_shift_z, win, "canvas"));
    CHECK(undo_count == 1);
}

void test_string_id_hover_closure_focus_and_click() {
    SoftwareBackend backend;
    backend.resize(200, 80);
    HeadlessWindow win(backend);
    MockFontRasterizer mock;
    GlyphCache cache(mock, backend.gpu(), 256);

    int clicks = 0;
    auto root = div()
        .flex().flex_row().size_full().p_2().gap_2().bg(rgb(0x141414))
        .child(
            div().id("btn-inc").role(Role::Button).aria_label("Increment").tab_stop(true)
                .w(80).h(40).bg(rgb(0x202020))
                .hover([](StyleRef& s) { s.bg(rgb(0x4080FF)); })
                .text_color(rgb(0xFFFFFF))
                .child("Inc")
                .on_click([&](ClickEvent&, Window&) { ++clicks; })
        )
        .child(
            div().id("btn-reset").role(Role::Button).aria_label("Reset").tab_stop(true)
                .w(80).h(40).bg(rgb(0x202020))
                .child("Reset")
        );

    LayoutTree layout;
    LayoutContext lcx{layout, &cache, 1.0f};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {200, 80});

    // Hover over "btn-inc" at (20, 20)
    HitboxRegistry hitboxes;
    PrepaintContext pcx{layout, hitboxes, {20, 20}, 0, element_id("btn-inc"), false};
    root.prepaint(layout.bounds(root_id), win, pcx);

    const Hitbox* hb = hitboxes.find_by_id(element_id("btn-inc"));
    CHECK(hb != nullptr);
    CHECK(hb->role == Role::Button);
    CHECK(hb->aria_label == "Increment");
    CHECK(hb->tab_stop);

    // Tab focus traversal cycles between btn-inc and btn-reset
    CHECK(hitboxes.next_focus_id(element_id("btn-inc"), false) == element_id("btn-reset"));
    CHECK(hitboxes.next_focus_id(element_id("btn-reset"), false) == element_id("btn-inc"));
    CHECK(hitboxes.next_focus_id(element_id("btn-inc"), true) == element_id("btn-reset"));

    // Click handler fires cleanly
    ClickEvent ce{{20, 20}, {}, false};
    hb->on_click(ce, win);
    CHECK(clicks == 1);

    // Paint verifies hover closure applied #4080FF background to btn-inc
    Scene scene;
    scene.clear({0, 0, 200, 80});
    PaintContext paint_cx{layout, backend.gpu(), 1.0f, {20, 20}, 0.016f, nullptr, &cache};
    root.paint(layout.bounds(root_id), scene, paint_cx);
    backend.render(scene, rgb(0x141414), 1.0f);
    CHECK(backend.pixel_bgra(70, 35) == 0xFF4080FFu);
}

void test_scroll_offset_clipping_and_hittest_primitive() {
    SoftwareBackend backend;
    backend.resize(120, 160);
    HeadlessWindow win(backend);

    float scroll_y = 0.0f;
    float reported_content_h = 0.0f;

    auto build_tree = [&]() {
        auto scroller = div().id("list").flex().flex_col().w(120).h(100).bg(rgb(0x181818))
            .overflow_y_scroll().scroll_y(scroll_y)
            .on_layout([&](Rect, float ch) { reported_content_h = ch; })
            .on_mouse_wheel([&](MouseWheelEvent& ev) {
                scroll_y = std::clamp(scroll_y - ev.delta_y * 50.0f, 0.0f, 200.0f);
                ev.handled = true;
            });
        for (int i = 0; i < 10; ++i) {
            Color c = (i == 0) ? rgb(0xE03030) : (i == 5 ? rgb(0x30D050) : rgb(0x282828));
            scroller.child(div().id(1000ull + static_cast<uint64_t>(i)).w_full().h(30).bg(c));
        }
        return div().flex().flex_col().size_full().bg(rgb(0x101010)).child(std::move(scroller));
    };

    // Frame 1: scroll_y = 0
    {
        auto root = build_tree();
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 160});

        HitboxRegistry hitboxes;
        PrepaintContext pcx{layout, hitboxes, {50, 15}, 0, 0, false, {0, 0, 120, 160}, {0, 0}};
        root.prepaint(layout.bounds(root_id), win, pcx);

        CHECK_NEAR(reported_content_h, 300.0f, 0.01f);
        const Hitbox* h0 = hitboxes.top_hit({50, 15});
        CHECK(h0 != nullptr && h0->id == 1000ull);
        CHECK(hitboxes.find_by_id(1005ull) == nullptr);

        // Wheel over Row 0 bubbles to scroll container ("list")
        const Hitbox* wheel_target = hitboxes.top_wheel_hit({50, 15});
        CHECK(wheel_target != nullptr && wheel_target->id == element_id("list"));

        Scene scene;
        scene.clear({0, 0, 120, 160});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {50, 15}};
        root.paint(layout.bounds(root_id), scene, paint_cx);
        backend.render(scene, rgb(0x101010), 1.0f);

        CHECK(backend.pixel_bgra(50, 15) == 0xFFE03030u);
        CHECK(backend.pixel_bgra(50, 125) == 0xFF101010u);
    }

    // Frame 2: scroll_y = 150 -> Row 5 (y=150..180) shifts to y=0..30, Row 0 is clipped out
    scroll_y = 150.0f;
    {
        auto root = build_tree();
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 160});

        HitboxRegistry hitboxes;
        PrepaintContext pcx{layout, hitboxes, {50, 15}, 0, 0, false, {0, 0, 120, 160}, {0, 0}};
        root.prepaint(layout.bounds(root_id), win, pcx);

        const Hitbox* h5 = hitboxes.top_hit({50, 15});
        CHECK(h5 != nullptr && h5->id == 1005ull);
        CHECK(hitboxes.find_by_id(1000ull) == nullptr);

        Scene scene;
        scene.clear({0, 0, 120, 160});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {50, 15}};
        root.paint(layout.bounds(root_id), scene, paint_cx);
        backend.render(scene, rgb(0x101010), 1.0f);

        CHECK(backend.pixel_bgra(50, 15) == 0xFF30D050u);
        CHECK(backend.pixel_bgra(50, 125) == 0xFF101010u);
    }
}

void test_absolute_clamping_dismiss_and_keyboard_primitives() {
    SoftwareBackend backend;
    backend.resize(400, 300);
    HeadlessWindow win(backend);

    int dismiss_count = 0;
    uint32_t last_cp = 0;
    uint32_t last_key = 0;

    auto root = div()
        .flex().size_full().bg(rgb(0x141414))
        .child(
            div().id("editor").tab_stop(true).role(Role::TextBox).w(200).h(30).bg(rgb(0x202020))
                .on_key([&](KeyEvent& ev, Window&) { last_key = ev.key_code; ev.handled = true; })
                .on_text_input([&](TextInputEvent& ev, Window&) { last_cp = ev.codepoint; ev.handled = true; })
        )
        .child(
            div().id("backdrop").inset_0().on_dismiss([&]() { ++dismiss_count; })
        )
        .child(
            div().id("popover").absolute().left(380).top(290).clamp_to_parent(true)
                .w(180).h(80).bg(rgb(0x282828))
        );

    LayoutTree layout;
    LayoutContext lcx{layout};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {400, 300});

    HitboxRegistry hitboxes;
    PrepaintContext pcx{layout, hitboxes, {200, 200}, 0, element_id("editor"), false, {0, 0, 400, 300}};
    root.prepaint(layout.bounds(root_id), win, pcx);

    // 1) Absolute popover clamped strictly inside 400x300 parent
    const Hitbox* pop = hitboxes.find_by_id(element_id("popover"));
    CHECK(pop != nullptr);
    CHECK(pop->bounds.x >= 4.0f && pop->bounds.right() <= 396.5f);
    CHECK(pop->bounds.y >= 4.0f && pop->bounds.bottom() <= 296.5f);

    // 2) Dismiss primitive reachable via top_dismiss_hit
    const Hitbox* dh = hitboxes.top_dismiss_hit();
    CHECK(dh != nullptr && dh->id == element_id("backdrop"));
    dh->on_dismiss();
    CHECK(dismiss_count == 1);

    // 3) Low-level on_key and on_text_input primitives on Div work for userland editors
    const Hitbox* ed = hitboxes.find_by_id(element_id("editor"));
    CHECK(ed != nullptr && ed->role == Role::TextBox && ed->tab_stop);
    KeyEvent ke{key::Backspace, true, {}};
    ed->on_key(ke, win);
    CHECK(ke.handled && last_key == key::Backspace);
    TextInputEvent te{0x00F1u, false}; // 'ñ'
    ed->on_text_input(te, win);
    CHECK(te.handled && last_cp == 0x00F1u);
}

void test_text_layout_hit_test_x_and_word_wrap() {
    SoftwareBackend backend;
    MockFontRasterizer mock;
    GlyphCache cache(mock, backend.gpu(), 256);
    FontKey font{"TestSans", 10.0f, false}; // advance = 6.0f per codepoint

    // Multi-byte UTF-8 "AñB" -> byte offsets: 'A'=[0,1), 'ñ'=[1,3), 'B'=[3,4)
    TextLayout tl = cache.layout_text("A\xC3\xB1""B", font, 1.0f);
    CHECK(tl.clusters.size() == 3);
    CHECK(tl.hit_test_x(0.0f) == 0);
    CHECK(tl.hit_test_x(2.0f) == 0);
    CHECK(tl.hit_test_x(4.0f) == 1);  // after 'A' midpoint
    CHECK(tl.hit_test_x(10.0f) == 3); // after 'ñ' midpoint (byte 3, never byte 2!)
    CHECK(tl.hit_test_x(50.0f) == 4); // past end

    // Word wrap: 6px per char, max_width = 50px (~8 chars per line)
    TextLayout wrapped = cache.layout_text_wrapped("hello world from prismaui", font, 1.0f, 50.0f);
    CHECK(wrapped.line_count >= 3);
    CHECK(wrapped.size.width <= 50.1f);
    CHECK(wrapped.size.height >= 3.0f * 12.5f - 0.1f);
}

void test_software_backend_1280x760_studio_frame_performance() {
    const Theme theme = Theme::dark();
    SoftwareBackend backend;
    backend.resize(1280, 760);

    // Simulate a realistic full 1280x760 studio frame: dark gradient backdrop, 2 side panels with
    // rounded bordered cards + shadows, a 720x520 document texture + 28px drop shadow, and 120 glyphs.
    std::vector<uint8_t> doc(720 * 520 * 4, 240);
    TextureHandle doc_tex = backend.create_rgba8_texture(720, 520, doc.data());
    std::vector<uint8_t> atlas(64 * 64 * 4, 255);
    TextureHandle glyph_tex = backend.create_rgba8_texture(64, 64, atlas.data());

    Scene sc;
    sc.clear({0, 0, 1280, 760});
    // Full-screen gradient backdrop
    QuadPrimitive bg{};
    bg.bounds = {0, 0, 1280, 760};
    bg.background = theme.bg_canvas;
    bg.background_end = theme.bg_surface;
    bg.gradient = GradientDirection::Vertical;
    sc.paint_quad(bg);
    // Left & right studio panels with rounded cards & shadows
    for (float px : {0.0f, 1040.0f}) {
        sc.paint_quad({{px, 34, 240, 702}, theme.bg_panel, theme.bg_panel, GradientDirection::None, theme.border_subtle, 1.0f, {}, true});
        sc.paint_shadow({{px + 12, 80, 216, 520}, Corners::all(8.0f), {{0, 4}, 10.0f, -1.0f, {0, 0, 0, 0.42f}}});
        sc.paint_quad({{px + 12, 80, 216, 520}, theme.bg_elevated, theme.bg_surface, GradientDirection::Vertical, theme.border_subtle, 1.0f, Corners::all(8.0f), true});
        for (int i = 0; i < 12; ++i) {
            sc.paint_quad({{px + 20, 92.0f + i * 34.0f, 200, 28}, theme.bg_control, theme.bg_control, GradientDirection::None, theme.border, 1.0f, Corners::all(6.0f), true});
        }
    }
    // Document shadow + 720x520 document texture
    sc.paint_shadow({{280, 120, 720, 520}, Corners::all(2.0f), {{0, 10}, 28.0f, 0.0f, {0, 0, 0, 0.55f}}});
    sc.paint_texture({280, 120, 720, 520}, doc_tex);
    // 120 tinted text glyph quads
    for (int i = 0; i < 120; ++i) {
        sc.paint_texture({28.0f + (i % 20) * 8.0f, 100.0f + (i / 20) * 34.0f, 7.0f, 12.0f},
                         glyph_tex, {0, 0, 0.125f, 0.25f}, true, theme.text);
    }

    // 1) Measure full-frame SSE2 rasterization (forcing full_dirty each frame)
    backend.render(sc, theme.bg_surface, 1.0f);
    auto t0 = std::chrono::steady_clock::now();
    constexpr int kFrames = 10;
    for (int f = 0; f < kFrames; ++f) {
        backend.invalidate_all();
        backend.render(sc, theme.bg_surface, 1.0f);
    }
    auto t1 = std::chrono::steady_clock::now();
    double full_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
    std::printf("  [Bench] SoftwareBackend 1280x760 FULL frame (SSE2): %.2f ms (%.0f FPS)\n",
                full_ms, 1000.0 / std::max(0.01, full_ms));
#if defined(__OPTIMIZE__) && !defined(__SANITIZE_ADDRESS__)
    const double max_full_ms = (std::getenv("CI") != nullptr) ? 60.0 : 16.0;
    CHECK(full_ms < max_full_ms);
#else
    CHECK(full_ms < 250.0);
#endif

    // 2) Measure dirty-rect partial update (toggling hover color on 1 single 200x28 button!)
    Scene sc_hover = sc;
    // Rebuild with one button highlighted
    auto build_scene = [&](Color btn0_color) {
        Scene s;
        s.clear({0, 0, 1280, 760});
        s.paint_quad(bg);
        for (float px : {0.0f, 1040.0f}) {
            s.paint_quad({{px, 34, 240, 702}, theme.bg_panel, theme.bg_panel, GradientDirection::None, theme.border_subtle, 1.0f, {}, true});
            s.paint_shadow({{px + 12, 80, 216, 520}, Corners::all(8.0f), {{0, 4}, 10.0f, -1.0f, {0, 0, 0, 0.42f}}});
            s.paint_quad({{px + 12, 80, 216, 520}, theme.bg_elevated, theme.bg_surface, GradientDirection::Vertical, theme.border_subtle, 1.0f, Corners::all(8.0f), true});
            for (int i = 0; i < 12; ++i) {
                Color c = (px == 0.0f && i == 0) ? btn0_color : theme.bg_control;
                s.paint_quad({{px + 20, 92.0f + i * 34.0f, 200, 28}, c, c, GradientDirection::None, theme.border, 1.0f, Corners::all(6.0f), true});
            }
        }
        s.paint_shadow({{280, 120, 720, 520}, Corners::all(2.0f), {{0, 10}, 28.0f, 0.0f, {0, 0, 0, 0.55f}}});
        s.paint_texture({280, 120, 720, 520}, doc_tex);
        return s;
    };

    Scene s_idle = build_scene(theme.bg_control);
    Scene s_hot  = build_scene(theme.accent);
    backend.invalidate_all();
    backend.render(s_idle, theme.bg_surface, 1.0f);

    auto td0 = std::chrono::steady_clock::now();
    for (int f = 0; f < 20; ++f) {
        backend.render((f & 1) ? s_idle : s_hot, theme.bg_surface, 1.0f);
    }
    auto td1 = std::chrono::steady_clock::now();
    double dirty_ms = std::chrono::duration<double, std::milli>(td1 - td0).count() / 20.0;
    std::printf("  [Bench] SoftwareBackend 1280x760 DIRTY-RECT hover:  %.3f ms (%.0f FPS)\n",
                dirty_ms, 1000.0 / std::max(0.001, dirty_ms));

    // Verify dirty rect was tightly scoped to the single 200x28 button (not full 1280x760!)
    Rect dr = backend.last_dirty_rect_px();
    CHECK(dr.w <= 205.0f && dr.h <= 32.0f);
#if defined(__OPTIMIZE__) && !defined(__SANITIZE_ADDRESS__)
    CHECK(dirty_ms < 1.0);
#else
    CHECK(dirty_ms < 25.0);
#endif

    // Verify exact pixel update on the hovered button
    backend.render(s_hot, theme.bg_surface, 1.0f);
    CHECK(backend.pixel_bgra(100, 106) == 0xFF3B82F6u);

    backend.destroy_texture(doc_tex);
    backend.destroy_texture(glyph_tex);
}

void test_rounded_sdf_clip_elision_and_focus_visible() {
    SoftwareBackend backend;
    backend.resize(120, 120);
    HeadlessWindow win(backend);

    // 1) Rounded SDF clip: 100x100 container with radius 24 clips its solid red child at corners!
    {
        auto root = div().flex().size_full().bg(rgb(0x101010)).items_center().justify_center()
            .child(
                div().w(100).h(100).rounded(24).overflow_hidden()
                    .child(div().size_full().bg(rgb(0xE02020)))
            );
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 120, 120}};
        root.prepaint(layout.bounds(root_id), win, pcx);
        Scene sc;
        sc.clear({0, 0, 120, 120});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}};
        root.paint(layout.bounds(root_id), sc, paint_cx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);

        // Center (60, 60) is red; top-left corner of child (12, 12) is clipped by radius 24 -> #101010!
        CHECK(backend.pixel_bgra(60, 60) == 0xFFE02020u);
        CHECK(backend.pixel_bgra(12, 12) == 0xFF101010u);
    }

    // 2) Focus-visible: keyboard focus shows #6BA4FF focus ring, mouse focus does NOT!
    auto render_focus = [&](bool focus_vis) {
        auto root = div().flex().size_full().bg(rgb(0x101010))
            .child(div().id("fbtn").tab_stop(true).w(80).h(40).bg(rgb(0x202020)));
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, element_id("fbtn"), focus_vis, {0, 0, 120, 120}};
        root.prepaint(layout.bounds(root_id), win, pcx);
        Scene sc;
        sc.clear({0, 0, 120, 120});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}};
        root.paint(layout.bounds(root_id), sc, paint_cx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);
        return backend.pixel_bgra(1, 20); // left border pixel of button
    };
    CHECK(render_focus(false) == 0xFF202020u); // mouse click -> no focus ring
    CHECK(render_focus(true)  == 0xFF6BA4FFu); // Tab keyboard -> focus ring visible!

    // 3) Text elision truncates cleanly within max_width with "..."
    MockFontRasterizer mock;
    GlyphCache cache(mock, backend.gpu(), 256);
    FontKey font{"TestSans", 10.0f, false}; // 6px per char
    TextLayout elided = cache.layout_text_elided("Hello World From PrismaUI", font, 1.0f, 50.0f);
    CHECK(elided.size.width <= 50.1f);
    CHECK(elided.clusters.size() <= 8);
}

void test_status_and_log_callback() {
    Status ok = Status::Ok();
    CHECK(ok.ok());
    CHECK(static_cast<bool>(ok));
    CHECK(ok.code == StatusCode::Ok);

    Status lost = Status::error(StatusCode::DeviceLost, "D3D11 device reset");
    CHECK(!lost.ok());
    CHECK(lost.code == StatusCode::DeviceLost);
    CHECK(lost.message == "D3D11 device reset");

    // Per-instance log callback (zero globals) + opt-in WinTab defaults to false
    WindowOptions opts{};
    CHECK(opts.enable_wintab == false);
    int log_hits = 0;
    LogLevel last_lvl = LogLevel::Debug;
    std::string last_msg;
    opts.log_callback = [&](LogLevel lvl, std::string_view msg) {
        ++log_hits;
        last_lvl = lvl;
        last_msg = std::string(msg);
    };
    opts.log_callback(LogLevel::Warning, "Degrading to Software");
    CHECK(log_hits == 1);
    CHECK(last_lvl == LogLevel::Warning);
    CHECK(last_msg == "Degrading to Software");

    // SoftwareBackend::present returns Status::Ok()
    SoftwareBackend backend;
    backend.resize(32, 32);
    CHECK(backend.present(false).ok());
}

void test_pointer_event_and_coalesced_samples() {
    SoftwareBackend backend;
    backend.resize(200, 200);
    HeadlessWindow win(backend);

    size_t received_samples = 0;
    PointerType received_type = PointerType::Mouse;
    float max_pressure = 0.0f;

    auto root = div().id("tablet-canvas").w(200).h(200)
        .on_pointer([&](PointerEvent& ev) {
            received_type = ev.pointer_type;
            received_samples = ev.coalesced.size();
            for (const auto& s : ev.coalesced) {
                max_pressure = std::max(max_pressure, s.pressure);
            }
            ev.handled = true;
        });

    LayoutTree layout;
    LayoutContext lcx{layout};
    auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
    layout.compute(root_id, {200, 200});
    HitboxRegistry hb;
    PrepaintContext pcx{layout, hb, {50, 50}, 0, 0, false, {0, 0, 200, 200}};
    root.prepaint(layout.bounds(root_id), win, pcx);

    const Hitbox* hit = hb.top_hit({50, 50});
    CHECK(hit != nullptr);
    CHECK(static_cast<bool>(hit->on_pointer));

    PointerEvent pe{};
    pe.pointer_id = 7;
    pe.pointer_type = PointerType::Pen;
    pe.action = PointerAction::Move;
    pe.is_primary = true;
    pe.buttons_mask = pointer_buttons::Left;
    pe.coalesced.push_back({{40, 50}, 0.25f, 10.0f, -5.0f, 0.0f, 1000});
    pe.coalesced.push_back({{45, 50}, 0.60f, 12.0f, -4.0f, 0.0f, 5000});
    pe.coalesced.push_back({{50, 50}, 0.85f, 14.0f, -3.0f, 0.0f, 9000});
    pe.sample = pe.coalesced.back();
    hit->on_pointer(pe);

    CHECK(pe.handled);
    CHECK(received_type == PointerType::Pen);
    CHECK(received_samples == 3);
    CHECK(std::abs(max_pressure - 0.85f) < 1e-4f);
}


void test_nested_clips_z_hover_auto_id_and_texture_subrect() {
    SoftwareBackend backend;
    backend.resize(120, 120);
    HeadlessWindow win(backend);

    // 1) Nested rounded clip + rectangular inner clip + second rounded clip:
    //    Outer rounded(24) at [10,10,100,100] -> rect overflow_hidden at [10,10,100,60] -> red fill.
    //    The rectangular inner clip must NOT erase the parent's top-left/top-right rounded corners!
    {
        auto root = div().size_full().bg(rgb(0x101010))
            .child(
                div().absolute().left(10).top(10).w(100).h(100).rounded(24).overflow_hidden()
                    .child(
                        div().w(100).h(60).overflow_hidden()
                            .child(div().w(100).h(100).rounded(16).overflow_hidden()
                                .child(div().size_full().bg(rgb(0xE02020))))
                    )
            );
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 120, 120}};
        root.prepaint(layout.bounds(root_id), win, pcx);
        Scene sc;
        sc.clear({0, 0, 120, 120});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, &hb};
        root.paint(layout.bounds(root_id), sc, paint_cx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);

        CHECK(backend.pixel_bgra(60, 40) == 0xFFE02020u); // inside all 3 clips -> red
        CHECK(backend.pixel_bgra(12, 12) == 0xFF101010u); // clipped by outer rounded(24) corner!
        CHECK(backend.pixel_bgra(60, 80) == 0xFF101010u); // clipped by inner rect h=60!
    }

    // 2) Z-order :hover occlusion (BlockMouse modal blocks underlying button hover; Passthrough allows it)
    auto render_hover_with_overlay = [&](bool passthrough) {
        auto root = div().size_full().bg(rgb(0x101010))
            .child(
                div().id("under-btn").w(100).h(100).bg(rgb(0x202020))
                    .hover([](StyleRef& s) { s.bg(rgb(0x00CC44)); })
            )
            .child(
                (passthrough ? div().inset_0().passthrough(true) : div().inset_0().block_mouse(true))
            );
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {40, 40}, 0, 0, false, {0, 0, 120, 120}};
        root.prepaint(layout.bounds(root_id), win, pcx);
        hb.resolve_hover({40, 40}, 0);
        Scene sc;
        sc.clear({0, 0, 120, 120});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {40, 40}, 0.016f, nullptr, nullptr, {}, &hb};
        root.paint(layout.bounds(root_id), sc, paint_cx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);
        return backend.pixel_bgra(40, 40);
    };
    CHECK(render_hover_with_overlay(false) == 0xFF202020u); // absolute overlay blocks hover!
    CHECK(render_hover_with_overlay(true)  == 0xFF00CC44u); // passthrough overlay allows hover!

    // 3) Auto-ID allocation: div().on_click(...) without .id() registers hitbox and fires click
    {
        int clicks = 0;
        uint32_t seen_clicks = 0;
        auto root = div().w(80).h(40).on_click([&](ClickEvent& ev, Window&) {
            ++clicks;
            seen_clicks = ev.click_count;
        });
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {120, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {20, 20}, 0, 0, false, {0, 0, 120, 120}};
        root.prepaint(layout.bounds(root_id), win, pcx);
        const Hitbox* hit = hb.top_hit({20, 20});
        CHECK(hit != nullptr && hit->id != 0 && static_cast<bool>(hit->on_click));
        ClickEvent cev{{20, 20}, {}, false, 2};
        hit->on_click(cev, win);
        CHECK(clicks == 1 && seen_clicks == 2);
    }

    // 4) Non-destructive multi-page GlyphCache overflow (page 0 texture stays alive when page 1 allocates)
    {
        MockFontRasterizer mock;
        GlyphCache tiny_cache(mock, backend.gpu(), 128); // 128x128 page forces multi-page spill with 28px glyphs
        FontKey fk{"TestSans", 28.0f, false};
        const CachedGlyph& g_a = tiny_cache.get_glyph(fk, 'A', 1.0f);
        TextureHandle page0_tex = tiny_cache.atlas_texture(g_a.page_index);
        Rect page0_uv = g_a.uv_rect;
        CHECK(page0_tex.valid() && g_a.page_index == 0);
        for (uint32_t cp = 0x100u; cp < 0x160u; ++cp) {
            (void)tiny_cache.get_glyph(fk, cp, 1.0f);
        }
        CHECK(tiny_cache.page_count() >= 2);
        const CachedGlyph& g_a_after = tiny_cache.get_glyph(fk, 'A', 1.0f);
        CHECK(tiny_cache.atlas_texture(g_a_after.page_index).id == page0_tex.id);
        CHECK_NEAR(g_a_after.uv_rect.x, page0_uv.x, 1e-6f);
    }

    // 5) Sub-rect strided update_rgba8_texture (no last-row OOB read!) + Premultiplied AlphaMode + device_epoch
    {
        TextureHandle tex = backend.create_rgba8_texture(8, 8, nullptr);
        CHECK(backend.owns_texture(tex));
        // Tightly allocated buffer for 4 rows of stride 64, except last row only needs 4*4=16 bytes if safe!
        // Allocate exact (3 * 64 + 16) bytes so any OOB read past row 3's 4 pixels triggers ASan immediately!
        std::vector<uint8_t> sub_buf(3 * 64 + 4 * 4, 0);
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                size_t idx = static_cast<size_t>(r) * 64 + static_cast<size_t>(c) * 4;
                // Premultiplied 50% red: R=128, G=0, B=0, A=128
                sub_buf[idx + 0] = 128;
                sub_buf[idx + 1] = 0;
                sub_buf[idx + 2] = 0;
                sub_buf[idx + 3] = 128;
            }
        }
        CHECK(backend.update_rgba8_texture(tex, 2, 2, 4, 4, sub_buf.data(), 64));

        Scene sc;
        sc.clear({0, 0, 16, 16});
        sc.paint_texture({0, 0, 16, 16}, tex, {0.25f, 0.25f, 0.5f, 0.5f}, true,
                         {1, 1, 1, 1}, AlphaMode::Premultiplied);
        backend.resize(16, 16);
        backend.invalidate_all();
        backend.render(sc, {0, 0, 0, 1}, 1.0f);
        // Premultiplied R=128 over black = 128 (whereas straight alpha would wrongly double-darken to ~64!)
        uint32_t px_val = backend.pixel_bgra(8, 8);
        uint8_t r_ch = static_cast<uint8_t>((px_val >> 16) & 0xFFu);
        CHECK(r_ch >= 126 && r_ch <= 130);

        // Simulate DeviceLost epoch bump -> stale texture handle rejected cleanly
        backend.set_device_epoch(backend.device_epoch() + 1);
        CHECK(!backend.owns_texture(tex));
        CHECK(!backend.update_rgba8_texture(tex, 0, 0, 1, 1, sub_buf.data(), 4));
    }

    // 6) Modifiers::super & context-priority ActionRegistry
    {
        ActionRegistry reg;
        std::string fired;
        reg.on_action("global.k", [&](Window&) { fired = "global"; });
        reg.on_action("editor.k", [&](Window&) { fired = "editor"; });
        reg.bind_key({"super-k", "global.k", ""});
        reg.bind_key({"super-k", "editor.k", "Editor"});

        Modifiers super_mod{};
        super_mod.super = true;
        KeyEvent kev{'K', true, super_mod, false};
        CHECK(reg.handle_key(kev, win, "Editor") && fired == "editor");
        CHECK(reg.handle_key(kev, win, "") && fired == "global");
    }
}


void test_arena_destructors_state_entities_focus_and_capture_bubble() {
    SoftwareBackend backend;
    backend.resize(200, 160);
    HeadlessWindow win(backend);

    // 1) FrameArena non-trivial LIFO destructors + STL ArenaAllocator
    {
        FrameArena arena(512);
        std::vector<int> order;
        struct Probe {
            std::vector<int>* log;
            int id;
            std::string heap_payload;
            Probe(std::vector<int>* l, int i) : log(l), id(i), heap_payload(64, 'x') {}
            ~Probe() { log->push_back(id); }
        };
        arena.create<Probe>(&order, 1);
        arena.create<Probe>(&order, 2);
        arena.create<Probe>(&order, 3);
        CHECK(arena.pending_destructor_count() == 3);

        std::vector<int, ArenaAllocator<int>> a_vec{ArenaAllocator<int>(arena)};
        for (int i = 0; i < 32; ++i) a_vec.push_back(i * 2);
        CHECK(a_vec[15] == 30);

        arena.reset();
        CHECK(arena.pending_destructor_count() == 0);
        CHECK(order.size() == 3 && order[0] == 3 && order[1] == 2 && order[2] == 1);
    }

    // 2) Zero-heap arena-allocated Element tree (Div + TextElement inside FrameArena)
    {
        win.frame_arena().reset();
        {
            ElementPtr root = div().w(200).h(160).bg(rgb(0x181818))
                .child_in(win.frame_arena(), div().w(100).h(50).bg(rgb(0x2288FF)))
                .child_in(win.frame_arena(), "Arena Label")
                .into_any_in(win.frame_arena());
            CHECK(win.frame_arena().bytes_used() >= sizeof(Div) * 2);

            LayoutTree layout;
            LayoutContext lcx{layout};
            auto rid = root->request_layout(kInvalidLayoutNode, lcx);
            layout.compute(rid, {200, 160});
            HitboxRegistry hb;
            PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 200, 160}};
            root->prepaint(layout.bounds(rid), win, pcx);
            Scene sc;
            sc.clear({0, 0, 200, 160});
            PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, &hb};
            root->paint(layout.bounds(rid), sc, paint_cx);
            backend.invalidate_all();
            backend.render(sc, rgb(0x181818), 1.0f);
            CHECK(backend.pixel_bgra(20, 20) == 0xFF2288FFu);
        }
        win.frame_arena().reset();
    }

    // 3) StateStore: retained use_state<T> across frames + automatic GC on unmount + persisted state
    {
        win.state_store().clear();
        win.state_store().begin_frame();
        int& counter = win.use_state<int>("my-counter", 10);
        int& saved   = win.use_persisted_state<int>("my-saved", 500);
        CHECK(counter == 10 && saved == 500);
        counter = 42;
        saved = 777;
        win.state_store().end_frame();

        // Frame 2: counter still mounted -> retains 42
        win.state_store().begin_frame();
        CHECK(win.use_state<int>("my-counter", 10) == 42);
        win.state_store().end_frame();

        // Frame 3: neither visited -> ephemeral counter swept by GC, persisted state survives!
        win.state_store().begin_frame();
        win.state_store().end_frame();
        CHECK(win.state_store().size() == 1);

        // Frame 4: remounting counter re-initializes to 10; persisted state is still 777
        win.state_store().begin_frame();
        CHECK(win.use_state<int>("my-counter", 10) == 10);
        CHECK(win.use_persisted_state<int>("my-saved", 500) == 777);
        win.state_store().end_frame();
    }

    // 4) EntityStore: Entity<T>, observe, update_entity, unobserve, destroy_entity
    {
        struct DocModel {
            int zoom_pct = 100;
            std::string name = "Untitled";
        };
        Entity<DocModel> doc = win.create_entity<DocModel>();
        CHECK(doc.valid());
        CHECK(win.read_entity(doc) != nullptr && win.read_entity(doc)->zoom_pct == 100);

        int obs_calls = 0;
        int last_zoom = 0;
        Subscription sub = win.observe<DocModel>(doc, [&](const DocModel& m, Window&) {
            ++obs_calls;
            last_zoom = m.zoom_pct;
        });
        CHECK(sub.valid());

        CHECK(win.update_entity<DocModel>(doc, [](DocModel& m) {
            m.zoom_pct = 250;
            m.name = "MixBus";
        }));
        CHECK(obs_calls == 1 && last_zoom == 250);
        CHECK(win.read_entity(doc)->name == "MixBus");

        sub.cancel();
        CHECK(!sub.valid());
        win.update_entity<DocModel>(doc, [](DocModel& m) { m.zoom_pct = 300; });
        CHECK(obs_calls == 1); // observer detached cleanly

        CHECK(win.destroy_entity(doc));
        CHECK(win.read_entity(doc) == nullptr);
    }

    // 5) FocusHandle + hierarchical key_context_chain + Capture/Bubble ancestor chain
    {
        FocusHandle fh_a = win.create_focus_handle();
        FocusHandle fh_b = win.create_focus_handle();
        CHECK(fh_a.valid() && fh_b.valid() && fh_a != fh_b);
        fh_b.focus(win);
        CHECK(fh_b.is_focused(win) && !fh_a.is_focused(win));

        std::vector<std::string> phases;
        auto root = div().id("workspace").w(200).h(160).key_context("Workspace")
            .on_key_capture([&](KeyEvent&, Window&) { phases.push_back("workspace:capture"); })
            .on_key([&](KeyEvent&, Window&) { phases.push_back("workspace:bubble"); })
            .child(
                div().id("editor").w(180).h(120).key_context("Editor")
                    .on_key_capture([&](KeyEvent&, Window&) { phases.push_back("editor:capture"); })
                    .on_key([&](KeyEvent&, Window&) { phases.push_back("editor:bubble"); })
                    .child(
                        div().track_focus(fh_b).w(100).h(40).key_context("Input")
                            .on_key_capture([&](KeyEvent&, Window&) { phases.push_back("input:capture"); })
                            .on_key([&](KeyEvent&, Window&) { phases.push_back("input:bubble"); })
                    )
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {200, 160});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, win.focused_id(), true, {0, 0, 200, 160}};
        root.prepaint(layout.bounds(rid), win, pcx);

        const Hitbox* target = hb.find_by_id(fh_b.id);
        CHECK(target != nullptr);
        CHECK(target->key_context_chain.size() == 3);
        CHECK(target->key_context_chain[0] == "Workspace");
        CHECK(target->key_context_chain[1] == "Editor");
        CHECK(target->key_context_chain[2] == "Input");

        // Verify hierarchical ActionRegistry resolution: Input overrides Editor, Workspace still reachable!
        ActionRegistry reg;
        std::string action_hit;
        reg.on_action("ws.save", [&](Window&) { action_hit = "ws.save"; });
        reg.on_action("ed.undo", [&](Window&) { action_hit = "ed.undo"; });
        reg.on_action("in.undo", [&](Window&) { action_hit = "in.undo"; });
        reg.bind_key({"ctrl-s", "ws.save", "Workspace"});
        reg.bind_key({"ctrl-z", "ed.undo", "Editor"});
        reg.bind_key({"ctrl-z", "in.undo", "Input"});

        Modifiers ctrl_m{}; ctrl_m.ctrl = true;
        CHECK(reg.handle_key_chain(KeyEvent{'Z', true, ctrl_m, false}, win, target->key_context_chain));
        CHECK(action_hit == "in.undo");
        CHECK(reg.handle_key_chain(KeyEvent{'S', true, ctrl_m, false}, win, target->key_context_chain));
        CHECK(action_hit == "ws.save");

        // Verify Capture -> Bubble ancestor dispatch order
        std::vector<const Hitbox*> chain;
        hb.ancestor_chain(fh_b.id, chain);
        CHECK(chain.size() == 3);
        KeyEvent kev{'X', true, {}, false, EventPhase::Capture};
        for (const Hitbox* h : chain) {
            if (h->on_key_capture) h->on_key_capture(kev, win);
        }
        kev.phase = EventPhase::Bubble;
        for (int i = static_cast<int>(chain.size()) - 1; i >= 0; --i) {
            if (chain[static_cast<size_t>(i)]->on_key) chain[static_cast<size_t>(i)]->on_key(kev, win);
        }
        CHECK(phases.size() == 6);
        CHECK(phases[0] == "workspace:capture" && phases[1] == "editor:capture" && phases[2] == "input:capture");
        CHECK(phases[3] == "input:bubble" && phases[4] == "editor:bubble" && phases[5] == "workspace:bubble");
    }
}


void test_flexbox_wrap_virtual_list_portals_and_dnd() {
    SoftwareBackend backend;
    backend.resize(300, 240);
    HeadlessWindow win(backend);

    // 1) % inside Auto parent two-stage resolution:
    //    An Auto-width column card with p(10), a 120x20 header, and a w_full() (100%) divider
    //    must size the card to 140px (NOT 300px viewport!), and arrange the divider to 120px!
    {
        LayoutTree tree;
        FlexStyle root_s{};
        root_s.direction = FlexDirection::Column;
        root_s.align_items = AlignItems::Start;
        root_s.width = Length::px(300.0f);
        root_s.height = Length::px(240.0f);
        auto root_id = tree.add_node(root_s);

        FlexStyle card_s{};
        card_s.direction = FlexDirection::Column;
        card_s.padding = Edges::all(10.0f);
        auto card_id = tree.add_node(card_s, root_id);

        FlexStyle hdr_s{};
        hdr_s.width = Length::px(120.0f);
        hdr_s.height = Length::px(20.0f);
        auto hdr_id = tree.add_node(hdr_s, card_id);

        FlexStyle div_s{};
        div_s.width = Length::percent(100.0f);
        div_s.height = Length::px(2.0f);
        auto div_id = tree.add_node(div_s, card_id);

        tree.compute(root_id, {300.0f, 240.0f});
        CHECK_NEAR(tree.bounds(card_id).w, 140.0f, 0.01f);
        CHECK_NEAR(tree.bounds(hdr_id).w, 120.0f, 0.01f);
        CHECK_NEAR(tree.bounds(div_id).w, 120.0f, 0.01f);
    }

    // 2) flex_wrap, row_gap/col_gap, flex_basis, align_self, align_content, aspect_ratio,
    //    right/bottom absolute insets, and overflow_x_scroll + 2D content_size
    {
        Rect wrap_b{}, ar_b{}, stretch_abs_b{}, br_abs_b{}, hscroll_b{};
        Size hscroll_content{};
        std::vector<Rect> chip_bounds(5);

        auto root = div().w(300).h(240).flex_col()
            .child(
                div().w(200).h(90).flex_row().flex_wrap().col_gap(10).row_gap(8).content_between()
                    .on_layout_2d([&](Rect b, Size) { wrap_b = b; })
                    .child(div().basis(60).h(20).on_layout([&](Rect b, float) { chip_bounds[0] = b; }))
                    .child(div().basis(60).h(20).on_layout([&](Rect b, float) { chip_bounds[1] = b; }))
                    .child(div().basis(60).h(20).on_layout([&](Rect b, float) { chip_bounds[2] = b; }))
                    .child(div().basis(60).h(30).on_layout([&](Rect b, float) { chip_bounds[3] = b; }))
                    .child(div().basis(60).h(16).self_end().on_layout([&](Rect b, float) { chip_bounds[4] = b; }))
            )
            .child(
                div().w(160).aspect_ratio(16.0f / 9.0f)
                    .on_layout([&](Rect b, float) { ar_b = b; })
            )
            .child(
                div().w(150).h(30).flex_row().overflow_x_scroll().gap(10)
                    .on_layout_2d([&](Rect b, Size cs) { hscroll_b = b; hscroll_content = cs; })
                    .child(div().w(80).h(20))
                    .child(div().w(80).h(20))
                    .child(div().w(80).h(20))
            )
            .child(
                div().absolute().left(12).right(18).top(8).h(14)
                    .on_layout([&](Rect b, float) { stretch_abs_b = b; })
            )
            .child(
                div().absolute().right(10).bottom(12).w(40).h(20)
                    .on_layout([&](Rect b, float) { br_abs_b = b; })
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {300, 240});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 300, 240}};
        root.prepaint(layout.bounds(rid), win, pcx);

        // 3 items of 60px + 2*10px col_gap = 200px fit on line 0; items 3 & 4 wrap to line 1!
        CHECK_NEAR(chip_bounds[0].y, wrap_b.y, 0.01f);
        CHECK_NEAR(chip_bounds[1].x, wrap_b.x + 70.0f, 0.01f);
        CHECK_NEAR(chip_bounds[2].x, wrap_b.x + 140.0f, 0.01f);
        // Line 1 pushed to bottom by content_between() (90 - 30 = 60)
        CHECK_NEAR(chip_bounds[3].x, wrap_b.x, 0.01f);
        CHECK_NEAR(chip_bounds[3].y, wrap_b.y + 60.0f, 0.01f);
        // Chip 4 has h=16 and self_end() inside a 30px tall line -> y = 60 + (30 - 16) = 74
        CHECK_NEAR(chip_bounds[4].y, wrap_b.y + 74.0f, 0.01f);

        // Aspect ratio 16:9 on w=160 -> h=90
        CHECK_NEAR(ar_b.w, 160.0f, 0.01f);
        CHECK_NEAR(ar_b.h, 90.0f, 0.01f);

        // Horizontal scroll preserves 3*80 + 2*10 = 260px content width inside 150px viewport
        CHECK_NEAR(hscroll_b.w, 150.0f, 0.01f);
        CHECK_NEAR(hscroll_content.width, 260.0f, 0.01f);

        // Absolute stretch left(12)+right(18) inside 300px -> w = 270; right(10)+bottom(12) -> x=250, y=208
        CHECK_NEAR(stretch_abs_b.x, 12.0f, 0.01f);
        CHECK_NEAR(stretch_abs_b.w, 270.0f, 0.01f);
        CHECK_NEAR(br_abs_b.x, 250.0f, 0.01f);
        CHECK_NEAR(br_abs_b.y, 208.0f, 0.01f);
    }

    // 3) Mechanical VirtualList: 100,000 uniform rows + 10,000 variable-height rows
    {
        size_t instantiated = 0;
        size_t clicked_row = 999999;
        // Viewport h=100, row height=20, scroll=50000*20=1,000,000 -> visible rows [50000..50005]
        auto vlist = virtual_list(100000, 20.0f, 1000000.0f, [&](size_t idx, Window&) -> ElementPtr {
            ++instantiated;
            return div().w_full().h(20).bg((idx == 50001) ? rgb(0x22AA55) : rgb(0x202020))
                .on_click([&, idx](ClickEvent&, Window&) { clicked_row = idx; })
                .into_any();
        }).w(200).h(100).overscan(1);

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = vlist.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {200, 100});
        CHECK(layout.node_count() == 1); // O(1) in outer LayoutTree!

        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {50, 30}, 0, 0, false, {0, 0, 200, 100}};
        vlist.prepaint(layout.bounds(rid), win, pcx);

        // Only ~8 rows instantiated out of 100,000!
        CHECK(instantiated >= 6 && instantiated <= 10);
        CHECK_NEAR(vlist.total_extent(), 2000000.0f, 0.1f);

        // Row 50001 is at y = [20..40); clicking at (50, 30) hits row 50001!
        const Hitbox* row_hit = hb.top_hit({50, 30});
        CHECK(row_hit != nullptr && static_cast<bool>(row_hit->on_click));
        ClickEvent cev{{50, 30}, {}, false, 1};
        row_hit->on_click(cev, win);
        CHECK(clicked_row == 50001);

        Scene sc;
        sc.clear({0, 0, 300, 240});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {50, 30}, 0.016f, nullptr, nullptr, {}, &hb};
        vlist.paint(layout.bounds(rid), sc, paint_cx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);
        CHECK(backend.pixel_bgra(50, 30) == 0xFF22AA55u);

        // Variable-extent virtual list: alternating 20px / 40px rows (60px per pair)
        size_t var_built = 0;
        std::vector<size_t> seen_indices;
        auto var_list = virtual_list_variable(
            10000,
            [](size_t idx) { return (idx % 2 == 0) ? 20.0f : 40.0f; },
            3000.0f, // 3000 / 60 = 50 pairs -> starts right at index 100!
            [&](size_t idx, Window&) -> ElementPtr {
                ++var_built;
                seen_indices.push_back(idx);
                return div().w_full().h((idx % 2 == 0) ? 20.0f : 40.0f).into_any();
            }
        ).w(200).h(90).overscan(0);

        LayoutTree vtree;
        LayoutContext vlcx{vtree};
        auto vrid = var_list.request_layout(kInvalidLayoutNode, vlcx);
        vtree.compute(vrid, {200, 90});
        HitboxRegistry vhb;
        PrepaintContext vpcx{vtree, vhb, {}, 0, 0, false, {0, 0, 200, 90}};
        var_list.prepaint(vtree.bounds(vrid), win, vpcx);
        CHECK(var_built >= 3 && var_built <= 6);
        CHECK(!seen_indices.empty() && seen_indices.front() == 100);
    }

    // 4) Portals (`deferred` & `anchored`): escape a 60x60 overflow_hidden container AND paint/hit-test
    //    on top of a later sibling panel!
    {
        bool menu_clicked = false;
        auto root = div().w(300).h(240).bg(rgb(0x101010)).flex_row()
            .child(
                // Small 60x60 clipped sidebar on the left containing a deferred 180x80 popup!
                div().w(60).h(60).overflow_hidden().bg(rgb(0x202020))
                    .child(
                        deferred(
                            div().id("portal-menu").w(180).h(80).bg(rgb(0xEE3344))
                                .on_click([&](ClickEvent&, Window&) { menu_clicked = true; }),
                            10
                        ).offset({20.0f, 20.0f})
                    )
            )
            .child(
                // Sibling canvas panel painted AFTER the sidebar in normal tree order covering x=[60..300]
                div().id("sibling-panel").flex_1().h(240).bg(rgb(0x224488))
                    .on_click([&](ClickEvent&, Window&) {})
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {300, 240});

        HitboxRegistry hb;
        DeferredOverlayQueue dqueue;
        Rect vp_rect{0, 0, 300, 240};
        PrepaintContext pcx{layout, hb, {120, 50}, 0, 0, false, vp_rect, {}, nullptr, 1.0f, 0, {}, &dqueue, vp_rect};
        root.prepaint(layout.bounds(rid), win, pcx);
        pcx.flush_deferred(win);

        // Point (120, 50) is OUTSIDE the 60x60 overflow_hidden sidebar AND inside sibling-panel,
        // yet portal-menu escaped the clip and wins top_hit!
        const Hitbox* top = hb.top_hit({120, 50});
        CHECK(top != nullptr && top->id == element_id("portal-menu"));
        ClickEvent cev{{120, 50}, {}, false, 1};
        top->on_click(cev, win);
        CHECK(menu_clicked);

        Scene sc;
        sc.clear(vp_rect);
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {120, 50}, 0.016f, nullptr, nullptr, {}, &hb, &dqueue, 0};
        root.paint(layout.bounds(rid), sc, paint_cx);
        paint_cx.flush_deferred(sc);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);
        CHECK(backend.pixel_bgra(120, 50) == 0xFFEE3344u);
    }

    // 5) Typed internal Drag & Drop (`draggable`, 4 DIP hysteresis, `on_drag_over`, `drag_over_bg`, ghost & `on_drop`)
    {
        int dropped_track_id = -1;
        auto build_dnd_tree = [&]() {
            return div().w(300).h(240).bg(rgb(0x121212)).flex_row().gap(20).p(20)
                .child(
                    div().id("clip-src").w(100).h(40).bg(rgb(0x334455))
                        .draggable<int>("audio.clip", 77, "Bassline.wav", rgb(0x3B82F6))
                )
                .child(
                    div().id("track-drop").w(120).h(80).bg(rgb(0x222222))
                        .drag_over_bg(rgb(0x1E6F40))
                        .on_drag_over([](DragOverEvent& ev, Window&) {
                            if (ev.payload.is("audio.clip")) ev.accept();
                        })
                        .on_drop([&](DropEvent& ev, Window&) {
                            if (const int* v = ev.payload.as<int>()) {
                                dropped_track_id = *v;
                                ev.accept();
                            }
                        })
                );
        };

        auto tree_elem = build_dnd_tree();
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = tree_elem.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {300, 240});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {40, 35}, 0, 0, false, {0, 0, 300, 240}};
        tree_elem.prepaint(layout.bounds(rid), win, pcx);

        DragController& dc = win.drag_controller();
        dc.reset();
        dc.handle_mouse_down({40, 35}, {}, hb);
        CHECK(!dc.is_dragging());

        // Sub-hysteresis jitter (2 DIP < 4 DIP) must NOT trigger drag
        CHECK(!dc.handle_mouse_move({42, 35}, true, {}, hb, win));
        CHECK(!dc.is_dragging());

        // Move across hysteresis threshold onto drop target at (180, 50)
        CHECK(dc.handle_mouse_move({180, 50}, true, {}, hb, win));
        CHECK(dc.is_dragging());
        CHECK(dc.hovered_drop_target_id() == element_id("track-drop"));

        // Verify drop target highlight + floating drag ghost paint cleanly
        Scene sc;
        sc.clear({0, 0, 300, 240});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {180, 50}, 0.016f, nullptr, nullptr, {},
                              &hb, nullptr, dc.hovered_drop_target_id()};
        tree_elem.paint(layout.bounds(rid), sc, paint_cx);
        dc.paint_ghost(sc, nullptr, 1.0f);
        backend.invalidate_all();
        backend.render(sc, rgb(0x121212), 1.0f);

        // Inside track-drop (away from ghost at [190,60..322,88]) is highlighted #1E6F40!
        CHECK(backend.pixel_bgra(150, 35) == 0xFF1E6F40u);
        // Inside floating drag ghost at (210, 70) differs from background!
        CHECK(backend.pixel_bgra(210, 70) != 0xFF1E6F40u && backend.pixel_bgra(210, 70) != 0xFF121212u);

        // Release mouse on drop target -> fires typed `on_drop` with payload 77!
        CHECK(dc.handle_mouse_up({180, 50}, {}, hb, win));
        CHECK(!dc.is_dragging());
        CHECK(dropped_track_id == 77);
    }
}


class ColorGlyphMockRasterizer final : public FontRasterizer {
public:
    bool supports_subpixel_positioning() const override { return true; }
    FontMetrics measure_font(const FontKey& font, float) override {
        return {font.size_px * 0.8f, font.size_px * 0.2f, font.size_px * 1.25f};
    }

    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override {
        return rasterize_glyph_by_id(font, codepoint, dpi_scale, 0, codepoint);
    }

    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t subpixel_phase, uint32_t /*fallback_cp*/) override {
        last_subpixel_phase = subpixel_phase;
        RasterizedGlyph g{};
        int w = std::max(4, static_cast<int>(std::lround(font.size_px * 0.5f * dpi_scale)));
        int h = std::max(6, static_cast<int>(std::lround(font.size_px * 0.8f * dpi_scale)));
        g.metrics.width_px = w;
        g.metrics.height_px = h;
        g.metrics.bearing_x_px = 0.0f;
        g.metrics.bearing_y_px = static_cast<float>(h);
        // Make '1' narrower than '8' when proportional so tabular_nums equalization is verifiable!
        g.metrics.advance_x = (glyph_id == '1') ? (font.size_px * 0.35f) : (font.size_px * 0.60f);

        if (glyph_id == 0x1F525u) { // Color emoji glyph (solid bright orange-red #FF6600)
            g.is_color = true;
            g.rgba8.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
            for (size_t i = 0; i < static_cast<size_t>(w) * static_cast<size_t>(h); ++i) {
                g.rgba8[i * 4 + 0] = 0xFFu;
                g.rgba8[i * 4 + 1] = 0x66u;
                g.rgba8[i * 4 + 2] = 0x00u;
                g.rgba8[i * 4 + 3] = 0xFFu;
            }
        } else {
            g.alpha8.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 255u);
        }
        return g;
    }

    uint8_t last_subpixel_phase = 0;
};

void test_shaping_memory_fonts_lru_subpixel_color_and_ime() {
    SoftwareBackend backend;
    backend.resize(240, 160);
    HeadlessWindow win(backend);

    // 1) Combining-mark cluster shaping, tabular_nums equalization, letter_spacing,
    //    2D multiline rects_for_range + hit_test_point + cursor_pos_for_byte
    {
        ColorGlyphMockRasterizer mock;
        GlyphCache cache(mock, backend.gpu(), 256, 4);

        FontKey prop_fk{"TestSans", 16.0f, false};
        FontKey tab_fk = prop_fk;
        tab_fk.tabular_nums = true;
        Size w_111_prop = cache.measure_text("111", prop_fk, 1.0f);
        Size w_888_prop = cache.measure_text("888", prop_fk, 1.0f);
        CHECK(w_111_prop.width + 2.0f < w_888_prop.width);

        Size w_111_tab = cache.measure_text("111", tab_fk, 1.0f);
        Size w_888_tab = cache.measure_text("888", tab_fk, 1.0f);
        CHECK_NEAR(w_111_tab.width, w_888_tab.width, 0.01f);

        // Combining mark "e\xCC\x81" ('e' + U+0301 acute accent = 3 UTF-8 bytes, 1 grapheme cluster!)
        TextLayout comb_tl = cache.layout_text("e\xCC\x81x", prop_fk, 1.0f);
        CHECK(comb_tl.clusters.size() == 2);
        CHECK(comb_tl.clusters[0].byte_start == 0 && comb_tl.clusters[0].byte_end == 3);
        CHECK(comb_tl.clusters[1].byte_start == 3 && comb_tl.clusters[1].byte_end == 4);

        // Multiline selection rects_for_range & 2D hit_test_point
        std::string para = "Alpha Beta\nGamma Delta";
        TextLayout wrap_tl = cache.layout_text_wrapped(para, prop_fk, 1.0f, 300.0f);
        CHECK(wrap_tl.line_count == 2);
        std::vector<Rect> sel_rects = wrap_tl.rects_for_range(6, 16); // "Beta\nGamma" -> 2 line highlight rects!
        CHECK(sel_rects.size() == 2);
        CHECK(sel_rects[0].y < sel_rects[1].y);

        Vec2 caret_l2 = wrap_tl.cursor_pos_for_byte(11); // Start of "Gamma" on line 1
        CHECK_NEAR(caret_l2.x, 0.0f, 0.01f);
        CHECK_NEAR(caret_l2.y, wrap_tl.line_height, 0.01f);
        CHECK(wrap_tl.hit_test_point({2.0f, wrap_tl.line_height + 4.0f}) == 11);
    }

    // 2) 4-phase horizontal subpixel positioning + RGBA8 color glyph untinted rendering + underline/strikethrough
    {
        ColorGlyphMockRasterizer mock;
        GlyphCache cache(mock, backend.gpu(), 256, 4);
        FontKey fk{"TestSans", 16.0f, false};
        fk.underline = true;
        fk.strikethrough = true;

        const CachedGlyph& g_p0 = cache.get_glyph(fk, 'A', 1.0f, 0);
        const CachedGlyph& g_p2 = cache.get_glyph(fk, 'A', 1.0f, 2);
        CHECK(g_p0.valid && g_p2.valid);
        CHECK(std::fabs(g_p0.uv_rect.x - g_p2.uv_rect.x) > 1e-5f ||
              std::fabs(g_p0.uv_rect.y - g_p2.uv_rect.y) > 1e-5f);

        // Render U+1F525 (🔥) with blue text color -> color glyph MUST preserve its native #FF6600 RGB!
        auto root = div().w(240).h(160).bg(rgb(0x101010))
            .child(
                text("\xF0\x9F\x94\xA5").size(20.0f).underline().strikethrough().color(rgb(0x2288FF))
            );
        LayoutTree layout;
        LayoutContext lcx{layout, &cache, 1.0f};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {240, 160});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 240, 160}, {}, &cache, 1.0f};
        root.prepaint(layout.bounds(rid), win, pcx);
        Scene sc;
        sc.clear({0, 0, 240, 160});
        PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, &cache, {}, &hb};
        root.paint(layout.bounds(rid), sc, paint_cx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);

        // Top of emoji glyph (avoiding strikethrough line at ~68% ascent) is bright orange #FF6600, NOT blue!
        CHECK(backend.pixel_bgra(3, 4) == 0xFFFF6600u);
    }

    // 3) Bounded Multi-Page LRU eviction (max_pages = 2 evicts older frame's page cleanly without exceeding cap!)
    {
        ColorGlyphMockRasterizer mock;
        GlyphCache lru_cache(mock, backend.gpu(), 128, /*max_pages=*/2);
        FontKey big_fk{"TestSans", 44.0f, false};

        // Frame 1: allocate 14 glyphs (~15 fit per 128x128 page at 22x35 px) -> fills Page 0
        lru_cache.begin_frame();
        for (uint32_t cp = 0x41u; cp < 0x41u + 14u; ++cp) {
            (void)lru_cache.get_glyph(big_fk, cp, 1.0f);
        }
        CHECK(lru_cache.page_count() == 1);

        // Frame 2: allocate 14 more glyphs -> spills to Page 1 (page_count == 2), leaving Page 0 older!
        lru_cache.begin_frame();
        for (uint32_t cp = 0x100u; cp < 0x100u + 14u; ++cp) {
            (void)lru_cache.get_glyph(big_fk, cp, 1.0f);
        }
        CHECK(lru_cache.page_count() == 2);

        // Frame 3: allocate 14 fresh glyphs -> Page 0 (oldest LRU) is evicted & recycled, page_count stays == 2!
        lru_cache.begin_frame();
        for (uint32_t cp = 0x200u; cp < 0x200u + 14u; ++cp) {
            (void)lru_cache.get_glyph(big_fk, cp, 1.0f);
        }
        CHECK(lru_cache.eviction_count() >= 1);
        CHECK(lru_cache.page_count() == 2);
    }

    // 4) Real platform FontRasterizer: in-memory .ttf loading (`register_font_bytes`) + native HarfBuzz/DWrite shaping
    if (auto native_rast = create_platform_font_rasterizer(); native_rast && native_rast->supports_subpixel_positioning()) {
        static const char* kCandidateTtfs[] = {
            "/usr/share/fonts/truetype/remy-style-packs/Calistoga-Regular.ttf",
            "/usr/share/fonts/truetype/remy-style-packs/Anton-Regular.ttf",
            "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf"
        };
        std::vector<uint8_t> ttf_bytes;
        for (const char* p : kCandidateTtfs) {
            std::ifstream ifs(p, std::ios::binary | std::ios::ate);
            if (ifs) {
                auto sz = ifs.tellg();
                if (sz > 64) {
                    ttf_bytes.resize(static_cast<size_t>(sz));
                    ifs.seekg(0);
                    ifs.read(reinterpret_cast<char*>(ttf_bytes.data()), sz);
                    break;
                }
            }
        }
        if (!ttf_bytes.empty()) {
            CHECK(native_rast->register_font_bytes(ttf_bytes.data(), ttf_bytes.size(), "EmbeddedStudioFont"));
            FontKey mem_fk{"EmbeddedStudioFont", 18.0f, false};
            ShapedRun run = shape_text(*native_rast, "PrismaUI AV fi 123", mem_fk, 1.0f);
            CHECK(!run.glyphs.empty());
            CHECK(run.width_dip > 20.0f);
            CHECK(run.glyphs[0].is_glyph_index); // Native HarfBuzz / DirectWrite / CoreText shaped glyph IDs!

            GlyphCache nat_cache(*native_rast, backend.gpu(), 256, 4);
            TextLayout nat_tl = nat_cache.layout_text("PrismaUI", mem_fk, 1.25f);
            CHECK(!nat_tl.glyphs.empty());
            CHECK(nat_tl.size.width > 15.0f);
        }
    }

    // 5) IME composition contract (`on_ime_composition` + `set_text_input_rect`)
    {
        FocusHandle editor_fh = win.create_focus_handle();
        editor_fh.focus(win);
        win.set_text_input_rect({44.0f, 82.0f, 2.0f, 18.0f});
        CHECK_NEAR(win.text_input_rect().x, 44.0f, 0.01f);
        CHECK_NEAR(win.text_input_rect().h, 18.0f, 0.01f);

        std::string active_preedit;
        std::string final_commit;
        size_t preedit_caret = 0;

        auto root = div().w(240).h(160)
            .child(
                div().track_focus(editor_fh).w(200).h(32)
                    .on_ime_composition([&](ImeCompositionEvent& ev, Window&) {
                        if (ev.committed) {
                            final_commit += ev.committed_text;
                            active_preedit.clear();
                        } else {
                            active_preedit = ev.preedit_text;
                            preedit_caret = ev.selection_end;
                        }
                        ev.stop_propagation();
                    })
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {240, 160});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, win.focused_id(), true, {0, 0, 240, 160}};
        root.prepaint(layout.bounds(rid), win, pcx);

        const Hitbox* focused_hb = hb.find_by_id(editor_fh.id);
        CHECK(focused_hb != nullptr && static_cast<bool>(focused_hb->on_ime_composition));

        ImeCompositionEvent pre_ev{};
        pre_ev.preedit_text = "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93"; // "にほん"
        pre_ev.selection_start = 6;
        pre_ev.selection_end = 6;
        focused_hb->on_ime_composition(pre_ev, win);
        CHECK(pre_ev.handled && active_preedit == "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93" && preedit_caret == 6);

        ImeCompositionEvent com_ev{};
        com_ev.committed_text = "\xE6\x97\xA5\xE6\x9C\xAC"; // "日本"
        com_ev.committed = true;
        focused_hb->on_ime_composition(com_ev, win);
        CHECK(com_ev.handled && active_preedit.empty() && final_commit == "\xE6\x97\xA5\xE6\x9C\xAC");
    }
}

void test_compositing_paths_vulkan_and_desktop_apis() {
    SoftwareBackend soft;
    soft.resize(160, 120);
    HeadlessWindow win(soft.gpu());

    // 1) True offscreen group-opacity compositing (`layer_opacity` / `push_layer` + `pop_layer`)
    // Two overlapping opaque red quads inside a 0.5 group-opacity layer over black MUST yield
    // uniform 50% red (~127..128) in BOTH non-overlapping and overlapping regions (no 75% alpha double-bleed).
    {
        auto root = div().w(160).h(120).bg(rgb(0x000000))
            .child(
                div().absolute().left(10).top(10).w(100).h(60).layer_opacity(0.5f)
                    .child(div().absolute().left(0).top(0).w(60).h(40).bg(rgb(0xFF0000)))
                    .child(div().absolute().left(30).top(10).w(60).h(40).bg(rgb(0xFF0000)))
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {160, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 160, 120}};
        root.prepaint(layout.bounds(rid), win, pcx);
        Scene scene;
        scene.clear({0, 0, 160, 120});
        PaintContext paint_cx{layout, soft.gpu()};
        paint_cx.hitboxes = &hb;
        root.paint(layout.bounds(rid), scene, paint_cx);
        paint_cx.flush_deferred(scene);

        soft.render(scene, rgb(0x000000), 1.0f);

        auto red_ch = [&](int x, int y) -> int {
            return static_cast<int>((soft.pixel_bgra(x, y) >> 16) & 0xFFu);
        };
        const int r_non_overlap = red_ch(20, 25); // Inside first quad only (x=10..70, y=10..50)
        const int r_overlap     = red_ch(50, 30); // Inside overlap of both quads (x=40..70, y=20..50)
        CHECK(std::abs(r_non_overlap - 128) <= 3);
        CHECK(std::abs(r_overlap - 128) <= 3);
        CHECK(std::abs(r_overlap - r_non_overlap) <= 2);
    }

    // 2) Affine2D math + rotated Div + per-side borders (`border_t`/`border_l`) + `shadow_inset`
    {
        Affine2D xf = Affine2D::translation(10.0f, 20.0f).then(Affine2D::scale(2.0f, 3.0f));
        Vec2 p = xf.apply({5.0f, 4.0f});
        CHECK_NEAR(p.x, 20.0f, 1e-4f);
        CHECK_NEAR(p.y, 32.0f, 1e-4f);
        Affine2D inv = xf.inverse();
        Vec2 back = inv.apply(p);
        CHECK_NEAR(back.x, 5.0f, 1e-4f);
        CHECK_NEAR(back.y, 4.0f, 1e-4f);

        auto root = div().w(160).h(120).bg(rgb(0x101010))
            .child(
                div().absolute().left(10).top(10).w(70).h(50)
                    .bg(rgb(0xDCDCDC))
                    .border_t(4.0f, rgb(0x00FF00))
                    .border_l(4.0f, rgb(0x00FF00))
                    .shadow_inset({0.0f, 6.0f}, 8.0f, 0.0f, {0.0f, 0.0f, 0.0f, 0.85f})
            )
            .child(
                div().absolute().left(105).top(30).w(30).h(30)
                    .bg(rgb(0x3B82F6))
                    .rotate(0.78539816f) // 45 deg
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {160, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 160, 120}};
        root.prepaint(layout.bounds(rid), win, pcx);
        Scene scene;
        scene.clear({0, 0, 160, 120});
        PaintContext paint_cx{layout, soft.gpu()};
        paint_cx.hitboxes = &hb;
        root.paint(layout.bounds(rid), scene, paint_cx);

        soft.render(scene, rgb(0x101010), 1.0f);

        // Top border pixel (x=40, y=11) is bright green; right edge (x=78, y=35) has NO green border
        uint32_t top_px = soft.pixel_bgra(40, 11);
        CHECK(((top_px >> 8) & 0xFFu) > 200);
        uint32_t right_px = soft.pixel_bgra(78, 35);
        CHECK(((right_px >> 8) & 0xFFu) == ((right_px >> 16) & 0xFFu)); // neutral gray, not green

        // Inset shadow darkens upper interior (y=16) relative to bottom interior (y=54)
        int upper_luma = static_cast<int>((soft.pixel_bgra(45, 16) >> 16) & 0xFFu);
        int lower_luma = static_cast<int>((soft.pixel_bgra(45, 54) >> 16) & 0xFFu);
        CHECK(upper_luma < lower_luma - 25);

        // Rotated blue diamond center (x=120, y=45) rendered via tessellated TriangleMesh
        uint32_t rot_px = soft.pixel_bgra(120, 45);
        CHECK((rot_px & 0xFFu) > 180); // blue channel
    }

    // 3) Vector `PathBuilder` (`EvenOdd` ring fill with hole + Bezier/arc anti-aliased stroke)
    {
        Scene scene;
        scene.clear({0, 0, 160, 120});

        PathBuilder ring;
        ring.rect({10.0f, 10.0f, 60.0f, 60.0f});
        ring.rect({26.0f, 26.0f, 28.0f, 28.0f}); // inner hole
        scene.fill_path(ring, rgb(0xFF8800), FillRule::EvenOdd, true);

        PathBuilder curve;
        curve.move_to({90.0f, 95.0f})
             .cubic_to({100.0f, 20.0f}, {140.0f, 20.0f}, {150.0f, 95.0f});
        StrokeStyle ss{};
        ss.width = 5.0f;
        ss.cap = LineCap::Round;
        ss.join = LineJoin::Round;
        scene.stroke_path(curve, rgb(0x00E5FF), ss);

        soft.render(scene, rgb(0x000000), 1.0f);

        // Ring body at (18, 18) is orange; hole center at (40, 40) remains black!
        uint32_t ring_px = soft.pixel_bgra(18, 18);
        uint32_t hole_px = soft.pixel_bgra(40, 40);
        CHECK(((ring_px >> 16) & 0xFFu) > 220);
        CHECK(((hole_px >> 16) & 0xFFu) == 0 && ((hole_px >> 8) & 0xFFu) == 0 && (hole_px & 0xFFu) == 0);

        // Cubic Bezier apex around x=120, y=38..40 is cyan
        bool hit_curve = false;
        for (int y = 32; y <= 46; ++y) {
            uint32_t cpx = soft.pixel_bgra(120, y);
            if (((cpx >> 8) & 0xFFu) > 150 && (cpx & 0xFFu) > 180) {
                hit_curve = true;
                break;
            }
        }
        CHECK(hit_curve);
    }

    // 4) Desktop/Plugin APIs: CSD `WindowControlArea`, semantic `build_accessibility_tree`, `monitors`, `pointer_lock`
    {
        FocusHandle knob_fh = win.create_focus_handle();
        knob_fh.focus(win);

        win.set_pointer_lock(true);
        CHECK(win.is_pointer_locked());
        win.set_pointer_lock(false);
        CHECK(!win.is_pointer_locked());

        auto mons = win.monitors();
        CHECK(!mons.empty() && mons[0].bounds_px.w > 0.0f);

        auto root = div().w(160).h(120).flex_col()
            .child(
                div().id("titlebar").w_full().h(28).role(Role::TitleBar).aria_label("Studio Header")
                    .window_control(WindowControlArea::Drag)
                    .child(
                        div().id("close_btn").absolute().right(4).top(4).w(20).h(20)
                            .role(Role::Button).aria_label("Close Window")
                            .window_control(WindowControlArea::Close)
                    )
            )
            .child(
                div().id("panel").flex_1().role(Role::Panel).aria_label("Mixer")
                    .child(
                        div().track_focus(knob_fh).w(48).h(48)
                            .role(Role::Slider).aria_label("Master Gain")
                    )
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {160, 120});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, win.focused_id(), true, {0, 0, 160, 120}};
        root.prepaint(layout.bounds(rid), win, pcx);

        CHECK(hb.hit_test_window_control({30.0f, 12.0f}) == WindowControlArea::Drag);
        CHECK(hb.hit_test_window_control({146.0f, 12.0f}) == WindowControlArea::Close);
        CHECK(hb.hit_test_window_control({30.0f, 60.0f}) == WindowControlArea::None);

        auto a11y = build_accessibility_tree(hb, win.focused_id());
        CHECK(a11y.size() == 2);
        CHECK(a11y[0].role == Role::TitleBar && a11y[0].children.size() == 1);
        CHECK(a11y[0].children[0].role == Role::Button && a11y[0].children[0].label == "Close Window");
        CHECK(a11y[1].role == Role::Panel && a11y[1].children.size() == 1);
        CHECK(a11y[1].children[0].role == Role::Slider &&
              a11y[1].children[0].label == "Master Gain" &&
              a11y[1].children[0].focused);
    }

    // 5) Headless Khronos Vulkan 1.1 SPIR-V execution & RGBA8 pixel readback (when a Vulkan ICD is present)
#if (defined(_WIN32) || defined(__linux__)) && !defined(__SANITIZE_ADDRESS__)
    {
        VulkanBackend vk;
        if (vk.initialize_headless(128, 96)) {
            CHECK(vk.backend_kind() == GpuBackendKind::Vulkan);
            const uint8_t tex_px[16] = {
                0, 255, 128, 255,  0, 255, 128, 255,
                0, 255, 128, 255,  0, 255, 128, 255
            };
            TextureHandle tex = vk.create_rgba8_texture(2, 2, tex_px);
            CHECK(tex.valid());

            Scene scene;
            scene.clear({0, 0, 128, 96});

            // Rounded quad + inset shadow on left
            QuadPrimitive q{};
            q.bounds = {8.0f, 8.0f, 40.0f, 40.0f};
            q.background = rgb(0x2563EB);
            q.background_end = rgb(0x2563EB);
            q.corner_radii = Corners::all(6.0f);
            scene.paint_quad(q);

            // Vector filled circle in middle
            PathBuilder circle;
            circle.circle({68.0f, 28.0f}, 14.0f);
            scene.fill_path(circle, rgb(0xF59E0B));

            // Textured quad on right
            scene.paint_texture({92.0f, 12.0f, 24.0f, 24.0f}, tex, {0, 0, 1, 1}, true);

            // Group-opacity layer (0.5) at bottom with two overlapping white quads
            scene.push_layer(0.5f, {8.0f, 56.0f, 100.0f, 32.0f});
            QuadPrimitive w1{};
            w1.bounds = {10.0f, 58.0f, 50.0f, 24.0f};
            w1.background = rgb(0xFFFFFF);
            w1.background_end = rgb(0xFFFFFF);
            QuadPrimitive w2 = w1;
            w2.bounds = {35.0f, 58.0f, 50.0f, 24.0f};
            scene.paint_quad(w1);
            scene.paint_quad(w2);
            scene.pop_layer();

            vk.render(scene, rgb(0x000000), 1.0f);
            CHECK(vk.present(false).ok());

            std::vector<uint8_t> rgba;
            CHECK(vk.readback_rgba8(rgba));
            CHECK(rgba.size() == 128u * 96u * 4u);

            auto px_at = [&](int x, int y, uint8_t& r, uint8_t& g, uint8_t& b) {
                const size_t off = (static_cast<size_t>(y) * 128u + static_cast<size_t>(x)) * 4u;
                r = rgba[off + 0];
                g = rgba[off + 1];
                b = rgba[off + 2];
            };

            uint8_t r = 0, g = 0, b = 0;
            // Blue SDF quad interior
            px_at(28, 28, r, g, b);
            CHECK(b > 200 && r < 80);

            // Orange vector circle interior
            px_at(68, 28, r, g, b);
            CHECK(r > 220 && g > 130 && b < 40);

            // Green-mint textured quad interior
            px_at(104, 24, r, g, b);
            CHECK(g > 230 && r < 20);

            // Isolated 0.5 group-opacity white quads: single vs overlap must match (~127..128)
            uint8_t r_single = 0, g_single = 0, b_single = 0;
            uint8_t r_ov = 0, g_ov = 0, b_ov = 0;
            px_at(20, 70, r_single, g_single, b_single);
            px_at(48, 70, r_ov, g_ov, b_ov);
            CHECK(std::abs(static_cast<int>(r_single) - 128) <= 4);
            CHECK(std::abs(static_cast<int>(r_ov) - 128) <= 4);
            CHECK(std::abs(static_cast<int>(r_ov) - static_cast<int>(r_single)) <= 2);

            vk.destroy_texture(tex);
        }
    }
#endif
}

struct BrushStrokeModel {
    Color active_color = rgb(0x10B981);
    uint32_t stroke_seq = 0;
};

struct LayerStackModel {
    int layer_count = 3;
};

class StaticToolDockView final : public RetainedView {
public:
    ElementPtr render(Window&) override {
        return div({
            .direction = FlexDirection::Column,
            .width = Length::percent(100.0f),
            .height = Length::percent(100.0f),
            .gap = 4.0_px,
            .padding = Edges::all(6.0_px),
            .bg = 0x1E1E24_rgb
        }).children(
            div().w_full().h(20).bg(0x2A2A32_rgb),
            div().w_full().h(20).bg(0x2A2A32_rgb)
        ).into_any();
    }
};

class RetainedLayerPanelView final : public RetainedView {
public:
    explicit RetainedLayerPanelView(Entity<LayerStackModel> model) : model_(model) {}

    ElementPtr render(Window& win) override {
        int& selected_idx = win.use_state<int>("retained-layer-selected", 2);
        const LayerStackModel* m = win.read_entity(model_);
        const int count = m ? m->layer_count : 1;

        Div list = div({
            .direction = FlexDirection::Column,
            .width = Length::percent(100.0f),
            .height = Length::percent(100.0f),
            .gap = 2.0_px,
            .bg = 0x18181C_rgb
        });
        for (int i = 0; i < count; ++i) {
            Color row_bg = (i == selected_idx) ? 0x3B82F6_rgb : 0x242429_rgb;
            list.child(div().w_full().h(16).bg(row_bg));
        }
        return std::move(list).into_any();
    }

private:
    Entity<LayerStackModel> model_;
};

class RetainedBrushCanvasView final : public RetainedView {
public:
    explicit RetainedBrushCanvasView(Entity<BrushStrokeModel> stroke, TextureHandle hdr_canvas)
        : stroke_(stroke), hdr_canvas_(hdr_canvas) {}

    ElementPtr render(Window&) override {
        return canvas(
            [](Rect, Window&, PrepaintContext&) {},
            [this](Rect bounds, Scene& scene, PaintContext&) {
                if (hdr_canvas_.valid()) {
                    scene.paint_texture({bounds.x, bounds.y, bounds.w * 0.5f, bounds.h}, hdr_canvas_, {0, 0, 1, 1}, true);
                }
                QuadPrimitive stroke_preview{};
                stroke_preview.bounds = {bounds.x + bounds.w * 0.5f, bounds.y, bounds.w * 0.5f, bounds.h};
                stroke_preview.background = current_color_;
                stroke_preview.background_end = current_color_;
                scene.paint_quad(stroke_preview);
            }
        ).on_pre_pass([this](GpuContext&) {
            ++pre_pass_runs;
        }).size_full().into_any();
    }

    void set_current_color(Color c) { current_color_ = c; }

    uint32_t pre_pass_runs = 0;

private:
    Entity<BrushStrokeModel> stroke_;
    TextureHandle hdr_canvas_{};
    Color current_color_ = rgb(0x10B981);
};

void test_cpp20_retained_tree_zero_copy_canvas_and_shared_device() {
    SoftwareBackend main_soft;
    main_soft.resize(200, 120);
    HeadlessWindow win(main_soft.gpu());

    // 1) C++20 `use_state_here` (`std::source_location`) produces distinct stable slots per callsite
    {
        win.state_store().clear();
        auto callsite_helper = [&]() -> std::pair<int, int> {
            int& a = win.use_state_here<int>(10);
            int& b = win.use_state_here<int>(90);
            a += 5;
            b += 1;
            return {a, b};
        };
        win.state_store().begin_frame();
        auto p1 = callsite_helper();
        win.state_store().end_frame();
        CHECK(p1.first == 15 && p1.second == 91);

        win.state_store().begin_frame();
        auto p2 = callsite_helper();
        win.state_store().end_frame();
        CHECK(p2.first == 20 && p2.second == 92);
    }

    // 2) `Rgba16Float` HDR brush texture + `import_native_texture` + RetainedView paint-only vs subtree invalidation
    {
        // IEEE-754 binary16 constants: 1.0f = 0x3C00, 0.5f = 0x3800, 0.0f = 0x0000
        const uint16_t hdr_pixels[4 * 4] = {
            0x3C00, 0x3800, 0x0000, 0x3C00,  0x3C00, 0x3800, 0x0000, 0x3C00,
            0x3C00, 0x3800, 0x0000, 0x3C00,  0x3C00, 0x3800, 0x0000, 0x3C00
        };
        TextureDesc hdr_desc{};
        hdr_desc.width = 2;
        hdr_desc.height = 2;
        hdr_desc.format = TextureFormat::Rgba16Float;
        hdr_desc.usage = static_cast<uint8_t>(TextureUsage::Sampled) | static_cast<uint8_t>(TextureUsage::RenderTarget);
        hdr_desc.initial_data = hdr_pixels;
        TextureHandle hdr_tex = main_soft.create_texture(hdr_desc);
        CHECK(hdr_tex.valid() && hdr_tex.format == TextureFormat::Rgba16Float);
        CHECK(main_soft.native_texture_resource(hdr_tex) != nullptr);

        // Zero-copy external BGRA8 buffer import
        const uint8_t ext_bgra[16] = {
            255, 0, 0, 255,  255, 0, 0, 255,
            255, 0, 0, 255,  255, 0, 0, 255
        };
        NativeTextureImportDesc imp_desc{};
        imp_desc.native_view_or_handle = const_cast<uint8_t*>(ext_bgra);
        imp_desc.width = 2;
        imp_desc.height = 2;
        imp_desc.format = TextureFormat::Bgra8Unorm;
        TextureHandle imp_tex = main_soft.import_native_texture(imp_desc);
        CHECK(imp_tex.valid() && imp_tex.imported);

        auto stroke_ent = win.create_entity<BrushStrokeModel>();
        auto layers_ent = win.create_entity<LayerStackModel>();

        auto tool_vh   = win.create_view<StaticToolDockView>();
        auto canvas_vh = win.create_view<RetainedBrushCanvasView>(stroke_ent, hdr_tex);
        auto layers_vh = win.create_view<RetainedLayerPanelView>(layers_ent);

        win.bind_view_to_entity(canvas_vh, stroke_ent, /*paint_only=*/true);
        win.bind_view_to_entity(layers_vh, layers_ent, /*paint_only=*/false);

        auto* tool_ptr   = win.get_view(tool_vh);
        auto* canvas_ptr = win.get_view(canvas_vh);
        auto* layers_ptr = win.get_view(layers_vh);
        CHECK(tool_ptr && canvas_ptr && layers_ptr);

        auto run_studio_frame = [&](bool mount_child_viewport) {
            win.state_store().begin_frame();
            Div root = div({
                .direction = FlexDirection::Row,
                .width = 100_pct,
                .height = 100_pct,
                .bg = 0x101014_rgb
            }).children(
                win.retained_view(tool_vh).w(40).h_full(),
                win.retained_view(canvas_vh).flex_1().h_full(),
                win.retained_view(layers_vh).w(50).h_full()
            );
            if (mount_child_viewport) {
                root.child(
                    div().absolute().left(42).top(80).w(32).h(24)
                        .child(native_viewport_host("external-swapchain-host"))
                );
            }

            LayoutTree layout;
            LayoutContext lcx{layout};
            LayoutNodeId rid = root.request_layout(kInvalidLayoutNode, lcx);
            layout.compute(rid, {200, 120});

            HitboxRegistry hb;
            PrepaintContext pcx{layout, hb, {-100.0f, -100.0f}, 0, 0, false, {0, 0, 200, 120}};
            root.prepaint(layout.bounds(rid), win, pcx);

            Scene scene;
            scene.clear({0, 0, 200, 120});
            PaintContext paint_cx{layout, main_soft.gpu()};
            paint_cx.hitboxes = &hb;
            root.paint(layout.bounds(rid), scene, paint_cx);
            main_soft.render(scene, rgb(0x101014), 1.0f);
            win.state_store().end_frame();
        };

        // Frame 1: initial build/layout/paint of all 3 retained views + child swapchain surface
        run_studio_frame(true);
        CHECK(tool_ptr->render_count() == 1 && tool_ptr->layout_count() == 1 && tool_ptr->paint_count() == 1);
        CHECK(layers_ptr->render_count() == 1 && layers_ptr->layout_count() == 1 && layers_ptr->paint_count() == 1);
        CHECK(canvas_ptr->render_count() == 1 && canvas_ptr->layout_count() == 1 && canvas_ptr->paint_count() == 1);
        CHECK(canvas_ptr->pre_pass_runs == 1);

        const uint64_t vp_id = element_id("external-swapchain-host");
        CHECK(win.child_surfaces_.count(vp_id) == 1 && win.child_surfaces_[vp_id].visible);
        CHECK_NEAR(win.child_surfaces_[vp_id].bounds.x, 42.0f, 0.01f);

        // Simulate 40 high-frequency brush stroke updates (`paint_only = true`):
        // StaticToolDockView and RetainedLayerPanelView MUST NOT rebuild, re-layout, or re-paint,
        // and RetainedBrushCanvasView MUST re-paint 40 times without re-running `render()` or Flexbox!
        for (int i = 0; i < 40; ++i) {
            Color c = (i == 39) ? rgb(0xEF4444) : rgb(0x10B981);
            canvas_ptr->set_current_color(c);
            win.update_entity(stroke_ent, [&](BrushStrokeModel& m) {
                m.active_color = c;
                ++m.stroke_seq;
            });
            run_studio_frame(true);
        }

        CHECK(tool_ptr->render_count() == 1 && tool_ptr->layout_count() == 1 && tool_ptr->paint_count() == 1);
        CHECK(layers_ptr->render_count() == 1 && layers_ptr->layout_count() == 1 && layers_ptr->paint_count() == 1);
        CHECK(canvas_ptr->render_count() == 1 && canvas_ptr->layout_count() == 1 && canvas_ptr->paint_count() == 41);
        CHECK(canvas_ptr->pre_pass_runs == 41);

        // Retained state inside `RetainedLayerPanelView` stayed alive across 40 skipped renders despite `grace_frames == 0`
        CHECK(win.use_state<int>("retained-layer-selected", 0) == 2);

        // Verify left half of canvas sampled `Rgba16Float` (R=1.0 -> ~255, G=0.5 -> ~128) and right half drew final red stroke
        uint32_t hdr_sample = main_soft.pixel_bgra(60, 40);
        CHECK(((hdr_sample >> 16) & 0xFFu) > 245);
        CHECK(std::abs(static_cast<int>((hdr_sample >> 8) & 0xFFu) - 128) <= 3);
        uint32_t stroke_sample = main_soft.pixel_bgra(125, 40);
        CHECK(((stroke_sample >> 16) & 0xFFu) > 220 && ((stroke_sample >> 8) & 0xFFu) < 90);

        // Mutating `layers_ent` rebuilds ONLY `RetainedLayerPanelView`; `StaticToolDockView` stays at 1
        win.update_entity(layers_ent, [](LayerStackModel& m) { m.layer_count = 5; });
        run_studio_frame(false);
        CHECK(layers_ptr->render_count() == 2 && layers_ptr->layout_count() == 2 && layers_ptr->paint_count() == 2);
        CHECK(tool_ptr->render_count() == 1 && tool_ptr->layout_count() == 1 && tool_ptr->paint_count() == 1);

        // Verify floating secondary SoftwareBackend sharing `main_soft.shared_device()` renders `hdr_tex` & `imp_tex` zero-copy
        {
            SoftwareBackend floating_soft(nullptr, nullptr, nullptr, main_soft.shared_device());
            floating_soft.resize(80, 40);
            Scene fscene;
            fscene.clear({0, 0, 80, 40});
            fscene.paint_texture({0, 0, 40, 40}, hdr_tex, {0, 0, 1, 1}, true);
            fscene.paint_texture({40, 0, 40, 40}, imp_tex, {0, 0, 1, 1}, true);
            floating_soft.render(fscene, rgb(0x000000), 1.0f);

            uint32_t f_hdr = floating_soft.pixel_bgra(20, 20);
            uint32_t f_imp = floating_soft.pixel_bgra(60, 20);
            CHECK(((f_hdr >> 16) & 0xFFu) > 245 && std::abs(static_cast<int>((f_hdr >> 8) & 0xFFu) - 128) <= 3);
            CHECK((f_imp & 0xFFu) > 245 && ((f_imp >> 16) & 0xFFu) == 0); // BGRA blue=255
        }

        main_soft.release_imported_texture(imp_tex);
        main_soft.destroy_texture(hdr_tex);
    }

    // 3) Multi-Window `SharedGpuDevice` on Khronos Vulkan 1.1:
    //    Main surface creates an `Rgba16Float` HDR brush canvas texture; floating secondary surface attaches
    //    to `vk_main.shared_device()`, executes a pre-pass hook, samples `hdr_tex` + an imported `VkImageView`
    //    directly with zero inter-device copies, and reads back verified RGBA8 pixels.
#if (defined(_WIN32) || defined(__linux__)) && !defined(__SANITIZE_ADDRESS__)
    {
        VulkanBackend vk_main;
        if (vk_main.initialize_headless(96, 64)) {
            auto shared_vk = vk_main.shared_device();
            CHECK(shared_vk != nullptr && shared_vk->backend_kind() == GpuBackendKind::Vulkan);

            // 1.0f red, 0.5f green, 0.25f blue (`0x3400`), 1.0f alpha in IEEE-754 binary16
            const uint16_t vk_hdr_px[4 * 4] = {
                0x3C00, 0x3800, 0x3400, 0x3C00,  0x3C00, 0x3800, 0x3400, 0x3C00,
                0x3C00, 0x3800, 0x3400, 0x3C00,  0x3C00, 0x3800, 0x3400, 0x3C00
            };
            TextureDesc td{};
            td.width = 2;
            td.height = 2;
            td.format = TextureFormat::Rgba16Float;
            td.usage = static_cast<uint8_t>(TextureUsage::Sampled) | static_cast<uint8_t>(TextureUsage::RenderTarget);
            td.initial_data = vk_hdr_px;
            TextureHandle vk_hdr_tex = vk_main.create_texture(td);
            CHECK(vk_hdr_tex.valid());
            CHECK(vk_main.native_texture_resource(vk_hdr_tex) != nullptr);
            CHECK(vk_main.native_texture_render_target(vk_hdr_tex) != nullptr);

            // Import the underlying `VkImageView` as an external zero-copy handle
            NativeTextureImportDesc vk_imp_desc{};
            vk_imp_desc.native_view_or_handle = vk_main.native_texture_render_target(vk_hdr_tex);
            vk_imp_desc.native_resource = vk_main.native_texture_resource(vk_hdr_tex);
            vk_imp_desc.width = 2;
            vk_imp_desc.height = 2;
            vk_imp_desc.format = TextureFormat::Rgba16Float;
            TextureHandle vk_imported = vk_main.import_native_texture(vk_imp_desc);
            CHECK(vk_imported.valid() && vk_imported.imported);

            bool pre_pass_saw_cmd_buf = false;
            {
                VulkanBackend vk_floating;
                CHECK(vk_floating.initialize_headless(80, 48, shared_vk));
                CHECK(vk_floating.native_device() == vk_main.native_device());

                Scene fscene;
                fscene.clear({0, 0, 80, 48});
                fscene.enqueue_gpu_pre_pass([&](GpuContext& gpu) {
                    pre_pass_saw_cmd_buf = (gpu.active_render_encoder() != nullptr);
                });
                fscene.paint_texture({4.0f, 4.0f, 32.0f, 40.0f}, vk_hdr_tex, {0, 0, 1, 1}, true);
                fscene.paint_texture({44.0f, 4.0f, 32.0f, 40.0f}, vk_imported, {0, 0, 1, 1}, true);

                vk_floating.render(fscene, rgb(0x000000), 1.0f);
                CHECK(vk_floating.present(false).ok());
                CHECK(pre_pass_saw_cmd_buf);

                std::vector<uint8_t> rgba;
                CHECK(vk_floating.readback_rgba8(rgba));
                auto check_hdr_px = [&](int x, int y) {
                    const size_t off = (static_cast<size_t>(y) * 80u + static_cast<size_t>(x)) * 4u;
                    CHECK(rgba[off + 0] > 245);
                    CHECK(std::abs(static_cast<int>(rgba[off + 1]) - 128) <= 4);
                    CHECK(std::abs(static_cast<int>(rgba[off + 2]) - 64) <= 4);
                };
                check_hdr_px(20, 24);
                check_hdr_px(60, 24);
            }

            // Releasing `vk_imported` and destroying `vk_floating` MUST leave `vk_hdr_tex` and `vk_main` operational!
            vk_main.release_imported_texture(vk_imported);
            Scene mscene;
            mscene.clear({0, 0, 96, 64});
            mscene.paint_texture({8.0f, 8.0f, 80.0f, 48.0f}, vk_hdr_tex, {0, 0, 1, 1}, true);
            vk_main.render(mscene, rgb(0x000000), 1.0f);
            CHECK(vk_main.present(false).ok());

            std::vector<uint8_t> main_rgba;
            CHECK(vk_main.readback_rgba8(main_rgba));
            const size_t moff = (32u * 96u + 48u) * 4u;
            CHECK(main_rgba[moff + 0] > 245 && std::abs(static_cast<int>(main_rgba[moff + 1]) - 128) <= 4);

            vk_main.destroy_texture(vk_hdr_tex);
        }
    }
#endif
}

void test_thorvg_svg_and_lottie_vector_cache() {
    if (!has_vector_rasterizer()) return;

    SoftwareBackend backend;
    backend.resize(128, 128);
    HeadlessWindow win(backend);
    VectorCache cache(backend.gpu(), 16);

    const std::string svg_markup =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64">)"
        R"(<rect x="0" y="0" width="64" height="64" fill="#2288FF"/>)"
        R"(<circle cx="32" cy="32" r="16" fill="#FF3344"/>)"
        R"(</svg>)";

    auto render_vec = [&](Element&& elem) {
        LayoutTree layout;
        LayoutContext lcx{layout};
        auto root_id = elem.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(root_id, {128, 128});
        Scene sc;
        sc.clear({0, 0, 128, 128});
        PaintContext pcx{layout, backend.gpu(), 1.0f, {}};
        pcx.vectors = &cache;
        elem.paint(layout.bounds(root_id), sc, pcx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x101010), 1.0f);
    };

    // 1) First render rasterizes SVG once at physical 64x64
    render_vec(svg_string("badge-svg", svg_markup).size(64));
    CHECK(cache.rasterize_count() == 1);
    uint32_t corner_px = backend.pixel_bgra(6, 6);
    uint32_t center_px = backend.pixel_bgra(32, 32);
    CHECK(((corner_px >> 0) & 0xFFu) > 220);  // Blue background (#2288FF)
    CHECK(((center_px >> 16) & 0xFFu) > 220); // Red circle (#FF3344)

    // 2) Second render hits GPU texture cache with ZERO extra CPU rasterizations
    render_vec(svg_string("badge-svg", svg_markup).size(64));
    CHECK(cache.rasterize_count() == 1);

    // 3) Real Lottie JSON animation: green box sliding from x=16 (frame 0) to x=48 (frame 30)
    const std::string lottie_json = R"JSON({
        "v":"5.7.4","fr":60,"ip":0,"op":60,"w":64,"h":64,"nm":"Slide","ddd":0,"assets":[],
        "layers":[{
            "ddd":0,"ind":1,"ty":4,"nm":"Box","sr":1,
            "ks":{
                "o":{"a":0,"k":100},
                "r":{"a":0,"k":0},
                "p":{"a":1,"k":[
                    {"t":0,"s":[16,32,0],"e":[48,32,0]},
                    {"t":30,"s":[48,32,0]}
                ]},
                "a":{"a":0,"k":[0,0,0]},
                "s":{"a":0,"k":[100,100,100]}
            },
            "shapes":[
                {"ty":"rc","p":{"a":0,"k":[0,0]},"s":{"a":0,"k":[20,20]},"r":{"a":0,"k":0}},
                {"ty":"fl","c":{"a":0,"k":[0.1,0.9,0.2,1]},"o":{"a":0,"k":100}}
            ],
            "ip":0,"op":60,"st":0
        }]
    })JSON";

    std::span<const uint8_t> lot_span(
        reinterpret_cast<const uint8_t*>(lottie_json.data()), lottie_json.size());
    VectorAssetInfo info = cache.probe("slide-lot", lot_span, VectorFormat::Lottie);
    CHECK(info.is_animated);
    CHECK(info.total_frames >= 59.0f);

    render_vec(lottie_string("slide-lot", lottie_json, 0.0f).size(64));
    uint32_t f0_left = backend.pixel_bgra(16, 32);
    uint32_t f0_right = backend.pixel_bgra(48, 32);
    CHECK(((f0_left >> 8) & 0xFFu) > 180);   // Green box at x=16 on frame 0
    CHECK(((f0_right >> 8) & 0xFFu) < 40);   // Background at x=48 on frame 0

    render_vec(lottie_string("slide-lot", lottie_json, 30.0f).size(64));
    uint32_t f30_left = backend.pixel_bgra(16, 32);
    uint32_t f30_right = backend.pixel_bgra(48, 32);
    CHECK(((f30_left >> 8) & 0xFFu) < 40);   // Background at x=16 on frame 30
    CHECK(((f30_right >> 8) & 0xFFu) > 180); // Green box moved to x=48 on frame 30
}


class LigatureMockRasterizer final : public FontRasterizer {
public:
    FontMetrics measure_font(const FontKey& font, float) override {
        return {font.size_px * 0.8f, font.size_px * 0.2f, font.size_px * 1.25f};
    }

    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override {
        return rasterize_glyph_by_id(font, codepoint, dpi_scale, 0, codepoint);
    }

    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t /*subpixel_phase*/, uint32_t /*fallback_cp*/) override {
        RasterizedGlyph g{};
        const bool is_fi_lig = (glyph_id == 0xFB01u);
        const float adv = is_fi_lig ? (font.size_px * 1.2f) : (font.size_px * 0.6f);
        const int w = std::max(4, static_cast<int>(std::lround(adv * 0.85f * dpi_scale)));
        const int h = std::max(6, static_cast<int>(std::lround(font.size_px * 0.8f * dpi_scale)));
        g.metrics.width_px = w;
        g.metrics.height_px = h;
        g.metrics.bearing_x_px = 0.0f;
        g.metrics.bearing_y_px = static_cast<float>(h);
        g.metrics.advance_x = adv;
        g.alpha8.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 255u);
        return g;
    }

    bool shape_text_run(std::string_view utf8, const FontKey& font, float /*dpi_scale*/,
                        std::vector<ShapedGlyph>& out_glyphs) override {
        out_glyphs.clear();
        size_t i = 0;
        while (i < utf8.size()) {
            if (i + 1 < utf8.size() && utf8[i] == 'f' && utf8[i + 1] == 'i') {
                ShapedGlyph sg{};
                sg.glyph_id = 0xFB01u;
                sg.codepoint = 0xFB01u;
                sg.cluster_byte = static_cast<uint32_t>(i);
                sg.x_advance = font.size_px * 1.2f;
                sg.is_glyph_index = true;
                out_glyphs.push_back(sg);
                i += 2;
                continue;
            }
            const size_t next = utf8_next_char_boundary(utf8, i);
            ShapedGlyph sg{};
            sg.glyph_id = static_cast<uint8_t>(utf8[i]);
            sg.codepoint = static_cast<uint8_t>(utf8[i]);
            sg.cluster_byte = static_cast<uint32_t>(i);
            sg.x_advance = font.size_px * 0.6f;
            sg.is_glyph_index = false;
            out_glyphs.push_back(sg);
            i = std::max(i + 1, next);
        }
        return true;
    }
};

class RetainedTextEditorView final : public RetainedView {
public:
    FocusHandle focus{};
    TextBufferInputHandler handler{};

    ElementPtr render(Window& /*win*/) override {
        return div()
            .size_full()
            .p(8.0f)
            .child(
                interactive_text()
                    .family("TestSans")
                    .size(16.0f)
                    .bind_editor_buffer(focus, &handler)
            )
            .into_any();
    }
};

void test_glyph_hit_testing_styled_text_and_text_input_handler() {
    SoftwareBackend backend;
    backend.resize(320, 200);
    HeadlessWindow win(backend);

    // 1) UTF-8 <-> UTF-16 offset conversion across ASCII, Latin-1, CJK, and 4-byte surrogate-pair emoji
    {
        // "A" (1B, 1u16) + "ñ" (2B, 1u16) + "日" (3B, 1u16) + "🎨" (4B, 2u16) + "Z" (1B, 1u16) = 11B, 6u16
        const std::string mixed = "A\xC3\xB1\xE6\x97\xA5\xF0\x9F\x8E\xA8Z";
        CHECK(mixed.size() == 11);
        CHECK(utf8_to_utf16_offset(mixed, 0) == 0);
        CHECK(utf8_to_utf16_offset(mixed, 1) == 1);
        CHECK(utf8_to_utf16_offset(mixed, 3) == 2);
        CHECK(utf8_to_utf16_offset(mixed, 6) == 3);
        CHECK(utf8_to_utf16_offset(mixed, 10) == 5);
        CHECK(utf8_to_utf16_offset(mixed, 11) == 6);

        CHECK(utf16_to_utf8_offset(mixed, 0) == 0);
        CHECK(utf16_to_utf8_offset(mixed, 1) == 1);
        CHECK(utf16_to_utf8_offset(mixed, 2) == 3);
        CHECK(utf16_to_utf8_offset(mixed, 3) == 6);
        // Landing mid-surrogate pair (unit 4 of U+1F3A8 at units [3..5)) clamps cleanly to scalar start byte 6
        CHECK(utf16_to_utf8_offset(mixed, 4) == 6);
        CHECK(utf16_to_utf8_offset(mixed, 5) == 10);
        CHECK(utf16_to_utf8_offset(mixed, 6) == 11);
    }

    // 2) `character_index_for_point`, `glyph_index_at_point`, `bounds_for_range` on multibyte, ligatures & empty lines
    {
        LigatureMockRasterizer lig_rast;
        GlyphCache cache(lig_rast, backend.gpu(), 256, 4);
        FontKey fk{"TestSans", 20.0f, false}; // single adv = 12px, "fi" ligature adv = 24px

        // "fix": "fi" is 1 shaped ligature cluster [0..2) spanning [0, 24px), "x" is [2..3) spanning [24, 36px)
        TextLayout lig_tl = cache.layout_text("fix", fk, 1.0f);
        CHECK(lig_tl.clusters.size() == 2);
        CHECK(lig_tl.character_index_for_point({3.0f, 5.0f}) == 0);   // Leading quarter of "fi" -> byte 0 ('f')
        CHECK(lig_tl.character_index_for_point({12.0f, 5.0f}) == 1);  // Middle of "fi" ligature -> byte 1 ('i')!
        CHECK(lig_tl.character_index_for_point({21.0f, 5.0f}) == 2);  // Trailing quarter of "fi" -> byte 2 ('x')
        CHECK(lig_tl.character_index_for_point({200.0f, 5.0f}) == 3); // Past line end -> byte 3
        CHECK(!lig_tl.glyph_index_at_point({200.0f, 5.0f}).has_value());
        CHECK(lig_tl.glyph_index_at_point({16.0f, 5.0f}).value_or(99) == 1);

        Rect r_f = lig_tl.bounds_for_range(0, 1);
        Rect r_i = lig_tl.bounds_for_range(1, 2);
        CHECK_NEAR(r_f.x, 0.0f, 0.05f);
        CHECK_NEAR(r_f.w, 12.0f, 0.05f);
        CHECK_NEAR(r_i.x, 12.0f, 0.05f);
        CHECK_NEAR(r_i.w, 12.0f, 0.05f);

        // Combining mark "e\xCC\x81" (3 bytes, 1 grapheme unit) must NEVER split onto continuation/combining bytes
        ColorGlyphMockRasterizer cm_rast;
        GlyphCache cm_cache(cm_rast, backend.gpu(), 256, 4);
        TextLayout cm_tl = cm_cache.layout_text("e\xCC\x81z", fk, 1.0f);
        for (float probe_x = 0.0f; probe_x <= 30.0f; probe_x += 1.5f) {
            const size_t hit_b = cm_tl.character_index_for_point({probe_x, 4.0f});
            CHECK(hit_b == 0 || hit_b == 3 || hit_b == 4);
        }

        // Multiline paragraph with empty middle line and trailing newline: "AB\n\nCD\n"
        const std::string ml = "AB\n\nCD\n";
        TextLayout ml_tl = cm_cache.layout_text_wrapped(ml, fk, 1.0f, 200.0f);
        CHECK(ml_tl.line_count == 4);
        const float lh = ml_tl.line_height;
        CHECK(ml_tl.character_index_for_point({10.0f, lh * 1.4f}) == 3); // Empty line 1 -> byte 3!
        CHECK(ml_tl.character_index_for_point({0.0f, lh * 2.4f}) == 4);  // Start of "CD" on line 2 -> byte 4
        CHECK(ml_tl.character_index_for_point({5.0f, lh * 3.4f}) == 7);  // Trailing empty line 3 -> byte 7!

        Rect empty_caret = ml_tl.bounds_for_range(3, 3);
        CHECK_NEAR(empty_caret.x, 0.0f, 0.05f);
        CHECK_NEAR(empty_caret.y, lh, 0.05f);
        CHECK_NEAR(empty_caret.w, 0.0f, 0.05f);

        // Reversed range bounds normalization
        Rect fwd_bounds = ml_tl.bounds_for_range(0, 6);
        Rect rev_bounds = ml_tl.bounds_for_range(6, 0);
        CHECK_NEAR(fwd_bounds.x, rev_bounds.x, 0.01f);
        CHECK_NEAR(fwd_bounds.y, rev_bounds.y, 0.01f);
        CHECK_NEAR(fwd_bounds.w, rev_bounds.w, 0.01f);
        CHECK_NEAR(fwd_bounds.h, rev_bounds.h, 0.01f);
    }

    // 3) Multi-span `StyledText` (mixed font sizes, colors, background pill, mid-word wrap cohesion) & `InteractiveText`
    {
        ColorGlyphMockRasterizer mock;
        GlyphCache cache(mock, backend.gpu(), 256, 4);

        auto rich = styled_text()
            .family("TestSans")
            .size(12.0f)
            .color(rgb(0xCCCCCC))
            .span("Brush ")
            .span("24px", TextSpanStyle{}.font_size(24.0f).bold().fg(rgb(0x00FF00)).bg(rgb(0x220044), 3.0f))
            .span(" Ready", TextSpanStyle{}.with_underline(true, rgb(0xFF0080)));

        LayoutTree ltree;
        LayoutContext lcx{ltree, &cache, 1.0f};
        LayoutNodeId rid = rich.request_layout(kInvalidLayoutNode, lcx);
        ltree.compute(rid, {320.0f, 200.0f});

        const TextLayout& rtl = rich.last_layout();
        CHECK(rtl.line_count == 1);
        // Line height must expand to accommodate the 24px span (`24 * 1.25 = 30.0f > 12 * 1.25 = 15.0f`)
        CHECK(rtl.size.height >= 29.5f);
        CHECK(rtl.background_quads.size() == 1);
        CHECK(rtl.styled_decorations.size() == 1);

        // Mid-word highlight cohesion: "Say PrismaUI" where "Prisma" and "UI" have distinct styles
        // must wrap "PrismaUI" together onto line 1 rather than splitting between "Prisma" and "UI".
        auto glued = styled_text()
            .family("TestSans")
            .size(20.0f)
            .wrap(115.0f) // "Say " is 48px, "PrismaUI" is 8 * 12 = 96px -> 144px > 115px, so whole word wraps!
            .span("Say ")
            .span("Prisma", TextSpanStyle{}.fg(rgb(0xFFFFFF)))
            .span("UI", TextSpanStyle{}.fg(rgb(0x3B82F6)).bold());
        LayoutTree wtree;
        LayoutContext wcx{wtree, &cache, 1.0f};
        LayoutNodeId wrid = glued.request_layout(kInvalidLayoutNode, wcx);
        wtree.compute(wrid, {115.0f, 200.0f});
        const TextLayout& wtl = glued.last_layout();
        CHECK(wtl.line_count == 2);
        CHECK(wtl.lines[1].byte_start == 4); // "PrismaUI" starts intact at byte 4 on line 1!

        // `InteractiveText` link click & character hover
        int link_clicks = 0;
        std::optional<size_t> hovered_byte{};
        auto itext = interactive_text()
            .id("doc-links")
            .family("TestSans")
            .size(16.0f)
            .span("Open ")
            .span_link("Canvas", TextSpanStyle{}.fg(rgb(0x60A5FA)).with_underline(),
                       [&](const ClickEvent&, Window&) { ++link_clicks; })
            .span(" panel")
            .on_character_hover([&](std::optional<size_t> idx, const MouseMoveEvent&) {
                hovered_byte = idx;
            });

        LayoutTree itree;
        LayoutContext icx{itree, &cache, 1.0f};
        LayoutNodeId irid = itext.request_layout(kInvalidLayoutNode, icx);
        itree.compute(irid, {320.0f, 60.0f});
        Rect ibounds = itree.bounds(irid);

        // Compute center point of "Canvas" [5..11)
        Rect link_rect = itext.last_layout().bounds_for_range(5, 11);
        Vec2 link_center{ibounds.x + link_rect.x + link_rect.w * 0.5f, ibounds.y + link_rect.h * 0.5f};

        HitboxRegistry hbs;
        DeferredOverlayQueue dq;
        PrepaintContext pcx{itree, hbs, link_center, 0, 0, false, {0, 0, 320, 60}, {0, 0}, &cache, 1.0f, 0, {}, &dq, {0, 0, 320, 60}};
        itext.prepaint(ibounds, win, pcx);

        const Hitbox* thb = hbs.find_by_id(element_id("doc-links"));
        CHECK(thb != nullptr);
        if (thb) {
            CHECK(thb->cursor == CursorKind::Hand);
            MouseMoveEvent mme{};
            mme.position = link_center;
            if (thb->on_mouse_move) thb->on_mouse_move(mme);
            CHECK(hovered_byte.has_value() && *hovered_byte >= 5 && *hovered_byte < 11);

            ClickEvent ce_prefix{{ibounds.x + 2.0f, ibounds.y + 4.0f}, {}, false, 1};
            if (thb->on_click) thb->on_click(ce_prefix, win);
            CHECK(link_clicks == 0); // Clicking "Open " does not trigger "Canvas" link!

            ClickEvent ce_link{link_center, {}, false, 1};
            if (thb->on_click) thb->on_click(ce_link, win);
            CHECK(link_clicks == 1);
        }
    }

    // 4) `TextInputHandler` / `TextBufferInputHandler` bidirectional IME preedit, commit, geometry & RetainedView safety
    {
        ColorGlyphMockRasterizer mock;
        GlyphCache cache(mock, backend.gpu(), 256, 4);

        ViewHandle<RetainedTextEditorView> vh = win.create_view<RetainedTextEditorView>();
        RetainedTextEditorView* view = win.get_view(vh);
        CHECK(view != nullptr);
        view->focus = win.create_focus_handle();
        view->handler.set_text("Layer ");
        view->focus.focus(win);

        auto pump_frame = [&]() {
            ElementPtr root = win.retained_view(vh).size_full().into_any();
            LayoutTree lt;
            LayoutContext lcx{lt, &cache, 1.0f};
            LayoutNodeId rid = root->request_layout(kInvalidLayoutNode, lcx);
            lt.compute(rid, {320.0f, 80.0f});

            HitboxRegistry hbs;
            DeferredOverlayQueue dq;
            PrepaintContext pcx{lt, hbs, {0, 0}, 0, win.focused_id(), true,
                                {0, 0, 320, 80}, {0, 0}, &cache, 1.0f, 0, {}, &dq, {0, 0, 320, 80}};
            root->prepaint(lt.bounds(rid), win, pcx);

            Scene sc;
            sc.clear({0, 0, 320, 80});
            PaintContext paint_cx{lt, backend.gpu(), 1.0f, {0, 0}, 0.016f, nullptr, &cache, {}, &hbs, &dq, 0};
            root->paint(lt.bounds(rid), sc, paint_cx);
            return hbs;
        };

        // Frame 1: builds RetainedView
        HitboxRegistry hbs1 = pump_frame();
        const Hitbox* fhb1 = hbs1.find_by_id(view->focus.id);
        CHECK(fhb1 != nullptr && fhb1->text_input_handler == &view->handler);
        CHECK(view->render_count() == 1);

        // Frame 2: clean RetainedView skips `render()` & `prepaint()`, replaying cached Hitbox with `text_input_handler` intact!
        HitboxRegistry hbs2 = pump_frame();
        const Hitbox* fhb2 = hbs2.find_by_id(view->focus.id);
        CHECK(view->render_count() == 1);
        CHECK(fhb2 != nullptr && fhb2->text_input_handler == &view->handler);

        // Start IME preedit ("nihon" -> "にほん") at end of "Layer "
        view->handler.replace_and_mark_text_in_range(
            std::nullopt, "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93", TextRange{3, 9}, win);
        CHECK(view->handler.text() == "Layer \xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93");
        CHECK(view->handler.marked_text_range().has_value());
        CHECK(view->handler.marked_text_range()->start == 6 && view->handler.marked_text_range()->end == 15);
        CHECK(view->handler.selected_text_range()->range == (TextRange{9, 15}));

        // Update preedit ("日本") replacing the active marked range automatically
        view->handler.replace_and_mark_text_in_range(std::nullopt, "\xE6\x97\xA5\xE6\x9C\xAC", std::nullopt, win);
        CHECK(view->handler.text() == "Layer \xE6\x97\xA5\xE6\x9C\xAC");
        CHECK(view->handler.marked_text_range() == (TextRange{6, 12}));

        // Commit IME string ("日本🎨") -> clears marked range and places caret at byte 16
        view->handler.replace_text_in_range(std::nullopt, "\xE6\x97\xA5\xE6\x9C\xAC\xF0\x9F\x8E\xA8", win);
        CHECK(!view->handler.marked_text_range().has_value());
        CHECK(view->handler.text() == "Layer \xE6\x97\xA5\xE6\x9C\xAC\xF0\x9F\x8E\xA8");
        CHECK(view->handler.selected_text_range()->head() == 16);

        // Invalidate subtree to re-layout committed text and query window-space bounds + point hit-test
        view->invalidate_subtree();
        pump_frame();
        auto caret_win_rect = view->handler.bounds_for_range({16, 16});
        CHECK(caret_win_rect.has_value());
        CHECK(caret_win_rect->x > 8.0f && caret_win_rect->y >= 8.0f);
        auto hit_start = view->handler.character_index_for_point({8.5f, 12.0f});
        CHECK(hit_start.has_value() && *hit_start == 0);

        // Backspace deletes the entire 4-byte emoji U+1F3A8 cleanly without corrupting UTF-8
        CHECK(view->handler.delete_backward(win));
        CHECK(view->handler.text() == "Layer \xE6\x97\xA5\xE6\x9C\xAC");
        CHECK(utf8_is_char_boundary(view->handler.text(), view->handler.selected_text_range()->head()));
    }
}

void test_desktop_primitives_timers_close_veto_clipboard_image_and_menus() {
    // 1) MenuSpec structure
    MenuSpec file_menu{
        "File",
        {
            MenuItemSpec::action("Open...", "doc::open", "secondary-o"),
            MenuItemSpec::separator(),
            MenuItemSpec::sub("Export", {MenuItemSpec::action("PNG...", "doc::export_png")}),
            MenuItemSpec::action("Quit", "app::quit", "secondary-q")
        }
    };
    CHECK(file_menu.items.size() == 4);
    CHECK(file_menu.items[1].kind == MenuItemSpec::Kind::Separator);
    CHECK(file_menu.items[2].kind == MenuItemSpec::Kind::Submenu);
    CHECK(file_menu.items[2].submenu.size() == 1);

#ifdef _WIN32
    // 2) Live Win32 UiSurface: close veto, timers, title/min-max/icon, and real CF_DIBV5 image clipboard round-trip
    WindowOptions opts{};
    opts.title = "Desktop Test";
    opts.width = 320;
    opts.height = 240;
    opts.min_size = Size{200.0f, 150.0f};
    opts.max_size = Size{1600.0f, 1200.0f};
    opts.backend = PreferredBackend::Software;
    opts.decorations = WindowDecorations::ClientSide;

    UiSurface surf;
    CHECK(surf.create_standalone(opts, [](Window&) -> ElementPtr {
        return div().size_full().bg(rgb(0x181820)).into_any();
    }));
    Window* w = surf.window();
    CHECK(w != nullptr);

    // Runtime window metadata & icon
    w->set_title("Desktop Test*");
    w->set_min_size(240, 180);
    w->set_max_size(1920, 1080);
    const std::vector<uint8_t> icon_rgba(16 * 16 * 4, 200u);
    w->set_window_icon_rgba8(16, 16, icon_rgba.data());
    w->set_menus({file_menu});

    // Close veto: return false on first WM_CLOSE -> window stays open; return true on second -> closes cleanly
    bool allow_close = false;
    int close_attempts = 0;
    w->on_close_requested([&](Window&) {
        ++close_attempts;
        return allow_close;
    });
    HWND hwnd = static_cast<HWND>(w->native_window_handle());
    CHECK(hwnd != nullptr);
    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    CHECK(close_attempts == 1);
    CHECK(surf.is_open());

    // Event-loop timers: one-shot timeout + repeating interval + cancel
    int timeout_hits = 0;
    int interval_hits = 0;
    TimerId t1 = w->set_timeout(5, [&](Window&) { ++timeout_hits; });
    TimerId t2 = w->set_interval(5, [&](Window&) { ++interval_hits; });
    CHECK(t1 != 0 && t2 != 0 && t1 != t2);
    CHECK(surf.next_timer_wait_ms() >= 0 && surf.next_timer_wait_ms() <= 10);

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    CHECK(surf.fire_due_timers());
    CHECK(timeout_hits == 1);
    CHECK(interval_hits == 1);

    w->cancel_timer(t2);
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    surf.fire_due_timers();
    CHECK(timeout_hits == 1);
    CHECK(interval_hits == 1);
    CHECK(surf.next_timer_wait_ms() == -1);

    // CF_DIBV5 image clipboard round-trip (4x2 RGBA8 with distinct pixels)
    const uint8_t img_in[4 * 2 * 4] = {
        255,   0,   0, 255,    0, 255,   0, 255,    0,   0, 255, 255,  255, 255,   0, 128,
         10,  20,  30, 255,   40,  50,  60, 255,   70,  80,  90, 255,  100, 110, 120, 200
    };
    if (w->set_clipboard_image_rgba8(4, 2, img_in)) {
        auto img_out = w->clipboard_image_rgba8();
        CHECK(img_out.has_value() && img_out->valid());
        if (img_out.has_value() && img_out->valid()) {
            CHECK(img_out->width == 4 && img_out->height == 2);
            CHECK(img_out->rgba8[0] == 255 && img_out->rgba8[1] == 0 && img_out->rgba8[2] == 0 && img_out->rgba8[3] == 255);
            CHECK(img_out->rgba8[4] == 0 && img_out->rgba8[5] == 255 && img_out->rgba8[6] == 0);
            CHECK(img_out->rgba8[12] == 255 && img_out->rgba8[13] == 255 && img_out->rgba8[14] == 0 && img_out->rgba8[15] == 128);
            CHECK(img_out->rgba8[28] == 100 && img_out->rgba8[29] == 110 && img_out->rgba8[30] == 120 && img_out->rgba8[31] == 200);
        }
    }

    // Allow close now
    allow_close = true;
    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    CHECK(close_attempts == 2);
    CHECK(!surf.is_open());
#endif
}


void test_multi_chord_keymap_context_predicates_tab_index_and_file_drag() {
    SoftwareBackend backend;
    backend.resize(400, 240);
    HeadlessWindow win(backend.gpu());

    // 1) Multi-chord sequences, modifier-only passthrough, Escape cancel, and timeout reset
    {
        ActionRegistry reg;
        int comment_hits = 0;
        int uncomment_hits = 0;
        int quick_g_hits = 0;

        reg.bind_key(KeyBinding("ctrl-k ctrl-c", "editor::comment_line", "Editor"));
        reg.bind_key(KeyBinding("ctrl-k ctrl-u", "editor::uncomment_line", "Editor"));
        reg.bind_key(KeyBinding("g g", "nav::scroll_top", "Editor"));
        reg.on_action("editor::comment_line", [&](Window&) { ++comment_hits; });
        reg.on_action("editor::uncomment_line", [&](Window&) { ++uncomment_hits; });
        reg.on_action("nav::scroll_top", [&](Window&) { ++quick_g_hits; });

        Modifiers ctrl_m{};
        ctrl_m.ctrl = true;
        const std::vector<KeyContext> ctx_stack = {KeyContext("Workspace"), KeyContext("Editor")};

        // Chord 1: Ctrl+K enters Pending state without dispatching yet
        KeyMatchResult r1 = reg.match_key_chain(KeyEvent{'K', true, ctrl_m, false}, win, ctx_stack);
        CHECK(r1.status == KeyMatchStatus::Pending && r1.consumed());
        CHECK(reg.has_pending_chords());
        CHECK(reg.format_pending_chords() == "ctrl-k");
        CHECK(comment_hits == 0 && uncomment_hits == 0);

        // Bare modifier keydown between chords must NOT clear pending chord prefix
        KeyMatchResult r_mod = reg.match_key_chain(KeyEvent{key::Control, true, ctrl_m, false}, win, ctx_stack);
        CHECK(r_mod.status == KeyMatchStatus::None);
        CHECK(reg.has_pending_chords());

        // Chord 2: Ctrl+C completes the sequence and dispatches `editor::comment_line`
        KeyMatchResult r2 = reg.match_key_chain(KeyEvent{'C', true, ctrl_m, false}, win, ctx_stack);
        CHECK(r2.status == KeyMatchStatus::Dispatched && r2.action == "editor::comment_line");
        CHECK(!reg.has_pending_chords());
        CHECK(comment_hits == 1);

        // Escape while pending cancels the sequence cleanly and consumes Escape
        CHECK(reg.match_key_chain(KeyEvent{'K', true, ctrl_m, false}, win, ctx_stack).status == KeyMatchStatus::Pending);
        KeyMatchResult r_esc = reg.match_key_chain(KeyEvent{key::Escape, true, {}, false}, win, ctx_stack);
        CHECK(r_esc.status == KeyMatchStatus::Cancelled && r_esc.consumed());
        CHECK(!reg.has_pending_chords());

        // Timeout expiration resets stale pending chord automatically
        reg.set_chord_timeout_ms(10);
        CHECK(reg.match_key_chain(KeyEvent{'K', true, ctrl_m, false}, win, ctx_stack).status == KeyMatchStatus::Pending);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        // Now 'G' starts fresh as chord 1 of "g g" instead of failing as "ctrl-k g"
        KeyMatchResult rg1 = reg.match_key_chain(KeyEvent{'G', true, {}, false}, win, ctx_stack);
        CHECK(rg1.status == KeyMatchStatus::Pending && reg.format_pending_chords() == "g");
        KeyMatchResult rg2 = reg.match_key_chain(KeyEvent{'G', true, {}, false}, win, ctx_stack);
        CHECK(rg2.status == KeyMatchStatus::Dispatched && quick_g_hits == 1);
    }

    // 2) Boolean context predicates (`&&`, `||`, `!`, `==`, `!=`, `>`) + single-key studio shortcuts & `unbind`
    {
        ActionRegistry reg;
        std::string last_action;

        reg.bind_key(KeyBinding("b", "tool::brush", "Canvas && !TextEditing && !Modal"));
        reg.bind_key(KeyBinding("[", "brush::shrink", "Canvas && !TextEditing"));
        reg.bind_key(KeyBinding("]", "brush::grow", "Canvas && !TextEditing"));
        reg.bind_key(KeyBinding("m", "mask::invert", "Workspace > Canvas && (mode == mask || mode == stencil) && lock != true"));

        reg.on_action("tool::brush", [&](Window&) { last_action = "brush"; });
        reg.on_action("brush::shrink", [&](Window&) { last_action = "shrink"; });
        reg.on_action("brush::grow", [&](Window&) { last_action = "grow"; });
        reg.on_action("mask::invert", [&](Window&) { last_action = "mask_invert"; });

        const std::vector<KeyContext> canvas_paint = {
            KeyContext("Workspace Modal"),
            KeyContext("Canvas !Modal mode=mask lock=false")
        };
        // Inner `!Modal` clears outer `Modal`; `b`, `[`, `]`, and `m` all match!
        CHECK(reg.handle_key_chain(KeyEvent{'B', true, {}, false}, win, canvas_paint) && last_action == "brush");
        CHECK(reg.handle_key_chain(KeyEvent{key::BracketLeft, true, {}, false}, win, canvas_paint) && last_action == "shrink");
        CHECK(reg.handle_key_chain(KeyEvent{key::BracketRight, true, {}, false}, win, canvas_paint) && last_action == "grow");
        CHECK(reg.handle_key_chain(KeyEvent{'M', true, {}, false}, win, canvas_paint) && last_action == "mask_invert");

        // Focusing an inner numeric input pushes `TextEditing`: single-key tool shortcuts yield immediately
        std::vector<KeyContext> numeric_focused = canvas_paint;
        numeric_focused.emplace_back("TextEditing");
        last_action.clear();
        CHECK(!reg.handle_key_chain(KeyEvent{'B', true, {}, false}, win, numeric_focused));
        CHECK(!reg.handle_key_chain(KeyEvent{key::BracketLeft, true, {}, false}, win, numeric_focused));
        CHECK(last_action.empty());

        // `unbind_key` disables default shortcut at same/inner scope; subsequent user binding re-binds it
        reg.unbind_key("b", "Canvas");
        KeyMatchResult unb = reg.match_key_chain(KeyEvent{'B', true, {}, false}, win, canvas_paint);
        CHECK(unb.status == KeyMatchStatus::Unbound && !unb.consumed());

        reg.on_action("tool::airbrush", [&](Window&) { last_action = "airbrush"; });
        reg.bind_key(KeyBinding("b", "tool::airbrush", "Canvas"));
        CHECK(reg.handle_key_chain(KeyEvent{'B', true, {}, false}, win, canvas_paint) && last_action == "airbrush");
    }

    // 3) Explicit `tab_index` focus ordering (`> 0` ascending -> `0` in tree order -> `< 0` click-only)
    {
        FocusHandle fh_second = win.create_focus_handle().tab_index(2);
        FocusHandle fh_click_only = win.create_focus_handle().tab_index(-1);

        auto root = div().flex().flex_row().w(400).h(80)
            .child(div().id("zero-first").tab_stop(true).w(40).h(30))
            .child(div().track_focus(fh_click_only).role(Role::Panel).aria_label("Canvas Host").w(40).h(30))
            .child(div().track_focus(fh_second).w(40).h(30))
            .child(div().id("pos-1a").tab_index(1).w(40).h(30))
            .child(div().id("zero-second").tab_index(0).w(40).h(30))
            .child(div().id("pos-1b").tab_index(1).w(40).h(30));

        LayoutTree layout;
        LayoutContext lcx{layout, nullptr, 1.0f};
        LayoutNodeId rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {400, 80});

        HitboxRegistry hitboxes;
        PrepaintContext pcx{layout, hitboxes, {-10.0f, -10.0f}, 0, fh_click_only.id, true, {0, 0, 400, 80}};
        root.prepaint(layout.bounds(rid), win, pcx);

        const Hitbox* neg_hb = hitboxes.find_by_id(fh_click_only.id);
        CHECK(neg_hb != nullptr);
        CHECK(neg_hb->is_click_focusable());
        CHECK(!neg_hb->is_sequential_tab_stop());
        CHECK(neg_hb->tab_index == -1);

        const std::vector<uint64_t> expected_order = {
            element_id("pos-1a"),
            element_id("pos-1b"),
            fh_second.id,
            element_id("zero-first"),
            element_id("zero-second")
        };
        CHECK(hitboxes.tab_order() == expected_order);

        uint64_t cur = 0;
        for (uint64_t expected_id : expected_order) {
            cur = hitboxes.next_focus_id(cur, false);
            CHECK(cur == expected_id);
        }
        // Wrap around forward & backward
        CHECK(hitboxes.next_focus_id(expected_order.back(), false) == expected_order.front());
        CHECK(hitboxes.next_focus_id(expected_order.front(), true) == expected_order.back());

        auto a11y = build_accessibility_tree(hitboxes, fh_click_only.id);
        bool saw_neg_a11y = false;
        for (const auto& n : a11y) {
            if (n.id == fh_click_only.id) {
                saw_neg_a11y = true;
                CHECK(n.focusable && !n.tab_stop && n.tab_index == -1 && n.focused);
            }
        }
        CHECK(saw_neg_a11y);
    }

    // 4) Outbound OS file drag (`on_drag_files` lazy 4 DIP hysteresis + `Window::start_file_drag`)
    {
        int generator_runs = 0;
        ExternalDragResult callback_result = ExternalDragResult::Unsupported;

        auto root = div().w(200).h(100)
            .child(
                div().id("layer-export-chip").w(120).h(36)
                    .on_drag_files(
                        [&](const DragStartEvent&, Window&) -> FileDragOptions {
                            ++generator_runs;
                            return FileDragOptions{
                                {"/tmp/layer_albedo.png", "/tmp/layer_normal.png"},
                                "2 Exported Layers",
                                true
                            };
                        },
                        [&](ExternalDragResult res, Window&) {
                            callback_result = res;
                        }
                    )
            );

        LayoutTree layout;
        LayoutContext lcx{layout, nullptr, 1.0f};
        LayoutNodeId rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {200, 100});

        HitboxRegistry hitboxes;
        PrepaintContext pcx{layout, hitboxes, {20.0f, 15.0f}, 0, 0, false, {0, 0, 200, 100}};
        root.prepaint(layout.bounds(rid), win, pcx);

        DragController& dc = win.drag_controller();
        dc.handle_mouse_down({20.0f, 15.0f}, {}, hitboxes);
        // Sub-hysteresis movement (2 DIPs < 4 DIPs): lazy file export must NOT trigger yet!
        CHECK(!dc.handle_mouse_move({22.0f, 15.0f}, true, {}, hitboxes, win));
        CHECK(generator_runs == 0 && win.external_drag_calls_ == 0);

        // Crossing 4 DIP hysteresis triggers lazy export once and hands off directly to OS drag
        CHECK(dc.handle_mouse_move({28.0f, 15.0f}, true, {}, hitboxes, win));
        CHECK(generator_runs == 1);
        CHECK(win.external_drag_calls_ == 1);
        CHECK(!dc.is_dragging());
        CHECK(win.last_file_drag_.paths.size() == 2);
        CHECK(win.last_file_drag_.paths[0] == "/tmp/layer_albedo.png");
        CHECK(win.last_file_drag_.allow_move);
        CHECK(callback_result == ExternalDragResult::Copied);

#ifdef _WIN32
        // Exercise Win32 OLE CF_HDROP IDataObject + IDropSource + DoDragDrop path on headless Windows
        WindowOptions wopts{};
        wopts.width = 160;
        wopts.height = 120;
        wopts.backend = PreferredBackend::Software;
        UiSurface surf;
        if (surf.create_standalone(wopts, [](Window&) -> ElementPtr {
                return div().size_full().into_any();
            })) {
            ExternalDragResult wres = surf.window()->start_file_drag({"C:/temp/test_layer.png"});
            CHECK(wres == ExternalDragResult::Cancelled || wres == ExternalDragResult::Copied);
        }
#endif
    }
}


struct LayerThumbModel {
    std::string name;
    int version = 0;
    bool thumb_ready = false;
};

struct LayerSavedEvent {
    std::string path;
    size_t bytes = 0;
};

struct LayerErrorEvent {
    std::string reason;
};

void test_async_executors_tasks_weak_entity_subscriptions_and_events() {
    SoftwareBackend backend;
    backend.resize(240, 160);

    // 1) WeakEntity<T>, RAII Subscription auto-unsubscribe, safe outliving, and typed EventEmitter<E>
    {
        Subscription outliving_sub;
        {
            HeadlessWindow win(backend.gpu());
            auto ent = win.create_entity<LayerThumbModel>(LayerThumbModel{"Base", 1, false});
            WeakEntity<LayerThumbModel> weak = win.downgrade_entity(ent);
            CHECK(!weak.expired() && weak.upgrade().has_value() && *weak.upgrade() == ent);

            int obs_count = 0;
            {
                Subscription scoped_sub = win.observe<LayerThumbModel>(ent, [&](const LayerThumbModel&, Window&) {
                    ++obs_count;
                });
                CHECK(scoped_sub.valid());
                CHECK(win.update_entity(ent, [](LayerThumbModel& m) { m.version = 2; }));
                CHECK(obs_count == 1);
            }
            // `scoped_sub` dropped -> observer automatically unsubscribed!
            CHECK(win.update_entity(ent, [](LayerThumbModel& m) { m.version = 3; }));
            CHECK(obs_count == 1);

            // Typed EventEmitter: distinct event types route independently
            int saved_hits = 0;
            size_t saved_bytes = 0;
            int err_hits = 0;
            Subscription saved_sub = win.subscribe_event<LayerThumbModel, LayerSavedEvent>(
                ent, [&](const LayerThumbModel& m, const LayerSavedEvent& ev, Window&) {
                    CHECK(m.name == "Base");
                    ++saved_hits;
                    saved_bytes = ev.bytes;
                });
            Subscription err_sub = win.subscribe_event<LayerThumbModel, LayerErrorEvent>(
                ent, [&](const LayerThumbModel&, const LayerErrorEvent&, Window&) {
                    ++err_hits;
                });

            CHECK(win.emit_event(ent, LayerSavedEvent{"/tmp/base.png", 4096}));
            CHECK(saved_hits == 1 && saved_bytes == 4096 && err_hits == 0);
            CHECK(win.emit_event(ent, LayerErrorEvent{"disk full"}));
            CHECK(err_hits == 1 && saved_hits == 1);

            // Store a subscription that intentionally outlives `win` to verify zero UAF on teardown
            outliving_sub = win.observe<LayerThumbModel>(ent, [](const LayerThumbModel&, Window&) {});
            CHECK(outliving_sub.valid());

            // Destroying the entity expires `WeakEntity` immediately
            CHECK(win.destroy_entity(ent));
            CHECK(weak.expired() && !weak.upgrade().has_value());
        }
        // `win` is now destroyed; `outliving_sub` must be expired and cancel cleanly with zero UAF
        CHECK(!outliving_sub.valid());
        outliving_sub.cancel();
    }

    // 2) BackgroundExecutor priority scheduling, cooperative CancelToken, RAII Task drop, detach & FallibleTask
    {
        BackgroundExecutor pool(1); // 1 worker makes priority ordering 100% deterministic
        CHECK(pool.active_worker_count() == 0); // Lazy spawn: 0 threads until first spawn

        std::atomic<bool> gate_release{false};
        std::atomic<bool> gate_entered{false};
        std::vector<int> order;
        std::mutex order_mtx;

        // Hold the single worker on a gate while enqueueing Low, Normal, and High jobs
        Task<void> blocker = pool.spawn([&]() {
            gate_entered.store(true, std::memory_order_release);
            while (!gate_release.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }, TaskPriority::High);

        while (!gate_entered.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(pool.active_worker_count() == 1);

        Task<void> t_low = pool.spawn([&]() {
            std::lock_guard<std::mutex> lk(order_mtx);
            order.push_back(1);
        }, TaskPriority::Low);
        Task<void> t_norm = pool.spawn([&]() {
            std::lock_guard<std::mutex> lk(order_mtx);
            order.push_back(2);
        }, TaskPriority::Normal);
        Task<void> t_high = pool.spawn([&]() {
            std::lock_guard<std::mutex> lk(order_mtx);
            order.push_back(3);
        }, TaskPriority::High);

        gate_release.store(true, std::memory_order_release);
        CHECK(blocker.wait());
        CHECK(t_high.wait());
        CHECK(t_norm.wait());
        CHECK(t_low.wait());
        CHECK(order.size() == 3 && order[0] == 3 && order[1] == 2 && order[2] == 1);

        // Cooperative cancellation when RAII `Task` is dropped
        std::atomic<bool> saw_cancel{false};
        std::atomic<bool> started{false};
        {
            Task<int> cancellable = pool.spawn([&](CancelToken tok) -> int {
                started.store(true, std::memory_order_release);
                for (int i = 0; i < 200; ++i) {
                    if (tok.is_cancelled()) {
                        saw_cancel.store(true, std::memory_order_release);
                        return -1;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                return 42;
            });
            while (!started.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            // Dropping `cancellable` here triggers `tok.cancel()` automatically
        }
        for (int i = 0; i < 100 && !saw_cancel.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(saw_cancel.load(std::memory_order_acquire));

        // Detached task runs to completion even after handle is released
        std::atomic<int> detached_done{0};
        pool.spawn([&]() {
            detached_done.store(77, std::memory_order_release);
        }).detach();
        for (int i = 0; i < 100 && detached_done.load(std::memory_order_acquire) == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(detached_done.load(std::memory_order_acquire) == 77);

        // FallibleTask<int> (`Task<StatusOr<int>>`) success and error propagation
        FallibleTask<int> ok_task = pool.spawn([]() -> StatusOr<int> { return 123; });
        auto ok_res = ok_task.wait();
        CHECK(ok_res.has_value() && ok_res->ok() && ok_res->value() == 123);

        FallibleTask<int> err_task = pool.spawn([]() -> StatusOr<int> {
            return Status::error(StatusCode::InvalidArgument, "bad brush preset");
        });
        auto err_res = err_task.wait();
        CHECK(err_res.has_value() && !err_res->ok() && err_res->status().code == StatusCode::InvalidArgument);

        // Timed background task (`spawn_after`)
        Task<int> delayed = pool.spawn_after(std::chrono::milliseconds(10), []() { return 99; });
        auto delayed_res = delayed.wait_for(std::chrono::milliseconds(500));
        CHECK(delayed_res.has_value() && *delayed_res == 99);
    }

    // 3) DedicatedExecutor strict FIFO serialized execution on a single thread
    {
        DedicatedExecutor io_worker;
        std::vector<int> seq;
        std::vector<Task<void>> tasks;
        for (int i = 0; i < 8; ++i) {
            tasks.push_back(io_worker.spawn([&, i]() {
                seq.push_back(i);
            }));
        }
        for (auto& t : tasks) CHECK(t.wait());
        CHECK(seq.size() == 8);
        for (int i = 0; i < 8; ++i) CHECK(seq[static_cast<size_t>(i)] == i);
    }

    // 4) Background -> UI continuation (`then_on_window`), `AsyncWindowContext`, and safe window close
    {
        auto shared_pool = std::make_shared<BackgroundExecutor>(2);
        AsyncWindowContext dangling_ctx;
        std::atomic<int> ui_continuation_runs{0};

        {
            HeadlessWindow win(backend.gpu());
            win.set_background_executor(shared_pool);
            dangling_ctx = win.async_context();
            CHECK(dangling_ctx.is_alive());

            auto layer_ent = win.create_entity<LayerThumbModel>(LayerThumbModel{"Sketch", 1, false});
            WeakEntity<LayerThumbModel> weak_layer = win.downgrade_entity(layer_ent);

            int saved_events = 0;
            Subscription ev_sub = win.subscribe_event<LayerThumbModel, LayerSavedEvent>(
                layer_ent, [&](const LayerThumbModel&, const LayerSavedEvent&, Window&) {
                    ++saved_events;
                });

            // Chain background computation directly onto UI thread via `.then_on_window(...)`
            Task<int> pipeline = win.spawn_background([]() -> int {
                return 256 * 256;
            }).then_on_window(win.async_context(), [weak_layer, &ui_continuation_runs](int pixels, Window& w) -> int {
                ++ui_continuation_runs;
                if (auto live = weak_layer.upgrade()) {
                    w.update_entity(*live, [](LayerThumbModel& m) { m.thumb_ready = true; });
                }
                return pixels;
            });

            // Wait for background step to post to UI queue, then drain UI tasks
            for (int i = 0; i < 100 && !pipeline.is_ready(); ++i) {
                win.drain_ui_tasks();
                if (!pipeline.is_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            auto piped = pipeline.wait_for(std::chrono::milliseconds(200));
            CHECK(piped.has_value() && *piped == 65536);
            CHECK(ui_continuation_runs.load() == 1);
            CHECK(win.read_entity(layer_ent)->thumb_ready);

            // Background worker mutating WeakEntity and emitting typed event via AsyncWindowContext
            Task<void> bg_emit = win.spawn_background([ctx = win.async_context(), weak_layer]() {
                ctx.update_entity(weak_layer, [](LayerThumbModel& m) { m.version = 9; });
                ctx.emit_event(weak_layer, LayerSavedEvent{"/tmp/sketch.png", 1024});
            });
            CHECK(bg_emit.wait());
            win.drain_ui_tasks();
            CHECK(win.read_entity(layer_ent)->version == 9);
            CHECK(saved_events == 1);

            // ForegroundExecutor::spawn_after cancels its timer cleanly when dropped
            int timer_fired = 0;
            {
                Task<void> ui_timer = win.spawn_after_ui(5, [&](Window&) { ++timer_fired; });
                win.drain_ui_tasks(); // registers timer
            }
            win.drain_ui_tasks(); // processes cancel_timer posted by ~Task()
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            win.fire_due_timers();
            CHECK(timer_fired == 0);
        }

        // Window is now destroyed: `dangling_ctx` must report dead and reject updates cleanly
        CHECK(!dangling_ctx.is_alive());
        CHECK(!dangling_ctx.update([&](Window&) { ++ui_continuation_runs; }));
        CHECK(ui_continuation_runs.load() == 1);
    }
}

} // namespace

int main() {
    test_frame_arena();
    test_flexbox_three_column_studio_layout();
    test_flexbox_gap_padding_and_justify();
    test_div_and_custom_canvas_atomic_paint_and_z_order();
    test_shadows_gradients_and_independent_corners();
    test_exponential_damping_converges_and_sleeps();
    test_msdf_atlas_lookup_and_median_rendering();
    test_glyph_cache_dpi_exact_and_reuse();
#ifdef _WIN32
    test_dwrite_rasterizer_dpi_scaling();
    test_d3d11_pipeline_initializes_on_desktop();
    test_ui_surface_post_to_ui_from_worker_thread();
    test_gl3_backend_init_and_batched_rendering();
#endif
    test_actions_and_keybindings();
    test_string_id_hover_closure_focus_and_click();
    test_scroll_offset_clipping_and_hittest_primitive();
    test_absolute_clamping_dismiss_and_keyboard_primitives();
    test_text_layout_hit_test_x_and_word_wrap();
    test_software_backend_1280x760_studio_frame_performance();
    test_rounded_sdf_clip_elision_and_focus_visible();
    test_status_and_log_callback();
    test_pointer_event_and_coalesced_samples();
    test_nested_clips_z_hover_auto_id_and_texture_subrect();
    test_arena_destructors_state_entities_focus_and_capture_bubble();
    test_flexbox_wrap_virtual_list_portals_and_dnd();
    test_shaping_memory_fonts_lru_subpixel_color_and_ime();
    test_compositing_paths_vulkan_and_desktop_apis();
    test_cpp20_retained_tree_zero_copy_canvas_and_shared_device();
    test_thorvg_svg_and_lottie_vector_cache();
    test_desktop_primitives_timers_close_veto_clipboard_image_and_menus();
    test_glyph_hit_testing_styled_text_and_text_input_handler();
    test_multi_chord_keymap_context_predicates_tab_index_and_file_drag();
    test_async_executors_tasks_weak_entity_subscriptions_and_events();

    if (g_failed == 0) {
        std::printf("PrismaUI tests: ALL PASSED (32/32)\n");
        return 0;
    }
    std::fprintf(stderr, "PrismaUI tests: %d FAILED\n", g_failed);
    return 1;
}
