#pragma once

#include <cstdint>
#include "prismaui/core/types.h"

namespace prismaui {

/// Selects the instruction set architecture used by `SoftwareBackend` scanline kernels.
enum class SoftwareSimdIsa : uint8_t {
    Auto = 0,   // Highest instruction set supported by the current CPU and OS
    Scalar = 1, // Portable C++20 scalar reference path
    Avx2 = 2,   // x86/x86_64 256-bit AVX2 (8 pixels/iteration)
    Neon = 3    // ARM64 / ARMv7 128-bit NEON (4-8 pixels/iteration)
};

struct SdfQuadSpanParams {
    float cx = 0.0f;
    float py = 0.0f;
    float hx = 0.0f;
    float hy = 0.0f;
    float r_tr = 0.0f;
    float r_br = 0.0f;
    float r_tl = 0.0f;
    float r_bl = 0.0f;
    float border_width = 0.0f;
    bool has_border = false;
    bool is_horiz_gradient = false;
    bool is_checkerboard = false;
    int checker_row_parity = 0;
    float checker_origin_x = 0.0f;
    float checker_cell_px = 8.0f;
    float grad_x0 = 0.0f;
    float grad_inv_w = 0.0f;
    Color grad_start{};
    Color grad_end{};
    uint8_t fill_r = 0;
    uint8_t fill_g = 0;
    uint8_t fill_b = 0;
    uint8_t fill_a = 0;
    uint8_t fill2_r = 0;
    uint8_t fill2_g = 0;
    uint8_t fill2_b = 0;
    uint8_t fill2_a = 0;
    uint8_t border_r = 0;
    uint8_t border_g = 0;
    uint8_t border_b = 0;
    uint8_t border_a = 0;
};

struct SoftwareSimdOps {
    SoftwareSimdIsa isa = SoftwareSimdIsa::Scalar;
    const char* name = "Scalar";

    // Fills or Porter-Duff SrcOver-blends a solid color across `dst[0 .. count)`.
    void (*fill_span)(uint32_t* dst, int count,
                      uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) = nullptr;

    // Interpolates and SrcOver-blends an unrounded horizontal linear gradient across `dst[0 .. count)`
    // starting at pixel index `start_x`.
    void (*horiz_gradient_span)(uint32_t* dst, int start_x, int count,
                                float x0, float inv_w,
                                Color c_start, Color c_end) = nullptr;

    // Fills or SrcOver-blends an unrounded 2D checkerboard scanline across `dst[0 .. count)`
    // starting at pixel index `start_x` for a row with cell parity `row_parity` (`0` or `1`).
    void (*checkerboard_span)(uint32_t* dst, int start_x, int count,
                              float origin_x, float cell_px, int row_parity,
                              uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                              uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) = nullptr;

    // Evaluates analytical 4-corner rounded-box SDF, anti-aliased edge coverage, optional border ring,
    // and optional horizontal gradient or checkerboard across `dst[0 .. count)` starting at pixel `start_x`.
    void (*sdf_quad_span)(uint32_t* dst, int start_x, int count,
                          const SdfQuadSpanParams& params) = nullptr;

    // Blits contiguous 1:1 RGBA8 source texels (`src_rgba8`, `count * 4` bytes) onto BGRA8 `dst[0 .. count)`
    // with optional RGBA8 tint (`tr, tg, tb, ta`) in either straight or premultiplied source alpha mode.
    void (*blit_rgba8_1to1)(uint32_t* dst, const uint8_t* src_rgba8, int count,
                            uint8_t tr, uint8_t tg, uint8_t tb, uint8_t ta,
                            bool premultiplied) = nullptr;

    // Composites an offscreen premultiplied-BGRA8 layer row `src_bgra[0 .. count)` over `dst[0 .. count)`
    // scaled by `opacity_u8` (`1..255`).
    void (*composite_layer_span)(uint32_t* dst, const uint32_t* src_bgra, int count,
                                 uint8_t opacity_u8) = nullptr;

    // Swizzles `count` BGRA8 pixels (`src_bgra8`) into RGBA8 byte order (`dst_rgba8`).
    void (*swizzle_bgra_to_rgba)(const uint8_t* src_bgra8, uint8_t* dst_rgba8, int count) = nullptr;
};

bool is_software_simd_supported(SoftwareSimdIsa isa) noexcept;
SoftwareSimdIsa detect_best_software_simd_isa() noexcept;
const SoftwareSimdOps& get_software_simd_ops(SoftwareSimdIsa requested) noexcept;

// Internal per-ISA table providers implemented in isolated translation units.
const SoftwareSimdOps& get_software_simd_ops_scalar() noexcept;
const SoftwareSimdOps* get_software_simd_ops_avx2() noexcept;
const SoftwareSimdOps* get_software_simd_ops_neon() noexcept;

} // namespace prismaui
