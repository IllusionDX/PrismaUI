#include "software_simd.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC target("avx2")
#endif

#include <immintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("avx2"))), apply_to=function)
#endif

namespace prismaui {

namespace {

inline uint32_t avx2_pack_bgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return static_cast<uint32_t>(b)
         | (static_cast<uint32_t>(g) << 8)
         | (static_cast<uint32_t>(r) << 16)
         | (static_cast<uint32_t>(a) << 24);
}

inline uint8_t avx2_mul_u8(uint8_t a, uint8_t b) noexcept {
    const uint32_t t = static_cast<uint32_t>(a) * static_cast<uint32_t>(b) + 128u;
    return static_cast<uint8_t>((t + (t >> 8)) >> 8);
}

inline void avx2_blend_scalar_straight(uint32_t& dst_px, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) noexcept {
    if (sa == 0) return;
    if (sa == 255) {
        dst_px = avx2_pack_bgra(sr, sg, sb, 255);
        return;
    }
    const uint32_t dst = dst_px;
    const uint32_t inv = 255u - sa;
    auto div255 = [](uint32_t t) noexcept -> uint32_t { return (t + (t >> 8)) >> 8; };
    const uint32_t ob  = div255(static_cast<uint32_t>(sb) * sa + (dst & 0xFFu) * inv + 128u);
    const uint32_t og  = div255(static_cast<uint32_t>(sg) * sa + ((dst >> 8) & 0xFFu) * inv + 128u);
    const uint32_t or_ = div255(static_cast<uint32_t>(sr) * sa + ((dst >> 16) & 0xFFu) * inv + 128u);
    const uint32_t oa  = div255(static_cast<uint32_t>(sa) * 255u + ((dst >> 24) & 0xFFu) * inv + 128u);
    dst_px = ob | (og << 8) | (or_ << 16) | (std::min<uint32_t>(255u, oa) << 24);
}

inline void avx2_blend_scalar_premul(uint32_t& dst_px, uint8_t pr, uint8_t pg, uint8_t pb, uint8_t sa) noexcept {
    if (sa == 0 && pr == 0 && pg == 0 && pb == 0) return;
    if (sa == 255) {
        dst_px = avx2_pack_bgra(pr, pg, pb, 255);
        return;
    }
    const uint32_t dst = dst_px;
    const uint32_t inv = 255u - sa;
    auto div255 = [](uint32_t t) noexcept -> uint32_t { return (t + (t >> 8)) >> 8; };
    const uint32_t ob  = std::min<uint32_t>(255u, pb + div255((dst & 0xFFu) * inv + 128u));
    const uint32_t og  = std::min<uint32_t>(255u, pg + div255(((dst >> 8) & 0xFFu) * inv + 128u));
    const uint32_t or_ = std::min<uint32_t>(255u, pr + div255(((dst >> 16) & 0xFFu) * inv + 128u));
    const uint32_t oa  = std::min<uint32_t>(255u, sa + div255(((dst >> 24) & 0xFFu) * inv + 128u));
    dst_px = ob | (og << 8) | (or_ << 16) | (oa << 24);
}

// Exact unsigned 16-bit division by 255 for `t_plus_128 <= 65153`: `(t + (t >> 8)) >> 8`.
inline __m256i avx2_div255_epu16(__m256i t_plus_128) noexcept {
    return _mm256_srli_epi16(_mm256_add_epi16(t_plus_128, _mm256_srli_epi16(t_plus_128, 8)), 8);
}

// Broadcasts the alpha word (lanes 3, 7, 11, 15 of 16-bit words) across all 4 channels of each pixel.
inline __m256i avx2_splat_alpha_epi16(__m256i bgra16) noexcept {
    const __m256i shuf = _mm256_setr_epi8(
        6, 7, 6, 7, 6, 7, 6, 7,  14, 15, 14, 15, 14, 15, 14, 15,
        6, 7, 6, 7, 6, 7, 6, 7,  14, 15, 14, 15, 14, 15, 14, 15);
    return _mm256_shuffle_epi8(bgra16, shuf);
}

// Blends 8 straight-alpha BGRA8 pixels `src_bgra` over premultiplied BGRA8 `dst_bgra`.
inline __m256i avx2_blend8_straight_bgra(__m256i dst_bgra, __m256i src_bgra) noexcept {
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_255  = _mm256_set1_epi16(255);
    const __m256i v_128  = _mm256_set1_epi16(128);
    // Multiplier vector: RGB channels multiply by `sa`, while Alpha channel multiplies by `255`.
    const __m256i v_alpha_255_mask = _mm256_setr_epi16(
        0, 0, 0, 255,  0, 0, 0, 255,
        0, 0, 0, 255,  0, 0, 0, 255);
    const __m256i v_rgb_keep_mask = _mm256_setr_epi16(
        -1, -1, -1, 0,  -1, -1, -1, 0,
        -1, -1, -1, 0,  -1, -1, -1, 0);

    const __m256i s_lo = _mm256_unpacklo_epi8(src_bgra, v_zero);
    const __m256i s_hi = _mm256_unpackhi_epi8(src_bgra, v_zero);
    const __m256i d_lo = _mm256_unpacklo_epi8(dst_bgra, v_zero);
    const __m256i d_hi = _mm256_unpackhi_epi8(dst_bgra, v_zero);

    const __m256i a_lo = avx2_splat_alpha_epi16(s_lo);
    const __m256i a_hi = avx2_splat_alpha_epi16(s_hi);
    const __m256i inv_lo = _mm256_sub_epi16(v_255, a_lo);
    const __m256i inv_hi = _mm256_sub_epi16(v_255, a_hi);

    const __m256i mul_s_lo = _mm256_or_si256(_mm256_and_si256(a_lo, v_rgb_keep_mask), v_alpha_255_mask);
    const __m256i mul_s_hi = _mm256_or_si256(_mm256_and_si256(a_hi, v_rgb_keep_mask), v_alpha_255_mask);

    const __m256i t_lo = _mm256_add_epi16(
        _mm256_add_epi16(_mm256_mullo_epi16(s_lo, mul_s_lo), _mm256_mullo_epi16(d_lo, inv_lo)), v_128);
    const __m256i t_hi = _mm256_add_epi16(
        _mm256_add_epi16(_mm256_mullo_epi16(s_hi, mul_s_hi), _mm256_mullo_epi16(d_hi, inv_hi)), v_128);

    const __m256i out_lo = avx2_div255_epu16(t_lo);
    const __m256i out_hi = avx2_div255_epu16(t_hi);
    return _mm256_packus_epi16(out_lo, out_hi);
}

void avx2_fill_span(uint32_t* dst, int count,
                    uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    if (count <= 0 || sa == 0) return;
    int i = 0;

    if (sa == 255) {
        const uint32_t px = avx2_pack_bgra(sr, sg, sb, 255);
        const __m256i vpx = _mm256_set1_epi32(static_cast<int>(px));
        for (; i + 16 <= count; i += 16) {
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), vpx);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i + 8), vpx);
        }
        for (; i + 8 <= count; i += 8) {
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), vpx);
        }
        _mm256_zeroupper();
        for (; i < count; ++i) dst[i] = px;
        return;
    }

    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_inv  = _mm256_set1_epi16(static_cast<short>(255u - sa));
    const short b_add = static_cast<short>(static_cast<uint32_t>(sb) * sa + 128u);
    const short g_add = static_cast<short>(static_cast<uint32_t>(sg) * sa + 128u);
    const short r_add = static_cast<short>(static_cast<uint32_t>(sr) * sa + 128u);
    const short a_add = static_cast<short>(static_cast<uint32_t>(sa) * 255u + 128u);
    const __m256i v_src_add = _mm256_setr_epi16(
        b_add, g_add, r_add, a_add, b_add, g_add, r_add, a_add,
        b_add, g_add, r_add, a_add, b_add, g_add, r_add, a_add);

    for (; i + 8 <= count; i += 8) {
        const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        const __m256i lo = _mm256_unpacklo_epi8(d, v_zero);
        const __m256i hi = _mm256_unpackhi_epi8(d, v_zero);
        const __m256i tlo = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(lo, v_inv), v_src_add));
        const __m256i thi = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(hi, v_inv), v_src_add));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_packus_epi16(tlo, thi));
    }
    _mm256_zeroupper();

    for (; i < count; ++i) {
        avx2_blend_scalar_straight(dst[i], sr, sg, sb, sa);
    }
}

