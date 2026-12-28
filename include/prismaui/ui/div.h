#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/core/arena.h"
#include "prismaui/core/state.h"
#include "prismaui/input/dnd.h"
#include "prismaui/ui/element.h"
#include "prismaui/ui/text.h"

namespace prismaui {

struct StyleRef {
    bool has_bg = false;
    Color bg_color{};
    bool has_border = false;
    Color border_col{};
    bool has_opacity = false;
    float opacity_val = 1.0f;

    bool any() const { return has_bg || has_border || has_opacity; }

    StyleRef& bg(Color c) { bg_color = c; has_bg = true; return *this; }
    StyleRef& border_color(Color c) { border_col = c; has_border = true; return *this; }
    StyleRef& opacity(float a) { opacity_val = a; has_opacity = true; return *this; }
};

// Structured property aggregate supporting C++20 designated initializers (`div({ .width = Length::px(240), .gap = 8.0f })`).
struct DivProps {
    uint64_t id = 0;
    DisplayMode display = DisplayMode::Flex;
    FlexDirection direction = FlexDirection::Column;
    FlexWrap wrap = FlexWrap::NoWrap;
    AlignItems align_items = AlignItems::Stretch;
    JustifyContent justify = JustifyContent::Start;
    Length width = Length::auto_size();
    Length height = Length::auto_size();
    float flex_grow = 0.0f;
    float flex_shrink = 1.0f;
    float gap = 0.0f;
    Edges padding{};
    Edges margin{};
    Color bg = Color::transparent();
    Color border_color = Color::transparent();
    float border_width = 0.0f;
    Corners radius{};
    float opacity = 1.0f;
    bool clip = false;
};

constexpr float px(float v) { return v; }

class Div : public Element {
public:
    Div() = default;

    explicit Div(const DivProps& props) {
        id_ = props.id;
        style_.display = props.display;
        style_.direction = props.direction;
        style_.flex_wrap = props.wrap;
        style_.align_items = props.align_items;
        style_.justify_content = props.justify;
        style_.width = props.width;
        style_.height = props.height;
        style_.flex_grow = props.flex_grow;
        style_.flex_shrink = props.flex_shrink;
        style_.gap = props.gap;
        style_.padding = props.padding;
        style_.margin = props.margin;
        bg_ = props.bg;
        bg_end_ = props.bg;
        border_color_ = props.border_color;
        border_width_ = props.border_width;
        corners_ = props.radius;
        effective_corners_ = props.radius;
        opacity_ = props.opacity;
        clip_children_ = props.clip;
    }
    Div(Div&&) noexcept = default;
    Div& operator=(Div&&) noexcept = default;

#define PUI_DIV_METHOD(name, params, ...) \
    Div&  name params &  { __VA_ARGS__ return *this; } \
    Div&& name params && { __VA_ARGS__ return std::move(*this); }

    // ---- Identification, Named Hover Groups, FocusHandle, Accessibility, Window Controls & Hitbox Behavior ----
    PUI_DIV_METHOD(id, (uint64_t stable_id), { id_ = stable_id; })
    PUI_DIV_METHOD(id, (std::string_view stable_name), { id_ = element_id(stable_name); })
    PUI_DIV_METHOD(group, (std::string_view group_name = "default"), {
        group_name_id_ = element_id(group_name);
    })
    PUI_DIV_METHOD(track_focus, (FocusHandle handle), {
        if (handle.valid()) {
            id_ = handle.id;
            focusable_ = true;
            tab_index_ = handle.index;
            tab_stop_ = handle.stop && (handle.index >= 0);
        }
    })
    PUI_DIV_METHOD(track_focus, (FocusHandle handle, bool explicit_tab_stop), {
        if (handle.valid()) {
            id_ = handle.id;
            focusable_ = true;
            tab_index_ = handle.index;
            tab_stop_ = explicit_tab_stop && (handle.index >= 0);
        }
    })
    PUI_DIV_METHOD(role, (Role r), { role_ = r; })
    PUI_DIV_METHOD(window_control, (WindowControlArea area), { window_control_ = area; })
    PUI_DIV_METHOD(aria_label, (std::string label), { aria_label_ = std::move(label); })
    PUI_DIV_METHOD(key_context, (KeyContext ctx), { key_context_ = std::move(ctx); })
    PUI_DIV_METHOD(tab_stop, (bool focusable = true), {
        tab_stop_ = focusable && (tab_index_ >= 0);
        if (focusable) focusable_ = true;
    })
    PUI_DIV_METHOD(tab_index, (int32_t idx), {
        tab_index_ = idx;
        focusable_ = true;
        tab_stop_ = (idx >= 0);
    })
    PUI_DIV_METHOD(block_mouse, (bool block = true), {
        explicit_behavior_ = true;
        hitbox_behavior_ = block ? HitboxBehavior::BlockMouse : HitboxBehavior::Normal;
    })
    PUI_DIV_METHOD(passthrough, (bool pass = true), {
        explicit_behavior_ = true;
        hitbox_behavior_ = pass ? HitboxBehavior::Passthrough : HitboxBehavior::Normal;
    })

    PUI_DIV_METHOD(cursor, (CursorKind c), { cursor_ = c; })
    PUI_DIV_METHOD(cursor_pointer, (), { cursor_ = CursorKind::Hand; })
    PUI_DIV_METHOD(cursor_ew_resize, (), { cursor_ = CursorKind::ResizeEW; })
    PUI_DIV_METHOD(cursor_ns_resize, (), { cursor_ = CursorKind::ResizeNS; })
    PUI_DIV_METHOD(cursor_crosshair, (), { cursor_ = CursorKind::Crosshair; })

    // Capture-phase handlers (outermost -> target)
    PUI_DIV_METHOD(on_mouse_down_capture, (MouseDownHandler h), { on_mouse_down_capture_ = std::move(h); })
    PUI_DIV_METHOD(on_mouse_wheel_capture, (MouseWheelHandler h), { on_mouse_wheel_capture_ = std::move(h); })
    PUI_DIV_METHOD(on_key_capture, (KeyHandler h), { on_key_capture_ = std::move(h); })

