#include "prismaui/layout/flexbox.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace prismaui {

namespace {

inline float clamp_size(float v, float min_v, float max_v) {
    if (v > max_v) v = max_v;
    if (v < min_v) v = min_v;
    return v;
}

inline bool is_definite_length(Length len, bool parent_definite) noexcept {
    return len.kind == LengthKind::Px ||
           len.kind == LengthKind::Rem ||
           (len.kind == LengthKind::Percent && parent_definite);
}

inline float resolve_length(Length len, float parent_inner, float root_em, float fallback) noexcept {
    switch (len.kind) {
        case LengthKind::Px:      return len.value;
        case LengthKind::Rem:     return len.value * root_em;
        case LengthKind::Percent: return parent_inner * (len.value * 0.01f);
        case LengthKind::Content:
        case LengthKind::Auto:
        default:                  return fallback;
    }
}

inline float resolve_measure_length(Length len, float parent_inner, bool parent_definite,
                                    float root_em, float fallback) noexcept {
    switch (len.kind) {
        case LengthKind::Px:
            return len.value;
        case LengthKind::Rem:
            return len.value * root_em;
        case LengthKind::Percent:
            return parent_definite ? (parent_inner * (len.value * 0.01f)) : fallback;
        case LengthKind::Content:
        case LengthKind::Auto:
        default:
            return fallback;
    }
}

inline AlignItems resolve_align_self(AlignSelf self_align, AlignItems parent_align) noexcept {
    switch (self_align) {
        case AlignSelf::Stretch: return AlignItems::Stretch;
        case AlignSelf::Start:   return AlignItems::Start;
        case AlignSelf::Center:  return AlignItems::Center;
        case AlignSelf::End:     return AlignItems::End;
        case AlignSelf::Auto:
        default:                 return parent_align;
    }
}

struct PlacedGridItem {
    LayoutNodeId id = kInvalidLayoutNode;
    uint32_t col = 0;
    uint32_t row = 0;
    uint32_t col_span = 1;
    uint32_t row_span = 1;
};

struct GridOccupancy {
    uint32_t cols = 1;
    uint32_t rows = 0;
    std::vector<uint8_t> cells;

    void ensure_size(uint32_t min_cols, uint32_t min_rows) {
        uint32_t new_cols = std::max(cols, std::max(1u, min_cols));
        uint32_t new_rows = std::max(rows, min_rows);
        if (new_cols == cols && new_rows == rows) return;

        std::vector<uint8_t> next(static_cast<size_t>(new_cols) * new_rows, 0u);
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t c = 0; c < cols; ++c) {
                next[static_cast<size_t>(r) * new_cols + c] = cells[static_cast<size_t>(r) * cols + c];
            }
        }
        cols = new_cols;
        rows = new_rows;
        cells = std::move(next);
    }

    bool can_place(uint32_t c0, uint32_t r0, uint32_t c_span, uint32_t r_span) const {
        if (c0 + c_span > cols) return false;
        for (uint32_t r = r0; r < r0 + r_span; ++r) {
            if (r >= rows) continue;
            for (uint32_t c = c0; c < c0 + c_span; ++c) {
                if (cells[static_cast<size_t>(r) * cols + c] != 0u) return false;
            }
        }
        return true;
    }

    void occupy(uint32_t c0, uint32_t r0, uint32_t c_span, uint32_t r_span) {
        ensure_size(c0 + c_span, r0 + r_span);
        for (uint32_t r = r0; r < r0 + r_span; ++r) {
            for (uint32_t c = c0; c < c0 + c_span; ++c) {
                cells[static_cast<size_t>(r) * cols + c] = 1u;
            }
        }
    }
};

struct RawGridChild {
    LayoutNodeId id = kInvalidLayoutNode;
    int32_t col_start = -1;
    int32_t row_start = -1;
    uint32_t col_span = 1;
    uint32_t row_span = 1;
};