void avx2_horiz_gradient_span(uint32_t* dst, int start_x, int count,
                              float x0, float inv_w,
                              Color c_start, Color c_end) {
    if (count <= 0) return;
    int i = 0;

    const __m256 v_lane_off = _mm256_setr_ps(0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f);
    const __m256 v_zero = _mm256_setzero_ps();
    const __m256 v_one  = _mm256_set1_ps(1.0f);
    const __m256 v_255  = _mm256_set1_ps(255.0f);
    const __m256 v_x0   = _mm256_set1_ps(x0);
    const __m256 v_invw = _mm256_set1_ps(inv_w);

    const __m256 v_sr = _mm256_set1_ps(c_start.r);
    const __m256 v_sg = _mm256_set1_ps(c_start.g);
    const __m256 v_sb = _mm256_set1_ps(c_start.b);
    const __m256 v_sa = _mm256_set1_ps(c_start.a);
    const __m256 v_dr = _mm256_set1_ps(c_end.r - c_start.r);
    const __m256 v_dg = _mm256_set1_ps(c_end.g - c_start.g);
    const __m256 v_db = _mm256_set1_ps(c_end.b - c_start.b);
    const __m256 v_da = _mm256_set1_ps(c_end.a - c_start.a);

    for (; i + 8 <= count; i += 8) {
        const __m256 fx = _mm256_add_ps(_mm256_set1_ps(static_cast<float>(start_x + i)), v_lane_off);
        const __m256 gt = _mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(_mm256_sub_ps(fx, v_x0), v_invw), v_zero), v_one);

        const __m256 rf = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_sr, _mm256_mul_ps(v_dr, gt)), v_zero), v_one);
        const __m256 gf = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_sg, _mm256_mul_ps(v_dg, gt)), v_zero), v_one);
        const __m256 bf = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_sb, _mm256_mul_ps(v_db, gt)), v_zero), v_one);
        const __m256 af = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_sa, _mm256_mul_ps(v_da, gt)), v_zero), v_one);

        const __m256i ri = _mm256_cvtps_epi32(_mm256_mul_ps(rf, v_255));
        const __m256i gi = _mm256_cvtps_epi32(_mm256_mul_ps(gf, v_255));
        const __m256i bi = _mm256_cvtps_epi32(_mm256_mul_ps(bf, v_255));
        const __m256i ai = _mm256_cvtps_epi32(_mm256_mul_ps(af, v_255));

        const __m256i src_bgra = _mm256_or_si256(
            _mm256_or_si256(bi, _mm256_slli_epi32(gi, 8)),
            _mm256_or_si256(_mm256_slli_epi32(ri, 16), _mm256_slli_epi32(ai, 24)));

        if (_mm256_movemask_epi8(_mm256_cmpeq_epi32(ai, _mm256_set1_epi32(255))) == -1) {
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), src_bgra);
        } else {
            const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), avx2_blend8_straight_bgra(d, src_bgra));
        }
    }
    _mm256_zeroupper();

    const float dr = c_end.r - c_start.r;
    const float dg = c_end.g - c_start.g;
    const float db = c_end.b - c_start.b;
    const float da = c_end.a - c_start.a;
    for (; i < count; ++i) {
        const float fx = static_cast<float>(start_x + i) + 0.5f;
        const float gt = std::clamp((fx - x0) * inv_w, 0.0f, 1.0f);
        const auto to_u8 = [](float v) -> uint8_t {
            return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        };
        avx2_blend_scalar_straight(dst[i],
                                   to_u8(c_start.r + dr * gt),
                                   to_u8(c_start.g + dg * gt),
                                   to_u8(c_start.b + db * gt),
                                   to_u8(c_start.a + da * gt));
    }
}

