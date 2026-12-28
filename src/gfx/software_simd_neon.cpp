#include "software_simd.h"

#if defined(__aarch64__) || defined(_M_ARM64) || defined(__ARM_NEON) || defined(__ARM_NEON__)

#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace prismaui {

namespace {

inline uint32_t neon_pack_bgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return static_cast<uint32_t>(b)
         | (static_cast<uint32_t>(g) << 8)
         | (static_cast<uint32_t>(r) << 16)
         | (static_cast<uint32_t>(a) << 24);
}

// Exact unsigned 16-bit division by 255 across 8 lanes: `(t + (t >> 8)) >> 8`.
inline uint8x8_t neon_div255_u16(uint16x8_t t_plus_128) noexcept {
    return vshrn_n_u16(vaddq_u16(t_plus_128, vshrq_n_u16(t_plus_128, 8)), 8);
}

// Exact 8-lane `mul_u8(a, b)`.
inline uint8x8_t neon_mul_u8(uint8x8_t a, uint8x8_t b) noexcept {
    const uint16x8_t t = vaddq_u16(vmull_u8(a, b), vdupq_n_u16(128));
    return neon_div255_u16(t);
}

inline float32x4_t neon_sqrt_f32(float32x4_t x) noexcept {
#if defined(__aarch64__) || defined(_M_ARM64)
    return vsqrtq_f32(x);
#else
    float lanes[4];
    vst1q_f32(lanes, x);
    for (int k = 0; k < 4; ++k) lanes[k] = std::sqrt(lanes[k]);
    return vld1q_f32(lanes);
#endif
}

inline uint32x4_t neon_round_f32_to_u32(float32x4_t v) noexcept {
    return vcvtq_u32_f32(vaddq_f32(v, vdupq_n_f32(0.5f)));
}

// Blends 8 deinterleaved straight-alpha pixels `(sr, sg, sb, sa)` over `dst[0..8)`.
inline void neon_blend8_straight_store(uint32_t* dst,
                                       uint8x8_t sr, uint8x8_t sg, uint8x8_t sb, uint8x8_t sa) noexcept {
    uint8x8x4_t d = vld4_u8(reinterpret_cast<const uint8_t*>(dst)); // val[0]=B, [1]=G, [2]=R, [3]=A
    const uint8x8_t inv = vmvn_u8(sa); // 255 - sa
    const uint16x8_t v128 = vdupq_n_u16(128);

    const uint16x8_t tb = vaddq_u16(vaddq_u16(vmull_u8(sb, sa), vmull_u8(d.val[0], inv)), v128);
    const uint16x8_t tg = vaddq_u16(vaddq_u16(vmull_u8(sg, sa), vmull_u8(d.val[1], inv)), v128);
    const uint16x8_t tr = vaddq_u16(vaddq_u16(vmull_u8(sr, sa), vmull_u8(d.val[2], inv)), v128);
    const uint16x8_t ta = vaddq_u16(vaddq_u16(vmull_u8(sa, vdup_n_u8(255)), vmull_u8(d.val[3], inv)), v128);

    uint8x8x4_t out;
    out.val[0] = neon_div255_u16(tb);
    out.val[1] = neon_div255_u16(tg);
    out.val[2] = neon_div255_u16(tr);
    out.val[3] = neon_div255_u16(ta);
    vst4_u8(reinterpret_cast<uint8_t*>(dst), out);
}

