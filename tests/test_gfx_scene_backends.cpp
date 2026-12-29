#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

TEST_CASE("Div and custom Canvas atomic paint and z-order", "[gfx][scene][canvas]") {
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
    REQUIRE(hit_canvas != nullptr);
    REQUIRE(hit_canvas->id == 3);
    CHECK(hit_canvas->cursor == CursorKind::Crosshair);
    const Hitbox* hit_splitter = hitboxes.top_hit({102, 100});
    REQUIRE(hit_splitter != nullptr);
    CHECK(hit_splitter->id == 2);

    // Exact atomic pixel verification (BGRA8 = 0xAARRGGBB):
    // Left panel = #C03030, Splitter = #5B8DD6, Custom Canvas external texture = #20E040!
    CHECK(backend.pixel_bgra(50, 100) == 0xFFC03030u);
    CHECK(backend.pixel_bgra(102, 100) == 0xFF5B8DD6u);
    CHECK(backend.pixel_bgra(200, 100) == 0xFF20E040u);

    backend.destroy_texture(tex);
    CHECK(!tex.valid());
}

TEST_CASE("Shadows, gradients and independent corner radii", "[gfx][quads]") {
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

TEST_CASE("Exponential damping converges and sleeps", "[gfx][animation]") {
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
    REQUIRE(c1.b > theme.bg_control.b);
    CHECK(c1.b < theme.accent.b);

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

TEST_CASE("MsdfAtlas lookup and median SDF rendering", "[gfx][msdf]") {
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

#ifdef _WIN32
TEST_CASE("D3D11 Feature Level 10 instanced pipeline initialization and batching", "[gfx][win32][d3d11]") {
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

TEST_CASE("Win32 OpenGL 3 backend initialization and batched rendering", "[gfx][win32][gl3]") {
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
TEST_CASE("SoftwareBackend 1280x760 studio frame and dirty-rect hover performance", "[gfx][software][perf]") {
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

    // 1) Measure full-frame SIMD rasterization (forcing full_dirty each frame)
    backend.render(sc, theme.bg_surface, 1.0f);
    auto t0 = std::chrono::steady_clock::now();
    constexpr int kFrames = 10;
    for (int f = 0; f < kFrames; ++f) {
        backend.invalidate_all();
        backend.render(sc, theme.bg_surface, 1.0f);
    }
    auto t1 = std::chrono::steady_clock::now();
    double full_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
    std::printf("  [Bench] SoftwareBackend 1280x760 FULL frame (%s): %.2f ms (%.0f FPS)\n",
                backend.active_simd_name(), full_ms, 1000.0 / std::max(0.01, full_ms));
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
    REQUIRE(dr.w <= 205.0f);
    CHECK(dr.h <= 32.0f);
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

TEST_CASE("Rounded SDF clip elision and focus-visible ring", "[gfx][clip][focus]") {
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

TEST_CASE("Nested clips, z-order hover, source_location auto-ID and texture subrect", "[gfx][clip][texture]") {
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
        REQUIRE(hit != nullptr);
        REQUIRE(hit->id != 0);
        CHECK(static_cast<bool>(hit->callbacks().on_click));
        ClickEvent cev{{20, 20}, {}, false, 2};
        hit->callbacks().on_click(cev, win);
        REQUIRE(clicks == 1);
        CHECK(seen_clicks == 2);
    }

    // 4) Non-destructive multi-page GlyphCache overflow (page 0 texture stays alive when page 1 allocates)
    {
        MockFontRasterizer mock;
        GlyphCache tiny_cache(mock, backend.gpu(), 128); // 128x128 page forces multi-page spill with 28px glyphs
        FontKey fk{"TestSans", 28.0f, false};
        const CachedGlyph& g_a = tiny_cache.get_glyph(fk, 'A', 1.0f);
        TextureHandle page0_tex = tiny_cache.atlas_texture(g_a.page_index);
        Rect page0_uv = g_a.uv_rect;
        REQUIRE(page0_tex.valid());
        CHECK(g_a.page_index == 0);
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
        REQUIRE(r_ch >= 126);
        CHECK(r_ch <= 130);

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
        REQUIRE(reg.handle_key(kev, win, "Editor"));
        CHECK(fired == "editor");
        REQUIRE(reg.handle_key(kev, win, ""));
        CHECK(fired == "global");
    }
}


TEST_CASE("Compositing layers, vector PathBuilder, Vulkan 1.1 and desktop graphics APIs", "[gfx][path][vulkan]") {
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
        REQUIRE(((hole_px >> 16) & 0xFFu) == 0);
        REQUIRE(((hole_px >> 8) & 0xFFu) == 0);
        CHECK((hole_px & 0xFFu) == 0);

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
        REQUIRE(!mons.empty());
        CHECK(mons[0].bounds_px.w > 0.0f);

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
        REQUIRE(a11y[0].role == Role::TitleBar);
        CHECK(a11y[0].children.size() == 1);
        REQUIRE(a11y[0].children[0].role == Role::Button);
        CHECK(a11y[0].children[0].label == "Close Window");
        REQUIRE(a11y[1].role == Role::Panel);
        CHECK(a11y[1].children.size() == 1);
        REQUIRE(a11y[1].children[0].role == Role::Slider);
        REQUIRE(a11y[1].children[0].label == "Master Gain");
        CHECK(a11y[1].children[0].focused);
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
            REQUIRE(b > 200);
            CHECK(r < 80);

            // Orange vector circle interior
            px_at(68, 28, r, g, b);
            REQUIRE(r > 220);
            REQUIRE(g > 130);
            CHECK(b < 40);

            // Green-mint textured quad interior
            px_at(104, 24, r, g, b);
            REQUIRE(g > 230);
            CHECK(r < 20);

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

TEST_CASE("ThorVG SVG and Lottie vector asset cache", "[gfx][vector][thorvg]") {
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



TEST_CASE("32-byte indexed SceneCommand, deduplicated clip table and zero-clone slice replay",
          "[gfx][scene][memory]") {
    CHECK(sizeof(SceneCommand) == 32);

    SoftwareBackend backend;
    backend.resize(160, 120);

    uint32_t tex_px[4] = {0xFF2080FFu, 0xFF2080FFu, 0xFF2080FFu, 0xFF2080FFu};
    TextureDesc td{};
    td.width = 2;
    td.height = 2;
    td.format = TextureFormat::Rgba8Unorm;
    td.initial_data = tex_px;
    td.initial_stride_bytes = 8;
    TextureHandle tex = backend.create_texture(td);
    REQUIRE(tex.valid());

    uint8_t cpu_rgba[16] = {
        255, 0, 0, 255,  255, 0, 0, 255,
        255, 0, 0, 255,  255, 0, 0, 255
    };
    CpuFramebufferView fb_view{cpu_rgba, 2, 2, 8, AlphaMode::Premultiplied};

    int custom_draws = 0;
    Rect last_custom_bounds{};

    Scene rec_scene;
    rec_scene.clear({0, 0, 160, 120});
    // Pushing and popping identical clip scopes must deduplicate into one SceneClip table entry.
    for (int k = 0; k < 5; ++k) {
        rec_scene.push_clip({4, 4, 140, 100}, Corners::all(6.0f));
        rec_scene.pop_clip();
    }
    CHECK(rec_scene.clips().size() == 2);

    const size_t cmd_start = rec_scene.commands().size();
    const size_t vert_start = rec_scene.mesh_vertices().size();
    const size_t pre_start = rec_scene.pre_pass_callbacks().size();

    rec_scene.push_clip({4, 4, 140, 100}, Corners::all(6.0f));
    rec_scene.push_layer(0.9f, {4, 4, 120, 90});
    ShadowPrimitive sp{};
    sp.bounds = {8, 8, 40, 24};
    sp.shadow = {{0, 2}, 4.0f, 0.0f, rgb(0x000000).with_alpha(0.5f), false};
    rec_scene.paint_shadow(sp);

    QuadPrimitive qp{};
    qp.bounds = {8, 8, 40, 24};
    qp.background = rgb(0x3366CC);
    qp.background_end = rgb(0x3366CC);
    rec_scene.paint_quad(qp);

    rec_scene.paint_texture({52, 8, 16, 16}, tex);
    rec_scene.paint_msdf_icon({72, 8, 16, 16}, tex, {0, 0, 1, 1}, rgb(0xFFFFFF), 4.0f);
    rec_scene.paint_cpu_framebuffer({92, 8, 8, 8}, fb_view);
    rec_scene.paint_line({8, 40}, {48, 44}, rgb(0x00FF88), 2.0f);

    PathBuilder tri;
    tri.move_to({8, 52});
    tri.line_to({28, 52});
    tri.line_to({18, 70});
    tri.close();
    rec_scene.fill_path(tri, rgb(0xFFAA00));

    rec_scene.paint_custom_gpu({36, 52, 30, 18}, [&](GpuContext&, Rect b_px, Rect) {
        ++custom_draws;
        last_custom_bounds = b_px;
    });
    rec_scene.pop_layer();
    rec_scene.pop_clip();

    RecordedSceneSlice slice = rec_scene.capture_slice(cmd_start, vert_start, pre_start, {4.0f, 4.0f});
    REQUIRE(slice.commands.size() == 10);
    CHECK(slice.clips.size() == 1);

    const CustomGpuDrawCallback* orig_custom_ptr = nullptr;
    for (const SceneCommand& c : slice.commands) {
        if (c.kind == PrimitiveKind::CustomGpuDraw) {
            const auto& cd = slice.custom_draw(c);
            REQUIRE(static_cast<bool>(cd.callback));
            orig_custom_ptr = cd.callback.shared().get();
        }
    }
    REQUIRE(orig_custom_ptr != nullptr);

    Scene replay_scene;
    replay_scene.clear({0, 0, 160, 120});
    replay_scene.replay_slice(slice, {16.0f, 12.0f}); // +12x, +8y shift
    REQUIRE(replay_scene.commands().size() == 10);

    bool verified_custom = false;
    for (const SceneCommand& c : replay_scene.commands()) {
        CHECK_NEAR(replay_scene.clip(c).scissor.x, 16.0f, 0.01f);
        CHECK_NEAR(replay_scene.clip(c).scissor.y, 12.0f, 0.01f);
        if (c.kind == PrimitiveKind::CustomGpuDraw) {
            const auto& cd = replay_scene.custom_draw(c);
            CHECK(cd.callback.shared().get() == orig_custom_ptr);
            CHECK_NEAR(cd.bounds.x, 48.0f, 0.01f);
            CHECK_NEAR(cd.bounds.y, 60.0f, 0.01f);
            verified_custom = true;
        } else if (c.kind == PrimitiveKind::Line) {
            const auto& ln = replay_scene.line(c);
            CHECK_NEAR(ln.p0.x, 20.0f, 0.01f);
            CHECK_NEAR(ln.p0.y, 48.0f, 0.01f);
        } else if (c.kind == PrimitiveKind::Quad) {
            const auto& q = replay_scene.quad(c);
            CHECK_NEAR(q.bounds.x, 20.0f, 0.01f);
            CHECK_NEAR(q.bounds.y, 16.0f, 0.01f);
        }
    }
    CHECK(verified_custom);

    backend.invalidate_all();
    backend.render(replay_scene, rgb(0x101014), 1.0f);
    CHECK(custom_draws == 1);
    CHECK_NEAR(last_custom_bounds.x, 48.0f, 0.01f);
    CHECK_NEAR(last_custom_bounds.y, 60.0f, 0.01f);

    backend.destroy_texture(tex);
}

TEST_CASE("Scene draw-call coalescing collapses disjoint row ping-pong while preserving overlap Z-order",
          "[gfx][scene][coalesce][vulkan]") {
    // 1) CPU display-list coalescing verification on a 24-row abutting panel (Quad + 3 glyph TextureQuads/row)
    {
        SoftwareBackend backend;
        backend.resize(240, 520);
        const uint8_t white_px[16] = {
            255, 255, 255, 255,  255, 255, 255, 255,
            255, 255, 255, 255,  255, 255, 255, 255
        };
        TextureHandle atlas = backend.create_rgba8_texture(2, 2, white_px);
        REQUIRE(atlas.valid());

        Scene panel;
        panel.clear({0, 0, 240, 520});
        panel.push_clip({8, 8, 224, 480});
        constexpr int kRows = 24;
        for (int r = 0; r < kRows; ++r) {
            const float y = 8.0f + static_cast<float>(r) * 20.0f;
            QuadPrimitive row_bg{};
            row_bg.bounds = {8.0f, y, 224.0f, 20.0f}; // edge-abutting rows [y, y+20]
            row_bg.background = (r & 1) ? rgb(0x222632) : rgb(0x1B1E28);
            row_bg.background_end = row_bg.background;
            row_bg.snap_to_pixel = true;
            panel.paint_quad(row_bg);

            // Include a full-height 20px icon/glyph box touching the row bottom edge y + 20
            panel.paint_texture({12.0f, y, 20.0f, 20.0f}, atlas, {0, 0, 1, 1}, true, rgb(0x60A5FA));
            panel.paint_texture({38.0f, y + 4.0f, 60.0f, 12.0f}, atlas, {0, 0, 1, 1}, true, rgb(0xE2E8F0));
            panel.paint_texture({104.0f, y + 4.0f, 48.0f, 12.0f}, atlas, {0, 0, 1, 1}, true, rgb(0x94A3B8));
        }
        panel.pop_clip();

        REQUIRE(panel.commands().size() == static_cast<size_t>(kRows * 4));
        SceneCoalesceScratch scratch;
        std::vector<uint32_t> order;
        panel.build_coalesced_indices(order, scratch);
        REQUIRE(order.size() == static_cast<size_t>(kRows * 4));

        // All 24 row Quads must appear in one contiguous prefix, followed by all 72 TextureQuads.
        for (int i = 0; i < kRows; ++i) {
            CHECK(panel.commands()[order[static_cast<size_t>(i)]].kind == PrimitiveKind::Quad);
        }
        for (int i = kRows; i < kRows * 4; ++i) {
            CHECK(panel.commands()[order[static_cast<size_t>(i)]].kind == PrimitiveKind::TextureQuad);
        }

        // 2) Overlapping badge Quad + outset Shadow + PushLayer barriers must preserve strict painter's order
        Scene overlap_sc;
        overlap_sc.clear({0, 0, 200, 160});

        QuadPrimitive base_q{};
        base_q.bounds = {10, 10, 120, 40};
        base_q.background = rgb(0x1D4ED8);
        base_q.background_end = base_q.background;
        overlap_sc.paint_quad(base_q); // idx 0

        overlap_sc.paint_texture({20, 16, 80, 24}, atlas, {0, 0, 1, 1}, true, rgb(0xFFFFFF)); // idx 1

        // Overlapping badge Quad painted ON TOP of idx 1 TextureQuad -> must NOT coalesce into idx 0!
        QuadPrimitive badge_q{};
        badge_q.bounds = {40, 18, 44, 20};
        badge_q.background = rgb(0xDC2626);
        badge_q.background_end = badge_q.background;
        overlap_sc.paint_quad(badge_q); // idx 2

        // Top glyph inside badge ON TOP of idx 2 badge Quad -> must NOT coalesce into idx 1!
        overlap_sc.paint_texture({48, 22, 24, 12}, atlas, {0, 0, 1, 1}, true, rgb(0x22C55E)); // idx 3

        // Outset drop shadow whose blur halo reaches upward over idx 3 -> must remain after idx 3!
        ShadowPrimitive float_sh{};
        float_sh.bounds = {46, 44, 60, 28};
        float_sh.shadow = {{0, 0}, 12.0f, 2.0f, rgb(0x000000).with_alpha(0.7f), false};
        overlap_sc.paint_shadow(float_sh); // idx 4

        overlap_sc.build_coalesced_indices(order, scratch);
        REQUIRE(order.size() == 5);
        CHECK(order[0] == 0u);
        CHECK(order[1] == 1u);
        CHECK(order[2] == 2u);
        CHECK(order[3] == 3u);
        CHECK(order[4] == 4u);

        backend.destroy_texture(atlas);
    }

    // 3) Headless Vulkan 1.1 instanced QuadInstance / TexInstance execution, 2*N -> 2 draw-call collapse,
    //    and pixel-exact verification against SoftwareBackend (when a Vulkan ICD is available).
#if (defined(_WIN32) || defined(__linux__)) && !defined(__SANITIZE_ADDRESS__)
    {
        VulkanBackend vk;
        if (vk.initialize_headless(160, 200)) {
            SoftwareBackend sw;
            sw.resize(160, 200);

            const uint8_t white_px[16] = {
                255, 255, 255, 255,  255, 255, 255, 255,
                255, 255, 255, 255,  255, 255, 255, 255
            };
            TextureHandle vk_atlas = vk.create_rgba8_texture(2, 2, white_px);
            TextureHandle sw_atlas = sw.create_rgba8_texture(2, 2, white_px);
            REQUIRE(vk_atlas.valid());
            REQUIRE(sw_atlas.valid());

            auto build_list_scene = [](TextureHandle atlas_tex) {
                Scene sc;
                sc.clear({0, 0, 160, 200});
                for (int r = 0; r < 8; ++r) {
                    const float y = 8.0f + static_cast<float>(r) * 20.0f;
                    QuadPrimitive bg{};
                    bg.bounds = {8.0f, y, 144.0f, 18.0f};
                    bg.background = (r & 1) ? rgb(0x334155) : rgb(0x1E293B);
                    bg.background_end = bg.background;
                    bg.snap_to_pixel = true;
                    sc.paint_quad(bg);

                    sc.paint_texture({16.0f, y + 4.0f, 40.0f, 10.0f}, atlas_tex, {0, 0, 1, 1}, true, rgb(0xF8FAFC));
                    sc.paint_texture({64.0f, y + 4.0f, 32.0f, 10.0f}, atlas_tex, {0, 0, 1, 1}, true, rgb(0x38BDF8));
                }
                return sc;
            };

            Scene vk_list = build_list_scene(vk_atlas);
            Scene sw_list = build_list_scene(sw_atlas);

            // Render multiple frames to exercise persistent Vulkan scratch buffer reuse with 0 regressions
            vk.render(vk_list, rgb(0x0F172A), 1.0f);
            CHECK(vk.present(false).ok());
            vk.render(vk_list, rgb(0x0F172A), 1.0f);
            CHECK(vk.present(false).ok());

            // 8 alternating rows (8 Quads + 16 TextureQuads = 24 primitives) collapse into 2 instanced draws!
            CHECK(vk.last_draw_call_count() == 2u);

            sw.invalidate_all();
            sw.render(sw_list, rgb(0x0F172A), 1.0f);

            std::vector<uint8_t> vk_rgba;
            REQUIRE(vk.readback_rgba8(vk_rgba));
            REQUIRE(vk_rgba.size() == 160u * 200u * 4u);

            auto check_vk_matches_sw = [&](int x, int y, int tol = 3) {
                const size_t off = (static_cast<size_t>(y) * 160u + static_cast<size_t>(x)) * 4u;
                const uint32_t sw_px = sw.pixel_bgra(x, y);
                const int sw_r = static_cast<int>((sw_px >> 16) & 0xFFu);
                const int sw_g = static_cast<int>((sw_px >> 8) & 0xFFu);
                const int sw_b = static_cast<int>(sw_px & 0xFFu);
                CHECK(std::abs(static_cast<int>(vk_rgba[off + 0]) - sw_r) <= tol);
                CHECK(std::abs(static_cast<int>(vk_rgba[off + 1]) - sw_g) <= tol);
                CHECK(std::abs(static_cast<int>(vk_rgba[off + 2]) - sw_b) <= tol);
            };

            for (int r = 0; r < 8; ++r) {
                const int y_mid = 8 + r * 20 + 9;
                check_vk_matches_sw(120, y_mid); // Row background Quad
                check_vk_matches_sw(24, y_mid);  // First glyph TextureQuad
                check_vk_matches_sw(72, y_mid);  // Second glyph TextureQuad
            }

            // Now verify overlapping Z-order stack (Quad -> TextureQuad -> overlapping Quad -> top TextureQuad)
            auto build_overlap_scene = [](TextureHandle atlas_tex) {
                Scene sc;
                sc.clear({0, 0, 160, 200});
                QuadPrimitive q0{};
                q0.bounds = {16, 16, 128, 80};
                q0.background = rgb(0x1D4ED8);
                q0.background_end = q0.background;
                sc.paint_quad(q0);

                sc.paint_texture({28, 28, 100, 56}, atlas_tex, {0, 0, 1, 1}, true, rgb(0xFACC15));

                QuadPrimitive badge{};
                badge.bounds = {48, 40, 64, 36};
                badge.background = rgb(0xDC2626);
                badge.background_end = badge.background;
                sc.paint_quad(badge);

                sc.paint_texture({64, 48, 32, 20}, atlas_tex, {0, 0, 1, 1}, true, rgb(0x22C55E));
                return sc;
            };

            Scene vk_ov = build_overlap_scene(vk_atlas);
            Scene sw_ov = build_overlap_scene(sw_atlas);
            vk.render(vk_ov, rgb(0x0F172A), 1.0f);
            CHECK(vk.present(false).ok());
            CHECK(vk.last_draw_call_count() == 4u);

            sw.invalidate_all();
            sw.render(sw_ov, rgb(0x0F172A), 1.0f);
            REQUIRE(vk.readback_rgba8(vk_rgba));

            check_vk_matches_sw(20, 20); // Blue base Quad
            check_vk_matches_sw(34, 34); // Yellow TextureQuad over base Quad
            check_vk_matches_sw(54, 54); // Red badge Quad over yellow TextureQuad
            check_vk_matches_sw(72, 56); // Green top TextureQuad over red badge Quad

            // Verify instanced 4-corner rotated paint_texture_quad diamond on headless Vulkan 1.1
            Scene vk_rot;
            vk_rot.clear({0, 0, 160, 200});
            const Vec2 diamond[4] = {{80.0f, 120.0f}, {110.0f, 150.0f}, {80.0f, 180.0f}, {50.0f, 150.0f}};
            vk_rot.paint_texture_quad(diamond, vk_atlas, {0, 0, 1, 1}, true, rgb(0xE879F9));
            vk.render(vk_rot, rgb(0x0F172A), 1.0f);
            CHECK(vk.present(false).ok());
            CHECK(vk.last_draw_call_count() == 1u);
            REQUIRE(vk.readback_rgba8(vk_rgba));
            const size_t center_off = (150u * 160u + 80u) * 4u;
            const size_t corner_off = (122u * 160u + 52u) * 4u;
            CHECK(vk_rgba[center_off + 0] > 220); // Diamond interior tinted #E879F9
            CHECK(vk_rgba[center_off + 2] > 230);
            CHECK(vk_rgba[corner_off + 0] < 30);  // Outside rotated diamond stays background #0F172A

            vk.destroy_texture(vk_atlas);
            sw.destroy_texture(sw_atlas);
        }
    }
#endif
}