    // Bubble-phase & direct handlers (target -> outermost)
    PUI_DIV_METHOD(on_mouse_down, (MouseDownHandler h), { on_mouse_down_ = std::move(h); })
    PUI_DIV_METHOD(on_mouse_move, (MouseMoveHandler h), { on_mouse_move_ = std::move(h); })
    PUI_DIV_METHOD(on_mouse_up, (MouseUpHandler h), { on_mouse_up_ = std::move(h); })
    PUI_DIV_METHOD(on_mouse_wheel, (MouseWheelHandler h), { on_mouse_wheel_ = std::move(h); })
    PUI_DIV_METHOD(on_pointer, (PointerHandler h), { on_pointer_ = std::move(h); })
    PUI_DIV_METHOD(on_click, (ClickHandler h), { on_click_ = std::move(h); })
    PUI_DIV_METHOD(on_key, (KeyHandler h), { on_key_ = std::move(h); })
    PUI_DIV_METHOD(on_text_input, (TextInputCallback h), { on_text_input_ = std::move(h); })
    PUI_DIV_METHOD(on_ime_composition, (ImeCompositionHandler h), { on_ime_composition_ = std::move(h); })
    PUI_DIV_METHOD(text_input_handler, (TextInputHandler* h), { text_input_handler_ = h; })
    PUI_DIV_METHOD(on_focus, (FocusHandler h), { on_focus_ = std::move(h); })
    PUI_DIV_METHOD(on_blur, (FocusHandler h), { on_blur_ = std::move(h); })
    PUI_DIV_METHOD(on_dismiss, (std::function<void()> h), { on_dismiss_ = std::move(h); })
    PUI_DIV_METHOD(on_mouse_enter, (std::function<void()> h), { on_mouse_enter_ = std::move(h); })
    PUI_DIV_METHOD(on_mouse_leave, (std::function<void()> h), { on_mouse_leave_ = std::move(h); })
    PUI_DIV_METHOD(on_layout, (std::function<void(Rect bounds, float content_height)> h), { on_layout_ = std::move(h); })
    PUI_DIV_METHOD(on_layout_2d, (std::function<void(Rect bounds, Size content_size)> h), { on_layout_2d_ = std::move(h); })

    // Typed internal Drag & Drop
    PUI_DIV_METHOD(on_drag, (DragStartHandler h), { on_drag_ = std::move(h); })
    PUI_DIV_METHOD(on_drag_over, (DragOverHandler h), { on_drag_over_ = std::move(h); })
    PUI_DIV_METHOD(on_drop, (DropHandler h), { on_drop_ = std::move(h); })
    PUI_DIV_METHOD(drag_over_bg, (Color c), { drag_over_style_.bg(c); })
    PUI_DIV_METHOD(drag_over_border, (Color c), { drag_over_style_.border_color(c); })

    // ---- Positioning ----
    PUI_DIV_METHOD(absolute, (), { style_.absolute = true; })
    PUI_DIV_METHOD(left, (float px_val), { style_.abs_left = px_val; style_.has_abs_left = true; })
    PUI_DIV_METHOD(top, (float px_val), { style_.abs_top = px_val; style_.has_abs_top = true; })
    PUI_DIV_METHOD(right, (float px_val), { style_.abs_right = px_val; })
    PUI_DIV_METHOD(bottom, (float px_val), { style_.abs_bottom = px_val; })
    PUI_DIV_METHOD(inset_0, (), {
        style_.absolute = true;
        style_.abs_left = 0.0f;
        style_.abs_top = 0.0f;
        style_.has_abs_left = true;
        style_.has_abs_top = true;
        style_.abs_right = 0.0f;
        style_.abs_bottom = 0.0f;
        style_.width = Length::percent(100.0f);
        style_.height = Length::percent(100.0f);
    })
    PUI_DIV_METHOD(clamp_to_parent, (bool enabled = true), { style_.clamp_to_parent = enabled; })

    // ---- Flexbox layout ----
    PUI_DIV_METHOD(flex, (), { style_.display = DisplayMode::Flex; })
    PUI_DIV_METHOD(flex_row, (), { style_.display = DisplayMode::Flex; style_.direction = FlexDirection::Row; })
    PUI_DIV_METHOD(flex_col, (), { style_.display = DisplayMode::Flex; style_.direction = FlexDirection::Column; })
    PUI_DIV_METHOD(flex_wrap, (), { style_.flex_wrap = FlexWrap::Wrap; })
    PUI_DIV_METHOD(flex_nowrap, (), { style_.flex_wrap = FlexWrap::NoWrap; })
    PUI_DIV_METHOD(flex_1, (), { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; })
    PUI_DIV_METHOD(flex_auto, (), {
        style_.flex_grow = 1.0f;
        style_.flex_shrink = 1.0f;
        style_.flex_basis = Length::content();
    })
    PUI_DIV_METHOD(flex_grow, (float v = 1.0f), { style_.flex_grow = v; })
    PUI_DIV_METHOD(flex_shrink, (float v = 1.0f), { style_.flex_shrink = v; })
    PUI_DIV_METHOD(flex_none, (), { style_.flex_grow = 0.0f; style_.flex_shrink = 0.0f; })
    PUI_DIV_METHOD(basis, (float px_val), { style_.flex_basis = Length::px(px_val); })
    PUI_DIV_METHOD(basis, (Length len), { style_.flex_basis = len; })
    PUI_DIV_METHOD(basis_pct, (float pct), { style_.flex_basis = Length::percent(pct); })
    PUI_DIV_METHOD(basis_rem, (float rem_val), { style_.flex_basis = Length::rem(rem_val); })
    PUI_DIV_METHOD(basis_auto, (), { style_.flex_basis = Length::auto_size(); })
    PUI_DIV_METHOD(basis_content, (), { style_.flex_basis = Length::content(); })

