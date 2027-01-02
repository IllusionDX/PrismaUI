#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

namespace {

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

} // namespace

TEST_CASE("String IDs, hover style closures, focus and click dispatch", "[ui][div][interaction]") {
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
    CHECK(hb->aria_label() == "Increment");
    CHECK(hb->tab_stop);

    // Tab focus traversal cycles between btn-inc and btn-reset
    CHECK(hitboxes.next_focus_id(element_id("btn-inc"), false) == element_id("btn-reset"));
    CHECK(hitboxes.next_focus_id(element_id("btn-reset"), false) == element_id("btn-inc"));
    CHECK(hitboxes.next_focus_id(element_id("btn-inc"), true) == element_id("btn-reset"));

    // Click handler fires cleanly
    ClickEvent ce{{20, 20}, {}, false};
    hb->callbacks().on_click(ce, win);
    CHECK(clicks == 1);

    // Paint verifies hover closure applied #4080FF background to btn-inc
    Scene scene;
    scene.clear({0, 0, 200, 80});
    PaintContext paint_cx{layout, backend.gpu(), 1.0f, {20, 20}, 0.016f, nullptr, &cache};
    root.paint(layout.bounds(root_id), scene, paint_cx);
    backend.render(scene, rgb(0x141414), 1.0f);
    CHECK(backend.pixel_bgra(70, 35) == 0xFF4080FFu);
}

TEST_CASE("Scroll offset clipping and Hitbox primitive", "[ui][scroll][hitbox]") {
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
        REQUIRE(h0 != nullptr);
        CHECK(h0->id == 1000ull);
        CHECK(hitboxes.find_by_id(1005ull) == nullptr);

        // Wheel over Row 0 bubbles to scroll container ("list")
        const Hitbox* wheel_target = hitboxes.top_wheel_hit({50, 15});
        REQUIRE(wheel_target != nullptr);
        CHECK(wheel_target->id == element_id("list"));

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
        REQUIRE(h5 != nullptr);
        CHECK(h5->id == 1005ull);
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

TEST_CASE("C++20 RetainedView subtree memoization, zero-copy GPU canvas and SharedGpuDevice", "[ui][retained_view][gpu]") {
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
        REQUIRE(p1.first == 15);
        CHECK(p1.second == 91);

        win.state_store().begin_frame();
        auto p2 = callsite_helper();
        win.state_store().end_frame();
        REQUIRE(p2.first == 20);
        CHECK(p2.second == 92);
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
        REQUIRE(hdr_tex.valid());
        CHECK(hdr_tex.format == TextureFormat::Rgba16Float);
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
        REQUIRE(imp_tex.valid());
        CHECK(imp_tex.imported);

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
        REQUIRE(tool_ptr);
        REQUIRE(canvas_ptr);
        CHECK(layers_ptr);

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
        REQUIRE(tool_ptr->render_count() == 1);
        REQUIRE(tool_ptr->layout_count() == 1);
        CHECK(tool_ptr->paint_count() == 1);
        REQUIRE(layers_ptr->render_count() == 1);
        REQUIRE(layers_ptr->layout_count() == 1);
        CHECK(layers_ptr->paint_count() == 1);
        REQUIRE(canvas_ptr->render_count() == 1);
        REQUIRE(canvas_ptr->layout_count() == 1);
        CHECK(canvas_ptr->paint_count() == 1);
        CHECK(canvas_ptr->pre_pass_runs == 1);

        const uint64_t vp_id = element_id("external-swapchain-host");
        REQUIRE(win.child_surfaces_.count(vp_id) == 1);
        CHECK(win.child_surfaces_[vp_id].visible);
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

        REQUIRE(tool_ptr->render_count() == 1);
        REQUIRE(tool_ptr->layout_count() == 1);
        CHECK(tool_ptr->paint_count() == 1);
        REQUIRE(layers_ptr->render_count() == 1);
        REQUIRE(layers_ptr->layout_count() == 1);
        CHECK(layers_ptr->paint_count() == 1);
        REQUIRE(canvas_ptr->render_count() == 1);
        REQUIRE(canvas_ptr->layout_count() == 1);
        CHECK(canvas_ptr->paint_count() == 41);
        CHECK(canvas_ptr->pre_pass_runs == 41);

        // Retained state inside `RetainedLayerPanelView` stayed alive across 40 skipped renders despite `grace_frames == 0`
        CHECK(win.use_state<int>("retained-layer-selected", 0) == 2);

        // Verify left half of canvas sampled `Rgba16Float` (R=1.0 -> ~255, G=0.5 -> ~128) and right half drew final red stroke
        uint32_t hdr_sample = main_soft.pixel_bgra(60, 40);
        CHECK(((hdr_sample >> 16) & 0xFFu) > 245);
        CHECK(std::abs(static_cast<int>((hdr_sample >> 8) & 0xFFu) - 128) <= 3);
        uint32_t stroke_sample = main_soft.pixel_bgra(125, 40);
        REQUIRE(((stroke_sample >> 16) & 0xFFu) > 220);
        CHECK(((stroke_sample >> 8) & 0xFFu) < 90);

        // Mutating `layers_ent` rebuilds ONLY `RetainedLayerPanelView`; `StaticToolDockView` stays at 1
        win.update_entity(layers_ent, [](LayerStackModel& m) { m.layer_count = 5; });
        run_studio_frame(false);
        REQUIRE(layers_ptr->render_count() == 2);
        REQUIRE(layers_ptr->layout_count() == 2);
        CHECK(layers_ptr->paint_count() == 2);
        REQUIRE(tool_ptr->render_count() == 1);
        REQUIRE(tool_ptr->layout_count() == 1);
        CHECK(tool_ptr->paint_count() == 1);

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
            REQUIRE(((f_hdr >> 16) & 0xFFu) > 245);
            CHECK(std::abs(static_cast<int>((f_hdr >> 8) & 0xFFu) - 128) <= 3);
            REQUIRE((f_imp & 0xFFu) > 245);
            CHECK(((f_imp >> 16) & 0xFFu) == 0); // BGRA blue=255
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
            REQUIRE(shared_vk != nullptr);
            CHECK(shared_vk->backend_kind() == GpuBackendKind::Vulkan);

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
            REQUIRE(vk_imported.valid());
            CHECK(vk_imported.imported);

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
            REQUIRE(main_rgba[moff + 0] > 245);
            CHECK(std::abs(static_cast<int>(main_rgba[moff + 1]) - 128) <= 4);

            vk_main.destroy_texture(vk_hdr_tex);
        }
    }
