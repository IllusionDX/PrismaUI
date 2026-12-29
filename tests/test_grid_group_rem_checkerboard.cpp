#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::literals;
using namespace prismaui::test_support;

namespace {

struct RenderedTree {
    LayoutTree layout;
    HitboxRegistry hitboxes;
    Scene scene;
};

void run_ui_frame(Element& root, HeadlessWindow& win, SoftwareBackend& backend,
                  Size viewport, Vec2 mouse_pos, RenderedTree& out,
                  TransitionStore* transitions = nullptr,
                  GlyphCache* glyphs = nullptr,
                  float dt = 0.016f) {
    out.layout.clear();
    out.layout.set_root_font_size(win.root_font_size());
    LayoutContext lcx{out.layout, glyphs, win.dpi_scale(), win.image_cache(), win.root_font_size()};
    LayoutNodeId root_id = root.request_layout(kInvalidLayoutNode, lcx);
    out.layout.compute(root_id, viewport);

    out.hitboxes.clear();
    DeferredOverlayQueue dq;
    const Rect vp_rect{0.0f, 0.0f, viewport.width, viewport.height};
    PrepaintContext pcx{
        out.layout, out.hitboxes, mouse_pos, win.captured_hitbox(), win.focused_id(),
        false, vp_rect, {}, glyphs, win.dpi_scale(), 0, {}, &dq, vp_rect
    };
    root.prepaint(out.layout.bounds(root_id), win, pcx);
    pcx.flush_deferred(win);
    out.hitboxes.resolve_hover(mouse_pos, win.captured_hitbox());

    if (transitions) transitions->begin_frame();
    out.scene.clear(vp_rect);
    PaintContext paint_cx{
        out.layout, backend.gpu(), win.dpi_scale(), mouse_pos, dt,
        transitions, glyphs, {}, &out.hitboxes, &dq, 0, nullptr, win.image_cache()
    };
    root.paint(out.layout.bounds(root_id), out.scene, paint_cx);
    paint_cx.flush_deferred(out.scene);
    if (transitions) transitions->end_frame();

    backend.resize(static_cast<int>(viewport.width), static_cast<int>(viewport.height));
    backend.render(out.scene, rgb(0x000000), win.dpi_scale());
}

class RemRetainedCard final : public RetainedView {
public:
    Rect recorded_box{};

    ElementPtr render(Window&) override {
        return div()
            .w(10_rem)
            .h(3_rem)
            .p_rem(0.5f)
            .on_layout([this](Rect b, float) { recorded_box = b; })
            .into_any();
    }
};

class GroupAwareRetainedBadge final : public RetainedView {
public:
    ElementPtr render(Window&) override {
        return div()
            .size(20.0f, 20.0f)
            .bg(rgb(0x222222))
            .group_hover_bg("card", rgb(0x10B981))
            .into_any();
    }
};

} // namespace

