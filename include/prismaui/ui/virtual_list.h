#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>
#include <vector>
#include "prismaui/ui/element.h"

namespace prismaui {

using VirtualItemBuilder = std::function<ElementPtr(size_t index, Window& window)>;
using VirtualItemExtentFn = std::function<float(size_t index)>;

/// Mechanical list virtualization primitive (zero built-in scrollbar chrome or opinionated styling).
/// Instantiates, lays out, hit-tests, and paints ONLY visible items (`[first_visible .. end_visible)`)
/// in O(1) (uniform extent) or O(log N) (`std::upper_bound` variable extent) for 100,000+ item views.
class VirtualList final : public Element {
public:
    VirtualList(size_t item_count, float uniform_extent_px, float scroll_offset_px, VirtualItemBuilder builder)
        : item_count_(item_count),
          uniform_extent_(std::max(1.0f, uniform_extent_px)),
          scroll_offset_(std::max(0.0f, scroll_offset_px)),
          builder_(std::move(builder)) {
        style_.width = Length::percent(100.0f);
        style_.height = Length::percent(100.0f);
        style_.flex_grow = 1.0f;
        style_.flex_shrink = 1.0f;
    }

    VirtualList(size_t item_count, VirtualItemExtentFn extent_fn, float scroll_offset_px, VirtualItemBuilder builder)
        : item_count_(item_count),
          variable_extent_(true),
          extent_fn_(std::move(extent_fn)),
          scroll_offset_(std::max(0.0f, scroll_offset_px)),
          builder_(std::move(builder)) {
        style_.width = Length::percent(100.0f);
        style_.height = Length::percent(100.0f);
        style_.flex_grow = 1.0f;
        style_.flex_shrink = 1.0f;
    }

    VirtualList(VirtualList&&) noexcept = default;
    VirtualList& operator=(VirtualList&&) noexcept = default;

    VirtualList& id(uint64_t stable_id) & { id_ = stable_id; return *this; }
    VirtualList&& id(uint64_t stable_id) && { id_ = stable_id; return std::move(*this); }

    VirtualList& id(std::string_view stable_name) & { id_ = element_id(stable_name); return *this; }
    VirtualList&& id(std::string_view stable_name) && { id_ = element_id(stable_name); return std::move(*this); }

    VirtualList& vertical() & { axis_ = FlexDirection::Column; return *this; }
    VirtualList&& vertical() && { axis_ = FlexDirection::Column; return std::move(*this); }

    VirtualList& horizontal() & { axis_ = FlexDirection::Row; return *this; }
    VirtualList&& horizontal() && { axis_ = FlexDirection::Row; return std::move(*this); }

    VirtualList& w(float px_val) & { style_.width = Length::px(px_val); return *this; }
    VirtualList&& w(float px_val) && { style_.width = Length::px(px_val); return std::move(*this); }

    VirtualList& h(float px_val) & { style_.height = Length::px(px_val); return *this; }
    VirtualList&& h(float px_val) && { style_.height = Length::px(px_val); return std::move(*this); }

    VirtualList& flex_1() & { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; return *this; }
    VirtualList&& flex_1() && { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; return std::move(*this); }

    VirtualList& overscan(size_t extra_items) & { overscan_ = extra_items; return *this; }
    VirtualList&& overscan(size_t extra_items) && { overscan_ = extra_items; return std::move(*this); }

    VirtualList& gap(float gap_px) & { item_gap_ = std::max(0.0f, gap_px); return *this; }
    VirtualList&& gap(float gap_px) && { item_gap_ = std::max(0.0f, gap_px); return std::move(*this); }

    VirtualList& bg(Color c) & { bg_ = c; return *this; }
    VirtualList&& bg(Color c) && { bg_ = c; return std::move(*this); }

    VirtualList& rounded(float r) & { corners_ = Corners::all(r); return *this; }
    VirtualList&& rounded(float r) && { corners_ = Corners::all(r); return std::move(*this); }

    VirtualList& on_mouse_wheel(MouseWheelHandler h) & { on_mouse_wheel_ = std::move(h); return *this; }
    VirtualList&& on_mouse_wheel(MouseWheelHandler h) && { on_mouse_wheel_ = std::move(h); return std::move(*this); }

    VirtualList& on_layout_2d(std::function<void(Rect bounds, Size content_size)> h) & {
        on_layout_2d_ = std::move(h);
        return *this;
    }
    VirtualList&& on_layout_2d(std::function<void(Rect bounds, Size content_size)> h) && {
        on_layout_2d_ = std::move(h);
        return std::move(*this);
    }

    size_t mounted_item_count() const noexcept { return mounted_.size(); }
    float total_extent() const noexcept { return total_extent_; }

    ElementPtr into_any() && {
        return make_element<VirtualList>(std::move(*this));
    }