#endif
}

TEST_CASE("Desktop primitives: timers, close veto, clipboard image and popup menus", "[ui][desktop][window]") {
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
    opts.visible = false;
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
    CHECK(!IsWindowVisible(hwnd));
    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    CHECK(close_attempts == 1);
    CHECK(surf.is_open());

    // Event-loop timers: one-shot timeout + repeating interval + cancel
    int timeout_hits = 0;
    int interval_hits = 0;
    TimerId t1 = w->set_timeout(5, [&](Window&) { ++timeout_hits; });
    TimerId t2 = w->set_interval(5, [&](Window&) { ++interval_hits; });
    REQUIRE(t1 != 0);
    REQUIRE(t2 != 0);
    CHECK(t1 != t2);
    REQUIRE(surf.next_timer_wait_ms() >= 0);
    CHECK(surf.next_timer_wait_ms() <= 10);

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
        REQUIRE(img_out.has_value());
        CHECK(img_out->valid());
        if (img_out.has_value() && img_out->valid()) {
            REQUIRE(img_out->width == 4);
            CHECK(img_out->height == 2);
            REQUIRE(img_out->rgba8[0] == 255);
            REQUIRE(img_out->rgba8[1] == 0);
            REQUIRE(img_out->rgba8[2] == 0);
            CHECK(img_out->rgba8[3] == 255);
            REQUIRE(img_out->rgba8[4] == 0);
            REQUIRE(img_out->rgba8[5] == 255);
            CHECK(img_out->rgba8[6] == 0);
            REQUIRE(img_out->rgba8[12] == 255);
            REQUIRE(img_out->rgba8[13] == 255);
            REQUIRE(img_out->rgba8[14] == 0);
            CHECK(img_out->rgba8[15] == 128);
            REQUIRE(img_out->rgba8[28] == 100);
            REQUIRE(img_out->rgba8[29] == 110);
            REQUIRE(img_out->rgba8[30] == 120);
            CHECK(img_out->rgba8[31] == 200);
        }
    }

    // Allow close now
    allow_close = true;
    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    CHECK(close_attempts == 2);
    CHECK(!surf.is_open());
