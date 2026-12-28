#include "prismaui/layout/flexbox.h"

#include <algorithm>
#include <cmath>

namespace prismaui {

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
        case LengthKind::Content:
        case LengthKind::Auto:
        default:                  return fallback;
    }
}

inline float resolve_measure_length(Length len, float parent_inner, bool parent_definite, float fallback) {
    switch (len.kind) {
        case LengthKind::Px:
            return len.value;
        case LengthKind::Percent:
            return parent_definite ? (parent_inner * (len.value * 0.01f)) : fallback;
        case LengthKind::Content:
        case LengthKind::Auto:
        default:
            return fallback;
    }
}

inline AlignItems resolve_align_self(AlignSelf self_align, AlignItems parent_align) {
    switch (self_align) {
        case AlignSelf::Stretch: return AlignItems::Stretch;
        case AlignSelf::Start:   return AlignItems::Start;
        case AlignSelf::Center:  return AlignItems::Center;
        case AlignSelf::End:     return AlignItems::End;
        case AlignSelf::Auto:
        default:                 return parent_align;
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
    measure_pass(root, viewport.width, viewport.height, true, true);

    const FlexStyle& rs = nodes_[root].style;
    float rw = resolve_length(rs.width, viewport.width,
                              rs.flex_grow > 0.0f ? viewport.width : std::min(nodes_[root].measured_w, viewport.width));
    float rh = resolve_length(rs.height, viewport.height,
                              rs.flex_grow > 0.0f ? viewport.height : std::min(nodes_[root].measured_h, viewport.height));

    if (rs.aspect_ratio > 0.0f) {
        if (rs.width.kind != LengthKind::Auto && rs.height.kind == LengthKind::Auto) {
            rh = rw / rs.aspect_ratio;
        } else if (rs.height.kind != LengthKind::Auto && rs.width.kind == LengthKind::Auto) {
            rw = rh * rs.aspect_ratio;
        }
    }

    if (rs.width.kind == LengthKind::Auto && nodes_[root].measured_w == 0.0f && rs.aspect_ratio <= 0.0f) rw = viewport.width;
    if (rs.height.kind == LengthKind::Auto && nodes_[root].measured_h == 0.0f && rs.aspect_ratio <= 0.0f) rh = viewport.height;
    rw = clamp_size(rw, rs.min_width, rs.max_width);
    rh = clamp_size(rh, rs.min_height, rs.max_height);

    arrange_pass(root, {rs.margin.left, rs.margin.top, rw, rh});
}

void LayoutTree::measure_pass(LayoutNodeId id, float avail_w, float avail_h, bool definite_w, bool definite_h) {
    Node& node = nodes_[id];
    const FlexStyle& s = node.style;

    bool self_def_w = (s.width.kind == LengthKind::Px) || (s.width.kind == LengthKind::Percent && definite_w);
    bool self_def_h = (s.height.kind == LengthKind::Px) || (s.height.kind == LengthKind::Percent && definite_h);

    float self_w = self_def_w
        ? clamp_size(resolve_length(s.width, avail_w, 0.0f), s.min_width, s.max_width)
        : avail_w;
    float self_h = self_def_h
        ? clamp_size(resolve_length(s.height, avail_h, 0.0f), s.min_height, s.max_height)
        : avail_h;

    if (s.aspect_ratio > 0.0f) {
        if (self_def_w && !self_def_h && s.height.kind == LengthKind::Auto) {
            self_h = clamp_size(self_w / s.aspect_ratio, s.min_height, s.max_height);
            self_def_h = true;
        } else if (self_def_h && !self_def_w && s.width.kind == LengthKind::Auto) {
            self_w = clamp_size(self_h * s.aspect_ratio, s.min_width, s.max_width);
            self_def_w = true;
        }
    }

    float inner_avail_w = std::max(0.0f, self_w - s.padding.horizontal());
    float inner_avail_h = std::max(0.0f, self_h - s.padding.vertical());

    const bool is_row = (s.direction == FlexDirection::Row);
    const float main_gap = is_row ? (s.column_gap >= 0.0f ? s.column_gap : s.gap)
                                  : (s.row_gap >= 0.0f ? s.row_gap : s.gap);
    const float cross_gap = is_row ? (s.row_gap >= 0.0f ? s.row_gap : s.gap)
                                   : (s.column_gap >= 0.0f ? s.column_gap : s.gap);

    const bool can_wrap = (s.flex_wrap == FlexWrap::Wrap) &&
                          ((is_row && !(s.overflow_x_scroll) && (self_def_w || inner_avail_w > 0.0f)) ||
                           (!is_row && !(s.overflow_y_scroll) && (self_def_h || inner_avail_h > 0.0f)));
    const float wrap_limit = is_row ? inner_avail_w : inner_avail_h;

    float max_line_main = 0.0f;
    float total_cross = 0.0f;
    float cur_line_main = 0.0f;
    float cur_line_cross = 0.0f;
    uint32_t cur_line_count = 0;
    uint32_t line_count = 0;

    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        measure_pass(c, inner_avail_w, inner_avail_h, self_def_w, self_def_h);
        const Node& cn = nodes_[c];
        if (cn.style.absolute) continue;

        float item_w = cn.measured_w;
        float item_h = cn.measured_h;
        if (cn.style.flex_basis.kind == LengthKind::Px) {
            if (is_row) item_w = clamp_size(cn.style.flex_basis.value, cn.style.min_width, cn.style.max_width);
            else        item_h = clamp_size(cn.style.flex_basis.value, cn.style.min_height, cn.style.max_height);
        } else if (cn.style.flex_basis.kind == LengthKind::Percent) {
            if (is_row && self_def_w) {
                item_w = clamp_size(inner_avail_w * (cn.style.flex_basis.value * 0.01f), cn.style.min_width, cn.style.max_width);
            } else if (!is_row && self_def_h) {
                item_h = clamp_size(inner_avail_h * (cn.style.flex_basis.value * 0.01f), cn.style.min_height, cn.style.max_height);
            }
        }

        float cw = item_w + cn.style.margin.horizontal();
        float ch = item_h + cn.style.margin.vertical();
        float item_main = is_row ? cw : ch;
        float item_cross = is_row ? ch : cw;

        if (can_wrap && cur_line_count > 0 && wrap_limit > 0.0f &&
            (cur_line_main + main_gap + item_main > wrap_limit + 0.01f)) {
            max_line_main = std::max(max_line_main, cur_line_main);
            if (line_count > 0) total_cross += cross_gap;
            total_cross += cur_line_cross;
            ++line_count;
            cur_line_main = item_main;
            cur_line_cross = item_cross;
            cur_line_count = 1;
        } else {
            if (cur_line_count > 0) cur_line_main += main_gap;
            cur_line_main += item_main;
            cur_line_cross = std::max(cur_line_cross, item_cross);
            ++cur_line_count;
        }
    }

    if (cur_line_count > 0) {
        max_line_main = std::max(max_line_main, cur_line_main);
        if (line_count > 0) total_cross += cross_gap;
        total_cross += cur_line_cross;
        ++line_count;
    }

    float content_w = std::max(s.intrinsic_width, is_row ? max_line_main : total_cross) + s.padding.horizontal();
    float content_h = std::max(s.intrinsic_height, is_row ? total_cross : max_line_main) + s.padding.vertical();

    float final_w = resolve_measure_length(s.width, avail_w, definite_w, content_w);
    float final_h = resolve_measure_length(s.height, avail_h, definite_h, content_h);

    if (s.aspect_ratio > 0.0f) {
        bool has_w = (s.width.kind == LengthKind::Px) || (s.width.kind == LengthKind::Percent && definite_w);
        bool has_h = (s.height.kind == LengthKind::Px) || (s.height.kind == LengthKind::Percent && definite_h);
        if (has_w && !has_h && s.height.kind == LengthKind::Auto) {
            final_w = clamp_size(final_w, s.min_width, s.max_width);
            final_h = final_w / s.aspect_ratio;
        } else if (has_h && !has_w && s.width.kind == LengthKind::Auto) {
            final_h = clamp_size(final_h, s.min_height, s.max_height);
            final_w = final_h * s.aspect_ratio;
        }
    }

    node.measured_w = clamp_size(final_w, s.min_width, s.max_width);
    node.measured_h = clamp_size(final_h, s.min_height, s.max_height);
}

