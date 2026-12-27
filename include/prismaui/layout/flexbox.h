#pragma once

#include <cstdint>
#include <limits>
#include <vector>
#include "prismaui/core/types.h"

namespace pui {

enum class FlexDirection : uint8_t { Row, Column };
enum class AlignItems : uint8_t { Stretch, Start, Center, End };
enum class JustifyContent : uint8_t { Start, Center, End, SpaceBetween, SpaceAround };

enum class LengthKind : uint8_t { Auto, Px, Percent };

struct Length {
    LengthKind kind = LengthKind::Auto;
    float value = 0.0f;

    static constexpr Length auto_size() { return {LengthKind::Auto, 0.0f}; }
    static constexpr Length px(float v) { return {LengthKind::Px, v}; }
    static constexpr Length percent(float pct) { return {LengthKind::Percent, pct}; }
};

struct FlexStyle {
    FlexDirection direction = FlexDirection::Column;
    AlignItems align_items = AlignItems::Stretch;
    JustifyContent justify_content = JustifyContent::Start;

    Length width = Length::auto_size();
    Length height = Length::auto_size();
    float min_width = 0.0f;
    float min_height = 0.0f;
    float max_width = std::numeric_limits<float>::infinity();
    float max_height = std::numeric_limits<float>::infinity();

    float flex_grow = 0.0f;
    float flex_shrink = 1.0f;
    float gap = 0.0f;
    Edges padding{};
    Edges margin{};

    // Optional intrinsic size hint (e.g. text/icon leaf nodes).
    float intrinsic_width = 0.0f;
    float intrinsic_height = 0.0f;

    // When true on a vertical container, children keep their natural height and scroll instead of shrinking.
    bool overflow_y_scroll = false;

    // Out-of-flow absolute positioning relative to parent bounds (used for overlays, menus, tooltips).
    bool absolute = false;
    float abs_left = 0.0f;
    float abs_top = 0.0f;
    bool clamp_to_parent = false;
};

using LayoutNodeId = uint32_t;
constexpr LayoutNodeId kInvalidLayoutNode = 0xFFFFFFFFu;

/// Flat, cache-friendly Flexbox layout tree (Clay-inspired, zero per-node heap allocations).
class LayoutTree {
public:
    void clear();

    LayoutNodeId add_node(const FlexStyle& style, LayoutNodeId parent = kInvalidLayoutNode);
    void compute(LayoutNodeId root, Size viewport);

    Rect bounds(LayoutNodeId id) const { return nodes_[id].bounds; }
    float content_height(LayoutNodeId id) const { return nodes_[id].content_height; }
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
        float content_height = 0.0f;
        Rect bounds{};
    };

    void measure_pass(LayoutNodeId id, float avail_w, float avail_h);
    void arrange_pass(LayoutNodeId id, Rect rect);

    std::vector<Node> nodes_;
};

} // namespace pui
