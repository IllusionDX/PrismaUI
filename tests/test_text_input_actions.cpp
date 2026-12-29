#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

namespace {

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

} // namespace

TEST_CASE("GlyphCache DPI-exact rasterization and reuse", "[text][glyph_cache]") {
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
TEST_CASE("DirectWrite rasterizer DPI scaling", "[text][win32][dwrite]") {
    DWriteFontRasterizer dw;
    CHECK(dw.is_valid());
    FontKey font{"Segoe UI", 14.0f, false};
    RasterizedGlyph g1 = dw.rasterize_glyph(font, 'A', 1.0f);
    RasterizedGlyph g2 = dw.rasterize_glyph(font, 'A', 2.0f);
    REQUIRE(g1.metrics.width_px > 0);
    CHECK(g1.metrics.height_px > 0);
    CHECK(g2.metrics.width_px > g1.metrics.width_px);
    CHECK(g2.metrics.height_px > g1.metrics.height_px);
    bool has_ink = false;
    for (uint8_t a : g2.alpha8) {
        if (a > 128) { has_ink = true; break; }
    }
    CHECK(has_ink);
}
#endif
TEST_CASE("ActionRegistry and keybindings dispatch", "[input][actions]") {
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

TEST_CASE("TextLayout hit_test_x and word wrap", "[text][hit_test]") {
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

TEST_CASE("PointerEvent tablet fields and coalesced samples", "[input][tablet]") {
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
    CHECK(static_cast<bool>(hit->callbacks().on_pointer));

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
    hit->callbacks().on_pointer(pe);

    CHECK(pe.handled);
    CHECK(received_type == PointerType::Pen);
    CHECK(received_samples == 3);
    CHECK(std::abs(max_pressure - 0.85f) < 1e-4f);
}


TEST_CASE("Text shaping, memory fonts, LRU glyph eviction, subpixel LCD, color glyphs and IME", "[text][shaping][ime]") {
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
        REQUIRE(comb_tl.clusters[0].byte_start == 0);
        CHECK(comb_tl.clusters[0].byte_end == 3);
        REQUIRE(comb_tl.clusters[1].byte_start == 3);
        CHECK(comb_tl.clusters[1].byte_end == 4);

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
        REQUIRE(g_p0.valid);
        CHECK(g_p2.valid);
        CHECK((std::fabs(g_p0.uv_rect.x - g_p2.uv_rect.x) > 1e-5f ||
              std::fabs(g_p0.uv_rect.y - g_p2.uv_rect.y) > 1e-5f));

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
        REQUIRE(focused_hb != nullptr);
        CHECK(static_cast<bool>(focused_hb->callbacks().on_ime_composition));

        ImeCompositionEvent pre_ev{};
        pre_ev.preedit_text = "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93"; // "にほん"
        pre_ev.selection_start = 6;
        pre_ev.selection_end = 6;
        focused_hb->callbacks().on_ime_composition(pre_ev, win);
        REQUIRE(pre_ev.handled);
        REQUIRE(active_preedit == "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93");
        CHECK(preedit_caret == 6);

        ImeCompositionEvent com_ev{};
        com_ev.committed_text = "\xE6\x97\xA5\xE6\x9C\xAC"; // "日本"
        com_ev.committed = true;
        focused_hb->callbacks().on_ime_composition(com_ev, win);
        REQUIRE(com_ev.handled);
        REQUIRE(active_preedit.empty());
        CHECK(final_commit == "\xE6\x97\xA5\xE6\x9C\xAC");
    }
}

TEST_CASE("Grapheme and ligature TextLayout hit-testing, StyledText, InteractiveText and TextInputHandler", "[text][styled_text][ime]") {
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
            CHECK((hit_b == 0 || hit_b == 3 || hit_b == 4));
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
            if (thb->callbacks().on_mouse_move) thb->callbacks().on_mouse_move(mme);
            REQUIRE(hovered_byte.has_value());
            REQUIRE(*hovered_byte >= 5);
            CHECK(*hovered_byte < 11);

            ClickEvent ce_prefix{{ibounds.x + 2.0f, ibounds.y + 4.0f}, {}, false, 1};
            if (thb->callbacks().on_click) thb->callbacks().on_click(ce_prefix, win);
            CHECK(link_clicks == 0); // Clicking "Open " does not trigger "Canvas" link!

            ClickEvent ce_link{link_center, {}, false, 1};
            if (thb->callbacks().on_click) thb->callbacks().on_click(ce_link, win);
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
        REQUIRE(fhb1 != nullptr);
        CHECK(fhb1->text_input_handler() == &view->handler);
        CHECK(view->render_count() == 1);

        // Frame 2: clean RetainedView skips `render()` & `prepaint()`, replaying cached Hitbox with `text_input_handler` intact!
        HitboxRegistry hbs2 = pump_frame();
        const Hitbox* fhb2 = hbs2.find_by_id(view->focus.id);
        CHECK(view->render_count() == 1);
        REQUIRE(fhb2 != nullptr);
        CHECK(fhb2->text_input_handler() == &view->handler);

        // Start IME preedit ("nihon" -> "にほん") at end of "Layer "
        view->handler.replace_and_mark_text_in_range(
            std::nullopt, "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93", TextRange{3, 9}, win);
        CHECK(view->handler.text() == "Layer \xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93");
        CHECK(view->handler.marked_text_range().has_value());
        REQUIRE(view->handler.marked_text_range()->start == 6);
        CHECK(view->handler.marked_text_range()->end == 15);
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
        REQUIRE(caret_win_rect->x > 8.0f);
        CHECK(caret_win_rect->y >= 8.0f);
        auto hit_start = view->handler.character_index_for_point({8.5f, 12.0f});
        REQUIRE(hit_start.has_value());
        CHECK(*hit_start == 0);

        // Backspace deletes the entire 4-byte emoji U+1F3A8 cleanly without corrupting UTF-8
        CHECK(view->handler.delete_backward(win));
        CHECK(view->handler.text() == "Layer \xE6\x97\xA5\xE6\x9C\xAC");
        CHECK(utf8_is_char_boundary(view->handler.text(), view->handler.selected_text_range()->head()));
    }
}

TEST_CASE("Multi-chord keymap, compiled ContextPredicate, tab_index ordering and outbound OS file drag", "[input][keymap][dnd]") {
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
        REQUIRE(r1.status == KeyMatchStatus::Pending);
        CHECK(r1.consumed());
        CHECK(reg.has_pending_chords());
        CHECK(reg.format_pending_chords() == "ctrl-k");
        REQUIRE(comment_hits == 0);
        CHECK(uncomment_hits == 0);

        // Bare modifier keydown between chords must NOT clear pending chord prefix
        KeyMatchResult r_mod = reg.match_key_chain(KeyEvent{key::Control, true, ctrl_m, false}, win, ctx_stack);
        CHECK(r_mod.status == KeyMatchStatus::None);
        CHECK(reg.has_pending_chords());

        // Chord 2: Ctrl+C completes the sequence and dispatches `editor::comment_line`
        KeyMatchResult r2 = reg.match_key_chain(KeyEvent{'C', true, ctrl_m, false}, win, ctx_stack);
        REQUIRE(r2.status == KeyMatchStatus::Dispatched);
        CHECK(r2.action == "editor::comment_line");
        CHECK(!reg.has_pending_chords());
        CHECK(comment_hits == 1);

        // Escape while pending cancels the sequence cleanly and consumes Escape
        CHECK(reg.match_key_chain(KeyEvent{'K', true, ctrl_m, false}, win, ctx_stack).status == KeyMatchStatus::Pending);
        KeyMatchResult r_esc = reg.match_key_chain(KeyEvent{key::Escape, true, {}, false}, win, ctx_stack);
        REQUIRE(r_esc.status == KeyMatchStatus::Cancelled);
        CHECK(r_esc.consumed());
        CHECK(!reg.has_pending_chords());

        // Timeout expiration resets stale pending chord automatically
        reg.set_chord_timeout_ms(10);
        CHECK(reg.match_key_chain(KeyEvent{'K', true, ctrl_m, false}, win, ctx_stack).status == KeyMatchStatus::Pending);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        // Now 'G' starts fresh as chord 1 of "g g" instead of failing as "ctrl-k g"
        KeyMatchResult rg1 = reg.match_key_chain(KeyEvent{'G', true, {}, false}, win, ctx_stack);
        REQUIRE(rg1.status == KeyMatchStatus::Pending);
        CHECK(reg.format_pending_chords() == "g");
        KeyMatchResult rg2 = reg.match_key_chain(KeyEvent{'G', true, {}, false}, win, ctx_stack);
        REQUIRE(rg2.status == KeyMatchStatus::Dispatched);
        CHECK(quick_g_hits == 1);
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
        REQUIRE(reg.handle_key_chain(KeyEvent{'B', true, {}, false}, win, canvas_paint));
        CHECK(last_action == "brush");
        REQUIRE(reg.handle_key_chain(KeyEvent{key::BracketLeft, true, {}, false}, win, canvas_paint));
        CHECK(last_action == "shrink");
        REQUIRE(reg.handle_key_chain(KeyEvent{key::BracketRight, true, {}, false}, win, canvas_paint));
        CHECK(last_action == "grow");
        REQUIRE(reg.handle_key_chain(KeyEvent{'M', true, {}, false}, win, canvas_paint));
        CHECK(last_action == "mask_invert");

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
        REQUIRE(unb.status == KeyMatchStatus::Unbound);
        CHECK(!unb.consumed());

        reg.on_action("tool::airbrush", [&](Window&) { last_action = "airbrush"; });
        reg.bind_key(KeyBinding("b", "tool::airbrush", "Canvas"));
        REQUIRE(reg.handle_key_chain(KeyEvent{'B', true, {}, false}, win, canvas_paint));
        CHECK(last_action == "airbrush");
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
                REQUIRE(n.focusable);
                REQUIRE(!n.tab_stop);
                REQUIRE(n.tab_index == -1);
                CHECK(n.focused);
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
        REQUIRE(generator_runs == 0);
        CHECK(win.external_drag_calls_ == 0);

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
        wopts.visible = false;
        wopts.backend = PreferredBackend::Software;
        UiSurface surf;
        if (surf.create_standalone(wopts, [](Window&) -> ElementPtr {
                return div().size_full().into_any();
            })) {
            ExternalDragResult wres = surf.window()->start_file_drag({"C:/temp/test_layer.png"});
            CHECK((wres == ExternalDragResult::Cancelled || wres == ExternalDragResult::Copied));
        }
#endif
    }
}