    // ---- 2D CSS Grid layout ----
    PUI_DIV_METHOD(grid, (), { style_.display = DisplayMode::Grid; })
    PUI_DIV_METHOD(grid_cols, (uint32_t equal_fr_count), {
        style_.display = DisplayMode::Grid;
        style_.grid_template_columns.assign(static_cast<size_t>(equal_fr_count), GridTrackSize::fr(1.0f));
    })
    PUI_DIV_METHOD(grid_cols, (std::initializer_list<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        style_.grid_template_columns.assign(tracks.begin(), tracks.end());
    })
    PUI_DIV_METHOD(grid_cols, (std::vector<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        style_.grid_template_columns = std::move(tracks);
    })
    PUI_DIV_METHOD(grid_rows, (uint32_t equal_fr_count), {
        style_.display = DisplayMode::Grid;
        style_.grid_template_rows.assign(static_cast<size_t>(equal_fr_count), GridTrackSize::fr(1.0f));
    })
    PUI_DIV_METHOD(grid_rows, (std::initializer_list<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        style_.grid_template_rows.assign(tracks.begin(), tracks.end());
    })
    PUI_DIV_METHOD(grid_rows, (std::vector<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        style_.grid_template_rows = std::move(tracks);
    })
    PUI_DIV_METHOD(grid_auto_cols, (GridTrackSize track), { style_.grid_auto_columns = track; })
    PUI_DIV_METHOD(grid_auto_rows, (GridTrackSize track), { style_.grid_auto_rows = track; })
    PUI_DIV_METHOD(grid_flow, (GridAutoFlow flow), { style_.grid_auto_flow = flow; })
    PUI_DIV_METHOD(grid_flow_row, (), { style_.grid_auto_flow = GridAutoFlow::Row; })
    PUI_DIV_METHOD(grid_flow_col, (), { style_.grid_auto_flow = GridAutoFlow::Column; })
    PUI_DIV_METHOD(grid_flow_row_dense, (), { style_.grid_auto_flow = GridAutoFlow::RowDense; })
    PUI_DIV_METHOD(grid_flow_col_dense, (), { style_.grid_auto_flow = GridAutoFlow::ColumnDense; })
    PUI_DIV_METHOD(grid_col, (int32_t start_index, uint32_t span = 1), {
        style_.grid_column = GridPlacement::at(start_index, span);
    })
    PUI_DIV_METHOD(grid_row, (int32_t start_index, uint32_t span = 1), {
        style_.grid_row = GridPlacement::at(start_index, span);
    })
    PUI_DIV_METHOD(col_span, (uint32_t span), { style_.grid_column.span = std::max(1u, span); })
    PUI_DIV_METHOD(row_span, (uint32_t span), { style_.grid_row.span = std::max(1u, span); })
    PUI_DIV_METHOD(grid_area, (int32_t row_start, int32_t col_start, uint32_t row_span = 1, uint32_t col_span = 1), {
        style_.grid_row = GridPlacement::at(row_start, row_span);
        style_.grid_column = GridPlacement::at(col_start, col_span);
    })

    PUI_DIV_METHOD(items_stretch, (), { style_.align_items = AlignItems::Stretch; })
    PUI_DIV_METHOD(items_start, (), { style_.align_items = AlignItems::Start; })
    PUI_DIV_METHOD(items_center, (), { style_.align_items = AlignItems::Center; })
    PUI_DIV_METHOD(items_end, (), { style_.align_items = AlignItems::End; })

    PUI_DIV_METHOD(self_auto, (), { style_.align_self = AlignSelf::Auto; })
    PUI_DIV_METHOD(self_stretch, (), { style_.align_self = AlignSelf::Stretch; })
    PUI_DIV_METHOD(self_start, (), { style_.align_self = AlignSelf::Start; })
    PUI_DIV_METHOD(self_center, (), { style_.align_self = AlignSelf::Center; })
    PUI_DIV_METHOD(self_end, (), { style_.align_self = AlignSelf::End; })

    PUI_DIV_METHOD(justify_items_stretch, (), { style_.justify_items = AlignItems::Stretch; })
    PUI_DIV_METHOD(justify_items_start, (), { style_.justify_items = AlignItems::Start; })
    PUI_DIV_METHOD(justify_items_center, (), { style_.justify_items = AlignItems::Center; })
    PUI_DIV_METHOD(justify_items_end, (), { style_.justify_items = AlignItems::End; })

    PUI_DIV_METHOD(justify_self_auto, (), { style_.justify_self = AlignSelf::Auto; })
    PUI_DIV_METHOD(justify_self_stretch, (), { style_.justify_self = AlignSelf::Stretch; })
    PUI_DIV_METHOD(justify_self_start, (), { style_.justify_self = AlignSelf::Start; })
    PUI_DIV_METHOD(justify_self_center, (), { style_.justify_self = AlignSelf::Center; })
    PUI_DIV_METHOD(justify_self_end, (), { style_.justify_self = AlignSelf::End; })

    PUI_DIV_METHOD(justify_start, (), { style_.justify_content = JustifyContent::Start; })
    PUI_DIV_METHOD(justify_center, (), { style_.justify_content = JustifyContent::Center; })
    PUI_DIV_METHOD(justify_end, (), { style_.justify_content = JustifyContent::End; })
    PUI_DIV_METHOD(justify_between, (), { style_.justify_content = JustifyContent::SpaceBetween; })
    PUI_DIV_METHOD(justify_around, (), { style_.justify_content = JustifyContent::SpaceAround; })

    PUI_DIV_METHOD(content_stretch, (), { style_.align_content = AlignContent::Stretch; })
    PUI_DIV_METHOD(content_start, (), { style_.align_content = AlignContent::Start; })
    PUI_DIV_METHOD(content_center, (), { style_.align_content = AlignContent::Center; })
    PUI_DIV_METHOD(content_end, (), { style_.align_content = AlignContent::End; })
    PUI_DIV_METHOD(content_between, (), { style_.align_content = AlignContent::SpaceBetween; })
    PUI_DIV_METHOD(content_around, (), { style_.align_content = AlignContent::SpaceAround; })

