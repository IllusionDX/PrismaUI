#include "prismaui/ui/div.h"
#include "prismaui/ui/app.h"

namespace prismaui {

LayoutNodeId Div::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    const float root_em = (cx.root_font_size > 0.0f) ? cx.root_font_size : cx.tree.root_font_size();
    FlexStyle eff_style = style_;

    if (min_w_rem_.has_value()) eff_style.min_width = *min_w_rem_ * root_em;
    if (min_h_rem_.has_value()) eff_style.min_height = *min_h_rem_ * root_em;
    if (max_w_rem_.has_value()) eff_style.max_width = *max_w_rem_ * root_em;
    if (max_h_rem_.has_value()) eff_style.max_height = *max_h_rem_ * root_em;

    if (gap_rem_.has_value())     eff_style.gap = *gap_rem_ * root_em;
    if (row_gap_rem_.has_value()) eff_style.row_gap = *row_gap_rem_ * root_em;
    if (col_gap_rem_.has_value()) eff_style.column_gap = *col_gap_rem_ * root_em;

    if (pad_rem_mask_ != 0) {
        if (pad_rem_mask_ & 0x1u) eff_style.padding.left = pad_rem_.left * root_em;
        if (pad_rem_mask_ & 0x2u) eff_style.padding.top = pad_rem_.top * root_em;
        if (pad_rem_mask_ & 0x4u) eff_style.padding.right = pad_rem_.right * root_em;
        if (pad_rem_mask_ & 0x8u) eff_style.padding.bottom = pad_rem_.bottom * root_em;
    }
    if (margin_rem_mask_ != 0) {
        if (margin_rem_mask_ & 0x1u) eff_style.margin.left = margin_rem_.left * root_em;
        if (margin_rem_mask_ & 0x2u) eff_style.margin.top = margin_rem_.top * root_em;
        if (margin_rem_mask_ & 0x4u) eff_style.margin.right = margin_rem_.right * root_em;
        if (margin_rem_mask_ & 0x8u) eff_style.margin.bottom = margin_rem_.bottom * root_em;
    }

    effective_corners_ = rounded_rem_.has_value()
        ? Corners::all(std::max(0.0f, *rounded_rem_ * root_em))
        : corners_;

    layout_id_ = cx.tree.add_node(eff_style, parent);
    child_layout_ids_.clear();
    child_layout_ids_.reserve(children_.size());
    for (auto& ch : children_) {
        child_layout_ids_.push_back(ch->request_layout(layout_id_, cx));
    }
    return layout_id_;
}

