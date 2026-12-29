#include "test_helpers.h"

#include <filesystem>

using namespace prismaui;
using namespace prismaui::test_support;

namespace {

// 8x4 PNG RGBA: left 4x4 opaque red (255,0,0,255), right 4x4 semi-transparent green (0,200,0,128).
static constexpr uint8_t kTestPng8x4[85] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x08, 0x06, 0x00, 0x00, 0x00, 0xB3, 0xCD, 0x7E,
    0xF0, 0x00, 0x00, 0x00, 0x1C, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xFC, 0xCF, 0xC0, 0xF0,
    0x9F, 0x01, 0x09, 0x30, 0x9E, 0x60, 0x68, 0x44, 0xE6, 0x33, 0x31, 0x10, 0x00, 0x94, 0x2B, 0x00,
    0x00, 0x96, 0x93, 0x03, 0x50, 0x54, 0xBE, 0x70, 0xDD, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E,
    0x44, 0xAE, 0x42, 0x60, 0x82
};

// 8x8 baseline JPEG RGB: solid blue ~(16, 64, 240).
static constexpr uint8_t kTestJpeg8x8[632] = {
    0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02,
    0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x04, 0x03, 0x02, 0x02, 0x02, 0x02, 0x05, 0x04,
    0x04, 0x03, 0x04, 0x06, 0x05, 0x06, 0x06, 0x06, 0x05, 0x06, 0x06, 0x06, 0x07, 0x09, 0x08, 0x06,
    0x07, 0x09, 0x07, 0x06, 0x06, 0x08, 0x0B, 0x08, 0x09, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x06, 0x08,
    0x0B, 0x0C, 0x0B, 0x0A, 0x0C, 0x09, 0x0A, 0x0A, 0x0A, 0xFF, 0xDB, 0x00, 0x43, 0x01, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x05, 0x03, 0x03, 0x05, 0x0A, 0x07, 0x06, 0x07, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0xFF, 0xC0,
    0x00, 0x11, 0x08, 0x00, 0x08, 0x00, 0x08, 0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
    0x01, 0xFF, 0xC4, 0x00, 0x1F, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
    0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
    0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23,
    0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17,
    0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
    0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
    0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
    0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5,
    0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1,
    0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFF, 0xC4, 0x00, 0x1F, 0x01, 0x00, 0x03,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x11, 0x00,
    0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00,
    0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13,
    0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15,
    0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27,
    0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88,
    0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
    0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4,
    0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2,
    0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9,
    0xFA, 0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00, 0xF8,
    0x5E, 0xBF, 0xD8, 0x03, 0xF9, 0x9C, 0xFF, 0xD9
};

// 8x4 lossless VP8L WebP RGBA: left 4x4 opaque cyan (0,220,255,255), right 4x4 translucent magenta (200,0,200,128).
static constexpr uint8_t kTestWebpLossless8x4[42] = {
    0x52, 0x49, 0x46, 0x46, 0x22, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50, 0x56, 0x50, 0x38, 0x4C,
    0x16, 0x00, 0x00, 0x00, 0x2F, 0x07, 0xC0, 0x00, 0x10, 0x0F, 0x70, 0x12, 0xEE, 0x41, 0x7E, 0xF2,
    0xFF, 0x03, 0xFF, 0xA3, 0x05, 0x85, 0x8F, 0xE8, 0x7F, 0x00
};

} // namespace

