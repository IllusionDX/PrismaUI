#include "prismaui/ui/div.h"
#include "prismaui/ui/app.h"

namespace prismaui {

LayoutNodeId Div::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    if (!cold_) {
        layout_id_ = cx.tree.add_node(style_, parent);
    } else {
        const float root_em = (cx.root_font_size > 0.0f) ? cx.root_font_size : cx.tree.root_font_size();
        FlexStyle eff_style = style_;
        const DivColdData& cd = *cold_;

        if (cd.min_w_rem.has_value()) eff_style.min_width = *cd.min_w_rem * root_em;
        if (cd.min_h_rem.has_value()) eff_style.min_height = *cd.min_h_rem * root_em;
        if (cd.max_w_rem.has_value()) eff_style.max_width = *cd.max_w_rem * root_em;
        if (cd.max_h_rem.has_value()) eff_style.max_height = *cd.max_h_rem * root_em;

        if (cd.gap_rem.has_value())     eff_style.gap = *cd.gap_rem * root_em;
        if (cd.row_gap_rem.has_value()) eff_style.row_gap = *cd.row_gap_rem * root_em;
        if (cd.col_gap_rem.has_value()) eff_style.column_gap = *cd.col_gap_rem * root_em;

        if (cd.pad_rem_mask != 0) {
            if (cd.pad_rem_mask & 0x1u) eff_style.padding.left = cd.pad_rem.left * root_em;
            if (cd.pad_rem_mask & 0x2u) eff_style.padding.top = cd.pad_rem.top * root_em;
            if (cd.pad_rem_mask & 0x4u) eff_style.padding.right = cd.pad_rem.right * root_em;
            if (cd.pad_rem_mask & 0x8u) eff_style.padding.bottom = cd.pad_rem.bottom * root_em;
        }
        if (cd.margin_rem_mask != 0) {
            if (cd.margin_rem_mask & 0x1u) eff_style.margin.left = cd.margin_rem.left * root_em;
            if (cd.margin_rem_mask & 0x2u) eff_style.margin.top = cd.margin_rem.top * root_em;
            if (cd.margin_rem_mask & 0x4u) eff_style.margin.right = cd.margin_rem.right * root_em;
            if (cd.margin_rem_mask & 0x8u) eff_style.margin.bottom = cd.margin_rem.bottom * root_em;
        }

        if (cd.rounded_rem.has_value()) {
            cold_->effective_corners = Corners::all(std::max(0.0f, *cd.rounded_rem * root_em));
        }

        layout_id_ = cx.tree.add_node(
            eff_style, parent, cd.grid_template_columns, cd.grid_template_rows);
    }

    child_layout_ids_.clear();
    child_layout_ids_.reserve(children_.size());
    for (auto& ch : children_) {
        child_layout_ids_.push_back(ch->request_layout(layout_id_, cx));
    }
    return layout_id_;
}

