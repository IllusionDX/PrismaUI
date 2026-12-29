#include "prismaui/ui/retained_view.h"

#include <cmath>
#include "prismaui/ui/app.h"

namespace prismaui {

void RetainedView::invalidate_paint() {
    if (registry_ && view_id_ != 0) {
        registry_->mark_paint_dirty(view_id_);
    }
}

void RetainedView::invalidate_subtree() {
    if (registry_ && view_id_ != 0) {
        registry_->mark_subtree_dirty(view_id_);
    }
}

uint32_t RetainedView::render_count() const noexcept {
    if (!registry_ || view_id_ == 0) return 0;
    const auto* rec = registry_->find_record(view_id_);
    return rec ? rec->render_count : 0;
}

uint32_t RetainedView::layout_count() const noexcept {
    if (!registry_ || view_id_ == 0) return 0;
    const auto* rec = registry_->find_record(view_id_);
    return rec ? rec->layout_count : 0;
}

uint32_t RetainedView::paint_count() const noexcept {
    if (!registry_ || view_id_ == 0) return 0;
    const auto* rec = registry_->find_record(view_id_);
    return rec ? rec->paint_count : 0;
}

ViewRegistry::ViewRecord* ViewRegistry::find_record(uint64_t id, uint32_t generation) {
    auto it = records_.find(id);
    if (it == records_.end()) return nullptr;
    if (generation != 0 && it->second.generation != generation) return nullptr;
    return &it->second;
}

const ViewRegistry::ViewRecord* ViewRegistry::find_record(uint64_t id, uint32_t generation) const {
    auto it = records_.find(id);
    if (it == records_.end()) return nullptr;
    if (generation != 0 && it->second.generation != generation) return nullptr;
    return &it->second;
}

void ViewRegistry::mark_paint_dirty(uint64_t id) {
    auto it = records_.find(id);
    if (it == records_.end()) return;
    it->second.dirty_flags |= ViewDirty_Paint;
    if (on_dirty_) on_dirty_();
}

void ViewRegistry::mark_subtree_dirty(uint64_t id) {
    auto it = records_.find(id);
    if (it == records_.end()) return;
    it->second.dirty_flags |= (ViewDirty_Subtree | ViewDirty_Paint);
    it->second.layout_valid = false;
    it->second.hitboxes_valid = false;
    it->second.scene_valid = false;
    if (on_dirty_) on_dirty_();
}

void ViewRegistry::mark_all_dirty() {
    for (auto& kv : records_) {
        kv.second.dirty_flags |= (ViewDirty_Subtree | ViewDirty_Paint);
        kv.second.layout_valid = false;
        kv.second.hitboxes_valid = false;
        kv.second.scene_valid = false;
    }
}

void ViewRegistry::clear() {
    for (auto& kv : records_) {
        if (kv.second.instance) {
            kv.second.instance->registry_ = nullptr;
            kv.second.instance->view_id_ = 0;
        }
    }
    records_.clear();
}

namespace {

void ensure_subtree_built(ViewRegistry::ViewRecord& rec, Window& window) {
    if ((rec.dirty_flags & ViewDirty_Subtree) != 0 || !rec.cached_root) {
        rec.cached_root.reset();
        rec.subtree_arena.reset();
        window.state_store().push_touch_recorder(&rec.owned_state_ids);
        {
            detail::ScopedBuildContext subtree_scope(&rec.subtree_arena, window.image_cache(), false);
            rec.cached_root = rec.instance->render(window);
        }
        window.state_store().pop_touch_recorder(&rec.owned_state_ids);

        ++rec.render_count;
        rec.dirty_flags &= static_cast<uint8_t>(~ViewDirty_Subtree);
        rec.dirty_flags |= ViewDirty_Paint;
        rec.layout_valid = false;
        rec.hitboxes_valid = false;
        rec.scene_valid = false;
    } else if (!rec.owned_state_ids.empty()) {
        // Keep state slots owned by this retained subtree alive while its `render()` is skipped.
        window.state_store().keep_alive(rec.owned_state_ids);
    }
}

} // namespace

LayoutNodeId RetainedViewElement::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    FlexStyle eff_style = style_;
    if (registry_) {
        if (auto* rec = registry_->find_record(view_id_, generation_)) {
            Window* win = registry_->owner_window();
            if (win && rec->instance) {
                const bool needs_auto_w = (eff_style.width.kind == LengthKind::Auto && eff_style.flex_grow <= 0.0f);
                const bool needs_auto_h = (eff_style.height.kind == LengthKind::Auto && eff_style.flex_grow <= 0.0f);
                if (needs_auto_w || needs_auto_h) {
                    const bool was_dirty = ((rec->dirty_flags & ViewDirty_Subtree) != 0 || !rec->cached_root);
                    ensure_subtree_built(*rec, *win);
                    if (was_dirty || std::fabs(cx.dpi_scale - rec->last_dpi_scale) > 0.001f ||
                        std::fabs(cx.root_font_size - rec->last_root_font_size) > 0.001f ||
                        (rec->measured_intrinsic.width <= 0.0f && rec->measured_intrinsic.height <= 0.0f)) {
                        if (rec->cached_root) {
                            LayoutTree measure_tree;
                            measure_tree.set_root_font_size(cx.root_font_size);
                            LayoutContext mcx{measure_tree, cx.glyphs, cx.dpi_scale, cx.images, cx.root_font_size};
                            LayoutNodeId mroot = rec->cached_root->request_layout(kInvalidLayoutNode, mcx);
                            measure_tree.compute(mroot, {1e6f, 1e6f});
                            Rect mb = measure_tree.bounds(mroot);
                            rec->measured_intrinsic = {mb.w, mb.h};
                        }
                    }
                    if (needs_auto_w) eff_style.intrinsic_width = rec->measured_intrinsic.width;
                    if (needs_auto_h) eff_style.intrinsic_height = rec->measured_intrinsic.height;
                }
            }
        }
    }
    layout_id_ = cx.tree.add_node(eff_style, parent);
    return layout_id_;
}