TEST_CASE("PNG, JPEG and WebP magic detection, header probing and straight-RGBA8 decoding", "[gfx][image]") {
    REQUIRE(has_image_codecs());

    SECTION("Magic-byte format auto-detection and malformed input rejection") {
        CHECK(detect_image_format(kTestPng8x4) == ImageFormat::Png);
        CHECK(detect_image_format(kTestJpeg8x8) == ImageFormat::Jpeg);
        CHECK(detect_image_format(kTestWebpLossless8x4) == ImageFormat::Webp);

        const uint8_t garbage[12] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
        CHECK(detect_image_format(garbage) == ImageFormat::Auto);
        CHECK(!probe_image(garbage).ok());
        CHECK(!decode_image(garbage).ok());
        CHECK(!decode_image({}).ok());

        // Truncated PNG / WebP streams must fail gracefully without leaks or UB.
        CHECK(!decode_image(std::span<const uint8_t>(kTestPng8x4, 24)).ok());
        CHECK(!decode_image(std::span<const uint8_t>(kTestWebpLossless8x4, 18)).ok());

        // Max-dimension decompression guard rejects images above caller cap.
        CHECK(!probe_image(kTestPng8x4, ImageFormat::Auto, 4).ok());
        CHECK(!decode_image(kTestPng8x4, ImageFormat::Auto, 4).ok());
    }

    SECTION("PNG RGBA8 decode preserves straight-alpha color channels") {
        auto info_res = probe_image(kTestPng8x4);
        REQUIRE(info_res.ok());
        CHECK(info_res.value().width == 8);
        CHECK(info_res.value().height == 4);
        CHECK(info_res.value().format == ImageFormat::Png);
        CHECK(info_res.value().has_alpha);

        auto dec_res = decode_image(kTestPng8x4);
        REQUIRE(dec_res.ok());
        const DecodedImage& im = dec_res.value();
        REQUIRE(im.valid());
        CHECK(im.width == 8);
        CHECK(im.height == 4);

        // Pixel (1, 1) -> opaque red (255, 0, 0, 255)
        const uint8_t* p_left = im.rgba8.data() + (1 * 8 + 1) * 4;
        CHECK(p_left[0] == 255);
        CHECK(p_left[1] == 0);
        CHECK(p_left[2] == 0);
        CHECK(p_left[3] == 255);

        // Pixel (6, 2) -> straight-alpha green (0, 200, 0, 128)
        const uint8_t* p_right = im.rgba8.data() + (2 * 8 + 6) * 4;
        CHECK(p_right[0] == 0);
        CHECK(p_right[1] == 200);
        CHECK(p_right[2] == 0);
        CHECK(p_right[3] == 128);
    }

    SECTION("JPEG baseline RGB decode produces opaque RGBA8") {
        auto info_res = probe_image(kTestJpeg8x8);
        REQUIRE(info_res.ok());
        CHECK(info_res.value().width == 8);
        CHECK(info_res.value().height == 8);
        CHECK(info_res.value().format == ImageFormat::Jpeg);
        CHECK(!info_res.value().has_alpha);

        auto dec_res = decode_image(kTestJpeg8x8);
        REQUIRE(dec_res.ok());
        const DecodedImage& im = dec_res.value();
        REQUIRE(im.valid());
        const uint8_t* px = im.rgba8.data() + (4 * 8 + 4) * 4;
        CHECK(std::abs(static_cast<int>(px[0]) - 16) <= 6);
        CHECK(std::abs(static_cast<int>(px[1]) - 64) <= 6);
        CHECK(std::abs(static_cast<int>(px[2]) - 240) <= 6);
        CHECK(px[3] == 255);
    }

    SECTION("WebP lossless VP8L RGBA decode normalizes to straight-alpha RGBA8 and loads from disk") {
        auto info_res = probe_image(kTestWebpLossless8x4);
        REQUIRE(info_res.ok());
        CHECK(info_res.value().width == 8);
        CHECK(info_res.value().height == 4);
        CHECK(info_res.value().format == ImageFormat::Webp);
        CHECK(info_res.value().has_alpha);

        auto dec_res = decode_image(kTestWebpLossless8x4);
        REQUIRE(dec_res.ok());
        const DecodedImage& im = dec_res.value();
        REQUIRE(im.valid());

        const uint8_t* p_left = im.rgba8.data() + (1 * 8 + 1) * 4;
        CHECK(p_left[0] == 0);
        CHECK(p_left[1] == 220);
        CHECK(p_left[2] == 255);
        CHECK(p_left[3] == 255);

        // Straight-alpha translucent magenta ~(200, 0, 200, 128) after unpremultiplication
        const uint8_t* p_right = im.rgba8.data() + (2 * 8 + 6) * 4;
        CHECK(std::abs(static_cast<int>(p_right[0]) - 200) <= 2);
        CHECK(p_right[1] == 0);
        CHECK(std::abs(static_cast<int>(p_right[2]) - 200) <= 2);
        CHECK(p_right[3] == 128);

        // File-based probe + decode round-trip
        const auto tmp_path = std::filesystem::temp_directory_path() / "prismaui_test_asset_8x4.webp";
        {
            std::ofstream ofs(tmp_path, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(kTestWebpLossless8x4), sizeof(kTestWebpLossless8x4));
        }
        auto file_dec = decode_image_file(tmp_path.string());
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        REQUIRE(file_dec.ok());
        CHECK(file_dec.value().width == 8);
        CHECK(file_dec.value().height == 4);
    }
}