    // ---- Sizing (px, %, rem, Length) ----
    PUI_DIV_METHOD(w, (float px_val), { style_.width = Length::px(px_val); })
    PUI_DIV_METHOD(w, (Length len), { style_.width = len; })
    PUI_DIV_METHOD(h, (float px_val), { style_.height = Length::px(px_val); })
    PUI_DIV_METHOD(h, (Length len), { style_.height = len; })
    PUI_DIV_METHOD(size, (float px_val), { style_.width = Length::px(px_val); style_.height = Length::px(px_val); })
    PUI_DIV_METHOD(size, (float w_px, float h_px), { style_.width = Length::px(w_px); style_.height = Length::px(h_px); })
    PUI_DIV_METHOD(size, (Length len), { style_.width = len; style_.height = len; })
    PUI_DIV_METHOD(size, (Length w_len, Length h_len), { style_.width = w_len; style_.height = h_len; })
    PUI_DIV_METHOD(w_pct, (float pct), { style_.width = Length::percent(pct); })
    PUI_DIV_METHOD(h_pct, (float pct), { style_.height = Length::percent(pct); })
    PUI_DIV_METHOD(w_rem, (float rem_val), { style_.width = Length::rem(rem_val); })
    PUI_DIV_METHOD(h_rem, (float rem_val), { style_.height = Length::rem(rem_val); })
    PUI_DIV_METHOD(size_rem, (float rem_val), { style_.width = Length::rem(rem_val); style_.height = Length::rem(rem_val); })
    PUI_DIV_METHOD(size_rem, (float w_rem, float h_rem), { style_.width = Length::rem(w_rem); style_.height = Length::rem(h_rem); })
    PUI_DIV_METHOD(w_full, (), { style_.width = Length::percent(100.0f); })
    PUI_DIV_METHOD(h_full, (), { style_.height = Length::percent(100.0f); })
    PUI_DIV_METHOD(size_full, (), { style_.width = Length::percent(100.0f); style_.height = Length::percent(100.0f); })
    PUI_DIV_METHOD(min_w, (float px_val), { style_.min_width = px_val; min_w_rem_.reset(); })
    PUI_DIV_METHOD(min_h, (float px_val), { style_.min_height = px_val; min_h_rem_.reset(); })
    PUI_DIV_METHOD(max_w, (float px_val), { style_.max_width = px_val; max_w_rem_.reset(); })
    PUI_DIV_METHOD(max_h, (float px_val), { style_.max_height = px_val; max_h_rem_.reset(); })
    PUI_DIV_METHOD(min_w_rem, (float r), { min_w_rem_ = r; })
    PUI_DIV_METHOD(min_h_rem, (float r), { min_h_rem_ = r; })
    PUI_DIV_METHOD(max_w_rem, (float r), { max_w_rem_ = r; })
    PUI_DIV_METHOD(max_h_rem, (float r), { max_h_rem_ = r; })
    PUI_DIV_METHOD(aspect_ratio, (float ratio), { style_.aspect_ratio = ratio; })

    // ---- Spacing (px & rem) ----
    PUI_DIV_METHOD(gap, (float px_val), { style_.gap = px_val; gap_rem_.reset(); })
    PUI_DIV_METHOD(row_gap, (float px_val), { style_.row_gap = px_val; row_gap_rem_.reset(); })
    PUI_DIV_METHOD(col_gap, (float px_val), { style_.column_gap = px_val; col_gap_rem_.reset(); })
    PUI_DIV_METHOD(gap_rem, (float r), { gap_rem_ = r; })
    PUI_DIV_METHOD(row_gap_rem, (float r), { row_gap_rem_ = r; })
    PUI_DIV_METHOD(col_gap_rem, (float r), { col_gap_rem_ = r; })
    PUI_DIV_METHOD(gap_1, (), { style_.gap = 4.0f; gap_rem_.reset(); })
    PUI_DIV_METHOD(gap_2, (), { style_.gap = 8.0f; gap_rem_.reset(); })
    PUI_DIV_METHOD(gap_3, (), { style_.gap = 12.0f; gap_rem_.reset(); })
    PUI_DIV_METHOD(gap_4, (), { style_.gap = 16.0f; gap_rem_.reset(); })

    PUI_DIV_METHOD(p, (float px_val), { style_.padding = Edges::all(px_val); pad_rem_mask_ = 0; })
    PUI_DIV_METHOD(p_1, (), { style_.padding = Edges::all(4.0f); pad_rem_mask_ = 0; })
    PUI_DIV_METHOD(p_2, (), { style_.padding = Edges::all(8.0f); pad_rem_mask_ = 0; })
    PUI_DIV_METHOD(p_3, (), { style_.padding = Edges::all(12.0f); pad_rem_mask_ = 0; })
    PUI_DIV_METHOD(p_4, (), { style_.padding = Edges::all(16.0f); pad_rem_mask_ = 0; })
    PUI_DIV_METHOD(px, (float h_px), { style_.padding.left = h_px; style_.padding.right = h_px; pad_rem_mask_ &= ~0x5u; })
    PUI_DIV_METHOD(py, (float v_px), { style_.padding.top = v_px; style_.padding.bottom = v_px; pad_rem_mask_ &= ~0xAu; })
    PUI_DIV_METHOD(px_2, (), { style_.padding.left = 8.0f; style_.padding.right = 8.0f; pad_rem_mask_ &= ~0x5u; })
    PUI_DIV_METHOD(px_3, (), { style_.padding.left = 12.0f; style_.padding.right = 12.0f; pad_rem_mask_ &= ~0x5u; })
    PUI_DIV_METHOD(px_4, (), { style_.padding.left = 16.0f; style_.padding.right = 16.0f; pad_rem_mask_ &= ~0x5u; })
    PUI_DIV_METHOD(px_5, (), { style_.padding.left = 20.0f; style_.padding.right = 20.0f; pad_rem_mask_ &= ~0x5u; })
    PUI_DIV_METHOD(py_1, (), { style_.padding.top = 4.0f; style_.padding.bottom = 4.0f; pad_rem_mask_ &= ~0xAu; })
    PUI_DIV_METHOD(py_2, (), { style_.padding.top = 8.0f; style_.padding.bottom = 8.0f; pad_rem_mask_ &= ~0xAu; })
    PUI_DIV_METHOD(py_3, (), { style_.padding.top = 12.0f; style_.padding.bottom = 12.0f; pad_rem_mask_ &= ~0xAu; })
    PUI_DIV_METHOD(pt, (float px_val), { style_.padding.top = px_val; pad_rem_mask_ &= ~0x2u; })
    PUI_DIV_METHOD(pr, (float px_val), { style_.padding.right = px_val; pad_rem_mask_ &= ~0x4u; })
    PUI_DIV_METHOD(pb, (float px_val), { style_.padding.bottom = px_val; pad_rem_mask_ &= ~0x8u; })
    PUI_DIV_METHOD(pl, (float px_val), { style_.padding.left = px_val; pad_rem_mask_ &= ~0x1u; })
    PUI_DIV_METHOD(p_rem, (float r), { pad_rem_ = Edges::all(r); pad_rem_mask_ = 0xFu; })
    PUI_DIV_METHOD(px_rem, (float r), { pad_rem_.left = r; pad_rem_.right = r; pad_rem_mask_ |= 0x5u; })
    PUI_DIV_METHOD(py_rem, (float r), { pad_rem_.top = r; pad_rem_.bottom = r; pad_rem_mask_ |= 0xAu; })
    PUI_DIV_METHOD(pt_rem, (float r), { pad_rem_.top = r; pad_rem_mask_ |= 0x2u; })
    PUI_DIV_METHOD(pr_rem, (float r), { pad_rem_.right = r; pad_rem_mask_ |= 0x4u; })
    PUI_DIV_METHOD(pb_rem, (float r), { pad_rem_.bottom = r; pad_rem_mask_ |= 0x8u; })
    PUI_DIV_METHOD(pl_rem, (float r), { pad_rem_.left = r; pad_rem_mask_ |= 0x1u; })

