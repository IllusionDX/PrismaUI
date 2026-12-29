#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "prismaui/core/state.h"
#include "prismaui/input/events.h"
#include "prismaui/input/text_input.h"
#include "prismaui/text/font_rasterizer.h"
#include "prismaui/text/glyph_cache.h"
#include "prismaui/ui/element.h"

namespace prismaui {

// Multi-span DPI-exact shaped text primitive supporting per-run font families, sizes, weights,
// italics, foreground/background highlight colors, underlines, strikethroughs, selection quads,
// IME preedit underlines, and pixel-snapped carets.
class StyledText : public Element {
public:
    StyledText() = default;
    explicit StyledText(std::string content, std::vector<TextHighlight> highlights = {})
        : content_(std::move(content)), highlights_(std::move(highlights)) {}

    StyledText(StyledText&&) noexcept = default;
    StyledText& operator=(StyledText&&) noexcept = default;

#define PUI_STYLED_TEXT_METHOD(name, params, ...) \
    StyledText&  name params &  { __VA_ARGS__ return *this; } \
    StyledText&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_STYLED_TEXT_METHOD(family, (std::string f), { base_font_.family = std::move(f); })
    PUI_STYLED_TEXT_METHOD(size, (float px_val), { base_font_.size_px = px_val; })
    PUI_STYLED_TEXT_METHOD(bold, (bool b = true), { base_font_.bold = b; base_font_.weight = b ? 700u : 400u; })
    PUI_STYLED_TEXT_METHOD(weight, (uint16_t w), { base_font_.weight = w; base_font_.bold = (w >= 600u); })
    PUI_STYLED_TEXT_METHOD(italic, (bool it = true), { base_font_.italic = it; })
    PUI_STYLED_TEXT_METHOD(letter_spacing, (float dip), { base_font_.letter_spacing = dip; })
    PUI_STYLED_TEXT_METHOD(tabular_nums, (bool enabled = true), { base_font_.tabular_nums = enabled; })
    PUI_STYLED_TEXT_METHOD(underline, (bool enabled = true), { base_font_.underline = enabled; })
    PUI_STYLED_TEXT_METHOD(strikethrough, (bool enabled = true), { base_font_.strikethrough = enabled; })
    PUI_STYLED_TEXT_METHOD(wrap, (float max_width_dip), { max_width_ = max_width_dip; elide_ = false; })
    PUI_STYLED_TEXT_METHOD(elide, (float max_width_dip), { max_width_ = max_width_dip; elide_ = true; })
    PUI_STYLED_TEXT_METHOD(color, (Color c), { base_color_ = c; })

    PUI_STYLED_TEXT_METHOD(span, (std::string_view segment, TextSpanStyle style = {}), {
        const size_t start = content_.size();
        content_.append(segment.data(), segment.size());
        const size_t end = content_.size();
        if (end > start) {
            highlights_.push_back({{start, end}, std::move(style)});
        }
    })

    PUI_STYLED_TEXT_METHOD(highlight, (size_t byte_start, size_t byte_end, TextSpanStyle style), {
        if (byte_end != byte_start) {
            highlights_.push_back({TextRange{byte_start, byte_end}.normalized(), std::move(style)});
        }
    })

    PUI_STYLED_TEXT_METHOD(highlight, (TextRange range, TextSpanStyle style), {
        if (!range.empty()) {
            highlights_.push_back({range.normalized(), std::move(style)});
        }
    })

    PUI_STYLED_TEXT_METHOD(highlights, (std::vector<TextHighlight> list), {
        highlights_ = std::move(list);
    })

    PUI_STYLED_TEXT_METHOD(selection, (TextRange range, Color bg = rgba(0x3B82F659)), {
        selection_range_ = range.normalized();
        selection_color_ = bg;
    })

    PUI_STYLED_TEXT_METHOD(marked_range, (TextRange range, Color underline_col = rgb(0xF59E0B)), {
        marked_range_ = range.normalized();
        marked_color_ = underline_col;
    })