TEST_CASE("ImageCache bounded-byte LRU eviction, device-epoch reset and async decoding", "[gfx][image][cache][async]") {
    SoftwareBackend backend;
    backend.resize(128, 128);

    SECTION("Bounded-byte LRU evicts oldest untouched entry and honors touch promotion") {
        // Each 32x32 RGBA8 texture occupies 4096 bytes. Cap cache at 8192 bytes (2 textures max).
        ImageCache cache(backend.gpu(), 8192);
        std::vector<uint8_t> img_bytes(32u * 32u * 4u, 255u);

        auto va = cache.resolve_rgba8("tex_a", 32, 32, img_bytes);
        auto vb = cache.resolve_rgba8("tex_b", 32, 32, img_bytes);
        REQUIRE(va.ready());
        REQUIRE(vb.ready());
        CHECK(cache.entry_count() == 2u);
        CHECK(cache.resident_bytes() == 8192u);
        CHECK(cache.eviction_count() == 0u);

        // Touch `tex_a` so `tex_b` becomes the least-recently-used victim.
        REQUIRE(cache.find("tex_a").ready());

        auto vc = cache.resolve_rgba8("tex_c", 32, 32, img_bytes);
        REQUIRE(vc.ready());
        CHECK(cache.entry_count() == 2u);
        CHECK(cache.resident_bytes() == 8192u);
        CHECK(cache.eviction_count() == 1u);
        CHECK(cache.find("tex_a").ready());
        CHECK(!cache.find("tex_b").ready());
        CHECK(cache.find("tex_c").ready());

        // Dynamic budget shrink to 4096 bytes evicts `tex_a` (older than `tex_c`).
        cache.set_max_bytes(4096);
        CHECK(cache.entry_count() == 1u);
        CHECK(cache.resident_bytes() == 4096u);
        CHECK(!cache.find("tex_a").ready());
        CHECK(cache.find("tex_c").ready());

        // GPU device-epoch advance invalidates stale GPU texture handles cleanly.
        backend.gpu().set_device_epoch(backend.gpu().device_epoch() + 1u);
        CHECK(!cache.find("tex_c").ready());
        CHECK(cache.entry_count() == 0u);
        CHECK(cache.resident_bytes() == 0u);
    }

    SECTION("Non-blocking async decode shows placeholder first and uploads texture upon UI drain") {
        HeadlessWindow win(backend.gpu());
        LayoutTree layout;
        HitboxRegistry hb;
        Scene scene;

        auto build_ui = [&]() {
            return div().size(64, 64).bg(rgb(0x101010)).child(
                img("async_png", kTestPng8x4)
                    .size(64, 64)
                    .fit_fill()
                    .nearest(true)
                    .placeholder_bg(rgb(0x334455))
                    .async_decode(true)
            );
        };

        // Frame 1: triggers background decode; renders placeholder color `0x334455`.
        {
            auto root = build_ui();
            layout.clear();
            LayoutContext lcx{layout, nullptr, 1.0f, win.image_cache()};
            LayoutNodeId rid = root.request_layout(kInvalidLayoutNode, lcx);
            layout.compute(rid, {64, 64});

            hb.clear();
            PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 64, 64}};
            root.prepaint(layout.bounds(rid), win, pcx);

            scene.clear({0, 0, 64, 64});
            PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, &hb, nullptr, 0, nullptr, win.image_cache()};
            root.paint(layout.bounds(rid), scene, paint_cx);
            backend.render(scene, rgb(0x101010), 1.0f);
            CHECK(backend.pixel_bgra(8, 8) == 0xFF334455u);
        }

        // Wait briefly for BackgroundExecutor worker to post UI completion and drain mailbox.
        for (int attempt = 0; attempt < 100 && !win.image_cache()->find("async_png").ready(); ++attempt) {
            win.drain_ui_tasks();
            if (!win.image_cache()->find("async_png").ready()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        win.drain_ui_tasks();
        REQUIRE(win.image_cache()->find("async_png").ready());

        // Frame 2: cached GPU texture is live; left half renders pure opaque red `0xFFFF0000`.
        {
            auto root = build_ui();
            layout.clear();
            LayoutContext lcx{layout, nullptr, 1.0f, win.image_cache()};
            LayoutNodeId rid = root.request_layout(kInvalidLayoutNode, lcx);
            layout.compute(rid, {64, 64});

            hb.clear();
            PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 64, 64}};
            root.prepaint(layout.bounds(rid), win, pcx);

            scene.clear({0, 0, 64, 64});
            PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, &hb, nullptr, 0, nullptr, win.image_cache()};
            root.paint(layout.bounds(rid), scene, paint_cx);
            backend.render(scene, rgb(0x101010), 1.0f);
            CHECK(backend.pixel_bgra(8, 8) == 0xFFFF0000u);
        }
    }
}

