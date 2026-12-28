#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

namespace {

struct alignas(64) CacheLineAlignedPayload {
    uint64_t lanes[8]{};
};

struct alignas(128) DoubleCacheLinePayload {
    uint64_t lanes[16]{};
};

struct TrackedLifoNode {
    int id = 0;
    std::vector<int>* log = nullptr;
    TrackedLifoNode(int node_id, std::vector<int>* out_log) noexcept : id(node_id), log(out_log) {}
    TrackedLifoNode(const TrackedLifoNode&) = delete;
    TrackedLifoNode& operator=(const TrackedLifoNode&) = delete;
    ~TrackedLifoNode() {
        if (log) log->push_back(id);
    }
};

} // namespace

TEST_CASE("FrameArena over-alignment, block boundary transitions and LIFO destructors", "[core][arena][hardened]") {
    FrameArena arena(256);

    SECTION("Over-aligned 64-byte and 128-byte allocations across block growth") {
        for (int i = 0; i < 24; ++i) {
            uint8_t* pad = static_cast<uint8_t*>(arena.allocate(3, 1));
            REQUIRE(pad != nullptr);
            *pad = static_cast<uint8_t>(i);

            auto* c64 = arena.create<CacheLineAlignedPayload>();
            REQUIRE(c64 != nullptr);
            CHECK((reinterpret_cast<uintptr_t>(c64) % alignof(CacheLineAlignedPayload)) == 0);
            c64->lanes[0] = static_cast<uint64_t>(i + 100);

            auto* c128 = arena.create<DoubleCacheLinePayload>();
            REQUIRE(c128 != nullptr);
            CHECK((reinterpret_cast<uintptr_t>(c128) % alignof(DoubleCacheLinePayload)) == 0);
            c128->lanes[15] = static_cast<uint64_t>(i + 1000);
        }
        CHECK(arena.block_count() > 1);
        arena.reset();
        CHECK(arena.bytes_used() == 0);
    }

    SECTION("Zero-byte and zero-alignment requests return distinct valid pointers") {
        void* p0 = arena.allocate(0, 0);
        void* p1 = arena.allocate(0, 0);
        REQUIRE(p0 != nullptr);
        REQUIRE(p1 != nullptr);
        CHECK(p0 != p1);
    }

    SECTION("Strict LIFO destruction across multiple arena blocks and ArenaAllocator STL growth") {
        std::vector<int> destroyed_order;
        constexpr int kCount = 40;
        for (int i = 0; i < kCount; ++i) {
            arena.create<TrackedLifoNode>(i, &destroyed_order);
        }
        CHECK(arena.pending_destructor_count() == static_cast<size_t>(kCount));
        CHECK(arena.block_count() >= 2);

        std::vector<int, ArenaAllocator<int>> vec{ArenaAllocator<int>(arena)};
        for (int i = 0; i < 128; ++i) vec.push_back(i * 3);
        CHECK(vec.size() == 128);
        CHECK(vec[127] == 381);

        arena.reset();
        REQUIRE(destroyed_order.size() == static_cast<size_t>(kCount));
        for (int i = 0; i < kCount; ++i) {
            CHECK(destroyed_order[static_cast<size_t>(i)] == (kCount - 1 - i));
        }
    }
}

