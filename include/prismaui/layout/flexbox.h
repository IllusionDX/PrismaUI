#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

enum class DisplayMode : uint8_t { Flex = 0, Grid = 1 };
enum class FlexDirection : uint8_t { Row, Column };
enum class FlexWrap : uint8_t { NoWrap = 0, Wrap = 1 };
enum class AlignItems : uint8_t { Stretch, Start, Center, End };
enum class AlignSelf : uint8_t { Auto = 0, Stretch, Start, Center, End };
enum class JustifyContent : uint8_t { Start, Center, End, SpaceBetween, SpaceAround };
enum class AlignContent : uint8_t { Stretch = 0, Start, Center, End, SpaceBetween, SpaceAround };
enum class GridAutoFlow : uint8_t { Row = 0, Column = 1, RowDense = 2, ColumnDense = 3 };

enum class LengthKind : uint8_t { Auto, Px, Percent, Content, Rem };

struct Length {
    LengthKind kind = LengthKind::Auto;
    float value = 0.0f;

    static constexpr Length auto_size() noexcept { return {LengthKind::Auto, 0.0f}; }
    static constexpr Length px(float v) noexcept { return {LengthKind::Px, v}; }
    static constexpr Length percent(float pct) noexcept { return {LengthKind::Percent, pct}; }
    static constexpr Length content() noexcept { return {LengthKind::Content, 0.0f}; }
    static constexpr Length rem(float r) noexcept { return {LengthKind::Rem, r}; }

    constexpr bool is_fixed() const noexcept {
        return kind == LengthKind::Px || kind == LengthKind::Rem;
    }
};

enum class GridTrackKind : uint8_t {
    Auto = 0,
    Px = 1,
    Percent = 2,
    Rem = 3,
    Fr = 4,
    MinContent = 5,
    MaxContent = 6,
    MinMax = 7
};

struct GridTrackBase {
    GridTrackKind kind = GridTrackKind::Auto;
    float value = 0.0f;

    static constexpr GridTrackBase auto_track() noexcept { return {GridTrackKind::Auto, 0.0f}; }
    static constexpr GridTrackBase px(float v) noexcept { return {GridTrackKind::Px, v}; }
    static constexpr GridTrackBase percent(float pct) noexcept { return {GridTrackKind::Percent, pct}; }
    static constexpr GridTrackBase rem(float r) noexcept { return {GridTrackKind::Rem, r}; }
    static constexpr GridTrackBase fr(float f) noexcept { return {GridTrackKind::Fr, f}; }
    static constexpr GridTrackBase min_content() noexcept { return {GridTrackKind::MinContent, 0.0f}; }
    static constexpr GridTrackBase max_content() noexcept { return {GridTrackKind::MaxContent, 0.0f}; }
};

struct GridTrackSize {
    GridTrackKind kind = GridTrackKind::Auto;
    float value = 0.0f;
    GridTrackBase min_track{};
    GridTrackBase max_track{};

    static constexpr GridTrackSize auto_track() noexcept { return {GridTrackKind::Auto, 0.0f, {}, {}}; }
    static constexpr GridTrackSize px(float v) noexcept { return {GridTrackKind::Px, v, {}, {}}; }
    static constexpr GridTrackSize percent(float pct) noexcept { return {GridTrackKind::Percent, pct, {}, {}}; }
    static constexpr GridTrackSize rem(float r) noexcept { return {GridTrackKind::Rem, r, {}, {}}; }
    static constexpr GridTrackSize fr(float f) noexcept { return {GridTrackKind::Fr, f, {}, {}}; }
    static constexpr GridTrackSize min_content() noexcept { return {GridTrackKind::MinContent, 0.0f, {}, {}}; }
    static constexpr GridTrackSize max_content() noexcept { return {GridTrackKind::MaxContent, 0.0f, {}, {}}; }
    static constexpr GridTrackSize minmax(GridTrackBase min_t, GridTrackBase max_t) noexcept {
        return {GridTrackKind::MinMax, 0.0f, min_t, max_t};
    }
};

inline std::vector<GridTrackSize> repeat_tracks(uint32_t count, GridTrackSize track) {
    return std::vector<GridTrackSize>(static_cast<size_t>(count), track);
}

struct GridPlacement {
    int32_t start = -1; // -1 = auto placement; >= 0 = explicit 0-based track index
    uint32_t span = 1;  // Number of tracks spanned (>= 1)

    static constexpr GridPlacement auto_span(uint32_t span_count = 1) noexcept {
        return {-1, span_count > 0 ? span_count : 1u};
    }
    static constexpr GridPlacement at(int32_t track_index, uint32_t span_count = 1) noexcept {
        return {track_index, span_count > 0 ? span_count : 1u};
    }
};

inline namespace literals {

constexpr Length operator""_pct(long double pct) noexcept { return Length::percent(static_cast<float>(pct)); }
constexpr Length operator""_pct(unsigned long long pct) noexcept { return Length::percent(static_cast<float>(pct)); }

constexpr Length operator""_rem(long double r) noexcept { return Length::rem(static_cast<float>(r)); }
constexpr Length operator""_rem(unsigned long long r) noexcept { return Length::rem(static_cast<float>(r)); }

constexpr GridTrackSize operator""_fr(long double f) noexcept { return GridTrackSize::fr(static_cast<float>(f)); }
constexpr GridTrackSize operator""_fr(unsigned long long f) noexcept { return GridTrackSize::fr(static_cast<float>(f)); }

} // namespace literals

