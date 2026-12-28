#pragma once

#include <utility>
#include "prismaui/gfx/msdf_atlas.h"
#include "prismaui/ui/element.h"

namespace prismaui {

/// First-class MSDF icon element consuming a pre-baked `MsdfIconRef`:
///   icon(atlas.icon("brush")).size(16).color(theme.text)
class IconElement : public Element {
public:
    explicit IconElement(MsdfIconRef ref) : ref_(ref) {
        style_.width = Length::px(16.0f);
        style_.height = Length::px(16.0f);
        style_.flex_shrink = 0.0f;
    }

    IconElement(IconElement&&) noexcept = default;
    IconElement& operator=(IconElement&&) noexcept = default;

#define PUI_ICON_METHOD(name, params, ...) \
    IconElement&  name params &  { __VA_ARGS__ return *this; } \
    IconElement&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_ICON_METHOD(size, (float px), { style_.width = Length::px(px); style_.height = Length::px(px); })
    PUI_ICON_METHOD(w, (float px), { style_.width = Length::px(px); })
    PUI_ICON_METHOD(h, (float px), { style_.height = Length::px(px); })
    PUI_ICON_METHOD(color, (Color c), { color_ = c; })

#undef PUI_ICON_METHOD

    ElementPtr into_any() && {
        return std::make_unique<IconElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override {
        layout_id_ = cx.tree.add_node(style_, parent);
        return layout_id_;
    }

    void prepaint(Rect /*bounds*/, Window& /*window*/, PrepaintContext& /*cx*/) override {}

    void paint(Rect bounds, Scene& scene, PaintContext& /*cx*/) override {
        if (!ref_.valid() || color_.is_transparent()) return;
        scene.paint_msdf_icon(bounds, ref_.texture, ref_.uv_rect, color_, ref_.px_range);
    }

private:
    MsdfIconRef ref_{};
    FlexStyle style_{};
    Color color_ = rgb(0xEDEDEF);
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
};

inline IconElement icon(MsdfIconRef ref) {
    return IconElement(ref);
}

} // namespace prismaui