    PUI_STYLED_TEXT_METHOD(caret, (size_t byte_offset, Color col = rgb(0xFFFFFF), float thickness_dip = 1.5f), {
        caret_byte_ = byte_offset;
        caret_color_ = col;
        caret_thickness_ = thickness_dip;
    })

    PUI_STYLED_TEXT_METHOD(bind_buffer, (TextBufferInputHandler* handler, bool show_caret = true,
                                         Color selection_bg = rgba(0x3B82F659),
                                         Color caret_col = rgb(0xFFFFFF),
                                         Color marked_col = rgb(0xF59E0B)), {
        bound_buffer_ = handler;
        show_bound_caret_ = show_caret;
        selection_color_ = selection_bg;
        caret_color_ = caret_col;
        marked_color_ = marked_col;
        if (handler && content_.empty()) {
            content_ = handler->text();
        }
    })

#undef PUI_STYLED_TEXT_METHOD

    const std::string& content() const noexcept { return content_; }
    const FontKey& base_font() const noexcept { return base_font_; }
    Color base_color() const noexcept { return base_color_; }
    const std::vector<TextHighlight>& highlight_spans() const noexcept { return highlights_; }
    const TextLayout& last_layout() const noexcept {
        return cached_layout_ ? *cached_layout_ : empty_text_layout();
    }

    ElementPtr into_any() && {
        return make_element<StyledText>(std::move(*this));
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<StyledText>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    friend class InteractiveText;

    std::string content_;
    FontKey base_font_{};
    Color base_color_ = rgb(0xEDEDEF);
    float max_width_ = 0.0f;
    bool elide_ = false;
    std::vector<TextHighlight> highlights_;

    std::optional<TextRange> selection_range_{};
    Color selection_color_ = rgba(0x3B82F659);
    std::optional<TextRange> marked_range_{};
    Color marked_color_ = rgb(0xF59E0B);
    std::optional<size_t> caret_byte_{};
    Color caret_color_ = rgb(0xFFFFFF);
    float caret_thickness_ = 1.5f;

    TextBufferInputHandler* bound_buffer_ = nullptr;
    bool show_bound_caret_ = false;

    std::shared_ptr<const TextLayout> cached_layout_{};
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
};

using StyledTextElement = StyledText;

inline StyledText styled_text() {
    return StyledText();
}

inline StyledText styled_text(std::string content, std::vector<TextHighlight> highlights = {}) {
    return StyledText(std::move(content), std::move(highlights));
}

using InteractiveRangeClickHandler = std::function<void(size_t range_index, TextRange range,
                                                        const ClickEvent&, Window&)>;
using InteractiveLinkClickHandler = std::function<void(const ClickEvent&, Window&)>;
using InteractiveCharHoverHandler = std::function<void(std::optional<size_t> byte_index, const MouseMoveEvent&)>;
using InteractiveTextMouseDownHandler = std::function<void(size_t byte_index, MouseDownEvent&, Window&)>;
using InteractiveTextMouseMoveHandler = std::function<void(size_t byte_index, MouseMoveEvent&, Window&)>;
using InteractiveTextMouseUpHandler = std::function<void(size_t byte_index, MouseUpEvent&, Window&)>;

// Interactive wrapper around `StyledText` providing character-level pointer hit-testing,
// clickable link ranges with automatic hand-cursor switching, hover character tracking,
// and direct `TextInputHandler` / `TextBufferInputHandler` binding.
class InteractiveText : public Element {
public:
    InteractiveText() = default;
    explicit InteractiveText(StyledText styled) : styled_(std::move(styled)) {}
    explicit InteractiveText(std::string content, std::vector<TextHighlight> highlights = {})
        : styled_(std::move(content), std::move(highlights)) {}