void Div::prepaint(Rect bounds, Window& window, PrepaintContext& cx) {
    if (on_layout_) {
        on_layout_(bounds, cx.tree.content_height(layout_id_));
    }
    if (on_layout_2d_) {
        on_layout_2d_(bounds, cx.tree.content_size(layout_id_));
    }

    Rect visible = cx.clip_rect.empty() ? bounds : bounds.intersect(cx.clip_rect);
    is_hovered_ = !visible.empty() && visible.contains(cx.mouse_pos);

    const bool has_handlers =
        (group_name_id_ != 0) ||
        (cursor_ != CursorKind::Default) ||
        tab_stop_ || focusable_ || (role_ != Role::None) || (window_control_ != WindowControlArea::None) ||
        !aria_label_.empty() || !key_context_.empty() ||
        hover_style_.any() ||
        drag_over_style_.any() ||
        static_cast<bool>(on_click_) ||
        static_cast<bool>(on_key_capture_) ||
        static_cast<bool>(on_key_) ||
        static_cast<bool>(on_text_input_) ||
        static_cast<bool>(on_ime_composition_) ||
        (text_input_handler_ != nullptr) ||
        static_cast<bool>(on_focus_) ||
        static_cast<bool>(on_blur_) ||
        static_cast<bool>(on_dismiss_) ||
        static_cast<bool>(on_mouse_down_capture_) ||
        static_cast<bool>(on_mouse_down_) ||
        static_cast<bool>(on_mouse_move_) ||
        static_cast<bool>(on_mouse_up_) ||
        static_cast<bool>(on_mouse_wheel_capture_) ||
        static_cast<bool>(on_mouse_wheel_) ||
        static_cast<bool>(on_pointer_) ||
        static_cast<bool>(on_mouse_enter_) ||
        static_cast<bool>(on_mouse_leave_) ||
        static_cast<bool>(on_drag_) ||
        static_cast<bool>(on_drag_over_) ||
        static_cast<bool>(on_drop_) ||
        explicit_behavior_;

    const bool should_emit_hitbox = (id_ != 0) || has_handlers;
    effective_id_ = id_;
    if (should_emit_hitbox && effective_id_ == 0) {
        effective_id_ = cx.hitboxes.allocate_auto_id();
    } else if (effective_id_ == 0 && transition_mode_ != TransitionMode::None && any_group_hover_rules()) {
        effective_id_ = cx.hitboxes.allocate_auto_id();
    }

    is_focused_ = (effective_id_ != 0 && effective_id_ == cx.focused_id && cx.focus_visible);

    PrepaintContext child_cx = cx;
    if (!key_context_.empty()) {
        child_cx.context_stack.push_back(key_context_);
    }

    if (should_emit_hitbox && !visible.empty()) {
        Hitbox hb{};
        hb.id = effective_id_;
        hb.parent_id = cx.parent_hitbox_id;
        hb.bounds = visible;
        hb.cursor = cursor_;
        if (explicit_behavior_) {
            hb.behavior = hitbox_behavior_;
        } else if (style_.absolute && (static_cast<bool>(on_dismiss_) || static_cast<bool>(on_mouse_down_))) {
            hb.behavior = HitboxBehavior::BlockMouse;
        } else {
            hb.behavior = HitboxBehavior::Normal;
        }
        hb.role = role_;
        hb.window_control = window_control_;
        hb.aria_label = aria_label_;
        hb.key_context = key_context_;
        hb.key_context_chain = child_cx.context_stack;
        hb.tab_index = tab_index_;
        hb.tab_stop = tab_stop_ && (tab_index_ >= 0);
        hb.focusable = focusable_ || tab_stop_;
        hb.on_mouse_down_capture = on_mouse_down_capture_;
        hb.on_mouse_down = on_mouse_down_;
        hb.on_mouse_move = on_mouse_move_;
        hb.on_mouse_up = on_mouse_up_;
        hb.on_mouse_wheel_capture = on_mouse_wheel_capture_;
        hb.on_mouse_wheel = on_mouse_wheel_;
        hb.on_pointer = on_pointer_;
        hb.on_click = on_click_;
        hb.on_key_capture = on_key_capture_;
        hb.on_key = on_key_;
        hb.on_text_input = on_text_input_;
        hb.on_ime_composition = on_ime_composition_;
        hb.text_input_handler = text_input_handler_;
        if (text_input_handler_ != nullptr && effective_id_ != 0) {
            window.register_text_input_handler(effective_id_, text_input_handler_);
        }
        hb.on_focus = on_focus_;
        hb.on_blur = on_blur_;
        hb.on_dismiss = on_dismiss_;
        hb.on_mouse_enter = on_mouse_enter_;
        hb.on_mouse_leave = on_mouse_leave_;
        hb.on_drag = on_drag_;
        hb.on_drag_over = on_drag_over_;
        hb.on_drop = on_drop_;
        cx.hitboxes.insert(std::move(hb));
        child_cx.parent_hitbox_id = effective_id_;
    }

    if (group_name_id_ != 0 && effective_id_ != 0) {
        child_cx.group_stack.push_back({group_name_id_, effective_id_});
    }

    if (clip_children_) {
        child_cx.clip_rect = visible;
    }
    child_cx.offset = cx.offset - scroll_offset_;

    if (!clip_children_ || !visible.empty()) {
        for (size_t i = 0; i < children_.size(); ++i) {
            Rect cb = cx.tree.bounds(child_layout_ids_[i]);
            cb.x += child_cx.offset.x;
            cb.y += child_cx.offset.y;
            children_[i]->prepaint(cb, window, child_cx);
        }
    }
}