void avx2_checkerboard_span(uint32_t* dst, int start_x, int count,
                            float origin_x, float cell_px, int row_parity,
                            uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                            uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    if (count <= 0) return;
    if (a0 == 0 && a1 == 0) return;

    const float safe_cell = std::max(1.0f, cell_px);
    const int rp = row_parity & 1;
    const uint32_t px0 = avx2_pack_bgra(r0, g0, b0, a0);
    const uint32_t px1 = avx2_pack_bgra(r1, g1, b1, a1);

    const __m256 v_lane_off = _mm256_setr_ps(0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f);
    const __m256 v_orig_x   = _mm256_set1_ps(origin_x);
    const __m256 v_cell     = _mm256_set1_ps(safe_cell);
    const __m256i v_rp      = _mm256_set1_epi32(rp);
    const __m256i v_one_i   = _mm256_set1_epi32(1);
    const __m256i v_px0     = _mm256_set1_epi32(static_cast<int>(px0));
    const __m256i v_px1     = _mm256_set1_epi32(static_cast<int>(px1));

    int i = 0;
    if (a0 == 255 && a1 == 255) {
        for (; i + 8 <= count; i += 8) {
            const __m256 fx = _mm256_add_ps(_mm256_set1_ps(static_cast<float>(start_x + i)), v_lane_off);
            const __m256 fl = _mm256_floor_ps(_mm256_div_ps(_mm256_sub_ps(fx, v_orig_x), v_cell));
            const __m256i ci = _mm256_cvttps_epi32(fl);
            const __m256i par = _mm256_and_si256(_mm256_xor_si256(ci, v_rp), v_one_i);
            const __m256i mask = _mm256_cmpeq_epi32(par, v_one_i);
            const __m256i out = _mm256_blendv_epi8(v_px0, v_px1, mask);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), out);
        }
        _mm256_zeroupper();
    } else {
        for (; i + 8 <= count; i += 8) {
            const __m256 fx = _mm256_add_ps(_mm256_set1_ps(static_cast<float>(start_x + i)), v_lane_off);
            const __m256 fl = _mm256_floor_ps(_mm256_div_ps(_mm256_sub_ps(fx, v_orig_x), v_cell));
            const __m256i ci = _mm256_cvttps_epi32(fl);
            const __m256i par = _mm256_and_si256(_mm256_xor_si256(ci, v_rp), v_one_i);
            const __m256i mask = _mm256_cmpeq_epi32(par, v_one_i);
            const __m256i src_bgra = _mm256_blendv_epi8(v_px0, v_px1, mask);
            const __m256i d_dst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), avx2_blend8_straight_bgra(d_dst, src_bgra));
        }
        _mm256_zeroupper();
    }

    if (i < count) {
        get_software_simd_ops_scalar().checkerboard_span(
            dst + i, start_x + i, count - i, origin_x, safe_cell, rp,
            r0, g0, b0, a0, r1, g1, b1, a1);
    }
}

