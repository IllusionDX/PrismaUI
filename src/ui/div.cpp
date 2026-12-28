#include "prismaui/ui/div.h"
#include "prismaui/ui/app.h"

namespace prismaui {

LayoutNodeId Div::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    layout_id_ = cx.tree.add_node(style_, parent);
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
    const bool hovered = (cx.hitboxes && effective_id_ != 0)
                             ? cx.hitboxes->is_hovered(effective_id_)
                             : is_hovered_;
    const bool drag_targeted = (effective_id_ != 0 && effective_id_ == cx.active_drop_target_id);

    Color target_bg = (hover_style_.has_bg && hovered) ? hover_style_.bg_color : bg_;
    Color target_bg_end = (gradient_ != GradientDirection::None)
                              ? ((hover_style_.has_bg && hovered) ? hover_style_.bg_color : bg_end_)
                              : target_bg;
    Color target_border = (hover_style_.has_border && hovered) ? hover_style_.border_col : border_color_;
    float target_opacity = (hover_style_.has_opacity && hovered) ? hover_style_.opacity_val : opacity_;
    float effective_bw = border_width_;
    Edges effective_bws = border_widths_;

    if (drag_targeted) {
        if (drag_over_style_.has_bg) {
            target_bg = drag_over_style_.bg_color;
            target_bg_end = drag_over_style_.bg_color;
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
        if (gradient_ != GradientDirection::None && !drag_targeted) {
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
        sp.corner_radii = corners_;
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
            q.gradient = gradient_;
            q.border_color = target_border;
            q.border_width = effective_bw;
            q.border_widths = effective_bws;
            q.corner_radii = corners_;
            q.snap_to_pixel = snap_to_pixel_;
            scene.paint_quad(q);
        }
    } else {
        // CSS Box Decoration Order: 1) Background fill -> 2) Inset shadow in padding-box -> 3) Crisp border on top
        if (has_any_bg) {
            QuadPrimitive bg_q{};
            bg_q.bounds = bounds;
            bg_q.background = target_bg;
            bg_q.background_end = target_bg_end;
            bg_q.gradient = gradient_;
            bg_q.corner_radii = corners_;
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
            std::max(0.0f, corners_.tl - 0.5f * (pad_bw.left + pad_bw.top)),
            std::max(0.0f, corners_.tr - 0.5f * (pad_bw.right + pad_bw.top)),
            std::max(0.0f, corners_.br - 0.5f * (pad_bw.right + pad_bw.bottom)),
            std::max(0.0f, corners_.bl - 0.5f * (pad_bw.left + pad_bw.bottom))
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
            bdr_q.corner_radii = corners_;
            bdr_q.snap_to_pixel = snap_to_pixel_;
            scene.paint_quad(bdr_q);
        }
    }

    if (clip_children_) {
        scene.push_clip(bounds, corners_);
    }

    PaintContext child_cx = cx;
    child_cx.offset = cx.offset - scroll_offset_;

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
