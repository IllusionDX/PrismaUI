#include "prismaui/ui/canvas.h"

namespace prismaui {

LayoutNodeId CanvasElement::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    layout_id_ = cx.tree.add_node(style_, parent);
    return layout_id_;
}

void CanvasElement::prepaint(Rect bounds, Window& window, PrepaintContext& cx) {
    if (prepaint_fn_) {
        prepaint_fn_(bounds, window, cx);
    }
}

void CanvasElement::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    if (pre_pass_fn_) {
        scene.enqueue_gpu_pre_pass(pre_pass_fn_);
    }
    if (!paint_fn_) return;
    if (clip_) scene.push_clip(bounds, corners_);
    paint_fn_(bounds, scene, cx);
    if (clip_) scene.pop_clip();
}

} // namespace prismaui
