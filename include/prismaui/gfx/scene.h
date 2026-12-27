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
    Rect clip{};
    Corners clip_radii{};
    QuadPrimitive quad{};
    ShadowPrimitive shadow{};
    TextureQuadPrimitive tex_quad{};
    MsdfIconPrimitive msdf_icon{};
    CpuFramebufferPrimitive cpu_fb{};
    LinePrimitive line{};
    CustomGpuDrawCallback custom_draw;
    Rect custom_bounds{};
};

/// Atomic per-frame display list built during `paint()` and executed in a single pass
/// by the active backend (D3D11 or Software). Z-order is strictly determined by tree order.
class Scene {
public:
    struct ClipEntry {
        Rect rect{};
        Corners radii{};
    };

    void clear(Rect viewport_bounds) {
        commands_.clear();
        clip_stack_.clear();
        viewport_ = viewport_bounds;
        clip_stack_.push_back({viewport_bounds, {}});
    }

    Rect current_clip() const {
        return clip_stack_.empty() ? viewport_ : clip_stack_.back().rect;
    }

    Corners current_clip_radii() const {
        return clip_stack_.empty() ? Corners{} : clip_stack_.back().radii;
    }

    void push_clip(Rect rect, Corners radii = {}) {
        Rect clipped = current_clip().intersect(rect);
        // Preserve parent rounded radii if this clip is rectangular and inside the parent
        bool has_r = (radii.tl > 0.0f || radii.tr > 0.0f || radii.br > 0.0f || radii.bl > 0.0f);
        Corners effective_r = has_r ? radii : current_clip_radii();
        clip_stack_.push_back({clipped, effective_r});
    }

    void pop_clip() {
        if (clip_stack_.size() > 1) clip_stack_.pop_back();
    }

    void paint_quad(const QuadPrimitive& q) {
        if (current_clip().empty() || q.bounds.empty()) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::Quad;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.quad = q;
        commands_.push_back(std::move(cmd));
    }

    void paint_shadow(const ShadowPrimitive& s) {
        if (current_clip().empty() || s.bounds.empty() || !s.shadow.is_visible()) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::Shadow;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.shadow = s;
        commands_.push_back(std::move(cmd));
    }

    void paint_texture(Rect bounds, TextureHandle tex,
                       Rect uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
                       bool nearest_filter = false,
                       Color tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        if (current_clip().empty() || bounds.empty() || !tex.valid()) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::TextureQuad;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.tex_quad = {bounds, uv_rect, tex, tint, {}, nearest_filter};
        commands_.push_back(std::move(cmd));
    }

    void paint_msdf_icon(Rect bounds, TextureHandle atlas_tex, Rect uv_rect,
                         Color tint, float px_range = 4.0f) {
        if (current_clip().empty() || bounds.empty() || !atlas_tex.valid() || tint.is_transparent()) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::MsdfIcon;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.msdf_icon = {bounds, uv_rect, atlas_tex, tint, px_range};
        commands_.push_back(std::move(cmd));
    }

    void paint_cpu_framebuffer(Rect bounds, const CpuFramebufferView& view) {
        if (current_clip().empty() || bounds.empty() || !view.valid()) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::CpuFramebuffer;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.cpu_fb = {bounds, view};
        commands_.push_back(std::move(cmd));
    }

    void paint_line(Vec2 p0, Vec2 p1, Color color, float thickness = 1.0f) {
        if (current_clip().empty() || color.is_transparent()) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::Line;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.line = {p0, p1, color, thickness};
        commands_.push_back(std::move(cmd));
    }

    void paint_custom_gpu(Rect bounds, CustomGpuDrawCallback cb) {
        if (current_clip().empty() || bounds.empty() || !cb) return;
        SceneCommand cmd{};
        cmd.kind = PrimitiveKind::CustomGpuDraw;
        cmd.clip = current_clip();
        cmd.clip_radii = current_clip_radii();
        cmd.custom_bounds = bounds;
        cmd.custom_draw = std::move(cb);
        commands_.push_back(std::move(cmd));
    }

    const std::vector<SceneCommand>& commands() const { return commands_; }
    Rect viewport() const { return viewport_; }

private:
    Rect viewport_{};
    std::vector<ClipEntry> clip_stack_;
    std::vector<SceneCommand> commands_;
};

} // namespace pui
