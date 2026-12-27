#include "prismaui/ui/text.h"

#include <cmath>

namespace pui {

LayoutNodeId TextElement::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    FlexStyle style{};
    style.flex_shrink = 0.0f;
    if (cx.glyphs) {
        cached_layout_ = cx.glyphs->layout_text(content_, font_, cx.dpi_scale);
        style.width = Length::px(std::ceil(cached_layout_.size.width));
        style.height = Length::px(std::ceil(cached_layout_.size.height));
    } else {
        style.width = Length::px(static_cast<float>(content_.size()) * font_.size_px * 0.55f);
        style.height = Length::px(std::ceil(font_.size_px * 1.3f));
    }
    layout_id_ = cx.tree.add_node(style, parent);
    return layout_id_;
}

void TextElement::prepaint(Rect /*bounds*/, Window& /*window*/, PrepaintContext& /*cx*/) {}

void TextElement::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    if (!cx.glyphs || color_.is_transparent()) return;
    TextureHandle atlas = cx.glyphs->atlas_texture();
    if (!atlas.valid()) return;

    // Snap text origin to physical pixel grid so every cached glyph lands 1:1 on physical pixels
    float ox = std::round(bounds.x * cx.dpi_scale) / cx.dpi_scale;
    float oy = std::round(bounds.y * cx.dpi_scale) / cx.dpi_scale;

    for (const auto& g : cached_layout_.glyphs) {
        Rect r{ox + g.bounds.x, oy + g.bounds.y, g.bounds.w, g.bounds.h};
        scene.paint_texture(r, atlas, g.uv_rect, /*nearest_filter=*/true, color_);
    }
}

} // namespace pui