void avx2_sdf_quad_span(uint32_t* dst, int start_x, int count,
                        const SdfQuadSpanParams& p) {
    if (count <= 0) return;

    const float r_pos_x = std::min({(p.py > 0.0f) ? p.r_br : p.r_tr, p.hx, p.hy});
    const float r_neg_x = std::min({(p.py > 0.0f) ? p.r_bl : p.r_tl, p.hx, p.hy});
    const float abs_py_minus_hy = std::fabs(p.py) - p.hy;
    const float dr = p.grad_end.r - p.grad_start.r;
    const float dg = p.grad_end.g - p.grad_start.g;
    const float db = p.grad_end.b - p.grad_start.b;
    const float da = p.grad_end.a - p.grad_start.a;

    int i = 0;
    const __m256 v_lane_off = _mm256_setr_ps(0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f);
    const __m256 v_zero     = _mm256_setzero_ps();
    const __m256 v_one      = _mm256_set1_ps(1.0f);
    const __m256 v_half     = _mm256_set1_ps(0.5f);
    const __m256 v_255      = _mm256_set1_ps(255.0f);
    const __m256 v_sign_bit = _mm256_set1_ps(-0.0f);
    const __m256 v_cx       = _mm256_set1_ps(p.cx);
    const __m256 v_hx       = _mm256_set1_ps(p.hx);
    const __m256 v_r_pos    = _mm256_set1_ps(r_pos_x);
    const __m256 v_r_neg    = _mm256_set1_ps(r_neg_x);
    const __m256 v_py_hy    = _mm256_set1_ps(abs_py_minus_hy);
    const __m256 v_neg_bw   = _mm256_set1_ps(-p.border_width);

    const __m256i v_fill_r   = _mm256_set1_epi32(p.fill_r);
    const __m256i v_fill_g   = _mm256_set1_epi32(p.fill_g);
    const __m256i v_fill_b   = _mm256_set1_epi32(p.fill_b);
    const __m256i v_fill_a   = _mm256_set1_epi32(p.fill_a);
    const __m256i v_border_r = _mm256_set1_epi32(p.border_r);
    const __m256i v_border_g = _mm256_set1_epi32(p.border_g);
    const __m256i v_border_b = _mm256_set1_epi32(p.border_b);
    const __m256i v_border_a = _mm256_set1_epi32(p.border_a);

    const __m256 v_gx0  = _mm256_set1_ps(p.grad_x0);
    const __m256 v_ginv = _mm256_set1_ps(p.grad_inv_w);
    const __m256 v_gsr  = _mm256_set1_ps(p.grad_start.r);
    const __m256 v_gsg  = _mm256_set1_ps(p.grad_start.g);
    const __m256 v_gsb  = _mm256_set1_ps(p.grad_start.b);
    const __m256 v_gsa  = _mm256_set1_ps(p.grad_start.a);
    const __m256 v_gdr  = _mm256_set1_ps(dr);
    const __m256 v_gdg  = _mm256_set1_ps(dg);
    const __m256 v_gdb  = _mm256_set1_ps(db);
    const __m256 v_gda  = _mm256_set1_ps(da);

    for (; i + 8 <= count; i += 8) {
        const __m256 fx = _mm256_add_ps(_mm256_set1_ps(static_cast<float>(start_x + i)), v_lane_off);
        const __m256 px = _mm256_sub_ps(fx, v_cx);
        const __m256 r  = _mm256_blendv_ps(v_r_neg, v_r_pos, _mm256_cmp_ps(px, v_zero, _CMP_GT_OQ));

        const __m256 abs_px = _mm256_andnot_ps(v_sign_bit, px);
        const __m256 qx = _mm256_add_ps(_mm256_sub_ps(abs_px, v_hx), r);
        const __m256 qy = _mm256_add_ps(v_py_hy, r);

        const __m256 qx_pos = _mm256_max_ps(qx, v_zero);
        const __m256 qy_pos = _mm256_max_ps(qy, v_zero);
        const __m256 out_len = _mm256_sqrt_ps(
            _mm256_add_ps(_mm256_mul_ps(qx_pos, qx_pos), _mm256_mul_ps(qy_pos, qy_pos)));
        const __m256 in_dist = _mm256_min_ps(_mm256_max_ps(qx, qy), v_zero);
        const __m256 d = _mm256_sub_ps(_mm256_add_ps(out_len, in_dist), r);

        // Skip entire 8-pixel group if all pixels lie outside the rounded rect (`d >= 0.5f`).
        if (_mm256_movemask_ps(_mm256_cmp_ps(d, v_half, _CMP_LT_OQ)) == 0) {
            continue;
        }

        const __m256 cov_f = _mm256_min_ps(_mm256_max_ps(_mm256_sub_ps(v_half, d), v_zero), v_one);
        const __m256i cov_i = _mm256_cvtps_epi32(_mm256_mul_ps(cov_f, v_255));

        __m256i ri = v_fill_r;
        __m256i gi = v_fill_g;
        __m256i bi = v_fill_b;
        __m256i ai = v_fill_a;

        if (p.is_checkerboard) {
            const __m256 v_c_orig = _mm256_set1_ps(p.checker_origin_x);
            const __m256 v_c_cell = _mm256_set1_ps(std::max(1.0f, p.checker_cell_px));
            const __m256i v_c_rp  = _mm256_set1_epi32(p.checker_row_parity & 1);
            const __m256i v_one_i = _mm256_set1_epi32(1);
            const __m256 fl = _mm256_floor_ps(_mm256_div_ps(_mm256_sub_ps(fx, v_c_orig), v_c_cell));
            const __m256i ci = _mm256_cvttps_epi32(fl);
            const __m256i cmask = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_xor_si256(ci, v_c_rp), v_one_i), v_one_i);
            ri = _mm256_blendv_epi8(ri, _mm256_set1_epi32(p.fill2_r), cmask);
            gi = _mm256_blendv_epi8(gi, _mm256_set1_epi32(p.fill2_g), cmask);
            bi = _mm256_blendv_epi8(bi, _mm256_set1_epi32(p.fill2_b), cmask);
            ai = _mm256_blendv_epi8(ai, _mm256_set1_epi32(p.fill2_a), cmask);
        } else if (p.is_horiz_gradient) {
            const __m256 gt = _mm256_min_ps(
                _mm256_max_ps(_mm256_mul_ps(_mm256_sub_ps(fx, v_gx0), v_ginv), v_zero), v_one);
            ri = _mm256_cvtps_epi32(_mm256_mul_ps(
                _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_gsr, _mm256_mul_ps(v_gdr, gt)), v_zero), v_one), v_255));
            gi = _mm256_cvtps_epi32(_mm256_mul_ps(
                _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_gsg, _mm256_mul_ps(v_gdg, gt)), v_zero), v_one), v_255));
            bi = _mm256_cvtps_epi32(_mm256_mul_ps(
                _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_gsb, _mm256_mul_ps(v_gdb, gt)), v_zero), v_one), v_255));
            ai = _mm256_cvtps_epi32(_mm256_mul_ps(
                _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(v_gsa, _mm256_mul_ps(v_gda, gt)), v_zero), v_one), v_255));
        }

        if (p.has_border) {
            const __m256i bmask = _mm256_castps_si256(_mm256_cmp_ps(d, v_neg_bw, _CMP_GT_OQ));
            ri = _mm256_blendv_epi8(ri, v_border_r, bmask);
            gi = _mm256_blendv_epi8(gi, v_border_g, bmask);
            bi = _mm256_blendv_epi8(bi, v_border_b, bmask);
            ai = _mm256_blendv_epi8(ai, v_border_a, bmask);
        }

        // Exact `mul_u8(ai, cov_i)` in 32-bit lanes: `(ai * cov_i + 128) * 257 >> 16` == `((t) + (t >> 8)) >> 8`.
        const __m256i t_a = _mm256_add_epi32(_mm256_mullo_epi32(ai, cov_i), _mm256_set1_epi32(128));
        const __m256i eff_a = _mm256_srli_epi32(_mm256_add_epi32(t_a, _mm256_srli_epi32(t_a, 8)), 8);

        const __m256i src_bgra = _mm256_or_si256(
            _mm256_or_si256(bi, _mm256_slli_epi32(gi, 8)),
            _mm256_or_si256(_mm256_slli_epi32(ri, 16), _mm256_slli_epi32(eff_a, 24)));

        const __m256i d_dst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), avx2_blend8_straight_bgra(d_dst, src_bgra));
    }
    _mm256_zeroupper();

    if (i < count) {
        get_software_simd_ops_scalar().sdf_quad_span(dst + i, start_x + i, count - i, p);
    }
}