void neon_fill_span(uint32_t* dst, int count,
                    uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    if (count <= 0 || sa == 0) return;
    int i = 0;

    if (sa == 255) {
        const uint32_t px = neon_pack_bgra(sr, sg, sb, 255);
        const uint32x4_t vpx = vdupq_n_u32(px);
        for (; i + 8 <= count; i += 8) {
            vst1q_u32(dst + i, vpx);
            vst1q_u32(dst + i + 4, vpx);
        }
        for (; i + 4 <= count; i += 4) {
            vst1q_u32(dst + i, vpx);
        }
        for (; i < count; ++i) dst[i] = px;
        return;
    }

    const uint8x8_t v_inv = vdup_n_u8(static_cast<uint8_t>(255u - sa));
    const uint16x8_t v_b_add = vdupq_n_u16(static_cast<uint16_t>(static_cast<uint32_t>(sb) * sa + 128u));
    const uint16x8_t v_g_add = vdupq_n_u16(static_cast<uint16_t>(static_cast<uint32_t>(sg) * sa + 128u));
    const uint16x8_t v_r_add = vdupq_n_u16(static_cast<uint16_t>(static_cast<uint32_t>(sr) * sa + 128u));
    const uint16x8_t v_a_add = vdupq_n_u16(static_cast<uint16_t>(static_cast<uint32_t>(sa) * 255u + 128u));

    for (; i + 8 <= count; i += 8) {
        uint8x8x4_t d = vld4_u8(reinterpret_cast<const uint8_t*>(dst + i));
        uint8x8x4_t out;
        out.val[0] = neon_div255_u16(vaddq_u16(vmull_u8(d.val[0], v_inv), v_b_add));
        out.val[1] = neon_div255_u16(vaddq_u16(vmull_u8(d.val[1], v_inv), v_g_add));
        out.val[2] = neon_div255_u16(vaddq_u16(vmull_u8(d.val[2], v_inv), v_r_add));
        out.val[3] = neon_div255_u16(vaddq_u16(vmull_u8(d.val[3], v_inv), v_a_add));
        vst4_u8(reinterpret_cast<uint8_t*>(dst + i), out);
    }

    if (i < count) {
        get_software_simd_ops_scalar().fill_span(dst + i, count - i, sr, sg, sb, sa);
    }
}

void neon_horiz_gradient_span(uint32_t* dst, int start_x, int count,
                              float x0, float inv_w,
                              Color c_start, Color c_end) {
    if (count <= 0) return;
    int i = 0;

    static constexpr float kOff0[4] = {0.5f, 1.5f, 2.5f, 3.5f};
    static constexpr float kOff1[4] = {4.5f, 5.5f, 6.5f, 7.5f};
    const float32x4_t v_off0 = vld1q_f32(kOff0);
    const float32x4_t v_off1 = vld1q_f32(kOff1);
    const float32x4_t v_zero = vdupq_n_f32(0.0f);
    const float32x4_t v_one  = vdupq_n_f32(1.0f);
    const float32x4_t v_255  = vdupq_n_f32(255.0f);
    const float32x4_t v_x0   = vdupq_n_f32(x0);
    const float32x4_t v_invw = vdupq_n_f32(inv_w);

    const float32x4_t v_sr = vdupq_n_f32(c_start.r);
    const float32x4_t v_sg = vdupq_n_f32(c_start.g);
    const float32x4_t v_sb = vdupq_n_f32(c_start.b);
    const float32x4_t v_sa = vdupq_n_f32(c_start.a);
    const float32x4_t v_dr = vdupq_n_f32(c_end.r - c_start.r);
    const float32x4_t v_dg = vdupq_n_f32(c_end.g - c_start.g);
    const float32x4_t v_db = vdupq_n_f32(c_end.b - c_start.b);
    const float32x4_t v_da = vdupq_n_f32(c_end.a - c_start.a);

    auto eval_chan = [&](float32x4_t s, float32x4_t d, float32x4_t gt0, float32x4_t gt1) -> uint8x8_t {
        const float32x4_t c0 = vminq_f32(vmaxq_f32(vmlaq_f32(s, d, gt0), v_zero), v_one);
        const float32x4_t c1 = vminq_f32(vmaxq_f32(vmlaq_f32(s, d, gt1), v_zero), v_one);
        const uint16x4_t u0 = vmovn_u32(neon_round_f32_to_u32(vmulq_f32(c0, v_255)));
        const uint16x4_t u1 = vmovn_u32(neon_round_f32_to_u32(vmulq_f32(c1, v_255)));
        return vqmovn_u16(vcombine_u16(u0, u1));
    };

    for (; i + 8 <= count; i += 8) {
        const float32x4_t base = vdupq_n_f32(static_cast<float>(start_x + i));
        const float32x4_t gt0 = vminq_f32(vmaxq_f32(vmulq_f32(vsubq_f32(vaddq_f32(base, v_off0), v_x0), v_invw), v_zero), v_one);
        const float32x4_t gt1 = vminq_f32(vmaxq_f32(vmulq_f32(vsubq_f32(vaddq_f32(base, v_off1), v_x0), v_invw), v_zero), v_one);

        const uint8x8_t r8 = eval_chan(v_sr, v_dr, gt0, gt1);
        const uint8x8_t g8 = eval_chan(v_sg, v_dg, gt0, gt1);
        const uint8x8_t b8 = eval_chan(v_sb, v_db, gt0, gt1);
        const uint8x8_t a8 = eval_chan(v_sa, v_da, gt0, gt1);
        neon_blend8_straight_store(dst + i, r8, g8, b8, a8);
    }

    if (i < count) {
        get_software_simd_ops_scalar().horiz_gradient_span(dst + i, start_x + i, count - i, x0, inv_w, c_start, c_end);
    }
}

