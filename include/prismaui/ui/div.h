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
        ensure_cold().group_name_id = element_id(group_name);
    })
    PUI_DIV_METHOD(track_focus, (FocusHandle handle), {
        if (handle.valid()) {
            id_ = handle.id;
            auto& c = ensure_cold();
            c.focusable = true;
            c.tab_index = handle.index;
            c.tab_stop = handle.stop && (handle.index >= 0);
        }
    })
    PUI_DIV_METHOD(track_focus, (FocusHandle handle, bool explicit_tab_stop), {
        if (handle.valid()) {
            id_ = handle.id;
            auto& c = ensure_cold();
            c.focusable = true;
            c.tab_index = handle.index;
            c.tab_stop = explicit_tab_stop && (handle.index >= 0);
        }
    })
    PUI_DIV_METHOD(role, (Role r), { ensure_cold().role = r; })
    PUI_DIV_METHOD(window_control, (WindowControlArea area), { ensure_cold().window_control = area; })
    PUI_DIV_METHOD(aria_label, (std::string label), { ensure_cold().aria_label = std::move(label); })
    PUI_DIV_METHOD(key_context, (KeyContext ctx), { ensure_cold().key_context = std::move(ctx); })
    PUI_DIV_METHOD(tab_stop, (bool focusable = true), {
        auto& c = ensure_cold();
        c.tab_stop = focusable && (c.tab_index >= 0);
        if (focusable) c.focusable = true;
    })
    PUI_DIV_METHOD(tab_index, (int32_t idx), {
        auto& c = ensure_cold();
        c.tab_index = idx;
        c.focusable = true;
        c.tab_stop = (idx >= 0);
    })
    PUI_DIV_METHOD(block_mouse, (bool block = true), {
        auto& c = ensure_cold();
        c.explicit_behavior = true;
        c.hitbox_behavior = block ? HitboxBehavior::BlockMouse : HitboxBehavior::Normal;
    })
    PUI_DIV_METHOD(passthrough, (bool pass = true), {
        auto& c = ensure_cold();
        c.explicit_behavior = true;
        c.hitbox_behavior = pass ? HitboxBehavior::Passthrough : HitboxBehavior::Normal;
    })

    PUI_DIV_METHOD(cursor, (CursorKind c), {
        if (c != CursorKind::Default || cold_) ensure_cold().cursor = c;
    })
    PUI_DIV_METHOD(cursor_pointer, (), { ensure_cold().cursor = CursorKind::Hand; })
    PUI_DIV_METHOD(cursor_ew_resize, (), { ensure_cold().cursor = CursorKind::ResizeEW; })
    PUI_DIV_METHOD(cursor_ns_resize, (), { ensure_cold().cursor = CursorKind::ResizeNS; })
    PUI_DIV_METHOD(cursor_crosshair, (), { ensure_cold().cursor = CursorKind::Crosshair; })

    // Capture-phase handlers (outermost -> target)
    PUI_DIV_METHOD(on_mouse_down_capture, (MouseDownHandler h), { ensure_cold().on_mouse_down_capture = std::move(h); })
    PUI_DIV_METHOD(on_mouse_wheel_capture, (MouseWheelHandler h), { ensure_cold().on_mouse_wheel_capture = std::move(h); })
    PUI_DIV_METHOD(on_key_capture, (KeyHandler h), { ensure_cold().on_key_capture = std::move(h); })

    // Bubble-phase & direct handlers (target -> outermost)
    PUI_DIV_METHOD(on_mouse_down, (MouseDownHandler h), { ensure_cold().on_mouse_down = std::move(h); })
    PUI_DIV_METHOD(on_mouse_move, (MouseMoveHandler h), { ensure_cold().on_mouse_move = std::move(h); })
    PUI_DIV_METHOD(on_mouse_up, (MouseUpHandler h), { ensure_cold().on_mouse_up = std::move(h); })
    PUI_DIV_METHOD(on_mouse_wheel, (MouseWheelHandler h), { ensure_cold().on_mouse_wheel = std::move(h); })
    PUI_DIV_METHOD(on_pointer, (PointerHandler h), { ensure_cold().on_pointer = std::move(h); })
    PUI_DIV_METHOD(on_click, (ClickHandler h), { ensure_cold().on_click = std::move(h); })
    PUI_DIV_METHOD(on_key, (KeyHandler h), { ensure_cold().on_key = std::move(h); })
    PUI_DIV_METHOD(on_text_input, (TextInputCallback h), { ensure_cold().on_text_input = std::move(h); })
    PUI_DIV_METHOD(on_ime_composition, (ImeCompositionHandler h), { ensure_cold().on_ime_composition = std::move(h); })
    PUI_DIV_METHOD(text_input_handler, (TextInputHandler* h), {
        if (h != nullptr || cold_) ensure_cold().text_input_handler = h;
    })
    PUI_DIV_METHOD(on_focus, (FocusHandler h), { ensure_cold().on_focus = std::move(h); })
    PUI_DIV_METHOD(on_blur, (FocusHandler h), { ensure_cold().on_blur = std::move(h); })
    PUI_DIV_METHOD(on_dismiss, (std::function<void()> h), { ensure_cold().on_dismiss = std::move(h); })
    PUI_DIV_METHOD(on_mouse_enter, (std::function<void()> h), { ensure_cold().on_mouse_enter = std::move(h); })
    PUI_DIV_METHOD(on_mouse_leave, (std::function<void()> h), { ensure_cold().on_mouse_leave = std::move(h); })
    PUI_DIV_METHOD(on_layout, (std::function<void(Rect bounds, float content_height)> h), { ensure_cold().on_layout = std::move(h); })
    PUI_DIV_METHOD(on_layout_2d, (std::function<void(Rect bounds, Size content_size)> h), { ensure_cold().on_layout_2d = std::move(h); })

    // Typed internal Drag & Drop
    PUI_DIV_METHOD(on_drag, (DragStartHandler h), { ensure_cold().on_drag = std::move(h); })
    PUI_DIV_METHOD(on_drag_over, (DragOverHandler h), { ensure_cold().on_drag_over = std::move(h); })
    PUI_DIV_METHOD(on_drop, (DropHandler h), { ensure_cold().on_drop = std::move(h); })
    PUI_DIV_METHOD(drag_over_bg, (Color c), { ensure_cold().drag_over_style.bg(c); })
    PUI_DIV_METHOD(drag_over_border, (Color c), { ensure_cold().drag_over_style.border_color(c); })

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
        ensure_cold().grid_template_columns.assign(static_cast<size_t>(equal_fr_count), GridTrackSize::fr(1.0f));
    })
    PUI_DIV_METHOD(grid_cols, (std::initializer_list<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        ensure_cold().grid_template_columns.assign(tracks.begin(), tracks.end());
    })
    PUI_DIV_METHOD(grid_cols, (std::vector<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        ensure_cold().grid_template_columns = std::move(tracks);
    })
    PUI_DIV_METHOD(grid_rows, (uint32_t equal_fr_count), {
        style_.display = DisplayMode::Grid;
        ensure_cold().grid_template_rows.assign(static_cast<size_t>(equal_fr_count), GridTrackSize::fr(1.0f));
    })
    PUI_DIV_METHOD(grid_rows, (std::initializer_list<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        ensure_cold().grid_template_rows.assign(tracks.begin(), tracks.end());
    })
    PUI_DIV_METHOD(grid_rows, (std::vector<GridTrackSize> tracks), {
        style_.display = DisplayMode::Grid;
        ensure_cold().grid_template_rows = std::move(tracks);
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
    PUI_DIV_METHOD(min_w, (float px_val), { style_.min_width = px_val; if (cold_) cold_->min_w_rem.reset(); })
    PUI_DIV_METHOD(min_h, (float px_val), { style_.min_height = px_val; if (cold_) cold_->min_h_rem.reset(); })
    PUI_DIV_METHOD(max_w, (float px_val), { style_.max_width = px_val; if (cold_) cold_->max_w_rem.reset(); })
    PUI_DIV_METHOD(max_h, (float px_val), { style_.max_height = px_val; if (cold_) cold_->max_h_rem.reset(); })
    PUI_DIV_METHOD(min_w_rem, (float r), { ensure_cold().min_w_rem = r; })
    PUI_DIV_METHOD(min_h_rem, (float r), { ensure_cold().min_h_rem = r; })
    PUI_DIV_METHOD(max_w_rem, (float r), { ensure_cold().max_w_rem = r; })
    PUI_DIV_METHOD(max_h_rem, (float r), { ensure_cold().max_h_rem = r; })
    PUI_DIV_METHOD(aspect_ratio, (float ratio), { style_.aspect_ratio = ratio; })

    // ---- Spacing (px & rem) ----
    PUI_DIV_METHOD(gap, (float px_val), { style_.gap = px_val; if (cold_) cold_->gap_rem.reset(); })
    PUI_DIV_METHOD(row_gap, (float px_val), { style_.row_gap = px_val; if (cold_) cold_->row_gap_rem.reset(); })
    PUI_DIV_METHOD(col_gap, (float px_val), { style_.column_gap = px_val; if (cold_) cold_->col_gap_rem.reset(); })
    PUI_DIV_METHOD(gap_rem, (float r), { ensure_cold().gap_rem = r; })
    PUI_DIV_METHOD(row_gap_rem, (float r), { ensure_cold().row_gap_rem = r; })
    PUI_DIV_METHOD(col_gap_rem, (float r), { ensure_cold().col_gap_rem = r; })
    PUI_DIV_METHOD(gap_1, (), { style_.gap = 4.0f; if (cold_) cold_->gap_rem.reset(); })
    PUI_DIV_METHOD(gap_2, (), { style_.gap = 8.0f; if (cold_) cold_->gap_rem.reset(); })
    PUI_DIV_METHOD(gap_3, (), { style_.gap = 12.0f; if (cold_) cold_->gap_rem.reset(); })
    PUI_DIV_METHOD(gap_4, (), { style_.gap = 16.0f; if (cold_) cold_->gap_rem.reset(); })

    PUI_DIV_METHOD(p, (float px_val), { style_.padding = Edges::all(px_val); if (cold_) cold_->pad_rem_mask = 0; })
    PUI_DIV_METHOD(p_1, (), { style_.padding = Edges::all(4.0f); if (cold_) cold_->pad_rem_mask = 0; })
    PUI_DIV_METHOD(p_2, (), { style_.padding = Edges::all(8.0f); if (cold_) cold_->pad_rem_mask = 0; })
    PUI_DIV_METHOD(p_3, (), { style_.padding = Edges::all(12.0f); if (cold_) cold_->pad_rem_mask = 0; })
    PUI_DIV_METHOD(p_4, (), { style_.padding = Edges::all(16.0f); if (cold_) cold_->pad_rem_mask = 0; })
    PUI_DIV_METHOD(px, (float h_px), { style_.padding.left = h_px; style_.padding.right = h_px; if (cold_) cold_->pad_rem_mask &= ~0x5u; })
    PUI_DIV_METHOD(py, (float v_px), { style_.padding.top = v_px; style_.padding.bottom = v_px; if (cold_) cold_->pad_rem_mask &= ~0xAu; })
    PUI_DIV_METHOD(px_2, (), { style_.padding.left = 8.0f; style_.padding.right = 8.0f; if (cold_) cold_->pad_rem_mask &= ~0x5u; })
    PUI_DIV_METHOD(px_3, (), { style_.padding.left = 12.0f; style_.padding.right = 12.0f; if (cold_) cold_->pad_rem_mask &= ~0x5u; })
    PUI_DIV_METHOD(px_4, (), { style_.padding.left = 16.0f; style_.padding.right = 16.0f; if (cold_) cold_->pad_rem_mask &= ~0x5u; })
    PUI_DIV_METHOD(px_5, (), { style_.padding.left = 20.0f; style_.padding.right = 20.0f; if (cold_) cold_->pad_rem_mask &= ~0x5u; })
    PUI_DIV_METHOD(py_1, (), { style_.padding.top = 4.0f; style_.padding.bottom = 4.0f; if (cold_) cold_->pad_rem_mask &= ~0xAu; })
    PUI_DIV_METHOD(py_2, (), { style_.padding.top = 8.0f; style_.padding.bottom = 8.0f; if (cold_) cold_->pad_rem_mask &= ~0xAu; })
    PUI_DIV_METHOD(py_3, (), { style_.padding.top = 12.0f; style_.padding.bottom = 12.0f; if (cold_) cold_->pad_rem_mask &= ~0xAu; })
    PUI_DIV_METHOD(pt, (float px_val), { style_.padding.top = px_val; if (cold_) cold_->pad_rem_mask &= ~0x2u; })
    PUI_DIV_METHOD(pr, (float px_val), { style_.padding.right = px_val; if (cold_) cold_->pad_rem_mask &= ~0x4u; })
    PUI_DIV_METHOD(pb, (float px_val), { style_.padding.bottom = px_val; if (cold_) cold_->pad_rem_mask &= ~0x8u; })
    PUI_DIV_METHOD(pl, (float px_val), { style_.padding.left = px_val; if (cold_) cold_->pad_rem_mask &= ~0x1u; })
    PUI_DIV_METHOD(p_rem, (float r), { auto& c = ensure_cold(); c.pad_rem = Edges::all(r); c.pad_rem_mask = 0xFu; })
    PUI_DIV_METHOD(px_rem, (float r), { auto& c = ensure_cold(); c.pad_rem.left = r; c.pad_rem.right = r; c.pad_rem_mask |= 0x5u; })
    PUI_DIV_METHOD(py_rem, (float r), { auto& c = ensure_cold(); c.pad_rem.top = r; c.pad_rem.bottom = r; c.pad_rem_mask |= 0xAu; })
    PUI_DIV_METHOD(pt_rem, (float r), { auto& c = ensure_cold(); c.pad_rem.top = r; c.pad_rem_mask |= 0x2u; })
    PUI_DIV_METHOD(pr_rem, (float r), { auto& c = ensure_cold(); c.pad_rem.right = r; c.pad_rem_mask |= 0x4u; })
    PUI_DIV_METHOD(pb_rem, (float r), { auto& c = ensure_cold(); c.pad_rem.bottom = r; c.pad_rem_mask |= 0x8u; })
    PUI_DIV_METHOD(pl_rem, (float r), { auto& c = ensure_cold(); c.pad_rem.left = r; c.pad_rem_mask |= 0x1u; })

    PUI_DIV_METHOD(m, (float px_val), { style_.margin = Edges::all(px_val); if (cold_) cold_->margin_rem_mask = 0; })
    PUI_DIV_METHOD(mx, (float h_px), { style_.margin.left = h_px; style_.margin.right = h_px; if (cold_) cold_->margin_rem_mask &= ~0x5u; })
    PUI_DIV_METHOD(my, (float v_px), { style_.margin.top = v_px; style_.margin.bottom = v_px; if (cold_) cold_->margin_rem_mask &= ~0xAu; })
    PUI_DIV_METHOD(mt, (float px_val), { style_.margin.top = px_val; if (cold_) cold_->margin_rem_mask &= ~0x2u; })
    PUI_DIV_METHOD(mr, (float px_val), { style_.margin.right = px_val; if (cold_) cold_->margin_rem_mask &= ~0x4u; })
    PUI_DIV_METHOD(mb, (float px_val), { style_.margin.bottom = px_val; if (cold_) cold_->margin_rem_mask &= ~0x8u; })
    PUI_DIV_METHOD(ml, (float px_val), { style_.margin.left = px_val; if (cold_) cold_->margin_rem_mask &= ~0x1u; })
    PUI_DIV_METHOD(m_rem, (float r), { auto& c = ensure_cold(); c.margin_rem = Edges::all(r); c.margin_rem_mask = 0xFu; })
    PUI_DIV_METHOD(mx_rem, (float r), { auto& c = ensure_cold(); c.margin_rem.left = r; c.margin_rem.right = r; c.margin_rem_mask |= 0x5u; })
    PUI_DIV_METHOD(my_rem, (float r), { auto& c = ensure_cold(); c.margin_rem.top = r; c.margin_rem.bottom = r; c.margin_rem_mask |= 0xAu; })
    PUI_DIV_METHOD(mt_rem, (float r), { auto& c = ensure_cold(); c.margin_rem.top = r; c.margin_rem_mask |= 0x2u; })
    PUI_DIV_METHOD(mr_rem, (float r), { auto& c = ensure_cold(); c.margin_rem.right = r; c.margin_rem_mask |= 0x4u; })
    PUI_DIV_METHOD(mb_rem, (float r), { auto& c = ensure_cold(); c.margin_rem.bottom = r; c.margin_rem_mask |= 0x8u; })
    PUI_DIV_METHOD(ml_rem, (float r), { auto& c = ensure_cold(); c.margin_rem.left = r; c.margin_rem_mask |= 0x1u; })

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
    PUI_DIV_METHOD(hover_bg, (Color c), { ensure_cold().hover_style.bg(c); })
    PUI_DIV_METHOD(hover_border, (Color c), { ensure_cold().hover_style.border_color(c); })
    PUI_DIV_METHOD(hover, (const std::function<void(StyleRef&)>& fn), { if (fn) fn(ensure_cold().hover_style); })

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

    PUI_DIV_METHOD(font_family, (std::string fam), { ensure_cold().text_family = std::move(fam); })
    PUI_DIV_METHOD(text_color, (Color c), { auto& cd = ensure_cold(); cd.text_color = c; cd.has_text_color = true; })
    PUI_DIV_METHOD(text_size, (float px_val), { auto& cd = ensure_cold(); cd.text_size = px_val; cd.has_text_size_rem = false; })
    PUI_DIV_METHOD(text_size_rem, (float rem_val), { auto& cd = ensure_cold(); cd.text_size_rem = rem_val; cd.has_text_size_rem = true; })
    PUI_DIV_METHOD(font_bold, (bool b = true), { auto& cd = ensure_cold(); cd.text_bold = b; cd.text_weight = b ? 700u : 400u; })
    PUI_DIV_METHOD(font_weight, (uint16_t w), { auto& cd = ensure_cold(); cd.text_weight = w; cd.text_bold = (w >= 600u); })
    PUI_DIV_METHOD(font_italic, (bool it = true), { ensure_cold().text_italic = it; })
    PUI_DIV_METHOD(letter_spacing, (float dip), { ensure_cold().text_letter_spacing = dip; })
    PUI_DIV_METHOD(tabular_nums, (bool enabled = true), { ensure_cold().text_tabular_nums = enabled; })

    // ---- Borders (uniform & per-side) + independent corner radii ----
    PUI_DIV_METHOD(border, (float width, Color c), { border_width_ = width; border_color_ = c; })
    PUI_DIV_METHOD(border_1, (Color c), { border_width_ = 1.0f; border_color_ = c; })
    PUI_DIV_METHOD(border_2, (Color c), { border_width_ = 2.0f; border_color_ = c; })
    PUI_DIV_METHOD(border_widths, (Edges widths, Color c), { ensure_cold().border_widths = widths; border_color_ = c; })
    PUI_DIV_METHOD(border_t, (float width, Color c), { ensure_cold().border_widths.top = width; border_color_ = c; })
    PUI_DIV_METHOD(border_r, (float width, Color c), { ensure_cold().border_widths.right = width; border_color_ = c; })
    PUI_DIV_METHOD(border_b, (float width, Color c), { ensure_cold().border_widths.bottom = width; border_color_ = c; })
    PUI_DIV_METHOD(border_l, (float width, Color c), { ensure_cold().border_widths.left = width; border_color_ = c; })

    PUI_DIV_METHOD(rounded, (float radius), { corners_ = Corners::all(radius); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_rem, (float rem_val), { ensure_cold().rounded_rem = rem_val; })
    PUI_DIV_METHOD(rounded_none, (), { corners_ = Corners::all(0.0f); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_sm, (), { corners_ = Corners::all(3.0f); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_md, (), { corners_ = Corners::all(6.0f); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_lg, (), { corners_ = Corners::all(8.0f); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_xl, (), { corners_ = Corners::all(12.0f); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_full, (), { corners_ = Corners::all(9999.0f); if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_t, (float r), { corners_.tl = r; corners_.tr = r; if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_b, (float r), { corners_.bl = r; corners_.br = r; if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_l, (float r), { corners_.tl = r; corners_.bl = r; if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_r, (float r), { corners_.tr = r; corners_.br = r; if (cold_) cold_->rounded_rem.reset(); })
    PUI_DIV_METHOD(rounded_corners, (float tl, float tr, float br, float bl), {
        corners_ = {tl, tr, br, bl};
        if (cold_) cold_->rounded_rem.reset();
    })

    // ---- Analytical SDF outer & inset shadows ----
    PUI_DIV_METHOD(shadow, (ShadowSpec s), { ensure_cold().shadow = s; })
    PUI_DIV_METHOD(shadow_sm, (), { ensure_cold().shadow = {{0.0f, 1.0f}, 3.0f, 0.0f, {0, 0, 0, 0.35f}, false}; })
    PUI_DIV_METHOD(shadow_md, (), { ensure_cold().shadow = {{0.0f, 4.0f}, 10.0f, -1.0f, {0, 0, 0, 0.42f}, false}; })
    PUI_DIV_METHOD(shadow_lg, (), { ensure_cold().shadow = {{0.0f, 8.0f}, 20.0f, -2.0f, {0, 0, 0, 0.48f}, false}; })
    PUI_DIV_METHOD(shadow_xl, (), { ensure_cold().shadow = {{0.0f, 14.0f}, 32.0f, -4.0f, {0, 0, 0, 0.55f}, false}; })
    PUI_DIV_METHOD(shadow_inset, (Vec2 offset, float blur, float spread, Color color), {
        ensure_cold().inset_shadow = {offset, blur, spread, color, true};
    })

    // ---- Opacity, isolated group-opacity compositing layers, 2D affine transforms, clipping & transitions ----
    PUI_DIV_METHOD(opacity, (float a), { opacity_ = a; })
    PUI_DIV_METHOD(layer_opacity, (float a), { auto& c = ensure_cold(); c.layer_opacity = a; c.use_compositing_layer = true; })
    PUI_DIV_METHOD(transform, (Affine2D xf), { auto& c = ensure_cold(); c.local_transform = xf; c.has_transform = !xf.is_identity(); })
    PUI_DIV_METHOD(rotate, (float radians), { auto& c = ensure_cold(); c.rotation_rad = radians; c.has_rotation = (radians != 0.0f); })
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
        auto& c = ensure_cold();
        c.transition_mode = TransitionMode::ExpDamp;
        c.transition_speed = speed;
    })
    PUI_DIV_METHOD(transition_fast, (), {
        auto& c = ensure_cold();
        c.transition_mode = TransitionMode::ExpDamp;
        c.transition_speed = 28.0f;
    })
    PUI_DIV_METHOD(transition_slow, (), {
        auto& c = ensure_cold();
        c.transition_mode = TransitionMode::ExpDamp;
        c.transition_speed = 10.0f;
    })
    PUI_DIV_METHOD(transition_ease, (float duration_sec, EasingCurve curve = EasingCurve::ease_out()), {
        auto& c = ensure_cold();
        c.transition_mode = TransitionMode::EasingTween;
        c.transition_duration = duration_sec;
        c.transition_curve = curve;
    })
    PUI_DIV_METHOD(transition_bezier, (float duration_sec, CubicBezier bezier), {
        auto& c = ensure_cold();
        c.transition_mode = TransitionMode::EasingTween;
        c.transition_duration = duration_sec;
        c.transition_curve = EasingCurve(bezier);
    })
    PUI_DIV_METHOD(transition_spring, (SpringConfig cfg = SpringConfig::snappy()), {
        auto& c = ensure_cold();
        c.transition_mode = TransitionMode::Spring;
        c.transition_spring_cfg = cfg;
    })

#undef PUI_DIV_METHOD

    template <typename T>
    Div& draggable(std::string type_tag, T payload_val, std::string label = {},
                   Color accent = rgb(0x3B82F6)) & {
        DragPayload proto = DragPayload::make(std::move(type_tag), std::move(payload_val), std::move(label), accent);
        ensure_cold().on_drag = [p = std::move(proto)](const DragStartEvent&, Window&) -> std::optional<DragPayload> {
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
        ensure_cold().on_drag = [p = std::move(proto)](const DragStartEvent&, Window&) -> std::optional<DragPayload> {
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
        ensure_cold().on_drag = [gen = std::move(generator), done = std::move(on_complete)](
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
        children_.push_back(make_element<std::decay_t<TElement>>(std::forward<TElement>(elem)));
        return *this;
    }

    template <typename TElement,
              std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
    Div&& child(TElement&& elem) && {
        children_.push_back(make_element<std::decay_t<TElement>>(std::forward<TElement>(elem)));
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
        children_.push_back(build_label_element(label).into_any());
        return *this;
    }

    Div&& child(std::string_view label) && {
        child(label);
        return std::move(*this);
    }

    Div& child_in(FrameArena& arena, std::string_view label) & {
        children_.push_back(make_arena_element<TextElement>(arena, build_label_element(label)));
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

    bool has_cold_data() const noexcept { return cold_ != nullptr; }

    ElementPtr into_any() && {
        return make_element<Div>(std::move(*this));
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<Div>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    enum class TransitionMode : uint8_t {
        None = 0,
        ExpDamp = 1,
        EasingTween = 2,
        Spring = 3
    };

    struct GroupHoverRule {
        uint64_t group_name_id = 0;
        StyleRef style{};
    };

    // Lazily allocated payload for event callbacks, accessibility metadata, rare `rem` overrides,
    // shadows, 2D transforms, and transitions so pure layout/box `Div` nodes stay compact.
    struct DivColdData {
        uint64_t group_name_id = 0;
        Role role = Role::None;
        WindowControlArea window_control = WindowControlArea::None;
        std::string aria_label;
        KeyContext key_context;
        int32_t tab_index = 0;
        bool tab_stop = false;
        bool focusable = false;
        bool explicit_behavior = false;
        HitboxBehavior hitbox_behavior = HitboxBehavior::Normal;
        CursorKind cursor = CursorKind::Default;

        std::optional<float> min_w_rem{};
        std::optional<float> min_h_rem{};
        std::optional<float> max_w_rem{};
        std::optional<float> max_h_rem{};
        std::optional<float> gap_rem{};
        std::optional<float> row_gap_rem{};
        std::optional<float> col_gap_rem{};
        Edges pad_rem{};
        uint32_t pad_rem_mask = 0;
        Edges margin_rem{};
        uint32_t margin_rem_mask = 0;
        std::optional<float> rounded_rem{};
        Corners effective_corners{};

        std::vector<GridTrackSize> grid_template_columns{};
        std::vector<GridTrackSize> grid_template_rows{};

        StyleRef hover_style{};
        std::vector<GroupHoverRule> group_hover_rules{};
        StyleRef drag_over_style{};

        std::string text_family;
        Color text_color = rgb(0xEDEDEF);
        bool has_text_color = false;
        float text_size = 13.0f;
        float text_size_rem = 1.0f;
        bool has_text_size_rem = false;
        bool text_bold = false;
        uint16_t text_weight = 400;
        bool text_italic = false;
        float text_letter_spacing = 0.0f;
        bool text_tabular_nums = false;

        Edges border_widths{};
        ShadowSpec shadow{};
        ShadowSpec inset_shadow{};
        float layer_opacity = 1.0f;
        bool use_compositing_layer = false;
        Affine2D local_transform = Affine2D::identity();
        bool has_transform = false;
        float rotation_rad = 0.0f;
        bool has_rotation = false;
        TransitionMode transition_mode = TransitionMode::None;
        float transition_speed = 0.0f;
        float transition_duration = 0.2f;
        EasingCurve transition_curve = EasingCurve::ease_out();
        SpringConfig transition_spring_cfg = SpringConfig::snappy();

        MouseDownHandler on_mouse_down_capture;
        MouseDownHandler on_mouse_down;
        MouseMoveHandler on_mouse_move;
        MouseUpHandler on_mouse_up;
        MouseWheelHandler on_mouse_wheel_capture;
        MouseWheelHandler on_mouse_wheel;
        PointerHandler on_pointer;
        ClickHandler on_click;
        KeyHandler on_key_capture;
        KeyHandler on_key;
        TextInputCallback on_text_input;
        ImeCompositionHandler on_ime_composition;
        TextInputHandler* text_input_handler = nullptr;
        FocusHandler on_focus;
        FocusHandler on_blur;
        std::function<void()> on_dismiss;
        std::function<void()> on_mouse_enter;
        std::function<void()> on_mouse_leave;
        std::function<void(Rect, float)> on_layout;
        std::function<void(Rect, Size)> on_layout_2d;
        DragStartHandler on_drag;
        DragOverHandler on_drag_over;
        DropHandler on_drop;
    };

    DivColdData& ensure_cold() {
        if (!cold_) cold_ = std::make_unique<DivColdData>();
        return *cold_;
    }

    TextElement build_label_element(std::string_view label) const {
        if (!cold_) {
            return text(std::string(label)).size(13.0f);
        }
        auto t = text(std::string(label))
                     .weight(cold_->text_weight)
                     .italic(cold_->text_italic)
                     .letter_spacing(cold_->text_letter_spacing)
                     .tabular_nums(cold_->text_tabular_nums);
        if (cold_->has_text_size_rem) t.size_rem(cold_->text_size_rem);
        else                          t.size(cold_->text_size);
        if (!cold_->text_family.empty()) t.family(cold_->text_family);
        if (cold_->has_text_color) t.color(cold_->text_color);
        return t;
    }

    StyleRef& ensure_group_hover_rule(uint64_t group_name_id) {
        auto& rules = ensure_cold().group_hover_rules;
        for (auto& r : rules) {
            if (r.group_name_id == group_name_id) return r.style;
        }
        rules.push_back({group_name_id, {}});
        return rules.back().style;
    }

    bool any_group_hover_rules() const noexcept {
        if (!cold_) return false;
        for (const auto& r : cold_->group_hover_rules) {
            if (r.style.any()) return true;
        }
        return false;
    }

    uint64_t id_ = 0;
    uint64_t effective_id_ = 0;
    FlexStyle style_{};

    Color bg_ = Color::transparent();
    Color bg_end_ = Color::transparent();
    Color border_color_ = Color::transparent();
    Corners corners_{};
    float border_width_ = 0.0f;
    float opacity_ = 1.0f;
    float pattern_size_ = 8.0f;
    Vec2 pattern_offset_{};
    Vec2 scroll_offset_{};
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    GradientDirection gradient_ = GradientDirection::None;
    bool clip_children_ = false;
    bool snap_to_pixel_ = true;
    bool is_hovered_ = false;
    bool is_focused_ = false;

    std::vector<LayoutNodeId> child_layout_ids_;
    std::vector<ElementPtr> children_;
    std::unique_ptr<DivColdData> cold_;
};

inline Div div() { return Div{}; }
inline Div div(const DivProps& props) { return Div{props}; }

} // namespace prismaui