void avx2_blit_rgba8_1to1(uint32_t* dst, const uint8_t* src_rgba8, int count,
                          uint8_t tr, uint8_t tg, uint8_t tb, uint8_t ta,
                          bool premultiplied) {
    if (count <= 0 || ta == 0) return;

    const bool white_tint = (tr == 255 && tg == 255 && tb == 255 && ta == 255);
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_255  = _mm256_set1_epi16(255);
    const __m256i v_128  = _mm256_set1_epi16(128);
    const __m256i v_rgba_to_bgra = _mm256_setr_epi8(
        2, 1, 0, 3,  6, 5, 4, 7,  10, 9, 8, 11,  14, 13, 12, 15,
        2, 1, 0, 3,  6, 5, 4, 7,  10, 9, 8, 11,  14, 13, 12, 15);
    const __m256i v_alpha_mask = _mm256_set1_epi32(static_cast<int>(0xFF000000u));

    int i = 0;
    if (white_tint && !premultiplied) {
        for (; i + 8 <= count; i += 8) {
            const __m256i src_rgba = _mm256_loadu_si256(
                reinterpret_cast<const __m256i*>(src_rgba8 + static_cast<size_t>(i) * 4u));
            // Fast skip when all 8 source alphas are zero (e.g. glyph background cells).
            if (_mm256_testz_si256(src_rgba, v_alpha_mask)) {
                continue;
            }
            const __m256i src_bgra = _mm256_shuffle_epi8(src_rgba, v_rgba_to_bgra);
            // Fast store when all 8 source alphas are 255 (opaque texture span).
            if (_mm256_testc_si256(src_bgra, v_alpha_mask)) {
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), src_bgra);
                continue;
            }
            const __m256i d_dst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i),
                                avx2_blend8_straight_bgra(d_dst, src_bgra));
        }
        _mm256_zeroupper();
        for (; i < count; ++i) {
            const uint8_t* p = src_rgba8 + static_cast<size_t>(i) * 4u;
            if (p[3] == 255) dst[i] = avx2_pack_bgra(p[0], p[1], p[2], 255);
            else if (p[3] > 0) avx2_blend_scalar_straight(dst[i], p[0], p[1], p[2], p[3]);
        }
        return;
    }

    const __m256i v_tint_bgra16 = _mm256_setr_epi16(
        tb, tg, tr, ta,  tb, tg, tr, ta,
        tb, tg, tr, ta,  tb, tg, tr, ta);
    const __m256i v_ta_rgb_mask = _mm256_setr_epi16(
        ta, ta, ta, 255,  ta, ta, ta, 255,
        ta, ta, ta, 255,  ta, ta, ta, 255);

    for (; i + 8 <= count; i += 8) {
        const __m256i src_rgba = _mm256_loadu_si256(
            reinterpret_cast<const __m256i*>(src_rgba8 + static_cast<size_t>(i) * 4u));
        if (!premultiplied && _mm256_testz_si256(src_rgba, v_alpha_mask)) {
            continue;
        }
        if (premultiplied && _mm256_testz_si256(src_rgba, src_rgba)) {
            continue;
        }

        const __m256i src_bgra = _mm256_shuffle_epi8(src_rgba, v_rgba_to_bgra);
        __m256i s_lo = _mm256_unpacklo_epi8(src_bgra, v_zero);
        __m256i s_hi = _mm256_unpackhi_epi8(src_bgra, v_zero);

        // Apply per-channel tint: `mul_u8(c, tint_c)`.
        s_lo = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_lo, v_tint_bgra16), v_128));
        s_hi = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_hi, v_tint_bgra16), v_128));

        if (!premultiplied) {
            const __m256i tinted_bgra = _mm256_packus_epi16(s_lo, s_hi);
            const __m256i d_dst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i),
                                avx2_blend8_straight_bgra(d_dst, tinted_bgra));
        } else {
            // Premultiplied source RGB must also scale by `ta`.
            s_lo = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_lo, v_ta_rgb_mask), v_128));
            s_hi = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_hi, v_ta_rgb_mask), v_128));

            const __m256i d_dst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
            const __m256i d_lo = _mm256_unpacklo_epi8(d_dst, v_zero);
            const __m256i d_hi = _mm256_unpackhi_epi8(d_dst, v_zero);

            const __m256i inv_lo = _mm256_sub_epi16(v_255, avx2_splat_alpha_epi16(s_lo));
            const __m256i inv_hi = _mm256_sub_epi16(v_255, avx2_splat_alpha_epi16(s_hi));

            const __m256i rem_lo = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_lo, inv_lo), v_128));
            const __m256i rem_hi = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_hi, inv_hi), v_128));

            const __m256i out_lo = _mm256_min_epi16(_mm256_add_epi16(s_lo, rem_lo), v_255);
            const __m256i out_hi = _mm256_min_epi16(_mm256_add_epi16(s_hi, rem_hi), v_255);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_packus_epi16(out_lo, out_hi));
        }
    }
    _mm256_zeroupper();

    for (; i < count; ++i) {
        const uint8_t* p = src_rgba8 + static_cast<size_t>(i) * 4u;
        if (p[3] == 0 && !premultiplied) continue;
        if (premultiplied) {
            avx2_blend_scalar_premul(dst[i],
                                     avx2_mul_u8(avx2_mul_u8(p[0], tr), ta),
                                     avx2_mul_u8(avx2_mul_u8(p[1], tg), ta),
                                     avx2_mul_u8(avx2_mul_u8(p[2], tb), ta),
                                     avx2_mul_u8(p[3], ta));
        } else {
            avx2_blend_scalar_straight(dst[i],
                                       avx2_mul_u8(p[0], tr),
                                       avx2_mul_u8(p[1], tg),
                                       avx2_mul_u8(p[2], tb),
                                       avx2_mul_u8(p[3], ta));
        }
    }
}

