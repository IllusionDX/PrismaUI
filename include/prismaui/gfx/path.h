#pragma once

#include <cstdint>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

struct PathVertex {
    Vec2 pos{};
    Color color{};
};

enum class LineCap : uint8_t {
    Butt = 0,
    Round = 1,
    Square = 2
};

enum class LineJoin : uint8_t {
    Miter = 0,
    Bevel = 1,
    Round = 2
};

enum class FillRule : uint8_t {
    NonZero = 0,
    EvenOdd = 1
};

struct StrokeStyle {
    float width = 1.5f;
    LineJoin join = LineJoin::Round;
    LineCap cap = LineCap::Round;
    float miter_limit = 4.0f;
    bool anti_alias = true;
};

/// Low-level 2D vector path builder & anti-aliased triangle mesh tessellator.
/// Produces hardware-ready `PathVertex` triangle lists (zero MSAA required via subpixel alpha fringe)
/// for waveform curves, node-graph Bezier wires, DAW rotary knob arcs, gauges, and custom vector icons.
class PathBuilder {
public:
    PathBuilder() = default;

    void clear();
    bool empty() const noexcept { return contours_.empty(); }

    PathBuilder& move_to(Vec2 p);
    PathBuilder& line_to(Vec2 p);
    PathBuilder& quad_to(Vec2 ctrl, Vec2 to);
    PathBuilder& cubic_to(Vec2 c1, Vec2 c2, Vec2 to);
    PathBuilder& arc(Vec2 center, float radius, float start_angle_rad, float sweep_angle_rad);
    PathBuilder& arc_to(Vec2 p1, Vec2 p2, float radius);
    PathBuilder& rect(Rect r);
    PathBuilder& rounded_rect(Rect r, Corners radii);
    PathBuilder& circle(Vec2 center, float radius);
    PathBuilder& close();

    /// Tessellates all contours into an anti-aliased stroke triangle list appended to `out_vertices`.
    void build_stroke(Color color, const StrokeStyle& style, std::vector<PathVertex>& out_vertices,
                      const Affine2D& transform = Affine2D::identity()) const;

    /// Tessellates all contours into an anti-aliased filled triangle list appended to `out_vertices`.
    void build_fill(Color color, FillRule rule, bool anti_alias, std::vector<PathVertex>& out_vertices,
                    const Affine2D& transform = Affine2D::identity()) const;

private:
    struct Contour {
        std::vector<Vec2> points;
        bool closed = false;
    };

    Contour& ensure_open_contour(Vec2 start_fallback = {});

    std::vector<Contour> contours_;
    bool need_new_contour_ = true;
};

} // namespace prismaui