void resolve_grid_placements(const FlexStyle& container_style,
                             const std::vector<RawGridChild>& children,
                             std::vector<PlacedGridItem>& out_items,
                             uint32_t& out_num_cols,
                             uint32_t& out_num_rows) {
    out_items.assign(children.size(), {});
    std::vector<uint8_t> placed(children.size(), 0u);

    const bool col_flow = (container_style.grid_auto_flow == GridAutoFlow::Column ||
                           container_style.grid_auto_flow == GridAutoFlow::ColumnDense);
    const bool dense = (container_style.grid_auto_flow == GridAutoFlow::RowDense ||
                        container_style.grid_auto_flow == GridAutoFlow::ColumnDense);

    uint32_t init_cols = static_cast<uint32_t>(container_style.grid_template_columns.size());
    uint32_t init_rows = static_cast<uint32_t>(container_style.grid_template_rows.size());

    for (const auto& ch : children) {
        if (ch.col_start >= 0) {
            init_cols = std::max(init_cols, static_cast<uint32_t>(ch.col_start) + ch.col_span);
        } else {
            init_cols = std::max(init_cols, ch.col_span);
        }
        if (ch.row_start >= 0) {
            init_rows = std::max(init_rows, static_cast<uint32_t>(ch.row_start) + ch.row_span);
        } else if (col_flow) {
            init_rows = std::max(init_rows, ch.row_span);
        }
    }

    if (!col_flow && init_cols == 0) init_cols = 1;
    if (col_flow && init_rows == 0) init_rows = 1;

    GridOccupancy occ;
    occ.cols = std::max(1u, init_cols);
    occ.rows = init_rows;
    occ.cells.assign(static_cast<size_t>(occ.cols) * occ.rows, 0u);

    // 1. Place items with definite row AND definite column.
    for (size_t i = 0; i < children.size(); ++i) {
        const auto& ch = children[i];
        if (ch.row_start >= 0 && ch.col_start >= 0) {
            uint32_t c0 = static_cast<uint32_t>(ch.col_start);
            uint32_t r0 = static_cast<uint32_t>(ch.row_start);
            occ.occupy(c0, r0, ch.col_span, ch.row_span);
            out_items[i] = {ch.id, c0, r0, ch.col_span, ch.row_span};
            placed[i] = 1u;
        }
    }

    if (!col_flow) {
        // 2. Row flow: place items locked to a definite row (`row_start >= 0`, `col_start < 0`).
        uint32_t locked_row_cursor_col = 0;
        int32_t prev_locked_row = -1;
        for (size_t i = 0; i < children.size(); ++i) {
            if (placed[i]) continue;
            const auto& ch = children[i];
            if (ch.row_start < 0) continue;

            const uint32_t r0 = static_cast<uint32_t>(ch.row_start);
            uint32_t c0 = (dense || prev_locked_row != ch.row_start) ? 0u : locked_row_cursor_col;
            while (true) {
                if (c0 + ch.col_span > occ.cols) {
                    occ.ensure_size(c0 + ch.col_span, r0 + ch.row_span);
                }
                if (occ.can_place(c0, r0, ch.col_span, ch.row_span)) {
                    occ.occupy(c0, r0, ch.col_span, ch.row_span);
                    out_items[i] = {ch.id, c0, r0, ch.col_span, ch.row_span};
                    placed[i] = 1u;
                    locked_row_cursor_col = c0 + ch.col_span;
                    prev_locked_row = ch.row_start;
                    break;
                }
                ++c0;
            }
        }

        // 3. Remaining auto-placed items (either definite column or auto row & column).
        uint32_t cursor_r = 0;
        uint32_t cursor_c = 0;
        for (size_t i = 0; i < children.size(); ++i) {
            if (placed[i]) continue;
            const auto& ch = children[i];
            if (dense) {
                cursor_r = 0;
                cursor_c = 0;
            }

            if (ch.col_start >= 0) {
                const uint32_t c0 = static_cast<uint32_t>(ch.col_start);
                if (c0 < cursor_c) {
                    ++cursor_r;
                    cursor_c = 0;
                }
                uint32_t r0 = cursor_r;
                while (!occ.can_place(c0, r0, ch.col_span, ch.row_span)) {
                    ++r0;
                }
                occ.occupy(c0, r0, ch.col_span, ch.row_span);
                out_items[i] = {ch.id, c0, r0, ch.col_span, ch.row_span};
                placed[i] = 1u;
                if (!dense) {
                    cursor_r = r0;
                    cursor_c = c0 + ch.col_span;
                    if (cursor_c >= occ.cols) {
                        cursor_c = 0;
                        ++cursor_r;
                    }
                }
            } else {
                const uint32_t span_c = std::min(ch.col_span, occ.cols);
                uint32_t r0 = cursor_r;
                uint32_t c0 = cursor_c;
                while (true) {
                    if (c0 + span_c > occ.cols) {
                        c0 = 0;
                        ++r0;
                    }
                    if (occ.can_place(c0, r0, span_c, ch.row_span)) {
                        occ.occupy(c0, r0, span_c, ch.row_span);
                        out_items[i] = {ch.id, c0, r0, span_c, ch.row_span};
                        placed[i] = 1u;
                        if (!dense) {
                            cursor_r = r0;
                            cursor_c = c0 + span_c;
                            if (cursor_c >= occ.cols) {
                                cursor_c = 0;
                                ++cursor_r;
                            }
                        }
                        break;
                    }
                    ++c0;
                }
            }
        }
    } else {
        // Column flow: place items locked to a definite column (`col_start >= 0`, `row_start < 0`).
        uint32_t locked_col_cursor_row = 0;
        int32_t prev_locked_col = -1;
        for (size_t i = 0; i < children.size(); ++i) {
            if (placed[i]) continue;
            const auto& ch = children[i];
            if (ch.col_start < 0) continue;

            const uint32_t c0 = static_cast<uint32_t>(ch.col_start);
            uint32_t r0 = (dense || prev_locked_col != ch.col_start) ? 0u : locked_col_cursor_row;
            while (true) {
                if (r0 + ch.row_span > occ.rows) {
                    occ.ensure_size(c0 + ch.col_span, r0 + ch.row_span);
                }
                if (occ.can_place(c0, r0, ch.col_span, ch.row_span)) {
                    occ.occupy(c0, r0, ch.col_span, ch.row_span);
                    out_items[i] = {ch.id, c0, r0, ch.col_span, ch.row_span};
                    placed[i] = 1u;
                    locked_col_cursor_row = r0 + ch.row_span;
                    prev_locked_col = ch.col_start;
                    break;
                }
                ++r0;
            }
        }

        // Remaining auto-placed items in column-major order.
        uint32_t cursor_c = 0;
        uint32_t cursor_r = 0;
        for (size_t i = 0; i < children.size(); ++i) {
            if (placed[i]) continue;
            const auto& ch = children[i];
            if (dense) {
                cursor_c = 0;
                cursor_r = 0;
            }

            if (ch.row_start >= 0) {
                const uint32_t r0 = static_cast<uint32_t>(ch.row_start);
                if (r0 < cursor_r) {
                    ++cursor_c;
                    cursor_r = 0;
                }
                uint32_t c0 = cursor_c;
                while (true) {
                    if (c0 + ch.col_span > occ.cols) {
                        occ.ensure_size(c0 + ch.col_span, std::max(occ.rows, r0 + ch.row_span));
                    }
                    if (occ.can_place(c0, r0, ch.col_span, ch.row_span)) {
                        occ.occupy(c0, r0, ch.col_span, ch.row_span);
                        out_items[i] = {ch.id, c0, r0, ch.col_span, ch.row_span};
                        placed[i] = 1u;
                        if (!dense) {
                            cursor_c = c0;
                            cursor_r = r0 + ch.row_span;
                            if (cursor_r >= occ.rows) {
                                cursor_r = 0;
                                ++cursor_c;
                            }
                        }
                        break;
                    }
                    ++c0;
                }
            } else {
                const uint32_t span_r = std::min(ch.row_span, std::max(1u, occ.rows));
                uint32_t c0 = cursor_c;
                uint32_t r0 = cursor_r;
                while (true) {
                    if (r0 + span_r > occ.rows) {
                        r0 = 0;
                        ++c0;
                    }
                    if (c0 + ch.col_span > occ.cols) {
                        occ.ensure_size(c0 + ch.col_span, occ.rows);
                    }
                    if (occ.can_place(c0, r0, ch.col_span, span_r)) {
                        occ.occupy(c0, r0, ch.col_span, span_r);
                        out_items[i] = {ch.id, c0, r0, ch.col_span, span_r};
                        placed[i] = 1u;
                        if (!dense) {
                            cursor_c = c0;
                            cursor_r = r0 + span_r;
                            if (cursor_r >= occ.rows) {
                                cursor_r = 0;
                                ++cursor_c;
                            }
                        }
                        break;
                    }
                    ++r0;
                }
            }
        }
    }

    out_num_cols = std::max(static_cast<uint32_t>(container_style.grid_template_columns.size()),
                            children.empty() ? 0u : occ.cols);
    out_num_rows = std::max(static_cast<uint32_t>(container_style.grid_template_rows.size()), occ.rows);
}

