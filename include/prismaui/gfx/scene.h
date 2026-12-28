#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/path.h"

namespace pui {

enum class PrimitiveKind : uint8_t {
    Quad,
    Shadow,
    TextureQuad,
    MsdfIcon,
    CpuFramebuffer,
    Line,
    TriangleMesh,
    PushLayer,
    PopLayer,
    CustomGpuDraw
};

enum class GradientDirection : uint8_t {
    None = 0,
    Vertical = 1,
    Horizontal = 2
};

struct ShadowSpec {
    Vec2 offset{0.0f, 4.0f};
    float blur = 12.0f;
    float spread = 0.0f;
    Color color{0.0f, 0.0f, 0.0f, 0.0f};
    bool inset = false;

    constexpr bool is_visible() const {
        return !color.is_transparent() && (blur > 0.0f || spread > 0.0f || spread < 0.0f || inset);
    }
};

struct RoundedClip {
    Rect rect{};
    Corners radii{};

    constexpr bool has_radii() const {
        return radii.tl > 0.0f || radii.tr > 0.0f || radii.br > 0.0f || radii.bl > 0.0f;
    }
};

struct QuadPrimitive {
    Rect bounds{};
    Color background{};
    Color background_end{};
    GradientDirection gradient = GradientDirection::None;
    Color border_color{};
    float border_width = 0.0f;
    Corners corner_radii{};
    bool snap_to_pixel = true;
    Edges border_widths{}; // Optional per-side border widths (overrides `border_width` when non-zero)
};

struct ShadowPrimitive {
    Rect bounds{};
    Corners corner_radii{};
    ShadowSpec shadow{};
};

struct TextureQuadPrimitive {
    Rect bounds{};
    Rect uv_rect{0.0f, 0.0f, 1.0f, 1.0f};
    TextureHandle texture{};
    Color tint{1.0f, 1.0f, 1.0f, 1.0f};
    Corners corner_radii{};
    bool nearest_filter = false;
    AlphaMode alpha_mode = AlphaMode::Straight;
};

struct MsdfIconPrimitive {
    Rect bounds{};
    Rect uv_rect{0.0f, 0.0f, 1.0f, 1.0f};
    TextureHandle texture{};
    Color tint{1.0f, 1.0f, 1.0f, 1.0f};
    float px_range = 4.0f;
};

struct CpuFramebufferPrimitive {
    Rect bounds{};
    CpuFramebufferView view{};
};

struct LinePrimitive {
    Vec2 p0{};
    Vec2 p1{};
    Color color{};
    float thickness = 1.0f;
};

struct TriangleMeshPrimitive {
    Rect bounds{};
    uint32_t first_vertex = 0;
    uint32_t vertex_count = 0; // Multiple of 3 into `Scene::mesh_vertices()`
};

struct LayerPrimitive {
    Rect bounds{};
    float opacity = 1.0f;
};

struct SceneCommand {
    PrimitiveKind kind = PrimitiveKind::Quad;
    Rect clip{};                // Exact intersected AABB scissor in logical DIPs
    Rect clip_rect{};           // Primary rounded clip box in logical DIPs
    Corners clip_radii{};       // Primary rounded clip radii in logical DIPs
    Rect outer_clip_rect{};     // Ancestor rounded clip box when nested rounded clips coexist
    Corners outer_clip_radii{}; // Ancestor rounded clip radii
    QuadPrimitive quad{};
    ShadowPrimitive shadow{};
    TextureQuadPrimitive tex_quad{};
    MsdfIconPrimitive msdf_icon{};
    CpuFramebufferPrimitive cpu_fb{};
    LinePrimitive line{};
    TriangleMeshPrimitive mesh{};
    LayerPrimitive layer{};
    CustomGpuDrawCallback custom_draw;
    Rect custom_bounds{};
};

/// Atomic per-frame display list built during `paint()` and executed in a single pass.
/// Supports dual nested rounded SDF clipping, true offscreen group opacity layers (`push_layer`),
/// 2D affine transforms (`push_transform`), per-side borders, inset shadows, and vector `PathBuilder` meshes.
class Scene {
public:
    struct ClipEntry {
        Rect scissor{};
        RoundedClip primary{};
        RoundedClip outer{};
    };