void RetainedViewElement::prepaint(Rect bounds, Window& window, PrepaintContext& cx) {
    if (!registry_) return;
    auto* rec = registry_->find_record(view_id_, generation_);
    if (!rec || !rec->instance) return;

    ensure_subtree_built(*rec, window);
    if (!rec->cached_root) return;

    const float cur_root_em = window.root_font_size();
    const bool size_changed =
        std::fabs(bounds.w - rec->last_allocated_size.width) > 0.01f ||
        std::fabs(bounds.h - rec->last_allocated_size.height) > 0.01f ||
        std::fabs(cx.dpi_scale - rec->last_dpi_scale) > 0.001f ||
        std::fabs(cur_root_em - rec->last_root_font_size) > 0.001f;

    if (!rec->layout_valid || size_changed) {
        rec->local_layout.clear();
        rec->local_layout.set_root_font_size(cur_root_em);
        LayoutContext lcx{rec->local_layout, cx.glyphs, cx.dpi_scale, window.image_cache(), cur_root_em};
        rec->local_root_id = rec->cached_root->request_layout(kInvalidLayoutNode, lcx);
        rec->local_layout.compute(rec->local_root_id, {bounds.w, bounds.h});
        rec->last_allocated_size = {bounds.w, bounds.h};
        rec->last_dpi_scale = cx.dpi_scale;
        rec->last_root_font_size = cur_root_em;
        rec->layout_valid = true;
        rec->hitboxes_valid = false;
        rec->dirty_flags |= ViewDirty_Paint;
        ++rec->layout_count;
    }

    const bool mouse_inside = bounds.contains(cx.mouse_pos);
    const Vec2 mouse_local = {cx.mouse_pos.x - bounds.x, cx.mouse_pos.y - bounds.y};
    const bool mouse_changed_here =
        (mouse_inside != rec->had_mouse_inside) ||
        (mouse_inside && (std::fabs(mouse_local.x - rec->last_mouse_local.x) > 0.01f ||
                          std::fabs(mouse_local.y - rec->last_mouse_local.y) > 0.01f));
    const bool focus_changed_here =
        (cx.focused_id != rec->last_focused_id) &&
        (rec->contains_hitbox_id(cx.focused_id) || rec->contains_hitbox_id(rec->last_focused_id));
    const bool context_changed =
        (cx.parent_hitbox_id != rec->last_parent_hitbox_id) ||
        !(cx.context_stack == rec->last_context_stack) ||
        !(cx.group_stack == rec->last_group_stack);

    if (!rec->hitboxes_valid || mouse_changed_here || focus_changed_here || context_changed) {
        HitboxRegistry local_hb;
        const Rect local_vp{0.0f, 0.0f, bounds.w, bounds.h};
        Rect local_clip = clip_ ? local_vp : Rect{cx.clip_rect.x - bounds.x, cx.clip_rect.y - bounds.y,
                                                  cx.clip_rect.w, cx.clip_rect.h};
        if (clip_) {
            Rect parent_local_clip{cx.clip_rect.x - bounds.x, cx.clip_rect.y - bounds.y,
                                   cx.clip_rect.w, cx.clip_rect.h};
            local_clip = local_vp.intersect(parent_local_clip);
        }

        const size_t saved_ctx_depth = cx.context_stack.size();
        const size_t saved_grp_depth = cx.group_stack.size();
        {
            struct SubtreePrepaintGuard {
                PrepaintContext& cx;
                size_t ctx_depth;
                size_t grp_depth;
                ~SubtreePrepaintGuard() noexcept {
                    cx.context_stack.truncate(ctx_depth);
                    cx.group_stack.truncate(grp_depth);
                }
            } subtree_guard{cx, saved_ctx_depth, saved_grp_depth};

            PrepaintContext local_pcx{
                rec->local_layout,
                local_hb,
                mouse_local,
                cx.captured_id,
                cx.focused_id,
                cx.focus_visible,
                local_clip,
                {0.0f, 0.0f},
                cx.glyphs,
                cx.dpi_scale,
                cx.parent_hitbox_id,
                cx.context_stack.borrow(),
                cx.deferred_queue,
                {cx.viewport_rect.x - bounds.x, cx.viewport_rect.y - bounds.y,
                 cx.viewport_rect.w, cx.viewport_rect.h},
                cx.group_stack.borrow()
            };

            Rect root_local_bounds = rec->local_layout.bounds(rec->local_root_id);
            rec->cached_root->prepaint(root_local_bounds, window, local_pcx);
        }

        rec->cached_local_hitboxes = local_hb.all();
        rec->had_mouse_inside = mouse_inside;
        rec->last_mouse_local = mouse_local;
        rec->last_focused_id = cx.focused_id;
        rec->last_parent_hitbox_id = cx.parent_hitbox_id;
        rec->last_context_stack.assign(cx.context_stack.begin(), cx.context_stack.end());
        rec->last_group_stack.assign(cx.group_stack.begin(), cx.group_stack.end());
        rec->hitboxes_valid = true;

        if (mouse_changed_here || focus_changed_here) {
            rec->dirty_flags |= ViewDirty_Paint;
        }
    }

    const Rect eff_clip = clip_ ? cx.clip_rect.intersect(bounds) : cx.clip_rect;
    for (const Hitbox& src_hb : rec->cached_local_hitboxes) {
        Hitbox translated = src_hb;
        translated.bounds.x += bounds.x;
        translated.bounds.y += bounds.y;
        translated.bounds = translated.bounds.intersect(eff_clip);
        if (!translated.bounds.empty()) {
            cx.hitboxes.insert(std::move(translated));
        }
    }
}