TEST_CASE("ObjectFit modes, intrinsic aspect-ratio sizing and rounded img() rendering", "[ui][image][layout]") {
    SECTION("compute_object_fit exact bounds and UV cropping across Fill, Contain, Cover, ScaleDown, None") {
        const Rect box{10.0f, 20.0f, 100.0f, 100.0f};

        // 200x100 wide image (2:1) inside 100x100 square container:
        const auto contain = compute_object_fit(box, 200, 100, ObjectFit::Contain, {0.5f, 0.5f});
        REQUIRE(contain.visible);
        CHECK_NEAR(contain.dest_bounds.x, 10.0f, 1e-4f);
        CHECK_NEAR(contain.dest_bounds.y, 45.0f, 1e-4f);
        CHECK_NEAR(contain.dest_bounds.w, 100.0f, 1e-4f);
        CHECK_NEAR(contain.dest_bounds.h, 50.0f, 1e-4f);
        CHECK_NEAR(contain.uv_rect.w, 1.0f, 1e-4f);
        CHECK_NEAR(contain.uv_rect.h, 1.0f, 1e-4f);

        const auto cover = compute_object_fit(box, 200, 100, ObjectFit::Cover, {0.5f, 0.5f});
        REQUIRE(cover.visible);
        CHECK_NEAR(cover.dest_bounds.w, 100.0f, 1e-4f);
        CHECK_NEAR(cover.dest_bounds.h, 100.0f, 1e-4f);
        CHECK_NEAR(cover.uv_rect.x, 0.25f, 1e-4f);
        CHECK_NEAR(cover.uv_rect.w, 0.50f, 1e-4f);
        CHECK_NEAR(cover.uv_rect.y, 0.0f, 1e-4f);
        CHECK_NEAR(cover.uv_rect.h, 1.0f, 1e-4f);

        // ScaleDown on small 40x20 image acts like None (1:1 centered, no upscaling)
        const auto sd_small = compute_object_fit(box, 40, 20, ObjectFit::ScaleDown, {0.5f, 0.5f});
        CHECK_NEAR(sd_small.dest_bounds.x, 40.0f, 1e-4f);
        CHECK_NEAR(sd_small.dest_bounds.y, 60.0f, 1e-4f);
        CHECK_NEAR(sd_small.dest_bounds.w, 40.0f, 1e-4f);
        CHECK_NEAR(sd_small.dest_bounds.h, 20.0f, 1e-4f);

        // ScaleDown on oversized 200x100 image acts like Contain
        const auto sd_large = compute_object_fit(box, 200, 100, ObjectFit::ScaleDown, {0.5f, 0.5f});
        CHECK_NEAR(sd_large.dest_bounds.w, 100.0f, 1e-4f);
        CHECK_NEAR(sd_large.dest_bounds.h, 50.0f, 1e-4f);

        // None on oversized 200x50 image crops width in UV space while centering 50px height
        const auto none_mixed = compute_object_fit(box, 200, 50, ObjectFit::None, {1.0f, 0.0f});
        CHECK_NEAR(none_mixed.dest_bounds.x, 10.0f, 1e-4f);
        CHECK_NEAR(none_mixed.dest_bounds.y, 20.0f, 1e-4f);
        CHECK_NEAR(none_mixed.dest_bounds.w, 100.0f, 1e-4f);
        CHECK_NEAR(none_mixed.dest_bounds.h, 50.0f, 1e-4f);
        CHECK_NEAR(none_mixed.uv_rect.x, 0.5f, 1e-4f);
        CHECK_NEAR(none_mixed.uv_rect.w, 0.5f, 1e-4f);
    }

    SECTION("Declarative img() preserves intrinsic aspect ratio and clips rounded corners") {
        SoftwareBackend backend;
        backend.resize(100, 100);
        ImageCache cache(backend.gpu());

        // 8x4 (2:1) PNG given explicit width 80 -> auto height must resolve to 40
        LayoutTree layout;
        LayoutContext lcx{layout, nullptr, 1.0f, &cache};
        auto root = div().w(100).h(100).items_start().child(
            img("aspect_png", kTestPng8x4).w(80).fit_fill().nearest(true).rounded(16.0f)
        );
        LayoutNodeId rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {100, 100});

        // Child node is node 1
        const Rect img_bounds = layout.bounds(1);
        CHECK_NEAR(img_bounds.w, 80.0f, 1e-3f);
        CHECK_NEAR(img_bounds.h, 40.0f, 1e-3f);

        Scene scene;
        scene.clear({0, 0, 100, 100});
        PaintContext pcx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, nullptr, nullptr, 0, nullptr, &cache};
        root.paint(layout.bounds(rid), scene, pcx);
        backend.render(scene, rgb(0x101010), 1.0f);

        // Top-left corner pixel (0, 0) lies outside the 16px rounded clip -> background `0xFF101010`
        CHECK(backend.pixel_bgra(0, 0) == 0xFF101010u);
        // Interior left pixel (20, 20) -> opaque red `0xFFFF0000`
        CHECK(backend.pixel_bgra(20, 20) == 0xFFFF0000u);
    }
}