struct FlexStyle {
    DisplayMode display = DisplayMode::Flex;
    FlexDirection direction = FlexDirection::Column;
    FlexWrap flex_wrap = FlexWrap::NoWrap;
    AlignItems align_items = AlignItems::Stretch;
    AlignSelf align_self = AlignSelf::Auto;
    AlignItems justify_items = AlignItems::Stretch;
    AlignSelf justify_self = AlignSelf::Auto;
    JustifyContent justify_content = JustifyContent::Start;
    AlignContent align_content = AlignContent::Stretch;
    GridAutoFlow grid_auto_flow = GridAutoFlow::Row;

    Length width = Length::auto_size();
    Length height = Length::auto_size();
    Length flex_basis = Length::auto_size();
    float min_width = 0.0f;
    float min_height = 0.0f;
    float max_width = std::numeric_limits<float>::infinity();
    float max_height = std::numeric_limits<float>::infinity();

    // Optional width / height ratio (> 0.0f) resolved when one dimension is definite and the other is Auto.
    float aspect_ratio = 0.0f;

    float flex_grow = 0.0f;
    float flex_shrink = 1.0f;
    float gap = 0.0f;
    float row_gap = -1.0f;    // < 0 falls back to `gap`
    float column_gap = -1.0f; // < 0 falls back to `gap`
    Edges padding{};
    Edges margin{};

    // 2D CSS Grid container track templates and implicit track definitions.
    std::vector<GridTrackSize> grid_template_columns{};
    std::vector<GridTrackSize> grid_template_rows{};
    GridTrackSize grid_auto_columns = GridTrackSize::auto_track();
    GridTrackSize grid_auto_rows = GridTrackSize::auto_track();

    // 2D CSS Grid item placement (0-based track start index or -1 for auto, plus track span).
    GridPlacement grid_column{};
    GridPlacement grid_row{};

    // Optional intrinsic size hint (e.g. text/icon leaf nodes).
    float intrinsic_width = 0.0f;
    float intrinsic_height = 0.0f;

    // When true along an axis, overflowing children keep their natural extent and scroll instead of shrinking.
    bool overflow_x_scroll = false;
    bool overflow_y_scroll = false;

    // Out-of-flow absolute positioning relative to parent bounds (supports left/top/right/bottom & stretch).
    bool absolute = false;
    float abs_left = 0.0f;
    float abs_top = 0.0f;
    bool has_abs_left = false;
    bool has_abs_top = false;
    std::optional<float> abs_right{};
    std::optional<float> abs_bottom{};
    bool clamp_to_parent = false;
};

using LayoutNodeId = uint32_t;
constexpr LayoutNodeId kInvalidLayoutNode = 0xFFFFFFFFu;

/// Flat, cache-friendly Flexbox and 2D CSS Grid layout tree.
class LayoutTree {
public:
    void clear();

    void set_root_font_size(float px_val) noexcept {
        root_font_size_ = (px_val > 0.0f) ? px_val : 16.0f;
    }
    float root_font_size() const noexcept { return root_font_size_; }

    LayoutNodeId add_node(const FlexStyle& style, LayoutNodeId parent = kInvalidLayoutNode);
    void compute(LayoutNodeId root, Size viewport);
    void compute(LayoutNodeId root, Size viewport, float root_font_size_px);

    Rect bounds(LayoutNodeId id) const { return nodes_[id].bounds; }
    float content_width(LayoutNodeId id) const { return nodes_[id].content_width; }
    float content_height(LayoutNodeId id) const { return nodes_[id].content_height; }
    Size content_size(LayoutNodeId id) const { return {nodes_[id].content_width, nodes_[id].content_height}; }
    const FlexStyle& style(LayoutNodeId id) const { return nodes_[id].style; }
    size_t node_count() const { return nodes_.size(); }

private:
    struct Node {
        FlexStyle style;
        LayoutNodeId parent = kInvalidLayoutNode;
        LayoutNodeId first_child = kInvalidLayoutNode;
        LayoutNodeId last_child = kInvalidLayoutNode;
        LayoutNodeId next_sibling = kInvalidLayoutNode;
        uint32_t child_count = 0;

        float measured_w = 0.0f;
        float measured_h = 0.0f;
        float content_width = 0.0f;
        float content_height = 0.0f;
        Rect bounds{};
    };

    void measure_pass(LayoutNodeId id, float avail_w, float avail_h, bool definite_w, bool definite_h);
    void measure_grid(LayoutNodeId id, float inner_avail_w, float inner_avail_h,
                      bool self_def_w, bool self_def_h,
                      float& out_grid_w, float& out_grid_h);
    void arrange_pass(LayoutNodeId id, Rect rect);
    void arrange_grid(LayoutNodeId id, Rect rect);
    void arrange_absolute_children(LayoutNodeId id, Rect rect);

    float root_font_size_ = 16.0f;
    std::vector<Node> nodes_;
};

} // namespace prismaui
