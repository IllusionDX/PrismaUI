#include "prismaui/ui/text.h"

#include <algorithm>
#include <cmath>

namespace prismaui {

LayoutNodeId TextElement::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    if (has_size_rem_) {
        const float root_em = (cx.root_font_size > 0.0f) ? cx.root_font_size : 16.0f;
        font_.size_px = std::max(1.0f, size_rem_ * root_em);
    }

    FlexStyle style{};
    style.flex_shrink = 0.0f;
    if (cx.glyphs) {
        if (max_width_ > 0.0f) {
            cached_layout_ = elide_
                ? cx.glyphs->layout_text_elided_shared(content_, font_, cx.dpi_scale, max_width_)
                : cx.glyphs->layout_text_wrapped_shared(content_, font_, cx.dpi_scale, max_width_);
        } else {
            cached_layout_ = cx.glyphs->layout_text_shared(content_, font_, cx.dpi_scale);
        }
        const Size sz = cached_layout_ ? cached_layout_->size : Size{};
        style.width = Length::px(std::ceil(sz.width));
        style.height = Length::px(std::ceil(sz.height));
    } else {
        cached_layout_.reset();
        style.width = Length::px(static_cast<float>(content_.size()) * font_.size_px * 0.55f);
        style.height = Length::px(std::ceil(font_.size_px * 1.3f));
    }
    layout_id_ = cx.tree.add_node(style, parent);
    return layout_id_;
}

void TextElement::prepaint(Rect /*bounds*/, Window& /*window*/, PrepaintContext& /*cx*/) {}

void TextElement::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    Color eff_color = color_;
    for (const auto& rule : group_hover_colors_) {
        if (cx.is_group_hovered(rule.group_name_id)) {
            eff_color = rule.color;
        }
    }
    if (!cx.glyphs || !cached_layout_ || eff_color.is_transparent()) return;

    const float safe_dpi = std::max(0.5f, cx.dpi_scale);
    const float ox = std::round(bounds.x * safe_dpi) / safe_dpi;
    const float oy = std::round(bounds.y * safe_dpi) / safe_dpi;

    for (const auto& g : cached_layout_->glyphs) {
        TextureHandle atlas = cx.glyphs->atlas_texture(g.page_index);
        if (!atlas.valid()) continue;
        Rect r{ox + g.bounds.x, oy + g.bounds.y, g.bounds.w, g.bounds.h};
        Color tint = g.is_color ? Color{1.0f, 1.0f, 1.0f, eff_color.a} : eff_color;
        scene.paint_texture(r, atlas, g.uv_rect, /*nearest_filter=*/true, tint);
    }

    for (const auto& dec : cached_layout_->decoration_rects) {
        QuadPrimitive q{};
        q.bounds = {ox + dec.x, oy + dec.y, dec.w, dec.h};
        q.background = eff_color;
        q.background_end = eff_color;
        q.snap_to_pixel = true;
        scene.paint_quad(q);
    }
}

} // namespace prismaui