void Div::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    const Corners eff_corners = rounded_rem_.has_value() ? effective_corners_ : corners_;
    const bool hovered = (cx.hitboxes && effective_id_ != 0)
                             ? cx.hitboxes->is_hovered(effective_id_)
                             : is_hovered_;
    const bool drag_targeted = (effective_id_ != 0 && effective_id_ == cx.active_drop_target_id);

    GradientDirection eff_gradient = gradient_;
    Color target_bg = bg_;
    Color target_bg_end = (gradient_ != GradientDirection::None) ? bg_end_ : bg_;
    Color target_border = border_color_;
    float target_opacity = opacity_;

    // Apply ancestor `group_hover` overrides first, followed by direct element `hover` overrides.
    for (const auto& rule : group_hover_rules_) {
        if (!cx.is_group_hovered(rule.group_name_id)) continue;
        if (rule.style.has_bg) {
            target_bg = rule.style.bg_color;
            target_bg_end = rule.style.bg_color;
            eff_gradient = GradientDirection::None;
        }
        if (rule.style.has_border) {
            target_border = rule.style.border_col;
        }
        if (rule.style.has_opacity) {
            target_opacity = rule.style.opacity_val;
        }
    }

    if (hovered) {
        if (hover_style_.has_bg) {
            target_bg = hover_style_.bg_color;
            target_bg_end = hover_style_.bg_color;
            eff_gradient = GradientDirection::None;
        }
        if (hover_style_.has_border) {
            target_border = hover_style_.border_col;
        }
        if (hover_style_.has_opacity) {
            target_opacity = hover_style_.opacity_val;
        }
    }

    float effective_bw = border_width_;
    Edges effective_bws = border_widths_;

    if (drag_targeted) {
        if (drag_over_style_.has_bg) {
            target_bg = drag_over_style_.bg_color;
            target_bg_end = drag_over_style_.bg_color;
            eff_gradient = GradientDirection::None;
        }
        if (drag_over_style_.has_border) {
            target_border = drag_over_style_.border_col;
            effective_bw = std::max(effective_bw, 2.0f);
            effective_bws = {};
        }
    }

    if (is_focused_ && (tab_stop_ || focusable_)) {
        target_border = rgb(0x6BA4FF);
        effective_bw = std::max(effective_bw, 2.0f);
        effective_bws = {};
    }

    if (transition_mode_ != TransitionMode::None && effective_id_ != 0 && cx.transitions) {
        const uint64_t kBgKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 1ull;
        const uint64_t kEndKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 2ull;
        const uint64_t kBorderKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 3ull;
        const uint64_t kOpacityKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 4ull;
        auto step_col = [&](uint64_t key, Color col) -> Color {
            if (transition_mode_ == TransitionMode::ExpDamp && transition_speed_ > 0.0f) {
                return cx.transitions->damp_color(key, col, transition_speed_, cx.dt);
            }
            if (transition_mode_ == TransitionMode::EasingTween) {
                return cx.transitions->tween_color(key, col, transition_duration_, transition_curve_, cx.dt);
            }
            if (transition_mode_ == TransitionMode::Spring) {
                return cx.transitions->spring_color(key, col, transition_spring_cfg_, cx.dt);
            }
            return col;
        };
        target_bg = step_col(kBgKey, target_bg);
        if (eff_gradient != GradientDirection::None && !drag_targeted) {
            target_bg_end = step_col(kEndKey, target_bg_end);
        } else {
            target_bg_end = target_bg;
        }
        if (effective_bw > 0.0f || effective_bws.any_positive()) {
            target_border = step_col(kBorderKey, target_border);
        }
        if (transition_mode_ == TransitionMode::ExpDamp && transition_speed_ > 0.0f) {
            target_opacity = std::clamp(cx.transitions->damp_float(kOpacityKey, target_opacity, transition_speed_, cx.dt), 0.0f, 1.0f);
        } else if (transition_mode_ == TransitionMode::EasingTween) {
            target_opacity = std::clamp(cx.transitions->tween_float(kOpacityKey, target_opacity, transition_duration_, transition_curve_, cx.dt), 0.0f, 1.0f);
        } else if (transition_mode_ == TransitionMode::Spring) {
            target_opacity = std::clamp(cx.transitions->spring_float(kOpacityKey, target_opacity, transition_spring_cfg_, cx.dt), 0.0f, 1.0f);
        }
    }

    const bool pushed_xf = has_transform_ || has_rotation_;
    if (pushed_xf) {
        Affine2D xf = has_transform_ ? local_transform_ : Affine2D::identity();
        if (has_rotation_) {
            const Vec2 center{bounds.x + bounds.w * 0.5f, bounds.y + bounds.h * 0.5f};
            xf = xf.then(Affine2D::rotation_around(rotation_rad_, center));
        }
        scene.push_transform(xf);
    }

    const bool pushed_layer = use_compositing_layer_ && (layer_opacity_ < 1.0f);
    if (pushed_layer) {
        scene.push_layer(layer_opacity_, bounds);
    }

    target_bg = target_bg.mul_alpha(target_opacity);
    target_bg_end = target_bg_end.mul_alpha(target_opacity);
    target_border = target_border.mul_alpha(target_opacity);

    if (shadow_.is_visible() && !shadow_.inset) {
        ShadowPrimitive sp{};
        sp.bounds = bounds;
        sp.corner_radii = eff_corners;
        sp.shadow = shadow_;
        sp.shadow.color = sp.shadow.color.mul_alpha(target_opacity);
        scene.paint_shadow(sp);
    }

    const bool has_any_border = (effective_bw > 0.0f || effective_bws.any_positive()) && !target_border.is_transparent();
    const bool has_any_bg = !target_bg.is_transparent() || !target_bg_end.is_transparent();
    const bool has_any_inset = (shadow_.is_visible() && shadow_.inset) || inset_shadow_.is_visible();

    if (!has_any_inset) {
        if (has_any_bg || has_any_border) {
            QuadPrimitive q{};
            q.bounds = bounds;
            q.background = target_bg;
            q.background_end = target_bg_end;
            q.gradient = eff_gradient;
            q.pattern_size = pattern_size_;
            q.pattern_offset = pattern_offset_;
            q.border_color = target_border;
            q.border_width = effective_bw;
            q.border_widths = effective_bws;
            q.corner_radii = eff_corners;
            q.snap_to_pixel = snap_to_pixel_;
            scene.paint_quad(q);
        }
    } else {
        if (has_any_bg) {
            QuadPrimitive bg_q{};
            bg_q.bounds = bounds;
            bg_q.background = target_bg;
            bg_q.background_end = target_bg_end;
            bg_q.gradient = eff_gradient;
            bg_q.pattern_size = pattern_size_;
            bg_q.pattern_offset = pattern_offset_;
            bg_q.corner_radii = eff_corners;
            bg_q.snap_to_pixel = snap_to_pixel_;
            scene.paint_quad(bg_q);
        }

        const Edges pad_bw = effective_bws.any_positive()
            ? effective_bws
            : (has_any_border ? Edges::all(effective_bw) : Edges{});
        const Rect pad_box{
            bounds.x + pad_bw.left,
            bounds.y + pad_bw.top,
            std::max(0.0f, bounds.w - pad_bw.horizontal()),
            std::max(0.0f, bounds.h - pad_bw.vertical())
        };
        const Corners pad_corners{
            std::max(0.0f, eff_corners.tl - 0.5f * (pad_bw.left + pad_bw.top)),
            std::max(0.0f, eff_corners.tr - 0.5f * (pad_bw.right + pad_bw.top)),
            std::max(0.0f, eff_corners.br - 0.5f * (pad_bw.right + pad_bw.bottom)),
            std::max(0.0f, eff_corners.bl - 0.5f * (pad_bw.left + pad_bw.bottom))
        };

        if (!pad_box.empty()) {
            if (shadow_.is_visible() && shadow_.inset) {
                ShadowPrimitive sp{};
                sp.bounds = pad_box;
                sp.corner_radii = pad_corners;
                sp.shadow = shadow_;
                sp.shadow.color = sp.shadow.color.mul_alpha(target_opacity);
                scene.paint_shadow(sp);
            }
            if (inset_shadow_.is_visible()) {
                ShadowPrimitive sp{};
                sp.bounds = pad_box;
                sp.corner_radii = pad_corners;
                sp.shadow = inset_shadow_;
                sp.shadow.inset = true;
                sp.shadow.color = sp.shadow.color.mul_alpha(target_opacity);
                scene.paint_shadow(sp);
            }
        }

        if (has_any_border) {
            QuadPrimitive bdr_q{};
            bdr_q.bounds = bounds;
            bdr_q.background = Color::transparent();
            bdr_q.background_end = Color::transparent();
            bdr_q.border_color = target_border;
            bdr_q.border_width = effective_bw;
            bdr_q.border_widths = effective_bws;
            bdr_q.corner_radii = eff_corners;
            bdr_q.snap_to_pixel = snap_to_pixel_;
            scene.paint_quad(bdr_q);
        }
    }

    if (clip_children_) {
        scene.push_clip(bounds, eff_corners);
    }

    PaintContext child_cx = cx;
    child_cx.offset = cx.offset - scroll_offset_;
    if (group_name_id_ != 0 && effective_id_ != 0) {
        child_cx.group_stack.push_back({group_name_id_, effective_id_});
    }

    for (size_t i = 0; i < children_.size(); ++i) {
        Rect cb = cx.tree.bounds(child_layout_ids_[i]);
        cb.x += child_cx.offset.x;
        cb.y += child_cx.offset.y;
        if (clip_children_ && !pushed_xf &&
            (cb.bottom() < bounds.y || cb.y > bounds.bottom() ||
             cb.right() < bounds.x || cb.x > bounds.right())) {
            continue;
        }
        children_[i]->paint(cb, scene, child_cx);
    }

    if (clip_children_) {
        scene.pop_clip();
    }
    if (pushed_layer) {
        scene.pop_layer();
    }
    if (pushed_xf) {
        scene.pop_transform();
    }
}

} // namespace prismaui
