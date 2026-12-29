#include "prismaui/ui/styled_text.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include "prismaui/input/actions.h"
#include "prismaui/ui/app.h"

namespace prismaui {

LayoutNodeId StyledText::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    if (bound_buffer_) {
        content_ = bound_buffer_->text();
    }
    FlexStyle style{};
    style.flex_shrink = 0.0f;
    if (cx.glyphs) {
        cached_layout_ = cx.glyphs->layout_styled_text_shared(
            content_, base_font_, base_color_, highlights_, cx.dpi_scale, max_width_, elide_);
        const Size sz = cached_layout_ ? cached_layout_->size : Size{};
        style.width = Length::px(std::ceil(sz.width));
        style.height = Length::px(std::ceil(sz.height));
    } else {
        cached_layout_.reset();
        style.width = Length::px(static_cast<float>(content_.size()) * base_font_.size_px * 0.55f);
        style.height = Length::px(std::ceil(base_font_.size_px * 1.3f));
    }
    layout_id_ = cx.tree.add_node(style, parent);
    return layout_id_;
}

void StyledText::prepaint(Rect bounds, Window& /*window*/, PrepaintContext& /*cx*/) {
    if (bound_buffer_) {
        if (cached_layout_) {
            bound_buffer_->bind_layout(cached_layout_, {bounds.x, bounds.y});
        } else {
            bound_buffer_->clear_layout();
        }
        if (auto sel = bound_buffer_->selected_text_range(true)) {
            if (!sel->range.empty()) {
                selection_range_ = sel->range;
            } else {
                selection_range_.reset();
            }
            if (show_bound_caret_) {
                caret_byte_ = sel->head();
            }
        }
        marked_range_ = bound_buffer_->marked_text_range();
    }
}

void StyledText::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    if (!cx.glyphs || !cached_layout_) return;
    const TextLayout& layout = *cached_layout_;

    const float safe_dpi = std::max(0.5f, cx.dpi_scale);
    const float ox = std::round(bounds.x * safe_dpi) / safe_dpi;
    const float oy = std::round(bounds.y * safe_dpi) / safe_dpi;

    // 1. Span background highlight boxes
    for (const auto& bg : layout.background_quads) {
        if (bg.color.is_transparent()) continue;
        QuadPrimitive q{};
        q.bounds = {ox + bg.bounds.x, oy + bg.bounds.y, bg.bounds.w, bg.bounds.h};
        q.background = bg.color;
        q.background_end = bg.color;
        q.corner_radii = bg.corners;
        scene.paint_quad(q);
    }

    // 2. Selection highlight rectangles
    if (selection_range_.has_value() && !selection_range_->empty() && !selection_color_.is_transparent()) {
        std::vector<Rect> sel_rects = layout.rects_for_range(
            selection_range_->min(), selection_range_->max());
        for (const auto& sr : sel_rects) {
            QuadPrimitive q{};
            q.bounds = {ox + sr.x, oy + sr.y, sr.w, sr.h};
            q.background = selection_color_;
            q.background_end = selection_color_;
            scene.paint_quad(q);
        }
    }

    // 3. Shaped glyphs (preserving color glyph RGBA while tinting monochrome runs per span)
    for (const auto& g : layout.glyphs) {
        const Color run_col = g.has_custom_color ? g.color : base_color_;
        if (run_col.is_transparent()) continue;
        TextureHandle atlas = cx.glyphs->atlas_texture(g.page_index);
        if (!atlas.valid()) continue;
        Rect r{ox + g.bounds.x, oy + g.bounds.y, g.bounds.w, g.bounds.h};
        Color tint = g.is_color ? Color{1.0f, 1.0f, 1.0f, run_col.a} : run_col;
        scene.paint_texture(r, atlas, g.uv_rect, /*nearest_filter=*/true, tint);
    }

    // 4. Span underlines and strikethroughs
    for (const auto& dec : layout.styled_decorations) {
        const Color dcol = dec.has_custom_color ? dec.color : base_color_;
        if (dcol.is_transparent()) continue;
        QuadPrimitive q{};
        q.bounds = {ox + dec.bounds.x, oy + dec.bounds.y, dec.bounds.w, dec.bounds.h};
        q.background = dcol;
        q.background_end = dcol;
        q.snap_to_pixel = true;
        scene.paint_quad(q);
    }

    // 5. Active uncommitted IME marked composition underline
    if (marked_range_.has_value() && !marked_range_->empty() && !marked_color_.is_transparent()) {
        std::vector<Rect> mrects = layout.rects_for_range(marked_range_->min(), marked_range_->max());
        const float thick = std::max(1.5f, std::round(base_font_.size_px * 0.11f));
        for (const auto& mr : mrects) {
            QuadPrimitive q{};
            q.bounds = {ox + mr.x, oy + mr.bottom() - thick, mr.w, thick};
            q.background = marked_color_;
            q.background_end = marked_color_;
            q.snap_to_pixel = true;
            scene.paint_quad(q);
        }
    }

    // 6. Active caret quad
    if (caret_byte_.has_value() && !caret_color_.is_transparent()) {
        Rect cr = layout.caret_rect_for_index(*caret_byte_, caret_thickness_);
        QuadPrimitive q{};
        q.bounds = {ox + cr.x, oy + cr.y, cr.w, cr.h};
        q.background = caret_color_;
        q.background_end = caret_color_;
        q.snap_to_pixel = true;
        scene.paint_quad(q);
    }
}