TEST_CASE("CubicBezier timing curves and analytical damped SpringAnimation regimes", "[core][animation]") {
    SECTION("CubicBezier boundary invariants, monotonicity and overshoot support") {
        const auto lin = CubicBezier::linear();
        for (int i = 0; i <= 10; ++i) {
            const float t = static_cast<float>(i) * 0.1f;
            CHECK_NEAR(lin.sample(t), t, 1e-5f);
        }

        const auto eio = CubicBezier::ease_in_out();
        CHECK_NEAR(eio.sample(0.0f), 0.0f, 1e-6f);
        CHECK_NEAR(eio.sample(0.5f), 0.5f, 1e-4f);
        CHECK_NEAR(eio.sample(1.0f), 1.0f, 1e-6f);
        float prev = 0.0f;
        for (int i = 1; i <= 20; ++i) {
            const float cur = eio.sample(static_cast<float>(i) / 20.0f);
            CHECK(cur >= prev - 1e-5f);
            prev = cur;
        }

        // Overshoot curve (`y1 = 1.56 > 1.0`) exceeds 1.0 mid-curve before landing at 1.0
        const auto back = CubicBezier::ease_out_back();
        CHECK(back.sample(0.65f) > 1.02f);
        CHECK_NEAR(back.sample(1.0f), 1.0f, 1e-6f);
    }

    SECTION("SpringAnimation underdamped overshoot, critical zero-overshoot and framerate invariance") {
        // 1) Underdamped (`bouncy`: zeta < 1) overshoots 100.0 before settling
        {
            SpringState st{0.0f, 0.0f};
            const auto cfg = SpringConfig::bouncy();
            CHECK(cfg.damping_ratio() < 1.0f);
            float max_val = 0.0f;
            bool active = true;
            int steps = 0;
            while (active && steps < 600) {
                active = false;
                const float v = step_spring(st, 100.0f, cfg, 1.0f / 120.0f, active);
                max_val = std::max(max_val, v);
                ++steps;
            }
            CHECK(max_val > 103.0f);
            CHECK(!active);
            CHECK_NEAR(st.value, 100.0f, 1e-4f);
            CHECK_NEAR(st.velocity, 0.0f, 1e-4f);
        }

        // 2) Critically damped (`zeta == 1`) converges monotonically with zero overshoot
        {
            SpringState st{0.0f, 0.0f};
            const auto cfg = SpringConfig::critically_damped(18.0f);
            CHECK_NEAR(cfg.damping_ratio(), 1.0f, 1e-4f);
            bool active = true;
            float prev = 0.0f;
            for (int i = 0; i < 400 && active; ++i) {
                active = false;
                const float v = step_spring(st, 100.0f, cfg, 1.0f / 120.0f, active);
                CHECK(v >= prev - 1e-4f);
                CHECK(v <= 100.001f);
                prev = v;
            }
            CHECK(!active);
            CHECK_NEAR(st.value, 100.0f, 1e-4f);
        }

        // 3) Overdamped (`zeta > 1`) and exact closed-form framerate invariance (60Hz vs 240Hz)
        {
            const SpringConfig over_cfg{120.0f, 40.0f, 1.0f, 1e-5f, 1e-5f};
            CHECK(over_cfg.damping_ratio() > 1.5f);

            SpringState s60{0.0f, 0.0f};
            SpringState s240{0.0f, 0.0f};
            bool a60 = false, a240 = false;
            for (int i = 0; i < 6; ++i) step_spring(s60, 50.0f, SpringConfig::snappy(), 1.0f / 60.0f, a60);
            for (int i = 0; i < 24; ++i) step_spring(s240, 50.0f, SpringConfig::snappy(), 1.0f / 240.0f, a240);
            // Closed-form analytical solution matches across different sample rates!
            CHECK_NEAR(s60.value, s240.value, 1e-3f);
            CHECK_NEAR(s60.velocity, s240.velocity, 1e-2f);

            // Large 500ms frame hitch remains completely bounded
            SpringState hitch{0.0f, 0.0f};
            bool ah = false;
            const float hv = step_spring(hitch, 100.0f, SpringConfig::bouncy(), 0.5f, ah);
            CHECK(std::isfinite(hv));
            CHECK(hv > 50.0f);
            CHECK(hv < 150.0f);
        }

        // 4) Velocity-preserving mid-flight retargeting in TransitionStore
        {
            TransitionStore store;
            const auto cfg = SpringConfig::snappy();
            store.begin_frame();
            CHECK_NEAR(store.spring_float(42, 0.0f, cfg, 1.0f / 60.0f), 0.0f, 1e-5f);
            store.end_frame();

            // Drive toward +100 for 3 frames to build positive velocity
            float mid = 0.0f;
            for (int f = 0; f < 3; ++f) {
                store.begin_frame();
                mid = store.spring_float(42, 100.0f, cfg, 1.0f / 60.0f);
                store.end_frame();
            }
            const float vel_before = store.spring_velocity(42);
            CHECK(mid > 5.0f);
            CHECK(vel_before > 100.0f);

            // Abruptly reverse target back to 0.0: inertia carries position smoothly without discontinuity
            store.begin_frame();
            const float next_after_reverse = store.spring_float(42, 0.0f, cfg, 1.0f / 240.0f);
            store.end_frame();
            CHECK(next_after_reverse > mid); // positive momentum continues briefly before decelerating!
            CHECK(store.has_active_animations());
        }
    }
}

