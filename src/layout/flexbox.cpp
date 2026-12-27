#include "prismaui/layout/flexbox.h"

#include <algorithm>
#include <cmath>

namespace pui {

namespace {

inline float clamp_size(float v, float min_v, float max_v) {
    if (v < min_v) v = min_v;
    if (v > max_v) v = max_v;
    return v;
}

inline float resolve_length(Length len, float parent_inner, float fallback) {
    switch (len.kind) {
        case LengthKind::Px:      return len.value;
        case LengthKind::Percent: return parent_inner * (len.value * 0.01f);
        case LengthKind::Auto:
        default:                  return fallback;
    }
}

} // namespace

void LayoutTree::clear() {
    nodes_.clear();
}

LayoutNodeId LayoutTree::add_node(const FlexStyle& style, LayoutNodeId parent) {
    LayoutNodeId id = static_cast<LayoutNodeId>(nodes_.size());
    Node n{};
    n.style = style;
    n.parent = parent;
    nodes_.push_back(n);

    if (parent != kInvalidLayoutNode && parent < id) {
        Node& p = nodes_[parent];
        if (p.first_child == kInvalidLayoutNode) {
            p.first_child = id;
            p.last_child = id;
        } else {
            nodes_[p.last_child].next_sibling = id;
            p.last_child = id;
        }
        p.child_count++;
    }
    return id;
}

void LayoutTree::compute(LayoutNodeId root, Size viewport) {
    if (root == kInvalidLayoutNode || root >= nodes_.size()) return;
    measure_pass(root, viewport.width, viewport.height);

    const FlexStyle& rs = nodes_[root].style;
    float rw = resolve_length(rs.width, viewport.width,
                              rs.flex_grow > 0.0f ? viewport.width : std::min(nodes_[root].measured_w, viewport.width));
    float rh = resolve_length(rs.height, viewport.height,
                              rs.flex_grow > 0.0f ? viewport.height : std::min(nodes_[root].measured_h, viewport.height));
    if (rs.width.kind == LengthKind::Auto && nodes_[root].measured_w == 0.0f) rw = viewport.width;
    if (rs.height.kind == LengthKind::Auto && nodes_[root].measured_h == 0.0f) rh = viewport.height;
    rw = clamp_size(rw, rs.min_width, rs.max_width);
    rh = clamp_size(rh, rs.min_height, rs.max_height);

    arrange_pass(root, {rs.margin.left, rs.margin.top, rw, rh});
}

void LayoutTree::measure_pass(LayoutNodeId id, float avail_w, float avail_h) {
    Node& node = nodes_[id];
    const FlexStyle& s = node.style;

    float self_w = (s.width.kind != LengthKind::Auto)
        ? clamp_size(resolve_length(s.width, avail_w, 0.0f), s.min_width, s.max_width)
        : avail_w;
    float self_h = (s.height.kind != LengthKind::Auto)
        ? clamp_size(resolve_length(s.height, avail_h, 0.0f), s.min_height, s.max_height)
        : avail_h;

    float inner_avail_w = std::max(0.0f, self_w - s.padding.horizontal());
    float inner_avail_h = std::max(0.0f, self_h - s.padding.vertical());

    const bool is_row = (s.direction == FlexDirection::Row);
    float sum_main = 0.0f;
    float max_cross = 0.0f;
    uint32_t count = 0;

    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        measure_pass(c, inner_avail_w, inner_avail_h);
        const Node& cn = nodes_[c];
        if (cn.style.absolute) continue;
        float cw = cn.measured_w + cn.style.margin.horizontal();
        float ch = cn.measured_h + cn.style.margin.vertical();
        if (is_row) {
            sum_main += cw;
            max_cross = std::max(max_cross, ch);
        } else {
            sum_main += ch;
            max_cross = std::max(max_cross, cw);
        }
        ++count;
    }

    if (count > 1) {
        sum_main += s.gap * static_cast<float>(count - 1);
    }

    float content_w = std::max(s.intrinsic_width, is_row ? sum_main : max_cross) + s.padding.horizontal();
    float content_h = std::max(s.intrinsic_height, is_row ? max_cross : sum_main) + s.padding.vertical();