struct TrackSolveItem {
    uint32_t start = 0;
    uint32_t span = 1;
    float natural_extent = 0.0f;
    float min_extent = 0.0f;
};

struct TrackState {
    float base = 0.0f;
    float limit = std::numeric_limits<float>::infinity();
    float fr = 0.0f;
    bool intrinsic_min = false;
    bool auto_grow = false;
};

void compute_grid_tracks(uint32_t num_tracks,
                         const std::vector<GridTrackSize>& template_tracks,
                         GridTrackSize auto_track_def,
                         float avail_extent,
                         bool container_definite,
                         float gap,
                         float root_em,
                         bool stretch_auto_tracks,
                         const std::vector<TrackSolveItem>& items,
                         std::vector<float>& out_sizes) {
    out_sizes.assign(num_tracks, 0.0f);
    if (num_tracks == 0) return;

    std::vector<TrackState> tracks(num_tracks);
    bool has_any_fr = false;

    auto eval_fixed_base = [&](GridTrackBase tb, bool& is_fixed, float& fixed_val) {
        is_fixed = false;
        fixed_val = 0.0f;
        switch (tb.kind) {
            case GridTrackKind::Px:
                is_fixed = true;
                fixed_val = std::max(0.0f, tb.value);
                break;
            case GridTrackKind::Rem:
                is_fixed = true;
                fixed_val = std::max(0.0f, tb.value * root_em);
                break;
            case GridTrackKind::Percent:
                if (container_definite) {
                    is_fixed = true;
                    fixed_val = std::max(0.0f, avail_extent * (tb.value * 0.01f));
                }
                break;
            default:
                break;
        }
    };

    for (uint32_t t = 0; t < num_tracks; ++t) {
        const GridTrackSize def = (t < template_tracks.size()) ? template_tracks[t] : auto_track_def;
        TrackState& st = tracks[t];

        switch (def.kind) {
            case GridTrackKind::Px:
                st.base = std::max(0.0f, def.value);
                st.limit = st.base;
                break;
            case GridTrackKind::Rem:
                st.base = std::max(0.0f, def.value * root_em);
                st.limit = st.base;
                break;
            case GridTrackKind::Percent:
                if (container_definite) {
                    st.base = std::max(0.0f, avail_extent * (def.value * 0.01f));
                    st.limit = st.base;
                } else {
                    st.intrinsic_min = true;
                    st.auto_grow = true;
                }
                break;
            case GridTrackKind::Fr:
                st.fr = std::max(0.0f, def.value);
                st.base = 0.0f;
                st.limit = std::numeric_limits<float>::infinity();
                if (!container_definite) {
                    st.intrinsic_min = true;
                }
                if (st.fr > 0.0f) has_any_fr = true;
                break;
            case GridTrackKind::MinContent:
            case GridTrackKind::MaxContent:
                st.intrinsic_min = true;
                st.auto_grow = false;
                break;
            case GridTrackKind::MinMax: {
                bool min_fixed = false;
                float min_v = 0.0f;
                eval_fixed_base(def.min_track, min_fixed, min_v);
                if (min_fixed) {
                    st.base = min_v;
                } else if (def.min_track.kind != GridTrackKind::Fr) {
                    st.intrinsic_min = true;
                }

                bool max_fixed = false;
                float max_v = 0.0f;
                eval_fixed_base(def.max_track, max_fixed, max_v);
                if (max_fixed) {
                    st.limit = std::max(st.base, max_v);
                } else if (def.max_track.kind == GridTrackKind::Fr) {
                    st.fr = std::max(0.0f, def.max_track.value);
                    st.limit = std::numeric_limits<float>::infinity();
                    if (!container_definite) st.intrinsic_min = true;
                    if (st.fr > 0.0f) has_any_fr = true;
                } else {
                    st.limit = std::numeric_limits<float>::infinity();
                    if (def.max_track.kind == GridTrackKind::Auto) {
                        st.auto_grow = true;
                    }
                }
                break;
            }
            case GridTrackKind::Auto:
            default:
                st.intrinsic_min = true;
                st.auto_grow = true;
                break;
        }
    }

    // 1. Single-span item contributions (`span == 1`).
    for (const auto& it : items) {
        if (it.span != 1 || it.start >= num_tracks) continue;
        TrackState& st = tracks[it.start];
        if (st.intrinsic_min) {
            st.base = std::max(st.base, std::min(it.natural_extent, st.limit));
        } else if (st.fr > 0.0f && it.min_extent > 0.0f) {
            st.base = std::max(st.base, std::min(it.min_extent, st.limit));
        }
    }

    // 2. Multi-span item contributions (`span > 1`).
    for (const auto& it : items) {
        if (it.span <= 1 || it.start >= num_tracks) continue;
        const uint32_t end_t = std::min(num_tracks, it.start + it.span);
        const uint32_t eff_span = end_t - it.start;
        if (eff_span == 0) continue;

        float current_sum = gap * static_cast<float>(eff_span - 1);
        uint32_t intrinsic_count = 0;
        uint32_t fr_count = 0;
        for (uint32_t t = it.start; t < end_t; ++t) {
            current_sum += tracks[t].base;
            if (tracks[t].intrinsic_min && tracks[t].base < tracks[t].limit) {
                ++intrinsic_count;
            } else if (!container_definite && tracks[t].fr > 0.0f) {
                ++fr_count;
            }
        }

        const float target_ext = (intrinsic_count > 0 || !container_definite) ? it.natural_extent : it.min_extent;
        float deficit = target_ext - current_sum;
        if (deficit <= 0.001f) continue;

        if (intrinsic_count > 0) {
            const float share = deficit / static_cast<float>(intrinsic_count);
            for (uint32_t t = it.start; t < end_t; ++t) {
                if (tracks[t].intrinsic_min && tracks[t].base < tracks[t].limit) {
                    tracks[t].base = std::min(tracks[t].limit, tracks[t].base + share);
                }
            }
        } else if (fr_count > 0) {
            const float share = deficit / static_cast<float>(fr_count);
            for (uint32_t t = it.start; t < end_t; ++t) {
                if (tracks[t].fr > 0.0f) {
                    tracks[t].base += share;
                }
            }
        }
    }

    const float total_gaps = (num_tracks > 1) ? gap * static_cast<float>(num_tracks - 1) : 0.0f;

    if (!container_definite) {
        // When measuring an intrinsic container with `fr` tracks, preserve relative `fr` proportions
        // across flexible tracks so a `1fr 2fr` grid measures wide enough for its densest track.
        if (has_any_fr) {
            float max_unit = 0.0f;
            for (const auto& st : tracks) {
                if (st.fr > 0.0f) {
                    max_unit = std::max(max_unit, st.base / st.fr);
                }
            }
            for (auto& st : tracks) {
                if (st.fr > 0.0f) {
                    st.base = std::max(st.base, max_unit * st.fr);
                }
            }
        }
        for (uint32_t t = 0; t < num_tracks; ++t) {
            out_sizes[t] = tracks[t].base;
        }
        return;
    }

    // 3. Definite container: expand flexible `fr` tracks using iterative CSS Grid `fr` freeze resolution.
    if (has_any_fr) {
        float non_fr_sum = total_gaps;
        std::vector<uint8_t> frozen(num_tracks, 0u);
        for (uint32_t t = 0; t < num_tracks; ++t) {
            if (tracks[t].fr <= 0.0f) {
                non_fr_sum += tracks[t].base;
                frozen[t] = 1u;
            }
        }

        float avail_for_fr = std::max(0.0f, avail_extent - non_fr_sum);
        for (uint32_t iter = 0; iter < num_tracks + 1; ++iter) {
            float fr_sum = 0.0f;
            for (uint32_t t = 0; t < num_tracks; ++t) {
                if (!frozen[t]) fr_sum += tracks[t].fr;
            }
            if (fr_sum <= 1e-6f) break;

            const float unit = avail_for_fr / std::max(1.0f, fr_sum);
            bool any_frozen = false;
            for (uint32_t t = 0; t < num_tracks; ++t) {
                if (frozen[t]) continue;
                const float hypothetical = tracks[t].fr * unit;
                if (hypothetical < tracks[t].base) {
                    frozen[t] = 1u;
                    avail_for_fr = std::max(0.0f, avail_for_fr - tracks[t].base);
                    any_frozen = true;
                }
            }
            if (!any_frozen) {
                for (uint32_t t = 0; t < num_tracks; ++t) {
                    if (!frozen[t]) {
                        tracks[t].base = std::min(tracks[t].limit, tracks[t].fr * unit);
                    }
                }
                break;
            }
        }
    } else if (stretch_auto_tracks) {
        // 4. Stretch `Auto` tracks into remaining free space when no `fr` tracks exist and alignment is Stretch.
        float used = total_gaps;
        uint32_t growable = 0;
        for (const auto& st : tracks) {
            used += st.base;
            if (st.auto_grow && st.base < st.limit) ++growable;
        }
        float free_space = avail_extent - used;
        for (uint32_t iter = 0; iter < num_tracks && free_space > 0.01f && growable > 0; ++iter) {
            const float share = free_space / static_cast<float>(growable);
            float consumed = 0.0f;
            growable = 0;
            for (auto& st : tracks) {
                if (!st.auto_grow || st.base >= st.limit) continue;
                const float next = std::min(st.limit, st.base + share);
                consumed += (next - st.base);
                st.base = next;
                if (st.base < st.limit) ++growable;
            }
            free_space -= consumed;
            if (consumed <= 1e-4f) break;
        }
    }

    for (uint32_t t = 0; t < num_tracks; ++t) {
        out_sizes[t] = tracks[t].base;
    }
}

