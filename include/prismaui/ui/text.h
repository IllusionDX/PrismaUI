#pragma once

#include <string>
#include <utility>
#include "prismaui/text/font_rasterizer.h"
#include "prismaui/text/glyph_cache.h"
#include "prismaui/ui/element.h"

namespace pui {

/// First-class DPI-exact cached UI text element:
///   text("Brushes").size(13).bold().color(theme.text)
class TextElement : public Element {
public:
    explicit TextElement(std::string content) : content_(std::move(content)) {}
    TextElement(TextElement&&) noexcept = default;
    TextElement& operator=(TextElement&&) noexcept = default;

#define PUI_TEXT_METHOD(name, params, ...) \
    TextElement&  name params &  { __VA_ARGS__ return *this; } \
    TextElement&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_TEXT_METHOD(family, (std::string f), { font_.family = std::move(f); })
    PUI_TEXT_METHOD(size, (float px), { font_.size_px = px; })
    PUI_TEXT_METHOD(bold, (bool b = true), { font_.bold = b; })
    PUI_TEXT_METHOD(color, (Color c), { color_ = c; })

#undef PUI_TEXT_METHOD

    ElementPtr into_any() && {
        return std::make_unique<TextElement>(std::move(*this));
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<TextElement>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    std::string content_;
    FontKey font_{};
    Color color_ = rgb(0xEDEDEF);
    TextLayout cached_layout_{};
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
};

inline TextElement text(std::string content) {
    return TextElement(std::move(content));
}

} // namespace pui