TEST_CASE("2D CSS Grid track sizing, fr freeze loop, MinMax and explicit/span placement", "[layout][grid]") {
    SoftwareBackend backend(nullptr);
    HeadlessWindow win(backend.gpu());

    SECTION("Mixed px, rem, fr tracks, spans, cell alignment and out-of-flow absolute children") {
        Rect header_r{}, sidebar_r{}, canvas_r{}, footer_r{}, centered_chip_r{}, abs_badge_r{};

        // Viewport 400x300, padding 10 -> inner 380x280
        // Columns: 80px, 5rem (80px at 16px root), 1fr, 1fr with col_gap = 10 -> 3 gaps = 30
        // Remaining for 2fr = 380 - 80 - 80 - 30 = 190 -> 95px each!
        // Col X offsets (plus padding 10):
        //   col 0: x = 10, w = 80
        //   col 1: x = 100, w = 80
        //   col 2: x = 190, w = 95
        //   col 3: x = 295, w = 95
        // Rows: 40px, 1fr, 30px with row_gap = 10 -> 2 gaps = 20 -> middle row = 280 - 70 - 20 = 190px
        auto ui = div()
            .size(400.0f, 300.0f)
            .p(10.0f)
            .col_gap(10.0f)
            .row_gap(10.0f)
            .grid_cols({GridTrackSize::px(80.0f), GridTrackSize::rem(5.0f), 1_fr, 1_fr})
            .grid_rows({GridTrackSize::px(40.0f), 1_fr, GridTrackSize::px(30.0f)})
            .children(
                div().grid_area(0, 0, 1, 4)
                    .on_layout([&](Rect b, float) { header_r = b; }),
                div().grid_area(1, 0, 1, 1)
                    .on_layout([&](Rect b, float) { sidebar_r = b; }),
                div().grid_area(1, 1, 1, 2)
                    .on_layout([&](Rect b, float) { canvas_r = b; }),
                div().grid_area(1, 3, 1, 1)
                    .w(45.0f).h(30.0f)
                    .justify_self_center()
                    .self_end()
                    .on_layout([&](Rect b, float) { centered_chip_r = b; }),
                div().grid_area(2, 0, 1, 4)
                    .on_layout([&](Rect b, float) { footer_r = b; }),
                div().absolute().right(12.0f).top(8.0f).size(24.0f, 16.0f)
                    .on_layout([&](Rect b, float) { abs_badge_r = b; })
            );

        RenderedTree rt;
        run_ui_frame(ui, win, backend, {400.0f, 300.0f}, {-10.0f, -10.0f}, rt);

        CHECK_NEAR(header_r.x, 10.0f, 0.01f);
        CHECK_NEAR(header_r.y, 10.0f, 0.01f);
        CHECK_NEAR(header_r.w, 380.0f, 0.01f);
        CHECK_NEAR(header_r.h, 40.0f, 0.01f);

        CHECK_NEAR(sidebar_r.x, 10.0f, 0.01f);
        CHECK_NEAR(sidebar_r.y, 60.0f, 0.01f);
        CHECK_NEAR(sidebar_r.w, 80.0f, 0.01f);
        CHECK_NEAR(sidebar_r.h, 190.0f, 0.01f);

        // Spans col 1 (80px) + col_gap (10px) + col 2 (95px) = 185px
        CHECK_NEAR(canvas_r.x, 100.0f, 0.01f);
        CHECK_NEAR(canvas_r.y, 60.0f, 0.01f);
        CHECK_NEAR(canvas_r.w, 185.0f, 0.01f);
        CHECK_NEAR(canvas_r.h, 190.0f, 0.01f);

        // Cell (row 1, col 3) is {x=295, y=60, w=95, h=190}; chip is 45x30 centered horizontally & bottom-aligned
        CHECK_NEAR(centered_chip_r.x, 295.0f + (95.0f - 45.0f) * 0.5f, 0.01f);
        CHECK_NEAR(centered_chip_r.y, 60.0f + (190.0f - 30.0f), 0.01f);
        CHECK_NEAR(centered_chip_r.w, 45.0f, 0.01f);
        CHECK_NEAR(centered_chip_r.h, 30.0f, 0.01f);

        CHECK_NEAR(footer_r.x, 10.0f, 0.01f);
        CHECK_NEAR(footer_r.y, 260.0f, 0.01f);
        CHECK_NEAR(footer_r.w, 380.0f, 0.01f);
        CHECK_NEAR(footer_r.h, 30.0f, 0.01f);

        CHECK_NEAR(abs_badge_r.x, 400.0f - 12.0f - 24.0f, 0.01f);
        CHECK_NEAR(abs_badge_r.y, 8.0f, 0.01f);
    }

    SECTION("MinMax(160px, 1fr) + 1fr iterative freeze resolution") {
        Rect c0{}, c1{};
        // Available inner width = 240px across minmax(160px, 1fr) and 1fr:
        // Hypothetical 1fr unit = 120px < 160px minimum -> col 0 freezes at 160px, col 1 receives 80px.
        auto ui = div()
            .size(240.0f, 60.0f)
            .grid_cols({
                GridTrackSize::minmax(GridTrackBase::px(160.0f), GridTrackBase::fr(1.0f)),
                1_fr
            })
            .children(
                div().on_layout([&](Rect b, float) { c0 = b; }),
                div().on_layout([&](Rect b, float) { c1 = b; })
            );

        RenderedTree rt;
        run_ui_frame(ui, win, backend, {240.0f, 60.0f}, {}, rt);

        CHECK_NEAR(c0.w, 160.0f, 0.01f);
        CHECK_NEAR(c1.x, 160.0f, 0.01f);
        CHECK_NEAR(c1.w, 80.0f, 0.01f);
    }
}