void compute_track_offsets(const std::vector<float>& sizes,
                           float avail_extent,
                           float base_gap,
                           JustifyContent mode,
                           std::vector<float>& out_offsets,
                           float& out_effective_gap) {
    out_offsets.assign(sizes.size(), 0.0f);
    out_effective_gap = base_gap;
    if (sizes.empty()) return;

    float used = base_gap * static_cast<float>(sizes.size() - 1);
    for (float s : sizes) used += s;
    const float free_space = std::max(0.0f, avail_extent - used);

    float cursor = 0.0f;
    float extra_gap = 0.0f;
    switch (mode) {
        case JustifyContent::Start:
            break;
        case JustifyContent::Center:
            cursor = free_space * 0.5f;
            break;
        case JustifyContent::End:
            cursor = free_space;
            break;
        case JustifyContent::SpaceBetween:
            if (sizes.size() > 1) extra_gap = free_space / static_cast<float>(sizes.size() - 1);
            break;
        case JustifyContent::SpaceAround:
            extra_gap = free_space / static_cast<float>(sizes.size());
            cursor = extra_gap * 0.5f;
            break;
    }

    out_effective_gap = base_gap + extra_gap;
    for (size_t i = 0; i < sizes.size(); ++i) {
        out_offsets[i] = cursor;
        cursor += sizes[i] + out_effective_gap;
    }
}