    void clear(Rect viewport_bounds) {
        commands_.clear();
        mesh_vertices_.clear();
        clip_stack_.clear();
        transform_stack_.clear();
        layer_depth_ = 0;
        viewport_ = viewport_bounds;
        clip_stack_.push_back({viewport_bounds, {}, {}});
        transform_stack_.push_back(Affine2D::identity());
    }

    Rect current_clip() const {
        return clip_stack_.empty() ? viewport_ : clip_stack_.back().scissor;
    }

    RoundedClip current_primary_rclip() const {
        return clip_stack_.empty() ? RoundedClip{} : clip_stack_.back().primary;
    }

    RoundedClip current_outer_rclip() const {
        return clip_stack_.empty() ? RoundedClip{} : clip_stack_.back().outer;
    }

    Corners current_clip_radii() const {
        return current_primary_rclip().radii;
    }

    const Affine2D& current_transform() const {
        static constexpr Affine2D kIdent = Affine2D::identity();
        return transform_stack_.empty() ? kIdent : transform_stack_.back();
    }

    void push_transform(const Affine2D& local_xf) {
        const Affine2D parent = current_transform();
        transform_stack_.push_back(parent.then(local_xf));
    }

    void pop_transform() {
        if (transform_stack_.size() > 1) transform_stack_.pop_back();
    }

    /// Begins an isolated group-opacity compositing layer (prevents alpha double-bleed on overlapping children).
    void push_layer(float opacity, Rect bounds = {}) {
        const float clamped_op = std::clamp(opacity, 0.0f, 1.0f);
        Rect eff_bounds = bounds.empty() ? current_clip() : current_transform().apply_aabb(bounds).intersect(current_clip());
        SceneCommand cmd = make_cmd(PrimitiveKind::PushLayer);
        cmd.layer = {eff_bounds, clamped_op};
        commands_.push_back(std::move(cmd));
        ++layer_depth_;
    }

    void pop_layer() {
        if (layer_depth_ == 0) return;
        --layer_depth_;
        SceneCommand cmd = make_cmd(PrimitiveKind::PopLayer);
        commands_.push_back(std::move(cmd));
    }

    void push_clip(Rect rect, Corners radii = {}) {
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) {
            rect = xf.apply_aabb(rect);
            const float s = xf.uniform_scale();
            radii = {radii.tl * s, radii.tr * s, radii.br * s, radii.bl * s};
        }
        ClipEntry prev = clip_stack_.empty() ? ClipEntry{viewport_, {}, {}} : clip_stack_.back();
        ClipEntry next{};
        next.scissor = prev.scissor.intersect(rect);

        const bool has_new_r = (radii.tl > 0.0f || radii.tr > 0.0f || radii.br > 0.0f || radii.bl > 0.0f);
        if (!has_new_r) {
            next.primary = prev.primary;
            next.outer = prev.outer;
        } else if (!prev.primary.has_radii()) {
            next.primary = {rect, radii};
            next.outer = {};
        } else {
            next.outer = prev.primary;
            next.primary = {rect, radii};
        }
        clip_stack_.push_back(next);
    }

    void pop_clip() {
        if (clip_stack_.size() > 1) clip_stack_.pop_back();
    }

