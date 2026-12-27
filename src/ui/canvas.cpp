#include "prismaui/ui/canvas.h"

namespace pui {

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
    if (!paint_fn_) return;
    if (clip_) scene.push_clip(bounds);
    paint_fn_(bounds, scene, cx);
    if (clip_) scene.pop_clip();
}

} // namespace pui