    PUI_DIV_METHOD(m, (float px_val), { style_.margin = Edges::all(px_val); margin_rem_mask_ = 0; })
    PUI_DIV_METHOD(mx, (float h_px), { style_.margin.left = h_px; style_.margin.right = h_px; margin_rem_mask_ &= ~0x5u; })
    PUI_DIV_METHOD(my, (float v_px), { style_.margin.top = v_px; style_.margin.bottom = v_px; margin_rem_mask_ &= ~0xAu; })
    PUI_DIV_METHOD(mt, (float px_val), { style_.margin.top = px_val; margin_rem_mask_ &= ~0x2u; })
    PUI_DIV_METHOD(mr, (float px_val), { style_.margin.right = px_val; margin_rem_mask_ &= ~0x4u; })
    PUI_DIV_METHOD(mb, (float px_val), { style_.margin.bottom = px_val; margin_rem_mask_ &= ~0x8u; })
    PUI_DIV_METHOD(ml, (float px_val), { style_.margin.left = px_val; margin_rem_mask_ &= ~0x1u; })
    PUI_DIV_METHOD(m_rem, (float r), { margin_rem_ = Edges::all(r); margin_rem_mask_ = 0xFu; })
    PUI_DIV_METHOD(mx_rem, (float r), { margin_rem_.left = r; margin_rem_.right = r; margin_rem_mask_ |= 0x5u; })
    PUI_DIV_METHOD(my_rem, (float r), { margin_rem_.top = r; margin_rem_.bottom = r; margin_rem_mask_ |= 0xAu; })
    PUI_DIV_METHOD(mt_rem, (float r), { margin_rem_.top = r; margin_rem_mask_ |= 0x2u; })
    PUI_DIV_METHOD(mr_rem, (float r), { margin_rem_.right = r; margin_rem_mask_ |= 0x4u; })
    PUI_DIV_METHOD(mb_rem, (float r), { margin_rem_.bottom = r; margin_rem_mask_ |= 0x8u; })
    PUI_DIV_METHOD(ml_rem, (float r), { margin_rem_.left = r; margin_rem_mask_ |= 0x1u; })

    // ---- Backgrounds, gradients, procedural checkerboard, text inheritance & hover / group_hover ----
    PUI_DIV_METHOD(bg, (Color c), { bg_ = c; gradient_ = GradientDirection::None; })
    PUI_DIV_METHOD(bg_gradient_v, (Color top, Color bottom), {
        bg_ = top; bg_end_ = bottom; gradient_ = GradientDirection::Vertical;
    })
    PUI_DIV_METHOD(bg_gradient_h, (Color left, Color right), {
        bg_ = left; bg_end_ = right; gradient_ = GradientDirection::Horizontal;
    })
    PUI_DIV_METHOD(bg_checkerboard, (float cell_size_dip = 8.0f,
                                     Color color_a = rgb(0x2A2A2E),
                                     Color color_b = rgb(0x1E1E22),
                                     Vec2 phase_offset_dip = {}), {
        bg_ = color_a;
        bg_end_ = color_b;
        gradient_ = GradientDirection::Checkerboard;
        pattern_size_ = std::max(1.0f, cell_size_dip);
        pattern_offset_ = phase_offset_dip;
    })
    PUI_DIV_METHOD(checkerboard, (float cell_size_dip = 8.0f,
                                  Color color_a = rgb(0x2A2A2E),
                                  Color color_b = rgb(0x1E1E22),
                                  Vec2 phase_offset_dip = {}), {
        bg_ = color_a;
        bg_end_ = color_b;
        gradient_ = GradientDirection::Checkerboard;
        pattern_size_ = std::max(1.0f, cell_size_dip);
        pattern_offset_ = phase_offset_dip;
    })
    PUI_DIV_METHOD(checkerboard_dark, (float cell_size_dip = 8.0f, Vec2 phase_offset_dip = {}), {
        bg_ = rgb(0x2A2A2E);
        bg_end_ = rgb(0x1E1E22);
        gradient_ = GradientDirection::Checkerboard;
        pattern_size_ = std::max(1.0f, cell_size_dip);
        pattern_offset_ = phase_offset_dip;
    })
    PUI_DIV_METHOD(checkerboard_light, (float cell_size_dip = 8.0f, Vec2 phase_offset_dip = {}), {
        bg_ = rgb(0xFFFFFF);
        bg_end_ = rgb(0xCCCCCC);
        gradient_ = GradientDirection::Checkerboard;
        pattern_size_ = std::max(1.0f, cell_size_dip);
        pattern_offset_ = phase_offset_dip;
    })
    PUI_DIV_METHOD(hover_bg, (Color c), { hover_style_.bg(c); })
    PUI_DIV_METHOD(hover_border, (Color c), { hover_style_.border_color(c); })
    PUI_DIV_METHOD(hover, (const std::function<void(StyleRef&)>& fn), { if (fn) fn(hover_style_); })