TEST_CASE("Affine2D, Rect and Color numerical boundary invariants", "[core][math][hardened]") {
    SECTION("Singular Affine2D inverse falls back safely without NaN or Inf") {
        const Affine2D singular = Affine2D::scale(0.0f, 5.0f);
        const Affine2D inv = singular.inverse();
        CHECK(inv.is_identity());
        const Vec2 p = inv.apply({12.0f, -8.0f});
        CHECK(std::isfinite(p.x));
        CHECK(std::isfinite(p.y));
    }

    SECTION("Affine2D rotation_around composed with inverse round-trips points accurately") {
        const Vec2 pivot{140.0f, 95.0f};
        const Affine2D rot = Affine2D::rotation_around(1.2345f, pivot);
        const Affine2D inv = rot.inverse();
        const Affine2D composed = rot.then(inv);
        CHECK(composed.is_identity());

        const Vec2 sample{310.5f, -42.25f};
        const Vec2 back = inv.apply(rot.apply(sample));
        CHECK_NEAR(back.x, sample.x, 1e-3f);
        CHECK_NEAR(back.y, sample.y, 1e-3f);

        const Affine2D rot90 = Affine2D::rotation(3.14159265f * 0.5f);
        const Rect aabb = rot90.apply_aabb({0.0f, 0.0f, 100.0f, 40.0f});
        CHECK_NEAR(aabb.w, 40.0f, 1e-3f);
        CHECK_NEAR(aabb.h, 100.0f, 1e-3f);
        CHECK(rot90.apply_aabb({10.0f, 10.0f, 0.0f, 20.0f}).empty());
    }

    SECTION("Rect::intersect handles touching edges, disjoint regions and negative sizes") {
        const Rect a{10.0f, 20.0f, 50.0f, 30.0f};
        const Rect touching_right{60.0f, 20.0f, 20.0f, 30.0f};
        CHECK(a.intersect(touching_right).empty());
        CHECK(!a.contains({60.0f, 30.0f}));
        CHECK(a.contains({10.0f, 20.0f}));

        const Rect neg{15.0f, 25.0f, -5.0f, 10.0f};
        CHECK(neg.empty());
        CHECK(a.intersect(neg).empty());
    }

    SECTION("Color clamping and negative/wrapped HSLA hue angles") {
        const Color out_of_range{-1.5f, 0.5f, 4.2f, 2.0f};
        const uint32_t packed = out_of_range.to_rgba8();
        CHECK((packed & 0xFFu) == 0u);
        CHECK(((packed >> 8) & 0xFFu) == 128u);
        CHECK(((packed >> 16) & 0xFFu) == 255u);
        CHECK(((packed >> 24) & 0xFFu) == 255u);

        const Color c_pos = hsla(240.0f, 0.8f, 0.5f, 1.0f);
        const Color c_neg = hsla(-120.0f, 0.8f, 0.5f, 1.0f);
        const Color c_wrap = hsla(600.0f, 0.8f, 0.5f, 1.0f);
        CHECK(c_pos.to_rgba8() == c_neg.to_rgba8());
        CHECK(c_pos.to_rgba8() == c_wrap.to_rgba8());
    }
}

TEST_CASE("EntityStore re-entrant cancellation/destruction and StateStore GC grace frames", "[core][state][hardened]") {
    SoftwareBackend backend;
    backend.resize(128, 128);
    HeadlessWindow win(backend);

    struct CounterModel {
        int value = 0;
    };
    struct PingEvent {
        int seq = 0;
    };

    SECTION("Cancelling sibling observer during notify prevents sibling from firing in same cycle") {
        EntityStore store;
        auto ent = store.create<CounterModel>(CounterModel{1});
        int obs1_hits = 0;
        int obs2_hits = 0;
        Subscription sub2;
        Subscription sub1 = store.observe<CounterModel>(ent, [&](const CounterModel&, Window&) {
            ++obs1_hits;
            sub2.cancel();
        });
        sub2 = store.observe<CounterModel>(ent, [&](const CounterModel&, Window&) {
            ++obs2_hits;
        });

        CHECK(store.update<CounterModel>(ent, win, [](CounterModel& m) { m.value = 2; }));
        CHECK(obs1_hits == 1);
        CHECK(obs2_hits == 0);
    }

    SECTION("Self-cancelling event listener during emit fires exactly once") {
        EntityStore store;
        auto ent = store.create<CounterModel>(CounterModel{10});
        int hits = 0;
        Subscription self_sub;
        self_sub = store.subscribe<CounterModel, PingEvent>(ent, [&](const CounterModel& m, const PingEvent& ev, Window&) {
            CHECK(m.value == 10);
            CHECK(ev.seq == 1);
            ++hits;
            self_sub.cancel();
        });

        CHECK(store.emit(ent, win, PingEvent{1}));
        CHECK(store.emit(ent, win, PingEvent{2}));
        CHECK(hits == 1);
    }

    SECTION("Destroying entity inside observer callback keeps payload pinned and halts remaining observers") {
        EntityStore store;
        auto ent = store.create<CounterModel>(CounterModel{77});
        auto weak = store.downgrade(ent);
        int first_seen_value = 0;
        int second_hits = 0;

        Subscription sub1 = store.observe<CounterModel>(ent, [&](const CounterModel& m, Window&) {
            CHECK(store.destroy(ent));
            // `m` remains pinned by shared_ptr for the duration of the callback.
            first_seen_value = m.value;
        });
        Subscription sub2 = store.observe<CounterModel>(ent, [&](const CounterModel&, Window&) {
            ++second_hits;
        });

        CHECK(store.notify(ent, win));
        CHECK(first_seen_value == 77);
        CHECK(second_hits == 0);
        CHECK(!store.is_alive(ent));
        CHECK(weak.expired());
    }

    SECTION("Type-mismatched Entity handle is rejected across all operations") {
        EntityStore store;
        Entity<int> real = store.create<int>(99);
        Entity<double> forged{real.id, real.generation};

        CHECK(store.read(forged) == nullptr);
        CHECK(store.get_mutable(forged) == nullptr);
        CHECK(!store.update(forged, win, [](double& v) { v = 1.0; }));
        CHECK(!store.notify(forged, win));
        CHECK(store.downgrade(forged).expired());
        CHECK(!store.destroy(forged));
        CHECK(store.is_alive(real));
    }

    SECTION("StateStore GC grace frames retain untouched ephemeral slots for N frames only") {
        StateStore states;
        states.set_gc_grace_frames(2);

        states.begin_frame();
        states.get_or_init<int>(1001, 55, false);
        states.get_or_init<int>(1002, 88, true); // persisted
        states.end_frame();
        CHECK(states.size() == 2);

        // 2 untouched frames within grace window -> still alive
        for (int f = 0; f < 2; ++f) {
            states.begin_frame();
            states.end_frame();
            CHECK(states.size() == 2);
        }

        // 3rd untouched frame exceeds grace_frames_ (2) -> ephemeral slot swept, persisted kept
        states.begin_frame();
        states.end_frame();
        CHECK(states.size() == 1);
        CHECK(states.get_or_init<int>(1002, 0, true) == 88);
    }
}