void neon_checkerboard_span(uint32_t* dst, int start_x, int count,
                            float origin_x, float cell_px, int row_parity,
                            uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                            uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    if (count <= 0) return;
    if (a0 == 0 && a1 == 0) return;

    const float safe_cell = std::max(1.0f, cell_px);
    const int rp = row_parity & 1;
    int i = 0;

#if defined(__aarch64__) || defined(_M_ARM64)
    static constexpr float kOff0[4] = {0.5f, 1.5f, 2.5f, 3.5f};
    static constexpr float kOff1[4] = {4.5f, 5.5f, 6.5f, 7.5f};
    const float32x4_t v_off0 = vld1q_f32(kOff0);
    const float32x4_t v_off1 = vld1q_f32(kOff1);
    const float32x4_t v_orig = vdupq_n_f32(origin_x);
    const float32x4_t v_cell = vdupq_n_f32(safe_cell);
    const int32x4_t v_rp     = vdupq_n_s32(rp);
    const int32x4_t v_one_i  = vdupq_n_s32(1);

    if (a0 == 255 && a1 == 255) {
        const uint32x4_t v_px0 = vdupq_n_u32(neon_pack_bgra(r0, g0, b0, 255));
        const uint32x4_t v_px1 = vdupq_n_u32(neon_pack_bgra(r1, g1, b1, 255));
        for (; i + 8 <= count; i += 8) {
            const float32x4_t base = vdupq_n_f32(static_cast<float>(start_x + i));
            const int32x4_t c0 = vcvtq_s32_f32(vrndmq_f32(vdivq_f32(vsubq_f32(vaddq_f32(base, v_off0), v_orig), v_cell)));
            const int32x4_t c1 = vcvtq_s32_f32(vrndmq_f32(vdivq_f32(vsubq_f32(vaddq_f32(base, v_off1), v_orig), v_cell)));
            const uint32x4_t m0 = vceqq_s32(vandq_s32(veorq_s32(c0, v_rp), v_one_i), v_one_i);
            const uint32x4_t m1 = vceqq_s32(vandq_s32(veorq_s32(c1, v_rp), v_one_i), v_one_i);
            vst1q_u32(dst + i,     vbslq_u32(m0, v_px1, v_px0));
            vst1q_u32(dst + i + 4, vbslq_u32(m1, v_px1, v_px0));
        }
        for (; i + 4 <= count; i += 4) {
            const float32x4_t base = vdupq_n_f32(static_cast<float>(start_x + i));
            const int32x4_t c0 = vcvtq_s32_f32(vrndmq_f32(vdivq_f32(vsubq_f32(vaddq_f32(base, v_off0), v_orig), v_cell)));
            const uint32x4_t m0 = vceqq_s32(vandq_s32(veorq_s32(c0, v_rp), v_one_i), v_one_i);
            vst1q_u32(dst + i, vbslq_u32(m0, v_px1, v_px0));
        }
    } else {
        const uint8x8_t vr0 = vdup_n_u8(r0), vg0 = vdup_n_u8(g0), vb0 = vdup_n_u8(b0), va0 = vdup_n_u8(a0);
        const uint8x8_t vr1 = vdup_n_u8(r1), vg1 = vdup_n_u8(g1), vb1 = vdup_n_u8(b1), va1 = vdup_n_u8(a1);
        for (; i + 8 <= count; i += 8) {
            const float32x4_t base = vdupq_n_f32(static_cast<float>(start_x + i));
            const int32x4_t c0 = vcvtq_s32_f32(vrndmq_f32(vdivq_f32(vsubq_f32(vaddq_f32(base, v_off0), v_orig), v_cell)));
            const int32x4_t c1 = vcvtq_s32_f32(vrndmq_f32(vdivq_f32(vsubq_f32(vaddq_f32(base, v_off1), v_orig), v_cell)));
            const uint16x4_t m0_16 = vmovn_u32(vceqq_s32(vandq_s32(veorq_s32(c0, v_rp), v_one_i), v_one_i));
            const uint16x4_t m1_16 = vmovn_u32(vceqq_s32(vandq_s32(veorq_s32(c1, v_rp), v_one_i), v_one_i));
            const uint8x8_t m8 = vmovn_u16(vcombine_u16(m0_16, m1_16));
            neon_blend8_straight_store(dst + i,
                                       vbsl_u8(m8, vr1, vr0),
                                       vbsl_u8(m8, vg1, vg0),
                                       vbsl_u8(m8, vb1, vb0),
                                       vbsl_u8(m8, va1, va0));
        }
    }
#endif

    if (i < count) {
        get_software_simd_ops_scalar().checkerboard_span(
            dst + i, start_x + i, count - i, origin_x, safe_cell, rp,
            r0, g0, b0, a0, r1, g1, b1, a1);
    }
}

