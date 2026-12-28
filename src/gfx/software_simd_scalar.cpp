#include "software_simd.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
#endif

namespace prismaui {

namespace {

inline uint32_t pack_bgra_u32(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return static_cast<uint32_t>(b)
         | (static_cast<uint32_t>(g) << 8)
         | (static_cast<uint32_t>(r) << 16)
         | (static_cast<uint32_t>(a) << 24);
}

inline uint8_t float_to_u8(float v) noexcept {
    const float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(c * 255.0f + 0.5f);
}

inline uint8_t mul_u8_exact(uint8_t a, uint8_t b) noexcept {
    const uint32_t t = static_cast<uint32_t>(a) * static_cast<uint32_t>(b) + 128u;
    return static_cast<uint8_t>((t + (t >> 8)) >> 8);
}

inline uint32_t div255_u32(uint32_t t_plus_128) noexcept {
    return (t_plus_128 + (t_plus_128 >> 8)) >> 8;
}

inline void blend_straight_u8(uint32_t& dst_px, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) noexcept {
    if (sa == 0) return;
    if (sa == 255) {
        dst_px = pack_bgra_u32(sr, sg, sb, 255);
        return;
    }
    const uint32_t dst = dst_px;
    const uint32_t inv = 255u - sa;
    const uint32_t ob = div255_u32(static_cast<uint32_t>(sb) * sa + (dst & 0xFFu) * inv + 128u);
    const uint32_t og = div255_u32(static_cast<uint32_t>(sg) * sa + ((dst >> 8) & 0xFFu) * inv + 128u);
    const uint32_t or_ = div255_u32(static_cast<uint32_t>(sr) * sa + ((dst >> 16) & 0xFFu) * inv + 128u);
    const uint32_t oa = div255_u32(static_cast<uint32_t>(sa) * 255u + ((dst >> 24) & 0xFFu) * inv + 128u);
    dst_px = ob | (og << 8) | (or_ << 16) | (std::min<uint32_t>(255u, oa) << 24);
}

inline void blend_premul_u8(uint32_t& dst_px, uint8_t pr, uint8_t pg, uint8_t pb, uint8_t sa) noexcept {
    if (sa == 0 && pr == 0 && pg == 0 && pb == 0) return;
    if (sa == 255) {
        dst_px = pack_bgra_u32(pr, pg, pb, 255);
        return;
    }
    const uint32_t dst = dst_px;
    const uint32_t inv = 255u - sa;
    const uint32_t ob = std::min<uint32_t>(255u, pb + div255_u32((dst & 0xFFu) * inv + 128u));
    const uint32_t og = std::min<uint32_t>(255u, pg + div255_u32(((dst >> 8) & 0xFFu) * inv + 128u));
    const uint32_t or_ = std::min<uint32_t>(255u, pr + div255_u32(((dst >> 16) & 0xFFu) * inv + 128u));
    const uint32_t oa = std::min<uint32_t>(255u, sa + div255_u32(((dst >> 24) & 0xFFu) * inv + 128u));
    dst_px = ob | (og << 8) | (or_ << 16) | (oa << 24);
}

void scalar_fill_span(uint32_t* dst, int count,
                      uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    if (count <= 0 || sa == 0) return;
    if (sa == 255) {
        const uint32_t px = pack_bgra_u32(sr, sg, sb, 255);
        std::fill(dst, dst + count, px);
        return;
    }
    for (int i = 0; i < count; ++i) {
        blend_straight_u8(dst[i], sr, sg, sb, sa);
    }
}

void scalar_horiz_gradient_span(uint32_t* dst, int start_x, int count,
                                float x0, float inv_w,
                                Color c_start, Color c_end) {
    if (count <= 0) return;
    const float dr = c_end.r - c_start.r;
    const float dg = c_end.g - c_start.g;
    const float db = c_end.b - c_start.b;
    const float da = c_end.a - c_start.a;
    for (int i = 0; i < count; ++i) {
        const float fx = static_cast<float>(start_x + i) + 0.5f;
        const float gt = std::clamp((fx - x0) * inv_w, 0.0f, 1.0f);
        const uint8_t r = float_to_u8(c_start.r + dr * gt);
        const uint8_t g = float_to_u8(c_start.g + dg * gt);
        const uint8_t b = float_to_u8(c_start.b + db * gt);
        const uint8_t a = float_to_u8(c_start.a + da * gt);
        blend_straight_u8(dst[i], r, g, b, a);
    }
}

void scalar_checkerboard_span(uint32_t* dst, int start_x, int count,
                              float origin_x, float cell_px, int row_parity,
                              uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                              uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    if (count <= 0) return;
    if (a0 == 0 && a1 == 0) return;
    const float safe_cell = std::max(1.0f, cell_px);
    const int rp = row_parity & 1;

    if (a0 == 255 && a1 == 255) {
        const uint32_t px0 = pack_bgra_u32(r0, g0, b0, 255);
        const uint32_t px1 = pack_bgra_u32(r1, g1, b1, 255);
        for (int i = 0; i < count; ++i) {
            const float fx = static_cast<float>(start_x + i) + 0.5f;
            const int cx_idx = static_cast<int>(std::floor((fx - origin_x) / safe_cell));
            dst[i] = ((cx_idx ^ rp) & 1) ? px1 : px0;
        }
        return;
    }

    for (int i = 0; i < count; ++i) {
        const float fx = static_cast<float>(start_x + i) + 0.5f;
        const int cx_idx = static_cast<int>(std::floor((fx - origin_x) / safe_cell));
        if ((cx_idx ^ rp) & 1) {
            blend_straight_u8(dst[i], r1, g1, b1, a1);
        } else {
            blend_straight_u8(dst[i], r0, g0, b0, a0);
        }
    }
}

void scalar_sdf_quad_span(uint32_t* dst, int start_x, int count,
                          const SdfQuadSpanParams& p) {
    if (count <= 0) return;
    const float r_pos_x = std::min({(p.py > 0.0f) ? p.r_br : p.r_tr, p.hx, p.hy});
    const float r_neg_x = std::min({(p.py > 0.0f) ? p.r_bl : p.r_tl, p.hx, p.hy});
    const float abs_py = std::fabs(p.py);
    const float dr = p.grad_end.r - p.grad_start.r;
    const float dg = p.grad_end.g - p.grad_start.g;
    const float db = p.grad_end.b - p.grad_start.b;
    const float da = p.grad_end.a - p.grad_start.a;

    for (int i = 0; i < count; ++i) {
        const float fx = static_cast<float>(start_x + i) + 0.5f;
        const float px = fx - p.cx;
        const float r = (px > 0.0f) ? r_pos_x : r_neg_x;
        const float qx = std::fabs(px) - p.hx + r;
        const float qy = abs_py - p.hy + r;
        const float qx_pos = std::max(qx, 0.0f);
        const float qy_pos = std::max(qy, 0.0f);
        const float d = std::sqrt(qx_pos * qx_pos + qy_pos * qy_pos) +
                        std::min(std::max(qx, qy), 0.0f) - r;
        if (d >= 0.5f) continue;

        const uint8_t cov = (d <= -0.5f) ? 255u : static_cast<uint8_t>((0.5f - d) * 255.0f + 0.5f);
        if (p.has_border && d > -p.border_width) {
            blend_straight_u8(dst[i], p.border_r, p.border_g, p.border_b, mul_u8_exact(p.border_a, cov));
        } else {
            uint8_t fr = p.fill_r;
            uint8_t fg = p.fill_g;
            uint8_t fb = p.fill_b;
            uint8_t fa = p.fill_a;
            if (p.is_checkerboard) {
                const float safe_cell = std::max(1.0f, p.checker_cell_px);
                const int cx_idx = static_cast<int>(std::floor((fx - p.checker_origin_x) / safe_cell));
                if ((cx_idx ^ p.checker_row_parity) & 1) {
                    fr = p.fill2_r;
                    fg = p.fill2_g;
                    fb = p.fill2_b;
                    fa = p.fill2_a;
                }
            } else if (p.is_horiz_gradient) {
                const float gt = std::clamp((fx - p.grad_x0) * p.grad_inv_w, 0.0f, 1.0f);
                fr = float_to_u8(p.grad_start.r + dr * gt);
                fg = float_to_u8(p.grad_start.g + dg * gt);
                fb = float_to_u8(p.grad_start.b + db * gt);
                fa = float_to_u8(p.grad_start.a + da * gt);
            }
            if (fa > 0) {
                blend_straight_u8(dst[i], fr, fg, fb, mul_u8_exact(fa, cov));
            }
        }
    }
}

void scalar_blit_rgba8_1to1(uint32_t* dst, const uint8_t* src_rgba8, int count,
                            uint8_t tr, uint8_t tg, uint8_t tb, uint8_t ta,
                            bool premultiplied) {
    if (count <= 0 || ta == 0) return;
    const bool white_tint = (tr == 255 && tg == 255 && tb == 255 && ta == 255);
    if (white_tint && !premultiplied) {
        for (int i = 0; i < count; ++i) {
            const uint8_t* p = src_rgba8 + static_cast<size_t>(i) * 4u;
            const uint8_t a = p[3];
            if (a == 255) {
                dst[i] = pack_bgra_u32(p[0], p[1], p[2], 255);
            } else if (a > 0) {
                blend_straight_u8(dst[i], p[0], p[1], p[2], a);
            }
        }
        return;
    }

    for (int i = 0; i < count; ++i) {
        const uint8_t* p = src_rgba8 + static_cast<size_t>(i) * 4u;
        if (p[3] == 0 && !premultiplied) continue;
        if (premultiplied) {
            blend_premul_u8(dst[i],
                            mul_u8_exact(mul_u8_exact(p[0], tr), ta),
                            mul_u8_exact(mul_u8_exact(p[1], tg), ta),
                            mul_u8_exact(mul_u8_exact(p[2], tb), ta),
                            mul_u8_exact(p[3], ta));
        } else {
            blend_straight_u8(dst[i],
                              mul_u8_exact(p[0], tr),
                              mul_u8_exact(p[1], tg),
                              mul_u8_exact(p[2], tb),
                              mul_u8_exact(p[3], ta));
        }
    }
}

void scalar_composite_layer_span(uint32_t* dst, const uint32_t* src_bgra, int count,
                                 uint8_t opacity_u8) {
    if (count <= 0 || opacity_u8 == 0) return;
    for (int i = 0; i < count; ++i) {
        const uint32_t spx = src_bgra[i];
        if (spx == 0) continue;
        const uint8_t pb = mul_u8_exact(static_cast<uint8_t>(spx & 0xFFu), opacity_u8);
        const uint8_t pg = mul_u8_exact(static_cast<uint8_t>((spx >> 8) & 0xFFu), opacity_u8);
        const uint8_t pr = mul_u8_exact(static_cast<uint8_t>((spx >> 16) & 0xFFu), opacity_u8);
        const uint8_t pa = mul_u8_exact(static_cast<uint8_t>((spx >> 24) & 0xFFu), opacity_u8);
        blend_premul_u8(dst[i], pr, pg, pb, pa);
    }
}

void scalar_swizzle_bgra_to_rgba(const uint8_t* src_bgra8, uint8_t* dst_rgba8, int count) {
    for (int i = 0; i < count; ++i) {
        const size_t off = static_cast<size_t>(i) * 4u;
        const uint8_t b = src_bgra8[off + 0];
        const uint8_t g = src_bgra8[off + 1];
        const uint8_t r = src_bgra8[off + 2];
        const uint8_t a = src_bgra8[off + 3];
        dst_rgba8[off + 0] = r;
        dst_rgba8[off + 1] = g;
        dst_rgba8[off + 2] = b;
        dst_rgba8[off + 3] = a;
    }
}

bool cpu_supports_avx2() noexcept {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int info[4] = {0, 0, 0, 0};
    __cpuid(info, 0);
    if (info[0] < 7) return false;
    __cpuid(info, 1);
    const bool osxsave = (info[2] & (1 << 27)) != 0;
    const bool avx     = (info[2] & (1 << 28)) != 0;
    if (!osxsave || !avx) return false;
    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ull) != 0x6ull) return false;
    int info7[4] = {0, 0, 0, 0};
    __cpuidex(info7, 7, 0);
    return (info7[1] & (1 << 5)) != 0;
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
    const bool osxsave = (ecx & (1u << 27)) != 0;
    const bool avx     = (ecx & (1u << 28)) != 0;
    if (!osxsave || !avx) return false;
    uint32_t xcr0_lo = 0, xcr0_hi = 0;
    __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0));
    if ((xcr0_lo & 0x6u) != 0x6u) return false;
    if (!__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) return false;
    return (ebx & (1u << 5)) != 0;
