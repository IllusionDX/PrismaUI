#pragma once

#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/core/animation.h"
#include "prismaui/core/arena.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/scene.h"
#include "prismaui/input/events.h"
#include "prismaui/layout/flexbox.h"

namespace pui {

class Window;
class GlyphCache;

struct LayoutContext {
    LayoutTree& tree;
    GlyphCache* glyphs = nullptr;
    float dpi_scale = 1.0f;
};

struct PrepaintContext {
    const LayoutTree& tree;
    HitboxRegistry& hitboxes;
    Vec2 mouse_pos{};
    uint64_t captured_id = 0;
    uint64_t focused_id = 0;
    bool focus_visible = false;
    Rect clip_rect{};
    Vec2 offset{};
    GlyphCache* glyphs = nullptr;
    float dpi_scale = 1.0f;
    uint64_t parent_hitbox_id = 0;
    std::vector<std::string> context_stack{};
};

struct PaintContext {
    const LayoutTree& tree;
    GpuContext& gpu;
    float dpi_scale = 1.0f;
    Vec2 mouse_pos{};
    float dt = 0.016f;
    TransitionStore* transitions = nullptr;
    GlyphCache* glyphs = nullptr;
    Vec2 offset{};
    const HitboxRegistry* hitboxes = nullptr;
};

/// Base interface for any UI element in PrismaUI (Div, Canvas, or user-defined components).
class Element {
public:
    virtual ~Element() = default;

    virtual LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) = 0;
    virtual void prepaint(Rect bounds, Window& window, PrepaintContext& cx) = 0;
    virtual void paint(Rect bounds, Scene& scene, PaintContext& cx) = 0;
};

/// Dual-mode deleter supporting both heap-allocated (`std::make_unique`) and zero-heap `FrameArena` elements.
struct ElementDeleter {
    bool arena_allocated = false;

    constexpr ElementDeleter() noexcept = default;
    constexpr explicit ElementDeleter(bool from_arena) noexcept : arena_allocated(from_arena) {}

    template <typename U>
    constexpr ElementDeleter(std::default_delete<U>) noexcept : arena_allocated(false) {}

    void operator()(Element* p) const noexcept {
        if (!p) return;
        if (arena_allocated) {
            p->~Element();
        } else {
            delete p;
        }
    }
};

using ElementPtr = std::unique_ptr<Element, ElementDeleter>;

/// Allocates and constructs a concrete `Element` subclass directly inside `FrameArena` with zero heap allocations.
template <typename Elem, typename... Args>
ElementPtr make_arena_element(FrameArena& arena, Args&&... args) {
    using Concrete = std::decay_t<Elem>;
    static_assert(std::is_base_of_v<Element, Concrete>, "Elem must derive from pui::Element");
    Concrete* raw = arena.create_untracked<Concrete>(std::forward<Args>(args)...);
    return ElementPtr(raw, ElementDeleter{true});
}

} // namespace pui