    PUI_DIV_METHOD(group_hover, (const std::function<void(StyleRef&)>& fn), {
        if (fn) fn(ensure_group_hover_rule(element_id("default")));
    })
    PUI_DIV_METHOD(group_hover, (std::string_view group_name, const std::function<void(StyleRef&)>& fn), {
        if (fn) fn(ensure_group_hover_rule(element_id(group_name)));
    })
    PUI_DIV_METHOD(group_hover_bg, (Color c), {
        ensure_group_hover_rule(element_id("default")).bg(c);
    })
    PUI_DIV_METHOD(group_hover_bg, (std::string_view group_name, Color c), {
        ensure_group_hover_rule(element_id(group_name)).bg(c);
    })
    PUI_DIV_METHOD(group_hover_border, (Color c), {
        ensure_group_hover_rule(element_id("default")).border_color(c);
    })
    PUI_DIV_METHOD(group_hover_border, (std::string_view group_name, Color c), {
        ensure_group_hover_rule(element_id(group_name)).border_color(c);
    })
    PUI_DIV_METHOD(group_hover_opacity, (float a), {
        ensure_group_hover_rule(element_id("default")).opacity(a);
    })
    PUI_DIV_METHOD(group_hover_opacity, (std::string_view group_name, float a), {
        ensure_group_hover_rule(element_id(group_name)).opacity(a);
    })

    PUI_DIV_METHOD(font_family, (std::string fam), { text_family_ = std::move(fam); })
    PUI_DIV_METHOD(text_color, (Color c), { text_color_ = c; has_text_color_ = true; })
    PUI_DIV_METHOD(text_size, (float px_val), { text_size_ = px_val; has_text_size_rem_ = false; })
    PUI_DIV_METHOD(text_size_rem, (float rem_val), { text_size_rem_ = rem_val; has_text_size_rem_ = true; })
    PUI_DIV_METHOD(font_bold, (bool b = true), { text_bold_ = b; text_weight_ = b ? 700u : 400u; })
    PUI_DIV_METHOD(font_weight, (uint16_t w), { text_weight_ = w; text_bold_ = (w >= 600u); })
    PUI_DIV_METHOD(font_italic, (bool it = true), { text_italic_ = it; })
    PUI_DIV_METHOD(letter_spacing, (float dip), { text_letter_spacing_ = dip; })
    PUI_DIV_METHOD(tabular_nums, (bool enabled = true), { text_tabular_nums_ = enabled; })

    // ---- Borders (uniform & per-side) + independent corner radii ----
    PUI_DIV_METHOD(border, (float width, Color c), { border_width_ = width; border_color_ = c; })
    PUI_DIV_METHOD(border_1, (Color c), { border_width_ = 1.0f; border_color_ = c; })
    PUI_DIV_METHOD(border_2, (Color c), { border_width_ = 2.0f; border_color_ = c; })
    PUI_DIV_METHOD(border_widths, (Edges widths, Color c), { border_widths_ = widths; border_color_ = c; })
    PUI_DIV_METHOD(border_t, (float width, Color c), { border_widths_.top = width; border_color_ = c; })
    PUI_DIV_METHOD(border_r, (float width, Color c), { border_widths_.right = width; border_color_ = c; })
    PUI_DIV_METHOD(border_b, (float width, Color c), { border_widths_.bottom = width; border_color_ = c; })
    PUI_DIV_METHOD(border_l, (float width, Color c), { border_widths_.left = width; border_color_ = c; })