void neon_sdf_quad_span(uint32_t* dst, int start_x, int count,
                        const SdfQuadSpanParams& p) {
    if (count <= 0) return;

    const float r_pos_x = std::min({(p.py > 0.0f) ? p.r_br : p.r_tr, p.hx, p.hy});
    const float r_neg_x = std::min({(p.py > 0.0f) ? p.r_bl : p.r_tl, p.hx, p.hy});
    const float abs_py_minus_hy = std::fabs(p.py) - p.hy;
    const float dr = p.grad_end.r - p.grad_start.r;
    const float dg = p.grad_end.g - p.grad_start.g;
    const float db = p.grad_end.b - p.grad_start.b;
    const float da = p.grad_end.a - p.grad_start.a;

    static constexpr float kOff[4] = {0.5f, 1.5f, 2.5f, 3.5f};
    const float32x4_t v_off    = vld1q_f32(kOff);
    const float32x4_t v_zero   = vdupq_n_f32(0.0f);
    const float32x4_t v_one    = vdupq_n_f32(1.0f);
    const float32x4_t v_half   = vdupq_n_f32(0.5f);
    const float32x4_t v_255    = vdupq_n_f32(255.0f);
    const float32x4_t v_cx     = vdupq_n_f32(p.cx);
    const float32x4_t v_hx     = vdupq_n_f32(p.hx);
    const float32x4_t v_r_pos  = vdupq_n_f32(r_pos_x);
    const float32x4_t v_r_neg  = vdupq_n_f32(r_neg_x);
    const float32x4_t v_py_hy  = vdupq_n_f32(abs_py_minus_hy);
    const float32x4_t v_neg_bw = vdupq_n_f32(-p.border_width);

    int i = 0;
    for (; i + 4 <= count; i += 4) {
        const float32x4_t fx = vaddq_f32(vdupq_n_f32(static_cast<float>(start_x + i)), v_off);
        const float32x4_t px = vsubq_f32(fx, v_cx);
        const float32x4_t r  = vbslq_f32(vcgtq_f32(px, v_zero), v_r_pos, v_r_neg);

        const float32x4_t qx = vaddq_f32(vsubq_f32(vabsq_f32(px), v_hx), r);
        const float32x4_t qy = vaddq_f32(v_py_hy, r);

        const float32x4_t qx_pos = vmaxq_f32(qx, v_zero);
        const float32x4_t qy_pos = vmaxq_f32(qy, v_zero);
        const float32x4_t out_len = neon_sqrt_f32(vmlaq_f32(vmulq_f32(qx_pos, qx_pos), qy_pos, qy_pos));
        const float32x4_t in_dist = vminq_f32(vmaxq_f32(qx, qy), v_zero);
        const float32x4_t d = vsubq_f32(vaddq_f32(out_len, in_dist), r);

        const uint32x4_t inside_cmp = vcltq_f32(d, v_half);
        const uint32x2_t any_pair = vorr_u32(vget_low_u32(inside_cmp), vget_high_u32(inside_cmp));
        if (vget_lane_u32(vpmax_u32(any_pair, any_pair), 0) == 0u) {
            continue;
        }

        const float32x4_t cov_f = vminq_f32(vmaxq_f32(vsubq_f32(v_half, d), v_zero), v_one);
        uint32_t cov_lanes[4];
        vst1q_u32(cov_lanes, neon_round_f32_to_u32(vmulq_f32(cov_f, v_255)));

        uint32_t border_lanes[4] = {0, 0, 0, 0};
        if (p.has_border) {
            vst1q_u32(border_lanes, vcgtq_f32(d, v_neg_bw));
        }

        float fx_lanes[4];
        vst1q_f32(fx_lanes, fx);

        for (int k = 0; k < 4; ++k) {
            const uint8_t cov = static_cast<uint8_t>(cov_lanes[k]);
            if (cov == 0) continue;
            uint8_t sr = p.fill_r, sg = p.fill_g, sb = p.fill_b, sa = p.fill_a;
            if (p.has_border && border_lanes[k] != 0u) {
                sr = p.border_r; sg = p.border_g; sb = p.border_b; sa = p.border_a;
            } else if (p.is_checkerboard) {
                const float safe_cell = std::max(1.0f, p.checker_cell_px);
                const int cx_idx = static_cast<int>(std::floor((fx_lanes[k] - p.checker_origin_x) / safe_cell));
                if ((cx_idx ^ p.checker_row_parity) & 1) {
                    sr = p.fill2_r; sg = p.fill2_g; sb = p.fill2_b; sa = p.fill2_a;
                }
            } else if (p.is_horiz_gradient) {
                const float gt = std::clamp((fx_lanes[k] - p.grad_x0) * p.grad_inv_w, 0.0f, 1.0f);
                auto to_u8 = [](float v) -> uint8_t {
                    return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
                };
                sr = to_u8(p.grad_start.r + dr * gt);
                sg = to_u8(p.grad_start.g + dg * gt);
                sb = to_u8(p.grad_start.b + db * gt);
                sa = to_u8(p.grad_start.a + da * gt);
            }
            const uint32_t t = static_cast<uint32_t>(sa) * cov + 128u;
            const uint8_t eff_a = static_cast<uint8_t>((t + (t >> 8)) >> 8);
            if (eff_a > 0) {
                get_software_simd_ops_scalar().fill_span(dst + i + k, 1, sr, sg, sb, eff_a);
            }
        }
    }

    if (i < count) {
        get_software_simd_ops_scalar().sdf_quad_span(dst + i, start_x + i, count - i, p);
    }
}