TEST_CASE("2D CSS Grid sparse vs dense auto-placement in Row and Column flows", "[layout][grid]") {
    SoftwareBackend backend(nullptr);
    HeadlessWindow win(backend.gpu());

    SECTION("Row sparse vs RowDense hole backfilling") {
        // 2-column grid (100px each):
        // Item A: 1x1 -> (row 0, col 0)
        // Item B: col_span(2) -> doesn't fit at (row 0, col 1), wraps to (row 1, col 0..1), leaving (row 0, col 1) empty!
        // Item C: 1x1 -> in sparse Row flow lands at (row 2, col 0); in RowDense backfills (row 0, col 1)!
        Rect a_sparse{}, b_sparse{}, c_sparse{};
        auto sparse_ui = div()
            .w(200.0f)
            .content_start()
            .grid_cols(2)
            .grid_auto_rows(GridTrackSize::px(30.0f))
            .grid_flow_row()
            .children(
                div().on_layout([&](Rect b, float) { a_sparse = b; }),
                div().col_span(2).on_layout([&](Rect b, float) { b_sparse = b; }),
                div().on_layout([&](Rect b, float) { c_sparse = b; })
            );

        RenderedTree rt_sparse;
        run_ui_frame(sparse_ui, win, backend, {200.0f, 200.0f}, {}, rt_sparse);

        CHECK_NEAR(a_sparse.x, 0.0f, 0.01f);
        CHECK_NEAR(a_sparse.y, 0.0f, 0.01f);
        CHECK_NEAR(b_sparse.x, 0.0f, 0.01f);
        CHECK_NEAR(b_sparse.y, 30.0f, 0.01f);
        CHECK_NEAR(b_sparse.w, 200.0f, 0.01f);
        CHECK_NEAR(c_sparse.x, 0.0f, 0.01f);
        CHECK_NEAR(c_sparse.y, 60.0f, 0.01f);

        Rect a_dense{}, b_dense{}, c_dense{};
        auto dense_ui = div()
            .w(200.0f)
            .content_start()
            .grid_cols(2)
            .grid_auto_rows(GridTrackSize::px(30.0f))
            .grid_flow_row_dense()
            .children(
                div().on_layout([&](Rect b, float) { a_dense = b; }),
                div().col_span(2).on_layout([&](Rect b, float) { b_dense = b; }),
                div().on_layout([&](Rect b, float) { c_dense = b; })
            );

        RenderedTree rt_dense;
        run_ui_frame(dense_ui, win, backend, {200.0f, 200.0f}, {}, rt_dense);

        CHECK_NEAR(c_dense.x, 100.0f, 0.01f);
        CHECK_NEAR(c_dense.y, 0.0f, 0.01f);
        CHECK_NEAR(c_dense.w, 100.0f, 0.01f);
    }

    SECTION("ColumnDense auto-placement and intrinsic container measurement") {
        Rect i0{}, i1{}, i2{}, grid_box{};
        auto col_ui = div()
            .items_start()
            .child(
                div()
                    .grid_rows({GridTrackSize::px(40.0f), GridTrackSize::px(40.0f)})
                    .grid_auto_cols(GridTrackSize::px(70.0f))
                    .grid_flow_col_dense()
                    .gap(5.0f)
                    .on_layout([&](Rect b, float) { grid_box = b; })
                    .children(
                        div().on_layout([&](Rect b, float) { i0 = b; }),            // (row 0, col 0)
                        div().row_span(2).on_layout([&](Rect b, float) { i1 = b; }), // (row 0..1, col 1)
                        div().on_layout([&](Rect b, float) { i2 = b; })             // backfills (row 1, col 0)!
                    )
            );

        RenderedTree rt;
        run_ui_frame(col_ui, win, backend, {400.0f, 300.0f}, {}, rt);

        CHECK_NEAR(grid_box.w, 145.0f, 0.01f); // 70 + 5 + 70
        CHECK_NEAR(grid_box.h, 85.0f, 0.01f);  // 40 + 5 + 40
        CHECK_NEAR(i0.x, 0.0f, 0.01f);
        CHECK_NEAR(i0.y, 0.0f, 0.01f);
        CHECK_NEAR(i1.x, 75.0f, 0.01f);
        CHECK_NEAR(i1.y, 0.0f, 0.01f);
        CHECK_NEAR(i1.h, 85.0f, 0.01f);
        CHECK_NEAR(i2.x, 0.0f, 0.01f);
        CHECK_NEAR(i2.y, 45.0f, 0.01f);
    }
}

TEST_CASE("rem units scale layout dimensions, grid tracks, spacing, text and RetainedView dynamically", "[layout][rem]") {
    SoftwareBackend backend(nullptr);
    HeadlessWindow win(backend.gpu());
    MockFontRasterizer font_rast;
    GlyphCache glyph_cache(font_rast, backend.gpu(), 256);

    auto retained_card = win.create_view<RemRetainedCard>();
    RemRetainedCard* card_ptr = win.get_view(retained_card);
    REQUIRE(card_ptr != nullptr);

    auto build_scene = [&](Rect& box_out, Rect& label_out) {
        auto label = text("Gain").size_rem(1.25f);
        auto root = div()
            .p_rem(1.0f)
            .gap_rem(0.5f)
            .children(
                div()
                    .w(12_rem)
                    .h_rem(2.5f)
                    .on_layout([&](Rect b, float) { box_out = b; }),
                div()
                    .items_start()
                    .on_layout([&](Rect b, float) { label_out = b; })
                    .child(std::move(label)),
                win.retained_view(retained_card)
            );
        RenderedTree rt;
        run_ui_frame(root, win, backend, {600.0f, 400.0f}, {}, rt, nullptr, &glyph_cache);
    };

    // Default root_font_size == 16.0f
    Rect box16{}, label16{};
    build_scene(box16, label16);
    CHECK_NEAR(win.root_font_size(), 16.0f, 0.001f);
    CHECK_NEAR(box16.x, 16.0f, 0.01f);        // p_rem(1.0) = 16
    CHECK_NEAR(box16.y, 16.0f, 0.01f);
    CHECK_NEAR(box16.w, 192.0f, 0.01f);       // 12 * 16 = 192
    CHECK_NEAR(box16.h, 40.0f, 0.01f);        // 2.5 * 16 = 40
    CHECK_NEAR(label16.y, 16.0f + 40.0f + 8.0f, 0.01f); // gap_rem(0.5) = 8
    CHECK_NEAR(card_ptr->recorded_box.w, 160.0f, 0.01f); // 10 * 16 = 160
    CHECK_NEAR(card_ptr->recorded_box.h, 48.0f, 0.01f);  // 3 * 16 = 48

    // Scale root_font_size to 20.0f (1.25x UI scale)
    win.set_root_font_size(20.0f);
    Rect box20{}, label20{};
    build_scene(box20, label20);
    CHECK_NEAR(box20.x, 20.0f, 0.01f);        // p_rem(1.0) = 20
    CHECK_NEAR(box20.y, 20.0f, 0.01f);
    CHECK_NEAR(box20.w, 240.0f, 0.01f);       // 12 * 20 = 240
    CHECK_NEAR(box20.h, 50.0f, 0.01f);        // 2.5 * 20 = 50
    CHECK_NEAR(label20.y, 20.0f + 50.0f + 10.0f, 0.01f); // gap_rem(0.5) = 10
    CHECK(label20.h > label16.h);
    CHECK_NEAR(card_ptr->recorded_box.w, 200.0f, 0.01f); // 10 * 20 = 200
    CHECK_NEAR(card_ptr->recorded_box.h, 60.0f, 0.01f);  // 3 * 20 = 60
}