    PUI_DIV_METHOD(rounded, (float radius), { corners_ = Corners::all(radius); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_rem, (float rem_val), { rounded_rem_ = rem_val; })
    PUI_DIV_METHOD(rounded_none, (), { corners_ = Corners::all(0.0f); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_sm, (), { corners_ = Corners::all(3.0f); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_md, (), { corners_ = Corners::all(6.0f); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_lg, (), { corners_ = Corners::all(8.0f); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_xl, (), { corners_ = Corners::all(12.0f); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_full, (), { corners_ = Corners::all(9999.0f); rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_t, (float r), { corners_.tl = r; corners_.tr = r; rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_b, (float r), { corners_.bl = r; corners_.br = r; rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_l, (float r), { corners_.tl = r; corners_.bl = r; rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_r, (float r), { corners_.tr = r; corners_.br = r; rounded_rem_.reset(); })
    PUI_DIV_METHOD(rounded_corners, (float tl, float tr, float br, float bl), {
        corners_ = {tl, tr, br, bl};
        rounded_rem_.reset();
    })

    // ---- Analytical SDF outer & inset shadows ----
    PUI_DIV_METHOD(shadow, (ShadowSpec s), { shadow_ = s; })
    PUI_DIV_METHOD(shadow_sm, (), { shadow_ = {{0.0f, 1.0f}, 3.0f, 0.0f, {0, 0, 0, 0.35f}, false}; })
    PUI_DIV_METHOD(shadow_md, (), { shadow_ = {{0.0f, 4.0f}, 10.0f, -1.0f, {0, 0, 0, 0.42f}, false}; })
    PUI_DIV_METHOD(shadow_lg, (), { shadow_ = {{0.0f, 8.0f}, 20.0f, -2.0f, {0, 0, 0, 0.48f}, false}; })
    PUI_DIV_METHOD(shadow_xl, (), { shadow_ = {{0.0f, 14.0f}, 32.0f, -4.0f, {0, 0, 0, 0.55f}, false}; })
    PUI_DIV_METHOD(shadow_inset, (Vec2 offset, float blur, float spread, Color color), {
        inset_shadow_ = {offset, blur, spread, color, true};
    })

    // ---- Opacity, isolated group-opacity compositing layers, 2D affine transforms, clipping & transitions ----
    PUI_DIV_METHOD(opacity, (float a), { opacity_ = a; })
    PUI_DIV_METHOD(layer_opacity, (float a), { layer_opacity_ = a; use_compositing_layer_ = true; })
    PUI_DIV_METHOD(transform, (Affine2D xf), { local_transform_ = xf; has_transform_ = !xf.is_identity(); })
    PUI_DIV_METHOD(rotate, (float radians), { rotation_rad_ = radians; has_rotation_ = (radians != 0.0f); })
    PUI_DIV_METHOD(clip, (), { clip_children_ = true; })
    PUI_DIV_METHOD(overflow_hidden, (), { clip_children_ = true; })
    PUI_DIV_METHOD(overflow_x_scroll, (), { style_.overflow_x_scroll = true; clip_children_ = true; })
    PUI_DIV_METHOD(overflow_y_scroll, (), { style_.overflow_y_scroll = true; clip_children_ = true; })
    PUI_DIV_METHOD(overflow_scroll, (), {
        style_.overflow_x_scroll = true;
        style_.overflow_y_scroll = true;
        clip_children_ = true;
    })
    PUI_DIV_METHOD(scroll_offset, (Vec2 off), { scroll_offset_ = off; })
    PUI_DIV_METHOD(scroll_x, (float x), { scroll_offset_.x = x; })
    PUI_DIV_METHOD(scroll_y, (float y), { scroll_offset_.y = y; })
    PUI_DIV_METHOD(snap_pixels, (bool enabled = true), { snap_to_pixel_ = enabled; })
    PUI_DIV_METHOD(transition, (float speed = 18.0f), {
        transition_mode_ = TransitionMode::ExpDamp;
        transition_speed_ = speed;
    })
    PUI_DIV_METHOD(transition_fast, (), {
        transition_mode_ = TransitionMode::ExpDamp;
        transition_speed_ = 28.0f;
    })
    PUI_DIV_METHOD(transition_slow, (), {
        transition_mode_ = TransitionMode::ExpDamp;
        transition_speed_ = 10.0f;
    })
    PUI_DIV_METHOD(transition_ease, (float duration_sec, EasingCurve curve = EasingCurve::ease_out()), {
        transition_mode_ = TransitionMode::EasingTween;
        transition_duration_ = duration_sec;
        transition_curve_ = curve;
    })
    PUI_DIV_METHOD(transition_bezier, (float duration_sec, CubicBezier bezier), {
        transition_mode_ = TransitionMode::EasingTween;
        transition_duration_ = duration_sec;
        transition_curve_ = EasingCurve(bezier);
    })
    PUI_DIV_METHOD(transition_spring, (SpringConfig cfg = SpringConfig::snappy()), {
        transition_mode_ = TransitionMode::Spring;
        transition_spring_cfg_ = cfg;
    })

#undef PUI_DIV_METHOD

    template <typename T>
    Div& draggable(std::string type_tag, T payload_val, std::string label = {},
                   Color accent = rgb(0x3B82F6)) & {
        DragPayload proto = DragPayload::make(std::move(type_tag), std::move(payload_val), std::move(label), accent);
        on_drag_ = [p = std::move(proto)](const DragStartEvent&, Window&) -> std::optional<DragPayload> {
            return p;
        };
        return *this;
    }

    template <typename T>
    Div&& draggable(std::string type_tag, T payload_val, std::string label = {},
                    Color accent = rgb(0x3B82F6)) && {
        draggable(std::move(type_tag), std::move(payload_val), std::move(label), accent);
        return std::move(*this);
    }

    Div& draggable_files(std::vector<std::string> file_paths,
                         std::string label = {},
                         bool allow_move = false,
                         ExternalDragCompleteHandler on_complete = {}) & {
        DragPayload proto = DragPayload::make_files(
            std::move(file_paths), std::move(label), allow_move, std::move(on_complete));
        on_drag_ = [p = std::move(proto)](const DragStartEvent&, Window&) -> std::optional<DragPayload> {
            return p;
        };
        return *this;
    }

    Div&& draggable_files(std::vector<std::string> file_paths,
                          std::string label = {},
                          bool allow_move = false,
                          ExternalDragCompleteHandler on_complete = {}) && {
        draggable_files(std::move(file_paths), std::move(label), allow_move, std::move(on_complete));
        return std::move(*this);
    }

    Div& on_drag_files(std::function<FileDragOptions(const DragStartEvent&, Window&)> generator,
                       ExternalDragCompleteHandler on_complete = {}) & {
        on_drag_ = [gen = std::move(generator), done = std::move(on_complete)](
                       const DragStartEvent& ev, Window& win) -> std::optional<DragPayload> {
            if (!gen) return std::nullopt;
            FileDragOptions opts = gen(ev, win);
            if (!opts.valid()) return std::nullopt;
            return DragPayload::make_files(std::move(opts), done);
        };
        return *this;
    }

    Div&& on_drag_files(std::function<FileDragOptions(const DragStartEvent&, Window&)> generator,
                        ExternalDragCompleteHandler on_complete = {}) && {
        on_drag_files(std::move(generator), std::move(on_complete));
        return std::move(*this);
    }

    template <typename TElement,
              std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
    Div& child(TElement&& elem) & {
        children_.push_back(ElementPtr(new std::decay_t<TElement>(std::forward<TElement>(elem)), ElementDeleter{false}));
        return *this;
    }

    template <typename TElement,
              std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
    Div&& child(TElement&& elem) && {
        children_.push_back(ElementPtr(new std::decay_t<TElement>(std::forward<TElement>(elem)), ElementDeleter{false}));
        return std::move(*this);
    }

    /// Zero-heap child insertion allocating the child element directly inside `arena`.
    template <typename TElement,
              std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
    Div& child_in(FrameArena& arena, TElement&& elem) & {
        children_.push_back(make_arena_element<std::decay_t<TElement>>(arena, std::forward<TElement>(elem)));
        return *this;
    }

    template <typename TElement,
              std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
    Div&& child_in(FrameArena& arena, TElement&& elem) && {
        children_.push_back(make_arena_element<std::decay_t<TElement>>(arena, std::forward<TElement>(elem)));
        return std::move(*this);
    }

    Div& child(ElementPtr elem) & {
        if (elem) children_.push_back(std::move(elem));
        return *this;
    }

    Div&& child(ElementPtr elem) && {
        if (elem) children_.push_back(std::move(elem));
        return std::move(*this);
    }

    Div& child(std::string_view label) & {
        auto t = text(std::string(label))
                     .weight(text_weight_)
                     .italic(text_italic_)
                     .letter_spacing(text_letter_spacing_)
                     .tabular_nums(text_tabular_nums_);
        if (has_text_size_rem_) t.size_rem(text_size_rem_);
        else                    t.size(text_size_);
        if (!text_family_.empty()) t.family(text_family_);
        if (has_text_color_) t.color(text_color_);
        children_.push_back(std::move(t).into_any());
        return *this;
    }

    Div&& child(std::string_view label) && {
        child(label);
        return std::move(*this);
    }

    Div& child_in(FrameArena& arena, std::string_view label) & {
        auto t = text(std::string(label))
                     .weight(text_weight_)
                     .italic(text_italic_)
                     .letter_spacing(text_letter_spacing_)
                     .tabular_nums(text_tabular_nums_);
        if (has_text_size_rem_) t.size_rem(text_size_rem_);
        else                    t.size(text_size_);
        if (!text_family_.empty()) t.family(text_family_);
        if (has_text_color_) t.color(text_color_);
        children_.push_back(make_arena_element<TextElement>(arena, std::move(t)));
        return *this;
    }

    Div&& child_in(FrameArena& arena, std::string_view label) && {
        child_in(arena, label);
        return std::move(*this);
    }

    template <typename... ChildArgs>
    Div& children(ChildArgs&&... args) & {
        (child(std::forward<ChildArgs>(args)), ...);
        return *this;
    }

    template <typename... ChildArgs>
    Div&& children(ChildArgs&&... args) && {
        (child(std::forward<ChildArgs>(args)), ...);
        return std::move(*this);
    }

    ElementPtr into_any() && {
        return ElementPtr(new Div(std::move(*this)), ElementDeleter{false});
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<Div>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    struct GroupHoverRule {
        uint64_t group_name_id = 0;
        StyleRef style{};
    };

    StyleRef& ensure_group_hover_rule(uint64_t group_name_id) {
        for (auto& r : group_hover_rules_) {
            if (r.group_name_id == group_name_id) return r.style;
        }
        group_hover_rules_.push_back({group_name_id, {}});
        return group_hover_rules_.back().style;
    }

    bool any_group_hover_rules() const noexcept {
        for (const auto& r : group_hover_rules_) {
            if (r.style.any()) return true;
        }
        return false;
    }

    uint64_t id_ = 0;
    uint64_t effective_id_ = 0;
    uint64_t group_name_id_ = 0;
    Role role_ = Role::None;
    WindowControlArea window_control_ = WindowControlArea::None;
    std::string aria_label_;
    KeyContext key_context_;
    int32_t tab_index_ = 0;
    bool tab_stop_ = false;
    bool focusable_ = false;
    bool explicit_behavior_ = false;
    HitboxBehavior hitbox_behavior_ = HitboxBehavior::Normal;

    FlexStyle style_{};
    std::optional<float> min_w_rem_{};
    std::optional<float> min_h_rem_{};
    std::optional<float> max_w_rem_{};
    std::optional<float> max_h_rem_{};
    std::optional<float> gap_rem_{};
    std::optional<float> row_gap_rem_{};
    std::optional<float> col_gap_rem_{};
    Edges pad_rem_{};
    uint32_t pad_rem_mask_ = 0;
    Edges margin_rem_{};
    uint32_t margin_rem_mask_ = 0;
    std::optional<float> rounded_rem_{};

    Color bg_ = Color::transparent();
    Color bg_end_ = Color::transparent();
    GradientDirection gradient_ = GradientDirection::None;
    float pattern_size_ = 8.0f;
    Vec2 pattern_offset_{};
    StyleRef hover_style_{};
    std::vector<GroupHoverRule> group_hover_rules_{};
    StyleRef drag_over_style_{};
    bool is_hovered_ = false;
    bool is_focused_ = false;

    std::string text_family_;
    Color text_color_ = rgb(0xEDEDEF);
    bool has_text_color_ = false;
    float text_size_ = 13.0f;
    float text_size_rem_ = 1.0f;
    bool has_text_size_rem_ = false;
    bool text_bold_ = false;
    uint16_t text_weight_ = 400;
    bool text_italic_ = false;
    float text_letter_spacing_ = 0.0f;
    bool text_tabular_nums_ = false;

    Color border_color_ = Color::transparent();
    float border_width_ = 0.0f;
    Edges border_widths_{};
    Corners corners_{};
    Corners effective_corners_{};
    ShadowSpec shadow_{};
    ShadowSpec inset_shadow_{};
    float opacity_ = 1.0f;
    float layer_opacity_ = 1.0f;
    bool use_compositing_layer_ = false;
    Affine2D local_transform_ = Affine2D::identity();
    bool has_transform_ = false;
    float rotation_rad_ = 0.0f;
    bool has_rotation_ = false;
    enum class TransitionMode : uint8_t {
        None = 0,
        ExpDamp = 1,
        EasingTween = 2,
        Spring = 3
    };
    TransitionMode transition_mode_ = TransitionMode::None;
    float transition_speed_ = 0.0f;
    float transition_duration_ = 0.2f;
    EasingCurve transition_curve_ = EasingCurve::ease_out();
    SpringConfig transition_spring_cfg_ = SpringConfig::snappy();
    bool clip_children_ = false;
    Vec2 scroll_offset_{};
    bool snap_to_pixel_ = true;
    CursorKind cursor_ = CursorKind::Default;

    MouseDownHandler on_mouse_down_capture_;
    MouseDownHandler on_mouse_down_;
    MouseMoveHandler on_mouse_move_;
    MouseUpHandler on_mouse_up_;
    MouseWheelHandler on_mouse_wheel_capture_;
    MouseWheelHandler on_mouse_wheel_;
    PointerHandler on_pointer_;
    ClickHandler on_click_;
    KeyHandler on_key_capture_;
    KeyHandler on_key_;
    TextInputCallback on_text_input_;
    ImeCompositionHandler on_ime_composition_;
    TextInputHandler* text_input_handler_ = nullptr;
    FocusHandler on_focus_;
    FocusHandler on_blur_;
    std::function<void()> on_dismiss_;
    std::function<void()> on_mouse_enter_;
    std::function<void()> on_mouse_leave_;
    std::function<void(Rect, float)> on_layout_;
    std::function<void(Rect, Size)> on_layout_2d_;
    DragStartHandler on_drag_;
    DragOverHandler on_drag_over_;
    DropHandler on_drop_;

    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    std::vector<LayoutNodeId> child_layout_ids_;
    std::vector<ElementPtr> children_;
};

inline Div div() { return Div{}; }
inline Div div(const DivProps& props) { return Div{props}; }

} // namespace prismaui