    InteractiveText(InteractiveText&&) noexcept = default;
    InteractiveText& operator=(InteractiveText&&) noexcept = default;

#define PUI_ITEXT_METHOD(name, params, ...) \
    InteractiveText&  name params &  { __VA_ARGS__ return *this; } \
    InteractiveText&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_ITEXT_METHOD(id, (uint64_t stable_id), { id_ = stable_id; })
    PUI_ITEXT_METHOD(id, (std::string_view stable_name), { id_ = element_id(stable_name); })
    PUI_ITEXT_METHOD(track_focus, (FocusHandle handle), {
        if (handle.valid()) {
            id_ = handle.id;
            focusable_ = true;
            tab_index_ = handle.index;
            tab_stop_ = handle.stop && (handle.index >= 0);
        }
    })
    PUI_ITEXT_METHOD(track_focus, (FocusHandle handle, bool explicit_tab_stop), {
        if (handle.valid()) {
            id_ = handle.id;
            focusable_ = true;
            tab_index_ = handle.index;
            tab_stop_ = explicit_tab_stop && (handle.index >= 0);
        }
    })
    PUI_ITEXT_METHOD(tab_index, (int32_t idx), {
        tab_index_ = idx;
        focusable_ = true;
        tab_stop_ = (idx >= 0);
    })
    PUI_ITEXT_METHOD(cursor, (CursorKind c), { base_cursor_ = c; })
    PUI_ITEXT_METHOD(text_input_handler, (TextInputHandler* handler), { input_handler_ = handler; })

    // Typography & spans forwarded to underlying `StyledText`
    PUI_ITEXT_METHOD(family, (std::string f), { styled_.family(std::move(f)); })
    PUI_ITEXT_METHOD(size, (float px_val), { styled_.size(px_val); })
    PUI_ITEXT_METHOD(bold, (bool b = true), { styled_.bold(b); })
    PUI_ITEXT_METHOD(weight, (uint16_t w), { styled_.weight(w); })
    PUI_ITEXT_METHOD(italic, (bool it = true), { styled_.italic(it); })
    PUI_ITEXT_METHOD(letter_spacing, (float dip), { styled_.letter_spacing(dip); })
    PUI_ITEXT_METHOD(tabular_nums, (bool enabled = true), { styled_.tabular_nums(enabled); })
    PUI_ITEXT_METHOD(underline, (bool enabled = true), { styled_.underline(enabled); })
    PUI_ITEXT_METHOD(strikethrough, (bool enabled = true), { styled_.strikethrough(enabled); })
    PUI_ITEXT_METHOD(wrap, (float max_width_dip), { styled_.wrap(max_width_dip); })
    PUI_ITEXT_METHOD(elide, (float max_width_dip), { styled_.elide(max_width_dip); })
    PUI_ITEXT_METHOD(color, (Color c), { styled_.color(c); })
    PUI_ITEXT_METHOD(span, (std::string_view segment, TextSpanStyle style = {}), {
        styled_.span(segment, std::move(style));
    })
    PUI_ITEXT_METHOD(highlight, (size_t byte_start, size_t byte_end, TextSpanStyle style), {
        styled_.highlight(byte_start, byte_end, std::move(style));
    })
    PUI_ITEXT_METHOD(highlight, (TextRange range, TextSpanStyle style), {
        styled_.highlight(range, std::move(style));
    })
    PUI_ITEXT_METHOD(highlights, (std::vector<TextHighlight> list), {
        styled_.highlights(std::move(list));
    })
    PUI_ITEXT_METHOD(selection, (TextRange range, Color bg = rgba(0x3B82F659)), {
        styled_.selection(range, bg);
    })
    PUI_ITEXT_METHOD(marked_range, (TextRange range, Color col = rgb(0xF59E0B)), {
        styled_.marked_range(range, col);
    })
    PUI_ITEXT_METHOD(caret, (size_t byte_offset, Color col = rgb(0xFFFFFF), float thickness_dip = 1.5f), {
        styled_.caret(byte_offset, col, thickness_dip);
    })

    PUI_ITEXT_METHOD(on_click_ranges, (std::vector<TextRange> ranges, InteractiveRangeClickHandler cb), {
        click_ranges_ = std::move(ranges);
        on_range_click_ = std::move(cb);
    })