TEST_CASE("Flexbox degenerate viewports, CSS min-over-max precedence and zero-child justify", "[layout][flexbox][hardened]") {
    SECTION("Zero viewport and oversized padding produce finite non-negative bounds") {
        LayoutTree tree;
        FlexStyle root_s{};
        root_s.width = Length::percent(100.0f);
        root_s.height = Length::percent(100.0f);
        root_s.padding = Edges::all(50.0f);
        root_s.justify_content = JustifyContent::SpaceBetween;
        auto root = tree.add_node(root_s);

        FlexStyle child_s{};
        child_s.flex_grow = 1.0f;
        child_s.height = Length::px(20.0f);
        auto child = tree.add_node(child_s, root);

        tree.compute(root, {0.0f, 0.0f});
        const Rect rb = tree.bounds(root);
        const Rect cb = tree.bounds(child);
        CHECK(std::isfinite(rb.w));
        CHECK(std::isfinite(rb.h));
        CHECK(std::isfinite(cb.x));
        CHECK(std::isfinite(cb.w));
        CHECK(cb.w >= 0.0f);
    }

    SECTION("Single-child SpaceBetween and SpaceAround never divide by zero") {
        for (auto mode : {JustifyContent::SpaceBetween, JustifyContent::SpaceAround}) {
            LayoutTree tree;
            FlexStyle root_s{};
            root_s.direction = FlexDirection::Row;
            root_s.width = Length::px(300.0f);
            root_s.height = Length::px(60.0f);
            root_s.justify_content = mode;
            auto root = tree.add_node(root_s);

            FlexStyle only_s{};
            only_s.width = Length::px(80.0f);
            only_s.height = Length::px(30.0f);
            auto only = tree.add_node(only_s, root);

            tree.compute(root, {300.0f, 60.0f});
            const Rect b = tree.bounds(only);
            CHECK(std::isfinite(b.x));
            CHECK_NEAR(b.w, 80.0f, 0.01f);
        }
    }

    SECTION("min_width overrides smaller max_width and flex_shrink=0 prevents compression") {
        LayoutTree tree;
        FlexStyle root_s{};
        root_s.direction = FlexDirection::Row;
        root_s.width = Length::px(150.0f);
        root_s.height = Length::px(50.0f);
        auto root = tree.add_node(root_s);

        FlexStyle rigid_s{};
        rigid_s.width = Length::px(100.0f);
        rigid_s.min_width = 180.0f;
        rigid_s.max_width = 120.0f; // min_width (180) must take precedence over max_width (120)
        rigid_s.flex_shrink = 0.0f;
        rigid_s.height = Length::px(40.0f);
        auto rigid = tree.add_node(rigid_s, root);

        FlexStyle second_s{};
        second_s.width = Length::px(90.0f);
        second_s.flex_shrink = 0.0f;
        second_s.height = Length::px(40.0f);
        auto second = tree.add_node(second_s, root);

        tree.compute(root, {150.0f, 50.0f});
        CHECK_NEAR(tree.bounds(rigid).w, 180.0f, 0.01f);
        CHECK_NEAR(tree.bounds(second).w, 90.0f, 0.01f);
        CHECK_NEAR(tree.bounds(second).x, 180.0f, 0.01f);
    }
}

