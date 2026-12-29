#include "prismaui/input/text_input.h"

#include "prismaui/text/glyph_cache.h"
#include "prismaui/ui/app.h"

namespace prismaui {

namespace {

constexpr bool is_utf8_continuation(uint8_t b) noexcept {
    return (b & 0xC0u) == 0x80u;
}

uint32_t decode_utf8_at(std::string_view utf8, size_t pos, size_t& out_next) noexcept {
    if (pos >= utf8.size()) {
        out_next = utf8.size();
        return 0;
    }
    const auto b0 = static_cast<uint8_t>(utf8[pos]);
    if (b0 < 0x80u) {
        out_next = pos + 1;
        return b0;
    }
    if ((b0 & 0xE0u) == 0xC0u && pos + 1 < utf8.size() &&
        is_utf8_continuation(static_cast<uint8_t>(utf8[pos + 1]))) {
        out_next = pos + 2;
        return ((static_cast<uint32_t>(b0 & 0x1Fu) << 6) |
                static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 1]) & 0x3Fu));
    }
    if ((b0 & 0xF0u) == 0xE0u && pos + 2 < utf8.size() &&
        is_utf8_continuation(static_cast<uint8_t>(utf8[pos + 1])) &&
        is_utf8_continuation(static_cast<uint8_t>(utf8[pos + 2]))) {
        out_next = pos + 3;
        return ((static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                (static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 1]) & 0x3Fu) << 6) |
                static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 2]) & 0x3Fu));
    }
    if ((b0 & 0xF8u) == 0xF0u && pos + 3 < utf8.size() &&
        is_utf8_continuation(static_cast<uint8_t>(utf8[pos + 1])) &&
        is_utf8_continuation(static_cast<uint8_t>(utf8[pos + 2])) &&
        is_utf8_continuation(static_cast<uint8_t>(utf8[pos + 3]))) {
        out_next = pos + 4;
        return ((static_cast<uint32_t>(b0 & 0x07u) << 18) |
                (static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 1]) & 0x3Fu) << 12) |
                (static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 2]) & 0x3Fu) << 6) |
                static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 3]) & 0x3Fu));
    }
    out_next = pos + 1;
    return 0xFFFDu;
}

} // namespace

bool utf8_is_char_boundary(std::string_view utf8, size_t byte_offset) noexcept {
    if (byte_offset == 0 || byte_offset == utf8.size()) return true;
    if (byte_offset > utf8.size()) return false;
    return !is_utf8_continuation(static_cast<uint8_t>(utf8[byte_offset]));
}

size_t utf8_snap_char_boundary(std::string_view utf8, size_t byte_offset) noexcept {
    if (byte_offset >= utf8.size()) return utf8.size();
    while (byte_offset > 0 && is_utf8_continuation(static_cast<uint8_t>(utf8[byte_offset]))) {
        --byte_offset;
    }
    return byte_offset;
}

size_t utf8_prev_char_boundary(std::string_view utf8, size_t byte_offset) noexcept {
    if (utf8.empty() || byte_offset == 0) return 0;
    size_t pos = std::min(byte_offset, utf8.size()) - 1;
    while (pos > 0 && is_utf8_continuation(static_cast<uint8_t>(utf8[pos]))) {
        --pos;
    }
    return pos;
}

size_t utf8_next_char_boundary(std::string_view utf8, size_t byte_offset) noexcept {
    if (byte_offset >= utf8.size()) return utf8.size();
    size_t cur = utf8_snap_char_boundary(utf8, byte_offset);
    size_t next = cur;
    (void)decode_utf8_at(utf8, cur, next);
    return std::min(next, utf8.size());
}

size_t utf8_count_codepoints(std::string_view utf8) noexcept {
    size_t count = 0;
    size_t pos = 0;
    while (pos < utf8.size()) {
        size_t next = pos + 1;
        (void)decode_utf8_at(utf8, pos, next);
        pos = next;
        ++count;
    }
    return count;
}