    ElementPtr into_any_in(FrameArena& arena) && {
        return make_arena_element<VirtualList>(arena, std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override {
        layout_id_ = cx.tree.add_node(style_, parent);
        return layout_id_;
    }

    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override {
        mounted_.clear();
        item_arena_.reset();
        slice_tree_.clear();

        const bool is_row = (axis_ == FlexDirection::Row);
        const float viewport_main = std::max(0.0f, is_row ? bounds.w : bounds.h);
        const float viewport_cross = std::max(0.0f, is_row ? bounds.h : bounds.w);

        size_t first_idx = 0;
        size_t end_idx = 0;
        std::vector<float> prefix_offsets;

        if (item_count_ == 0 || !builder_) {
            total_extent_ = 0.0f;
        } else if (!variable_extent_) {
            const float stride = uniform_extent_ + item_gap_;
            total_extent_ = static_cast<float>(item_count_) * uniform_extent_ +
                            (item_count_ > 1 ? static_cast<float>(item_count_ - 1) * item_gap_ : 0.0f);
            const float max_scroll = std::max(0.0f, total_extent_ - viewport_main);
            const float eff_scroll = std::min(scroll_offset_, max_scroll);
            scroll_offset_ = eff_scroll;

            const size_t raw_first = (stride > 0.0f)
                ? std::min(item_count_ - 1, static_cast<size_t>(std::floor(eff_scroll / stride)))
                : 0;
            const size_t raw_last = (stride > 0.0f)
                ? std::min(item_count_, static_cast<size_t>(std::ceil((eff_scroll + viewport_main) / stride)) + 1)
                : item_count_;
            first_idx = (raw_first > overscan_) ? (raw_first - overscan_) : 0;
            end_idx = std::min(item_count_, raw_last + overscan_);
        } else {
            prefix_offsets.resize(item_count_ + 1, 0.0f);
            float acc = 0.0f;
            for (size_t i = 0; i < item_count_; ++i) {
                prefix_offsets[i] = acc;
                float ext = extent_fn_ ? std::max(0.0f, extent_fn_(i)) : 24.0f;
                acc += ext;
                if (i + 1 < item_count_) acc += item_gap_;
            }
            prefix_offsets[item_count_] = acc;
            total_extent_ = acc;

            const float max_scroll = std::max(0.0f, total_extent_ - viewport_main);
            const float eff_scroll = std::min(scroll_offset_, max_scroll);
            scroll_offset_ = eff_scroll;

            auto it_first = std::upper_bound(prefix_offsets.begin(),
                                             prefix_offsets.begin() + static_cast<std::ptrdiff_t>(item_count_),
                                             eff_scroll);
            size_t raw_first = (it_first == prefix_offsets.begin())
                ? 0
                : static_cast<size_t>(std::distance(prefix_offsets.begin(), it_first) - 1);

            auto it_last = std::lower_bound(prefix_offsets.begin(),
                                            prefix_offsets.begin() + static_cast<std::ptrdiff_t>(item_count_),
                                            eff_scroll + viewport_main);
            size_t raw_last = std::min(item_count_,
                                       static_cast<size_t>(std::distance(prefix_offsets.begin(), it_last)) + 1);

            first_idx = (raw_first > overscan_) ? (raw_first - overscan_) : 0;
            end_idx = std::min(item_count_, raw_last + overscan_);
        }

        if (on_layout_2d_) {
            Size csize = is_row ? Size{std::max(bounds.w, total_extent_), bounds.h}
                                : Size{bounds.w, std::max(bounds.h, total_extent_)};
            on_layout_2d_(bounds, csize);
        }

        const Rect visible = cx.clip_rect.empty() ? bounds : bounds.intersect(cx.clip_rect);
        uint64_t list_hb_id = cx.parent_hitbox_id;
        if (id_ != 0 || on_mouse_wheel_) {
            uint64_t eff_id = (id_ != 0) ? id_ : cx.hitboxes.allocate_auto_id();
            if (!visible.empty()) {
                Hitbox hb{};
                hb.id = eff_id;
                hb.parent_id = cx.parent_hitbox_id;
                hb.bounds = visible;
                hb.role = Role::Panel;
                if (!cx.context_stack.empty() || on_mouse_wheel_) {
                    HitboxCallbacks& cb = hb.ensure_callbacks();
                    if (!cx.context_stack.empty()) {
                        cb.key_context_chain = cx.context_stack.to_vector();
                    }
                    cb.on_mouse_wheel = on_mouse_wheel_;
                }
                cx.hitboxes.insert(std::move(hb));
                list_hb_id = eff_id;
            }
        }

        if (end_idx <= first_idx || visible.empty()) return;

        mounted_.reserve(end_idx - first_idx);
        slice_tree_.set_root_font_size(window.root_font_size());
        LayoutContext slice_lcx{slice_tree_, cx.glyphs, cx.dpi_scale, window.image_cache(), window.root_font_size()};

        const size_t base_ctx_depth = cx.context_stack.size();
        const size_t base_grp_depth = cx.group_stack.size();

        for (size_t idx = first_idx; idx < end_idx; ++idx) {
            ElementPtr item_elem;
            {
                detail::ScopedBuildContext item_scope(&item_arena_, window.image_cache(), false);
                item_elem = builder_(idx, window);
            }
            if (!item_elem) continue;

            float item_pos_main = 0.0f;
            float item_ext_main = 0.0f;
            if (!variable_extent_) {
                item_pos_main = static_cast<float>(idx) * (uniform_extent_ + item_gap_);
                item_ext_main = uniform_extent_;
            } else {
                item_pos_main = prefix_offsets[idx];
                float next_off = prefix_offsets[idx + 1];
                item_ext_main = (idx + 1 < item_count_) ? std::max(0.0f, next_off - item_pos_main - item_gap_)
                                                        : std::max(0.0f, next_off - item_pos_main);
            }

            const Size slot_size = is_row ? Size{item_ext_main, viewport_cross}
                                          : Size{viewport_cross, item_ext_main};
            LayoutNodeId item_root = item_elem->request_layout(kInvalidLayoutNode, slice_lcx);
            slice_tree_.compute(item_root, slot_size);

            const Rect local_b = slice_tree_.bounds(item_root);
            const Vec2 slot_origin = is_row
                ? Vec2{bounds.x + item_pos_main - scroll_offset_, bounds.y}
                : Vec2{bounds.x, bounds.y + item_pos_main - scroll_offset_};
            const Rect screen_b{slot_origin.x + local_b.x, slot_origin.y + local_b.y, local_b.w, local_b.h};

            struct ItemPrepaintGuard {
                PrepaintContext& cx;
                size_t ctx_depth;
                size_t grp_depth;
                ~ItemPrepaintGuard() noexcept {
                    cx.context_stack.truncate(ctx_depth);
                    cx.group_stack.truncate(grp_depth);
                }
            } row_guard{cx, base_ctx_depth, base_grp_depth};

            PrepaintContext item_pcx{
                slice_tree_,
                cx.hitboxes,
                cx.mouse_pos,
                cx.captured_id,
                cx.focused_id,
                cx.focus_visible,
                visible,
                slot_origin,
                cx.glyphs,
                cx.dpi_scale,
                list_hb_id,
                cx.context_stack.borrow(),
                cx.deferred_queue,
                cx.viewport_rect,
                cx.group_stack.borrow()
            };
            item_elem->prepaint(screen_b, window, item_pcx);
            mounted_.push_back({idx, std::move(item_elem), screen_b, slot_origin});
        }
    }

    void paint(Rect bounds, Scene& scene, PaintContext& cx) override {
        if (!bg_.is_transparent()) {
            QuadPrimitive q{};
            q.bounds = bounds;
            q.background = bg_;
            q.background_end = bg_;
            q.corner_radii = corners_;
            scene.paint_quad(q);
        }

        const size_t base_grp_depth = cx.group_stack.size();
        scene.push_clip(bounds, corners_);
        for (auto& m : mounted_) {
            if (m.bounds.bottom() < bounds.y || m.bounds.y > bounds.bottom() ||
                m.bounds.right() < bounds.x || m.bounds.x > bounds.right()) {
                continue;
            }
            struct ItemPaintGuard {
                PaintContext& cx;
                size_t grp_depth;
                ~ItemPaintGuard() noexcept {
                    cx.group_stack.truncate(grp_depth);
                }
            } row_guard{cx, base_grp_depth};

            PaintContext item_cx{
                slice_tree_,
                cx.gpu,
                cx.dpi_scale,
                cx.mouse_pos,
                cx.dt,
                cx.transitions,
                cx.glyphs,
                m.slot_origin,
                cx.hitboxes,
                cx.deferred_queue,
                cx.active_drop_target_id,
                cx.vectors,
                cx.images,
                cx.group_stack.borrow()
            };
            m.element->paint(m.bounds, scene, item_cx);
        }
        scene.pop_clip();
    }

private:
    struct MountedItem {
        size_t index = 0;
        ElementPtr element;
        Rect bounds{};
        Vec2 slot_origin{};
    };

    uint64_t id_ = 0;
    FlexStyle style_{};
    FlexDirection axis_ = FlexDirection::Column;
    size_t item_count_ = 0;
    bool variable_extent_ = false;
    float uniform_extent_ = 28.0f;
    VirtualItemExtentFn extent_fn_;
    float scroll_offset_ = 0.0f;
    size_t overscan_ = 2;
    float item_gap_ = 0.0f;
    Color bg_ = Color::transparent();
    Corners corners_{};
    VirtualItemBuilder builder_;
    MouseWheelHandler on_mouse_wheel_;
    std::function<void(Rect, Size)> on_layout_2d_;

    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    LayoutTree slice_tree_{};
    float total_extent_ = 0.0f;
    FrameArena item_arena_{8 * 1024};
    std::vector<MountedItem> mounted_;
};

inline VirtualList virtual_list(size_t item_count, float item_extent_px, float scroll_offset_px,
                                VirtualItemBuilder builder) {
    return VirtualList(item_count, item_extent_px, scroll_offset_px, std::move(builder));
}

inline VirtualList virtual_list_variable(size_t item_count, VirtualItemExtentFn extent_fn,
                                         float scroll_offset_px, VirtualItemBuilder builder) {
    return VirtualList(item_count, std::move(extent_fn), scroll_offset_px, std::move(builder));
}

} // namespace prismaui