void RetainedViewElement::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    if (!registry_) return;
    auto* rec = registry_->find_record(view_id_, generation_);
    if (!rec || !rec->cached_root || !rec->layout_valid) return;

    if (clip_) scene.push_clip(bounds);

    uint64_t group_hover_mask = 0;
    if (cx.hitboxes && !cx.group_stack.empty()) {
        const size_t limit = std::min<size_t>(cx.group_stack.size(), 64u);
        for (size_t i = 0; i < limit; ++i) {
            if (cx.hitboxes->is_within_hovered(cx.group_stack[i].hitbox_id)) {
                group_hover_mask |= (1ull << i);
            }
        }
    }
    if (group_hover_mask != rec->last_group_hover_mask) {
        rec->last_group_hover_mask = group_hover_mask;
        rec->dirty_flags |= ViewDirty_Paint;
    }

    if ((rec->dirty_flags & ViewDirty_Paint) == 0 && rec->scene_valid) {
        scene.replay_slice(rec->cached_scene_slice, bounds.origin());
        if (clip_) scene.pop_clip();
        return;
    }

    const size_t cmd_start = scene.commands().size();
    const size_t vert_start = scene.mesh_vertices().size();
    const size_t pre_start = scene.pre_pass_callbacks().size();

    const size_t saved_grp_depth = cx.group_stack.size();
    {
        struct SubtreePaintGuard {
            PaintContext& cx;
            size_t grp_depth;
            ~SubtreePaintGuard() noexcept {
                cx.group_stack.truncate(grp_depth);
            }
        } subtree_guard{cx, saved_grp_depth};

        PaintContext local_paint_cx{
            rec->local_layout,
            cx.gpu,
            cx.dpi_scale,
            cx.mouse_pos,
            cx.dt,
            cx.transitions,
            cx.glyphs,
            bounds.origin(),
            cx.hitboxes,
            cx.deferred_queue,
            cx.active_drop_target_id,
            cx.vectors,
            cx.images,
            cx.group_stack.borrow()
        };

        Rect root_bounds = rec->local_layout.bounds(rec->local_root_id);
        root_bounds.x += bounds.x;
        root_bounds.y += bounds.y;
        rec->cached_root->paint(root_bounds, scene, local_paint_cx);
    }

    rec->cached_scene_slice = scene.capture_slice(cmd_start, vert_start, pre_start, bounds.origin());
    rec->dirty_flags &= static_cast<uint8_t>(~ViewDirty_Paint);
    rec->scene_valid = true;
    ++rec->paint_count;

    if (clip_) scene.pop_clip();
}

} // namespace prismaui