#endif
}

TEST_CASE("RetainedView prepaint delivers window-space bounds matching mouse events across panel moves", "[ui][retained_view]") {
    using namespace prismaui;

    struct PickWidgetView final : public RetainedView {
        Rect last_prepaint_bounds{};
        Vec2 last_local_pick{-1.0f, -1.0f};
        int hits = 0;

        ElementPtr render(Window&) override {
            const uint64_t hid = element_id("retained-pick-canvas");
            return div().size_full().p(10.0f).child(
                canvas(
                    [this, hid](Rect b, Window&, PrepaintContext& cx) {
                        last_prepaint_bounds = b;
                        Hitbox hb{};
                        hb.id = hid;
                        hb.bounds = b.intersect(cx.clip_rect);
                        auto& cb = hb.ensure_callbacks();
                        cb.on_mouse_down = [this, b](MouseDownEvent& ev) {
                            if (b.contains(ev.position)) {
                                last_local_pick = {ev.position.x - b.x, ev.position.y - b.y};
                                ++hits;
                                ev.handled = true;
                            }
                        };
                        cx.hitboxes.insert(std::move(hb));
                    },
                    nullptr
                ).size_full()
            ).into_any();
        }
    };

    SoftwareBackend soft;
    soft.resize(600, 400);
    HeadlessWindow win(soft.gpu());
    auto view_h = win.create_view<PickWidgetView>();
    auto* view = win.get_view(view_h);
    REQUIRE(view != nullptr);

    auto run_frame = [&](float panel_x, float panel_y, HitboxRegistry& out_hb) {
        out_hb.clear();
        LayoutTree layout;
        DeferredOverlayQueue deferred;
        Scene scene;
        auto root = div().w(600).h(400).child(
            div().absolute().left(panel_x).top(panel_y).w(200).h(150).child(
                win.retained_view(view_h).size_full()
            )
        ).into_any();
        LayoutContext lcx{layout};
        LayoutNodeId rid = root->request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {600.0f, 400.0f});
        PrepaintContext pcx{layout, out_hb, {0.0f, 0.0f}, 0, 0, false,
                            {0.0f, 0.0f, 600.0f, 400.0f}, {0.0f, 0.0f},
                            nullptr, 1.0f, 0, {}, &deferred, {0.0f, 0.0f, 600.0f, 400.0f}};
        root->prepaint(layout.bounds(rid), win, pcx);
        PaintContext paint_cx{layout, soft.gpu()};
        paint_cx.hitboxes = &out_hb;
        paint_cx.deferred_queue = &deferred;
        root->paint(layout.bounds(rid), scene, paint_cx);
    };

    // Panel docked on the right at (320, 80); inner canvas is inset by 10 px -> (330, 90, 180, 130).
    HitboxRegistry hb1;
    run_frame(320.0f, 80.0f, hb1);
    CHECK_NEAR(view->last_prepaint_bounds.x, 330.0f, 0.01f);
    CHECK_NEAR(view->last_prepaint_bounds.y, 90.0f, 0.01f);
    CHECK_NEAR(view->last_prepaint_bounds.w, 180.0f, 0.01f);
    CHECK_NEAR(view->last_prepaint_bounds.h, 130.0f, 0.01f);

    const Hitbox* target1 = hb1.top_hit({375.0f, 140.0f});
    REQUIRE(target1 != nullptr);
    REQUIRE(target1->id == element_id("retained-pick-canvas"));
    MouseDownEvent down1{};
    down1.position = {375.0f, 140.0f};
    down1.button = MouseButton::Left;
    target1->callbacks().on_mouse_down(down1);
    CHECK(down1.handled);
    CHECK(view->hits == 1);
    CHECK_NEAR(view->last_local_pick.x, 45.0f, 0.01f);
    CHECK_NEAR(view->last_local_pick.y, 50.0f, 0.01f);

    // Move panel (e.g. dock splitter dragged) without invalidating subtree:
    // render/layout stay memoized (count == 1), while prepaint updates captured bounds to new origin.
    HitboxRegistry hb2;
    run_frame(140.0f, 120.0f, hb2);
    CHECK(view->render_count() == 1);
    CHECK(view->layout_count() == 1);
    CHECK_NEAR(view->last_prepaint_bounds.x, 150.0f, 0.01f);
    CHECK_NEAR(view->last_prepaint_bounds.y, 130.0f, 0.01f);

    const Hitbox* target2 = hb2.top_hit({200.0f, 170.0f});
    REQUIRE(target2 != nullptr);
    MouseDownEvent down2{};
    down2.position = {200.0f, 170.0f};
    down2.button = MouseButton::Left;
    target2->callbacks().on_mouse_down(down2);
    CHECK(down2.handled);
    CHECK(view->hits == 2);
    CHECK_NEAR(view->last_local_pick.x, 50.0f, 0.01f);
    CHECK_NEAR(view->last_local_pick.y, 40.0f, 0.01f);
}

