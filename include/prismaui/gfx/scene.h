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

// Deduplicated clip entry stored once per unique scissor + dual-rounded-clip state in `Scene::clips()`.
struct SceneClip {
    Rect scissor{};          // Intersected axis-aligned scissor in logical DIPs
    Rect clip_rect{};        // Primary rounded clip box in logical DIPs
    Corners clip_radii{};    // Primary rounded clip radii in logical DIPs
    Rect outer_clip_rect{};  // Ancestor rounded clip box when nested rounded clips coexist
    Corners outer_clip_radii{}; // Ancestor rounded clip radii

    constexpr bool operator==(const SceneClip& o) const noexcept {
        return scissor.x == o.scissor.x && scissor.y == o.scissor.y &&
               scissor.w == o.scissor.w && scissor.h == o.scissor.h &&
               clip_rect.x == o.clip_rect.x && clip_rect.y == o.clip_rect.y &&
               clip_rect.w == o.clip_rect.w && clip_rect.h == o.clip_rect.h &&
               clip_radii.tl == o.clip_radii.tl && clip_radii.tr == o.clip_radii.tr &&
               clip_radii.br == o.clip_radii.br && clip_radii.bl == o.clip_radii.bl &&
               outer_clip_rect.x == o.outer_clip_rect.x && outer_clip_rect.y == o.outer_clip_rect.y &&
               outer_clip_rect.w == o.outer_clip_rect.w && outer_clip_rect.h == o.outer_clip_rect.h &&
               outer_clip_radii.tl == o.outer_clip_radii.tl && outer_clip_radii.tr == o.outer_clip_radii.tr &&
               outer_clip_radii.br == o.outer_clip_radii.br && outer_clip_radii.bl == o.outer_clip_radii.bl;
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
static_assert(std::is_trivially_copyable_v<SceneClip> && std::is_trivially_destructible_v<SceneClip>);

// Reference-counted wrapper around `CustomGpuDrawCallback` allowing `RecordedSceneSlice` replays
// without cloning heap-allocated functors.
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

struct CustomGpuDrawEntry {
    Rect bounds{};
    CustomGpuDrawHandle callback{};
};

namespace scene_cmd_flags {
constexpr uint8_t NearestFilter = 1u << 0;
constexpr uint8_t Premultiplied = 1u << 1;
} // namespace scene_cmd_flags

// 32-byte trivially-copyable display-list record (2 commands per 64-byte CPU cache line).
// Clip geometry is deduplicated in `Scene::clips()` via `clip_id`, and primitive payloads live in
// contiguous typed side pools indexed by `payload_index` (or inline for `TriangleMesh` / `PushLayer`).
struct SceneCommand {
    PrimitiveKind kind = PrimitiveKind::Quad;
    uint8_t flags = 0;
    uint16_t reserved = 0;
    uint32_t clip_id = 0;
    uint32_t payload_index = 0;
    union {
        uint32_t vertex_count = 0; // TriangleMesh::vertex_count
        float layer_opacity;       // PushLayer::opacity
    };
    Rect bounds{}; // Logical-DIP visual AABB (expanded for outset Shadow blur/spread and Line thickness)
};

static_assert(sizeof(SceneCommand) == 32, "SceneCommand must fit in exactly 32 bytes");
static_assert(std::is_trivially_copyable_v<SceneCommand> && std::is_trivially_destructible_v<SceneCommand>);

// Reusable scratch storage for `Scene::build_coalesced_indices` so GPU backends reorder non-overlapping
// batches (`Quad` / `TextureQuad` / `MsdfIcon` / `TriangleMesh`) in O(N) with zero per-frame allocations.
struct SceneCoalesceScratch {
    struct BatchRun {
        uint8_t group = 0; // 1=Quad/Shadow, 2=Tex, 3=Msdf, 4=Mesh, 0=Unbatchable(Line)
        uint8_t flags = 0;
        uint32_t clip_id = 0;
        uint64_t tex_id = 0;
        Rect union_bounds{};
        uint32_t head = ~0u;
        uint32_t tail = ~0u;
    };
    std::vector<BatchRun> runs;
    std::vector<uint32_t> next_in_run;
};

// Cached slice of `SceneCommand`s, side pools, and `PathVertex` data recorded by a retained `ViewNode`.
// Indices inside `commands` are stored relative to this slice's local pools so the slice can be
// replayed into future frames in O(slice_size) without re-running `Element::paint()`.
struct RecordedSceneSlice {
    Vec2 recorded_origin{};
    std::vector<SceneClip> clips;
    std::vector<SceneCommand> commands;
    std::vector<QuadPrimitive> quads;
    std::vector<ShadowPrimitive> shadows;
    std::vector<TextureQuadPrimitive> tex_quads;
    std::vector<MsdfIconPrimitive> msdf_icons;
    std::vector<CpuFramebufferPrimitive> cpu_fbs;
    std::vector<LinePrimitive> lines;
    std::vector<CustomGpuDrawEntry> custom_draws;
    std::vector<PathVertex> mesh_vertices;
    std::vector<GpuPrePassCallback> pre_passes;

    const SceneClip& clip(const SceneCommand& cmd) const noexcept { return clips[cmd.clip_id]; }
    const QuadPrimitive& quad(const SceneCommand& cmd) const noexcept { return quads[cmd.payload_index]; }
    const ShadowPrimitive& shadow(const SceneCommand& cmd) const noexcept { return shadows[cmd.payload_index]; }
    const TextureQuadPrimitive& tex_quad(const SceneCommand& cmd) const noexcept { return tex_quads[cmd.payload_index]; }
    const MsdfIconPrimitive& msdf_icon(const SceneCommand& cmd) const noexcept { return msdf_icons[cmd.payload_index]; }
    const CpuFramebufferPrimitive& cpu_fb(const SceneCommand& cmd) const noexcept { return cpu_fbs[cmd.payload_index]; }
    const LinePrimitive& line(const SceneCommand& cmd) const noexcept { return lines[cmd.payload_index]; }
    TriangleMeshPrimitive mesh(const SceneCommand& cmd) const noexcept {
        return {cmd.bounds, cmd.payload_index, cmd.vertex_count};
    }
    LayerPrimitive layer(const SceneCommand& cmd) const noexcept {
        return {cmd.bounds, cmd.layer_opacity};
    }
    const CustomGpuDrawEntry& custom_draw(const SceneCommand& cmd) const noexcept {
        return custom_draws[cmd.payload_index];
    }
};

namespace detail {

inline Rect shadow_visual_bounds(const ShadowPrimitive& s) noexcept {
    if (s.shadow.inset) {
        return {s.bounds.x - 1.0f, s.bounds.y - 1.0f, s.bounds.w + 2.0f, s.bounds.h + 2.0f};
    }
    const float blur = std::max(0.0f, s.shadow.blur);
    const float spread = s.shadow.spread;
    const float pad = blur * 2.0f + 4.0f;
    const float ix = s.bounds.x + s.shadow.offset.x - spread;
    const float iy = s.bounds.y + s.shadow.offset.y - spread;
    const float iw = std::max(1.0f, s.bounds.w + spread * 2.0f);
    const float ih = std::max(1.0f, s.bounds.h + spread * 2.0f);
    return {ix - pad, iy - pad, iw + pad * 2.0f, ih + pad * 2.0f};
}

inline Rect line_visual_bounds(const LinePrimitive& ln) noexcept {
    const float pad = std::max(1.0f, ln.thickness) + 4.0f;
    const float x0 = std::min(ln.p0.x, ln.p1.x) - pad;
    const float y0 = std::min(ln.p0.y, ln.p1.y) - pad;
    const float x1 = std::max(ln.p0.x, ln.p1.x) + pad;
    const float y1 = std::max(ln.p0.y, ln.p1.y) + pad;
    return {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

inline Rect union_visual_rect(Rect a, Rect b) noexcept {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const float x0 = std::min(a.x, b.x);
    const float y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.right(), b.right());
    const float y1 = std::max(a.bottom(), b.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
}

} // namespace detail

// Atomic per-frame display list built during `paint()` and executed in a single pass.
class Scene {
public:
    struct ClipEntry {
        Rect scissor{};
        RoundedClip primary{};
        RoundedClip outer{};
        uint32_t clip_id = 0;
    };

    void clear(Rect viewport_bounds) {
        commands_.clear();
        clips_.clear();
        quads_.clear();
        shadows_.clear();
        tex_quads_.clear();
        msdf_icons_.clear();
        cpu_fbs_.clear();
        lines_.clear();
        custom_draws_.clear();
        mesh_vertices_.clear();
        pre_passes_.clear();
        clip_stack_.clear();
        transform_stack_.clear();
        layer_depth_ = 0;
        viewport_ = viewport_bounds;

        const uint32_t root_clip_id = intern_clip({viewport_bounds, viewport_bounds, {}, {}, {}});
        clip_stack_.push_back({viewport_bounds, {}, {}, root_clip_id});
        transform_stack_.push_back(Affine2D::identity());
    }

    Rect current_clip() const {
        return clip_stack_.empty() ? viewport_ : clip_stack_.back().scissor;
    }

    uint32_t current_clip_id() const {
        return clip_stack_.empty() ? 0u : clip_stack_.back().clip_id;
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
        Rect eff_bounds = bounds.empty()
                              ? current_clip()
                              : current_transform().apply_aabb(bounds).intersect(current_clip());
        SceneCommand cmd = make_cmd(PrimitiveKind::PushLayer, eff_bounds);
        cmd.layer_opacity = clamped_op;
        commands_.push_back(cmd);
        ++layer_depth_;
    }

    void pop_layer() {
        if (layer_depth_ == 0) return;
        --layer_depth_;
        SceneCommand cmd = make_cmd(PrimitiveKind::PopLayer, current_clip());
        commands_.push_back(cmd);
    }

    void push_clip(Rect rect, Corners radii = {}) {
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) {
            rect = xf.apply_aabb(rect);
            const float s = xf.uniform_scale();
            radii = {radii.tl * s, radii.tr * s, radii.br * s, radii.bl * s};
        }
        ClipEntry prev = clip_stack_.empty() ? ClipEntry{viewport_, {}, {}, 0u} : clip_stack_.back();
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

        SceneClip sc{};
        sc.scissor = next.scissor;
        sc.clip_rect = next.primary.has_radii() ? next.primary.rect : next.scissor;
        sc.clip_radii = next.primary.radii;
        sc.outer_clip_rect = next.outer.rect;
        sc.outer_clip_radii = next.outer.radii;
        next.clip_id = intern_clip(sc);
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
                emit_quad_command(bg_q);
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
                emit_quad_command(sq);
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

        emit_quad_command(q);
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
        const Rect vis_bounds = detail::shadow_visual_bounds(s);
        SceneCommand cmd = make_cmd(PrimitiveKind::Shadow, vis_bounds);
        cmd.payload_index = static_cast<uint32_t>(shadows_.size());
        shadows_.push_back(s);
        commands_.push_back(cmd);
    }

    void paint_texture(Rect bounds, TextureHandle tex,
                       Rect uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
                       bool nearest_filter = false,
                       Color tint = {1.0f, 1.0f, 1.0f, 1.0f},
                       AlphaMode alpha_mode = AlphaMode::Straight) {
        if (current_clip().empty() || bounds.empty() || !tex.valid()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_axis_aligned()) {
            const Vec2 p0 = xf.apply({bounds.x, bounds.y});
            const Vec2 p1 = xf.apply({bounds.right(), bounds.y});
            const Vec2 p2 = xf.apply({bounds.right(), bounds.bottom()});
            const Vec2 p3 = xf.apply({bounds.x, bounds.bottom()});
            const Rect aabb = xf.apply_aabb(bounds);
            SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad, aabb);
            if (nearest_filter) cmd.flags |= scene_cmd_flags::NearestFilter;
            if (alpha_mode == AlphaMode::Premultiplied) cmd.flags |= scene_cmd_flags::Premultiplied;
            cmd.payload_index = static_cast<uint32_t>(tex_quads_.size());
            tex_quads_.push_back({aabb, uv_rect, tex, tint, nearest_filter, alpha_mode, true, {p0, p1, p2, p3}});
            commands_.push_back(cmd);
            return;
        }
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad, bounds);
        if (nearest_filter) cmd.flags |= scene_cmd_flags::NearestFilter;
        if (alpha_mode == AlphaMode::Premultiplied) cmd.flags |= scene_cmd_flags::Premultiplied;
        cmd.payload_index = static_cast<uint32_t>(tex_quads_.size());
        tex_quads_.push_back({bounds, uv_rect, tex, tint, nearest_filter, alpha_mode, false, {}});
        commands_.push_back(cmd);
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
        SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad, aabb);
        if (nearest_filter) cmd.flags |= scene_cmd_flags::NearestFilter;
        if (alpha_mode == AlphaMode::Premultiplied) cmd.flags |= scene_cmd_flags::Premultiplied;
        cmd.payload_index = static_cast<uint32_t>(tex_quads_.size());
        tex_quads_.push_back({aabb, uv_rect, tex, tint, nearest_filter, alpha_mode, true, {q[0], q[1], q[2], q[3]}});
        commands_.push_back(cmd);
    }