#else
    return false;
#endif
}

bool cpu_supports_neon() noexcept {
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__ARM_NEON) || defined(__ARM_NEON__)
    return get_software_simd_ops_neon() != nullptr;
#else
    return false;
#endif
}

} // namespace

const SoftwareSimdOps& get_software_simd_ops_scalar() noexcept {
    static const SoftwareSimdOps kScalarOps = {
        SoftwareSimdIsa::Scalar,
        "Scalar",
        &scalar_fill_span,
        &scalar_horiz_gradient_span,
        &scalar_checkerboard_span,
        &scalar_sdf_quad_span,
        &scalar_blit_rgba8_1to1,
        &scalar_composite_layer_span,
        &scalar_swizzle_bgra_to_rgba
    };
    return kScalarOps;
}

bool is_software_simd_supported(SoftwareSimdIsa isa) noexcept {
    switch (isa) {
        case SoftwareSimdIsa::Auto:
        case SoftwareSimdIsa::Scalar:
            return true;
        case SoftwareSimdIsa::Avx2: {
            static const bool kHasAvx2 = (get_software_simd_ops_avx2() != nullptr) && cpu_supports_avx2();
            return kHasAvx2;
        }
        case SoftwareSimdIsa::Neon: {
            static const bool kHasNeon = cpu_supports_neon();
            return kHasNeon;
        }
    }
    return false;
}

SoftwareSimdIsa detect_best_software_simd_isa() noexcept {
    if (is_software_simd_supported(SoftwareSimdIsa::Avx2)) return SoftwareSimdIsa::Avx2;
    if (is_software_simd_supported(SoftwareSimdIsa::Neon)) return SoftwareSimdIsa::Neon;
    return SoftwareSimdIsa::Scalar;
}

const SoftwareSimdOps& get_software_simd_ops(SoftwareSimdIsa requested) noexcept {
    const SoftwareSimdIsa target = (requested == SoftwareSimdIsa::Auto)
                                       ? detect_best_software_simd_isa()
                                       : requested;
    if (target == SoftwareSimdIsa::Avx2 && is_software_simd_supported(SoftwareSimdIsa::Avx2)) {
        if (const SoftwareSimdOps* ops = get_software_simd_ops_avx2()) return *ops;
    }
    if (target == SoftwareSimdIsa::Neon && is_software_simd_supported(SoftwareSimdIsa::Neon)) {
        if (const SoftwareSimdOps* ops = get_software_simd_ops_neon()) return *ops;
    }
    return get_software_simd_ops_scalar();
}

} // namespace prismaui
