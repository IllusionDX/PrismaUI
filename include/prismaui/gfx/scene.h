#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/path.h"

namespace prismaui {

enum class PrimitiveKind : uint8_t {
    Quad = 0,
    Shadow = 1,
    TextureQuad = 2,
    MsdfIcon = 3,
    CpuFramebuffer = 4,
    Line = 5,
    CustomGpuDraw = 6,
    TriangleMesh = 7,
    PushLayer = 8,
    PopLayer = 9
};

enum class GradientDirection : uint8_t {
    None = 0,
    Vertical = 1,
    Horizontal = 2,
    Checkerboard = 3
};
using GradientKind = GradientDirection;

struct ShadowSpec {
    Vec2 offset{};
    float blur = 0.0f;
    float spread = 0.0f;
    Color color{};
    bool inset = false;

    constexpr bool is_visible() const {
        return !color.is_transparent() && (blur > 0.0f || spread > 0.0f || spread < 0.0f || inset);
    }
};

struct QuadPrimitive {
    Rect bounds{};
    Color background{};
    Color background_end{};
    GradientKind gradient = GradientKind::None;
    Color border_color{};
    float border_width = 0.0f;
    Corners corner_radii{};
    bool snap_to_pixel = false;
    Edges border_widths{};
    float pattern_size = 8.0f;
    Vec2 pattern_offset{};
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
    bool has_quad_pts = false;
    Vec2 quad_pts[4]{}; // TL, TR, BR, BL in logical DIP when rotated/arbitrary quad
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
    uint32_t vertex_count = 0;
};

struct LayerPrimitive {
    Rect bounds{};
    float opacity = 1.0f;
};

struct RoundedClip {
    Rect rect{};
    Corners radii{};

    bool has_radii() const {
        return !rect.empty() && (radii.tl > 0.0f || radii.tr > 0.0f || radii.br > 0.0f || radii.bl > 0.0f);
    }
};

static_assert(std::is_trivially_copyable_v<QuadPrimitive> && std::is_trivially_destructible_v<QuadPrimitive>);
static_assert(std::is_trivially_copyable_v<ShadowPrimitive> && std::is_trivially_destructible_v<ShadowPrimitive>);
static_assert(std::is_trivially_copyable_v<TextureQuadPrimitive> && std::is_trivially_destructible_v<TextureQuadPrimitive>);
static_assert(std::is_trivially_copyable_v<MsdfIconPrimitive> && std::is_trivially_destructible_v<MsdfIconPrimitive>);
static_assert(std::is_trivially_copyable_v<CpuFramebufferPrimitive> && std::is_trivially_destructible_v<CpuFramebufferPrimitive>);
static_assert(std::is_trivially_copyable_v<LinePrimitive> && std::is_trivially_destructible_v<LinePrimitive>);
static_assert(std::is_trivially_copyable_v<TriangleMeshPrimitive> && std::is_trivially_destructible_v<TriangleMeshPrimitive>);
static_assert(std::is_trivially_copyable_v<LayerPrimitive> && std::is_trivially_destructible_v<LayerPrimitive>);
static_assert(std::is_trivially_copyable_v<Rect> && std::is_trivially_destructible_v<Rect>);

// Reference-counted wrapper around `CustomGpuDrawCallback` keeping `SceneCommand` compact across
// toolchains and allowing `RecordedSceneSlice` replays without cloning heap-allocated functors.
class CustomGpuDrawHandle {
public:
    CustomGpuDrawHandle() noexcept = default;
    CustomGpuDrawHandle(std::nullptr_t) noexcept {}

    CustomGpuDrawHandle(CustomGpuDrawCallback cb) {
        if (cb) {
            cb_ = std::make_shared<const CustomGpuDrawCallback>(std::move(cb));
        }
    }

    template <typename Fn>
        requires (!std::same_as<std::remove_cvref_t<Fn>, CustomGpuDrawHandle> &&
                  !std::same_as<std::remove_cvref_t<Fn>, CustomGpuDrawCallback> &&
                  std::constructible_from<CustomGpuDrawCallback, Fn>)
    CustomGpuDrawHandle(Fn&& fn)
        : CustomGpuDrawHandle(CustomGpuDrawCallback(std::forward<Fn>(fn))) {}

    explicit operator bool() const noexcept {
        return cb_ != nullptr && static_cast<bool>(*cb_);
    }

    void operator()(GpuContext& gpu, Rect bounds_px, Rect clip_px) const {
        if (cb_ && *cb_) {
            (*cb_)(gpu, bounds_px, clip_px);
        }
    }

