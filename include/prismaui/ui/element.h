#pragma once

#include <memory>
#include "prismaui/core/animation.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/events.h"
#include "prismaui/layout/flexbox.h"

namespace pui {

class Window;
class GlyphCache;

struct LayoutContext {
    LayoutTree& tree;
    GlyphCache* glyphs = nullptr;
    float dpi_scale = 1.0f;
};

struct PrepaintContext {
    const LayoutTree& tree;
    HitboxRegistry& hitboxes;
    Vec2 mouse_pos{};
    uint64_t captured_id = 0;
    uint64_t focused_id = 0;
    bool focus_visible = false;
    Rect clip_rect{};
    Vec2 offset{};
    GlyphCache* glyphs = nullptr;
    float dpi_scale = 1.0f;
};

struct PaintContext {
    const LayoutTree& tree;
    GpuContext& gpu;
    float dpi_scale = 1.0f;
    Vec2 mouse_pos{};
    float dt = 0.016f;
    TransitionStore* transitions = nullptr;
    GlyphCache* glyphs = nullptr;
    Vec2 offset{};
};

/// Base interface for any UI element in PrismaUI (Div, Canvas, or user-defined components).
class Element {
public:
    virtual ~Element() = default;

    /// Phase 1: Register Flexbox node(s) into `cx.tree` and return this element's root node id.
    virtual LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) = 0;

    /// Phase 2: Register hitboxes, cursors, and input handlers using the computed `bounds`.
    virtual void prepaint(Rect bounds, Window& window, PrepaintContext& cx) = 0;

    /// Phase 3: Emit atomic render primitives into `scene` using the shared `cx.gpu` context.
    virtual void paint(Rect bounds, Scene& scene, PaintContext& cx) = 0;
};

using ElementPtr = std::unique_ptr<Element>;

} // namespace pui
