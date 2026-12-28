#include "test_helpers.h"
#include "../src/gfx/software_simd.h"

using namespace prismaui;
using namespace prismaui::test_support;

namespace {

int max_bgra_channel_diff(uint32_t a, uint32_t b) noexcept {
    const int db = std::abs(static_cast<int>(a & 0xFFu) - static_cast<int>(b & 0xFFu));
    const int dg = std::abs(static_cast<int>((a >> 8) & 0xFFu) - static_cast<int>((b >> 8) & 0xFFu));
    const int dr = std::abs(static_cast<int>((a >> 16) & 0xFFu) - static_cast<int>((b >> 16) & 0xFFu));
    const int da = std::abs(static_cast<int>((a >> 24) & 0xFFu) - static_cast<int>((b >> 24) & 0xFFu));
    return std::max({db, dg, dr, da});
}

void build_comprehensive_simd_scene(SoftwareBackend& backend,
                                    Scene& sc,
                                    TextureHandle& out_rgba_tex,
                                    TextureHandle& out_premul_tex,
                                    TextureHandle& out_bgra_tex,
                                    std::vector<uint8_t>& out_cpu_fb_storage) {
    // 1. Straight-alpha RGBA8 test texture (37x19 odd dimensions covering opaque, zero, and partial alpha)
    constexpr int kTw = 37;
    constexpr int kTh = 19;
    std::vector<uint8_t> rgba_px(static_cast<size_t>(kTw * kTh * 4), 0);
    for (int y = 0; y < kTh; ++y) {
        for (int x = 0; x < kTw; ++x) {
            const size_t o = static_cast<size_t>(y * kTw + x) * 4u;
            rgba_px[o + 0] = static_cast<uint8_t>((x * 19 + y * 7) & 0xFF);
            rgba_px[o + 1] = static_cast<uint8_t>((x * 11 + y * 23 + 40) & 0xFF);
            rgba_px[o + 2] = static_cast<uint8_t>((220 - x * 5 + y * 3) & 0xFF);
            // Include stretches of 0 alpha, stretches of 255 alpha, and fractional alpha
            if (x < 9) rgba_px[o + 3] = 0;
            else if (x >= 10 && x < 20) rgba_px[o + 3] = 255;
            else rgba_px[o + 3] = static_cast<uint8_t>((x * 17 + y * 29) & 0xFF);
        }
    }
    out_rgba_tex = backend.create_rgba8_texture(kTw, kTh, rgba_px.data());

    // 2. Premultiplied RGBA8 texture (33x15)
    constexpr int kPw = 33;
    constexpr int kPh = 15;
    std::vector<uint8_t> premul_px(static_cast<size_t>(kPw * kPh * 4), 0);
    for (int i = 0; i < kPw * kPh; ++i) {
        const uint8_t a = static_cast<uint8_t>((i * 31) & 0xFF);
        const auto pm = [a](uint8_t c) -> uint8_t {
            const uint32_t t = static_cast<uint32_t>(c) * a + 128u;
            return static_cast<uint8_t>((t + (t >> 8)) >> 8);
        };
        premul_px[static_cast<size_t>(i) * 4 + 0] = pm(240);
        premul_px[static_cast<size_t>(i) * 4 + 1] = pm(120);
        premul_px[static_cast<size_t>(i) * 4 + 2] = pm(60);
        premul_px[static_cast<size_t>(i) * 4 + 3] = a;
    }
    out_premul_tex = backend.create_rgba8_texture(kPw, kPh, premul_px.data());

    // 3. Bgra8Unorm texture exercising SIMD BGRA->RGBA swizzle across odd width 29x11
    constexpr int kBw = 29;
    constexpr int kBh = 11;
    std::vector<uint8_t> bgra_px(static_cast<size_t>(kBw * kBh * 4), 0);
    for (int i = 0; i < kBw * kBh; ++i) {
        bgra_px[static_cast<size_t>(i) * 4 + 0] = 210; // B
        bgra_px[static_cast<size_t>(i) * 4 + 1] = 135; // G
        bgra_px[static_cast<size_t>(i) * 4 + 2] = 45;  // R
        bgra_px[static_cast<size_t>(i) * 4 + 3] = 205; // A
    }
    TextureDesc bdesc{};
    bdesc.width = kBw;
    bdesc.height = kBh;
    bdesc.format = TextureFormat::Bgra8Unorm;
    bdesc.initial_data = bgra_px.data();
    bdesc.initial_stride_bytes = kBw * 4;
    out_bgra_tex = backend.create_texture(bdesc);

    // 4. CPU framebuffer view (27x13)
    out_cpu_fb_storage.resize(27 * 13 * 4);
    for (int i = 0; i < 27 * 13; ++i) {
        out_cpu_fb_storage[static_cast<size_t>(i) * 4 + 0] = static_cast<uint8_t>((i * 13) & 0xFF);
        out_cpu_fb_storage[static_cast<size_t>(i) * 4 + 1] = 180;
        out_cpu_fb_storage[static_cast<size_t>(i) * 4 + 2] = 95;
        out_cpu_fb_storage[static_cast<size_t>(i) * 4 + 3] = static_cast<uint8_t>(80 + (i % 170));
    }

    sc.clear({0, 0, 260, 200});

    // Odd-width & unaligned opaque and translucent solid fills
    const int widths[] = {1, 3, 7, 8, 9, 15, 16, 17, 31, 67};
    float y_cur = 3.0f;
    for (int k = 0; k < 10; ++k) {
        const float x_off = static_cast<float>(k % 11) + 2.0f;
        const float w = static_cast<float>(widths[k]);
        sc.paint_quad({{x_off, y_cur, w, 6.0f},
                       (k % 2 == 0) ? rgb(0x3A7BD5) : Color{0.85f, 0.32f, 0.48f, 0.57f}});
        y_cur += 7.0f;
    }

    // Unrounded horizontal & vertical linear gradients with partial alpha
    sc.paint_quad({{5.0f, 78.0f, 113.0f, 22.0f},
                   Color{0.15f, 0.75f, 0.95f, 0.85f}, Color{0.95f, 0.35f, 0.20f, 0.45f},
                   GradientDirection::Horizontal});
    sc.paint_quad({{125.0f, 78.0f, 127.0f, 22.0f},
                   Color{0.25f, 0.85f, 0.45f, 1.0f}, Color{0.15f, 0.20f, 0.70f, 0.65f},
                   GradientDirection::Vertical});

    // Asymmetric 4-corner rounded rects with borders and horizontal gradient fill
    sc.paint_quad({{95.0f, 6.0f, 153.0f, 64.0f},
                   Color{0.22f, 0.48f, 0.88f, 0.82f}, Color{0.92f, 0.58f, 0.18f, 0.78f},
                   GradientDirection::Horizontal,
                   Color{0.96f, 0.92f, 0.98f, 0.88f}, 2.5f,
                   Corners{4.0f, 15.0f, 23.0f, 9.0f}, false});

    // 1:1 untinted, tinted (glyph-like), premultiplied, BGRA-swizzled, and CPU framebuffer blits
    sc.paint_texture({7.0f, 106.0f, static_cast<float>(kTw), static_cast<float>(kTh)},
                     out_rgba_tex, {0, 0, 1, 1}, false, Color{1.0f, 1.0f, 1.0f, 1.0f});
    sc.paint_texture({51.0f, 106.0f, static_cast<float>(kTw), static_cast<float>(kTh)},
                     out_rgba_tex, {0, 0, 1, 1}, true, Color{0.35f, 0.88f, 0.96f, 0.79f});
    sc.paint_texture({95.0f, 106.0f, static_cast<float>(kPw), static_cast<float>(kPh)},
                     out_premul_tex, {0, 0, 1, 1}, false, Color{0.90f, 0.75f, 1.0f, 0.72f},
                     AlphaMode::Premultiplied);
    sc.paint_texture({135.0f, 106.0f, static_cast<float>(kBw), static_cast<float>(kBh)},
                     out_bgra_tex, {0, 0, 1, 1}, false, Color{1.0f, 1.0f, 1.0f, 1.0f});

    CpuFramebufferView fb_view{};
    fb_view.rgba8_pixels = out_cpu_fb_storage.data();
    fb_view.width = 27;
    fb_view.height = 13;
    fb_view.stride_bytes = 27 * 4;
    fb_view.alpha_mode = AlphaMode::Straight;
    sc.paint_cpu_framebuffer({173.0f, 106.0f, 27.0f, 13.0f}, fb_view);

    // Offscreen compositing layer (`PushLayer` / `PopLayer` with fractional opacity 0.63f)
    sc.push_layer(0.63f, {11.0f, 132.0f, 237.0f, 61.0f});
    sc.paint_quad({{15.0f, 136.0f, 109.0f, 51.0f},
                   Color{0.92f, 0.25f, 0.52f, 0.80f}, Color::transparent(),
                   GradientDirection::None, Color{1.0f, 1.0f, 1.0f, 0.90f}, 2.0f,
                   Corners::all(10.0f), false});
    sc.paint_texture({137.0f, 142.0f, static_cast<float>(kTw), static_cast<float>(kTh)},
                     out_rgba_tex, {0, 0, 1, 1}, true, Color{0.98f, 0.86f, 0.24f, 0.91f});
    sc.pop_layer();
}

} // namespace