    void paint_quad(const QuadPrimitive& raw_q) {
        if (current_clip().empty() || raw_q.bounds.empty()) return;

        const Affine2D& xf = current_transform();
        if (!xf.is_axis_aligned()) {
            // Rotated / sheared quad: tessellate via PathBuilder with exact transform & anti-aliased edges!
            PathBuilder pb;
            pb.rounded_rect(raw_q.bounds, raw_q.corner_radii);
            if (!raw_q.background.is_transparent()) {
                fill_path(pb, raw_q.background);
            }
            const float bw = raw_q.border_widths.any_positive()
                ? std::max({raw_q.border_widths.left, raw_q.border_widths.top,
                            raw_q.border_widths.right, raw_q.border_widths.bottom})
                : raw_q.border_width;
            if (bw > 0.0f && !raw_q.border_color.is_transparent()) {
                StrokeStyle ss{};
                ss.width = bw;
                ss.join = LineJoin::Round;
                stroke_path(pb, raw_q.border_color, ss);
            }
            return;
        }

        QuadPrimitive q = raw_q;
        if (!xf.is_identity()) {
            q.bounds = xf.apply_aabb(q.bounds);
            const float s = xf.uniform_scale();
            q.corner_radii = {q.corner_radii.tl * s, q.corner_radii.tr * s,
                              q.corner_radii.br * s, q.corner_radii.bl * s};
            q.border_width *= s;
            q.border_widths = {q.border_widths.left * s, q.border_widths.top * s,
                               q.border_widths.right * s, q.border_widths.bottom * s};
        }

        const bool has_per_side = q.border_widths.any_positive() && !q.border_color.is_transparent();
        if (has_per_side && !q.border_widths.is_uniform()) {
            // 1) Background fill without uniform border
            if (!q.background.is_transparent() || !q.background_end.is_transparent()) {
                QuadPrimitive bg_q = q;
                bg_q.border_width = 0.0f;
                bg_q.border_widths = {};
                bg_q.border_color = Color::transparent();
                SceneCommand cmd = make_cmd(PrimitiveKind::Quad);
                cmd.quad = bg_q;
                commands_.push_back(std::move(cmd));
            }
            // 2) Per-side border strips (clipped to outer rounded corners when radii > 0)
            const bool has_r = (q.corner_radii.tl > 0.0f || q.corner_radii.tr > 0.0f ||
                                q.corner_radii.br > 0.0f || q.corner_radii.bl > 0.0f);
            if (has_r) push_clip(raw_q.bounds, raw_q.corner_radii);
            auto emit_strip = [&](Rect sr) {
                if (sr.empty()) return;
                QuadPrimitive sq{};
                sq.bounds = sr;
                sq.background = q.border_color;
                sq.background_end = q.border_color;
                sq.snap_to_pixel = q.snap_to_pixel;
                SceneCommand cmd = make_cmd(PrimitiveKind::Quad);
                cmd.quad = sq;
                commands_.push_back(std::move(cmd));
            };
            const Rect b = q.bounds;
            const Edges bw = q.border_widths;
            if (bw.top > 0.0f)    emit_strip({b.x, b.y, b.w, std::min(b.h, bw.top)});
            if (bw.bottom > 0.0f) emit_strip({b.x, b.bottom() - std::min(b.h, bw.bottom), b.w, std::min(b.h, bw.bottom)});
            if (bw.left > 0.0f)   emit_strip({b.x, b.y + bw.top, std::min(b.w, bw.left), std::max(0.0f, b.h - bw.top - bw.bottom)});
            if (bw.right > 0.0f)  emit_strip({b.right() - std::min(b.w, bw.right), b.y + bw.top, std::min(b.w, bw.right), std::max(0.0f, b.h - bw.top - bw.bottom)});
            if (has_r) pop_clip();
            return;
        }

        if (has_per_side && q.border_widths.is_uniform()) {
            q.border_width = q.border_widths.left;
        }

        SceneCommand cmd = make_cmd(PrimitiveKind::Quad);
        cmd.quad = q;
        commands_.push_back(std::move(cmd));
    }