TEST_CASE("TextShaper and TextLayout malformed UTF-8 resilience and out-of-bounds hit-testing", "[text][utf8][hardened]") {
    SoftwareBackend backend;
    backend.resize(256, 128);
    MockFontRasterizer rast;
    GlyphCache cache(rast, backend, 256, 4);
    FontKey font{"Inter", 14.0f, false};

    SECTION("Malformed, truncated, overlong and surrogate UTF-8 sequences never read out-of-bounds") {
        const std::string bad_inputs[] = {
            std::string("\xC3", 1),                         // truncated 2-byte
            std::string("\xE2\x82", 2),                     // truncated 3-byte
            std::string("\xF0\x9F\x98", 3),                 // truncated 4-byte
            std::string("\x80\xBF\xFE\xFF", 4),             // bare continuations + invalid lead bytes
            std::string("A\xC0\xAF" "B", 4),                // overlong '/'
            std::string("X\xED\xA0\x80Y", 5),               // UTF-16 high surrogate
            std::string("ok\x00tail", 7),                   // embedded NUL
        };

        for (const auto& s : bad_inputs) {
            TextLayout layout = cache.layout_text(s, font, 1.0f);
            size_t prev_start = 0;
            for (const auto& cl : layout.clusters) {
                CHECK(cl.byte_start >= prev_start);
                CHECK(cl.byte_start <= cl.byte_end);
                CHECK(cl.byte_end <= s.size());
                prev_start = cl.byte_start;
            }
            const size_t idx_neg = layout.character_index_for_point({-200.0f, -50.0f});
            const size_t idx_far = layout.character_index_for_point({50000.0f, 50000.0f});
            CHECK(idx_neg == 0u);
            CHECK(idx_far <= s.size());
        }
    }

    SECTION("Empty text, reversed range endpoints and extreme caret indices remain well-behaved") {
        TextLayout empty_layout = cache.layout_text("", font, 1.0f);
        CHECK(empty_layout.character_index_for_point({0.0f, 0.0f}) == 0u);
        CHECK(!empty_layout.glyph_index_at_point({5.0f, 5.0f}).has_value());
        CHECK(empty_layout.caret_rect_for_index(999u).h > 0.0f);

        TextLayout multi = cache.layout_text("Alpha\nBeta\nGamma", font, 1.0f);
        CHECK(multi.line_count == 3);
        const Rect fwd = multi.bounds_for_range(2, 12);
        const Rect rev = multi.bounds_for_range(12, 2);
        CHECK_NEAR(fwd.x, rev.x, 0.01f);
        CHECK_NEAR(fwd.y, rev.y, 0.01f);
        CHECK_NEAR(fwd.w, rev.w, 0.01f);
        CHECK_NEAR(fwd.h, rev.h, 0.01f);
    }
}

TEST_CASE("ContextPredicate parser resilience, boolean precedence and chord timeout reset", "[input][keymap][hardened]") {
    SoftwareBackend backend;
    backend.resize(128, 128);
    HeadlessWindow win(backend);

    SECTION("Malformed predicate syntax marks predicate and KeyBinding invalid") {
        CHECK(!ContextPredicate("(Workspace && Canvas").valid());
        CHECK(!ContextPredicate("Workspace &&").valid());
        CHECK(!ContextPredicate("|| Canvas").valid());
        CHECK(!ContextPredicate("()").valid());
        CHECK(!KeyBinding("ctrl-k", "editor.cut", "(Broken &&").valid());
    }

    SECTION("Boolean operator precedence: NOT > AND > OR") {
        const KeyContext stack[] = {
            KeyContext("A"),
        };
        // `A || B && C` parses as `A || (B && C)` -> true when only A is active.
        // `(A || B) && C` -> false when C is absent.
        CHECK(ContextPredicate("A || B && C").matches(stack));
        CHECK(!ContextPredicate("(A || B) && C").matches(stack));
        CHECK(ContextPredicate("A && !B").matches(stack));
        CHECK(!ContextPredicate("!(A && !B)").matches(stack));
    }

    SECTION("Multi-chord timeout expires stale prefix and Escape cancels active prefix") {
        ActionRegistry reg;
        reg.set_chord_timeout_ms(15);
        int chord_fired = 0;
        int single_b_fired = 0;
        reg.on_action("git.branch", [&](Window&) { ++chord_fired; });
        reg.on_action("tool.brush", [&](Window&) { ++single_b_fired; });
        reg.bind_key(KeyBinding("ctrl-k b", "git.branch"));
        reg.bind_key(KeyBinding("b", "tool.brush"));

        KeyEvent ctrl_k{};
        ctrl_k.key_code = 'K';
        ctrl_k.pressed = true;
        ctrl_k.mods.ctrl = true;

        KeyEvent key_b{};
        key_b.key_code = 'B';
        key_b.pressed = true;

        // Let the prefix expire -> pressing 'B' should match single-chord `tool.brush` instead of failing silently.
        CHECK(reg.match_key(ctrl_k, win).status == KeyMatchStatus::Pending);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        CHECK(reg.match_key(key_b, win).status == KeyMatchStatus::Dispatched);
        CHECK(chord_fired == 0);
        CHECK(single_b_fired == 1);

        // Start prefix again, then press Escape -> explicitly cancelled.
        CHECK(reg.match_key(ctrl_k, win).status == KeyMatchStatus::Pending);
        KeyEvent esc{};
        esc.key_code = key::Escape;
        esc.pressed = true;
        CHECK(reg.match_key(esc, win).status == KeyMatchStatus::Cancelled);
        CHECK(!reg.has_pending_chords());
    }
}