TEST_CASE("RetainedView namespaces anonymous hitbox auto-IDs to prevent cross-tree hover collisions",
          "[ui][retained_view][hover]") {
    using namespace prismaui;

    struct AnonSwatchView final : public RetainedView {
        ElementPtr render(Window&) override {
            // Anonymous interactive child (no explicit `.id(...)`) inside a RetainedView.
            return div().size_full().p(10.0f).child(
                div().w(40).h(40).bg(rgb(0x111113)).hover_border(rgb(0xFFFFFF)).cursor_pointer()
            ).into_any();
        }
    };

    SoftwareBackend soft;
    soft.resize(400, 200);
    HeadlessWindow win(soft.gpu());
    auto v1 = win.create_view<AnonSwatchView>();
    auto v2 = win.create_view<AnonSwatchView>();

    // Outer anonymous container with hover/cursor so the root HitboxRegistry allocates auto-ID #1.
    auto run_hover_at = [&](Vec2 mouse_pos, HitboxRegistry& out_hb) {
        out_hb.clear();
        LayoutTree layout;
        DeferredOverlayQueue deferred;
        auto root = div().w(400).h(200).flex().flex_row()
            .bg(rgb(0x18181C)).hover_bg(rgb(0x1A1A20)) // Root anonymous auto-ID #1
            .child(div().w(120).h(120).child(win.retained_view(v1).size_full()))
            .child(div().w(120).h(120).child(win.retained_view(v2).size_full()))
            .into_any();
        LayoutContext lcx{layout};
        LayoutNodeId rid = root->request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {400.0f, 200.0f});
        PrepaintContext pcx{layout, out_hb, mouse_pos, 0, 0, false,
                            {0.0f, 0.0f, 400.0f, 200.0f}, {0.0f, 0.0f},
                            nullptr, 1.0f, 0, {}, &deferred, {0.0f, 0.0f, 400.0f, 200.0f}};
        root->prepaint(layout.bounds(rid), win, pcx);
        out_hb.resolve_hover(mouse_pos, 0);
    };

    // Hovering empty area of outer anonymous container (300, 100) must NOT hover v1's or v2's anonymous child.
    HitboxRegistry hb;
    run_hover_at({300.0f, 100.0f}, hb);
    const Hitbox* outer_hb = hb.top_hit({300.0f, 100.0f});
    const Hitbox* v1_swatch = hb.top_hit({25.0f, 25.0f});
    const Hitbox* v2_swatch = hb.top_hit({145.0f, 25.0f});
    REQUIRE(outer_hb != nullptr);
    REQUIRE(v1_swatch != nullptr);
    REQUIRE(v2_swatch != nullptr);
    CHECK(outer_hb->id != v1_swatch->id);
    CHECK(outer_hb->id != v2_swatch->id);
    CHECK(v1_swatch->id != v2_swatch->id);
    CHECK(hb.is_hovered(outer_hb->id));
    CHECK(!hb.is_hovered(v1_swatch->id));
    CHECK(!hb.is_hovered(v2_swatch->id));

    // Hovering v1's swatch must hover ONLY v1's swatch, not v2's swatch.
    run_hover_at({25.0f, 25.0f}, hb);
    CHECK(hb.is_hovered(v1_swatch->id));
    CHECK(!hb.is_hovered(v2_swatch->id));
}