    float final_w = resolve_length(s.width, avail_w, content_w);
    float final_h = resolve_length(s.height, avail_h, content_h);
    node.measured_w = clamp_size(final_w, s.min_width, s.max_width);
    node.measured_h = clamp_size(final_h, s.min_height, s.max_height);
}

void LayoutTree::arrange_pass(LayoutNodeId id, Rect rect) {
    Node& node = nodes_[id];
    node.bounds = rect;
    node.content_height = rect.h;

    if (node.child_count == 0) return;

    const FlexStyle& s = node.style;
    const bool is_row = (s.direction == FlexDirection::Row);
    const float inner_x = rect.x + s.padding.left;
    const float inner_y = rect.y + s.padding.top;
    const float inner_w = std::max(0.0f, rect.w - s.padding.horizontal());
    const float inner_h = std::max(0.0f, rect.h - s.padding.vertical());
    const float inner_main = is_row ? inner_w : inner_h;
    const float inner_cross = is_row ? inner_h : inner_w;

    struct ChildSlot {
        LayoutNodeId id;
        float basis_main;
        float margin_main;
        float min_main;
        float max_main;
        float grow;
        float shrink;
        float final_main;
        bool frozen;
    };

    std::vector<ChildSlot> slots;
    slots.reserve(node.child_count);

    uint32_t flow_count = 0;
    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        if (!nodes_[c].style.absolute) ++flow_count;
    }
    const float total_gap = (flow_count > 1) ? s.gap * static_cast<float>(flow_count - 1) : 0.0f;

    float used_main = total_gap;
    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const Node& cn = nodes_[c];
        const FlexStyle& cs = cn.style;
        if (cs.absolute) continue;
        float basis = is_row
            ? resolve_length(cs.width, inner_w, cs.flex_grow > 0.0f ? 0.0f : cn.measured_w)
            : resolve_length(cs.height, inner_h, cs.flex_grow > 0.0f ? 0.0f : cn.measured_h);
        float min_m = is_row ? cs.min_width : cs.min_height;
        float max_m = is_row ? cs.max_width : cs.max_height;
        basis = clamp_size(basis, min_m, max_m);
        float margin_m = is_row ? cs.margin.horizontal() : cs.margin.vertical();
        used_main += basis + margin_m;
        slots.push_back({c, basis, margin_m, min_m, max_m, cs.flex_grow, cs.flex_shrink, basis, false});
    }

    // Iterative flex-grow / flex-shrink distribution with min/max clamping (standard Flexbox algorithm).
    // For overflow_y_scroll vertical containers, never shrink overflowing children — let them scroll!
    float remaining = inner_main - used_main;
    const bool allow_distribute = !(s.overflow_y_scroll && !is_row && remaining < 0.0f);
    if (allow_distribute && std::abs(remaining) > 0.01f) {
        const bool growing = remaining > 0.0f;
        for (int iter = 0; iter < 8; ++iter) {
            float weight_sum = 0.0f;
            for (auto& sl : slots) {
                if (sl.frozen) continue;
                float w = growing ? sl.grow : (sl.shrink * std::max(1.0f, sl.basis_main));
                if (w > 0.0f) weight_sum += w;
                else sl.frozen = true;
            }
            if (weight_sum <= 1e-6f || std::abs(remaining) <= 0.01f) break;

            bool any_clamped = false;
            float consumed = 0.0f;
            for (auto& sl : slots) {
                if (sl.frozen) continue;
                float w = growing ? sl.grow : (sl.shrink * std::max(1.0f, sl.basis_main));
                float delta = remaining * (w / weight_sum);
                float next = sl.final_main + delta;
                float clamped = clamp_size(next, sl.min_main, sl.max_main);
                if (std::abs(clamped - next) > 0.001f) {
                    consumed += (clamped - sl.final_main);
                    sl.final_main = clamped;
                    sl.frozen = true;
                    any_clamped = true;
                } else {
                    consumed += delta;
                    sl.final_main = next;
                }
            }
            remaining -= consumed;
            if (!any_clamped) break;
        }
    }

    // Compute final total main extent for JustifyContent alignment.
    float final_used = total_gap;
    for (const auto& sl : slots) final_used += sl.final_main + sl.margin_main;
    float free_space = std::max(0.0f, inner_main - final_used);

    float cursor_main = 0.0f;
    float extra_gap = 0.0f;
    switch (s.justify_content) {
        case JustifyContent::Start:
            break;
        case JustifyContent::Center:
            cursor_main = free_space * 0.5f;
            break;
        case JustifyContent::End:
            cursor_main = free_space;
            break;
        case JustifyContent::SpaceBetween:
            if (slots.size() > 1) extra_gap = free_space / static_cast<float>(slots.size() - 1);
            break;
        case JustifyContent::SpaceAround:
            if (!slots.empty()) {
                extra_gap = free_space / static_cast<float>(slots.size());
                cursor_main = extra_gap * 0.5f;
            }
            break;
    }

    for (size_t i = 0; i < slots.size(); ++i) {
        const auto& sl = slots[i];
        const Node& cn = nodes_[sl.id];
        const FlexStyle& cs = cn.style;

        float margin_cross_start = is_row ? cs.margin.top : cs.margin.left;
        float margin_cross_total = is_row ? cs.margin.vertical() : cs.margin.horizontal();
        float avail_cross = std::max(0.0f, inner_cross - margin_cross_total);
        float min_c = is_row ? cs.min_height : cs.min_width;
        float max_c = is_row ? cs.max_height : cs.max_width;
        Length len_c = is_row ? cs.height : cs.width;

        float child_cross = 0.0f;
        if (len_c.kind != LengthKind::Auto) {
            child_cross = clamp_size(resolve_length(len_c, inner_cross, 0.0f), min_c, max_c);
        } else if (s.align_items == AlignItems::Stretch) {
            child_cross = clamp_size(avail_cross, min_c, max_c);
        } else {
            child_cross = clamp_size(is_row ? cn.measured_h : cn.measured_w, min_c, max_c);
        }

        float cross_offset = margin_cross_start;
        switch (s.align_items) {
            case AlignItems::Start:
            case AlignItems::Stretch:
                break;
            case AlignItems::Center:
                cross_offset = margin_cross_start + (avail_cross - child_cross) * 0.5f;
                break;
            case AlignItems::End:
                cross_offset = margin_cross_start + (avail_cross - child_cross);
                break;
        }

        float margin_main_start = is_row ? cs.margin.left : cs.margin.top;
        Rect child_rect{};
        if (is_row) {
            child_rect = {
                inner_x + cursor_main + margin_main_start,
                inner_y + cross_offset,
                sl.final_main,
                child_cross
            };
        } else {
            child_rect = {
                inner_x + cross_offset,
                inner_y + cursor_main + margin_main_start,
                child_cross,
                sl.final_main
            };
        }

        arrange_pass(sl.id, child_rect);
        cursor_main += sl.final_main + sl.margin_main + s.gap + extra_gap;
    }

    if (!is_row) {
        float final_content_main = total_gap;
        for (const auto& sl : slots) {
            final_content_main += sl.final_main + sl.margin_main;
        }
        nodes_[id].content_height = std::max(rect.h, final_content_main + s.padding.vertical());
    }

    // Arrange out-of-flow absolute children (overlays, context menus, popovers, tooltips)
    for (LayoutNodeId c = nodes_[id].first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const FlexStyle& cs = nodes_[c].style;
        if (!cs.absolute) continue;
        float cw = clamp_size(resolve_length(cs.width, rect.w, nodes_[c].measured_w), cs.min_width, cs.max_width);
        float ch = clamp_size(resolve_length(cs.height, rect.h, nodes_[c].measured_h), cs.min_height, cs.max_height);
        float cx = rect.x + cs.abs_left;
        float cy = rect.y + cs.abs_top;
        if (cs.clamp_to_parent) {
            const float pad = 4.0f;
            cw = std::min(cw, std::max(0.0f, rect.w - pad * 2.0f));
            ch = std::min(ch, std::max(0.0f, rect.h - pad * 2.0f));
            if (cx + cw > rect.right() - pad) cx = std::max(rect.x + pad, rect.right() - cw - pad);
            if (cy + ch > rect.bottom() - pad) cy = std::max(rect.y + pad, rect.bottom() - ch - pad);
            if (cx < rect.x + pad) cx = rect.x + pad;
            if (cy < rect.y + pad) cy = rect.y + pad;
        }
        arrange_pass(c, {cx, cy, cw, ch});
    }
}

} // namespace pui