    PUI_ITEXT_METHOD(link, (TextRange range, TextSpanStyle style, InteractiveLinkClickHandler cb), {
        const TextRange norm = range.normalized();
        if (!norm.empty()) {
            styled_.highlight(norm, std::move(style));
            links_.push_back({norm, std::move(cb)});
        }
    })

    PUI_ITEXT_METHOD(span_link, (std::string_view segment, TextSpanStyle style, InteractiveLinkClickHandler cb), {
        const size_t start = styled_.content_.size();
        styled_.span(segment, std::move(style));
        const size_t end = styled_.content_.size();
        if (end > start) {
            links_.push_back({{start, end}, std::move(cb)});
        }
    })

    PUI_ITEXT_METHOD(on_character_hover, (InteractiveCharHoverHandler cb), {
        on_char_hover_ = std::move(cb);
    })

    PUI_ITEXT_METHOD(on_text_mouse_down, (InteractiveTextMouseDownHandler cb), {
        on_text_down_ = std::move(cb);
    })

    PUI_ITEXT_METHOD(on_text_mouse_move, (InteractiveTextMouseMoveHandler cb), {
        on_text_move_ = std::move(cb);
    })

    PUI_ITEXT_METHOD(on_text_mouse_up, (InteractiveTextMouseUpHandler cb), {
        on_text_up_ = std::move(cb);
    })

    // Wires `FocusHandle`, `TextBufferInputHandler`, pointer click/drag selection, and basic
    // navigation keys (`Left`, `Right`, `Home`, `End`, `Backspace`, `Delete`, `Ctrl/Cmd+A`).
    PUI_ITEXT_METHOD(bind_editor_buffer, (FocusHandle handle, TextBufferInputHandler* handler,
                                          bool enable_pointer_and_keys = true), {
        if (handle.valid()) {
            id_ = handle.id;
            focusable_ = true;
            tab_index_ = handle.index;
            tab_stop_ = handle.stop && (handle.index >= 0);
        }
        input_handler_ = handler;
        editor_buffer_ = handler;
        enable_editor_interactions_ = enable_pointer_and_keys;
        if (base_cursor_ == CursorKind::Default) {
            base_cursor_ = CursorKind::IBeam;
        }
        styled_.bind_buffer(handler, /*show_caret=*/false);
    })

#undef PUI_ITEXT_METHOD

    const StyledText& styled() const noexcept { return styled_; }
    const TextLayout& last_layout() const noexcept { return styled_.last_layout(); }

    ElementPtr into_any() && {
        return make_element<InteractiveText>(std::move(*this));
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<InteractiveText>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    struct LinkEntry {
        TextRange range{};
        InteractiveLinkClickHandler on_click;
    };

    uint64_t id_ = 0;
    int32_t tab_index_ = 0;
    bool tab_stop_ = false;
    bool focusable_ = false;
    CursorKind base_cursor_ = CursorKind::Default;
    StyledText styled_{};

    TextInputHandler* input_handler_ = nullptr;
    TextBufferInputHandler* editor_buffer_ = nullptr;
    bool enable_editor_interactions_ = false;

    std::vector<TextRange> click_ranges_;
    InteractiveRangeClickHandler on_range_click_;
    std::vector<LinkEntry> links_;
    InteractiveCharHoverHandler on_char_hover_;
    InteractiveTextMouseDownHandler on_text_down_;
    InteractiveTextMouseMoveHandler on_text_move_;
    InteractiveTextMouseUpHandler on_text_up_;
};

using InteractiveTextElement = InteractiveText;

inline InteractiveText interactive_text() {
    return InteractiveText();
}

inline InteractiveText interactive_text(StyledText styled) {
    return InteractiveText(std::move(styled));
}

inline InteractiveText interactive_text(std::string content, std::vector<TextHighlight> highlights = {}) {
    return InteractiveText(std::move(content), std::move(highlights));
}

} // namespace prismaui