#if defined(__linux__) && defined(PRISMAUI_HAS_X11)
#include "platform/x11_window.h"
#endif
#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)
#include "platform/wayland_window.h"
namespace prismaui {
struct WaylandWindowTestAccess {
    static void bind(WaylandWindow& w, wl_surface* surf, PlatformWindowCallbacks cbs) {
        w.surface_ = surf;
        w.cbs_ = std::move(cbs);
    }
    static void reset(WaylandWindow& w) {
        w.surface_ = nullptr;
        w.cbs_ = {};
    }
};
} // namespace prismaui
#endif

TEST_CASE("Pointer enter activates hover immediately and leave sentinel clears stuck hover",
          "[ui][hover][regression]") {
    using namespace prismaui;
    SoftwareBackend backend;
    backend.resize(240, 80);
    HeadlessWindow win(backend);
    MockFontRasterizer mock;
    GlyphCache cache(mock, backend.gpu(), 256);

    WindowOptions wopts{};
    wopts.width = 240;
    wopts.height = 80;
    wopts.visible = false;
    wopts.backend = PreferredBackend::Software;

    auto build_tree = [&]() {
        return div().size_full().flex().flex_row()
            .child(div().id("enter-btn-a").w(80).h(40).bg(rgb(0x202020)).hover_bg(rgb(0x4080FF)))
            .child(div().id("enter-btn-b").w(80).h(40).bg(rgb(0x202020)).hover_bg(rgb(0x4080FF)))
            .into_any();
    };

    UiSurface surf;
    if (!surf.create_standalone(wopts, [&](Window&) -> ElementPtr { return build_tree(); })) {
        SUCCEED("Headless platform window unavailable on this host");
        return;
    }

    auto eval_hover = [&]() {
        auto root = build_tree();
        LayoutTree layout;
        LayoutContext lcx{layout, &cache, 1.0f};
        auto rid = root->request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {240, 80});
        HitboxRegistry hb;
        const Vec2 pos = surf.window()->mouse_position();
        PrepaintContext pcx{layout, hb, pos, 0, 0, false};
        root->prepaint(layout.bounds(rid), win, pcx);
        hb.resolve_hover(pos, 0);
        return std::pair<bool, bool>{
            hb.is_hovered(element_id("enter-btn-a")),
            hb.is_hovered(element_id("enter-btn-b"))
        };
    };

    auto move = [&](Vec2 pos) {
        PointerEvent ev{};
        ev.pointer_id = 0;
        ev.pointer_type = PointerType::Mouse;
        ev.action = PointerAction::Move;
        ev.is_primary = true;
        ev.sample.position = pos;
        ev.coalesced.push_back(ev.sample);
        surf.dispatch_pointer_event(ev);
        surf.render_frame();
    };

    // Simulate direct pointer entry (zero delta, like EnterNotify / on_pointer_enter / mouseEntered:)
    move({40.0f, 20.0f});
    auto [a1, b1] = eval_hover();
    CHECK(a1);
    CHECK(!b1);

    // Simulate pointer leave sentinel (like LeaveNotify / on_pointer_leave / mouseExited:)
    move({-10000.0f, -10000.0f});
    auto [a2, b2] = eval_hover();
    CHECK(!a2);
    CHECK(!b2);

    // Direct re-entry onto btn-b activates hover immediately without extra motion
    move({120.0f, 20.0f});
    auto [a3, b3] = eval_hover();
    CHECK(!a3);
    CHECK(b3);
}