void LayoutTree::arrange_pass(LayoutNodeId id, Rect rect) {
    Node& node = nodes_[id];
    node.bounds = rect;
    node.content_width = rect.w;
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
    const float main_gap = is_row ? (s.column_gap >= 0.0f ? s.column_gap : s.gap)
                                  : (s.row_gap >= 0.0f ? s.row_gap : s.gap);
    const float cross_gap = is_row ? (s.row_gap >= 0.0f ? s.row_gap : s.gap)
                                   : (s.column_gap >= 0.0f ? s.column_gap : s.gap);
    const bool scroll_main = (is_row && s.overflow_x_scroll) || (!is_row && s.overflow_y_scroll);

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

    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const Node& cn = nodes_[c];
        const FlexStyle& cs = cn.style;
        if (cs.absolute) continue;

        const float measured_main = is_row ? cn.measured_w : cn.measured_h;
        const Length main_len = is_row ? cs.width : cs.height;
        float basis = 0.0f;
        if (cs.flex_basis.kind == LengthKind::Px || cs.flex_basis.kind == LengthKind::Percent) {
            basis = resolve_length(cs.flex_basis, inner_main, measured_main);
        } else if (cs.flex_basis.kind == LengthKind::Content) {
            basis = measured_main;
        } else if (main_len.kind == LengthKind::Px || main_len.kind == LengthKind::Percent) {
            basis = resolve_length(main_len, inner_main, measured_main);
        } else if (cs.aspect_ratio > 0.0f) {
            const Length cross_len = is_row ? cs.height : cs.width;
            if (cross_len.kind == LengthKind::Px || cross_len.kind == LengthKind::Percent) {
                float def_cross = resolve_length(cross_len, inner_cross, 0.0f);
                def_cross = clamp_size(def_cross, is_row ? cs.min_height : cs.min_width,
                                       is_row ? cs.max_height : cs.max_width);
                basis = is_row ? (def_cross * cs.aspect_ratio) : (def_cross / cs.aspect_ratio);
            } else {
                basis = (cs.flex_grow > 0.0f && s.flex_wrap == FlexWrap::NoWrap) ? 0.0f : measured_main;
            }
        } else {
            basis = (cs.flex_grow > 0.0f && s.flex_wrap == FlexWrap::NoWrap) ? 0.0f : measured_main;
        }

        float min_m = is_row ? cs.min_width : cs.min_height;
        float max_m = is_row ? cs.max_width : cs.max_height;
        basis = clamp_size(basis, min_m, max_m);
        float margin_m = is_row ? cs.margin.horizontal() : cs.margin.vertical();
        slots.push_back({c, basis, margin_m, min_m, max_m, cs.flex_grow, cs.flex_shrink, basis, false});
    }

    struct FlexLine {
        size_t start = 0;
        size_t count = 0;
        float natural_cross = 0.0f;
        float final_cross = 0.0f;
    };

    std::vector<FlexLine> lines;
    if (!slots.empty()) {
        if (s.flex_wrap == FlexWrap::Wrap && !scroll_main) {
            size_t line_start = 0;
            float line_used = 0.0f;
            for (size_t i = 0; i < slots.size(); ++i) {
                float item_span = slots[i].basis_main + slots[i].margin_main;
                if (i > line_start && (line_used + main_gap + item_span > inner_main + 0.01f)) {
                    lines.push_back({line_start, i - line_start, 0.0f, 0.0f});
                    line_start = i;
                    line_used = item_span;
                } else {
                    if (i > line_start) line_used += main_gap;
                    line_used += item_span;
                }
            }
            lines.push_back({line_start, slots.size() - line_start, 0.0f, 0.0f});
        } else {
            lines.push_back({0, slots.size(), inner_cross, inner_cross});
        }
    }

    // Per-line main-axis flex-grow / flex-shrink distribution + natural cross-size measurement
    for (auto& line : lines) {
        const float line_gap = (line.count > 1) ? main_gap * static_cast<float>(line.count - 1) : 0.0f;
        float used_main = line_gap;
        for (size_t i = line.start; i < line.start + line.count; ++i) {
            used_main += slots[i].basis_main + slots[i].margin_main;
        }

        float remaining = inner_main - used_main;
        const bool allow_distribute = !(scroll_main && remaining < 0.0f);
        if (allow_distribute && std::abs(remaining) > 0.01f) {
            const bool growing = remaining > 0.0f;
            for (int iter = 0; iter < 8; ++iter) {
                float weight_sum = 0.0f;
                for (size_t i = line.start; i < line.start + line.count; ++i) {
                    auto& sl = slots[i];
                    if (sl.frozen) continue;
                    float w = growing ? sl.grow : (sl.shrink * std::max(1.0f, sl.basis_main));
                    if (w > 0.0f) weight_sum += w;
                    else sl.frozen = true;
                }
                if (weight_sum <= 1e-6f || std::abs(remaining) <= 0.01f) break;

                bool any_clamped = false;
                float consumed = 0.0f;
                for (size_t i = line.start; i < line.start + line.count; ++i) {
                    auto& sl = slots[i];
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

        float max_c = 0.0f;
        for (size_t i = line.start; i < line.start + line.count; ++i) {
            const auto& sl = slots[i];
            const Node& cn = nodes_[sl.id];
            const FlexStyle& cs = cn.style;
            const Length len_c = is_row ? cs.height : cs.width;
            const float min_item_c = is_row ? cs.min_height : cs.min_width;
            const float max_item_c = is_row ? cs.max_height : cs.max_width;
            const float margin_c = is_row ? cs.margin.vertical() : cs.margin.horizontal();
            float item_c = 0.0f;
            if (len_c.kind == LengthKind::Px || len_c.kind == LengthKind::Percent) {
                item_c = clamp_size(resolve_length(len_c, inner_cross, 0.0f), min_item_c, max_item_c);
            } else if (cs.aspect_ratio > 0.0f) {
                float ar_c = is_row ? (sl.final_main / cs.aspect_ratio) : (sl.final_main * cs.aspect_ratio);
                item_c = clamp_size(ar_c, min_item_c, max_item_c);
            } else {
                item_c = clamp_size(is_row ? cn.measured_h : cn.measured_w, min_item_c, max_item_c);
            }
            max_c = std::max(max_c, item_c + margin_c);
        }
        line.natural_cross = max_c;
        line.final_cross = max_c;
    }

    // Cross-axis line distribution (`align_content`)
    float cursor_cross = 0.0f;
    float extra_cross_gap = 0.0f;
    if (lines.size() == 1 && s.flex_wrap == FlexWrap::NoWrap) {
        lines[0].final_cross = inner_cross;
    } else if (!lines.empty()) {
        float used_cross = cross_gap * static_cast<float>(lines.size() - 1);
        for (const auto& ln : lines) used_cross += ln.natural_cross;
        float free_cross = std::max(0.0f, inner_cross - used_cross);

        switch (s.align_content) {
            case AlignContent::Stretch:
                if (free_cross > 0.0f) {
                    float add = free_cross / static_cast<float>(lines.size());
                    for (auto& ln : lines) ln.final_cross = ln.natural_cross + add;
                }
                break;
            case AlignContent::Start:
                break;
            case AlignContent::Center:
                cursor_cross = free_cross * 0.5f;
                break;
            case AlignContent::End:
                cursor_cross = free_cross;
                break;
            case AlignContent::SpaceBetween:
                if (lines.size() > 1) extra_cross_gap = free_cross / static_cast<float>(lines.size() - 1);
                break;
            case AlignContent::SpaceAround:
                extra_cross_gap = free_cross / static_cast<float>(lines.size());
                cursor_cross = extra_cross_gap * 0.5f;
                break;
        }
    }

    float max_rel_right = s.padding.left;
    float max_rel_bottom = s.padding.top;

    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        const float line_gap = (line.count > 1) ? main_gap * static_cast<float>(line.count - 1) : 0.0f;
        float final_used = line_gap;
        for (size_t i = line.start; i < line.start + line.count; ++i) {
            final_used += slots[i].final_main + slots[i].margin_main;
        }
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
                if (line.count > 1) extra_gap = free_space / static_cast<float>(line.count - 1);
                break;
            case JustifyContent::SpaceAround:
                if (line.count > 0) {
                    extra_gap = free_space / static_cast<float>(line.count);
                    cursor_main = extra_gap * 0.5f;
                }
                break;
        }

        for (size_t i = line.start; i < line.start + line.count; ++i) {
            const auto& sl = slots[i];
            const Node& cn = nodes_[sl.id];
            const FlexStyle& cs = cn.style;

            const AlignItems eff_align = resolve_align_self(cs.align_self, s.align_items);
            const float margin_cross_start = is_row ? cs.margin.top : cs.margin.left;
            const float margin_cross_total = is_row ? cs.margin.vertical() : cs.margin.horizontal();
            const float avail_cross = std::max(0.0f, line.final_cross - margin_cross_total);
            const float min_c = is_row ? cs.min_height : cs.min_width;
            const float max_c = is_row ? cs.max_height : cs.max_width;
            const Length len_c = is_row ? cs.height : cs.width;

            float child_cross = 0.0f;
            if (len_c.kind == LengthKind::Px || len_c.kind == LengthKind::Percent) {
                child_cross = clamp_size(resolve_length(len_c, line.final_cross, 0.0f), min_c, max_c);
            } else if (cs.aspect_ratio > 0.0f) {
                float ar_c = is_row ? (sl.final_main / cs.aspect_ratio) : (sl.final_main * cs.aspect_ratio);
                child_cross = clamp_size(ar_c, min_c, max_c);
            } else if (eff_align == AlignItems::Stretch) {
                child_cross = clamp_size(avail_cross, min_c, max_c);
            } else {
                child_cross = clamp_size(is_row ? cn.measured_h : cn.measured_w, min_c, max_c);
            }

            float cross_offset = cursor_cross + margin_cross_start;
            switch (eff_align) {
                case AlignItems::Start:
                case AlignItems::Stretch:
                    break;
                case AlignItems::Center:
                    cross_offset += (avail_cross - child_cross) * 0.5f;
                    break;
                case AlignItems::End:
                    cross_offset += (avail_cross - child_cross);
                    break;
            }

            const float margin_main_start = is_row ? cs.margin.left : cs.margin.top;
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

            max_rel_right = std::max(max_rel_right, (child_rect.right() - rect.x) + cs.margin.right);
            max_rel_bottom = std::max(max_rel_bottom, (child_rect.bottom() - rect.y) + cs.margin.bottom);

            arrange_pass(sl.id, child_rect);
            cursor_main += sl.final_main + sl.margin_main + main_gap + extra_gap;
        }

        cursor_cross += line.final_cross + cross_gap + extra_cross_gap;
    }

    nodes_[id].content_width = std::max(rect.w, max_rel_right + s.padding.right);
    nodes_[id].content_height = std::max(rect.h, max_rel_bottom + s.padding.bottom);

    // Arrange out-of-flow absolute children (supports left, top, right, bottom & stretch pairs)
    for (LayoutNodeId c = nodes_[id].first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const FlexStyle& cs = nodes_[c].style;
        if (!cs.absolute) continue;

        const bool has_left = cs.has_abs_left || (cs.abs_left != 0.0f) || !cs.abs_right.has_value();
        const bool has_top = cs.has_abs_top || (cs.abs_top != 0.0f) || !cs.abs_bottom.has_value();

        float cw = 0.0f;
        if (cs.width.kind == LengthKind::Px || cs.width.kind == LengthKind::Percent) {
            cw = resolve_length(cs.width, rect.w, nodes_[c].measured_w);
        } else if (has_left && cs.abs_right.has_value()) {
            cw = std::max(0.0f, rect.w - cs.abs_left - *cs.abs_right);
        } else {
            cw = nodes_[c].measured_w;
        }

        float ch = 0.0f;
        if (cs.height.kind == LengthKind::Px || cs.height.kind == LengthKind::Percent) {
            ch = resolve_length(cs.height, rect.h, nodes_[c].measured_h);
        } else if (has_top && cs.abs_bottom.has_value()) {
            ch = std::max(0.0f, rect.h - cs.abs_top - *cs.abs_bottom);
        } else {
            ch = nodes_[c].measured_h;
        }

        if (cs.aspect_ratio > 0.0f) {
            const bool def_w = (cs.width.kind != LengthKind::Auto) || (has_left && cs.abs_right.has_value());
            const bool def_h = (cs.height.kind != LengthKind::Auto) || (has_top && cs.abs_bottom.has_value());
            if (def_w && !def_h) ch = cw / cs.aspect_ratio;
            else if (def_h && !def_w) cw = ch * cs.aspect_ratio;
        }

        cw = clamp_size(cw, cs.min_width, cs.max_width);
        ch = clamp_size(ch, cs.min_height, cs.max_height);

        float cx = has_left ? (rect.x + cs.abs_left) : (rect.right() - cw - *cs.abs_right);
        float cy = has_top ? (rect.y + cs.abs_top) : (rect.bottom() - ch - *cs.abs_bottom);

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

} // namespace prismaui