    operator CustomGpuDrawCallback() const {
        if (!cb_ || !*cb_) return {};
        auto shared = cb_;
        return [shared](GpuContext& gpu, Rect bounds_px, Rect clip_px) {
            (*shared)(gpu, bounds_px, clip_px);
        };
    }

    const std::shared_ptr<const CustomGpuDrawCallback>& shared() const noexcept { return cb_; }

private:
    std::shared_ptr<const CustomGpuDrawCallback> cb_;
};

struct SceneCommand {
    PrimitiveKind kind = PrimitiveKind::Quad;
    Rect clip{};                // Intersected axis-aligned scissor in logical DIPs
    Rect clip_rect{};           // Primary rounded clip box in logical DIPs
    Corners clip_radii{};       // Primary rounded clip radii in logical DIPs
    Rect outer_clip_rect{};     // Ancestor rounded clip box when nested rounded clips coexist
    Corners outer_clip_radii{}; // Ancestor rounded clip radii
    union {
        QuadPrimitive quad{};
        ShadowPrimitive shadow;
        TextureQuadPrimitive tex_quad;
        MsdfIconPrimitive msdf_icon;
        CpuFramebufferPrimitive cpu_fb;
        LinePrimitive line;
        TriangleMeshPrimitive mesh;
        LayerPrimitive layer;
        Rect custom_bounds;
    };
    CustomGpuDrawHandle custom_draw{};
};

static_assert(sizeof(SceneCommand) <= 256, "SceneCommand must remain compact");

// Cached slice of `SceneCommand`s and `PathVertex` data recorded by a retained `ViewNode`.
// Vertex indices inside `commands` are stored relative to `mesh_vertices[0]` so the slice can be
// replayed into future frames in O(slice_size) without re-running `Element::paint()`.
struct RecordedSceneSlice {
    Vec2 recorded_origin{};
    std::vector<SceneCommand> commands;
    std::vector<PathVertex> mesh_vertices;
    std::vector<GpuPrePassCallback> pre_passes;
};

// Atomic per-frame display list built during `paint()` and executed in a single pass.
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
        pre_passes_.clear();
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

