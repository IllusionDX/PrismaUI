#pragma once

#include <algorithm>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/ui/app.h"
#include "prismaui/ui/element.h"

namespace prismaui {

/// Mechanical portal / deferred overlay primitive.
/// Escapes ancestor `overflow_hidden` / scroll clips and renders + hit-tests in a top-level overlay pass
/// ordered by `priority` (higher priority paints and intercepts hit-tests on top of lower priority).
class DeferredElement final : public Element {
public:
    DeferredElement(ElementPtr child, int priority = 1)
        : child_(std::move(child)), priority_(priority) {}

    DeferredElement(Vec2 screen_anchor, ElementPtr child, int priority = 1)
        : child_(std::move(child)), priority_(priority), explicit_anchor_(true), anchor_pos_(screen_anchor) {}

    DeferredElement(DeferredElement&&) noexcept = default;
    DeferredElement& operator=(DeferredElement&&) noexcept = default;

    DeferredElement& priority(int p) & { priority_ = p; return *this; }
    DeferredElement&& priority(int p) && { priority_ = p; return std::move(*this); }

    DeferredElement& offset(Vec2 off) & { extra_offset_ = off; return *this; }
    DeferredElement&& offset(Vec2 off) && { extra_offset_ = off; return std::move(*this); }

    DeferredElement& anchor(Vec2 screen_pos) & {
        explicit_anchor_ = true;
        anchor_pos_ = screen_pos;
        return *this;
    }
    DeferredElement&& anchor(Vec2 screen_pos) && {
        explicit_anchor_ = true;
        anchor_pos_ = screen_pos;
        return std::move(*this);
    }

    DeferredElement& clamp_to_viewport(bool enabled = true, float margin_dip = 4.0f) & {
        clamp_to_viewport_ = enabled;
        clamp_margin_ = margin_dip;
        return *this;
    }
    DeferredElement&& clamp_to_viewport(bool enabled = true, float margin_dip = 4.0f) && {
        clamp_to_viewport_ = enabled;
        clamp_margin_ = margin_dip;
        return std::move(*this);
    }