TEST_CASE("UiSurface dispatches key-release (pressed=false) to on_key_capture and on_key without re-triggering actions",
          "[input][keys][regression]") {
    WindowOptions wopts{};
    wopts.width = 240;
    wopts.height = 160;
    wopts.visible = false;
    wopts.backend = PreferredBackend::Software;

    bool space_held = false;
    int capture_downs = 0;
    int capture_ups = 0;
    int bubble_downs = 0;
    int bubble_ups = 0;
    int action_fires = 0;
    FocusHandle root_focus{};

    UiSurface surf;
    if (!surf.create_standalone(wopts, [&](Window& w) -> ElementPtr {
            if (!root_focus.valid()) {
                root_focus = w.create_focus_handle();
                root_focus.focus(w);
                w.bind_key(KeyBinding("b", "test::brush"));
                w.on_action("test::brush", [&](Window&) { ++action_fires; });
            }
            return div()
                .size_full()
                .track_focus(root_focus)
                .on_key_capture([&](KeyEvent& ev, Window&) {
                    if (ev.key_code == key::Space) {
                        if (ev.pressed) {
                            ++capture_downs;
                            space_held = true;
                        } else {
                            ++capture_ups;
                            space_held = false;
                        }
                    }
                })
                .on_key([&](KeyEvent& ev, Window&) {
                    if (ev.key_code == key::Space) {
                        if (ev.pressed) ++bubble_downs;
                        else ++bubble_ups;
                    }
                })
                .into_any();
        })) {
        SUCCEED("Headless platform window unavailable on this host");
        return;
    }

    surf.render_frame();
    REQUIRE(root_focus.valid());
    REQUIRE(surf.window()->focused_id() == root_focus.id);

    // Press Space -> both capture and bubble receive pressed=true
    surf.dispatch_key_event(KeyEvent{key::Space, true, {}, false});
    CHECK(space_held);
    CHECK(capture_downs == 1);
    CHECK(bubble_downs == 1);
    CHECK(capture_ups == 0);
    CHECK(bubble_ups == 0);

    // Release Space -> both capture and bubble MUST receive pressed=false (regression for stuck Space/R modifiers!)
    surf.dispatch_key_event(KeyEvent{key::Space, false, {}, false});
    CHECK(!space_held);
    CHECK(capture_ups == 1);
    CHECK(bubble_ups == 1);

    // Bound actions must fire on key-down and must NOT re-fire on key-up
    surf.dispatch_key_event(KeyEvent{'B', true, {}, false});
    CHECK(action_fires == 1);
    surf.dispatch_key_event(KeyEvent{'B', false, {}, false});
    CHECK(action_fires == 1);
}