TEST_CASE("Named group_hover instance scoping, nested groups, child button propagation and modal occlusion", "[ui][group_hover]") {
    SoftwareBackend backend(nullptr);
    HeadlessWindow win(backend.gpu());
    auto retained_badge = win.create_view<GroupAwareRetainedBadge>();

    auto build_rows = [&](bool show_blocking_modal) {
        auto make_row = [&](int idx, bool with_retained) {
            Div row = div()
                .id("row_" + std::to_string(idx))
                .group("row")
                .flex_row()
                .size(160.0f, 40.0f)
                .bg(rgb(0x18181B))
                .children(
                    // Status pill that lights up whenever ANY part of its enclosing row is hovered
                    div()
                        .size(30.0f, 40.0f)
                        .bg(rgb(0x333333))
                        .group_hover_bg("row", rgb(0x3B82F6)),
                    // Nested group ("action") with its own interactive click handler!
                    div()
                        .group("action")
                        .size(50.0f, 40.0f)
                        .bg(rgb(0x27272A))
                        .on_click([](ClickEvent&, Window&) {})
                        .child(
                            div()
                                .size(20.0f, 20.0f)
                                .bg(rgb(0x444444))
                                .group_hover_bg("row", rgb(0xF59E0B))
                                .group_hover_bg("action", rgb(0xEF4444))
                        )
                );
            if (with_retained) {
                row.group("card"); // Wait: test card group on outer wrapper below
            }
            return row;
        };

        Div root = div()
            .size(200.0f, 180.0f)
            .children(
                make_row(0, false), // y: 0..40
                div()               // y: 40..80 (outer group "card" wrapping Row 1 + RetainedView)
                    .group("card")
                    .flex_row()
                    .children(
                        make_row(1, false),
                        win.retained_view(retained_badge)
                    ),
                make_row(2, false)  // y: 80..120
            );

        if (show_blocking_modal) {
            root.child(
                div()
                    .inset_0()
                    .block_mouse(true)
                    .bg(Color::transparent())
            );
        }
        return root;
    };

    // 1. Hover directly over the clickable `action` child button inside Row 1 (`x = 45, y = 50`):
    //    - Row 1's status pill (`x = 10, y = 50`) must turn blue (`0x3B82F6`) even though the mouse is over the child button!
    //    - Row 0 (`y = 15`) and Row 2 (`y = 95`) status pills must stay `0x333333` (instance-scoped!).
    //    - Inner action indicator (`x = 35, y = 45`) gets both `row` and `action` hovered, resolving to `0xEF4444`!
    //    - RetainedView badge inside outer `"card"` group (`x = 170, y = 50`) turns green (`0x10B981`)!
    {
        auto ui = build_rows(false);
        RenderedTree rt;
        run_ui_frame(ui, win, backend, {200.0f, 180.0f}, {45.0f, 50.0f}, rt);

        CHECK(backend.pixel_bgra(10, 15) == 0xFF333333u); // Row 0 unhovered
        CHECK(backend.pixel_bgra(10, 50) == 0xFF3B82F6u); // Row 1 pill hovered via group("row")!
        CHECK(backend.pixel_bgra(10, 95) == 0xFF333333u); // Row 2 unhovered
        CHECK(backend.pixel_bgra(35, 45) == 0xFFEF4444u); // Nested group("action") active!
        CHECK(backend.pixel_bgra(170, 50) == 0xFF10B981u); // RetainedView repainted for group("card")!
    }

    // 2. Move pointer onto Row 1's non-action region (`x = 10, y = 50`):
    //    - `"row"` and `"card"` stay hovered, while nested `"action"` becomes unhovered -> inner indicator falls back to `"row"` color `0xF59E0B`!
    {
        auto ui = build_rows(false);
        RenderedTree rt;
        run_ui_frame(ui, win, backend, {200.0f, 180.0f}, {10.0f, 50.0f}, rt);

        CHECK(backend.pixel_bgra(10, 50) == 0xFF3B82F6u);
        CHECK(backend.pixel_bgra(35, 45) == 0xFFF59E0Bu);
        CHECK(backend.pixel_bgra(170, 50) == 0xFF10B981u);
    }

    // 3. Open a `BlockMouse` modal backdrop over the viewport at the exact same pointer position (`x = 45, y = 50`):
    //    - Row 1 and `"card"` (including the cached RetainedView!) must become occluded and revert to unhovered colors!
    {
        auto ui = build_rows(true);
        RenderedTree rt;
        run_ui_frame(ui, win, backend, {200.0f, 180.0f}, {45.0f, 50.0f}, rt);

        CHECK(backend.pixel_bgra(10, 50) == 0xFF333333u);
        CHECK(backend.pixel_bgra(35, 45) == 0xFF444444u);
        CHECK(backend.pixel_bgra(170, 50) == 0xFF222222u);
    }
}