    void paint_shadow(const ShadowPrimitive& raw_s) {
        if (current_clip().empty() || raw_s.bounds.empty() || !raw_s.shadow.is_visible()) return;
        ShadowPrimitive s = raw_s;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) {
            s.bounds = xf.apply_aabb(s.bounds);
            const float sc = xf.uniform_scale();
            s.corner_radii = {s.corner_radii.tl * sc, s.corner_radii.tr * sc,
                              s.corner_radii.br * sc, s.corner_radii.bl * sc};
            s.shadow.offset = {s.shadow.offset.x * sc, s.shadow.offset.y * sc};
            s.shadow.blur *= sc;
            s.shadow.spread *= sc;
        }
        SceneCommand cmd = make_cmd(PrimitiveKind::Shadow);
        cmd.shadow = s;
        commands_.push_back(std::move(cmd));
    }

    void paint_texture(Rect bounds, TextureHandle tex,
                       Rect uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
                       bool nearest_filter = false,
                       Color tint = {1.0f, 1.0f, 1.0f, 1.0f},
                       AlphaMode alpha_mode = AlphaMode::Straight) {
        if (current_clip().empty() || bounds.empty() || !tex.valid()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad);
        cmd.tex_quad = {bounds, uv_rect, tex, tint, {}, nearest_filter, alpha_mode};
        commands_.push_back(std::move(cmd));
    }

    void paint_msdf_icon(Rect bounds, TextureHandle atlas_tex, Rect uv_rect,
                         Color tint, float px_range = 4.0f) {
        if (current_clip().empty() || bounds.empty() || !atlas_tex.valid() || tint.is_transparent()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::MsdfIcon);
        cmd.msdf_icon = {bounds, uv_rect, atlas_tex, tint, px_range};
        commands_.push_back(std::move(cmd));
    }

    void paint_cpu_framebuffer(Rect bounds, const CpuFramebufferView& view) {
        if (current_clip().empty() || bounds.empty() || !view.valid()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::CpuFramebuffer);
        cmd.cpu_fb = {bounds, view};
        commands_.push_back(std::move(cmd));
    }

    void paint_line(Vec2 p0, Vec2 p1, Color color, float thickness = 1.0f) {
        if (current_clip().empty() || color.is_transparent()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) {
            p0 = xf.apply(p0);
            p1 = xf.apply(p1);
            thickness *= xf.uniform_scale();
        }
        SceneCommand cmd = make_cmd(PrimitiveKind::Line);
        cmd.line = {p0, p1, color, thickness};
        commands_.push_back(std::move(cmd));
    }

    void paint_triangles(const PathVertex* verts, size_t count) {
        if (current_clip().empty() || !verts || count < 3) return;
        const size_t tri_verts = (count / 3) * 3;
        if (tri_verts == 0) return;

        const Affine2D& xf = current_transform();
        const bool ident = xf.is_identity();
        const uint32_t first = static_cast<uint32_t>(mesh_vertices_.size());
        mesh_vertices_.reserve(mesh_vertices_.size() + tri_verts);

        float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
        for (size_t i = 0; i < tri_verts; ++i) {
            Vec2 p = ident ? verts[i].pos : xf.apply(verts[i].pos);
            min_x = std::min(min_x, p.x);
            min_y = std::min(min_y, p.y);
            max_x = std::max(max_x, p.x);
            max_y = std::max(max_y, p.y);
            mesh_vertices_.push_back({p, verts[i].color});
        }
        Rect aabb{min_x, min_y, std::max(0.0f, max_x - min_x), std::max(0.0f, max_y - min_y)};
        if (aabb.intersect(current_clip()).empty()) {
            mesh_vertices_.resize(first);
            return;
        }
        SceneCommand cmd = make_cmd(PrimitiveKind::TriangleMesh);
        cmd.mesh = {aabb, first, static_cast<uint32_t>(tri_verts)};
        commands_.push_back(std::move(cmd));
    }

    void stroke_path(const PathBuilder& path, Color color, const StrokeStyle& style = {}) {
        if (current_clip().empty() || path.empty() || color.is_transparent()) return;
        const uint32_t first = static_cast<uint32_t>(mesh_vertices_.size());
        path.build_stroke(color, style, mesh_vertices_, current_transform());
        const uint32_t count = static_cast<uint32_t>(mesh_vertices_.size()) - first;
        if (count < 3) {
            mesh_vertices_.resize(first);
            return;
        }
        float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
        for (uint32_t i = first; i < first + count; ++i) {
            const Vec2 p = mesh_vertices_[i].pos;
            min_x = std::min(min_x, p.x);
            min_y = std::min(min_y, p.y);
            max_x = std::max(max_x, p.x);
            max_y = std::max(max_y, p.y);
        }
        Rect aabb{min_x, min_y, std::max(0.0f, max_x - min_x), std::max(0.0f, max_y - min_y)};
        if (aabb.intersect(current_clip()).empty()) {
            mesh_vertices_.resize(first);
            return;
        }
        SceneCommand cmd = make_cmd(PrimitiveKind::TriangleMesh);
        cmd.mesh = {aabb, first, count};
        commands_.push_back(std::move(cmd));
    }

    void fill_path(const PathBuilder& path, Color color, FillRule rule = FillRule::NonZero, bool anti_alias = true) {
        if (current_clip().empty() || path.empty() || color.is_transparent()) return;
        const uint32_t first = static_cast<uint32_t>(mesh_vertices_.size());
        path.build_fill(color, rule, anti_alias, mesh_vertices_, current_transform());
        const uint32_t count = static_cast<uint32_t>(mesh_vertices_.size()) - first;
        if (count < 3) {
            mesh_vertices_.resize(first);
            return;
        }
        float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
        for (uint32_t i = first; i < first + count; ++i) {
            const Vec2 p = mesh_vertices_[i].pos;
            min_x = std::min(min_x, p.x);
            min_y = std::min(min_y, p.y);
            max_x = std::max(max_x, p.x);
            max_y = std::max(max_y, p.y);
        }
        Rect aabb{min_x, min_y, std::max(0.0f, max_x - min_x), std::max(0.0f, max_y - min_y)};
        if (aabb.intersect(current_clip()).empty()) {
            mesh_vertices_.resize(first);
            return;
        }
        SceneCommand cmd = make_cmd(PrimitiveKind::TriangleMesh);
        cmd.mesh = {aabb, first, count};
        commands_.push_back(std::move(cmd));
    }

    void paint_custom_gpu(Rect bounds, CustomGpuDrawCallback cb) {
        if (current_clip().empty() || bounds.empty() || !cb) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::CustomGpuDraw);
        cmd.custom_bounds = bounds;
        cmd.custom_draw = std::move(cb);
        commands_.push_back(std::move(cmd));
    }

    const std::vector<SceneCommand>& commands() const { return commands_; }
    const std::vector<PathVertex>& mesh_vertices() const { return mesh_vertices_; }
    Rect viewport() const { return viewport_; }

private:
    SceneCommand make_cmd(PrimitiveKind k) const {
        SceneCommand cmd{};
        cmd.kind = k;
        cmd.clip = current_clip();
        RoundedClip p = current_primary_rclip();
        RoundedClip o = current_outer_rclip();
        cmd.clip_rect = p.has_radii() ? p.rect : cmd.clip;
        cmd.clip_radii = p.radii;
        cmd.outer_clip_rect = o.rect;
        cmd.outer_clip_radii = o.radii;
        return cmd;
    }

    Rect viewport_{};
    uint32_t layer_depth_ = 0;
    std::vector<ClipEntry> clip_stack_;
    std::vector<Affine2D> transform_stack_;
    std::vector<SceneCommand> commands_;
    std::vector<PathVertex> mesh_vertices_;
};

} // namespace pui