TEST_CASE("UiSurface::quit short-circuits redraws and closes cleanly without extra frames",
          "[ui][quit][regression]") {
    WindowOptions wopts{};
    wopts.width = 240;
    wopts.height = 160;
    wopts.visible = false;
    wopts.backend = PreferredBackend::Software;

    int render_calls = 0;
    UiSurface surf;
    if (!surf.create_standalone(wopts, [&](Window&) -> ElementPtr {
            ++render_calls;
            return div().size_full().into_any();
        })) {
        SUCCEED("Headless platform window unavailable on this host");
        return;
    }

    const int calls_before_quit = render_calls;
    REQUIRE(calls_before_quit >= 1);

    // Calling quit() must immediately suppress further redraws / render_frame() work
    surf.window()->quit();
    surf.window()->notify();
    CHECK(!surf.needs_redraw());
    CHECK(!surf.has_active_animations());
    surf.render_frame();
    CHECK(render_calls == calls_before_quit);

    // Draining pending WM_CLOSE closes the surface cleanly
    surf.pump_events();
    CHECK(!surf.is_open());
}

#ifdef _WIN32
TEST_CASE("Win32 Alt key release and SC_KEYMENU never stall in system modal menu loop",
          "[input][win32][alt][regression]") {
    WindowOptions wopts{};
    wopts.width = 240;
    wopts.height = 160;
    wopts.visible = false;
    wopts.backend = PreferredBackend::Software;

    UiSurface surf;
    REQUIRE(surf.create_standalone(wopts, [](Window&) -> ElementPtr {
        return div().size_full().into_any();
    }));

    HWND hwnd = static_cast<HWND>(surf.window()->native_window_handle());
    REQUIRE(hwnd != nullptr);

    // Pressing and releasing Alt (VK_MENU) plus SC_KEYMENU must return 0 immediately
    // without entering DefWindowProcW's modal menu loop.
    CHECK(SendMessageW(hwnd, WM_SYSKEYDOWN, VK_MENU, 0x20380001) == 0);
    CHECK(SendMessageW(hwnd, WM_SYSKEYUP, VK_MENU, static_cast<LPARAM>(0xC0380001u)) == 0);
    CHECK(SendMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, 0) == 0);
    CHECK(surf.is_open());
}