void avx2_composite_layer_span(uint32_t* dst, const uint32_t* src_bgra, int count,
                               uint8_t opacity_u8) {
    if (count <= 0 || opacity_u8 == 0) return;

    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_255  = _mm256_set1_epi16(255);
    const __m256i v_128  = _mm256_set1_epi16(128);
    const __m256i v_op   = _mm256_set1_epi16(opacity_u8);

    int i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m256i src = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src_bgra + i));
        if (_mm256_testz_si256(src, src)) {
            continue;
        }
        __m256i s_lo = _mm256_unpacklo_epi8(src, v_zero);
        __m256i s_hi = _mm256_unpackhi_epi8(src, v_zero);
        if (opacity_u8 < 255) {
            s_lo = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_lo, v_op), v_128));
            s_hi = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(s_hi, v_op), v_128));
        }

        const __m256i d_dst = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        const __m256i d_lo = _mm256_unpacklo_epi8(d_dst, v_zero);
        const __m256i d_hi = _mm256_unpackhi_epi8(d_dst, v_zero);

        const __m256i inv_lo = _mm256_sub_epi16(v_255, avx2_splat_alpha_epi16(s_lo));
        const __m256i inv_hi = _mm256_sub_epi16(v_255, avx2_splat_alpha_epi16(s_hi));

        const __m256i rem_lo = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_lo, inv_lo), v_128));
        const __m256i rem_hi = avx2_div255_epu16(_mm256_add_epi16(_mm256_mullo_epi16(d_hi, inv_hi), v_128));

        const __m256i out_lo = _mm256_min_epi16(_mm256_add_epi16(s_lo, rem_lo), v_255);
        const __m256i out_hi = _mm256_min_epi16(_mm256_add_epi16(s_hi, rem_hi), v_255);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_packus_epi16(out_lo, out_hi));
    }
    _mm256_zeroupper();

    for (; i < count; ++i) {
        const uint32_t spx = src_bgra[i];
        if (spx == 0) continue;
        avx2_blend_scalar_premul(dst[i],
                                 avx2_mul_u8(static_cast<uint8_t>((spx >> 16) & 0xFFu), opacity_u8),
                                 avx2_mul_u8(static_cast<uint8_t>((spx >> 8) & 0xFFu), opacity_u8),
                                 avx2_mul_u8(static_cast<uint8_t>(spx & 0xFFu), opacity_u8),
                                 avx2_mul_u8(static_cast<uint8_t>((spx >> 24) & 0xFFu), opacity_u8));
    }
}

