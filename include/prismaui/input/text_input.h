#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include "prismaui/core/types.h"

namespace prismaui {

class Window;
struct TextLayout;

// Half-open UTF-8 byte range `[start, end)` aligned to Unicode scalar boundaries.
struct TextRange {
    size_t start = 0;
    size_t end = 0;

    constexpr bool empty() const noexcept { return start == end; }
    constexpr size_t min() const noexcept { return start < end ? start : end; }
    constexpr size_t max() const noexcept { return start < end ? end : start; }
    constexpr size_t length() const noexcept { return max() - min(); }
    constexpr TextRange normalized() const noexcept { return {min(), max()}; }
    constexpr bool contains(size_t byte_index) const noexcept {
        return byte_index >= min() && byte_index < max();
    }

    constexpr bool operator==(const TextRange& o) const noexcept {
        return start == o.start && end == o.end;
    }
    constexpr bool operator!=(const TextRange& o) const noexcept { return !(*this == o); }
};

// Directional UTF-8 selection tracking both the normalized byte span and active caret edge.
struct TextSelection {
    TextRange range{};
    bool reversed = false; // True when the active caret (`head`) sits at `range.min()`

    static constexpr TextSelection collapsed(size_t byte_offset) noexcept {
        return {{byte_offset, byte_offset}, false};
    }

    static constexpr TextSelection from_anchor_head(size_t anchor_byte, size_t head_byte) noexcept {
        if (head_byte < anchor_byte) {
            return {{head_byte, anchor_byte}, true};
        }
        return {{anchor_byte, head_byte}, false};
    }

    constexpr size_t head() const noexcept { return reversed ? range.min() : range.max(); }
    constexpr size_t anchor() const noexcept { return reversed ? range.max() : range.min(); }

    constexpr bool operator==(const TextSelection& o) const noexcept {
        return range == o.range && reversed == o.reversed;
    }
    constexpr bool operator!=(const TextSelection& o) const noexcept { return !(*this == o); }
};

// UTF-8 scalar boundary and UTF-16 code-unit offset conversion helpers used by layout hit-testing
// and OS IME bridges (Win32 IMM32/TSF `WCHAR` indices and macOS Cocoa `NSRange`).
bool utf8_is_char_boundary(std::string_view utf8, size_t byte_offset) noexcept;
size_t utf8_snap_char_boundary(std::string_view utf8, size_t byte_offset) noexcept;
size_t utf8_prev_char_boundary(std::string_view utf8, size_t byte_offset) noexcept;
size_t utf8_next_char_boundary(std::string_view utf8, size_t byte_offset) noexcept;
size_t utf8_count_codepoints(std::string_view utf8) noexcept;
size_t utf8_advance_codepoints(std::string_view utf8, size_t start_byte, size_t codepoint_count) noexcept;
size_t utf8_to_utf16_offset(std::string_view utf8, size_t utf8_byte_offset) noexcept;
size_t utf16_to_utf8_offset(std::string_view utf8, size_t utf16_unit_offset) noexcept;
std::string utf8_encode_codepoint(uint32_t codepoint);

// Bidirectional text-editing, IME composition, reconversion, and character geometry protocol.
// Views or elements that accept editable text implement this interface and register it for their
// `FocusHandle` during `prepaint()` (or via `div().track_focus(handle).text_input_handler(&handler)`).
// All indices are UTF-8 byte offsets; platform backends convert UTF-16 ranges automatically.
class TextInputHandler {
public:
    virtual ~TextInputHandler() = default;

    // Returns false when the target is temporarily read-only or disabled.
    virtual bool accepts_text_input() const { return true; }

    // Total UTF-8 byte length of the backing document or field buffer.
    virtual size_t text_byte_length() const = 0;

    // Returns the UTF-8 substring inside `range` (clamped to valid UTF-8 boundaries).
    // When `out_adjusted_range` is non-null, populates the clamped byte range actually returned.
    virtual std::string text_for_range(TextRange range, TextRange* out_adjusted_range = nullptr) = 0;

    // Returns the active selection in UTF-8 bytes, or `std::nullopt` when input is disabled
    // unless `ignore_disabled_input` is true.
    virtual std::optional<TextSelection> selected_text_range(bool ignore_disabled_input = false) = 0;

    // Updates the selection in UTF-8 bytes (invoked by OS reconversion, dictation, or accessibility clients).
    virtual void set_selected_text_range(TextSelection selection, Window& window) {
        (void)selection;
        (void)window;
    }

    // Active uncommitted IME composition ("marked") UTF-8 byte range, or `std::nullopt` when none is active.
    virtual std::optional<TextRange> marked_text_range() const = 0;