TEST_CASE("Win32 pitfall regressions: focus loss releases held keys, WM_SIZE minimize ignores 0x0, unpaired low surrogate dropped, WM_CAPTURECHANGED releases held buttons without duplicate Left up",
          "[input][win32][audit][regression]") {
    WindowOptions wopts{};
    wopts.width = 320;
    wopts.height = 240;
    wopts.visible = false;
    wopts.backend = PreferredBackend::Software;

    int key_ups = 0;
    uint32_t last_up_vk = 0;
    int left_ups = 0;
    int right_ups = 0;
    int text_inputs = 0;
    FocusHandle fh{};

    UiSurface surf;
    REQUIRE(surf.create_standalone(wopts, [&](Window& w) -> ElementPtr {
        if (!fh.valid()) {
            fh = w.create_focus_handle();
            fh.focus(w);
        }
        return div()
            .id("audit-root")
            .size_full()
            .track_focus(fh)
            .on_key([&](KeyEvent& ev, Window&) {
                if (!ev.pressed) {
                    ++key_ups;
                    last_up_vk = ev.key_code;
                }
            })
            .on_mouse_up([&](MouseUpEvent& ev) {
                if (ev.button == MouseButton::Left) ++left_ups;
                if (ev.button == MouseButton::Right) ++right_ups;
            })
            .on_text_input([&](TextInputEvent&, Window&) {
                ++text_inputs;
            })
            .into_any();
    }));

    surf.render_frame();
    HWND hwnd = static_cast<HWND>(surf.window()->native_window_handle());
    REQUIRE(hwnd != nullptr);

    // 1) WM_SIZE with SIZE_MINIMIZED (0x0) must NOT shrink viewport to 1x1
    const Size size_before = surf.window()->viewport_size();
    REQUIRE(size_before.width > 100.0f);
    SendMessageW(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
    CHECK(surf.window()->viewport_size().width == Catch::Approx(size_before.width));
    CHECK(surf.window()->viewport_size().height == Catch::Approx(size_before.height));

    // 2) Held key is synthesized as key-up on WM_KILLFOCUS (Alt-Tab / UAC / Win+D)
    SendMessageW(hwnd, WM_KEYDOWN, VK_SPACE, 0);
    CHECK(key_ups == 0);
    SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
    CHECK(key_ups == 1);
    CHECK(last_up_vk == VK_SPACE);

    // 3) Lone unpaired UTF-16 low surrogate in WM_CHAR is silently dropped
    SendMessageW(hwnd, WM_CHAR, 0xDC00u, 0);
    CHECK(text_inputs == 0);
    SendMessageW(hwnd, WM_CHAR, L'A', 0);
    CHECK(text_inputs == 1);

    // 4) External WM_CAPTURECHANGED releases held Right button (not bogus Left)
    SendMessageW(hwnd, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(40, 40));
    SendMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
    CHECK(right_ups == 1);
    CHECK(left_ups == 0);
}
#endif

TEST_CASE("Audit regressions: unnormalized TextRange clamp, DragController cancel on release outside, SoftwareBackend null CpuFramebuffer & DPI redraw, Tablet NaN tilt & barrel button Up, deep a11y tree",
          "[core][audit][regression]") {
    // 1) TextBufferInputHandler::clamp_state preserves unnormalized (start > end) selection
    {
        SoftwareBackend sb;
        sb.resize(64, 64);
        HeadlessWindow win(sb);
        std::string buf = "Hello PrismaUI";
        TextBufferInputHandler handler(&buf);
        handler.set_selection(TextSelection{TextRange{12, 6}, true});
        auto sel = handler.selected_text_range(true);
        REQUIRE(sel.has_value());
        CHECK(sel->range.min() == 6);
        CHECK(sel->range.max() == 12);
    }

    // 2) DragController cancels cleanly when mouse returns with left_down == false
    {
        SoftwareBackend sb;
        sb.resize(128, 128);
        HeadlessWindow win(sb);
        HitboxRegistry hb;
        Hitbox src{};
        src.id = element_id("drag-src");
        src.bounds = {0, 0, 100, 100};
        src.ensure_callbacks().on_drag = [](const DragStartEvent&, Window&) -> std::optional<DragPayload> {
            return DragPayload::make<int>("item", 7, "Item");
        };
        hb.insert(std::move(src));

        DragController dc;
        dc.handle_mouse_down({10, 10}, {}, hb);
        CHECK(dc.handle_mouse_move({40, 10}, true, {}, hb, win));
        REQUIRE(dc.is_dragging());
        // Simulate releasing mouse outside window then re-entering with left_down == false
        CHECK(!dc.handle_mouse_move({20, 20}, false, {}, hb, win));
        CHECK(!dc.is_dragging());
    }

    // 3) SoftwareBackend safely ignores invalid/null CpuFramebuffer and redraws on dpi_scale change
    {
        SoftwareBackend sb;
        sb.resize(64, 64);
        Scene sc;
        sc.clear({0, 0, 64, 64});
        CpuFramebufferView null_view{};
        sc.paint_cpu_framebuffer({0, 0, 32, 32}, null_view);
        QuadPrimitive q{};
        q.bounds = {0, 0, 10, 10};
        q.background = rgb(0xFF0000);
        sc.paint_quad(q);
        sb.render(sc, rgb(0x000000), 1.0f);
        CHECK(sb.pixel_bgra(15, 5) == 0xFF000000u);
        // Same scene, same physical size, DPI doubles -> (15, 5) is now inside 20x20 red quad!
        sb.render(sc, rgb(0x000000), 2.0f);
        CHECK(sb.pixel_bgra(15, 5) == 0xFFFF0000u);
    }

    // 4) Tablet NaN orientation tilt guard + matching Up button for secondary barrel stroke
    {
        const auto tilt = spherical_orientation_to_tilt_deg(
            std::numeric_limits<float>::quiet_NaN(), 45.0f, true);
        CHECK(tilt.tilt_x == 0.0f);
        CHECK(tilt.tilt_y == 0.0f);

        TabletPacketCoalescer coal;
        std::vector<PointerEvent> evs;
        RawTabletPacket p1{};
        p1.tip_down = true;
        p1.secondary_barrel_down = true;
        p1.pressure = 0.5f;
        RawTabletPacket p2 = p1;
        p2.tip_down = false;
        p2.secondary_barrel_down = false;
        p2.pressure = 0.0f;
        RawTabletPacket batch[2] = {p1, p2};
        coal.process_packets(batch, {}, evs);
        REQUIRE(evs.size() == 2);
        CHECK(evs[0].action == PointerAction::Down);
        CHECK(evs[0].button == MouseButton::Right);
        CHECK(evs[1].action == PointerAction::Up);
        CHECK(evs[1].button == MouseButton::Right);
    }

    // 5) build_accessibility_tree preserves deep semantic descendants separated by non-semantic wrappers
    {
        HitboxRegistry hb;
        Hitbox dlg{};
        dlg.id = 1; dlg.parent_id = 0; dlg.bounds = {0, 0, 200, 200}; dlg.role = Role::Dialog; dlg.ensure_callbacks().aria_label = "Modal";
        Hitbox wrap1{};
        wrap1.id = 2; wrap1.parent_id = 1; wrap1.bounds = {0, 0, 200, 200}; wrap1.role = Role::None;
        Hitbox grp{};
        grp.id = 3; grp.parent_id = 2; grp.bounds = {10, 10, 180, 180}; grp.role = Role::Checkbox; grp.ensure_callbacks().aria_label = "Footer";
        Hitbox wrap2{};
        wrap2.id = 4; wrap2.parent_id = 3; wrap2.bounds = {10, 10, 180, 180}; wrap2.role = Role::None;
        Hitbox btn{};
        btn.id = 5; btn.parent_id = 4; btn.bounds = {20, 20, 80, 30}; btn.role = Role::Button; btn.ensure_callbacks().aria_label = "OK";
        hb.insert(std::move(dlg));
        hb.insert(std::move(wrap1));
        hb.insert(std::move(grp));
        hb.insert(std::move(wrap2));
        hb.insert(std::move(btn));

        auto roots = build_accessibility_tree(hb, 5);
        REQUIRE(roots.size() == 1);
        CHECK(roots[0].id == 1);
        REQUIRE(roots[0].children.size() == 1);
        CHECK(roots[0].children[0].id == 3);
        REQUIRE(roots[0].children[0].children.size() == 1);
        CHECK(roots[0].children[0].children[0].id == 5);
        CHECK(roots[0].children[0].children[0].focused);
    }
}

TEST_CASE("Modifier keycode constants including key::Super preserve pending chords", "[input][actions]") {
    static_assert(key::Shift == 0x10u);
    static_assert(key::Control == 0x11u);
    static_assert(key::Alt == 0x12u);
    static_assert(key::Super == 0x5Bu);
    static_assert(key::is_modifier_only(key::Shift));
    static_assert(key::is_modifier_only(key::Control));
    static_assert(key::is_modifier_only(key::Alt));
    static_assert(key::is_modifier_only(key::Super));

    SoftwareBackend backend;
    HeadlessWindow win(backend);
    ActionRegistry reg;
    int triggered = 0;
    reg.bind_key(KeyBinding("ctrl-k ctrl-s", "workspace::save_all"));
    reg.on_action("workspace::save_all", [&](Window&) { ++triggered; });

    Modifiers ctrl_mod{};
    ctrl_mod.ctrl = true;
    CHECK(reg.match_key(KeyEvent{'K', true, ctrl_mod}, win).status == KeyMatchStatus::Pending);
    REQUIRE(reg.has_pending_chords());

    // Pressing or releasing standalone modifier keys (including Super/Command) must not cancel pending chords.
    Modifiers super_mod{};
    super_mod.super = true;
    CHECK(reg.match_key(KeyEvent{key::Super, true, super_mod}, win).status == KeyMatchStatus::None);
    CHECK(reg.match_key(KeyEvent{key::Super, false, {}}, win).status == KeyMatchStatus::None);
    CHECK(reg.has_pending_chords());

    CHECK(reg.match_key(KeyEvent{'S', true, ctrl_mod}, win).status == KeyMatchStatus::Dispatched);
    CHECK(triggered == 1);
    CHECK(!reg.has_pending_chords());
}

TEST_CASE("Re-entrant UiSurface callbacks rebuilding hitboxes mid-dispatch remain memory-safe",
          "[input][hitbox][reentrancy][regression]") {
    WindowOptions wopts{};
    wopts.width = 200;
    wopts.height = 120;
    wopts.visible = false;
    wopts.backend = PreferredBackend::Software;

    bool mount_child = true;
    int key_capture_after_rebuild = 0;
    int pointer_after_rebuild = 0;
    int unmounted_child_bubble_calls = 0;
    FocusHandle outer_fh{};
    FocusHandle child_fh{};

    UiSurface surf;
    if (!surf.create_standalone(wopts, [&](Window& w) -> ElementPtr {
            if (!outer_fh.valid()) {
                outer_fh = w.create_focus_handle();
                child_fh = w.create_focus_handle();
                child_fh.focus(w);
            }
            auto capture_guard = std::make_shared<int>(777);
            Div root = div()
                .id("reentrant-outer")
                .size_full()
                .track_focus(outer_fh)
                .on_key_capture([&, capture_guard](KeyEvent&, Window&) {
                    mount_child = false;
                    // Synchronously rebuilds the frame, clearing HitboxRegistry and dropping child Hitbox!
                    surf.render_frame();
                    if (*capture_guard == 777) {
                        ++key_capture_after_rebuild;
                    }
                });
            if (mount_child) {
                auto ptr_guard = std::make_shared<int>(888);
                root.child(
                    div()
                        .id("reentrant-child")
                        .w(120.0f)
                        .h(80.0f)
                        .track_focus(child_fh)
                        .on_key([&](KeyEvent&, Window&) {
                            ++unmounted_child_bubble_calls;
                        })
                        .on_pointer([&, ptr_guard](PointerEvent& pe) {
                            if (pe.action == PointerAction::Down) {
                                mount_child = false;
                                surf.render_frame();
                                if (*ptr_guard == 888) {
                                    ++pointer_after_rebuild;
                                }
                            }
                        })
                );
            }
            return std::move(root).into_any();
        })) {
        SUCCEED("Headless platform window unavailable on this host");
        return;
    }

    surf.render_frame();
    surf.dispatch_key_event(KeyEvent{'K', true, {}, false});
    CHECK(key_capture_after_rebuild == 1);
    CHECK(unmounted_child_bubble_calls == 0);

    mount_child = true;
    surf.render_frame();
    PointerEvent pe{};
    pe.pointer_id = 1;
    pe.pointer_type = PointerType::Mouse;
    pe.action = PointerAction::Down;
    pe.is_primary = true;
    pe.button = MouseButton::Left;
    pe.buttons_mask = pointer_buttons::Left;
    pe.sample.position = {20.0f, 20.0f};
    pe.coalesced.push_back(pe.sample);
    surf.dispatch_pointer_event(pe);
    CHECK(pointer_after_rebuild == 1);
}

namespace {

class RetainedCachedTextPanel final : public RetainedView {
public:
    std::string label = "Retained Zero-Copy Typography Headline";

    ElementPtr render(Window& /*win*/) override {
        return div()
            .w(240.0f)
            .h(64.0f)
            .bg(rgb(0x14161D))
            .child(
                text(label)
                    .family("TestProportionalLongFamilyNameForHeterogeneousLookup")
                    .size(16.0f)
                    .color(rgb(0x38BDF8))
            )
            .child(
                styled_text()
                    .family("TestProportionalLongFamilyNameForHeterogeneousLookup")
                    .size(14.0f)
                    .span("Gain ", TextSpanStyle{}.fg(rgb(0xCBD5E1)))
                    .span("+2.5 dB", TextSpanStyle{}.bold().fg(rgb(0x34D399)))
            )
            .into_any();
    }
};

} // namespace

TEST_CASE("GlyphCache heterogeneous lookup, zero-copy TextLayout borrowing and O(1) LRU eviction", "[text][glyph_cache][lru]") {
    SoftwareBackend backend;
    backend.resize(320, 120);
    HeadlessWindow win(backend);

    MockFontRasterizer mock;
    GlyphCache cache(mock, backend.gpu(), 256, 4);

    // Non-SSO font family, content and ellipsis (> 64 bytes) to exercise heap-free string_view lookups
    FontKey long_font{};
    long_font.family = "PrismaStudioExtendedVariableDisplaySansSerifFamilyName_NonSsoBufferTest";
    long_font.size_px = 16.0f;

    const std::string long_label =
        "Brush Engine Dynamics — Opacity Jitter, Tilt Response & Wet Mixing Layer 01";
    const std::string long_ellipsis =
        " ... [truncated-for-narrow-inspector-column-non-sso-ellipsis]";

    const TextLayout* p1 = cache.layout_text_ptr(long_label, long_font, 1.25f);
    REQUIRE(p1 != nullptr);
    const int calls_after_cold = mock.rasterize_calls;
    CHECK(calls_after_cold > 0);

    // Subsequent heterogeneous lookup returns the exact same live TextLayout address with zero re-rasterization
    const TextLayout* p2 = cache.layout_text_ptr(std::string_view(long_label), long_font, 1.25f);
    CHECK(p2 == p1);
    CHECK(mock.rasterize_calls == calls_after_cold);
    CHECK(cache.measure_text(long_label, long_font, 1.25f).width == p1->size.width);

    // Wrapped, elided and styled pointer APIs return stable in-cache addresses
    const TextLayout* pw1 = cache.layout_text_wrapped_ptr(long_label, long_font, 1.0f, 140.0f);
    const TextLayout* pw2 = cache.layout_text_wrapped_ptr(long_label, long_font, 1.0f, 140.0f);
    REQUIRE(pw1 != nullptr);
    CHECK(pw1 == pw2);

    const TextLayout* pe1 = cache.layout_text_elided_ptr(long_label, long_font, 1.0f, 180.0f, long_ellipsis);
    const TextLayout* pe2 = cache.layout_text_elided_ptr(long_label, long_font, 1.0f, 180.0f, long_ellipsis);
    REQUIRE(pe1 != nullptr);
    CHECK(pe1 == pe2);

    std::vector<TextHighlight> hls = {{{0, 5}, TextSpanStyle{}.bold().fg(rgb(0xFFAA00))}};
    const TextLayout* ps1 = cache.layout_styled_text_ptr(long_label, long_font, rgb(0xEEEEEE), hls, 1.0f);
    const TextLayout* ps2 = cache.layout_styled_text_ptr(long_label, long_font, rgb(0xEEEEEE), hls, 1.0f);
    REQUIRE(ps1 != nullptr);
    CHECK(ps1 == ps2);

    // TextElement::request_layout and StyledText::request_layout borrow the exact cached TextLayout without copying
    {
        LayoutTree tree;
        LayoutContext lcx{tree, &cache, 1.25f};
        TextElement te_a(long_label);
        te_a.family(long_font.family).size(long_font.size_px);
        TextElement te_b(long_label);
        te_b.family(long_font.family).size(long_font.size_px);

        (void)te_a.request_layout(kInvalidLayoutNode, lcx);
        (void)te_b.request_layout(kInvalidLayoutNode, lcx);
        CHECK(&te_a.last_layout() == p1);
        CHECK(&te_b.last_layout() == p1);

        LayoutContext lcx_1x{tree, &cache, 1.0f};
        StyledText st_a(long_label, hls);
        st_a.family(long_font.family).size(long_font.size_px).color(rgb(0xEEEEEE));
        (void)st_a.request_layout(kInvalidLayoutNode, lcx_1x);
        CHECK(&st_a.last_layout() == ps1);
    }

    // Verify strict O(1) intrusive doubly-linked LRU eviction order
    {
        GlyphCache lru(mock, backend.gpu(), 256, 4);
        lru.set_max_layout_entries(4);
        CHECK(lru.max_layout_entries() == 4u);

        lru.begin_frame();
        const TextLayout* la = lru.layout_text_ptr("Entry_A_NonSsoPadding_0123456789", long_font, 1.0f);
        const TextLayout* lb = lru.layout_text_ptr("Entry_B_NonSsoPadding_0123456789", long_font, 1.0f);
        const TextLayout* lc = lru.layout_text_ptr("Entry_C_NonSsoPadding_0123456789", long_font, 1.0f);
        const TextLayout* ld = lru.layout_text_ptr("Entry_D_NonSsoPadding_0123456789", long_font, 1.0f);
        REQUIRE(lru.cached_layout_count() == 4u);
        CHECK(lru.layout_eviction_count() == 0u);
        (void)lc;
        (void)ld;

        lru.begin_frame();
        // Touch A and B so C (oldest) and D (second oldest) sit at the LRU tail
        CHECK(lru.layout_text_ptr("Entry_A_NonSsoPadding_0123456789", long_font, 1.0f) == la);
        CHECK(lru.layout_text_ptr("Entry_B_NonSsoPadding_0123456789", long_font, 1.0f) == lb);

        // Inserting E and F must evict C and D in O(1) while keeping A and B at identical addresses
        (void)lru.layout_text_ptr("Entry_E_NonSsoPadding_0123456789", long_font, 1.0f);
        (void)lru.layout_text_ptr("Entry_F_NonSsoPadding_0123456789", long_font, 1.0f);
        CHECK(lru.cached_layout_count() == 4u);
        CHECK(lru.layout_eviction_count() == 2u);
        CHECK(lru.layout_text_ptr("Entry_A_NonSsoPadding_0123456789", long_font, 1.0f) == la);
        CHECK(lru.layout_text_ptr("Entry_B_NonSsoPadding_0123456789", long_font, 1.0f) == lb);
    }

    // Mid-frame raw pointer borrow safety when > max_layout_entries AND atlas page eviction fire mid-frame
    {
        GlyphCache torture(mock, backend.gpu(), 128, /*max_pages=*/2);
        torture.set_max_layout_entries(4);

        // Seed frame 1 so page 0/1 become evictable on frame 2
        torture.begin_frame();
        FontKey big_font{" TortureSans ", 30.0f, false};
        (void)torture.layout_text("ABCDEFGHIJKLMN", big_font, 1.0f);

        torture.begin_frame();
        const std::string pinned_text = "EarlyFrameBorrowedPointerMustNeverDangleMidFrame";
        const TextLayout* early_ptr = torture.layout_text_ptr(pinned_text, long_font, 1.0f);
        REQUIRE(early_ptr != nullptr);
        const size_t expected_clusters = early_ptr->clusters.size();

        // Overflow both layout_cache_ (32 > 4) and the 128x128 2-page atlas within the exact same frame
        for (int i = 0; i < 32; ++i) {
            std::string s = "MidFrameOverflowItem_" + std::to_string(i) + "_0123456789ABCDEF";
            (void)torture.layout_text_ptr(s, big_font, 1.0f);
        }
        CHECK(torture.cached_layout_count() <= 4u);
        CHECK(torture.layout_eviction_count() >= 28u);

        // `early_ptr` remains alive via `retired_frame_layouts_` until the next `begin_frame()`
        CHECK(early_ptr->source_text == pinned_text);
        CHECK(early_ptr->clusters.size() == expected_clusters);

        torture.begin_frame();
    }

    // RetainedView::invalidate_paint() cross-frame safety after GlyphCache evicts all layout entries
    {
        GlyphCache rcache(mock, backend.gpu(), 256, 4);
        rcache.set_max_layout_entries(4);
        ViewHandle<RetainedCachedTextPanel> panel = win.create_view<RetainedCachedTextPanel>();

        auto render_retained_frame = [&]() {
            rcache.begin_frame();
            RetainedViewElement elem = retained_view(win, panel);
            LayoutTree ltree;
            LayoutContext lcx{ltree, &rcache, 1.0f};
            LayoutNodeId rid = elem.request_layout(kInvalidLayoutNode, lcx);
            ltree.compute(rid, {240.0f, 64.0f});

            HitboxRegistry hbs;
            PrepaintContext pcx{ltree, hbs, {}, 0, 0, false, {0, 0, 240, 64}, {}, &rcache, 1.0f};
            elem.prepaint(ltree.bounds(rid), win, pcx);

            Scene scene;
            scene.clear({0, 0, 240, 64});
            PaintContext paint_cx{ltree, backend.gpu(), 1.0f, {}, 0.016f, nullptr, &rcache, {}, &hbs};
            elem.paint(ltree.bounds(rid), scene, paint_cx);
            backend.render(scene, rgb(0x000000), 1.0f);
            CHECK(!scene.commands().empty());
        };

        render_retained_frame();

        // Flush `rcache` layout entries across 10 frames of unrelated text
        for (int f = 0; f < 10; ++f) {
            rcache.begin_frame();
            for (int k = 0; k < 6; ++k) {
                (void)rcache.layout_text("EvictFiller_" + std::to_string(f * 10 + k), long_font, 1.0f);
            }
        }

        // Paint-only invalidation re-runs `TextElement::paint` and `StyledText::paint` without `request_layout`
        win.invalidate_view_paint(panel);
        render_retained_frame();
    }
}

TEST_CASE("GlyphCache R8Unorm monochrome vs Rgba8Unorm color atlas pages across Software SIMD and Vulkan 1.1", "[text][gfx][r8]") {
    STATIC_REQUIRE(bytes_per_pixel(TextureFormat::R8Unorm) == 1);
    STATIC_REQUIRE(bytes_per_pixel(TextureFormat::Rgba8Unorm) == 4);

    // 1) Separate R8Unorm monochrome page vs Rgba8Unorm color emoji page + format-switching eviction
    {
        SoftwareBackend soft;
        soft.resize(160, 64);
        ColorGlyphMockRasterizer cm_rast;
        GlyphCache cache(cm_rast, soft.gpu(), 128, /*max_pages=*/2);
        FontKey fk{"ColorMix", 20.0f, false};

        cache.begin_frame();
        const CachedGlyph& g_mono = cache.get_glyph(fk, 'A', 1.0f, 0);
        REQUIRE(g_mono.valid);
        CHECK(!g_mono.is_color);
        TextureHandle mono_tex = cache.atlas_texture(g_mono.page_index);
        REQUIRE(mono_tex.valid());
        CHECK(mono_tex.format == TextureFormat::R8Unorm);

        const CachedGlyph& g_color = cache.get_glyph(fk, 0x1F525u, 1.0f, 0);
        REQUIRE(g_color.valid);
        CHECK(g_color.is_color);
        CHECK(g_color.page_index != g_mono.page_index);
        TextureHandle color_tex = cache.atlas_texture(g_color.page_index);
        REQUIRE(color_tex.valid());
        CHECK(color_tex.format == TextureFormat::Rgba8Unorm);
        CHECK(cache.page_count() == 2u);

        // Advance frame and overflow monochrome glyphs with max_pages=2: older Rgba8Unorm page converts cleanly to R8Unorm
        cache.begin_frame();
        FontKey huge_fk{"ColorMix", 36.0f, false};
        for (uint32_t cp = 'B'; cp <= 'Z'; ++cp) {
            (void)cache.get_glyph(huge_fk, cp, 1.0f, 0);
        }
        CHECK(cache.page_count() == 2u);
        CHECK(cache.eviction_count() >= 1u);
    }

    // 2) Pixel-accurate R8Unorm monochrome glyph tinting + color glyph + unaligned 11x13 R8Unorm texture across SIMD ISAs
    auto render_r8_scene = [](SoftwareSimdIsa isa, std::vector<uint32_t>& out_fb,
                              uint32_t& out_mono_px, uint32_t& out_emoji_px, uint32_t& out_mask_px) {
        SoftwareBackend soft;
        soft.set_simd_isa(isa);
        soft.resize(128, 64);

        ColorGlyphMockRasterizer rast;
        GlyphCache cache(rast, soft.gpu(), 128, 4);
        FontKey fk{"SimdFont", 20.0f, false};

        // Create an odd-sized 11x13 R8Unorm coverage texture with 50% coverage (128) in the interior
        TextureDesc r8_desc{};
        r8_desc.width = 11;
        r8_desc.height = 13;
        r8_desc.format = TextureFormat::R8Unorm;
        std::vector<uint8_t> r8_pixels(11u * 13u, 128u);
        r8_desc.initial_data = r8_pixels.data();
        r8_desc.initial_stride_bytes = 11;
        TextureHandle r8_tex = soft.gpu().create_texture(r8_desc);
        REQUIRE(r8_tex.valid());
        REQUIRE(r8_tex.format == TextureFormat::R8Unorm);

        // Text with monochrome 'A' tinted cyan (#00CCFF) + color glyph U+1F525 (#FF6600)
        StyledText st;
        st.family("SimdFont").size(20.0f).color(rgb(0x00CCFF));
        st.span("A\xF0\x9F\x94\xA5");

        HeadlessWindow win(soft.gpu());
        LayoutTree tree;
        LayoutContext lcx{tree, &cache, 1.0f};
        LayoutNodeId rid = st.request_layout(kInvalidLayoutNode, lcx);
        tree.compute(rid, {128.0f, 64.0f});

        Scene scene;
        scene.clear({0.0f, 0.0f, 128.0f, 64.0f});
        HitboxRegistry hbs;
        PaintContext pcx{tree, soft.gpu(), 1.0f, {}, 0.016f, nullptr, &cache, {}, &hbs};
        st.paint({4.0f, 4.0f, 96.0f, 28.0f}, scene, pcx);
        scene.paint_texture({80.0f, 36.0f, 11.0f, 13.0f}, r8_tex, {0.0f, 0.0f, 1.0f, 1.0f},
                            /*nearest_filter=*/true, rgb(0x00FF00));

        soft.render(scene, rgb(0x000000), 1.0f);
        REQUIRE(st.last_layout().glyphs.size() == 2u);
        const Rect b_mono = st.last_layout().glyphs[0].bounds;
        const Rect b_emoji = st.last_layout().glyphs[1].bounds;

        out_mono_px = soft.pixel_bgra(4 + static_cast<int>(b_mono.x) + 2, 4 + static_cast<int>(b_mono.y) + 2);
        out_emoji_px = soft.pixel_bgra(4 + static_cast<int>(b_emoji.x) + 2, 4 + static_cast<int>(b_emoji.y) + 2);
        out_mask_px = soft.pixel_bgra(85, 42);

        out_fb.resize(128u * 64u);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 128; ++x) {
                out_fb[static_cast<size_t>(y) * 128u + static_cast<size_t>(x)] = soft.pixel_bgra(x, y);
            }
        }
        soft.gpu().destroy_texture(r8_tex);
    };

    std::vector<uint32_t> scalar_fb;
    uint32_t mono_px = 0, emoji_px = 0, mask_px = 0;
    render_r8_scene(SoftwareSimdIsa::Scalar, scalar_fb, mono_px, emoji_px, mask_px);

    // BGRA8 check: monochrome 'A' is #00CCFF -> B=0xFF, G=0xCC, R=0x00; emoji is #FF6600 -> B=0x00, G=0x66, R=0xFF
    CHECK(mono_px == 0xFF00CCFFu);
    CHECK(emoji_px == 0xFFFF6600u);
    // 50% green (128/255 * 255 = 128) over black -> G in [127, 129], R=0, B=0
    const uint8_t mask_g = static_cast<uint8_t>((mask_px >> 8) & 0xFFu);
    CHECK((mask_px & 0xFFu) == 0u);
    CHECK(((mask_px >> 16) & 0xFFu) == 0u);
    CHECK(std::abs(static_cast<int>(mask_g) - 128) <= 1);

    if (is_software_simd_supported(SoftwareSimdIsa::Avx2)) {
        std::vector<uint32_t> avx2_fb;
        uint32_t m0 = 0, e0 = 0, k0 = 0;
        render_r8_scene(SoftwareSimdIsa::Avx2, avx2_fb, m0, e0, k0);
        CHECK(avx2_fb == scalar_fb);
    }
    if (is_software_simd_supported(SoftwareSimdIsa::Neon)) {
        std::vector<uint32_t> neon_fb;
        uint32_t m0 = 0, e0 = 0, k0 = 0;
        render_r8_scene(SoftwareSimdIsa::Neon, neon_fb, m0, e0, k0);
        CHECK(neon_fb == scalar_fb);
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
    // 3) Headless Vulkan 1.1 VK_FORMAT_R8_UNORM + kVkTexFS mode 3.0f verification
    {
        VulkanBackend vk;
        if (vk.initialize_headless(128, 64)) {
            ColorGlyphMockRasterizer rast;
            GlyphCache cache(rast, vk.gpu(), 128, 4);

            StyledText st;
            st.family("VkFont").size(20.0f).color(rgb(0x00CCFF));
            st.span("A\xF0\x9F\x94\xA5");

            HeadlessWindow win(vk.gpu());
            LayoutTree tree;
            LayoutContext lcx{tree, &cache, 1.0f};
            LayoutNodeId rid = st.request_layout(kInvalidLayoutNode, lcx);
            tree.compute(rid, {128.0f, 64.0f});

            Scene scene;
            scene.clear({0.0f, 0.0f, 128.0f, 64.0f});
            HitboxRegistry hbs;
            PaintContext pcx{tree, vk.gpu(), 1.0f, {}, 0.016f, nullptr, &cache, {}, &hbs};
            st.paint({4.0f, 4.0f, 96.0f, 28.0f}, scene, pcx);

            vk.render(scene, rgb(0x000000), 1.0f);
            std::vector<uint8_t> rgba;
            REQUIRE(vk.readback_rgba8(rgba));
            REQUIRE(rgba.size() == 128u * 64u * 4u);

            REQUIRE(st.last_layout().glyphs.size() == 2u);
            const Rect b_mono = st.last_layout().glyphs[0].bounds;
            const Rect b_emoji = st.last_layout().glyphs[1].bounds;

            auto px_at = [&](int x, int y) -> const uint8_t* {
                return &rgba[(static_cast<size_t>(y) * 128u + static_cast<size_t>(x)) * 4u];
            };
            const uint8_t* p_mono = px_at(4 + static_cast<int>(b_mono.x) + 2, 4 + static_cast<int>(b_mono.y) + 2);
            CHECK(p_mono[0] <= 2);
            CHECK(std::abs(static_cast<int>(p_mono[1]) - 0xCC) <= 2);
            CHECK(std::abs(static_cast<int>(p_mono[2]) - 0xFF) <= 2);

            const uint8_t* p_emoji = px_at(4 + static_cast<int>(b_emoji.x) + 2, 4 + static_cast<int>(b_emoji.y) + 2);
            CHECK(std::abs(static_cast<int>(p_emoji[0]) - 0xFF) <= 2);
            CHECK(std::abs(static_cast<int>(p_emoji[1]) - 0x66) <= 2);
            CHECK(p_emoji[2] <= 2);
        }
    }
#endif
}