void avx2_swizzle_bgra_to_rgba(const uint8_t* src_bgra8, uint8_t* dst_rgba8, int count) {
    int i = 0;
    const __m256i v_shuf = _mm256_setr_epi8(
        2, 1, 0, 3,  6, 5, 4, 7,  10, 9, 8, 11,  14, 13, 12, 15,
        2, 1, 0, 3,  6, 5, 4, 7,  10, 9, 8, 11,  14, 13, 12, 15);
    for (; i + 8 <= count; i += 8) {
        const size_t off = static_cast<size_t>(i) * 4u;
        const __m256i s = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src_bgra8 + off));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst_rgba8 + off), _mm256_shuffle_epi8(s, v_shuf));
    }
    _mm256_zeroupper();
    for (; i < count; ++i) {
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

} // namespace

const SoftwareSimdOps* get_software_simd_ops_avx2() noexcept {
    static const SoftwareSimdOps kAvx2Ops = {
        SoftwareSimdIsa::Avx2,
        "AVX2",
        &avx2_fill_span,
        &avx2_horiz_gradient_span,
        &avx2_checkerboard_span,
        &avx2_sdf_quad_span,
        &avx2_blit_rgba8_1to1,
        &avx2_composite_layer_span,
        &avx2_swizzle_bgra_to_rgba
    };
    return &kAvx2Ops;
}

} // namespace prismaui

#if defined(__clang__)
#pragma clang attribute pop
#elif defined(__GNUC__)
#pragma GCC pop_options
#endif

#else

namespace prismaui {
const SoftwareSimdOps* get_software_simd_ops_avx2() noexcept { return nullptr; }
} // namespace prismaui

#endif
