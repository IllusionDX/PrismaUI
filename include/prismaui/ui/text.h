#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include "prismaui/text/font_rasterizer.h"
#include "prismaui/text/glyph_cache.h"
#include "prismaui/ui/element.h"

namespace prismaui {

/// First-class DPI-exact shaped UI text element:
///   text("Master -3.2 dB").size(13).weight(600).tabular_nums().color(theme.text)
class TextElement : public Element {
public:
    explicit TextElement(std::string content) : content_(std::move(content)) {}
    TextElement(TextElement&&) noexcept = default;
    TextElement& operator=(TextElement&&) noexcept = default;

#define PUI_TEXT_METHOD(name, params, ...) \
    TextElement&  name params &  { __VA_ARGS__ return *this; } \
    TextElement&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_TEXT_METHOD(family, (std::string f), { font_.family = std::move(f); })
    PUI_TEXT_METHOD(size, (float px_val), { font_.size_px = px_val; })
    PUI_TEXT_METHOD(bold, (bool b = true), { font_.bold = b; font_.weight = b ? 700u : 400u; })
    PUI_TEXT_METHOD(weight, (uint16_t w), { font_.weight = w; font_.bold = (w >= 600u); })
    PUI_TEXT_METHOD(italic, (bool it = true), { font_.italic = it; })
    PUI_TEXT_METHOD(letter_spacing, (float dip), { font_.letter_spacing = dip; })
    PUI_TEXT_METHOD(tabular_nums, (bool enabled = true), { font_.tabular_nums = enabled; })
    PUI_TEXT_METHOD(underline, (bool enabled = true), { font_.underline = enabled; })
    PUI_TEXT_METHOD(strikethrough, (bool enabled = true), { font_.strikethrough = enabled; })
    PUI_TEXT_METHOD(wrap, (float max_width_dip), { max_width_ = max_width_dip; elide_ = false; })
    PUI_TEXT_METHOD(elide, (float max_width_dip), { max_width_ = max_width_dip; elide_ = true; })
    PUI_TEXT_METHOD(color, (Color c), { color_ = c; })

#undef PUI_TEXT_METHOD

    const FontKey& font_key() const noexcept { return font_; }
    const TextLayout& last_layout() const noexcept { return cached_layout_; }

    ElementPtr into_any() && {
        return ElementPtr(new TextElement(std::move(*this)), ElementDeleter{false});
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
    float max_width_ = 0.0f;
    bool elide_ = false;
    TextLayout cached_layout_{};
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
};

inline TextElement text(std::string content) {
    return TextElement(std::move(content));
}

} // namespace prismaui
