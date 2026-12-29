#pragma once

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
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
    static constexpr GridTrackSize rem(float r) noexcept { return {GridTrackKind::Rem, r}; }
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

    // When true along an axis, overflowing children keep their natural extent and scroll instead of shrinking.
    bool overflow_x_scroll = false;
    bool overflow_y_scroll = false;

    // Out-of-flow absolute positioning flags relative to parent bounds.
    bool absolute = false;
    bool has_abs_left = false;
    bool has_abs_top = false;
    bool clamp_to_parent = false;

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

    // Index into `LayoutTree`'s side pool of explicit 2D Grid track templates (`-1` when none).
    int32_t grid_spec_id = -1;

    // 2D CSS Grid implicit track definitions.
    GridTrackSize grid_auto_columns = GridTrackSize::auto_track();
    GridTrackSize grid_auto_rows = GridTrackSize::auto_track();

    // 2D CSS Grid item placement (0-based track start index or -1 for auto, plus track span).
    GridPlacement grid_column{};
    GridPlacement grid_row{};

    // Optional intrinsic size hint (e.g. text/icon leaf nodes).
    float intrinsic_width = 0.0f;
    float intrinsic_height = 0.0f;

    // Out-of-flow absolute inset coordinates relative to parent bounds.
    float abs_left = 0.0f;
    float abs_top = 0.0f;
    std::optional<float> abs_right{};
    std::optional<float> abs_bottom{};
};

static_assert(std::is_trivially_destructible_v<FlexStyle>,
              "FlexStyle must remain trivially destructible so LayoutTree::clear() runs in O(1).");
static_assert(std::is_trivially_copyable_v<FlexStyle>,
              "FlexStyle must remain trivially copyable.");

using LayoutNodeId = uint32_t;
constexpr LayoutNodeId kInvalidLayoutNode = 0xFFFFFFFFu;

/// Flat, cache-friendly Flexbox and 2D CSS Grid layout tree.
class LayoutTree {
public:
    LayoutTree();
    ~LayoutTree();
    LayoutTree(const LayoutTree& other);
    LayoutTree& operator=(const LayoutTree& other);
    LayoutTree(LayoutTree&& other) noexcept;
    LayoutTree& operator=(LayoutTree&& other) noexcept;

    void clear();

    void set_root_font_size(float px_val) noexcept;
    float root_font_size() const noexcept { return root_font_size_; }

    /// Registers explicit 2D CSS Grid column/row track templates in the side pool and returns `grid_spec_id`
    /// (or `-1` when both spans are empty). Reuses pooled track vector capacity across `clear()` cycles.
    int32_t add_grid_spec(std::span<const GridTrackSize> columns,
                          std::span<const GridTrackSize> rows);

    LayoutNodeId add_node(const FlexStyle& style, LayoutNodeId parent = kInvalidLayoutNode);
    LayoutNodeId add_node(const FlexStyle& style, LayoutNodeId parent,
                          std::span<const GridTrackSize> grid_columns,
                          std::span<const GridTrackSize> grid_rows);

    void compute(LayoutNodeId root, Size viewport);
    void compute(LayoutNodeId root, Size viewport, float root_font_size_px);

    Rect bounds(LayoutNodeId id) const { return nodes_[id].bounds; }
    float content_width(LayoutNodeId id) const { return nodes_[id].content_width; }
    float content_height(LayoutNodeId id) const { return nodes_[id].content_height; }
    Size content_size(LayoutNodeId id) const { return {nodes_[id].content_width, nodes_[id].content_height}; }
    const FlexStyle& style(LayoutNodeId id) const { return nodes_[id].style; }
    std::span<const GridTrackSize> grid_template_columns(LayoutNodeId id) const noexcept;
    std::span<const GridTrackSize> grid_template_rows(LayoutNodeId id) const noexcept;

    size_t node_count() const noexcept { return nodes_.size(); }
    size_t grid_spec_count() const noexcept { return active_grid_specs_; }
    uint32_t measure_executions() const noexcept { return measure_executions_; }
    uint32_t measure_cache_hits() const noexcept { return measure_cache_hits_; }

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

        // Current-state measurement memoization key for `node` and its descendant subtree.
        float memo_avail_w = 0.0f;
        float memo_avail_h = 0.0f;
        uint32_t memo_epoch = 0;
        uint8_t memo_flags = 0;
    };

    static_assert(std::is_trivially_destructible_v<Node>,
                  "LayoutTree::Node must remain trivially destructible.");
    static_assert(std::is_trivially_copyable_v<Node>,
                  "LayoutTree::Node must remain trivially copyable.");

    struct GridTemplateSpec {
        std::vector<GridTrackSize> columns;
        std::vector<GridTrackSize> rows;
    };

    struct GridScratch;
    struct FlexScratch;

    GridScratch& acquire_grid_scratch(uint32_t depth);
    FlexScratch& acquire_flex_scratch(uint32_t depth);
    std::span<const GridTrackSize> grid_columns_for_spec(int32_t spec_id) const noexcept;
    std::span<const GridTrackSize> grid_rows_for_spec(int32_t spec_id) const noexcept;
    void invalidate_memo_epoch() noexcept;

    void measure_pass(LayoutNodeId id, float avail_w, float avail_h, bool definite_w, bool definite_h);
    void measure_grid(LayoutNodeId id, float inner_avail_w, float inner_avail_h,
                      bool self_def_w, bool self_def_h,
                      float& out_grid_w, float& out_grid_h);
    void arrange_pass(LayoutNodeId id, Rect rect);
    void arrange_grid(LayoutNodeId id, Rect rect);
    void arrange_absolute_children(LayoutNodeId id, Rect rect);

    float root_font_size_ = 16.0f;
    uint32_t active_grid_specs_ = 0;
    uint32_t memo_epoch_ = 1;
    uint32_t grid_scratch_depth_ = 0;
    uint32_t flex_scratch_depth_ = 0;
    uint32_t measure_executions_ = 0;
    uint32_t measure_cache_hits_ = 0;

    std::vector<Node> nodes_;
    std::vector<GridTemplateSpec> grid_specs_;
    std::vector<std::unique_ptr<GridScratch>> grid_scratch_;
    std::vector<std::unique_ptr<FlexScratch>> flex_scratch_;
};

} // namespace prismaui