size_t utf8_advance_codepoints(std::string_view utf8, size_t start_byte, size_t codepoint_count) noexcept {
    size_t pos = utf8_snap_char_boundary(utf8, start_byte);
    for (size_t i = 0; i < codepoint_count && pos < utf8.size(); ++i) {
        size_t next = pos + 1;
        (void)decode_utf8_at(utf8, pos, next);
        pos = next;
    }
    return std::min(pos, utf8.size());
}

size_t utf8_to_utf16_offset(std::string_view utf8, size_t utf8_byte_offset) noexcept {
    const size_t target = utf8_snap_char_boundary(utf8, utf8_byte_offset);
    size_t pos = 0;
    size_t u16 = 0;
    while (pos < target) {
        size_t next = pos + 1;
        uint32_t cp = decode_utf8_at(utf8, pos, next);
        u16 += (cp > 0xFFFFu) ? 2u : 1u;
        pos = next;
    }
    return u16;
}

size_t utf16_to_utf8_offset(std::string_view utf8, size_t utf16_unit_offset) noexcept {
    size_t pos = 0;
    size_t u16 = 0;
    while (pos < utf8.size() && u16 < utf16_unit_offset) {
        size_t next = pos + 1;
        uint32_t cp = decode_utf8_at(utf8, pos, next);
        const size_t width16 = (cp > 0xFFFFu) ? 2u : 1u;
        if (u16 + width16 > utf16_unit_offset) {
            break;
        }
        u16 += width16;
        pos = next;
    }
    return pos;
}