#if defined(__linux__) && defined(PRISMAUI_HAS_X11)
TEST_CASE("X11Window subscribes to Enter/Leave masks and handles EnterNotify/LeaveNotify cleanly",
          "[platform][x11][hover][regression]") {
    using namespace prismaui;
    X11Window win;
    int move_count = 0;
    Vec2 last_pos{};
    PlatformWindowCallbacks cbs{};
    cbs.on_mouse_move = [&](const MouseMoveEvent& ev) {
        ++move_count;
        last_pos = ev.position;
    };
    if (!win.create_toplevel("x11-hover-test", 200, 120, std::move(cbs))) {
        SUCCEED("No X11 DISPLAY available on this host");
        return;
    }

    // Both core X11 and XInput2 paths must keep EnterWindowMask | LeaveWindowMask active.
    XWindowAttributes attrs{};
    REQUIRE(XGetWindowAttributes(win.x11_display(), win.x11_window(), &attrs) != 0);
    CHECK((attrs.your_event_mask & EnterWindowMask) != 0);
    CHECK((attrs.your_event_mask & LeaveWindowMask) != 0);

    // Real EnterNotify activates hover at exact position.
    XEvent enter_ev{};
    enter_ev.xcrossing.type = EnterNotify;
    enter_ev.xcrossing.display = win.x11_display();
    enter_ev.xcrossing.window = win.x11_window();
    enter_ev.xcrossing.mode = NotifyNormal;
    enter_ev.xcrossing.detail = NotifyAncestor;
    enter_ev.xcrossing.x = 32;
    enter_ev.xcrossing.y = 14;
    XSendEvent(win.x11_display(), win.x11_window(), False, EnterWindowMask, &enter_ev);
    XFlush(win.x11_display());
    for (int i = 0; i < 10 && move_count < 1; ++i) win.pump_events();
    REQUIRE(move_count == 1);
    CHECK(last_pos.x == Catch::Approx(32.0f / win.dpi_scale()).margin(0.5f));
    CHECK(last_pos.y == Catch::Approx(14.0f / win.dpi_scale()).margin(0.5f));

    // Grab-induced LeaveNotify (button press / popup menu) must NOT clear hover.
    XEvent grab_leave{};
    grab_leave.xcrossing.type = LeaveNotify;
    grab_leave.xcrossing.display = win.x11_display();
    grab_leave.xcrossing.window = win.x11_window();
    grab_leave.xcrossing.mode = NotifyGrab;
    grab_leave.xcrossing.detail = NotifyAncestor;
    XSendEvent(win.x11_display(), win.x11_window(), False, LeaveWindowMask, &grab_leave);
    XFlush(win.x11_display());
    for (int i = 0; i < 5; ++i) win.pump_events();
    CHECK(move_count == 1);

    // Real LeaveNotify clears hover via the off-screen sentinel.
    XEvent leave_ev{};
    leave_ev.xcrossing.type = LeaveNotify;
    leave_ev.xcrossing.display = win.x11_display();
    leave_ev.xcrossing.window = win.x11_window();
    leave_ev.xcrossing.mode = NotifyNormal;
    leave_ev.xcrossing.detail = NotifyAncestor;
    XSendEvent(win.x11_display(), win.x11_window(), False, LeaveWindowMask, &leave_ev);
    XFlush(win.x11_display());
    for (int i = 0; i < 10 && move_count < 2; ++i) win.pump_events();
    REQUIRE(move_count == 2);
    CHECK(last_pos.x < -1000.0f);
    CHECK(last_pos.y < -1000.0f);

    win.close();
}
#endif

