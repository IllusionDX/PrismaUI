#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"

namespace pui {

enum class PrimitiveKind : uint8_t {
    Quad,
    Shadow,
    TextureQuad,
    MsdfIcon,
    CpuFramebuffer,
    Line,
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

    constexpr bool is_visible() const { return !color.is_transparent() && (blur > 0.0f || spread > 0.0f); }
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
    CustomGpuDrawCallback custom_draw;
    Rect custom_bounds{};
};

/// Atomic per-frame display list built during `paint()` and executed in a single pass.
/// Preserves exact geometric intersection of nested rectangular and rounded SDF clip regions.
class Scene {
public:
    struct ClipEntry {
        Rect scissor{};
        RoundedClip primary{};
        RoundedClip outer{};
    };

    void clear(Rect viewport_bounds) {
        commands_.clear();
        clip_stack_.clear();
        viewport_ = viewport_bounds;
        clip_stack_.push_back({viewport_bounds, {}, {}});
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

    void push_clip(Rect rect, Corners radii = {}) {
        ClipEntry prev = clip_stack_.empty() ? ClipEntry{viewport_, {}, {}} : clip_stack_.back();
        ClipEntry next{};
        next.scissor = prev.scissor.intersect(rect);

        const bool has_new_r = (radii.tl > 0.0f || radii.tr > 0.0f || radii.br > 0.0f || radii.bl > 0.0f);
        if (!has_new_r) {
            // Rectangular clip: tighten hardware scissor ONLY, keeping ancestor rounded clips at their own exact rects!
            next.primary = prev.primary;
            next.outer = prev.outer;
        } else if (!prev.primary.has_radii()) {
            next.primary = {rect, radii};
            next.outer = {};
        } else if (!prev.outer.has_radii()) {
            // Both parent and child have rounded corners: keep ancestor in `outer` and child in `primary`
            next.outer = prev.primary;
            next.primary = {rect, radii};
        } else {
            // 3+ nested rounded clips: preserve the tighter ancestor in `outer` and new child in `primary`
            next.outer = prev.primary;
            next.primary = {rect, radii};
        }
        clip_stack_.push_back(next);
    }

    void pop_clip() {
        if (clip_stack_.size() > 1) clip_stack_.pop_back();
    }

    void paint_quad(const QuadPrimitive& q) {
        if (current_clip().empty() || q.bounds.empty()) return;
        SceneCommand cmd = make_cmd(PrimitiveKind::Quad);
        cmd.quad = q;
        commands_.push_back(std::move(cmd));
    }

    void paint_shadow(const ShadowPrimitive& s) {
        if (current_clip().empty() || s.bounds.empty() || !s.shadow.is_visible()) return;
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
        SceneCommand cmd = make_cmd(PrimitiveKind::TextureQuad);
        cmd.tex_quad = {bounds, uv_rect, tex, tint, {}, nearest_filter, alpha_mode};
        commands_.push_back(std::move(cmd));
    }

    void paint_msdf_icon(Rect bounds, TextureHandle atlas_tex, Rect uv_rect,
                         Color tint, float px_range = 4.0f) {
        if (current_clip().empty() || bounds.empty() || !atlas_tex.valid() || tint.is_transparent()) return;
        SceneCommand cmd = make_cmd(PrimitiveKind::MsdfIcon);
        cmd.msdf_icon = {bounds, uv_rect, atlas_tex, tint, px_range};
        commands_.push_back(std::move(cmd));
    }

    void paint_cpu_framebuffer(Rect bounds, const CpuFramebufferView& view) {
        if (current_clip().empty() || bounds.empty() || !view.valid()) return;
        SceneCommand cmd = make_cmd(PrimitiveKind::CpuFramebuffer);
        cmd.cpu_fb = {bounds, view};
        commands_.push_back(std::move(cmd));
    }

    void paint_line(Vec2 p0, Vec2 p1, Color color, float thickness = 1.0f) {
        if (current_clip().empty() || color.is_transparent()) return;
        SceneCommand cmd = make_cmd(PrimitiveKind::Line);
        cmd.line = {p0, p1, color, thickness};
        commands_.push_back(std::move(cmd));
    }

    void paint_custom_gpu(Rect bounds, CustomGpuDrawCallback cb) {
        if (current_clip().empty() || bounds.empty() || !cb) return;
        SceneCommand cmd = make_cmd(PrimitiveKind::CustomGpuDraw);
        cmd.custom_bounds = bounds;
        cmd.custom_draw = std::move(cb);
        commands_.push_back(std::move(cmd));
    }

    const std::vector<SceneCommand>& commands() const { return commands_; }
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
    std::vector<ClipEntry> clip_stack_;
    std::vector<SceneCommand> commands_;
};

} // namespace pui
