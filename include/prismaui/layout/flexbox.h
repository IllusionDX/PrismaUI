#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

enum class FlexDirection : uint8_t { Row, Column };
enum class FlexWrap : uint8_t { NoWrap = 0, Wrap = 1 };
enum class AlignItems : uint8_t { Stretch, Start, Center, End };
enum class AlignSelf : uint8_t { Auto = 0, Stretch, Start, Center, End };
enum class JustifyContent : uint8_t { Start, Center, End, SpaceBetween, SpaceAround };
enum class AlignContent : uint8_t { Stretch = 0, Start, Center, End, SpaceBetween, SpaceAround };

enum class LengthKind : uint8_t { Auto, Px, Percent, Content };

struct Length {
    LengthKind kind = LengthKind::Auto;
    float value = 0.0f;

    static constexpr Length auto_size() { return {LengthKind::Auto, 0.0f}; }
    static constexpr Length px(float v) { return {LengthKind::Px, v}; }
    static constexpr Length percent(float pct) { return {LengthKind::Percent, pct}; }
    static constexpr Length content() { return {LengthKind::Content, 0.0f}; }
};

inline namespace literals {

constexpr Length operator""_pct(long double pct) noexcept { return Length::percent(static_cast<float>(pct)); }
constexpr Length operator""_pct(unsigned long long pct) noexcept { return Length::percent(static_cast<float>(pct)); }

} // namespace literals

struct FlexStyle {
    FlexDirection direction = FlexDirection::Column;
    FlexWrap flex_wrap = FlexWrap::NoWrap;
    AlignItems align_items = AlignItems::Stretch;
    AlignSelf align_self = AlignSelf::Auto;
    JustifyContent justify_content = JustifyContent::Start;
    AlignContent align_content = AlignContent::Stretch;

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

/// Flat, cache-friendly Flexbox layout tree (zero per-node heap allocations).
class LayoutTree {
public:
    void clear();

    LayoutNodeId add_node(const FlexStyle& style, LayoutNodeId parent = kInvalidLayoutNode);
    void compute(LayoutNodeId root, Size viewport);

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
    void arrange_pass(LayoutNodeId id, Rect rect);

    std::vector<Node> nodes_;
};

} // namespace prismaui
