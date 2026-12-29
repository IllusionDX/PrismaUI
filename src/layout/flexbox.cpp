#include "prismaui/layout/flexbox.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace prismaui {

namespace {

inline float clamp_size(float v, float min_v, float max_v) noexcept {
    if (v > max_v) v = max_v;
    if (v < min_v) v = min_v;
    return v;
}

inline float normalize_float_zero(float v) noexcept {
    return (v == 0.0f) ? 0.0f : v;
}

inline bool float_bits_equal(float a, float b) noexcept {
    uint32_t ua = 0;
    uint32_t ub = 0;
    std::memcpy(&ua, &a, sizeof(float));
    std::memcpy(&ub, &b, sizeof(float));
    return ua == ub;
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

struct GridOccupancyView {
    uint32_t cols = 1;
    uint32_t rows = 0;
    std::vector<uint8_t>& cells;
    std::vector<uint8_t>& scratch;

    void reset(uint32_t init_cols, uint32_t init_rows) {
        cols = std::max(1u, init_cols);
        rows = init_rows;
        cells.assign(static_cast<size_t>(cols) * rows, 0u);
    }

    void ensure_size(uint32_t min_cols, uint32_t min_rows) {
        const uint32_t new_cols = std::max(cols, std::max(1u, min_cols));
        const uint32_t new_rows = std::max(rows, min_rows);
        if (new_cols == cols && new_rows == rows) return;

        if (new_cols == cols) {
            cells.resize(static_cast<size_t>(new_cols) * new_rows, 0u);
            rows = new_rows;
            return;
        }

        scratch.assign(static_cast<size_t>(new_cols) * new_rows, 0u);
        for (uint32_t r = 0; r < rows; ++r) {
            for (uint32_t c = 0; c < cols; ++c) {
                scratch[static_cast<size_t>(r) * new_cols + c] =
                    cells[static_cast<size_t>(r) * cols + c];
            }
        }
        cols = new_cols;
        rows = new_rows;
        cells.swap(scratch);
    }

    bool can_place(uint32_t c0, uint32_t r0, uint32_t c_span, uint32_t r_span) const noexcept {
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
                             std::span<const GridTrackSize> template_columns,
                             std::span<const GridTrackSize> template_rows,
                             const std::vector<RawGridChild>& children,
                             std::vector<PlacedGridItem>& out_items,
                             std::vector<uint8_t>& scratch_placed,
                             std::vector<uint8_t>& scratch_occ_cells,
                             std::vector<uint8_t>& scratch_occ_next,
                             uint32_t& out_num_cols,
                             uint32_t& out_num_rows) {
    out_items.assign(children.size(), PlacedGridItem{});
    scratch_placed.assign(children.size(), 0u);

    const bool col_flow = (container_style.grid_auto_flow == GridAutoFlow::Column ||
                           container_style.grid_auto_flow == GridAutoFlow::ColumnDense);
    const bool dense = (container_style.grid_auto_flow == GridAutoFlow::RowDense ||
                        container_style.grid_auto_flow == GridAutoFlow::ColumnDense);

    uint32_t init_cols = static_cast<uint32_t>(template_columns.size());
    uint32_t init_rows = static_cast<uint32_t>(template_rows.size());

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

    GridOccupancyView occ{1, 0, scratch_occ_cells, scratch_occ_next};
    occ.reset(init_cols, init_rows);

    // 1. Place items with definite row AND definite column.
    for (size_t i = 0; i < children.size(); ++i) {
        const auto& ch = children[i];
        if (ch.row_start >= 0 && ch.col_start >= 0) {
            uint32_t c0 = static_cast<uint32_t>(ch.col_start);
            uint32_t r0 = static_cast<uint32_t>(ch.row_start);
            occ.occupy(c0, r0, ch.col_span, ch.row_span);
            out_items[i] = {ch.id, c0, r0, ch.col_span, ch.row_span};
            scratch_placed[i] = 1u;
        }
    }

    if (!col_flow) {
        // 2. Row flow: place items locked to a definite row (`row_start >= 0`, `col_start < 0`).
        uint32_t locked_row_cursor_col = 0;
        int32_t prev_locked_row = -1;
        for (size_t i = 0; i < children.size(); ++i) {
            if (scratch_placed[i]) continue;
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
                    scratch_placed[i] = 1u;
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
            if (scratch_placed[i]) continue;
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
                scratch_placed[i] = 1u;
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
                        scratch_placed[i] = 1u;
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
            if (scratch_placed[i]) continue;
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
                    scratch_placed[i] = 1u;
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
            if (scratch_placed[i]) continue;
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
                        scratch_placed[i] = 1u;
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
                        scratch_placed[i] = 1u;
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

    out_num_cols = std::max(static_cast<uint32_t>(template_columns.size()),
                            children.empty() ? 0u : occ.cols);
    out_num_rows = std::max(static_cast<uint32_t>(template_rows.size()), occ.rows);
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
                         std::span<const GridTrackSize> template_tracks,
                         GridTrackSize auto_track_def,
                         float avail_extent,
                         bool container_definite,
                         float gap,
                         float root_em,
                         bool stretch_auto_tracks,
                         const std::vector<TrackSolveItem>& items,
                         std::vector<float>& out_sizes,
                         std::vector<TrackState>& scratch_tracks,
                         std::vector<uint8_t>& scratch_frozen) {
    out_sizes.assign(num_tracks, 0.0f);
    if (num_tracks == 0) return;

    scratch_tracks.assign(num_tracks, TrackState{});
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
        TrackState& st = scratch_tracks[t];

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
        TrackState& st = scratch_tracks[it.start];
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
            current_sum += scratch_tracks[t].base;
            if (scratch_tracks[t].intrinsic_min && scratch_tracks[t].base < scratch_tracks[t].limit) {
                ++intrinsic_count;
            } else if (!container_definite && scratch_tracks[t].fr > 0.0f) {
                ++fr_count;
            }
        }

        const float target_ext = (intrinsic_count > 0 || !container_definite) ? it.natural_extent : it.min_extent;
        float deficit = target_ext - current_sum;
        if (deficit <= 0.001f) continue;

        if (intrinsic_count > 0) {
            const float share = deficit / static_cast<float>(intrinsic_count);
            for (uint32_t t = it.start; t < end_t; ++t) {
                if (scratch_tracks[t].intrinsic_min && scratch_tracks[t].base < scratch_tracks[t].limit) {
                    scratch_tracks[t].base = std::min(scratch_tracks[t].limit, scratch_tracks[t].base + share);
                }
            }
        } else if (fr_count > 0) {
            const float share = deficit / static_cast<float>(fr_count);
            for (uint32_t t = it.start; t < end_t; ++t) {
                if (scratch_tracks[t].fr > 0.0f) {
                    scratch_tracks[t].base += share;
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
            for (const auto& st : scratch_tracks) {
                if (st.fr > 0.0f) {
                    max_unit = std::max(max_unit, st.base / st.fr);
                }
            }
            for (auto& st : scratch_tracks) {
                if (st.fr > 0.0f) {
                    st.base = std::max(st.base, max_unit * st.fr);
                }
            }
        }
        for (uint32_t t = 0; t < num_tracks; ++t) {
            out_sizes[t] = scratch_tracks[t].base;
        }
        return;
    }

    // 3. Definite container: expand flexible `fr` tracks using iterative CSS Grid `fr` freeze resolution.
    if (has_any_fr) {
        float non_fr_sum = total_gaps;
        scratch_frozen.assign(num_tracks, 0u);
        for (uint32_t t = 0; t < num_tracks; ++t) {
            if (scratch_tracks[t].fr <= 0.0f) {
                non_fr_sum += scratch_tracks[t].base;
                scratch_frozen[t] = 1u;
            }
        }

        float avail_for_fr = std::max(0.0f, avail_extent - non_fr_sum);
        for (uint32_t iter = 0; iter < num_tracks + 1; ++iter) {
            float fr_sum = 0.0f;
            for (uint32_t t = 0; t < num_tracks; ++t) {
                if (!scratch_frozen[t]) fr_sum += scratch_tracks[t].fr;
            }
            if (fr_sum <= 1e-6f) break;

            const float unit = avail_for_fr / std::max(1.0f, fr_sum);
            bool any_frozen = false;
            for (uint32_t t = 0; t < num_tracks; ++t) {
                if (scratch_frozen[t]) continue;
                const float hypothetical = scratch_tracks[t].fr * unit;
                if (hypothetical < scratch_tracks[t].base) {
                    scratch_frozen[t] = 1u;
                    avail_for_fr = std::max(0.0f, avail_for_fr - scratch_tracks[t].base);
                    any_frozen = true;
                }
            }
            if (!any_frozen) {
                for (uint32_t t = 0; t < num_tracks; ++t) {
                    if (!scratch_frozen[t]) {
                        scratch_tracks[t].base = std::min(scratch_tracks[t].limit, scratch_tracks[t].fr * unit);
                    }
                }
                break;
            }
        }
    } else if (stretch_auto_tracks) {
        // 4. Stretch `Auto` tracks into remaining free space when no `fr` tracks exist and alignment is Stretch.
        float used = total_gaps;
        uint32_t growable = 0;
        for (const auto& st : scratch_tracks) {
            used += st.base;
            if (st.auto_grow && st.base < st.limit) ++growable;
        }
        float free_space = avail_extent - used;
        for (uint32_t iter = 0; iter < num_tracks && free_space > 0.01f && growable > 0; ++iter) {
            const float share = free_space / static_cast<float>(growable);
            float consumed = 0.0f;
            growable = 0;
            for (auto& st : scratch_tracks) {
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
        out_sizes[t] = scratch_tracks[t].base;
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

struct FlexChildSlot {
    LayoutNodeId id = kInvalidLayoutNode;
    float basis_main = 0.0f;
    float margin_main = 0.0f;
    float min_main = 0.0f;
    float max_main = 0.0f;
    float grow = 0.0f;
    float shrink = 1.0f;
    float final_main = 0.0f;
    bool frozen = false;
};

struct FlexLineSlot {
    size_t start = 0;
    size_t count = 0;
    float natural_cross = 0.0f;
    float final_cross = 0.0f;
};

struct ScratchDepthGuard {
    uint32_t& depth;
    explicit ScratchDepthGuard(uint32_t& d) noexcept : depth(d) { ++depth; }
    ~ScratchDepthGuard() noexcept { --depth; }
};

} // namespace

struct LayoutTree::GridScratch {
    std::vector<RawGridChild> raw_children;
    std::vector<PlacedGridItem> placed;
    std::vector<uint8_t> placed_flags;
    std::vector<uint8_t> occ_cells;
    std::vector<uint8_t> occ_next;
    std::vector<TrackSolveItem> col_items;
    std::vector<float> col_sizes;
    std::vector<TrackSolveItem> row_items;
    std::vector<float> row_sizes;
    std::vector<TrackState> track_states;
    std::vector<uint8_t> track_frozen;
    std::vector<float> col_offsets;
    std::vector<float> row_offsets;
};

struct LayoutTree::FlexScratch {
    std::vector<FlexChildSlot> slots;
    std::vector<FlexLineSlot> lines;
};

LayoutTree::LayoutTree() = default;
LayoutTree::~LayoutTree() = default;

LayoutTree::LayoutTree(const LayoutTree& other)
    : root_font_size_(other.root_font_size_),
      active_grid_specs_(other.active_grid_specs_),
      memo_epoch_(other.memo_epoch_),
      measure_executions_(other.measure_executions_),
      measure_cache_hits_(other.measure_cache_hits_),
      nodes_(other.nodes_),
      grid_specs_(other.grid_specs_.begin(),
                  other.grid_specs_.begin() + static_cast<std::ptrdiff_t>(other.active_grid_specs_)) {}

LayoutTree& LayoutTree::operator=(const LayoutTree& other) {
    if (this == &other) return *this;
    root_font_size_ = other.root_font_size_;
    active_grid_specs_ = other.active_grid_specs_;
    memo_epoch_ = other.memo_epoch_;
    grid_scratch_depth_ = 0;
    flex_scratch_depth_ = 0;
    measure_executions_ = other.measure_executions_;
    measure_cache_hits_ = other.measure_cache_hits_;
    nodes_ = other.nodes_;
    grid_specs_.assign(other.grid_specs_.begin(),
                       other.grid_specs_.begin() + static_cast<std::ptrdiff_t>(other.active_grid_specs_));
    return *this;
}

LayoutTree::LayoutTree(LayoutTree&& other) noexcept = default;
LayoutTree& LayoutTree::operator=(LayoutTree&& other) noexcept = default;

void LayoutTree::invalidate_memo_epoch() noexcept {
    if (memo_epoch_ == 0xFFFFFFFFu) {
        memo_epoch_ = 1;
        for (auto& n : nodes_) {
            n.memo_epoch = 0;
        }
    } else {
        ++memo_epoch_;
    }
}

void LayoutTree::set_root_font_size(float px_val) noexcept {
    const float next = (px_val > 0.0f) ? px_val : 16.0f;
    if (!float_bits_equal(next, root_font_size_)) {
        root_font_size_ = next;
        invalidate_memo_epoch();
    }
}

LayoutTree::GridScratch& LayoutTree::acquire_grid_scratch(uint32_t depth) {
    while (grid_scratch_.size() <= depth) {
        grid_scratch_.push_back(std::make_unique<GridScratch>());
    }
    return *grid_scratch_[depth];
}

LayoutTree::FlexScratch& LayoutTree::acquire_flex_scratch(uint32_t depth) {
    while (flex_scratch_.size() <= depth) {
        flex_scratch_.push_back(std::make_unique<FlexScratch>());
    }
    return *flex_scratch_[depth];
}

std::span<const GridTrackSize> LayoutTree::grid_columns_for_spec(int32_t spec_id) const noexcept {
    if (spec_id < 0 || static_cast<uint32_t>(spec_id) >= active_grid_specs_) {
        return {};
    }
    return grid_specs_[static_cast<uint32_t>(spec_id)].columns;
}

std::span<const GridTrackSize> LayoutTree::grid_rows_for_spec(int32_t spec_id) const noexcept {
    if (spec_id < 0 || static_cast<uint32_t>(spec_id) >= active_grid_specs_) {
        return {};
    }
    return grid_specs_[static_cast<uint32_t>(spec_id)].rows;
}

std::span<const GridTrackSize> LayoutTree::grid_template_columns(LayoutNodeId id) const noexcept {
    if (id >= nodes_.size()) return {};
    return grid_columns_for_spec(nodes_[id].style.grid_spec_id);
}

std::span<const GridTrackSize> LayoutTree::grid_template_rows(LayoutNodeId id) const noexcept {
    if (id >= nodes_.size()) return {};
    return grid_rows_for_spec(nodes_[id].style.grid_spec_id);
}

void LayoutTree::clear() {
    nodes_.clear();
    active_grid_specs_ = 0;
    grid_scratch_depth_ = 0;
    flex_scratch_depth_ = 0;
    measure_executions_ = 0;
    measure_cache_hits_ = 0;
    if (memo_epoch_ >= 0x80000000u) {
        memo_epoch_ = 1;
    } else {
        ++memo_epoch_;
    }
}

int32_t LayoutTree::add_grid_spec(std::span<const GridTrackSize> columns,
                                  std::span<const GridTrackSize> rows) {
    if (columns.empty() && rows.empty()) return -1;
    const uint32_t idx = active_grid_specs_++;
    if (idx >= grid_specs_.size()) {
        grid_specs_.emplace_back();
    }
    GridTemplateSpec& spec = grid_specs_[idx];
    spec.columns.assign(columns.begin(), columns.end());
    spec.rows.assign(rows.begin(), rows.end());
    return static_cast<int32_t>(idx);
}

LayoutNodeId LayoutTree::add_node(const FlexStyle& style, LayoutNodeId parent) {
    invalidate_memo_epoch();
    LayoutNodeId id = static_cast<LayoutNodeId>(nodes_.size());
    Node n{};
    n.style = style;
    if (n.style.grid_spec_id < 0 ||
        static_cast<uint32_t>(n.style.grid_spec_id) >= active_grid_specs_) {
        n.style.grid_spec_id = -1;
    }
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

LayoutNodeId LayoutTree::add_node(const FlexStyle& style, LayoutNodeId parent,
                                  std::span<const GridTrackSize> grid_columns,
                                  std::span<const GridTrackSize> grid_rows) {
    FlexStyle eff = style;
    if (!grid_columns.empty() || !grid_rows.empty()) {
        eff.grid_spec_id = add_grid_spec(grid_columns, grid_rows);
    }
    return add_node(eff, parent);
}

void LayoutTree::compute(LayoutNodeId root, Size viewport, float root_font_size_px) {
    set_root_font_size(root_font_size_px);
    compute(root, viewport);
}

void LayoutTree::compute(LayoutNodeId root, Size viewport) {
    measure_executions_ = 0;
    measure_cache_hits_ = 0;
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
    const uint32_t scratch_slot = grid_scratch_depth_;
    ScratchDepthGuard depth_guard{grid_scratch_depth_};
    GridScratch& sc = acquire_grid_scratch(scratch_slot);

    const Node& node = nodes_[id];
    const FlexStyle& s = node.style;
    const std::span<const GridTrackSize> tpl_cols = grid_columns_for_spec(s.grid_spec_id);
    const std::span<const GridTrackSize> tpl_rows = grid_rows_for_spec(s.grid_spec_id);
    const float col_gap = (s.column_gap >= 0.0f) ? s.column_gap : s.gap;
    const float row_gap = (s.row_gap >= 0.0f) ? s.row_gap : s.gap;

    sc.raw_children.clear();
    sc.raw_children.reserve(node.child_count);
    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        measure_pass(c, inner_avail_w, inner_avail_h, self_def_w, self_def_h);
        const FlexStyle& cs = nodes_[c].style;
        if (cs.absolute) continue;
        sc.raw_children.push_back({
            c,
            cs.grid_column.start,
            cs.grid_row.start,
            std::max(1u, cs.grid_column.span),
            std::max(1u, cs.grid_row.span)
        });
    }

    uint32_t num_cols = 0;
    uint32_t num_rows = 0;
    resolve_grid_placements(s, tpl_cols, tpl_rows, sc.raw_children, sc.placed,
                            sc.placed_flags, sc.occ_cells, sc.occ_next, num_cols, num_rows);

    sc.col_items.clear();
    sc.col_items.reserve(sc.placed.size());
    for (const auto& p : sc.placed) {
        const Node& cn = nodes_[p.id];
        const float mh = cn.style.margin.horizontal();
        sc.col_items.push_back({p.col, p.col_span, cn.measured_w + mh, cn.style.min_width + mh});
    }

    compute_grid_tracks(num_cols, tpl_cols, s.grid_auto_columns,
                        inner_avail_w, self_def_w, col_gap, root_font_size_,
                        /*stretch_auto_tracks=*/false, sc.col_items, sc.col_sizes,
                        sc.track_states, sc.track_frozen);

    // Re-measure children against their resolved column span width so wrapped content yields exact row heights.
    for (const auto& p : sc.placed) {
        float cell_w = 0.0f;
        const uint32_t end_c = std::min(num_cols, p.col + p.col_span);
        for (uint32_t c = p.col; c < end_c; ++c) cell_w += sc.col_sizes[c];
        if (end_c > p.col + 1) cell_w += col_gap * static_cast<float>(end_c - p.col - 1);
        const float child_avail_w = std::max(0.0f, cell_w - nodes_[p.id].style.margin.horizontal());
        measure_pass(p.id, child_avail_w, inner_avail_h, true, self_def_h);
    }

    sc.row_items.clear();
    sc.row_items.reserve(sc.placed.size());
    for (const auto& p : sc.placed) {
        const Node& cn = nodes_[p.id];
        const float mv = cn.style.margin.vertical();
        sc.row_items.push_back({p.row, p.row_span, cn.measured_h + mv, cn.style.min_height + mv});
    }

    compute_grid_tracks(num_rows, tpl_rows, s.grid_auto_rows,
                        inner_avail_h, self_def_h, row_gap, root_font_size_,
                        /*stretch_auto_tracks=*/false, sc.row_items, sc.row_sizes,
                        sc.track_states, sc.track_frozen);

    out_grid_w = (num_cols > 1) ? col_gap * static_cast<float>(num_cols - 1) : 0.0f;
    for (float w : sc.col_sizes) out_grid_w += w;

    out_grid_h = (num_rows > 1) ? row_gap * static_cast<float>(num_rows - 1) : 0.0f;
    for (float h : sc.row_sizes) out_grid_h += h;
}

void LayoutTree::measure_pass(LayoutNodeId id, float avail_w, float avail_h, bool definite_w, bool definite_h) {
    Node& node = nodes_[id];
    const FlexStyle& s = node.style;

    const bool is_flex_leaf_no_ar =
        (node.child_count == 0) && (s.display == DisplayMode::Flex) && !(s.aspect_ratio > 0.0f);
    const bool indep_w = s.width.is_fixed() || (is_flex_leaf_no_ar && s.width.kind != LengthKind::Percent);
    const bool indep_h = s.height.is_fixed() || (is_flex_leaf_no_ar && s.height.kind != LengthKind::Percent);

    const float eff_avail_w = indep_w ? 0.0f : normalize_float_zero(avail_w);
    const float eff_avail_h = indep_h ? 0.0f : normalize_float_zero(avail_h);
    const bool eff_def_w = indep_w ? true : definite_w;
    const bool eff_def_h = indep_h ? true : definite_h;
    const uint8_t eff_flags =
        static_cast<uint8_t>((eff_def_w ? 0x1u : 0x0u) | (eff_def_h ? 0x2u : 0x0u));

    if (node.memo_epoch == memo_epoch_ &&
        node.memo_flags == eff_flags &&
        float_bits_equal(node.memo_avail_w, eff_avail_w) &&
        float_bits_equal(node.memo_avail_h, eff_avail_h)) {
        ++measure_cache_hits_;
        return;
    }

    ++measure_executions_;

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

    Node& out_node = nodes_[id];
    const FlexStyle& s_ref = out_node.style;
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

    out_node.measured_w = clamp_size(final_w, s_ref.min_width, s_ref.max_width);
    out_node.measured_h = clamp_size(final_h, s_ref.min_height, s_ref.max_height);
    out_node.memo_avail_w = eff_avail_w;
    out_node.memo_avail_h = eff_avail_h;
    out_node.memo_epoch = memo_epoch_;
    out_node.memo_flags = eff_flags;
}

void LayoutTree::arrange_grid(LayoutNodeId id, Rect rect) {
    const uint32_t scratch_slot = grid_scratch_depth_;
    ScratchDepthGuard depth_guard{grid_scratch_depth_};
    GridScratch& sc = acquire_grid_scratch(scratch_slot);

    const Node& node = nodes_[id];
    const FlexStyle& s = node.style;
    const std::span<const GridTrackSize> tpl_cols = grid_columns_for_spec(s.grid_spec_id);
    const std::span<const GridTrackSize> tpl_rows = grid_rows_for_spec(s.grid_spec_id);
    const float inner_x = rect.x + s.padding.left;
    const float inner_y = rect.y + s.padding.top;
    const float inner_w = std::max(0.0f, rect.w - s.padding.horizontal());
    const float inner_h = std::max(0.0f, rect.h - s.padding.vertical());
    const float col_gap = (s.column_gap >= 0.0f) ? s.column_gap : s.gap;
    const float row_gap = (s.row_gap >= 0.0f) ? s.row_gap : s.gap;

    sc.raw_children.clear();
    sc.raw_children.reserve(node.child_count);
    for (LayoutNodeId c = node.first_child; c != kInvalidLayoutNode; c = nodes_[c].next_sibling) {
        const FlexStyle& cs = nodes_[c].style;
        if (cs.absolute) continue;
        sc.raw_children.push_back({
            c,
            cs.grid_column.start,
            cs.grid_row.start,
            std::max(1u, cs.grid_column.span),
            std::max(1u, cs.grid_row.span)
        });
    }

    uint32_t num_cols = 0;
    uint32_t num_rows = 0;
    resolve_grid_placements(s, tpl_cols, tpl_rows, sc.raw_children, sc.placed,
                            sc.placed_flags, sc.occ_cells, sc.occ_next, num_cols, num_rows);

    sc.col_items.clear();
    sc.col_items.reserve(sc.placed.size());
    for (const auto& p : sc.placed) {
        const Node& cn = nodes_[p.id];
        const float mh = cn.style.margin.horizontal();
        sc.col_items.push_back({p.col, p.col_span, cn.measured_w + mh, cn.style.min_width + mh});
    }

    compute_grid_tracks(num_cols, tpl_cols, s.grid_auto_columns,
                        inner_w, !s.overflow_x_scroll, col_gap, root_font_size_,
                        /*stretch_auto_tracks=*/false, sc.col_items, sc.col_sizes,
                        sc.track_states, sc.track_frozen);

    // Re-measure children against their resolved column span width before solving rows.
    for (const auto& p : sc.placed) {
        float cell_w = 0.0f;
        const uint32_t end_c = std::min(num_cols, p.col + p.col_span);
        for (uint32_t c = p.col; c < end_c; ++c) cell_w += sc.col_sizes[c];
        if (end_c > p.col + 1) cell_w += col_gap * static_cast<float>(end_c - p.col - 1);
        const float child_avail_w = std::max(0.0f, cell_w - nodes_[p.id].style.margin.horizontal());
        measure_pass(p.id, child_avail_w, inner_h, true, !s.overflow_y_scroll);
    }

    sc.row_items.clear();
    sc.row_items.reserve(sc.placed.size());
    for (const auto& p : sc.placed) {
        const Node& cn = nodes_[p.id];
        const float mv = cn.style.margin.vertical();
        sc.row_items.push_back({p.row, p.row_span, cn.measured_h + mv, cn.style.min_height + mv});
    }

    const bool stretch_rows = !s.overflow_y_scroll && (s.align_content == AlignContent::Stretch);
    compute_grid_tracks(num_rows, tpl_rows, s.grid_auto_rows,
                        inner_h, !s.overflow_y_scroll, row_gap, root_font_size_,
                        stretch_rows, sc.row_items, sc.row_sizes,
                        sc.track_states, sc.track_frozen);

    float eff_col_gap = col_gap;
    compute_track_offsets(sc.col_sizes, inner_w, col_gap, s.justify_content, sc.col_offsets, eff_col_gap);

    float eff_row_gap = row_gap;
    compute_track_offsets(sc.row_sizes, inner_h, row_gap, align_content_to_justify(s.align_content),
                          sc.row_offsets, eff_row_gap);

    float max_rel_right = s.padding.left;
    float max_rel_bottom = s.padding.top;
    if (!sc.col_sizes.empty()) {
        max_rel_right = std::max(max_rel_right, s.padding.left + sc.col_offsets.back() + sc.col_sizes.back());
    }
    if (!sc.row_sizes.empty()) {
        max_rel_bottom = std::max(max_rel_bottom, s.padding.top + sc.row_offsets.back() + sc.row_sizes.back());
    }

    for (const auto& p : sc.placed) {
        const Node& cn = nodes_[p.id];
        const FlexStyle& cs = cn.style;
        if (p.col >= num_cols || p.row >= num_rows) continue;

        const uint32_t end_c = std::min(num_cols, p.col + p.col_span);
        const uint32_t end_r = std::min(num_rows, p.row + p.row_span);

        float cell_w = 0.0f;
        for (uint32_t c = p.col; c < end_c; ++c) cell_w += sc.col_sizes[c];
        if (end_c > p.col + 1) cell_w += eff_col_gap * static_cast<float>(end_c - p.col - 1);

        float cell_h = 0.0f;
        for (uint32_t r = p.row; r < end_r; ++r) cell_h += sc.row_sizes[r];
        if (end_r > p.row + 1) cell_h += eff_row_gap * static_cast<float>(end_r - p.row - 1);

        const float cell_x = inner_x + sc.col_offsets[p.col];
        const float cell_y = inner_y + sc.row_offsets[p.row];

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

    const uint32_t flex_slot = flex_scratch_depth_;
    ScratchDepthGuard depth_guard{flex_scratch_depth_};
    FlexScratch& fsc = acquire_flex_scratch(flex_slot);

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

    auto& slots = fsc.slots;
    slots.clear();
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

    auto& lines = fsc.lines;
    lines.clear();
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