TEST_CASE("Procedural checkerboard background across Software SIMD ISAs, ImageElement and headless Vulkan 1.1", "[gfx][checkerboard]") {
    const Color col_a = rgb(0xE0E0E0);
    const Color col_b = rgb(0x404040);

    auto render_with_isa = [&](SoftwareSimdIsa isa, std::vector<uint32_t>& out_fb) {
        SoftwareBackend soft(nullptr);
        soft.set_simd_isa(isa);
        soft.resize(97, 73); // Intentionally odd dimensions to exercise vector loops + scalar tails

        Scene scene;
        scene.clear({0.0f, 0.0f, 97.0f, 73.0f});
        // 1. Unrounded checkerboard with negative phase offset
        scene.paint_checkerboard({4.0f, 4.0f, 41.0f, 31.0f}, 8.0f, col_a, col_b, {}, {-3.0f, 5.0f});
        // 2. Rounded + bordered + translucent checkerboard exercising `sdf_quad_span`
        QuadPrimitive rq{};
        rq.bounds = {50.0f, 6.0f, 43.0f, 59.0f};
        rq.background = rgb(0x3B82F6).mul_alpha(0.75f);
        rq.background_end = rgb(0x1E293B).mul_alpha(0.75f);
        rq.gradient = GradientDirection::Checkerboard;
        rq.pattern_size = 7.0f;
        rq.pattern_offset = {2.0f, -4.0f};
        rq.corner_radii = {10.0f, 6.0f, 12.0f, 8.0f};
        rq.border_width = 2.0f;
        rq.border_color = rgb(0xF8FAFC);
        rq.snap_to_pixel = true;
        scene.paint_quad(rq);

        soft.render(scene, rgb(0x111111), 1.0f);
        out_fb.resize(97 * 73); for (int y = 0; y < 73; ++y) for (int x = 0; x < 97; ++x) out_fb[static_cast<size_t>(y) * 97u + static_cast<size_t>(x)] = soft.pixel_bgra(x, y);
    };

    std::vector<uint32_t> scalar_fb;
    render_with_isa(SoftwareSimdIsa::Scalar, scalar_fb);
    REQUIRE(scalar_fb.size() == 97u * 73u);

    // Verify exact cell parity on a standard 8px aligned checkerboard via Div::checkerboard
    {
        SoftwareBackend soft(nullptr);
        HeadlessWindow win(soft.gpu());
        auto ui = div()
            .size(64.0f, 64.0f)
            .checkerboard(8.0f, col_a, col_b);
        RenderedTree rt;
        run_ui_frame(ui, win, soft, {64.0f, 64.0f}, {}, rt);

        CHECK(soft.pixel_bgra(2, 2) == 0xFFE0E0E0u);   // cell (0, 0) -> even -> col_a
        CHECK(soft.pixel_bgra(10, 2) == 0xFF404040u);  // cell (1, 0) -> odd  -> col_b
        CHECK(soft.pixel_bgra(2, 10) == 0xFF404040u);  // cell (0, 1) -> odd  -> col_b
        CHECK(soft.pixel_bgra(10, 10) == 0xFFE0E0E0u); // cell (1, 1) -> even -> col_a
    }

    // Verify bit-exact equivalence between Scalar and AVX2 / ARM NEON
    if (is_software_simd_supported(SoftwareSimdIsa::Avx2)) {
        std::vector<uint32_t> avx2_fb;
        render_with_isa(SoftwareSimdIsa::Avx2, avx2_fb);
        CHECK(avx2_fb == scalar_fb);
    }
    if (is_software_simd_supported(SoftwareSimdIsa::Neon)) {
        std::vector<uint32_t> neon_fb;
        render_with_isa(SoftwareSimdIsa::Neon, neon_fb);
        CHECK(neon_fb == scalar_fb);
    }

    // Verify ImageElement `.checkerboard(...)` behind a half-transparent / half-opaque RGBA8 image
    {
        SoftwareBackend soft(nullptr);
        HeadlessWindow win(soft.gpu());
        std::vector<uint8_t> rgba(16 * 16 * 4, 0u);
        for (int y = 0; y < 16; ++y) {
            for (int x = 8; x < 16; ++x) {
                const size_t idx = (static_cast<size_t>(y) * 16u + static_cast<size_t>(x)) * 4u;
                rgba[idx + 0] = 0xFF;
                rgba[idx + 1] = 0x00;
                rgba[idx + 2] = 0x00;
                rgba[idx + 3] = 0xFF;
            }
        }
        auto ui = img_rgba8("half_alpha_sprite", 16, 16, rgba)
            .size(32.0f, 32.0f)
            .nearest()
            .checkerboard(8.0f, col_a, col_b);
        RenderedTree rt;
        run_ui_frame(ui, win, soft, {32.0f, 32.0f}, {}, rt);

        // Left half is transparent -> exposes underlying 8px checkerboard cells!
        CHECK(soft.pixel_bgra(2, 2) == 0xFFE0E0E0u);
        CHECK(soft.pixel_bgra(10, 2) == 0xFF404040u);
        // Right half is opaque red -> covers checkerboard!
        CHECK(soft.pixel_bgra(24, 10) == 0xFFFF0000u);
    }

#if defined(__has_feature)
#if __has_feature(address_sanitizer) && !defined(PRISMAUI_TEST_ASAN_ACTIVE)
#define PRISMAUI_TEST_ASAN_ACTIVE 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) && !defined(PRISMAUI_TEST_ASAN_ACTIVE)
#define PRISMAUI_TEST_ASAN_ACTIVE 1
#endif
#if (defined(_WIN32) || defined(__linux__)) && !defined(PRISMAUI_TEST_ASAN_ACTIVE)
    // Verify compiled Vulkan 1.1 SPIR-V `kVkQuadFS` checkerboard shader when a Vulkan ICD is present
    {
        VulkanBackend vk;
        if (vk.initialize_headless(64, 64)) {
            Scene scene;
            scene.clear({0.0f, 0.0f, 64.0f, 64.0f});
            scene.paint_checkerboard({0.0f, 0.0f, 64.0f, 64.0f}, 8.0f, col_a, col_b);
            vk.render(scene, rgb(0x000000), 1.0f);

            std::vector<uint8_t> rgba;
            REQUIRE(vk.readback_rgba8(rgba));
            REQUIRE(rgba.size() == 64u * 64u * 4u);

            auto sample_r = [&](int x, int y) -> uint8_t {
                return rgba[(static_cast<size_t>(y) * 64u + static_cast<size_t>(x)) * 4u];
            };
            CHECK(std::abs(static_cast<int>(sample_r(2, 2)) - 0xE0) <= 2);
            CHECK(std::abs(static_cast<int>(sample_r(10, 2)) - 0x40) <= 2);
            CHECK(std::abs(static_cast<int>(sample_r(2, 10)) - 0x40) <= 2);
            CHECK(std::abs(static_cast<int>(sample_r(10, 10)) - 0xE0) <= 2);
        }
    }
#endif
}