    // Begins an isolated group-opacity compositing layer so overlapping children composite once at `opacity`.
    void push_layer(float opacity, Rect bounds = {}) {
        const float clamped_op = std::clamp(opacity, 0.0f, 1.0f);
        Rect eff_bounds = bounds.empty() ? current_clip() : current_transform().apply_aabb(bounds).intersect(current_clip());
        SceneCommand cmd = make_cmd(PrimitiveKind::PushLayer);
        std::construct_at(&cmd.layer, LayerPrimitive{eff_bounds, clamped_op});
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

    // Schedules GPU compute or offscreen render-target work before the swapchain render pass opens.
    void enqueue_gpu_pre_pass(GpuPrePassCallback cb) {
        if (cb) pre_passes_.push_back(std::move(cb));
    }

    void paint_checkerboard(Rect bounds,
                            float cell_size_dip = 8.0f,
                            Color color_a = rgb(0x2A2A2E),
                            Color color_b = rgb(0x1E1E22),
                            Corners corner_radii = {},
                            Vec2 phase_offset_dip = {}) {
        QuadPrimitive q{};
        q.bounds = bounds;
        q.background = color_a;
        q.background_end = color_b;
        q.gradient = GradientDirection::Checkerboard;
        q.pattern_size = std::max(1.0f, cell_size_dip);
        q.pattern_offset = phase_offset_dip;
        q.corner_radii = corner_radii;
        q.snap_to_pixel = true;
        paint_quad(q);
    }

    void paint_quad(const QuadPrimitive& raw_q) {
        if (current_clip().empty() || raw_q.bounds.empty()) return;

        const Affine2D& xf = current_transform();
        if (!xf.is_axis_aligned()) {
            // Non-axis-aligned quads cannot use the screen-aligned SDF quad shader directly;
            // tessellate via PathBuilder so rotated elements preserve subpixel edge anti-aliasing.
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
            q.pattern_size = std::max(1.0f, q.pattern_size * s);
            q.pattern_offset = {q.pattern_offset.x * s, q.pattern_offset.y * s};
        }

        const bool has_per_side = q.border_widths.any_positive() && !q.border_color.is_transparent();
        if (has_per_side && !q.border_widths.is_uniform()) {
            if (!q.background.is_transparent() || !q.background_end.is_transparent()) {
                QuadPrimitive bg_q = q;
                bg_q.border_width = 0.0f;
                bg_q.border_widths = {};
                bg_q.border_color = Color::transparent();
                SceneCommand cmd = make_cmd(PrimitiveKind::Quad);
                std::construct_at(&cmd.quad, bg_q);
                commands_.push_back(std::move(cmd));
            }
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
                std::construct_at(&cmd.quad, sq);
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
        std::construct_at(&cmd.quad, q);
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
        std::construct_at(&cmd.shadow, s);
        commands_.push_back(std::move(cmd));
    }

    void paint_texture(Rect bounds, TextureHandle tex,
                       Rect uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
                       bool nearest_filter = false,
                       Color tint = {1.0f, 1.0f, 1.0f, 1.0f},
                       AlphaMode alpha_mode = AlphaMode::Straight) {
        if (current_clip().empty() || bounds.empty() || !tex.valid()) return;
        const Affine2D& xf = current_transform();
        SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad);
        if (!xf.is_axis_aligned()) {
            const Vec2 p0 = xf.apply({bounds.x, bounds.y});
            const Vec2 p1 = xf.apply({bounds.right(), bounds.y});
            const Vec2 p2 = xf.apply({bounds.right(), bounds.bottom()});
            const Vec2 p3 = xf.apply({bounds.x, bounds.bottom()});
            const Rect aabb = xf.apply_aabb(bounds);
            std::construct_at(&cmd.tex_quad,
                              TextureQuadPrimitive{aabb, uv_rect, tex, tint, {}, nearest_filter, alpha_mode, true, {p0, p1, p2, p3}});
        } else {
            if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
            std::construct_at(&cmd.tex_quad,
                              TextureQuadPrimitive{bounds, uv_rect, tex, tint, {}, nearest_filter, alpha_mode, false, {}});
        }
        commands_.push_back(std::move(cmd));
    }

    // Paints a textured quad defined by four arbitrary corners in logical DIP (TL, TR, BR, BL).
    void paint_texture_quad(const Vec2 pts[4], TextureHandle tex,
                            Rect uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
                            bool nearest_filter = false,
                            Color tint = {1.0f, 1.0f, 1.0f, 1.0f},
                            AlphaMode alpha_mode = AlphaMode::Straight) {
        if (current_clip().empty() || !pts || !tex.valid()) return;
        const Affine2D& xf = current_transform();
        Vec2 q[4];
        float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
        for (int i = 0; i < 4; ++i) {
            q[i] = xf.is_identity() ? pts[i] : xf.apply(pts[i]);
            min_x = std::min(min_x, q[i].x);
            min_y = std::min(min_y, q[i].y);
            max_x = std::max(max_x, q[i].x);
            max_y = std::max(max_y, q[i].y);
        }
        const Rect aabb{min_x, min_y, std::max(0.0f, max_x - min_x), std::max(0.0f, max_y - min_y)};
        if (aabb.empty()) return;
        SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad);
        std::construct_at(&cmd.tex_quad,
                          TextureQuadPrimitive{aabb, uv_rect, tex, tint, {}, nearest_filter, alpha_mode, true, {q[0], q[1], q[2], q[3]}});
        commands_.push_back(std::move(cmd));
    }

    void paint_msdf_icon(Rect bounds, TextureHandle atlas_tex, Rect uv_rect,
                         Color tint, float px_range = 4.0f) {
        if (current_clip().empty() || bounds.empty() || !atlas_tex.valid() || tint.is_transparent()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::MsdfIcon);
        std::construct_at(&cmd.msdf_icon, MsdfIconPrimitive{bounds, uv_rect, atlas_tex, tint, px_range});
        commands_.push_back(std::move(cmd));
    }

    void paint_cpu_framebuffer(Rect bounds, const CpuFramebufferView& view) {
        if (current_clip().empty() || bounds.empty() || !view.valid()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::CpuFramebuffer);
        std::construct_at(&cmd.cpu_fb, CpuFramebufferPrimitive{bounds, view});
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
        std::construct_at(&cmd.line, LinePrimitive{p0, p1, color, thickness});
        commands_.push_back(std::move(cmd));
    }

    void paint_triangles(std::span<const PathVertex> verts) {
        paint_triangles(verts.data(), verts.size());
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
        std::construct_at(&cmd.mesh, TriangleMeshPrimitive{aabb, first, static_cast<uint32_t>(tri_verts)});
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
        std::construct_at(&cmd.mesh, TriangleMeshPrimitive{aabb, first, count});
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
        std::construct_at(&cmd.mesh, TriangleMeshPrimitive{aabb, first, count});
        commands_.push_back(std::move(cmd));
    }