JustifyContent align_content_to_justify(AlignContent ac) noexcept {
    switch (ac) {
        case AlignContent::Center:       return JustifyContent::Center;
        case AlignContent::End:          return JustifyContent::End;
        case AlignContent::SpaceBetween: return JustifyContent::SpaceBetween;
        case AlignContent::SpaceAround:  return JustifyContent::SpaceAround;
        case AlignContent::Stretch:
        case AlignContent::Start:
        default:                         return JustifyContent::Start;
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

void LayoutTree::compute(LayoutNodeId root, Size viewport, float root_font_size_px) {
    set_root_font_size(root_font_size_px);
    compute(root, viewport);
}

void LayoutTree::compute(LayoutNodeId root, Size viewport) {
    if (root == kInvalidLayoutNode || root >= nodes_.size()) return;
    measure_pass(root, viewport.width, viewport.height, true, true);

    const FlexStyle& rs = nodes_[root].style;
    float rw = resolve_length(rs.width, viewport.width, root_font_size_,
                              rs.flex_grow > 0.0f ? viewport.width : std::min(nodes_[root].measured_w, viewport.width));
    float rh = resolve_length(rs.height, viewport.height, root_font_size_,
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

void LayoutTree::measure_grid(LayoutNodeId id,
                              float inner_avail_w, float inner_avail_h,
                              bool self_def_w, bool self_def_h,
                              float& out_grid_w, float& out_grid_h) {
    Node& node = nodes_[id];
    const FlexStyle s = node.style;
    const float col_gap = (s.column_gap >= 0.0f) ? s.column_gap : s.gap;
    const float row_gap = (s.row_gap >= 0.0f) ? s.row_gap : s.gap;

    std::vector<RawGridChild> raw_children;
    raw_children.reserve(node.child_count);
    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        measure_pass(c, inner_avail_w, inner_avail_h, self_def_w, self_def_h);
        const FlexStyle& cs = nodes_[c].style;
        if (cs.absolute) continue;
        raw_children.push_back({
            c,
            cs.grid_column.start,
            cs.grid_row.start,
            std::max(1u, cs.grid_column.span),
            std::max(1u, cs.grid_row.span)
        });
    }

    std::vector<PlacedGridItem> placed;
    uint32_t num_cols = 0;
    uint32_t num_rows = 0;
    resolve_grid_placements(s, raw_children, placed, num_cols, num_rows);

    std::vector<TrackSolveItem> col_items;
    col_items.reserve(placed.size());
    for (const auto& p : placed) {
        const Node& cn = nodes_[p.id];
        const float mh = cn.style.margin.horizontal();
        col_items.push_back({p.col, p.col_span, cn.measured_w + mh, cn.style.min_width + mh});
    }

    std::vector<float> col_sizes;
    compute_grid_tracks(num_cols, s.grid_template_columns, s.grid_auto_columns,
                        inner_avail_w, self_def_w, col_gap, root_font_size_,
                        /*stretch_auto_tracks=*/false, col_items, col_sizes);

    // Re-measure children against their resolved column span width so wrapped content yields exact row heights.
    for (const auto& p : placed) {
        float cell_w = 0.0f;
        const uint32_t end_c = std::min(num_cols, p.col + p.col_span);
        for (uint32_t c = p.col; c < end_c; ++c) cell_w += col_sizes[c];
        if (end_c > p.col + 1) cell_w += col_gap * static_cast<float>(end_c - p.col - 1);
        const float child_avail_w = std::max(0.0f, cell_w - nodes_[p.id].style.margin.horizontal());
        measure_pass(p.id, child_avail_w, inner_avail_h, true, self_def_h);
    }

    std::vector<TrackSolveItem> row_items;
    row_items.reserve(placed.size());
    for (const auto& p : placed) {
        const Node& cn = nodes_[p.id];
        const float mv = cn.style.margin.vertical();
        row_items.push_back({p.row, p.row_span, cn.measured_h + mv, cn.style.min_height + mv});
    }

    std::vector<float> row_sizes;
    compute_grid_tracks(num_rows, s.grid_template_rows, s.grid_auto_rows,
                        inner_avail_h, self_def_h, row_gap, root_font_size_,
                        /*stretch_auto_tracks=*/false, row_items, row_sizes);

    out_grid_w = (num_cols > 1) ? col_gap * static_cast<float>(num_cols - 1) : 0.0f;
    for (float w : col_sizes) out_grid_w += w;

    out_grid_h = (num_rows > 1) ? row_gap * static_cast<float>(num_rows - 1) : 0.0f;
    for (float h : row_sizes) out_grid_h += h;
}

void LayoutTree::measure_pass(LayoutNodeId id, float avail_w, float avail_h, bool definite_w, bool definite_h) {
    Node& node = nodes_[id];
    const FlexStyle& s = node.style;

    bool self_def_w = is_definite_length(s.width, definite_w);
    bool self_def_h = is_definite_length(s.height, definite_h);

    float self_w = self_def_w
        ? clamp_size(resolve_length(s.width, avail_w, root_font_size_, 0.0f), s.min_width, s.max_width)
        : avail_w;
    float self_h = self_def_h
        ? clamp_size(resolve_length(s.height, avail_h, root_font_size_, 0.0f), s.min_height, s.max_height)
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

    const float inner_avail_w = std::max(0.0f, self_w - s.padding.horizontal());
    const float inner_avail_h = std::max(0.0f, self_h - s.padding.vertical());

    float flow_w = 0.0f;
    float flow_h = 0.0f;

    if (s.display == DisplayMode::Grid) {
        measure_grid(id, inner_avail_w, inner_avail_h, self_def_w, self_def_h, flow_w, flow_h);
    } else {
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
            if (cn.style.flex_basis.is_fixed()) {
                const float fb = resolve_length(cn.style.flex_basis, 0.0f, root_font_size_, 0.0f);
                if (is_row) item_w = clamp_size(fb, cn.style.min_width, cn.style.max_width);
                else        item_h = clamp_size(fb, cn.style.min_height, cn.style.max_height);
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

        flow_w = is_row ? max_line_main : total_cross;
        flow_h = is_row ? total_cross : max_line_main;
    }

    const FlexStyle& s_ref = nodes_[id].style;
    float content_w = std::max(s_ref.intrinsic_width, flow_w) + s_ref.padding.horizontal();
    float content_h = std::max(s_ref.intrinsic_height, flow_h) + s_ref.padding.vertical();

    float final_w = resolve_measure_length(s_ref.width, avail_w, definite_w, root_font_size_, content_w);
    float final_h = resolve_measure_length(s_ref.height, avail_h, definite_h, root_font_size_, content_h);

    if (s_ref.aspect_ratio > 0.0f) {
        const bool has_w = is_definite_length(s_ref.width, definite_w);
        const bool has_h = is_definite_length(s_ref.height, definite_h);
        if (has_w && !has_h && s_ref.height.kind == LengthKind::Auto) {
            final_w = clamp_size(final_w, s_ref.min_width, s_ref.max_width);
            final_h = final_w / s_ref.aspect_ratio;
        } else if (has_h && !has_w && s_ref.width.kind == LengthKind::Auto) {
            final_h = clamp_size(final_h, s_ref.min_height, s_ref.max_height);
            final_w = final_h * s_ref.aspect_ratio;
        }
    }

    nodes_[id].measured_w = clamp_size(final_w, s_ref.min_width, s_ref.max_width);
    nodes_[id].measured_h = clamp_size(final_h, s_ref.min_height, s_ref.max_height);
}

void LayoutTree::arrange_grid(LayoutNodeId id, Rect rect) {
    Node& node = nodes_[id];
    const FlexStyle s = node.style;
    const float inner_x = rect.x + s.padding.left;
    const float inner_y = rect.y + s.padding.top;
    const float inner_w = std::max(0.0f, rect.w - s.padding.horizontal());
    const float inner_h = std::max(0.0f, rect.h - s.padding.vertical());
    const float col_gap = (s.column_gap >= 0.0f) ? s.column_gap : s.gap;
    const float row_gap = (s.row_gap >= 0.0f) ? s.row_gap : s.gap;

    std::vector<RawGridChild> raw_children;
    raw_children.reserve(node.child_count);
    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const FlexStyle& cs = nodes_[c].style;
        if (cs.absolute) continue;
        raw_children.push_back({
            c,
            cs.grid_column.start,
            cs.grid_row.start,
            std::max(1u, cs.grid_column.span),
            std::max(1u, cs.grid_row.span)
        });
    }

    std::vector<PlacedGridItem> placed;
    uint32_t num_cols = 0;
    uint32_t num_rows = 0;
    resolve_grid_placements(s, raw_children, placed, num_cols, num_rows);

    std::vector<TrackSolveItem> col_items;
    col_items.reserve(placed.size());
    for (const auto& p : placed) {
        const Node& cn = nodes_[p.id];
        const float mh = cn.style.margin.horizontal();
        col_items.push_back({p.col, p.col_span, cn.measured_w + mh, cn.style.min_width + mh});
    }

    std::vector<float> col_sizes;
    compute_grid_tracks(num_cols, s.grid_template_columns, s.grid_auto_columns,
                        inner_w, !s.overflow_x_scroll, col_gap, root_font_size_,
                        /*stretch_auto_tracks=*/false, col_items, col_sizes);

    // Re-measure children against their resolved column span width before solving rows.
    for (const auto& p : placed) {
        float cell_w = 0.0f;
        const uint32_t end_c = std::min(num_cols, p.col + p.col_span);
        for (uint32_t c = p.col; c < end_c; ++c) cell_w += col_sizes[c];
        if (end_c > p.col + 1) cell_w += col_gap * static_cast<float>(end_c - p.col - 1);
        const float child_avail_w = std::max(0.0f, cell_w - nodes_[p.id].style.margin.horizontal());
        measure_pass(p.id, child_avail_w, inner_h, true, !s.overflow_y_scroll);
    }

    std::vector<TrackSolveItem> row_items;
    row_items.reserve(placed.size());
    for (const auto& p : placed) {
        const Node& cn = nodes_[p.id];
        const float mv = cn.style.margin.vertical();
        row_items.push_back({p.row, p.row_span, cn.measured_h + mv, cn.style.min_height + mv});
    }

    std::vector<float> row_sizes;
    const bool stretch_rows = !s.overflow_y_scroll && (s.align_content == AlignContent::Stretch);
    compute_grid_tracks(num_rows, s.grid_template_rows, s.grid_auto_rows,
                        inner_h, !s.overflow_y_scroll, row_gap, root_font_size_,
                        stretch_rows, row_items, row_sizes);

    std::vector<float> col_offsets;
    float eff_col_gap = col_gap;
    compute_track_offsets(col_sizes, inner_w, col_gap, s.justify_content, col_offsets, eff_col_gap);

    std::vector<float> row_offsets;
    float eff_row_gap = row_gap;
    compute_track_offsets(row_sizes, inner_h, row_gap, align_content_to_justify(s.align_content),
                          row_offsets, eff_row_gap);

    float max_rel_right = s.padding.left;
    float max_rel_bottom = s.padding.top;
    if (!col_sizes.empty()) {
        max_rel_right = std::max(max_rel_right, s.padding.left + col_offsets.back() + col_sizes.back());
    }
    if (!row_sizes.empty()) {
        max_rel_bottom = std::max(max_rel_bottom, s.padding.top + row_offsets.back() + row_sizes.back());
    }

    for (const auto& p : placed) {
        const Node& cn = nodes_[p.id];
        const FlexStyle& cs = cn.style;
        if (p.col >= num_cols || p.row >= num_rows) continue;

        const uint32_t end_c = std::min(num_cols, p.col + p.col_span);
        const uint32_t end_r = std::min(num_rows, p.row + p.row_span);

        float cell_w = 0.0f;
        for (uint32_t c = p.col; c < end_c; ++c) cell_w += col_sizes[c];
        if (end_c > p.col + 1) cell_w += eff_col_gap * static_cast<float>(end_c - p.col - 1);

        float cell_h = 0.0f;
        for (uint32_t r = p.row; r < end_r; ++r) cell_h += row_sizes[r];
        if (end_r > p.row + 1) cell_h += eff_row_gap * static_cast<float>(end_r - p.row - 1);

        const float cell_x = inner_x + col_offsets[p.col];
        const float cell_y = inner_y + row_offsets[p.row];

        const float avail_item_w = std::max(0.0f, cell_w - cs.margin.horizontal());
        const float avail_item_h = std::max(0.0f, cell_h - cs.margin.vertical());
        const AlignItems eff_justify = resolve_align_self(cs.justify_self, s.justify_items);
        const AlignItems eff_align = resolve_align_self(cs.align_self, s.align_items);

        const bool def_w = is_definite_length(cs.width, true);
        const bool def_h = is_definite_length(cs.height, true);

        float item_w = 0.0f;
        if (def_w) {
            item_w = resolve_length(cs.width, avail_item_w, root_font_size_, cn.measured_w);
        } else if (eff_justify == AlignItems::Stretch && !(cs.aspect_ratio > 0.0f && def_h)) {
            item_w = avail_item_w;
        } else {
            item_w = cn.measured_w;
        }
        item_w = clamp_size(item_w, cs.min_width, cs.max_width);

        float item_h = 0.0f;
        if (def_h) {
            item_h = resolve_length(cs.height, avail_item_h, root_font_size_, cn.measured_h);
        } else if (cs.aspect_ratio > 0.0f && (def_w || eff_justify == AlignItems::Stretch)) {
            item_h = item_w / cs.aspect_ratio;
        } else if (eff_align == AlignItems::Stretch) {
            item_h = avail_item_h;
        } else {
            item_h = cn.measured_h;
        }
        item_h = clamp_size(item_h, cs.min_height, cs.max_height);

        if (cs.aspect_ratio > 0.0f && !def_w && (def_h || eff_align == AlignItems::Stretch) && eff_justify != AlignItems::Stretch) {
            item_w = clamp_size(item_h * cs.aspect_ratio, cs.min_width, cs.max_width);
        }

        float offset_x = cs.margin.left;
        switch (eff_justify) {
            case AlignItems::Start:
            case AlignItems::Stretch:
                break;
            case AlignItems::Center:
                offset_x += (avail_item_w - item_w) * 0.5f;
                break;
            case AlignItems::End:
                offset_x += (avail_item_w - item_w);
                break;
        }

        float offset_y = cs.margin.top;
        switch (eff_align) {
            case AlignItems::Start:
            case AlignItems::Stretch:
                break;
            case AlignItems::Center:
                offset_y += (avail_item_h - item_h) * 0.5f;
                break;
            case AlignItems::End:
                offset_y += (avail_item_h - item_h);
                break;
        }

        const Rect child_rect{cell_x + offset_x, cell_y + offset_y, item_w, item_h};
        max_rel_right = std::max(max_rel_right, (child_rect.right() - rect.x) + cs.margin.right);
        max_rel_bottom = std::max(max_rel_bottom, (child_rect.bottom() - rect.y) + cs.margin.bottom);
        arrange_pass(p.id, child_rect);
    }

    nodes_[id].content_width = std::max(rect.w, max_rel_right + s.padding.right);
    nodes_[id].content_height = std::max(rect.h, max_rel_bottom + s.padding.bottom);
    arrange_absolute_children(id, rect);
}

void LayoutTree::arrange_absolute_children(LayoutNodeId id, Rect rect) {
    for (LayoutNodeId c = nodes_[id].first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const FlexStyle& cs = nodes_[c].style;
        if (!cs.absolute) continue;

        const bool has_left = cs.has_abs_left || (cs.abs_left != 0.0f) || !cs.abs_right.has_value();
        const bool has_top = cs.has_abs_top || (cs.abs_top != 0.0f) || !cs.abs_bottom.has_value();

        float cw = 0.0f;
        if (is_definite_length(cs.width, true)) {
            cw = resolve_length(cs.width, rect.w, root_font_size_, nodes_[c].measured_w);
        } else if (has_left && cs.abs_right.has_value()) {
            cw = std::max(0.0f, rect.w - cs.abs_left - *cs.abs_right);
        } else {
            cw = nodes_[c].measured_w;
        }

        float ch = 0.0f;
        if (is_definite_length(cs.height, true)) {
            ch = resolve_length(cs.height, rect.h, root_font_size_, nodes_[c].measured_h);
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

void LayoutTree::arrange_pass(LayoutNodeId id, Rect rect) {
    Node& node = nodes_[id];
    node.bounds = rect;
    node.content_width = rect.w;
    node.content_height = rect.h;

    if (node.child_count == 0) return;

    if (node.style.display == DisplayMode::Grid) {
        arrange_grid(id, rect);
        return;
    }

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
        if (is_definite_length(cs.flex_basis, true)) {
            basis = resolve_length(cs.flex_basis, inner_main, root_font_size_, measured_main);
        } else if (cs.flex_basis.kind == LengthKind::Content) {
            basis = measured_main;
        } else if (is_definite_length(main_len, true)) {
            basis = resolve_length(main_len, inner_main, root_font_size_, measured_main);
        } else if (cs.aspect_ratio > 0.0f) {
            const Length cross_len = is_row ? cs.height : cs.width;
            if (is_definite_length(cross_len, true)) {
                float def_cross = resolve_length(cross_len, inner_cross, root_font_size_, 0.0f);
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
            if (is_definite_length(len_c, true)) {
                item_c = clamp_size(resolve_length(len_c, inner_cross, root_font_size_, 0.0f), min_item_c, max_item_c);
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
            if (is_definite_length(len_c, true)) {
                child_cross = clamp_size(resolve_length(len_c, line.final_cross, root_font_size_, 0.0f), min_c, max_c);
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
    arrange_absolute_children(id, rect);
}

} // namespace prismaui