TEST_CASE("SoftwareBackend SIMD runtime detection and pixel-accurate equivalence against Scalar", "[gfx][software][simd]") {
    CHECK(SoftwareBackend::is_simd_supported(SoftwareSimdIsa::Auto));
    CHECK(SoftwareBackend::is_simd_supported(SoftwareSimdIsa::Scalar));

#if defined(__aarch64__) || defined(_M_ARM64)
    CHECK(SoftwareBackend::is_simd_supported(SoftwareSimdIsa::Neon));
    CHECK(SoftwareBackend::best_simd_isa() == SoftwareSimdIsa::Neon);
#endif

    // Direct kernel unit test: BGRA -> RGBA swizzle across odd widths and unaligned offsets
    SECTION("BGRA8 to RGBA8 SIMD swizzle matches Scalar bit-for-bit across odd lengths") {
        const SoftwareSimdOps& scalar_ops = get_software_simd_ops(SoftwareSimdIsa::Scalar);
        const SoftwareSimdOps& best_ops   = get_software_simd_ops(SoftwareSimdIsa::Auto);

        for (int len : {1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63}) {
            std::vector<uint8_t> src(static_cast<size_t>(len) * 4u);
            for (size_t b = 0; b < src.size(); ++b) {
                src[b] = static_cast<uint8_t>((b * 37u + 19u) & 0xFFu);
            }
            std::vector<uint8_t> ref_out(src.size(), 0);
            std::vector<uint8_t> simd_out(src.size(), 0);
            scalar_ops.swizzle_bgra_to_rgba(src.data(), ref_out.data(), len);
            best_ops.swizzle_bgra_to_rgba(src.data(), simd_out.data(), len);
            CHECK(ref_out == simd_out);
        }
    }

    SECTION("Full scene rendering matches Scalar reference within 1 LSB across all SIMD kernels") {
        constexpr int kW = 260;
        constexpr int kH = 200;

        SoftwareBackend ref_backend;
        ref_backend.set_simd_isa(SoftwareSimdIsa::Scalar);
        CHECK(ref_backend.active_simd_isa() == SoftwareSimdIsa::Scalar);
        ref_backend.resize(kW, kH);

        Scene ref_scene;
        TextureHandle ref_t0{}, ref_t1{}, ref_t2{};
        std::vector<uint8_t> ref_fb;
        build_comprehensive_simd_scene(ref_backend, ref_scene, ref_t0, ref_t1, ref_t2, ref_fb);
        ref_backend.render(ref_scene, rgb(0x161820), 1.0f);

        const SoftwareSimdIsa candidates[] = {
            SoftwareSimdIsa::Avx2,
            SoftwareSimdIsa::Neon,
            SoftwareSimdIsa::Auto
        };

        int tested_hw_simd = 0;
        for (SoftwareSimdIsa isa : candidates) {
            if (isa != SoftwareSimdIsa::Auto && !SoftwareBackend::is_simd_supported(isa)) {
                // Requesting an unsupported ISA must safely fall back to Scalar without crashing.
                SoftwareBackend fallback_backend;
                fallback_backend.set_simd_isa(isa);
                CHECK(fallback_backend.active_simd_isa() == SoftwareSimdIsa::Scalar);
                continue;
            }

            SoftwareBackend simd_backend;
            simd_backend.set_simd_isa(isa);
            if (simd_backend.active_simd_isa() != SoftwareSimdIsa::Scalar) {
                ++tested_hw_simd;
            }
            simd_backend.resize(kW, kH);

            Scene simd_scene;
            TextureHandle st0{}, st1{}, st2{};
            std::vector<uint8_t> sfb;
            build_comprehensive_simd_scene(simd_backend, simd_scene, st0, st1, st2, sfb);
            simd_backend.render(simd_scene, rgb(0x161820), 1.0f);

            int worst_diff = 0;
            for (int y = 0; y < kH; ++y) {
                for (int x = 0; x < kW; ++x) {
                    const int d = max_bgra_channel_diff(ref_backend.pixel_bgra(x, y),
                                                        simd_backend.pixel_bgra(x, y));
                    worst_diff = std::max(worst_diff, d);
                }
            }
            CHECK(worst_diff <= 1);

            simd_backend.destroy_texture(st0);
            simd_backend.destroy_texture(st1);
            simd_backend.destroy_texture(st2);
        }

        ref_backend.destroy_texture(ref_t0);
        ref_backend.destroy_texture(ref_t1);
        ref_backend.destroy_texture(ref_t2);

        if (SoftwareBackend::best_simd_isa() != SoftwareSimdIsa::Scalar) {
            CHECK(tested_hw_simd >= 1);
        }
    }
}