void Div::prepaint(Rect bounds, Window& window, PrepaintContext& cx) {
    const DivColdData* cd = cold_.get();
    if (cd) {
        if (cd->on_layout) {
            cd->on_layout(bounds, cx.tree.content_height(layout_id_));
        }
        if (cd->on_layout_2d) {
            cd->on_layout_2d(bounds, cx.tree.content_size(layout_id_));
        }
    }

    Rect visible = cx.clip_rect.empty() ? bounds : bounds.intersect(cx.clip_rect);
    is_hovered_ = !visible.empty() && visible.contains(cx.mouse_pos);

    const bool cd_has_hitbox_payload = (cd != nullptr) && (
        !cd->aria_label.empty() ||
        !cd->key_context.empty() ||
        (cd->text_input_handler != nullptr) ||
        static_cast<bool>(cd->on_click) ||
        static_cast<bool>(cd->on_key_capture) ||
        static_cast<bool>(cd->on_key) ||
        static_cast<bool>(cd->on_text_input) ||
        static_cast<bool>(cd->on_ime_composition) ||
        static_cast<bool>(cd->on_focus) ||
        static_cast<bool>(cd->on_blur) ||
        static_cast<bool>(cd->on_dismiss) ||
        static_cast<bool>(cd->on_mouse_down_capture) ||
        static_cast<bool>(cd->on_mouse_down) ||
        static_cast<bool>(cd->on_mouse_move) ||
        static_cast<bool>(cd->on_mouse_up) ||
        static_cast<bool>(cd->on_mouse_wheel_capture) ||
        static_cast<bool>(cd->on_mouse_wheel) ||
        static_cast<bool>(cd->on_pointer) ||
        static_cast<bool>(cd->on_mouse_enter) ||
        static_cast<bool>(cd->on_mouse_leave) ||
        static_cast<bool>(cd->on_drag) ||
        static_cast<bool>(cd->on_drag_over) ||
        static_cast<bool>(cd->on_drop));

    const bool has_handlers = (cd != nullptr) && (
        cd_has_hitbox_payload ||
        (cd->group_name_id != 0) ||
        (cd->cursor != CursorKind::Default) ||
        cd->tab_stop || cd->focusable ||
        (cd->role != Role::None) ||
        (cd->window_control != WindowControlArea::None) ||
        cd->hover_style.any() ||
        cd->drag_over_style.any() ||
        cd->explicit_behavior);

    const bool should_emit_hitbox = (id_ != 0) || has_handlers;
    effective_id_ = id_;
    if (should_emit_hitbox && effective_id_ == 0) {
        effective_id_ = cx.hitboxes.allocate_auto_id();
    } else if (effective_id_ == 0 && cd != nullptr &&
               cd->transition_mode != TransitionMode::None && any_group_hover_rules()) {
        effective_id_ = cx.hitboxes.allocate_auto_id();
    }

    is_focused_ = (effective_id_ != 0 && effective_id_ == cx.focused_id && cx.focus_visible);

    const uint64_t saved_parent_hb = cx.parent_hitbox_id;
    const Rect saved_clip_rect = cx.clip_rect;
    const Vec2 saved_offset = cx.offset;
    const size_t saved_ctx_depth = cx.context_stack.size();
    const size_t saved_group_depth = cx.group_stack.size();
    struct PrepaintScopeGuard {
        PrepaintContext& cx;
        uint64_t parent_hb;
        Rect clip;
        Vec2 offset;
        size_t ctx_depth;
        size_t group_depth;
        ~PrepaintScopeGuard() noexcept {
            cx.parent_hitbox_id = parent_hb;
            cx.clip_rect = clip;
            cx.offset = offset;
            cx.context_stack.truncate(ctx_depth);
            cx.group_stack.truncate(group_depth);
        }
    } restore_guard{cx, saved_parent_hb, saved_clip_rect, saved_offset, saved_ctx_depth, saved_group_depth};

    if (cd && !cd->key_context.empty()) {
        cx.context_stack.push_back(cd->key_context);
    }

    if (should_emit_hitbox && !visible.empty()) {
        Hitbox hb{};
        hb.id = effective_id_;
        hb.parent_id = saved_parent_hb;
        hb.bounds = visible;
        if (cd) {
            hb.cursor = cd->cursor;
            if (cd->explicit_behavior) {
                hb.behavior = cd->hitbox_behavior;
            } else if (style_.absolute && (static_cast<bool>(cd->on_dismiss) || static_cast<bool>(cd->on_mouse_down))) {
                hb.behavior = HitboxBehavior::BlockMouse;
            } else {
                hb.behavior = HitboxBehavior::Normal;
            }
            hb.role = cd->role;
            hb.window_control = cd->window_control;
            hb.tab_index = cd->tab_index;
            hb.tab_stop = cd->tab_stop && (cd->tab_index >= 0);
            hb.focusable = cd->focusable || cd->tab_stop;
            if (cd->text_input_handler != nullptr && effective_id_ != 0) {
                window.register_text_input_handler(effective_id_, cd->text_input_handler);
            }
        } else {
            hb.behavior = HitboxBehavior::Normal;
        }

        if (cd_has_hitbox_payload || !cx.context_stack.empty()) {
            HitboxCallbacks& cb = hb.ensure_callbacks();
            if (cd_has_hitbox_payload) {
                cb.aria_label = cd->aria_label;
                cb.key_context = cd->key_context;
                cb.text_input_handler = cd->text_input_handler;
                cb.on_mouse_down_capture = cd->on_mouse_down_capture;
                cb.on_mouse_down = cd->on_mouse_down;
                cb.on_mouse_move = cd->on_mouse_move;
                cb.on_mouse_up = cd->on_mouse_up;
                cb.on_mouse_wheel_capture = cd->on_mouse_wheel_capture;
                cb.on_mouse_wheel = cd->on_mouse_wheel;
                cb.on_pointer = cd->on_pointer;
                cb.on_click = cd->on_click;
                cb.on_key_capture = cd->on_key_capture;
                cb.on_key = cd->on_key;
                cb.on_text_input = cd->on_text_input;
                cb.on_ime_composition = cd->on_ime_composition;
                cb.on_focus = cd->on_focus;
                cb.on_blur = cd->on_blur;
                cb.on_dismiss = cd->on_dismiss;
                cb.on_mouse_enter = cd->on_mouse_enter;
                cb.on_mouse_leave = cd->on_mouse_leave;
                cb.on_drag = cd->on_drag;
                cb.on_drag_over = cd->on_drag_over;
                cb.on_drop = cd->on_drop;
            }
            if (!cx.context_stack.empty()) {
                cb.key_context_chain = cx.context_stack.to_vector();
            }
        }

        cx.hitboxes.insert(std::move(hb));
        cx.parent_hitbox_id = effective_id_;
    }

    if (cd && cd->group_name_id != 0 && effective_id_ != 0) {
        cx.group_stack.push_back({cd->group_name_id, effective_id_});
    }

    if (clip_children_) {
        cx.clip_rect = visible;
    }
    cx.offset = saved_offset - scroll_offset_;

    if (!clip_children_ || !visible.empty()) {
        const Vec2 child_off = cx.offset;
        for (size_t i = 0; i < children_.size(); ++i) {
            Rect cb = cx.tree.bounds(child_layout_ids_[i]);
            cb.x += child_off.x;
            cb.y += child_off.y;
            children_[i]->prepaint(cb, window, cx);
        }
    }
}