    // Commits `new_text` into `replacement_range` (if `std::nullopt`, replaces `marked_text_range()` when
    // active, otherwise replaces `selected_text_range()`), clears any marked state, and places the caret
    // at the end of the committed text.
    virtual void replace_text_in_range(std::optional<TextRange> replacement_range,
                                       std::string_view new_text,
                                       Window& window) = 0;

    // Replaces `replacement_range` (or active marked/selected range when `std::nullopt`) with uncommitted
    // IME preedit text `new_text`, marks the inserted span as `marked_text_range()`, and sets the caret or
    // clause selection to `new_selected_subrange` (UTF-8 byte offsets relative to `new_text`).
    virtual void replace_and_mark_text_in_range(std::optional<TextRange> replacement_range,
                                                std::string_view new_text,
                                                std::optional<TextRange> new_selected_subrange,
                                                Window& window) = 0;

    // Clears the marked IME state while keeping the currently composed characters in the buffer.
    virtual void unmark_text(Window& window) = 0;

    // Window-space logical DIP bounding box for `range_utf8` (or caret rect when `range_utf8.empty()`).
    virtual std::optional<Rect> bounds_for_range(TextRange range_utf8) = 0;

    // Maps a window-space logical DIP coordinate to the nearest UTF-8 character byte index.
    virtual std::optional<size_t> character_index_for_point(Vec2 window_point) = 0;
};

// Mechanical, zero-chrome `TextInputHandler` implementation backed by a UTF-8 `std::string`
// and an owned `TextLayout` snapshot so between-frame OS IME queries never dangle.
class TextBufferInputHandler final : public TextInputHandler {
public:
    TextBufferInputHandler();
    explicit TextBufferInputHandler(std::string* external_buffer);
    ~TextBufferInputHandler() override;

    TextBufferInputHandler(TextBufferInputHandler&&) noexcept;
    TextBufferInputHandler& operator=(TextBufferInputHandler&&) noexcept;

    void set_external_buffer(std::string* external_buffer) noexcept;

    std::string& text() noexcept { return *target_; }
    const std::string& text() const noexcept { return *target_; }

    void set_text(std::string value);

    void set_read_only(bool read_only) noexcept { read_only_ = read_only; }
    bool is_read_only() const noexcept { return read_only_; }

    // Copies the latest shaped `TextLayout` snapshot and its window-space origin so between-frame
    // OS IME (`NSTextInputClient` / Win32 `IMR_QUERYCHARPOSITION`) queries remain lifetime-safe.
    void bind_layout(const TextLayout& layout, Vec2 window_origin_dip);
    void bind_layout(std::shared_ptr<const TextLayout> layout, Vec2 window_origin_dip) noexcept;
    void clear_layout() noexcept;

    TextSelection selection() const noexcept { return selection_; }
    void set_selection(TextSelection sel) noexcept {
        selection_ = sel;
        clamp_state();
    }

    // Editing primitives for keyboard navigation and deletion.
    bool delete_backward(Window& window);
    bool delete_forward(Window& window);
    void move_cursor(int delta_codepoints, bool extend_selection, Window& window);
    void move_to_start(bool extend_selection, Window& window);
    void move_to_end(bool extend_selection, Window& window);
    void select_all(Window& window);

    // `TextInputHandler` overrides
    bool accepts_text_input() const override { return !read_only_; }
    size_t text_byte_length() const override { return target_->size(); }
    std::string text_for_range(TextRange range, TextRange* out_adjusted_range = nullptr) override;
    std::optional<TextSelection> selected_text_range(bool ignore_disabled_input = false) override;
    void set_selected_text_range(TextSelection selection, Window& window) override;
    std::optional<TextRange> marked_text_range() const override { return marked_; }
    void replace_text_in_range(std::optional<TextRange> replacement_range,
                               std::string_view new_text,
                               Window& window) override;
    void replace_and_mark_text_in_range(std::optional<TextRange> replacement_range,
                                        std::string_view new_text,
                                        std::optional<TextRange> new_selected_subrange,
                                        Window& window) override;
    void unmark_text(Window& window) override;
    std::optional<Rect> bounds_for_range(TextRange range_utf8) override;
    std::optional<size_t> character_index_for_point(Vec2 window_point) override;

private:
    TextRange resolve_target_range(std::optional<TextRange> explicit_range) const noexcept;
    void clamp_state() noexcept;

    std::string owned_buffer_;
    std::string* target_ = nullptr;
    TextSelection selection_{};
    std::optional<TextRange> marked_{};
    std::shared_ptr<const TextLayout> layout_snapshot_;
    Vec2 origin_dip_{};
    bool read_only_ = false;
};

} // namespace prismaui