    void paint_custom_gpu(Rect bounds, CustomGpuDrawCallback cb) {
        if (current_clip().empty() || bounds.empty() || !cb) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::CustomGpuDraw);
        std::construct_at(&cmd.custom_bounds, bounds);
        cmd.custom_draw = CustomGpuDrawHandle(std::move(cb));
        commands_.push_back(std::move(cmd));
    }

    RecordedSceneSlice capture_slice(size_t cmd_start, size_t vert_start, size_t pre_start, Vec2 origin) const {
        RecordedSceneSlice slice{};
        slice.recorded_origin = origin;
        if (vert_start < mesh_vertices_.size()) {
            slice.mesh_vertices.assign(mesh_vertices_.begin() + static_cast<std::ptrdiff_t>(vert_start),
                                       mesh_vertices_.end());
        }
        if (cmd_start < commands_.size()) {
            slice.commands.reserve(commands_.size() - cmd_start);
            for (size_t i = cmd_start; i < commands_.size(); ++i) {
                SceneCommand c = commands_[i];
                if (c.kind == PrimitiveKind::TriangleMesh && c.mesh.first_vertex >= vert_start) {
                    c.mesh.first_vertex -= static_cast<uint32_t>(vert_start);
                }
                slice.commands.push_back(std::move(c));
            }
        }
        if (pre_start < pre_passes_.size()) {
            slice.pre_passes.assign(pre_passes_.begin() + static_cast<std::ptrdiff_t>(pre_start),
                                    pre_passes_.end());
        }
        return slice;
    }

    void replay_slice(const RecordedSceneSlice& slice, Vec2 current_origin) {
        const Vec2 delta = current_origin - slice.recorded_origin;
        const bool moved = (std::fabs(delta.x) > 1e-4f || std::fabs(delta.y) > 1e-4f);
        const uint32_t vert_base = static_cast<uint32_t>(mesh_vertices_.size());

        if (!slice.mesh_vertices.empty()) {
            mesh_vertices_.reserve(mesh_vertices_.size() + slice.mesh_vertices.size());
            for (const PathVertex& pv : slice.mesh_vertices) {
                mesh_vertices_.push_back({moved ? (pv.pos + delta) : pv.pos, pv.color});
            }
        }

        const Rect parent_clip = current_clip();
        commands_.reserve(commands_.size() + slice.commands.size());
        for (const SceneCommand& src_cmd : slice.commands) {
            SceneCommand c = src_cmd;
            if (moved) {
                auto shift_rect = [&](Rect& r) {
                    if (!r.empty()) {
                        r.x += delta.x;
                        r.y += delta.y;
                    }
                };
                shift_rect(c.clip);
                shift_rect(c.clip_rect);
                shift_rect(c.outer_clip_rect);
                switch (c.kind) {
                    case PrimitiveKind::Quad:           shift_rect(c.quad.bounds); break;
                    case PrimitiveKind::Shadow:         shift_rect(c.shadow.bounds); break;
                    case PrimitiveKind::TextureQuad:
                        shift_rect(c.tex_quad.bounds);
                        if (c.tex_quad.has_quad_pts) {
                            for (int qi = 0; qi < 4; ++qi) c.tex_quad.quad_pts[qi] = c.tex_quad.quad_pts[qi] + delta;
                        }
                        break;
                    case PrimitiveKind::MsdfIcon:       shift_rect(c.msdf_icon.bounds); break;
                    case PrimitiveKind::CpuFramebuffer: shift_rect(c.cpu_fb.bounds); break;
                    case PrimitiveKind::Line:
                        c.line.p0 = c.line.p0 + delta;
                        c.line.p1 = c.line.p1 + delta;
                        break;
                    case PrimitiveKind::CustomGpuDraw:  shift_rect(c.custom_bounds); break;
                    case PrimitiveKind::TriangleMesh:   shift_rect(c.mesh.bounds); break;
                    case PrimitiveKind::PushLayer:      shift_rect(c.layer.bounds); break;
                    case PrimitiveKind::PopLayer:       break;
                }
            }
            c.clip = c.clip.intersect(parent_clip);
            if (c.kind == PrimitiveKind::TriangleMesh) {
                c.mesh.first_vertex += vert_base;
            }
            commands_.push_back(std::move(c));
        }

        for (const auto& pp : slice.pre_passes) {
            if (pp) pre_passes_.push_back(pp);
        }
    }

    const std::vector<SceneCommand>& commands() const { return commands_; }
    const std::vector<PathVertex>& mesh_vertices() const { return mesh_vertices_; }
    const std::vector<GpuPrePassCallback>& pre_pass_callbacks() const { return pre_passes_; }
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
    std::vector<GpuPrePassCallback> pre_passes_;
};

} // namespace prismaui