void neon_blit_rgba8_1to1(uint32_t* dst, const uint8_t* src_rgba8, int count,
                          uint8_t tr, uint8_t tg, uint8_t tb, uint8_t ta,
                          bool premultiplied) {
    if (count <= 0 || ta == 0) return;

    const bool white_tint = (tr == 255 && tg == 255 && tb == 255 && ta == 255);
    const uint8x8_t v_tr = vdup_n_u8(tr);
    const uint8x8_t v_tg = vdup_n_u8(tg);
    const uint8x8_t v_tb = vdup_n_u8(tb);
    const uint8x8_t v_ta = vdup_n_u8(ta);
    const uint16x8_t v_128 = vdupq_n_u16(128);

    int i = 0;
    for (; i + 8 <= count; i += 8) {
        const uint8x8x4_t s = vld4_u8(src_rgba8 + static_cast<size_t>(i) * 4u); // [0]=R,[1]=G,[2]=B,[3]=A
        uint64_t a_bits = 0;
        vst1_u8(reinterpret_cast<uint8_t*>(&a_bits), s.val[3]);
        if (!premultiplied && a_bits == 0ull) {
            continue;
        }
        if (white_tint && !premultiplied && a_bits == 0xFFFFFFFFFFFFFFFFull) {
            uint8x8x4_t bgra;
            bgra.val[0] = s.val[2];
            bgra.val[1] = s.val[1];
            bgra.val[2] = s.val[0];
            bgra.val[3] = s.val[3];
            vst4_u8(reinterpret_cast<uint8_t*>(dst + i), bgra);
            continue;
        }

        uint8x8_t sr = white_tint ? s.val[0] : neon_mul_u8(s.val[0], v_tr);
        uint8x8_t sg = white_tint ? s.val[1] : neon_mul_u8(s.val[1], v_tg);
        uint8x8_t sb = white_tint ? s.val[2] : neon_mul_u8(s.val[2], v_tb);
        uint8x8_t sa = white_tint ? s.val[3] : neon_mul_u8(s.val[3], v_ta);

        if (!premultiplied) {
            neon_blend8_straight_store(dst + i, sr, sg, sb, sa);
        } else {
            if (ta < 255) {
                sr = neon_mul_u8(sr, v_ta);
                sg = neon_mul_u8(sg, v_ta);
                sb = neon_mul_u8(sb, v_ta);
            }
            const uint8x8x4_t d = vld4_u8(reinterpret_cast<const uint8_t*>(dst + i));
            const uint8x8_t inv = vmvn_u8(sa);
            uint8x8x4_t out;
            out.val[0] = vqadd_u8(sb, neon_div255_u16(vaddq_u16(vmull_u8(d.val[0], inv), v_128)));
            out.val[1] = vqadd_u8(sg, neon_div255_u16(vaddq_u16(vmull_u8(d.val[1], inv), v_128)));
            out.val[2] = vqadd_u8(sr, neon_div255_u16(vaddq_u16(vmull_u8(d.val[2], inv), v_128)));
            out.val[3] = vqadd_u8(sa, neon_div255_u16(vaddq_u16(vmull_u8(d.val[3], inv), v_128)));
            vst4_u8(reinterpret_cast<uint8_t*>(dst + i), out);
        }
    }

    if (i < count) {
        get_software_simd_ops_scalar().blit_rgba8_1to1(
            dst + i, src_rgba8 + static_cast<size_t>(i) * 4u, count - i, tr, tg, tb, ta, premultiplied);
    }
}