TEST_CASE("LayoutTree side-pooled grid templates, depth-isolated scratch reuse and measurement memoization",
          "[layout][grid][memo][memory]") {
    STATIC_REQUIRE(std::is_trivially_destructible_v<FlexStyle>);
    STATIC_REQUIRE(std::is_trivially_copyable_v<FlexStyle>);
    CHECK(sizeof(FlexStyle) <= 224);
    CHECK(sizeof(Div) <= 448);

    SECTION("Side-pooled grid_spec_id lifecycle, invalid ID sanitization, copy/move and cross-frame track reuse") {
        LayoutTree tree;
        CHECK(tree.grid_spec_count() == 0u);
        CHECK(tree.add_grid_spec({}, {}) == -1);
        CHECK(tree.grid_spec_count() == 0u);

        // Forged out-of-range grid_spec_id on FlexStyle must be sanitized to -1 safely
        FlexStyle forged{};
        forged.display = DisplayMode::Grid;
        forged.width = Length::px(200.0f);
        forged.height = Length::px(60.0f);
        forged.grid_spec_id = 777;
        LayoutNodeId forged_root = tree.add_node(forged);
        CHECK(tree.style(forged_root).grid_spec_id == -1);
        CHECK(tree.grid_template_columns(forged_root).empty());
        CHECK(tree.grid_template_rows(forged_root).empty());

        FlexStyle forged_child{};
        forged_child.width = Length::px(75.0f);
        forged_child.height = Length::px(25.0f);
        LayoutNodeId fc = tree.add_node(forged_child, forged_root);
        tree.compute(forged_root, {200.0f, 60.0f});
        CHECK_NEAR(tree.bounds(fc).w, 75.0f, 0.01f);
        CHECK_NEAR(tree.bounds(fc).h, 25.0f, 0.01f);

        // Frame 1: 4 explicit columns (50px each)
        tree.clear();
        CHECK(tree.grid_spec_count() == 0u);
        const GridTrackSize cols4[] = {
            GridTrackSize::px(50.0f), GridTrackSize::px(50.0f),
            GridTrackSize::px(50.0f), GridTrackSize::px(50.0f)
        };
        const GridTrackSize rows1[] = {GridTrackSize::px(40.0f)};
        FlexStyle g4{};
        g4.display = DisplayMode::Grid;
        g4.width = Length::px(200.0f);
        g4.height = Length::px(40.0f);
        LayoutNodeId r4 = tree.add_node(g4, kInvalidLayoutNode, cols4, rows1);
        REQUIRE(tree.grid_spec_count() == 1u);
        CHECK(tree.grid_template_columns(r4).size() == 4u);
        CHECK(tree.grid_template_rows(r4).size() == 1u);

        LayoutNodeId items4[4]{};
        for (int i = 0; i < 4; ++i) {
            items4[i] = tree.add_node(FlexStyle{}, r4);
        }
        tree.compute(r4, {200.0f, 40.0f});
        CHECK_NEAR(tree.bounds(items4[3]).x, 150.0f, 0.01f);
        CHECK_NEAR(tree.bounds(items4[3]).w, 50.0f, 0.01f);

        // Copy and move semantics preserve side-pooled grid specs and computed bounds
        LayoutTree copied = tree;
        CHECK(copied.grid_spec_count() == 1u);
        CHECK(copied.grid_template_columns(r4).size() == 4u);
        copied.compute(r4, {200.0f, 40.0f});
        CHECK_NEAR(copied.bounds(items4[2]).x, 100.0f, 0.01f);

        LayoutTree moved = std::move(copied);
        CHECK(moved.grid_spec_count() == 1u);
        CHECK_NEAR(moved.bounds(items4[3]).x, 150.0f, 0.01f);

        // Frame 2 on the same LayoutTree: reuse pooled slot 0 with 2 columns (1fr, 3fr) and 0 explicit rows
        tree.clear();
        CHECK(tree.grid_spec_count() == 0u);
        const GridTrackSize cols2[] = {1_fr, 3_fr};
        LayoutNodeId r2 = tree.add_node(g4, kInvalidLayoutNode, cols2, {});
        REQUIRE(tree.grid_spec_count() == 1u);
        CHECK(tree.grid_template_columns(r2).size() == 2u);
        CHECK(tree.grid_template_rows(r2).empty());

        LayoutNodeId c0 = tree.add_node(FlexStyle{}, r2);
        LayoutNodeId c1 = tree.add_node(FlexStyle{}, r2);
        tree.compute(r2, {200.0f, 40.0f});
        CHECK_NEAR(tree.bounds(c0).w, 50.0f, 0.01f);
        CHECK_NEAR(tree.bounds(c1).x, 50.0f, 0.01f);
        CHECK_NEAR(tree.bounds(c1).w, 150.0f, 0.01f);
    }

    SECTION("3-level nested Grid + ColumnDense dynamic column growth + FlexWrap scratch isolation") {
        SoftwareBackend backend(nullptr);
        HeadlessWindow win(backend.gpu());

        Rect outer_left_r{}, mid_col_dense_r{}, inner_dense_c2_r{}, wrap_chip3_r{}, outer_right_r{};

        // Level 0 Grid: 100px | 1fr (380px) | 120px inside 620px (col_gap = 10 -> 100 + 10 + 380 + 10 + 120 = 620)
        // Level 1 Grid inside middle cell: ColumnDense with 2 rows of 30px and auto_cols 60px, gap 5px,
        //   containing a 2-row item + 3 single cells (grows columns dynamically during occupancy!)
        //   plus a Level 2 RowDense 2-col Grid (width 180px) and a FlexWrap row.
        auto ui = div()
            .size(620.0f, 300.0f)
            .col_gap(10.0f)
            .grid_cols({GridTrackSize::px(100.0f), 1_fr, GridTrackSize::px(120.0f)})
            .grid_rows({1_fr})
            .children(
                div().on_layout([&](Rect b, float) { outer_left_r = b; }),
                div()
                    .flex_col()
                    .gap(10.0f)
                    .children(
                        // Level 1 Grid (ColumnDense with dynamic column expansion)
                        div()
                            .self_start()
                            .grid_rows({GridTrackSize::px(30.0f), GridTrackSize::px(30.0f)})
                            .grid_auto_cols(GridTrackSize::px(60.0f))
                            .grid_flow_col_dense()
                            .gap(5.0f)
                            .on_layout([&](Rect b, float) { mid_col_dense_r = b; })
                            .children(
                                div(),
                                div().row_span(2),
                                div(),
                                // Level 2 nested Grid inside Level 1 Grid cell!
                                div()
                                    .grid_cols(2)
                                    .grid_auto_rows(GridTrackSize::px(14.0f))
                                    .grid_flow_row_dense()
                                    .gap(2.0f)
                                    .children(
                                        div(),
                                        div().col_span(2),
                                        div().on_layout([&](Rect b, float) { inner_dense_c2_r = b; })
                                    )
                            ),
                        // FlexWrap container inside the middle Grid column (380px wide -> 3x120px + 2x10px = 380px on line 0; 4th wraps!)
                        div()
                            .w_full()
                            .flex_row()
                            .flex_wrap()
                            .col_gap(10.0f)
                            .row_gap(6.0f)
                            .children(
                                div().size(120.0f, 20.0f),
                                div().size(120.0f, 20.0f),
                                div().size(120.0f, 20.0f),
                                div().size(120.0f, 20.0f)
                                    .on_layout([&](Rect b, float) { wrap_chip3_r = b; })
                            )
                    ),
                div().on_layout([&](Rect b, float) { outer_right_r = b; })
            );

        RenderedTree rt;
        // Run multiple frames reusing the same LayoutTree to exercise pooled scratch vectors
        for (int frame = 0; frame < 3; ++frame) {
            run_ui_frame(ui, win, backend, {620.0f, 300.0f}, {}, rt);
        }

        CHECK_NEAR(outer_left_r.x, 0.0f, 0.01f);
        CHECK_NEAR(outer_left_r.w, 100.0f, 0.01f);
        CHECK_NEAR(outer_right_r.x, 500.0f, 0.01f);
        CHECK_NEAR(outer_right_r.w, 120.0f, 0.01f);

        // Level 1 ColumnDense grid: 3 columns of 60px + 2*5px gap = 190px wide, 2 rows of 30px + 5px gap = 65px tall
        CHECK_NEAR(mid_col_dense_r.x, 110.0f, 0.01f);
        CHECK_NEAR(mid_col_dense_r.w, 190.0f, 0.01f);
        CHECK_NEAR(mid_col_dense_r.h, 65.0f, 0.01f);

        // Level 2 RowDense grid sits at col 2 (x = 110 + 60 + 5 + 60 + 5 = 240), row 0 (y = 0), width = 60px:
        // Its 2 columns are (60 - 2) / 2 = 29px each; 3rd child backfills (row 0, col 1) -> x = 240 + 29 + 2 = 271!
        CHECK_NEAR(inner_dense_c2_r.x, 271.0f, 0.01f);
        CHECK_NEAR(inner_dense_c2_r.y, 0.0f, 0.01f);
        CHECK_NEAR(inner_dense_c2_r.w, 29.0f, 0.01f);
        CHECK_NEAR(inner_dense_c2_r.h, 14.0f, 0.01f);

        // 4th 120px chip wraps onto line 1 below the 65px Level-1 grid + 10px flex gap + 20px line-0 + 6px row_gap = 101px
        CHECK_NEAR(wrap_chip3_r.x, 110.0f, 0.01f);
        CHECK_NEAR(wrap_chip3_r.y, 101.0f, 0.01f);
    }

    SECTION("Per-node measurement memoization hits and invalidation on viewport resize, root_font_size and add_node") {
        LayoutTree tree;
        const GridTrackSize cols[] = {GridTrackSize::px(140.0f), 1_fr};

        FlexStyle root_s{};
        root_s.display = DisplayMode::Grid;
        root_s.width = Length::percent(100.0f);
        root_s.height = Length::percent(100.0f);
        root_s.align_content = AlignContent::Start;
        root_s.column_gap = 20.0f;
        root_s.row_gap = 10.0f;
        LayoutNodeId root = tree.add_node(root_s, kInvalidLayoutNode, cols, {});

        // Fixed-width sidebar with 4 rem-sized items
        FlexStyle side_s{};
        side_s.direction = FlexDirection::Column;
        side_s.width = Length::px(140.0f);
        side_s.gap = 4.0f;
        LayoutNodeId sidebar = tree.add_node(side_s, root);
        LayoutNodeId rem_badge = kInvalidLayoutNode;
        for (int i = 0; i < 4; ++i) {
            FlexStyle item_s{};
            item_s.width = Length::rem(5.0f);  // 80px at 16px root, 120px at 24px root
            item_s.height = Length::rem(1.5f); // 24px at 16px root, 36px at 24px root
            LayoutNodeId id = tree.add_node(item_s, sidebar);
            if (i == 0) rem_badge = id;
        }

        // Right column (1fr): top-aligned FlexWrap container with 6 fixed 90x24 chips
        FlexStyle wrap_s{};
        wrap_s.direction = FlexDirection::Row;
        wrap_s.flex_wrap = FlexWrap::Wrap;
        wrap_s.align_self = AlignSelf::Start;
        wrap_s.column_gap = 10.0f;
        wrap_s.row_gap = 8.0f;
        LayoutNodeId wrap = tree.add_node(wrap_s, root);
        std::vector<LayoutNodeId> chips;
        for (int i = 0; i < 6; ++i) {
            FlexStyle cs{};
            cs.width = Length::px(90.0f);
            cs.height = Length::px(24.0f);
            chips.push_back(tree.add_node(cs, wrap));
        }

        // At viewport 500x400: col 0 = 140, gap = 20 -> col 1 = 340px.
        // 3 chips fit per row (90*3 + 10*2 = 290 <= 340; 4th would need 390 > 340) -> 2 rows: 24 + 8 + 24 = 56px!
        tree.compute(root, {500.0f, 400.0f});
        CHECK(tree.measure_cache_hits() > 0u);
        CHECK_NEAR(tree.bounds(rem_badge).w, 80.0f, 0.01f);
        CHECK_NEAR(tree.bounds(rem_badge).h, 24.0f, 0.01f);
        CHECK_NEAR(tree.bounds(wrap).x, 160.0f, 0.01f);
        CHECK_NEAR(tree.bounds(wrap).w, 340.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[3]).x, 160.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[3]).y, 32.0f, 0.01f);

        // Narrow viewport to 360x400 WITHOUT calling clear():
        // Fixed 140px sidebar subtree hits memo directly, while col 1 shrinks to 200px (2 chips/row -> 3 rows = 88px)!
        tree.compute(root, {360.0f, 400.0f});
        CHECK(tree.measure_cache_hits() >= 6u);
        CHECK_NEAR(tree.bounds(wrap).w, 200.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[2]).x, 160.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[2]).y, 32.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[4]).x, 160.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[4]).y, 64.0f, 0.01f);

        // Changing root_font_size to 24px WITHOUT clear() must invalidate memoized rem measurements
        tree.set_root_font_size(24.0f);
        tree.compute(root, {360.0f, 400.0f});
        CHECK_NEAR(tree.bounds(rem_badge).w, 120.0f, 0.01f);
        CHECK_NEAR(tree.bounds(rem_badge).h, 36.0f, 0.01f);

        // Appending a new chip via add_node WITHOUT clear() must invalidate memoized wrap height
        for (int i = 0; i < 2; ++i) {
            FlexStyle cs{};
            cs.width = Length::px(90.0f);
            cs.height = Length::px(24.0f);
            chips.push_back(tree.add_node(cs, wrap));
        }
        tree.compute(root, {360.0f, 400.0f});
        // 8 chips at 2 per row -> 4th row starts at chip[6] (y = 3 * 32 = 96px)
        CHECK_NEAR(tree.bounds(chips[6]).x, 160.0f, 0.01f);
        CHECK_NEAR(tree.bounds(chips[6]).y, 96.0f, 0.01f);
    }
}
