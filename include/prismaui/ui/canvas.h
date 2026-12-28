#pragma once

#include <functional>
#include <utility>
#include "prismaui/ui/element.h"

namespace prismaui {

using CanvasPrepaintFn = std::function<void(Rect bounds, Window& window, PrepaintContext& cx)>;
using CanvasPaintFn    = std::function<void(Rect bounds, Scene& scene, PaintContext& cx)>;

// Low-level custom canvas primitive taking `prepaint` and `paint` callbacks plus an optional
// `on_pre_pass` GPU hook executed before the swapchain render pass opens.
// Enables compositing application-owned offscreen render targets (`RGBA16F`/`RGBA8`/`BGRA8`),
// pre-pass compute/3D pipelines, inline `paint_custom_gpu` draws, or CPU framebuffers in the same frame.
class CanvasElement : public Element {
public:
    CanvasElement(CanvasPrepaintFn prepaint_fn, CanvasPaintFn paint_fn)
        : prepaint_fn_(std::move(prepaint_fn))
        , paint_fn_(std::move(paint_fn)) {}

    CanvasElement(CanvasElement&&) noexcept = default;
    CanvasElement& operator=(CanvasElement&&) noexcept = default;

#define PUI_CANVAS_METHOD(name, params, ...) \
    CanvasElement&  name params &  { __VA_ARGS__ return *this; } \
    CanvasElement&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_CANVAS_METHOD(flex_1, (), { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; })
    PUI_CANVAS_METHOD(flex_grow, (float v = 1.0f), { style_.flex_grow = v; })
    PUI_CANVAS_METHOD(flex_shrink, (float v = 1.0f), { style_.flex_shrink = v; })
    PUI_CANVAS_METHOD(w, (float px), { style_.width = Length::px(px); })
    PUI_CANVAS_METHOD(h, (float px), { style_.height = Length::px(px); })
    PUI_CANVAS_METHOD(w_full, (), { style_.width = Length::percent(100.0f); })
    PUI_CANVAS_METHOD(h_full, (), { style_.height = Length::percent(100.0f); })
    PUI_CANVAS_METHOD(size_full, (), { style_.width = Length::percent(100.0f); style_.height = Length::percent(100.0f); })
    PUI_CANVAS_METHOD(min_w, (float px), { style_.min_width = px; })
    PUI_CANVAS_METHOD(min_h, (float px), { style_.min_height = px; })
    PUI_CANVAS_METHOD(aspect_ratio, (float ratio), { style_.aspect_ratio = ratio; })
    PUI_CANVAS_METHOD(clip, (bool enabled = true), { clip_ = enabled; })
    PUI_CANVAS_METHOD(rounded, (float radius), { corners_ = Corners::all(radius); })
    PUI_CANVAS_METHOD(rounded_corners, (float tl, float tr, float br, float bl), { corners_ = {tl, tr, br, bl}; })
    PUI_CANVAS_METHOD(on_pre_pass, (GpuPrePassCallback cb), { pre_pass_fn_ = std::move(cb); })

#undef PUI_CANVAS_METHOD

    ElementPtr into_any() && {
        return make_heap_element<CanvasElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    FlexStyle style_{};
    Corners corners_{};
    bool clip_ = true;
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    CanvasPrepaintFn prepaint_fn_;
    CanvasPaintFn paint_fn_;
    GpuPrePassCallback pre_pass_fn_;
};

inline CanvasElement canvas(CanvasPrepaintFn prepaint_fn, CanvasPaintFn paint_fn) {
    return CanvasElement(std::move(prepaint_fn), std::move(paint_fn));
}

} // namespace prismaui