void Div::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    const DivColdData* cd = cold_.get();
    const Corners eff_corners = (cd && cd->rounded_rem.has_value()) ? cd->effective_corners : corners_;
    const bool hovered = (cx.hitboxes && effective_id_ != 0)
                             ? cx.hitboxes->is_hovered(effective_id_)
                             : is_hovered_;
    const bool drag_targeted = (effective_id_ != 0 && effective_id_ == cx.active_drop_target_id);

    GradientDirection eff_gradient = gradient_;
    Color target_bg = bg_;
    Color target_bg_end = (gradient_ != GradientDirection::None) ? bg_end_ : bg_;
    Color target_border = border_color_;
    float target_opacity = opacity_;
    float effective_bw = border_width_;
    Edges effective_bws = cd ? cd->border_widths : Edges{};

    if (cd) {
        // Apply ancestor `group_hover` overrides first, followed by direct element `hover` overrides.
        for (const auto& rule : cd->group_hover_rules) {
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
            if (cd->hover_style.has_bg) {
                target_bg = cd->hover_style.bg_color;
                target_bg_end = cd->hover_style.bg_color;
                eff_gradient = GradientDirection::None;
            }
            if (cd->hover_style.has_border) {
                target_border = cd->hover_style.border_col;
            }
            if (cd->hover_style.has_opacity) {
                target_opacity = cd->hover_style.opacity_val;
            }
        }

        if (drag_targeted) {
            if (cd->drag_over_style.has_bg) {
                target_bg = cd->drag_over_style.bg_color;
                target_bg_end = cd->drag_over_style.bg_color;
                eff_gradient = GradientDirection::None;
            }
            if (cd->drag_over_style.has_border) {
                target_border = cd->drag_over_style.border_col;
                effective_bw = std::max(effective_bw, 2.0f);
                effective_bws = {};
            }
        }

        if (is_focused_ && (cd->tab_stop || cd->focusable)) {
            target_border = rgb(0x6BA4FF);
            effective_bw = std::max(effective_bw, 2.0f);
            effective_bws = {};
        }

        if (cd->transition_mode != TransitionMode::None && effective_id_ != 0 && cx.transitions) {
            const uint64_t kBgKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 1ull;
            const uint64_t kEndKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 2ull;
            const uint64_t kBorderKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 3ull;
            const uint64_t kOpacityKey = effective_id_ * 0x9E3779B97F4A7C15ull ^ 4ull;
            auto step_col = [&](uint64_t key, Color col) -> Color {
                if (cd->transition_mode == TransitionMode::ExpDamp && cd->transition_speed > 0.0f) {
                    return cx.transitions->damp_color(key, col, cd->transition_speed, cx.dt);
                }
                if (cd->transition_mode == TransitionMode::EasingTween) {
                    return cx.transitions->tween_color(key, col, cd->transition_duration, cd->transition_curve, cx.dt);
                }
                if (cd->transition_mode == TransitionMode::Spring) {
                    return cx.transitions->spring_color(key, col, cd->transition_spring_cfg, cx.dt);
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
            if (cd->transition_mode == TransitionMode::ExpDamp && cd->transition_speed > 0.0f) {
                target_opacity = std::clamp(cx.transitions->damp_float(kOpacityKey, target_opacity, cd->transition_speed, cx.dt), 0.0f, 1.0f);
            } else if (cd->transition_mode == TransitionMode::EasingTween) {
                target_opacity = std::clamp(cx.transitions->tween_float(kOpacityKey, target_opacity, cd->transition_duration, cd->transition_curve, cx.dt), 0.0f, 1.0f);
            } else if (cd->transition_mode == TransitionMode::Spring) {
                target_opacity = std::clamp(cx.transitions->spring_float(kOpacityKey, target_opacity, cd->transition_spring_cfg, cx.dt), 0.0f, 1.0f);
            }
        }
    }

    const bool pushed_xf = cd && (cd->has_transform || cd->has_rotation);
    if (pushed_xf) {
        Affine2D xf = cd->has_transform ? cd->local_transform : Affine2D::identity();
        if (cd->has_rotation) {
            const Vec2 center{bounds.x + bounds.w * 0.5f, bounds.y + bounds.h * 0.5f};
            xf = xf.then(Affine2D::rotation_around(cd->rotation_rad, center));
        }
        scene.push_transform(xf);
    }

    const bool pushed_layer = cd && cd->use_compositing_layer && (cd->layer_opacity < 1.0f);
    if (pushed_layer) {
        scene.push_layer(cd->layer_opacity, bounds);
    }

    target_bg = target_bg.mul_alpha(target_opacity);
    target_bg_end = target_bg_end.mul_alpha(target_opacity);
    target_border = target_border.mul_alpha(target_opacity);

    if (cd && cd->shadow.is_visible() && !cd->shadow.inset) {
        ShadowPrimitive sp{};
        sp.bounds = bounds;
        sp.corner_radii = eff_corners;
        sp.shadow = cd->shadow;
        sp.shadow.color = sp.shadow.color.mul_alpha(target_opacity);
        scene.paint_shadow(sp);
    }

    const bool has_any_border = (effective_bw > 0.0f || effective_bws.any_positive()) && !target_border.is_transparent();
    const bool has_any_bg = !target_bg.is_transparent() || !target_bg_end.is_transparent();
    const bool has_any_inset = cd && ((cd->shadow.is_visible() && cd->shadow.inset) || cd->inset_shadow.is_visible());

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
            if (cd->shadow.is_visible() && cd->shadow.inset) {
                ShadowPrimitive sp{};
                sp.bounds = pad_box;
                sp.corner_radii = pad_corners;
                sp.shadow = cd->shadow;
                sp.shadow.color = sp.shadow.color.mul_alpha(target_opacity);
                scene.paint_shadow(sp);
            }
            if (cd->inset_shadow.is_visible()) {
                ShadowPrimitive sp{};
                sp.bounds = pad_box;
                sp.corner_radii = pad_corners;
                sp.shadow = cd->inset_shadow;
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

    if (!children_.empty()) {
        if (clip_children_) {
            scene.push_clip(bounds, eff_corners);
        }

        const Vec2 saved_offset = cx.offset;
        const size_t saved_group_depth = cx.group_stack.size();
        struct PaintScopeGuard {
            PaintContext& cx;
            Vec2 offset;
            size_t group_depth;
            ~PaintScopeGuard() noexcept {
                cx.offset = offset;
                cx.group_stack.truncate(group_depth);
            }
        } restore_guard{cx, saved_offset, saved_group_depth};

        cx.offset = saved_offset - scroll_offset_;
        if (cd && cd->group_name_id != 0 && effective_id_ != 0) {
            cx.group_stack.push_back({cd->group_name_id, effective_id_});
        }

        const Vec2 child_off = cx.offset;
        for (size_t i = 0; i < children_.size(); ++i) {
            Rect cb = cx.tree.bounds(child_layout_ids_[i]);
            cb.x += child_off.x;
            cb.y += child_off.y;
            if (clip_children_ && !pushed_xf &&
                (cb.bottom() < bounds.y || cb.y > bounds.bottom() ||
                 cb.right() < bounds.x || cb.x > bounds.right())) {
                continue;
            }
            children_[i]->paint(cb, scene, cx);
        }

        if (clip_children_) {
            scene.pop_clip();
        }
    }

    if (pushed_layer) {
        scene.pop_layer();
    }
    if (pushed_xf) {
        scene.pop_transform();
    }
}

} // namespace prismaui
