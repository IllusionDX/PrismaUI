#pragma once

#include <functional>
#include <utility>
#include "prismaui/ui/element.h"

namespace pui {

using CanvasPrepaintFn = std::function<void(Rect bounds, Window& window, PrepaintContext& cx)>;
using CanvasPaintFn    = std::function<void(Rect bounds, Scene& scene, PaintContext& cx)>;

/// First-class generic custom canvas element:
/// Takes two lambdas:
///   1. `prepaint(bounds, window, cx)`: register hitboxes, handle pointer/wheel/key events, update state.
///   2. `paint(bounds, scene, cx)`: emit primitives, zero-copy GPU textures (`cx.gpu`), custom shaders,
///      or a CPU dirty-rect framebuffer in software mode — all in the exact same atomic frame pass!
class CanvasElement : public Element {
public:
    CanvasElement(CanvasPrepaintFn prepaint_fn, CanvasPaintFn paint_fn)
        : prepaint_fn_(std::move(prepaint_fn))
        , paint_fn_(std::move(paint_fn)) {}

    CanvasElement(CanvasElement&&) noexcept = default;
    CanvasElement& operator=(CanvasElement&&) noexcept = default;

#define PUI_CANVAS_METHOD(name, params, body) \
    CanvasElement&  name params &  { body return *this; } \
    CanvasElement&& name params && { body return std::move(*this); }

    // Flexbox sizing helpers so `canvas(...)` composes identically to `div()`
    PUI_CANVAS_METHOD(flex_grow, (float v = 1.0f), { style_.flex_grow = v; })
    PUI_CANVAS_METHOD(flex_shrink, (float v = 1.0f), { style_.flex_shrink = v; })
    PUI_CANVAS_METHOD(w, (float px), { style_.width = Length::px(px); })
    PUI_CANVAS_METHOD(h, (float px), { style_.height = Length::px(px); })
    PUI_CANVAS_METHOD(w_full, (), { style_.width = Length::percent(100.0f); })
    PUI_CANVAS_METHOD(h_full, (), { style_.height = Length::percent(100.0f); })
    PUI_CANVAS_METHOD(size_full, (), { style_.width = Length::percent(100.0f); style_.height = Length::percent(100.0f); })
    PUI_CANVAS_METHOD(min_w, (float px), { style_.min_width = px; })
    PUI_CANVAS_METHOD(min_h, (float px), { style_.min_height = px; })
    PUI_CANVAS_METHOD(clip, (bool enabled = true), { clip_ = enabled; })

#undef PUI_CANVAS_METHOD

    ElementPtr into_any() && {
        return std::make_unique<CanvasElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    FlexStyle style_{};
    bool clip_ = true;
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    CanvasPrepaintFn prepaint_fn_;
    CanvasPaintFn paint_fn_;
};

/// Constructor helper: `canvas(prepaint_lambda, paint_lambda).flex_grow(1).h_full()`
inline CanvasElement canvas(CanvasPrepaintFn prepaint_fn, CanvasPaintFn paint_fn) {
    return CanvasElement(std::move(prepaint_fn), std::move(paint_fn));
}

} // namespace pui