    ElementPtr into_any() && {
        return make_element<DeferredElement>(std::move(*this));
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<DeferredElement>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override {
        FlexStyle anchor_style{};
        anchor_style.absolute = true;
        anchor_style.width = Length::px(0.0f);
        anchor_style.height = Length::px(0.0f);
        return cx.tree.add_node(anchor_style, parent);
    }

    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override {
        if (!child_) return;

        Size vp = window.viewport_size();
        if (!cx.viewport_rect.empty()) {
            vp = {cx.viewport_rect.w, cx.viewport_rect.h};
        }
        if (vp.width <= 0.0f) vp.width = std::max(1.0f, cx.clip_rect.right());
        if (vp.height <= 0.0f) vp.height = std::max(1.0f, cx.clip_rect.bottom());

        overlay_tree_.clear();
        overlay_tree_.set_root_font_size(window.root_font_size());
        FlexStyle root_style{};
        root_style.direction = FlexDirection::Column;
        root_style.align_items = AlignItems::Start;
        root_style.width = Length::px(vp.width);
        root_style.height = Length::px(vp.height);
        LayoutNodeId root_node = overlay_tree_.add_node(root_style, kInvalidLayoutNode);

        LayoutContext olcx{overlay_tree_, cx.glyphs, cx.dpi_scale, window.image_cache(), window.root_font_size()};
        child_node_ = child_->request_layout(root_node, olcx);
        overlay_tree_.compute(root_node, vp);

        const Rect raw = overlay_tree_.bounds(child_node_);
        const FlexStyle& cs = overlay_tree_.style(child_node_);
        Vec2 base_origin = explicit_anchor_ ? anchor_pos_ : Vec2{bounds.x, bounds.y};
        base_origin = base_origin + extra_offset_;

        if (cs.absolute) {
            placed_bounds_ = {raw.x + (explicit_anchor_ ? anchor_pos_.x : 0.0f) + extra_offset_.x,
                              raw.y + (explicit_anchor_ ? anchor_pos_.y : 0.0f) + extra_offset_.y,
                              raw.w, raw.h};
        } else {
            placed_bounds_ = {base_origin.x + raw.x, base_origin.y + raw.y, raw.w, raw.h};
        }

        if (clamp_to_viewport_ && vp.width > 0.0f && vp.height > 0.0f) {
            const float pad = std::max(0.0f, clamp_margin_);
            placed_bounds_.w = std::min(placed_bounds_.w, std::max(0.0f, vp.width - pad * 2.0f));
            placed_bounds_.h = std::min(placed_bounds_.h, std::max(0.0f, vp.height - pad * 2.0f));
            if (placed_bounds_.right() > vp.width - pad) {
                placed_bounds_.x = std::max(pad, vp.width - placed_bounds_.w - pad);
            }
            if (placed_bounds_.bottom() > vp.height - pad) {
                placed_bounds_.y = std::max(pad, vp.height - placed_bounds_.h - pad);
            }
            if (placed_bounds_.x < pad) placed_bounds_.x = pad;
            if (placed_bounds_.y < pad) placed_bounds_.y = pad;
        }

        tree_shift_ = {placed_bounds_.x - raw.x, placed_bounds_.y - raw.y};
        const Rect full_vp_clip{0.0f, 0.0f, vp.width, vp.height};
        const uint64_t inherited_parent_hb = cx.parent_hitbox_id;

        if (cx.deferred_queue) {
            executed_inline_ = false;
            // Snapshot ancestor stacks by value because deferred overlays flush after the base UI
            // tree has unwound its borrowed DFS stack buffers.
            std::vector<KeyContext> inherited_ctx_stack = cx.context_stack.to_vector();
            std::vector<GroupScopeEntry> inherited_group_stack = cx.group_stack.to_vector();

            auto run_prepaint = [this,
                                 full_vp_clip,
                                 inherited_parent_hb,
                                 ctx_buf = std::move(inherited_ctx_stack),
                                 grp_buf = inherited_group_stack](
                                    Window& w, PrepaintContext& root_cx) mutable {
                const size_t base_ctx_depth = ctx_buf.size();
                const size_t base_grp_depth = grp_buf.size();
                PrepaintContext ocx{
                    overlay_tree_,
                    root_cx.hitboxes,
                    root_cx.mouse_pos,
                    root_cx.captured_id,
                    root_cx.focused_id,
                    root_cx.focus_visible,
                    full_vp_clip,
                    tree_shift_,
                    root_cx.glyphs,
                    root_cx.dpi_scale,
                    inherited_parent_hb,
                    ContextStack<KeyContext>::borrow(ctx_buf),
                    root_cx.deferred_queue,
                    full_vp_clip,
                    ContextStack<GroupScopeEntry>::borrow(grp_buf)
                };
                child_->prepaint(placed_bounds_, w, ocx);
                ctx_buf.resize(base_ctx_depth);
                grp_buf.resize(base_grp_depth);
            };

            auto run_paint = [this, grp_buf = std::move(inherited_group_stack)](
                                 Scene& scene, PaintContext& root_cx) mutable {
                const size_t base_grp_depth = grp_buf.size();
                PaintContext ocx{
                    overlay_tree_,
                    root_cx.gpu,
                    root_cx.dpi_scale,
                    root_cx.mouse_pos,
                    root_cx.dt,
                    root_cx.transitions,
                    root_cx.glyphs,
                    tree_shift_,
                    root_cx.hitboxes,
                    root_cx.deferred_queue,
                    root_cx.active_drop_target_id,
                    root_cx.vectors,
                    root_cx.images,
                    ContextStack<GroupScopeEntry>::borrow(grp_buf)
                };
                child_->paint(placed_bounds_, scene, ocx);
                grp_buf.resize(base_grp_depth);
            };

            cx.deferred_queue->enqueue(priority_, std::move(run_prepaint), std::move(run_paint));
        } else {
            executed_inline_ = true;
            const size_t saved_ctx_depth = cx.context_stack.size();
            const size_t saved_grp_depth = cx.group_stack.size();
            struct InlinePrepaintGuard {
                PrepaintContext& cx;
                size_t ctx_depth;
                size_t grp_depth;
                ~InlinePrepaintGuard() noexcept {
                    cx.context_stack.truncate(ctx_depth);
                    cx.group_stack.truncate(grp_depth);
                }
            } guard{cx, saved_ctx_depth, saved_grp_depth};

            PrepaintContext ocx{
                overlay_tree_,
                cx.hitboxes,
                cx.mouse_pos,
                cx.captured_id,
                cx.focused_id,
                cx.focus_visible,
                full_vp_clip,
                tree_shift_,
                cx.glyphs,
                cx.dpi_scale,
                inherited_parent_hb,
                cx.context_stack.borrow(),
                cx.deferred_queue,
                full_vp_clip,
                cx.group_stack.borrow()
            };
            child_->prepaint(placed_bounds_, window, ocx);
        }
    }

    void paint(Rect /*bounds*/, Scene& scene, PaintContext& cx) override {
        if (!child_ || !executed_inline_) return;
        const size_t saved_grp_depth = cx.group_stack.size();
        struct InlinePaintGuard {
            PaintContext& cx;
            size_t grp_depth;
            ~InlinePaintGuard() noexcept {
                cx.group_stack.truncate(grp_depth);
            }
        } guard{cx, saved_grp_depth};

        PaintContext ocx{
            overlay_tree_,
            cx.gpu,
            cx.dpi_scale,
            cx.mouse_pos,
            cx.dt,
            cx.transitions,
            cx.glyphs,
            tree_shift_,
            cx.hitboxes,
            cx.deferred_queue,
            cx.active_drop_target_id,
            cx.vectors,
            cx.images,
            cx.group_stack.borrow()
        };
        child_->paint(placed_bounds_, scene, ocx);
    }

private:
    ElementPtr child_;
    int priority_ = 1;
    bool explicit_anchor_ = false;
    Vec2 anchor_pos_{};
    Vec2 extra_offset_{};
    bool clamp_to_viewport_ = false;
    float clamp_margin_ = 4.0f;

    LayoutTree overlay_tree_{};
    LayoutNodeId child_node_ = kInvalidLayoutNode;
    Rect placed_bounds_{};
    Vec2 tree_shift_{};
    bool executed_inline_ = false;
};

inline DeferredElement deferred(ElementPtr child, int priority = 1) {
    return DeferredElement(std::move(child), priority);
}

template <typename TElement,
          std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
inline DeferredElement deferred(TElement&& child, int priority = 1) {
    return DeferredElement(
        make_element<std::decay_t<TElement>>(std::forward<TElement>(child)),
        priority);
}

inline DeferredElement anchored(Vec2 screen_pos, ElementPtr child, int priority = 1) {
    return DeferredElement(screen_pos, std::move(child), priority);
}

template <typename TElement,
          std::enable_if_t<std::is_base_of_v<Element, std::decay_t<TElement>>, int> = 0>
inline DeferredElement anchored(Vec2 screen_pos, TElement&& child, int priority = 1) {
    return DeferredElement(
        screen_pos,
        make_element<std::decay_t<TElement>>(std::forward<TElement>(child)),
        priority);
}

} // namespace prismaui
