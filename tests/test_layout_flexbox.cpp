#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

TEST_CASE("Flexbox three-column studio layout", "[layout][flexbox]") {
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

TEST_CASE("Flexbox gap, padding and justify alignment", "[layout][flexbox]") {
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

TEST_CASE("Absolute clamping, dismiss overlays and keyboard primitives", "[layout][overlay][input]") {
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
    REQUIRE(pop->bounds.x >= 4.0f);
    CHECK(pop->bounds.right() <= 396.5f);
    REQUIRE(pop->bounds.y >= 4.0f);
    CHECK(pop->bounds.bottom() <= 296.5f);

    // 2) Dismiss primitive reachable via top_dismiss_hit
    const Hitbox* dh = hitboxes.top_dismiss_hit();
    REQUIRE(dh != nullptr);
    CHECK(dh->id == element_id("backdrop"));
    dh->callbacks().on_dismiss();
    CHECK(dismiss_count == 1);

    // 3) Low-level on_key and on_text_input primitives on Div work for userland editors
    const Hitbox* ed = hitboxes.find_by_id(element_id("editor"));
    REQUIRE(ed != nullptr);
    REQUIRE(ed->role == Role::TextBox);
    CHECK(ed->tab_stop);
    KeyEvent ke{key::Backspace, true, {}};
    ed->callbacks().on_key(ke, win);
    REQUIRE(ke.handled);
    CHECK(last_key == key::Backspace);
    TextInputEvent te{0x00F1u, false}; // 'ñ'
    ed->callbacks().on_text_input(te, win);
    REQUIRE(te.handled);
    CHECK(last_cp == 0x00F1u);
}

TEST_CASE("Flexbox wrap, VirtualList, Portal overlays and drag-and-drop", "[layout][virtuallist][portal][dnd]") {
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
        REQUIRE(instantiated >= 6);
        CHECK(instantiated <= 10);
        CHECK_NEAR(vlist.total_extent(), 2000000.0f, 0.1f);

        // Row 50001 is at y = [20..40); clicking at (50, 30) hits row 50001!
        const Hitbox* row_hit = hb.top_hit({50, 30});
        REQUIRE(row_hit != nullptr);
        CHECK(static_cast<bool>(row_hit->callbacks().on_click));
        ClickEvent cev{{50, 30}, {}, false, 1};
        row_hit->callbacks().on_click(cev, win);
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
        REQUIRE(var_built >= 3);
        CHECK(var_built <= 6);
        REQUIRE(!seen_indices.empty());
        CHECK(seen_indices.front() == 100);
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
        REQUIRE(top != nullptr);
        CHECK(top->id == element_id("portal-menu"));
        ClickEvent cev{{120, 50}, {}, false, 1};
        top->callbacks().on_click(cev, win);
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
        REQUIRE(backend.pixel_bgra(210, 70) != 0xFF1E6F40u);
        CHECK(backend.pixel_bgra(210, 70) != 0xFF121212u);

        // Release mouse on drop target -> fires typed `on_drop` with payload 77!
        CHECK(dc.handle_mouse_up({180, 50}, {}, hb, win));
        CHECK(!dc.is_dragging());
        CHECK(dropped_track_id == 77);
    }
}