#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)
TEST_CASE("WaylandWindow dispatches MouseMoveEvent on pointer enter and clears hover on leave",
          "[platform][wayland][hover][regression]") {
    using namespace prismaui;
    WaylandWindow win;
    int move_count = 0;
    Vec2 last_pos{};
    Vec2 last_delta{99.0f, 99.0f};
    PlatformWindowCallbacks cbs{};
    cbs.on_mouse_move = [&](const MouseMoveEvent& ev) {
        ++move_count;
        last_pos = ev.position;
        last_delta = ev.delta;
    };
    auto* fake_surf = reinterpret_cast<wl_surface*>(static_cast<uintptr_t>(0x1));
    WaylandWindowTestAccess::bind(win, fake_surf, std::move(cbs));

    // Entering directly onto a control must dispatch MouseMoveEvent immediately with zero delta.
    win.on_pointer_enter(1, fake_surf, wl_fixed_from_double(42.5), wl_fixed_from_double(18.0));
    REQUIRE(move_count == 1);
    CHECK(last_pos.x == Catch::Approx(42.5f).margin(0.05f));
    CHECK(last_pos.y == Catch::Approx(18.0f).margin(0.05f));
    CHECK(last_delta.x == Catch::Approx(0.0f));
    CHECK(last_delta.y == Catch::Approx(0.0f));

    // Leaving the main surface must clear hover via the off-screen sentinel.
    win.on_pointer_leave(fake_surf);
    REQUIRE(move_count == 2);
    CHECK(last_pos.x < -1000.0f);
    CHECK(last_pos.y < -1000.0f);

    // Events for a foreign surface must be ignored.
    auto* other_surf = reinterpret_cast<wl_surface*>(static_cast<uintptr_t>(0x2));
    win.on_pointer_enter(2, other_surf, wl_fixed_from_double(10.0), wl_fixed_from_double(10.0));
    CHECK(move_count == 2);

    WaylandWindowTestAccess::reset(win);
}
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
TEST_CASE("Win32 HTMAXBUTTON forwards WM_NCMOUSEMOVE hover and clears on WM_NCMOUSELEAVE",
          "[platform][win32][hover][regression]") {
    using namespace prismaui;

    WindowOptions wopts{};
    wopts.width = 240;
    wopts.height = 80;
    wopts.visible = false;
    wopts.decorations = WindowDecorations::ClientSide;
    wopts.backend = PreferredBackend::Software;

    UiSurface surf;
    if (!surf.create_standalone(wopts, [&](Window&) -> ElementPtr {
            return div().size_full().flex().flex_row().justify_end()
                .child(div().id("win32-max-btn").w(40).h(32).bg(rgb(0x202020))
                           .window_control(WindowControlArea::Maximize)
                           .hover_bg(rgb(0x4080FF)))
                .into_any();
        })) {
        SUCCEED("Headless platform window unavailable on this host");
        return;
    }

    surf.render_frame();
    HWND hwnd = static_cast<HWND>(surf.window()->native_window_handle());
    REQUIRE(hwnd != nullptr);

    const float dpi = surf.window()->dpi_scale();
    POINT pt{static_cast<LONG>(220.0f * dpi), static_cast<LONG>(16.0f * dpi)};
    ClientToScreen(hwnd, &pt);
    const LPARAM lparam = MAKELPARAM(static_cast<short>(pt.x), static_cast<short>(pt.y));

    // Client-side Maximize control must still report HTMAXBUTTON for Windows 11 Snap Layouts.
    const LRESULT hit = SendMessageW(hwnd, WM_NCHITTEST, 0, lparam);
    CHECK(hit == HTMAXBUTTON);

    // WM_NCMOUSEMOVE with HTMAXBUTTON must update mouse_position() to the maximize button.
    SendMessageW(hwnd, WM_NCMOUSEMOVE, HTMAXBUTTON, lparam);
    const Vec2 pos_enter = surf.window()->mouse_position();
    CHECK(pos_enter.x == Catch::Approx(220.0f).margin(2.0f));
    CHECK(pos_enter.y == Catch::Approx(16.0f).margin(2.0f));

    // WM_NCMOUSELEAVE while the OS cursor is outside the hidden window must clear hover via sentinel.
    POINT cur{};
    RECT rc{};
    const bool cursor_inside = GetCursorPos(&cur) && ScreenToClient(hwnd, &cur) &&
                               GetClientRect(hwnd, &rc) && PtInRect(&rc, cur);
    SendMessageW(hwnd, WM_NCMOUSELEAVE, 0, 0);
    if (!cursor_inside) {
        const Vec2 pos_leave = surf.window()->mouse_position();
        CHECK(pos_leave.x < -1000.0f);
        CHECK(pos_leave.y < -1000.0f);
    }
}
#endif