TEST_CASE("SoftwareBackend out-of-bounds primitive clipping and Concurrent Executor stress", "[gfx][async][hardened]") {
    SECTION("Partially negative and completely out-of-viewport primitives never write out of bounds") {
        SoftwareBackend backend;
        backend.resize(32, 32);

        Scene sc;
        sc.clear({0, 0, 32, 32});
        // Partially overlapping top-left corner (-16, -16) -> [0..16, 0..16)
        sc.paint_quad({{-16.0f, -16.0f, 32.0f, 32.0f}, rgb(0xFF0000), Color::transparent(),
                       GradientDirection::None, rgb(0xFFFFFF), 2.0f, Corners::all(6.0f), false});
        // Completely off-screen quads in all 4 directions
        sc.paint_quad({{-200.0f, -200.0f, 40.0f, 40.0f}, rgb(0x00FF00)});
        sc.paint_quad({{200.0f, 200.0f, 40.0f, 40.0f}, rgb(0x00FF00)});
        // Disjoint nested clips -> zero pixels painted
        sc.push_clip({0.0f, 0.0f, 10.0f, 10.0f});
        sc.push_clip({20.0f, 20.0f, 10.0f, 10.0f});
        sc.paint_quad({{0.0f, 0.0f, 32.0f, 32.0f}, rgb(0x0000FF)});
        sc.pop_clip();
        sc.pop_clip();

        backend.render(sc, rgb(0x101010), 1.0f);
        CHECK(backend.pixel_bgra(24, 24) == 0xFF101010u);
        CHECK(backend.pixel_bgra(4, 4) != 0xFF101010u);
    }

    SECTION("DedicatedExecutor strict FIFO ordering and concurrent AsyncWindowContext teardown race") {
        DedicatedExecutor serial;
        auto order_log = std::make_shared<std::vector<int>>();
        std::vector<Task<void>> tasks;
        tasks.reserve(120);
        for (int i = 0; i < 120; ++i) {
            tasks.push_back(serial.spawn([order_log, i](const CancelToken&) {
                order_log->push_back(i);
            }));
        }
        for (auto& t : tasks) t.wait();
        REQUIRE(order_log->size() == 120u);
        for (int i = 0; i < 120; ++i) {
            CHECK((*order_log)[static_cast<size_t>(i)] == i);
        }

        // Concurrent AsyncWindowContext posts racing against Window destruction across repeated cycles
        BackgroundExecutor pool(4);
        SoftwareBackend backend;
        backend.resize(64, 64);
        for (int cycle = 0; cycle < 32; ++cycle) {
            auto win = std::make_unique<HeadlessWindow>(backend);
            Entity<int> model = win->create_entity<int>(0);
            WeakEntity<int> weak_model = win->downgrade_entity(model);
            AsyncWindowContext async_cx = win->async_context();

            std::vector<Task<int>> racers;
            racers.reserve(48);
            for (int i = 0; i < 48; ++i) {
                racers.push_back(pool.spawn([async_cx, weak_model, i](const CancelToken& tok) mutable -> int {
                    if (tok.is_cancelled()) return -1;
                    async_cx.update_entity<int>(weak_model, [i](int& v) { v += i; });
                    return i;
                }));
            }
            // Cancel every odd task while destroying the window midway
            for (size_t i = 1; i < racers.size(); i += 2) {
                racers[i].cancel();
            }
            win->drain_ui_tasks();
            win.reset();
            CHECK(!async_cx.is_alive());

            for (auto& r : racers) {
                (void)r.wait();
            }
        }
    }
}