LayoutNodeId InteractiveText::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    return styled_.request_layout(parent, cx);
}

void InteractiveText::prepaint(Rect bounds, Window& window, PrepaintContext& cx) {
    const uint64_t eff_id = (id_ != 0) ? id_ : cx.hitboxes.allocate_auto_id();
    const bool is_focused = (eff_id != 0 && eff_id == cx.focused_id);

    if (editor_buffer_) {
        styled_.show_bound_caret_ = is_focused;
    }
    styled_.prepaint(bounds, window, cx);

    if (input_handler_ && eff_id != 0) {
        window.register_text_input_handler(eff_id, input_handler_);
    }

    const Rect visible = cx.clip_rect.empty() ? bounds : bounds.intersect(cx.clip_rect);
    if (visible.empty()) return;

    struct SharedInteractiveState {
        uint64_t hitbox_id = 0;
        Rect text_bounds{};
        std::shared_ptr<const TextLayout> layout;
        std::vector<TextRange> click_ranges;
        InteractiveRangeClickHandler on_range_click;
        std::vector<LinkEntry> links;
        InteractiveCharHoverHandler on_char_hover;
        InteractiveTextMouseDownHandler on_text_down;
        InteractiveTextMouseMoveHandler on_text_move;
        InteractiveTextMouseUpHandler on_text_up;
        TextBufferInputHandler* editor_buffer = nullptr;
        bool enable_editor = false;
        Window* win_ptr = nullptr;
        std::optional<size_t> last_hovered_char{};

        const TextLayout& layout_ref() const noexcept {
            return layout ? *layout : empty_text_layout();
        }
    };

    auto state = std::make_shared<SharedInteractiveState>();
    state->hitbox_id = eff_id;
    state->text_bounds = bounds;
    state->layout = styled_.cached_layout_;
    state->click_ranges = click_ranges_;
    state->on_range_click = on_range_click_;
    state->links = links_;
    state->on_char_hover = on_char_hover_;
    state->on_text_down = on_text_down_;
    state->on_text_move = on_text_move_;
    state->on_text_up = on_text_up_;
    state->editor_buffer = editor_buffer_;
    state->enable_editor = enable_editor_interactions_;
    state->win_ptr = &window;

    // Determine dynamic cursor: switch to `CursorKind::Hand` when hovering directly over a clickable range.
    CursorKind resolved_cursor = base_cursor_;
    if (visible.contains(cx.mouse_pos)) {
        const Vec2 local_mouse{cx.mouse_pos.x - bounds.x, cx.mouse_pos.y - bounds.y};
        if (auto hit_idx = state->layout_ref().glyph_index_at_point(local_mouse)) {
            for (const auto& lk : state->links) {
                if (lk.range.contains(*hit_idx)) {
                    resolved_cursor = CursorKind::Hand;
                    break;
                }
            }
            if (resolved_cursor != CursorKind::Hand && state->on_range_click) {
                for (const auto& cr : state->click_ranges) {
                    if (cr.contains(*hit_idx)) {
                        resolved_cursor = CursorKind::Hand;
                        break;
                    }
                }
            }
        }
    }

    Hitbox hb{};
    hb.id = eff_id;
    hb.parent_id = cx.parent_hitbox_id;
    hb.bounds = visible;
    hb.cursor = resolved_cursor;
    hb.tab_index = tab_index_;
    hb.tab_stop = tab_stop_ && (tab_index_ >= 0);
    hb.focusable = focusable_ || tab_stop_;
    hb.role = input_handler_ ? Role::TextInput : Role::None;

    const bool has_interactive_cbs =
        !cx.context_stack.empty() ||
        (input_handler_ != nullptr) ||
        static_cast<bool>(state->on_range_click) ||
        !state->links.empty() ||
        static_cast<bool>(state->on_text_down) ||
        static_cast<bool>(state->on_char_hover) ||
        static_cast<bool>(state->on_text_move) ||
        static_cast<bool>(state->on_text_up) ||
        (state->enable_editor && state->editor_buffer != nullptr);

    if (has_interactive_cbs) {
        HitboxCallbacks& cb = hb.ensure_callbacks();
        if (!cx.context_stack.empty()) {
            cb.key_context_chain = cx.context_stack.to_vector();
        }
        cb.text_input_handler = input_handler_;

        if (state->on_range_click || !state->links.empty()) {
            cb.on_click = [state](ClickEvent& ev, Window& w) {
                const Vec2 local_pt{ev.position.x - state->text_bounds.x, ev.position.y - state->text_bounds.y};
                auto hit_idx = state->layout_ref().glyph_index_at_point(local_pt);
                if (!hit_idx.has_value()) return;
                for (const auto& lk : state->links) {
                    if (lk.range.contains(*hit_idx) && lk.on_click) {
                        lk.on_click(ev, w);
                        return;
                    }
                }
                if (state->on_range_click) {
                    for (size_t i = 0; i < state->click_ranges.size(); ++i) {
                        if (state->click_ranges[i].contains(*hit_idx)) {
                            state->on_range_click(i, state->click_ranges[i], ev, w);
                            return;
                        }
                    }
                }
            };
        }

        if (state->on_text_down || (state->enable_editor && state->editor_buffer)) {
            cb.on_mouse_down = [state](MouseDownEvent& ev) {
                if (!state->win_ptr) return;
                const Vec2 local_pt{ev.position.x - state->text_bounds.x, ev.position.y - state->text_bounds.y};
                const size_t idx = state->layout_ref().character_index_for_point(local_pt);
                if (state->enable_editor && state->editor_buffer && ev.button == MouseButton::Left) {
                    if (ev.click_count >= 3) {
                        state->editor_buffer->select_all(*state->win_ptr);
                    } else if (ev.mods.shift) {
                        const size_t anchor = state->editor_buffer->selection().anchor();
                        state->editor_buffer->set_selected_text_range(
                            TextSelection::from_anchor_head(anchor, idx), *state->win_ptr);
                    } else {
                        state->editor_buffer->set_selected_text_range(
                            TextSelection::collapsed(idx), *state->win_ptr);
                    }
                    state->win_ptr->capture_mouse(state->hitbox_id);
                    ev.stop_propagation();
                }
                if (state->on_text_down) {
                    state->on_text_down(idx, ev, *state->win_ptr);
                }
            };
        }

        if (state->on_char_hover || state->on_text_move || (state->enable_editor && state->editor_buffer)) {
            cb.on_mouse_move = [state](MouseMoveEvent& ev) {
                const Vec2 local_pt{ev.position.x - state->text_bounds.x, ev.position.y - state->text_bounds.y};
                if (state->on_char_hover) {
                    auto strict_idx = state->layout_ref().glyph_index_at_point(local_pt);
                    if (strict_idx != state->last_hovered_char) {
                        state->last_hovered_char = strict_idx;
                        state->on_char_hover(strict_idx, ev);
                    }
                }
                const size_t caret_idx = state->layout_ref().character_index_for_point(local_pt);
                if (state->enable_editor && state->editor_buffer && state->win_ptr &&
                    ev.left_down && state->win_ptr->captured_hitbox() == state->hitbox_id) {
                    const size_t anchor = state->editor_buffer->selection().anchor();
                    state->editor_buffer->set_selected_text_range(
                        TextSelection::from_anchor_head(anchor, caret_idx), *state->win_ptr);
                    ev.stop_propagation();
                }
                if (state->on_text_move && state->win_ptr) {
                    state->on_text_move(caret_idx, ev, *state->win_ptr);
                }
            };

            if (state->on_char_hover) {
                cb.on_mouse_leave = [state]() {
                    if (state->last_hovered_char.has_value()) {
                        state->last_hovered_char.reset();
                        MouseMoveEvent leave_ev{};
                        leave_ev.position = {-10000.0f, -10000.0f};
                        state->on_char_hover(std::nullopt, leave_ev);
                    }
                };
            }
        }

        if (state->on_text_up) {
            cb.on_mouse_up = [state](MouseUpEvent& ev) {
                if (!state->win_ptr) return;
                const Vec2 local_pt{ev.position.x - state->text_bounds.x, ev.position.y - state->text_bounds.y};
                const size_t idx = state->layout_ref().character_index_for_point(local_pt);
                state->on_text_up(idx, ev, *state->win_ptr);
            };
        }

        if (state->enable_editor && state->editor_buffer) {
            cb.on_key = [state](KeyEvent& ev, Window& w) {
                if (!ev.pressed || !state->editor_buffer) return;
                const bool primary_mod = ev.mods.ctrl || ev.mods.super;
                if (primary_mod && (ev.key_code == 'A' || ev.key_code == 'a')) {
                    state->editor_buffer->select_all(w);
                    ev.stop_propagation();
                } else if (ev.key_code == key::Backspace) {
                    state->editor_buffer->delete_backward(w);
                    ev.stop_propagation();
                } else if (ev.key_code == key::Delete) {
                    state->editor_buffer->delete_forward(w);
                    ev.stop_propagation();
                } else if (ev.key_code == key::Left) {
                    state->editor_buffer->move_cursor(-1, ev.mods.shift, w);
                    ev.stop_propagation();
                } else if (ev.key_code == key::Right) {
                    state->editor_buffer->move_cursor(1, ev.mods.shift, w);
                    ev.stop_propagation();
                } else if (ev.key_code == key::Home) {
                    state->editor_buffer->move_to_start(ev.mods.shift, w);
                    ev.stop_propagation();
                } else if (ev.key_code == key::End) {
                    state->editor_buffer->move_to_end(ev.mods.shift, w);
                    ev.stop_propagation();
                }
            };
        }
    }

    cx.hitboxes.insert(std::move(hb));
}

void InteractiveText::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    styled_.paint(bounds, scene, cx);
}

} // namespace prismaui