void neon_composite_layer_span(uint32_t* dst, const uint32_t* src_bgra, int count,
                               uint8_t opacity_u8) {
    if (count <= 0 || opacity_u8 == 0) return;

    const uint8x8_t v_op  = vdup_n_u8(opacity_u8);
    const uint16x8_t v_128 = vdupq_n_u16(128);

    int i = 0;
    for (; i + 8 <= count; i += 8) {
        uint8x8x4_t s = vld4_u8(reinterpret_cast<const uint8_t*>(src_bgra + i));
        uint64_t any_bits = 0;
        const uint8x8_t or_all = vorr_u8(vorr_u8(s.val[0], s.val[1]), vorr_u8(s.val[2], s.val[3]));
        vst1_u8(reinterpret_cast<uint8_t*>(&any_bits), or_all);
        if (any_bits == 0ull) continue;

        if (opacity_u8 < 255) {
            s.val[0] = neon_mul_u8(s.val[0], v_op);
            s.val[1] = neon_mul_u8(s.val[1], v_op);
            s.val[2] = neon_mul_u8(s.val[2], v_op);
            s.val[3] = neon_mul_u8(s.val[3], v_op);
        }

        const uint8x8x4_t d = vld4_u8(reinterpret_cast<const uint8_t*>(dst + i));
        const uint8x8_t inv = vmvn_u8(s.val[3]);
        uint8x8x4_t out;
        out.val[0] = vqadd_u8(s.val[0], neon_div255_u16(vaddq_u16(vmull_u8(d.val[0], inv), v_128)));
        out.val[1] = vqadd_u8(s.val[1], neon_div255_u16(vaddq_u16(vmull_u8(d.val[1], inv), v_128)));
        out.val[2] = vqadd_u8(s.val[2], neon_div255_u16(vaddq_u16(vmull_u8(d.val[2], inv), v_128)));
        out.val[3] = vqadd_u8(s.val[3], neon_div255_u16(vaddq_u16(vmull_u8(d.val[3], inv), v_128)));
        vst4_u8(reinterpret_cast<uint8_t*>(dst + i), out);
    }

    if (i < count) {
        get_software_simd_ops_scalar().composite_layer_span(dst + i, src_bgra + i, count - i, opacity_u8);
    }
}

void neon_swizzle_bgra_to_rgba(const uint8_t* src_bgra8, uint8_t* dst_rgba8, int count) {
    int i = 0;
    for (; i + 8 <= count; i += 8) {
        const size_t off = static_cast<size_t>(i) * 4u;
        uint8x8x4_t s = vld4_u8(src_bgra8 + off);
        std::swap(s.val[0], s.val[2]);
        vst4_u8(dst_rgba8 + off, s);
    }
    if (i < count) {
        get_software_simd_ops_scalar().swizzle_bgra_to_rgba(
            src_bgra8 + static_cast<size_t>(i) * 4u,
            dst_rgba8 + static_cast<size_t>(i) * 4u,
            count - i);
    }
}

} // namespace

const SoftwareSimdOps* get_software_simd_ops_neon() noexcept {
    static const SoftwareSimdOps kNeonOps = {
        SoftwareSimdIsa::Neon,
        "NEON",
        &neon_fill_span,
        &neon_horiz_gradient_span,
        &neon_checkerboard_span,
        &neon_sdf_quad_span,
        &neon_blit_rgba8_1to1,
        &neon_composite_layer_span,
        &neon_swizzle_bgra_to_rgba
    };
    return &kNeonOps;
}

} // namespace prismaui

#else

namespace prismaui {
const SoftwareSimdOps* get_software_simd_ops_neon() noexcept { return nullptr; }
} // namespace prismaui

#endif