std::string utf8_encode_codepoint(uint32_t cp) {
    std::string out;
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((cp >> 6) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        if (cp >= 0xD800u && cp <= 0xDFFFu) cp = 0xFFFDu;
        out.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | ((cp >> 18) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    return out;
}

TextBufferInputHandler::TextBufferInputHandler() : target_(&owned_buffer_) {}

TextBufferInputHandler::TextBufferInputHandler(std::string* external_buffer)
    : target_(external_buffer ? external_buffer : &owned_buffer_) {}

TextBufferInputHandler::~TextBufferInputHandler() = default;

TextBufferInputHandler::TextBufferInputHandler(TextBufferInputHandler&& o) noexcept
    : owned_buffer_(std::move(o.owned_buffer_))
    , target_((o.target_ == &o.owned_buffer_ || o.target_ == nullptr) ? &owned_buffer_ : o.target_)
    , selection_(o.selection_)
    , marked_(o.marked_)
    , layout_snapshot_(std::move(o.layout_snapshot_))
    , origin_dip_(o.origin_dip_)
    , read_only_(o.read_only_) {}

TextBufferInputHandler& TextBufferInputHandler::operator=(TextBufferInputHandler&& o) noexcept {
    if (this != &o) {
        const bool uses_owned = (o.target_ == &o.owned_buffer_ || o.target_ == nullptr);
        owned_buffer_ = std::move(o.owned_buffer_);
        target_ = uses_owned ? &owned_buffer_ : o.target_;
        selection_ = o.selection_;
        marked_ = o.marked_;
        layout_snapshot_ = std::move(o.layout_snapshot_);
        origin_dip_ = o.origin_dip_;
        read_only_ = o.read_only_;
    }
    return *this;
}

void TextBufferInputHandler::set_external_buffer(std::string* external_buffer) noexcept {
    target_ = external_buffer ? external_buffer : &owned_buffer_;
    clamp_state();
}

void TextBufferInputHandler::set_text(std::string value) {
    *target_ = std::move(value);
    marked_.reset();
    selection_ = TextSelection::collapsed(target_->size());
}

void TextBufferInputHandler::bind_layout(const TextLayout& layout, Vec2 window_origin_dip) {
    layout_snapshot_ = std::make_shared<const TextLayout>(layout);
    origin_dip_ = window_origin_dip;
}

void TextBufferInputHandler::bind_layout(std::shared_ptr<const TextLayout> layout, Vec2 window_origin_dip) noexcept {
    layout_snapshot_ = std::move(layout);
    origin_dip_ = window_origin_dip;
}

void TextBufferInputHandler::clear_layout() noexcept {
    layout_snapshot_.reset();
}

void TextBufferInputHandler::clamp_state() noexcept {
    const std::string_view sv(*target_);
    const size_t s_min = selection_.range.min();
    const size_t s_max = selection_.range.max();
    selection_.range.start = utf8_snap_char_boundary(sv, s_min);
    selection_.range.end = utf8_snap_char_boundary(sv, s_max);
    if (marked_.has_value()) {
        const size_t m_min = marked_->min();
        const size_t m_max = marked_->max();
        marked_->start = utf8_snap_char_boundary(sv, m_min);
        marked_->end = utf8_snap_char_boundary(sv, m_max);
        if (marked_->empty()) {
            marked_.reset();
        }
    }
}

TextRange TextBufferInputHandler::resolve_target_range(std::optional<TextRange> explicit_range) const noexcept {
    const std::string_view sv(*target_);
    if (explicit_range.has_value()) {
        return {
            utf8_snap_char_boundary(sv, explicit_range->min()),
            utf8_snap_char_boundary(sv, explicit_range->max())
        };
    }
    if (marked_.has_value()) {
        return {
            utf8_snap_char_boundary(sv, marked_->min()),
            utf8_snap_char_boundary(sv, marked_->max())
        };
    }
    return {
        utf8_snap_char_boundary(sv, selection_.range.min()),
        utf8_snap_char_boundary(sv, selection_.range.max())
    };
}

std::string TextBufferInputHandler::text_for_range(TextRange range, TextRange* out_adjusted_range) {
    const std::string_view sv(*target_);
    TextRange clamped{
        utf8_snap_char_boundary(sv, range.min()),
        utf8_snap_char_boundary(sv, range.max())
    };
    if (out_adjusted_range) {
        *out_adjusted_range = clamped;
    }
    return std::string(sv.substr(clamped.start, clamped.length()));
}

std::optional<TextSelection> TextBufferInputHandler::selected_text_range(bool ignore_disabled_input) {
    if (read_only_ && !ignore_disabled_input) {
        return std::nullopt;
    }
    clamp_state();
    return selection_;
}

void TextBufferInputHandler::set_selected_text_range(TextSelection selection, Window& window) {
    selection_ = selection;
    clamp_state();
    window.request_redraw();
}

void TextBufferInputHandler::replace_text_in_range(std::optional<TextRange> replacement_range,
                                                   std::string_view new_text,
                                                   Window& window) {
    if (read_only_) return;
    const TextRange target = resolve_target_range(replacement_range);
    target_->replace(target.start, target.length(), new_text);
    const size_t new_caret = target.start + new_text.size();
    marked_.reset();
    selection_ = TextSelection::collapsed(new_caret);
    clamp_state();
    window.request_redraw();
}

void TextBufferInputHandler::replace_and_mark_text_in_range(std::optional<TextRange> replacement_range,
                                                            std::string_view new_text,
                                                            std::optional<TextRange> new_selected_subrange,
                                                            Window& window) {
    if (read_only_) return;
    const TextRange target = resolve_target_range(replacement_range);
    target_->replace(target.start, target.length(), new_text);

    if (new_text.empty()) {
        marked_.reset();
        selection_ = TextSelection::collapsed(target.start);
    } else {
        marked_ = TextRange{target.start, target.start + new_text.size()};
        if (new_selected_subrange.has_value()) {
            const size_t sub_min = utf8_snap_char_boundary(new_text, new_selected_subrange->min());
            const size_t sub_max = utf8_snap_char_boundary(new_text, new_selected_subrange->max());
            selection_ = TextSelection{{target.start + sub_min, target.start + sub_max}, false};
        } else {
            selection_ = TextSelection::collapsed(target.start + new_text.size());
        }
    }
    clamp_state();
    window.request_redraw();
}

void TextBufferInputHandler::unmark_text(Window& window) {
    if (marked_.has_value()) {
        const size_t end_pos = marked_->max();
        marked_.reset();
        selection_ = TextSelection::collapsed(std::min(end_pos, target_->size()));
        clamp_state();
        window.request_redraw();
    }
}

std::optional<Rect> TextBufferInputHandler::bounds_for_range(TextRange range_utf8) {
    if (!layout_snapshot_) return std::nullopt;
    Rect local = layout_snapshot_->bounds_for_range(range_utf8);
    local.x += origin_dip_.x;
    local.y += origin_dip_.y;
    return local;
}

std::optional<size_t> TextBufferInputHandler::character_index_for_point(Vec2 window_point) {
    if (!layout_snapshot_) return std::nullopt;
    Vec2 local{window_point.x - origin_dip_.x, window_point.y - origin_dip_.y};
    return layout_snapshot_->character_index_for_point(local);
}

bool TextBufferInputHandler::delete_backward(Window& window) {
    if (read_only_) return false;
    clamp_state();
    if (marked_.has_value()) {
        replace_text_in_range(marked_, "", window);
        return true;
    }
    if (!selection_.range.empty()) {
        replace_text_in_range(selection_.range, "", window);
        return true;
    }
    const size_t caret = selection_.head();
    if (caret == 0) return false;
    const size_t prev = utf8_prev_char_boundary(*target_, caret);
    replace_text_in_range(TextRange{prev, caret}, "", window);
    return true;
}

bool TextBufferInputHandler::delete_forward(Window& window) {
    if (read_only_) return false;
    clamp_state();
    if (marked_.has_value()) {
        replace_text_in_range(marked_, "", window);
        return true;
    }
    if (!selection_.range.empty()) {
        replace_text_in_range(selection_.range, "", window);
        return true;
    }
    const size_t caret = selection_.head();
    if (caret >= target_->size()) return false;
    const size_t next = utf8_next_char_boundary(*target_, caret);
    replace_text_in_range(TextRange{caret, next}, "", window);
    return true;
}

void TextBufferInputHandler::move_cursor(int delta_codepoints, bool extend_selection, Window& window) {
    clamp_state();
    marked_.reset();
    if (!extend_selection && !selection_.range.empty()) {
        const size_t collapse_to = (delta_codepoints < 0) ? selection_.range.min() : selection_.range.max();
        selection_ = TextSelection::collapsed(collapse_to);
        window.request_redraw();
        return;
    }
    size_t head = selection_.head();
    if (delta_codepoints < 0) {
        const int steps = -delta_codepoints;
        for (int i = 0; i < steps && head > 0; ++i) {
            head = utf8_prev_char_boundary(*target_, head);
        }
    } else if (delta_codepoints > 0) {
        for (int i = 0; i < delta_codepoints && head < target_->size(); ++i) {
            head = utf8_next_char_boundary(*target_, head);
        }
    }
    if (extend_selection) {
        selection_ = TextSelection::from_anchor_head(selection_.anchor(), head);
    } else {
        selection_ = TextSelection::collapsed(head);
    }
    window.request_redraw();
}

void TextBufferInputHandler::move_to_start(bool extend_selection, Window& window) {
    clamp_state();
    marked_.reset();
    selection_ = extend_selection
        ? TextSelection::from_anchor_head(selection_.anchor(), 0)
        : TextSelection::collapsed(0);
    window.request_redraw();
}

void TextBufferInputHandler::move_to_end(bool extend_selection, Window& window) {
    clamp_state();
    marked_.reset();
    const size_t end = target_->size();
    selection_ = extend_selection
        ? TextSelection::from_anchor_head(selection_.anchor(), end)
        : TextSelection::collapsed(end);
    window.request_redraw();
}

void TextBufferInputHandler::select_all(Window& window) {
    marked_.reset();
    selection_ = TextSelection{{0, target_->size()}, false};
    window.request_redraw();
}

} // namespace prismaui
