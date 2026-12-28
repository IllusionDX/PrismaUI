#include "prismaui/gfx/path.h"

#include <algorithm>
#include <cmath>

namespace prismaui {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kFlatnessTol = 0.25f;

inline float vec_len(Vec2 v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

inline Vec2 vec_norm(Vec2 v) noexcept {
    float l = vec_len(v);
    return (l > 1e-6f) ? Vec2{v.x / l, v.y / l} : Vec2{1.0f, 0.0f};
}

inline float vec_cross(Vec2 a, Vec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

inline float vec_dot(Vec2 a, Vec2 b) noexcept {
    return a.x * b.x + a.y * b.y;
}

inline void push_tri(std::vector<PathVertex>& out, PathVertex a, PathVertex b, PathVertex c) {
    out.push_back(a);
    out.push_back(b);
    out.push_back(c);
}

inline void push_quad_verts(std::vector<PathVertex>& out, PathVertex a, PathVertex b, PathVertex c, PathVertex d) {
    push_tri(out, a, b, c);
    push_tri(out, a, c, d);
}

void flatten_quad_bezier(Vec2 p0, Vec2 p1, Vec2 p2, std::vector<Vec2>& pts, int depth = 0) {
    const Vec2 mid{(p0.x + 2.0f * p1.x + p2.x) * 0.25f, (p0.y + 2.0f * p1.y + p2.y) * 0.25f};
    const Vec2 chord{(p0.x + p2.x) * 0.5f, (p0.y + p2.y) * 0.5f};
    const float dx = mid.x - chord.x;
    const float dy = mid.y - chord.y;
    if ((dx * dx + dy * dy) <= (kFlatnessTol * kFlatnessTol) || depth >= 10) {
        pts.push_back(p2);
        return;
    }
    const Vec2 p01{(p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f};
    const Vec2 p12{(p1.x + p2.x) * 0.5f, (p1.y + p2.y) * 0.5f};
    const Vec2 p012{(p01.x + p12.x) * 0.5f, (p01.y + p12.y) * 0.5f};
    flatten_quad_bezier(p0, p01, p012, pts, depth + 1);
    flatten_quad_bezier(p012, p12, p2, pts, depth + 1);
}

void flatten_cubic_bezier(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, std::vector<Vec2>& pts, int depth = 0) {
    const float ux = 3.0f * p1.x - 2.0f * p0.x - p3.x;
    const float uy = 3.0f * p1.y - 2.0f * p0.y - p3.y;
    const float vx = 3.0f * p2.x - 2.0f * p3.x - p0.x;
    const float vy = 3.0f * p2.y - 2.0f * p3.y - p0.y;
    const float err2 = std::max(ux * ux, vx * vx) + std::max(uy * uy, vy * vy);
    if (err2 <= (16.0f * kFlatnessTol * kFlatnessTol) || depth >= 10) {
        pts.push_back(p3);
        return;
    }
    const Vec2 p01{(p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f};
    const Vec2 p12{(p1.x + p2.x) * 0.5f, (p1.y + p2.y) * 0.5f};
    const Vec2 p23{(p2.x + p3.x) * 0.5f, (p2.y + p3.y) * 0.5f};
    const Vec2 p012{(p01.x + p12.x) * 0.5f, (p01.y + p12.y) * 0.5f};
    const Vec2 p123{(p12.x + p23.x) * 0.5f, (p12.y + p23.y) * 0.5f};
    const Vec2 p0123{(p012.x + p123.x) * 0.5f, (p012.y + p123.y) * 0.5f};
    flatten_cubic_bezier(p0, p01, p012, p0123, pts, depth + 1);
    flatten_cubic_bezier(p0123, p123, p23, p3, pts, depth + 1);
}

bool point_in_tri(Vec2 p, Vec2 a, Vec2 b, Vec2 c) noexcept {
    const float c0 = vec_cross(b - a, p - a);
    const float c1 = vec_cross(c - b, p - b);
    const float c2 = vec_cross(a - c, p - c);
    const bool has_neg = (c0 < -1e-5f) || (c1 < -1e-5f) || (c2 < -1e-5f);
    const bool has_pos = (c0 >  1e-5f) || (c1 >  1e-5f) || (c2 >  1e-5f);
    return !(has_neg && has_pos);
}

} // namespace

void PathBuilder::clear() {
    contours_.clear();
    need_new_contour_ = true;
}

PathBuilder::Contour& PathBuilder::ensure_open_contour(Vec2 start_fallback) {
    if (need_new_contour_ || contours_.empty() || contours_.back().closed) {
        contours_.push_back(Contour{});
        contours_.back().points.push_back(start_fallback);
        need_new_contour_ = false;
    }
    return contours_.back();
}

PathBuilder& PathBuilder::move_to(Vec2 p) {
    if (!contours_.empty() && !contours_.back().closed && contours_.back().points.size() == 1) {
        contours_.back().points[0] = p;
    } else {
        contours_.push_back(Contour{{p}, false});
    }
    need_new_contour_ = false;
    return *this;
}

PathBuilder& PathBuilder::line_to(Vec2 p) {
    Contour& c = ensure_open_contour(p);
    if (c.points.empty() || vec_len(p - c.points.back()) > 1e-4f) {
        c.points.push_back(p);
    }
    return *this;
}

PathBuilder& PathBuilder::quad_to(Vec2 ctrl, Vec2 to) {
    Contour& c = ensure_open_contour(ctrl);
    flatten_quad_bezier(c.points.back(), ctrl, to, c.points);
    return *this;
}

PathBuilder& PathBuilder::cubic_to(Vec2 c1, Vec2 c2, Vec2 to) {
    Contour& c = ensure_open_contour(c1);
    flatten_cubic_bezier(c.points.back(), c1, c2, to, c.points);
    return *this;
}

PathBuilder& PathBuilder::arc(Vec2 center, float radius, float start_angle_rad, float sweep_angle_rad) {
    if (radius <= 0.0f) return *this;
    const int steps = std::clamp(
        static_cast<int>(std::ceil(std::fabs(sweep_angle_rad) * std::max(4.0f, std::sqrt(radius) * 3.0f))),
        4, 256);
    const Vec2 start_pt{
        center.x + std::cos(start_angle_rad) * radius,
        center.y + std::sin(start_angle_rad) * radius
    };
    if (need_new_contour_ || contours_.empty() || contours_.back().closed) {
        move_to(start_pt);
    } else {
        line_to(start_pt);
    }
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float ang = start_angle_rad + sweep_angle_rad * t;
        line_to({center.x + std::cos(ang) * radius, center.y + std::sin(ang) * radius});
    }
    return *this;
}

PathBuilder& PathBuilder::arc_to(Vec2 p1, Vec2 p2, float radius) {
    Contour& c = ensure_open_contour(p1);
    const Vec2 p0 = c.points.back();
    if (radius <= 1e-4f) return line_to(p1);

    const Vec2 d0 = vec_norm(p0 - p1);
    const Vec2 d1 = vec_norm(p2 - p1);
    const float cross = vec_cross(d0, d1);
    const float cos_a = std::clamp(vec_dot(d0, d1), -1.0f, 1.0f);
    if (std::fabs(cross) <= 1e-5f || cos_a < -0.9999f) {
        return line_to(p1);
    }
    const float half_a = std::acos(cos_a) * 0.5f;
    const float dist = radius / std::tan(half_a);
    const Vec2 t0 = p1 + d0 * dist;
    const Vec2 t1 = p1 + d1 * dist;
    const Vec2 bisector = vec_norm(d0 + d1);
    const Vec2 center = p1 + bisector * (radius / std::sin(half_a));
    const float a0 = std::atan2(t0.y - center.y, t0.x - center.x);
    const float a1 = std::atan2(t1.y - center.y, t1.x - center.x);
    float sweep = a1 - a0;
    if (cross < 0.0f && sweep < 0.0f) sweep += 2.0f * kPi;
    else if (cross > 0.0f && sweep > 0.0f) sweep -= 2.0f * kPi;

    line_to(t0);
    return arc(center, radius, a0, sweep);
}

PathBuilder& PathBuilder::rect(Rect r) {
    if (r.empty()) return *this;
    move_to({r.x, r.y});
    line_to({r.right(), r.y});
    line_to({r.right(), r.bottom()});
    line_to({r.x, r.bottom()});
    return close();
}

PathBuilder& PathBuilder::rounded_rect(Rect r, Corners radii) {
    if (r.empty()) return *this;
    const float max_r = std::min(r.w, r.h) * 0.5f;
    const float tl = std::clamp(radii.tl, 0.0f, max_r);
    const float tr = std::clamp(radii.tr, 0.0f, max_r);
    const float br = std::clamp(radii.br, 0.0f, max_r);
    const float bl = std::clamp(radii.bl, 0.0f, max_r);
    if (tl <= 0.1f && tr <= 0.1f && br <= 0.1f && bl <= 0.1f) {
        return rect(r);
    }
    move_to({r.x + tl, r.y});
    line_to({r.right() - tr, r.y});
    if (tr > 0.0f) arc({r.right() - tr, r.y + tr}, tr, -kPi * 0.5f, kPi * 0.5f);
    line_to({r.right(), r.bottom() - br});
    if (br > 0.0f) arc({r.right() - br, r.bottom() - br}, br, 0.0f, kPi * 0.5f);
    line_to({r.x + bl, r.bottom()});
    if (bl > 0.0f) arc({r.x + bl, r.bottom() - bl}, bl, kPi * 0.5f, kPi * 0.5f);
    line_to({r.x, r.y + tl});
    if (tl > 0.0f) arc({r.x + tl, r.y + tl}, tl, kPi, kPi * 0.5f);
    return close();
}

PathBuilder& PathBuilder::circle(Vec2 center, float radius) {
    if (radius <= 0.0f) return *this;
    move_to({center.x + radius, center.y});
    arc(center, radius, 0.0f, 2.0f * kPi);
    return close();
}

PathBuilder& PathBuilder::close() {
    if (!contours_.empty() && !contours_.back().closed) {
        auto& pts = contours_.back().points;
        if (pts.size() > 1 && vec_len(pts.back() - pts.front()) <= 1e-3f) {
            pts.pop_back();
        }
        contours_.back().closed = true;
    }
    need_new_contour_ = true;
    return *this;
}

void PathBuilder::build_stroke(Color color, const StrokeStyle& style,
                               std::vector<PathVertex>& out_vertices,
                               const Affine2D& transform) const {
    if (color.is_transparent() || style.width <= 0.0f) return;

    const float scale_est = std::max(0.01f, transform.uniform_scale());
    const float aa_fringe = style.anti_alias ? (1.0f / scale_est) : 0.0f;
    float eff_width = style.width;
    Color core_col = color;
    if (style.anti_alias && eff_width * scale_est < 1.0f) {
        core_col = core_col.mul_alpha(std::clamp(eff_width * scale_est, 0.0f, 1.0f));
        eff_width = 1.0f / scale_est;
    }
    const Color zero_col = core_col.with_alpha(0.0f);
    const float hw = std::max(0.0f, eff_width * 0.5f - aa_fringe * 0.5f);
    const float ow = hw + aa_fringe;

    auto vtx = [&](Vec2 p, Color c) -> PathVertex {
        return {transform.apply(p), c};
    };

    auto emit_fan_cap = [&](Vec2 center, Vec2 dir_out, Vec2 n_left) {
        const int steps = std::clamp(static_cast<int>(std::ceil(ow * scale_est * 1.5f)), 6, 32);
        const float base_ang = std::atan2(n_left.y, n_left.x);
        const float out_ang = std::atan2(dir_out.y, dir_out.x);
        // Sweep from +n_left around dir_out to -n_left (-pi or +pi toward dir_out)
        float diff = out_ang - base_ang;
        while (diff > kPi) diff -= 2.0f * kPi;
        while (diff < -kPi) diff += 2.0f * kPi;
        const float total_sweep = (diff >= 0.0f) ? kPi : -kPi;

        Vec2 prev_dir = n_left;
        for (int s = 1; s <= steps; ++s) {
            const float ang = base_ang + total_sweep * (static_cast<float>(s) / static_cast<float>(steps));
            const Vec2 cur_dir{std::cos(ang), std::sin(ang)};
            if (hw > 0.0f) {
                push_tri(out_vertices, vtx(center, core_col),
                         vtx(center + prev_dir * hw, core_col),
                         vtx(center + cur_dir * hw, core_col));
            }
            if (aa_fringe > 0.0f) {
                push_quad_verts(out_vertices,
                                vtx(center + prev_dir * hw, core_col),
                                vtx(center + cur_dir * hw, core_col),
                                vtx(center + cur_dir * ow, zero_col),
                                vtx(center + prev_dir * ow, zero_col));
            }
            prev_dir = cur_dir;
        }
    };

    for (const auto& contour : contours_) {
        std::vector<Vec2> pts = contour.points;
        if (pts.size() < 2) continue;
        if (contour.closed && vec_len(pts.back() - pts.front()) <= 1e-4f) {
            pts.pop_back();
        }
        if (pts.size() < 2) continue;

        const size_t n = pts.size();
        const size_t seg_count = contour.closed ? n : (n - 1);

        std::vector<Vec2> seg_dirs(seg_count);
        std::vector<Vec2> seg_norms(seg_count);
        for (size_t i = 0; i < seg_count; ++i) {
            const Vec2 a = pts[i];
            const Vec2 b = pts[(i + 1) % n];
            const Vec2 d = vec_norm(b - a);
            seg_dirs[i] = d;
            seg_norms[i] = {-d.y, d.x}; // Left normal
        }

        // Compute per-vertex miter offset vector (normalized bisector * miter_scale)
        std::vector<Vec2> miter_vec(n);
        std::vector<bool> use_miter(n, false);
        for (size_t i = 0; i < n; ++i) {
            if (!contour.closed && (i == 0 || i == n - 1)) {
                miter_vec[i] = (i == 0) ? seg_norms[0] : seg_norms[seg_count - 1];
                use_miter[i] = true;
                continue;
            }
            const size_t prev_s = (i + seg_count - 1) % seg_count;
            const size_t curr_s = i % seg_count;
            const Vec2 n0 = seg_norms[prev_s];
            const Vec2 n1 = seg_norms[curr_s];
            Vec2 avg = {n0.x + n1.x, n0.y + n1.y};
            const float avg_l2 = avg.x * avg.x + avg.y * avg.y;
            if (style.join == LineJoin::Miter && avg_l2 > 1e-5f) {
                const float inv_scale = 0.5f * avg_l2;
                const float miter_len = 1.0f / std::sqrt(inv_scale);
                if (miter_len <= style.miter_limit) {
                    miter_vec[i] = {avg.x / (2.0f * inv_scale), avg.y / (2.0f * inv_scale)};
                    use_miter[i] = true;
                }
            }
        }

        // Emit segments
        for (size_t i = 0; i < seg_count; ++i) {
            const size_t j = (i + 1) % n;
            Vec2 p0 = pts[i];
            Vec2 p1 = pts[j];
            if (!contour.closed) {
                if (i == 0 && style.cap == LineCap::Square) {
                    p0 = p0 - seg_dirs[0] * (eff_width * 0.5f);
                }
                if (i + 1 == seg_count && style.cap == LineCap::Square) {
                    p1 = p1 + seg_dirs[seg_count - 1] * (eff_width * 0.5f);
                }
            }

            const Vec2 n0 = use_miter[i] ? miter_vec[i] : seg_norms[i];
            const Vec2 n1 = use_miter[j] ? miter_vec[j] : seg_norms[i];

            if (hw > 0.0f) {
                push_quad_verts(out_vertices,
                                vtx(p0 + n0 * hw, core_col),
                                vtx(p1 + n1 * hw, core_col),
                                vtx(p1 - n1 * hw, core_col),
                                vtx(p0 - n0 * hw, core_col));
            }
            if (aa_fringe > 0.0f) {
                push_quad_verts(out_vertices,
                                vtx(p0 + n0 * ow, zero_col),
                                vtx(p1 + n1 * ow, zero_col),
                                vtx(p1 + n1 * hw, core_col),
                                vtx(p0 + n0 * hw, core_col));
                push_quad_verts(out_vertices,
                                vtx(p0 - n0 * hw, core_col),
                                vtx(p1 - n1 * hw, core_col),
                                vtx(p1 - n1 * ow, zero_col),
                                vtx(p0 - n0 * ow, zero_col));
            }

            // Emit bevel or round join at vertex j when not using miter
            const bool is_join_vertex = contour.closed || (i + 1 < seg_count);
            if (is_join_vertex && !use_miter[j]) {
                const size_t next_s = (i + 1) % seg_count;
                const Vec2 na = seg_norms[i];
                const Vec2 nb = seg_norms[next_s];
                const float turn = vec_cross(seg_dirs[i], seg_dirs[next_s]);
                const float sign = (turn < 0.0f) ? 1.0f : -1.0f; // Outer side of turn
                const Vec2 out_a = na * sign;
                const Vec2 out_b = nb * sign;

                if (style.join == LineJoin::Round) {
                    const float a0 = std::atan2(out_a.y, out_a.x);
                    const float a1 = std::atan2(out_b.y, out_b.x);
                    float sweep = a1 - a0;
                    while (sweep > kPi) sweep -= 2.0f * kPi;
                    while (sweep < -kPi) sweep += 2.0f * kPi;
                    const int steps = std::clamp(
                        static_cast<int>(std::ceil(std::fabs(sweep) * std::max(3.0f, ow * scale_est))), 3, 24);
                    Vec2 prev_d = out_a;
                    for (int s = 1; s <= steps; ++s) {
                        const float ang = a0 + sweep * (static_cast<float>(s) / static_cast<float>(steps));
                        const Vec2 cur_d{std::cos(ang), std::sin(ang)};
                        if (hw > 0.0f) {
                            push_tri(out_vertices, vtx(pts[j], core_col),
                                     vtx(pts[j] + prev_d * hw, core_col),
                                     vtx(pts[j] + cur_d * hw, core_col));
                        }
                        if (aa_fringe > 0.0f) {
                            push_quad_verts(out_vertices,
                                            vtx(pts[j] + prev_d * hw, core_col),
                                            vtx(pts[j] + cur_d * hw, core_col),
                                            vtx(pts[j] + cur_d * ow, zero_col),
                                            vtx(pts[j] + prev_d * ow, zero_col));
                        }
                        prev_d = cur_d;
                    }
                } else {
                    if (hw > 0.0f) {
                        push_tri(out_vertices, vtx(pts[j], core_col),
                                 vtx(pts[j] + out_a * hw, core_col),
                                 vtx(pts[j] + out_b * hw, core_col));
                    }
                    if (aa_fringe > 0.0f) {
                        push_quad_verts(out_vertices,
                                        vtx(pts[j] + out_a * hw, core_col),
                                        vtx(pts[j] + out_b * hw, core_col),
                                        vtx(pts[j] + out_b * ow, zero_col),
                                        vtx(pts[j] + out_a * ow, zero_col));
                    }
                }

                // Fill inner corner overlap wedge cleanly
                if (hw > 0.0f) {
                    push_tri(out_vertices, vtx(pts[j], core_col),
                             vtx(pts[j] - out_a * hw, core_col),
                             vtx(pts[j] - out_b * hw, core_col));
                }
            }
        }

        // End caps for open contours
        if (!contour.closed) {
            if (style.cap == LineCap::Round) {
                emit_fan_cap(pts.front(), seg_dirs.front() * -1.0f, seg_norms.front());
                emit_fan_cap(pts.back(), seg_dirs.back(), seg_norms.back());
            } else if (aa_fringe > 0.0f) {
                Vec2 p_start = pts.front();
                Vec2 p_end = pts.back();
                if (style.cap == LineCap::Square) {
                    p_start = p_start - seg_dirs.front() * (eff_width * 0.5f);
                    p_end = p_end + seg_dirs.back() * (eff_width * 0.5f);
                }
                const Vec2 ns = seg_norms.front();
                const Vec2 ds = seg_dirs.front();
                push_quad_verts(out_vertices,
                                vtx(p_start + ns * hw, core_col),
                                vtx(p_start - ns * hw, core_col),
                                vtx(p_start - ns * ow - ds * aa_fringe, zero_col),
                                vtx(p_start + ns * ow - ds * aa_fringe, zero_col));

                const Vec2 ne = seg_norms.back();
                const Vec2 de = seg_dirs.back();
                push_quad_verts(out_vertices,
                                vtx(p_end + ne * hw, core_col),
                                vtx(p_end - ne * hw, core_col),
                                vtx(p_end - ne * ow + de * aa_fringe, zero_col),
                                vtx(p_end + ne * ow + de * aa_fringe, zero_col));
            }
        }
    }
}

void PathBuilder::build_fill(Color color, FillRule rule, bool anti_alias,
                             std::vector<PathVertex>& out_vertices,
                             const Affine2D& transform) const {
    if (color.is_transparent() || contours_.empty()) return;

    auto vtx = [&](Vec2 p, Color c) -> PathVertex {
        return {transform.apply(p), c};
    };

    // Collect cleaned closed rings
    std::vector<std::vector<Vec2>> rings;
    for (const auto& c : contours_) {
        if (c.points.size() < 3) continue;
        std::vector<Vec2> ring;
        ring.reserve(c.points.size());
        for (const Vec2& p : c.points) {
            if (ring.empty() || vec_len(p - ring.back()) > 1e-4f) {
                ring.push_back(p);
            }
        }
        if (ring.size() > 2 && vec_len(ring.back() - ring.front()) <= 1e-4f) {
            ring.pop_back();
        }
        if (ring.size() >= 3) {
            rings.push_back(std::move(ring));
        }
    }
    if (rings.empty()) return;

    const float scale_est = std::max(0.01f, transform.uniform_scale());
    const float fringe = anti_alias ? (0.75f / scale_est) : 0.0f;
    const Color zero_col = color.with_alpha(0.0f);

    if (rings.size() == 1) {
        // Fast exact ear-clipping triangulation for single simple (convex or concave) polygon
        std::vector<Vec2> poly = rings[0];
        float signed_area = 0.0f;
        for (size_t i = 0; i < poly.size(); ++i) {
            const Vec2 a = poly[i];
            const Vec2 b = poly[(i + 1) % poly.size()];
            signed_area += (a.x * b.y - b.x * a.y);
        }
        if (signed_area < 0.0f) {
            std::reverse(poly.begin(), poly.end());
        }

        std::vector<size_t> idx(poly.size());
        for (size_t i = 0; i < poly.size(); ++i) idx[i] = i;

        size_t guard = 0;
        const size_t max_iters = poly.size() * poly.size() + 16;
        while (idx.size() > 3 && guard++ < max_iters) {
            bool clipped = false;
            const size_t m = idx.size();
            for (size_t i = 0; i < m; ++i) {
                const Vec2 a = poly[idx[(i + m - 1) % m]];
                const Vec2 b = poly[idx[i]];
                const Vec2 c = poly[idx[(i + 1) % m]];
                if (vec_cross(b - a, c - b) <= 1e-6f) continue;

                bool contains_other = false;
                for (size_t k = 0; k < m; ++k) {
                    if (k == (i + m - 1) % m || k == i || k == (i + 1) % m) continue;
                    if (point_in_tri(poly[idx[k]], a, b, c)) {
                        contains_other = true;
                        break;
                    }
                }
                if (!contains_other) {
                    push_tri(out_vertices, vtx(a, color), vtx(b, color), vtx(c, color));
                    idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
                    clipped = true;
                    break;
                }
            }
            if (!clipped) {
                // Degenerate or self-touching vertex: emit triangle & advance to avoid infinite loop
                push_tri(out_vertices, vtx(poly[idx[0]], color), vtx(poly[idx[1]], color), vtx(poly[idx[2]], color));
                idx.erase(idx.begin() + 1);
            }
        }
        if (idx.size() == 3) {
            push_tri(out_vertices, vtx(poly[idx[0]], color), vtx(poly[idx[1]], color), vtx(poly[idx[2]], color));
        }

        if (fringe > 0.0f) {
            const size_t m = poly.size();
            for (size_t i = 0; i < m; ++i) {
                const Vec2 a = poly[i];
                const Vec2 b = poly[(i + 1) % m];
                const Vec2 d = vec_norm(b - a);
                const Vec2 outward{d.y, -d.x}; // Right normal is outward for CCW polygon in Y-down screen space
                push_quad_verts(out_vertices,
                                vtx(a, color), vtx(b, color),
                                vtx(b + outward * fringe, zero_col),
                                vtx(a + outward * fringe, zero_col));
            }
        }
        return;
    }

    // Multi-contour / hole-aware scanline trapezoid decomposition (`EvenOdd` and `NonZero` winding rules!)
    struct EdgeSeg {
        Vec2 a;
        Vec2 b;
        int dir;
    };
    std::vector<EdgeSeg> edges;
    std::vector<float> y_events;
    for (const auto& ring : rings) {
        const size_t m = ring.size();
        for (size_t i = 0; i < m; ++i) {
            Vec2 p0 = ring[i];
            Vec2 p1 = ring[(i + 1) % m];
            y_events.push_back(p0.y);
            if (std::fabs(p1.y - p0.y) <= 1e-5f) continue;
            if (p0.y < p1.y) {
                edges.push_back({p0, p1, +1});
            } else {
                edges.push_back({p1, p0, -1});
            }
        }
    }
    std::sort(y_events.begin(), y_events.end());
    y_events.erase(std::unique(y_events.begin(), y_events.end(),
                               [](float a, float b) { return std::fabs(a - b) <= 1e-4f; }),
                   y_events.end());

    struct Cross {
        float x_top;
        float x_bot;
        float x_mid;
        int dir;
    };
    std::vector<Cross> crossings;
    for (size_t yi = 0; yi + 1 < y_events.size(); ++yi) {
        const float y0 = y_events[yi];
        const float y1 = y_events[yi + 1];
        if (y1 - y0 <= 1e-4f) continue;

        crossings.clear();
        for (const auto& e : edges) {
            if (e.a.y <= y0 + 1e-4f && e.b.y >= y1 - 1e-4f) {
                const float inv_dy = 1.0f / (e.b.y - e.a.y);
                const float xt = e.a.x + (y0 - e.a.y) * (e.b.x - e.a.x) * inv_dy;
                const float xb = e.a.x + (y1 - e.a.y) * (e.b.x - e.a.x) * inv_dy;
                const float xm = 0.5f * (xt + xb);
                crossings.push_back({xt, xb, xm, e.dir});
            }
        }
        std::sort(crossings.begin(), crossings.end(),
                  [](const Cross& lhs, const Cross& rhs) { return lhs.x_mid < rhs.x_mid; });

        int winding = 0;
        float span_xt0 = 0.0f;
        float span_xb0 = 0.0f;
        bool inside = false;
        for (const auto& cr : crossings) {
            const bool prev_in = inside;
            winding += cr.dir;
            inside = (rule == FillRule::EvenOdd) ? ((winding & 1) != 0) : (winding != 0);
            if (!prev_in && inside) {
                span_xt0 = cr.x_top;
                span_xb0 = cr.x_bot;
            } else if (prev_in && !inside) {
                push_quad_verts(out_vertices,
                                vtx({span_xt0, y0}, color),
                                vtx({cr.x_top, y0}, color),
                                vtx({cr.x_bot, y1}, color),
                                vtx({span_xb0, y1}, color));
            }
        }
    }

    if (fringe > 0.0f) {
        StrokeStyle hairline{};
        hairline.width = fringe * 1.25f;
        hairline.join = LineJoin::Round;
        hairline.cap = LineCap::Round;
        hairline.anti_alias = true;
        build_stroke(color.mul_alpha(0.65f), hairline, out_vertices, transform);
    }
}

} // namespace prismaui