TEST_CASE("ImageElement steady-state zero-copy cache-hit fast path, rvalue lifetime safety and frame pinning",
          "[ui][image][memory]") {
    REQUIRE(has_image_codecs());

    SoftwareBackend backend;
    backend.resize(120, 60);
    HeadlessWindow win(backend.gpu());

    auto make_ephemeral_png = []() {
        return std::vector<uint8_t>(std::begin(kTestPng8x4), std::end(kTestPng8x4));
    };
    auto make_ephemeral_rgba = []() {
        std::vector<uint8_t> px(4u * 4u * 4u, 0);
        for (size_t i = 0; i < 16; ++i) {
            px[i * 4 + 0] = 0x10;
            px[i * 4 + 1] = 0x80;
            px[i * 4 + 2] = 0xF0;
            px[i * 4 + 3] = 0xFF;
        }
        return px;
    };

    bool frame1_png_elided = true;
    size_t frame1_png_bytes = 0;
    bool frame1_rgba_elided = true;

    // Frame 1 (cold cache): temporary rvalue buffers must be copied safely before paint().
    win.frame_arena().reset();
    win.image_cache()->begin_frame();
    {
        ElementPtr root;
        {
            detail::ScopedBuildContext scope(&win.frame_arena(), win.image_cache(), true);
            auto png_el = img("fast-png-key", make_ephemeral_png()).fit_fill().size(40.0f, 20.0f);
            auto rgba_el = img_rgba8("fast-rgba-key", 4, 4, make_ephemeral_rgba()).fit_fill().size(20.0f, 20.0f);
            frame1_png_elided = png_el.payload_elided();
            frame1_png_bytes = png_el.retained_payload_bytes();
            frame1_rgba_elided = rgba_el.payload_elided();
            root = div().flex_row().size(120.0f, 60.0f)
                       .child(std::move(png_el))
                       .child(std::move(rgba_el))
                       .into_any();
        }
        CHECK(!frame1_png_elided);
        CHECK(frame1_png_bytes == sizeof(kTestPng8x4));
        CHECK(!frame1_rgba_elided);

        LayoutTree lt;
        LayoutContext lcx{lt, nullptr, 1.0f, win.image_cache(), 16.0f};
        LayoutNodeId rid = root->request_layout(kInvalidLayoutNode, lcx);
        lt.compute(rid, {120.0f, 60.0f});

        Scene sc;
        sc.clear({0, 0, 120, 60});
        PaintContext pcx{lt, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, nullptr, nullptr, 0, nullptr, win.image_cache()};
        root->paint(lt.bounds(rid), sc, pcx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x000000), 1.0f);
    }
    CHECK(win.image_cache()->decode_count() == 1);
    CHECK(win.image_cache()->upload_count() == 2);
    CHECK(backend.pixel_bgra(5, 5) == 0xFFFF0000u);
    CHECK(backend.pixel_bgra(45, 5) == 0xFF1080F0u);

    // Frame 2 (warm cache): payload vector copies are completely elided (0 bytes retained) with identical pixels.
    win.frame_arena().reset();
    win.image_cache()->begin_frame();
    {
        ElementPtr root;
        {
            detail::ScopedBuildContext scope(&win.frame_arena(), win.image_cache(), true);
            auto png_el = img("fast-png-key", make_ephemeral_png()); // Auto intrinsic size (8x4) from pinned cache hit!
            auto rgba_el = img_rgba8("fast-rgba-key", 4, 4, make_ephemeral_rgba()).fit_fill().size(20.0f, 20.0f);
            CHECK(png_el.payload_elided());
            CHECK(png_el.retained_payload_bytes() == 0);
            CHECK(rgba_el.payload_elided());
            CHECK(rgba_el.retained_payload_bytes() == 0);
            root = div().flex_row().items_start().size(120.0f, 60.0f)
                       .child(std::move(png_el))
                       .child(std::move(rgba_el))
                       .into_any();
        }
        LayoutTree lt;
        LayoutContext lcx{lt, nullptr, 1.0f, win.image_cache(), 16.0f};
        LayoutNodeId rid = root->request_layout(kInvalidLayoutNode, lcx);
        lt.compute(rid, {120.0f, 60.0f});

        Scene sc;
        sc.clear({0, 0, 120, 60});
        PaintContext pcx{lt, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, nullptr, nullptr, 0, nullptr, win.image_cache()};
        root->paint(lt.bounds(rid), sc, pcx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x000000), 1.0f);
    }
    CHECK(win.image_cache()->decode_count() == 1);
    CHECK(win.image_cache()->upload_count() == 2);
    CHECK(backend.pixel_bgra(1, 1) == 0xFFFF0000u);
    CHECK(backend.pixel_bgra(12, 5) == 0xFF1080F0u);

    // Frame 3 (tight LRU budget): a cold sibling image painted earlier in the same frame must NOT evict
    // an already-pinned warm texture whose payload copy was elided for this frame.
    win.image_cache()->set_max_bytes(4096);
    win.frame_arena().reset();
    win.image_cache()->begin_frame();
    {
        std::vector<uint8_t> big_rgba(32u * 32u * 4u, 0xFF); // 4,096 bytes -> fills entire cache budget
        ElementPtr root;
        {
            detail::ScopedBuildContext scope(&win.frame_arena(), win.image_cache(), true);
            auto cold_big = img_rgba8("cold-big-32", 32, 32, big_rgba).size(20.0f, 20.0f);
            auto warm_pinned = img("fast-png-key", make_ephemeral_png()).fit_fill().size(40.0f, 20.0f);
            CHECK(!cold_big.payload_elided());
            CHECK(warm_pinned.payload_elided());
            root = div().flex_row().size(120.0f, 60.0f)
                       .child(std::move(cold_big))
                       .child(std::move(warm_pinned))
                       .into_any();
        }
        LayoutTree lt;
        LayoutContext lcx{lt, nullptr, 1.0f, win.image_cache(), 16.0f};
        LayoutNodeId rid = root->request_layout(kInvalidLayoutNode, lcx);
        lt.compute(rid, {120.0f, 60.0f});

        Scene sc;
        sc.clear({0, 0, 120, 60});
        PaintContext pcx{lt, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, nullptr, nullptr, 0, nullptr, win.image_cache()};
        root->paint(lt.bounds(rid), sc, pcx);
        backend.invalidate_all();
        backend.render(sc, rgb(0x000000), 1.0f);
        CHECK(backend.pixel_bgra(25, 5) == 0xFFFF0000u);
    }
}