    void paint_msdf_icon(Rect bounds, TextureHandle atlas_tex, Rect uv_rect,
                         Color tint, float px_range = 4.0f) {
        if (current_clip().empty() || bounds.empty() || !atlas_tex.valid() || tint.is_transparent()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::MsdfIcon, bounds);
        cmd.payload_index = static_cast<uint32_t>(msdf_icons_.size());
        msdf_icons_.push_back({bounds, uv_rect, atlas_tex, tint, px_range});
        commands_.push_back(cmd);
    }

    void paint_cpu_framebuffer(Rect bounds, const CpuFramebufferView& view) {
        if (current_clip().empty() || bounds.empty() || !view.valid()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::CpuFramebuffer, bounds);
        cmd.payload_index = static_cast<uint32_t>(cpu_fbs_.size());
        cpu_fbs_.push_back({bounds, view});
        commands_.push_back(cmd);
    }

    void paint_line(Vec2 p0, Vec2 p1, Color color, float thickness = 1.0f) {
        if (current_clip().empty() || color.is_transparent()) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) {
            p0 = xf.apply(p0);
            p1 = xf.apply(p1);
            thickness *= xf.uniform_scale();
        }
        LinePrimitive ln{p0, p1, color, thickness};
        SceneCommand cmd = make_cmd(PrimitiveKind::Line, detail::line_visual_bounds(ln));
        cmd.payload_index = static_cast<uint32_t>(lines_.size());
        lines_.push_back(ln);
        commands_.push_back(cmd);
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
        SceneCommand cmd = make_cmd(PrimitiveKind::TriangleMesh, aabb);
        cmd.payload_index = first;
        cmd.vertex_count = static_cast<uint32_t>(tri_verts);
        commands_.push_back(cmd);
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
        SceneCommand cmd = make_cmd(PrimitiveKind::TriangleMesh, aabb);
        cmd.payload_index = first;
        cmd.vertex_count = count;
        commands_.push_back(cmd);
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
        SceneCommand cmd = make_cmd(PrimitiveKind::TriangleMesh, aabb);
        cmd.payload_index = first;
        cmd.vertex_count = count;
        commands_.push_back(cmd);
    }

    void paint_custom_gpu(Rect bounds, CustomGpuDrawCallback cb) {
        if (current_clip().empty() || bounds.empty() || !cb) return;
        const Affine2D& xf = current_transform();
        if (!xf.is_identity()) bounds = xf.apply_aabb(bounds);
        SceneCommand cmd = make_cmd(PrimitiveKind::CustomGpuDraw, bounds);
        cmd.payload_index = static_cast<uint32_t>(custom_draws_.size());
        custom_draws_.push_back({bounds, CustomGpuDrawHandle(std::move(cb))});
        commands_.push_back(cmd);
    }

    // Reorders disjoint commands within identical `clip_id` scopes in O(N) so alternating
    // `Quad` -> `TextureQuad` -> `Quad` -> `TextureQuad` rows collapse into contiguous batches
    // without crossing overlapping primitives, compositing layers, CPU framebuffers,
    // or custom GPU draw callbacks.
    void build_coalesced_indices(std::vector<uint32_t>& out_indices,
                                 SceneCoalesceScratch& scratch) const {
        const size_t n = commands_.size();
        out_indices.clear();
        if (n == 0) return;
        out_indices.reserve(n);
        scratch.next_in_run.assign(n, ~0u);
        scratch.runs.clear();

        auto flush_runs = [&]() {
            for (const auto& run : scratch.runs) {
                for (uint32_t idx = run.head; idx != ~0u; idx = scratch.next_in_run[idx]) {
                    out_indices.push_back(idx);
                }
            }
            scratch.runs.clear();
        };

        auto rects_overlap = [](Rect a, Rect b) noexcept -> bool {
            return a.x < b.right() && b.x < a.right() &&
                   a.y < b.bottom() && b.y < a.bottom();
        };

        constexpr size_t kMaxLookbackRuns = 32;

        for (size_t i = 0; i < n; ++i) {
            const SceneCommand& cmd = commands_[i];
            if (cmd.kind == PrimitiveKind::PushLayer ||
                cmd.kind == PrimitiveKind::PopLayer ||
                cmd.kind == PrimitiveKind::CustomGpuDraw ||
                cmd.kind == PrimitiveKind::CpuFramebuffer) {
                flush_runs();
                out_indices.push_back(static_cast<uint32_t>(i));
                continue;
            }

            const Rect& scissor = clips_[cmd.clip_id].scissor;
            if (scissor.empty()) continue;
            const Rect vis_bounds = cmd.bounds.intersect(scissor);
            if (vis_bounds.empty()) continue;

            uint8_t group = 0;
            uint8_t batch_flags = 0;
            uint64_t tex_id = 0;
            switch (cmd.kind) {
                case PrimitiveKind::Quad:
                case PrimitiveKind::Shadow:
                    group = 1;
                    break;
                case PrimitiveKind::TextureQuad: {
                    group = 2;
                    batch_flags = static_cast<uint8_t>(cmd.flags & scene_cmd_flags::NearestFilter);
                    tex_id = tex_quads_[cmd.payload_index].texture.id;
                    break;
                }
                case PrimitiveKind::MsdfIcon: {
                    group = 3;
                    tex_id = msdf_icons_[cmd.payload_index].texture.id;
                    break;
                }
                case PrimitiveKind::TriangleMesh:
                    group = 4;
                    break;
                case PrimitiveKind::Line:
                default:
                    group = 0;
                    break;
            }

            int matched_run = -1;
            if (group != 0 && !scratch.runs.empty()) {
                const size_t min_r = (scratch.runs.size() > kMaxLookbackRuns)
                                         ? (scratch.runs.size() - kMaxLookbackRuns)
                                         : 0;
                const size_t span_len = scratch.runs.size() - min_r;
                for (size_t step = 0; step < span_len; ++step) {
                    const size_t r = scratch.runs.size() - 1 - step;
                    const auto& cand = scratch.runs[r];
                    if (cand.group == group && cand.clip_id == cmd.clip_id &&
                        cand.tex_id == tex_id && cand.flags == batch_flags) {
                        matched_run = static_cast<int>(r);
                        break;
                    }
                    if (rects_overlap(vis_bounds, cand.union_bounds)) {
                        break;
                    }
                }
            }

            if (matched_run >= 0) {
                auto& run = scratch.runs[static_cast<size_t>(matched_run)];
                scratch.next_in_run[run.tail] = static_cast<uint32_t>(i);
                run.tail = static_cast<uint32_t>(i);
                run.union_bounds = detail::union_visual_rect(run.union_bounds, vis_bounds);
            } else {
                scratch.runs.push_back({
                    group,
                    batch_flags,
                    cmd.clip_id,
                    tex_id,
                    vis_bounds,
                    static_cast<uint32_t>(i),
                    static_cast<uint32_t>(i)
                });
            }
        }

        flush_runs();
    }

    std::vector<uint32_t> build_coalesced_indices() const {
        std::vector<uint32_t> out;
        SceneCoalesceScratch scratch;
        build_coalesced_indices(out, scratch);
        return out;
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
            uint32_t last_src_clip = ~0u;
            uint32_t last_dst_clip = 0;

            for (size_t i = cmd_start; i < commands_.size(); ++i) {
                SceneCommand c = commands_[i];
                if (c.clip_id != last_src_clip) {
                    last_src_clip = c.clip_id;
                    uint32_t found = ~0u;
                    for (size_t k = 0; k < slice.clips.size(); ++k) {
                        if (slice.clips[k] == clips_[c.clip_id]) {
                            found = static_cast<uint32_t>(k);
                            break;
                        }
                    }
                    if (found == ~0u) {
                        found = static_cast<uint32_t>(slice.clips.size());
                        slice.clips.push_back(clips_[c.clip_id]);
                    }
                    last_dst_clip = found;
                }
                c.clip_id = last_dst_clip;

                switch (c.kind) {
                    case PrimitiveKind::Quad: {
                        const uint32_t idx = static_cast<uint32_t>(slice.quads.size());
                        slice.quads.push_back(quads_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::Shadow: {
                        const uint32_t idx = static_cast<uint32_t>(slice.shadows.size());
                        slice.shadows.push_back(shadows_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::TextureQuad: {
                        const uint32_t idx = static_cast<uint32_t>(slice.tex_quads.size());
                        slice.tex_quads.push_back(tex_quads_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::MsdfIcon: {
                        const uint32_t idx = static_cast<uint32_t>(slice.msdf_icons.size());
                        slice.msdf_icons.push_back(msdf_icons_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::CpuFramebuffer: {
                        const uint32_t idx = static_cast<uint32_t>(slice.cpu_fbs.size());
                        slice.cpu_fbs.push_back(cpu_fbs_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::Line: {
                        const uint32_t idx = static_cast<uint32_t>(slice.lines.size());
                        slice.lines.push_back(lines_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::CustomGpuDraw: {
                        const uint32_t idx = static_cast<uint32_t>(slice.custom_draws.size());
                        slice.custom_draws.push_back(custom_draws_[c.payload_index]);
                        c.payload_index = idx;
                        break;
                    }
                    case PrimitiveKind::TriangleMesh:
                        if (c.payload_index >= vert_start) {
                            c.payload_index -= static_cast<uint32_t>(vert_start);
                        }
                        break;
                    case PrimitiveKind::PushLayer:
                    case PrimitiveKind::PopLayer:
                        break;
                }
                slice.commands.push_back(c);
            }
        }
        if (pre_start < pre_passes_.size()) {
            slice.pre_passes.assign(pre_passes_.begin() + static_cast<std::ptrdiff_t>(pre_start),
                                    pre_passes_.end());
        }
        return slice;
    }

    void replay_slice(const RecordedSceneSlice& slice, Vec2 current_origin) {
        if (slice.commands.empty() && slice.pre_passes.empty()) return;

        const Vec2 delta = current_origin - slice.recorded_origin;
        const bool moved = (std::fabs(delta.x) > 1e-4f || std::fabs(delta.y) > 1e-4f);
        const uint32_t vert_base = static_cast<uint32_t>(mesh_vertices_.size());

        auto shift_rect = [&](Rect& r) noexcept {
            if (!r.empty()) {
                r.x += delta.x;
                r.y += delta.y;
            }
        };

        if (!slice.mesh_vertices.empty()) {
            mesh_vertices_.reserve(mesh_vertices_.size() + slice.mesh_vertices.size());
            for (const PathVertex& pv : slice.mesh_vertices) {
                mesh_vertices_.push_back({moved ? (pv.pos + delta) : pv.pos, pv.color});
            }
        }

        const Rect parent_clip = current_clip();
        std::vector<uint32_t> remapped_clips(slice.clips.size(), 0u);
        for (size_t i = 0; i < slice.clips.size(); ++i) {
            SceneClip sc = slice.clips[i];
            if (moved) {
                shift_rect(sc.scissor);
                shift_rect(sc.clip_rect);
                shift_rect(sc.outer_clip_rect);
            }
            sc.scissor = sc.scissor.intersect(parent_clip);
            remapped_clips[i] = intern_clip(sc);
        }

        const uint32_t quad_base = static_cast<uint32_t>(quads_.size());
        if (!slice.quads.empty()) {
            quads_.reserve(quads_.size() + slice.quads.size());
            for (QuadPrimitive q : slice.quads) {
                if (moved) shift_rect(q.bounds);
                quads_.push_back(q);
            }
        }

        const uint32_t shadow_base = static_cast<uint32_t>(shadows_.size());
        if (!slice.shadows.empty()) {
            shadows_.reserve(shadows_.size() + slice.shadows.size());
            for (ShadowPrimitive s : slice.shadows) {
                if (moved) shift_rect(s.bounds);
                shadows_.push_back(s);
            }
        }

        const uint32_t tex_base = static_cast<uint32_t>(tex_quads_.size());
        if (!slice.tex_quads.empty()) {
            tex_quads_.reserve(tex_quads_.size() + slice.tex_quads.size());
            for (TextureQuadPrimitive tq : slice.tex_quads) {
                if (moved) {
                    shift_rect(tq.bounds);
                    if (tq.has_quad_pts) {
                        for (int qi = 0; qi < 4; ++qi) tq.quad_pts[qi] = tq.quad_pts[qi] + delta;
                    }
                }
                tex_quads_.push_back(tq);
            }
        }

        const uint32_t msdf_base = static_cast<uint32_t>(msdf_icons_.size());
        if (!slice.msdf_icons.empty()) {
            msdf_icons_.reserve(msdf_icons_.size() + slice.msdf_icons.size());
            for (MsdfIconPrimitive ic : slice.msdf_icons) {
                if (moved) shift_rect(ic.bounds);
                msdf_icons_.push_back(ic);
            }
        }

        const uint32_t cpu_fb_base = static_cast<uint32_t>(cpu_fbs_.size());
        if (!slice.cpu_fbs.empty()) {
            cpu_fbs_.reserve(cpu_fbs_.size() + slice.cpu_fbs.size());
            for (CpuFramebufferPrimitive fb : slice.cpu_fbs) {
                if (moved) shift_rect(fb.bounds);
                cpu_fbs_.push_back(fb);
            }
        }

        const uint32_t line_base = static_cast<uint32_t>(lines_.size());
        if (!slice.lines.empty()) {
            lines_.reserve(lines_.size() + slice.lines.size());
            for (LinePrimitive ln : slice.lines) {
                if (moved) {
                    ln.p0 = ln.p0 + delta;
                    ln.p1 = ln.p1 + delta;
                }
                lines_.push_back(ln);
            }
        }

        const uint32_t custom_base = static_cast<uint32_t>(custom_draws_.size());
        if (!slice.custom_draws.empty()) {
            custom_draws_.reserve(custom_draws_.size() + slice.custom_draws.size());
            for (CustomGpuDrawEntry cd : slice.custom_draws) {
                if (moved) shift_rect(cd.bounds);
                custom_draws_.push_back(std::move(cd));
            }
        }

        commands_.reserve(commands_.size() + slice.commands.size());
        for (SceneCommand c : slice.commands) {
            if (moved) shift_rect(c.bounds);
            c.clip_id = remapped_clips[c.clip_id];
            switch (c.kind) {
                case PrimitiveKind::Quad:           c.payload_index += quad_base; break;
                case PrimitiveKind::Shadow:         c.payload_index += shadow_base; break;
                case PrimitiveKind::TextureQuad:    c.payload_index += tex_base; break;
                case PrimitiveKind::MsdfIcon:       c.payload_index += msdf_base; break;
                case PrimitiveKind::CpuFramebuffer: c.payload_index += cpu_fb_base; break;
                case PrimitiveKind::Line:           c.payload_index += line_base; break;
                case PrimitiveKind::CustomGpuDraw:  c.payload_index += custom_base; break;
                case PrimitiveKind::TriangleMesh:   c.payload_index += vert_base; break;
                case PrimitiveKind::PushLayer:
                case PrimitiveKind::PopLayer:       break;
            }
            commands_.push_back(c);
        }

        for (const auto& pp : slice.pre_passes) {
            if (pp) pre_passes_.push_back(pp);
        }
    }

    const std::vector<SceneCommand>& commands() const noexcept { return commands_; }
    const std::vector<SceneClip>& clips() const noexcept { return clips_; }
    const std::vector<PathVertex>& mesh_vertices() const noexcept { return mesh_vertices_; }
    const std::vector<GpuPrePassCallback>& pre_pass_callbacks() const noexcept { return pre_passes_; }
    Rect viewport() const noexcept { return viewport_; }

    const SceneClip& clip(const SceneCommand& cmd) const noexcept { return clips_[cmd.clip_id]; }
    const SceneClip& clip_at(uint32_t clip_id) const noexcept { return clips_[clip_id]; }
    const QuadPrimitive& quad(const SceneCommand& cmd) const noexcept { return quads_[cmd.payload_index]; }
    const ShadowPrimitive& shadow(const SceneCommand& cmd) const noexcept { return shadows_[cmd.payload_index]; }
    const TextureQuadPrimitive& tex_quad(const SceneCommand& cmd) const noexcept { return tex_quads_[cmd.payload_index]; }
    const MsdfIconPrimitive& msdf_icon(const SceneCommand& cmd) const noexcept { return msdf_icons_[cmd.payload_index]; }
    const CpuFramebufferPrimitive& cpu_fb(const SceneCommand& cmd) const noexcept { return cpu_fbs_[cmd.payload_index]; }
    const LinePrimitive& line(const SceneCommand& cmd) const noexcept { return lines_[cmd.payload_index]; }
    TriangleMeshPrimitive mesh(const SceneCommand& cmd) const noexcept {
        return {cmd.bounds, cmd.payload_index, cmd.vertex_count};
    }
    LayerPrimitive layer(const SceneCommand& cmd) const noexcept {
        return {cmd.bounds, cmd.layer_opacity};
    }
    const CustomGpuDrawEntry& custom_draw(const SceneCommand& cmd) const noexcept {
        return custom_draws_[cmd.payload_index];
    }

private:
    uint32_t intern_clip(const SceneClip& sc) {
        constexpr size_t kDedupeWindow = 16;
        const size_t n = clips_.size();
        const size_t lookback = std::min(n, kDedupeWindow);
        for (size_t k = 0; k < lookback; ++k) {
            const size_t idx = n - 1 - k;
            if (clips_[idx] == sc) {
                return static_cast<uint32_t>(idx);
            }
        }
        const uint32_t id = static_cast<uint32_t>(n);
        clips_.push_back(sc);
        return id;
    }

    SceneCommand make_cmd(PrimitiveKind k, Rect visual_bounds) const noexcept {
        SceneCommand cmd{};
        cmd.kind = k;
        cmd.clip_id = current_clip_id();
        cmd.bounds = visual_bounds;
        return cmd;
    }

    void emit_quad_command(const QuadPrimitive& q) {
        SceneCommand cmd = make_cmd(PrimitiveKind::Quad, q.bounds);
        cmd.payload_index = static_cast<uint32_t>(quads_.size());
        quads_.push_back(q);
        commands_.push_back(cmd);
    }

    Rect viewport_{};
    uint32_t layer_depth_ = 0;
    std::vector<ClipEntry> clip_stack_;
    std::vector<Affine2D> transform_stack_;
    std::vector<SceneClip> clips_;
    std::vector<SceneCommand> commands_;
    std::vector<QuadPrimitive> quads_;
    std::vector<ShadowPrimitive> shadows_;
    std::vector<TextureQuadPrimitive> tex_quads_;
    std::vector<MsdfIconPrimitive> msdf_icons_;
    std::vector<CpuFramebufferPrimitive> cpu_fbs_;
    std::vector<LinePrimitive> lines_;
    std::vector<CustomGpuDrawEntry> custom_draws_;
    std::vector<PathVertex> mesh_vertices_;
    std::vector<GpuPrePassCallback> pre_passes_;
};

} // namespace prismaui
