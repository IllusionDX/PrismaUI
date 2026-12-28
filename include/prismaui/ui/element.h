#pragma once

#include <algorithm>
#include <functional>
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
struct PrepaintContext;
struct PaintContext;

struct DeferredOverlayEntry {
    int priority = 1;
    uint64_t sequence = 0;
    std::function<void(Window&, PrepaintContext&)> prepaint_fn;
    std::function<void(Scene&, PaintContext&)> paint_fn;
};

/// Per-frame overlay queue populated by `deferred(...)` / `anchored(...)` portals so overlays escape
/// ancestor `overflow_hidden` clips and render/hit-test on top of the base UI tree in priority order.
class DeferredOverlayQueue {
public:
    void clear() {
        pending_.clear();
        flushed_.clear();
        next_seq_ = 0;
    }

    void enqueue(int priority,
                 std::function<void(Window&, PrepaintContext&)> prepaint_fn,
                 std::function<void(Scene&, PaintContext&)> paint_fn) {
        pending_.push_back({priority, next_seq_++, std::move(prepaint_fn), std::move(paint_fn)});
    }

    bool empty() const noexcept { return pending_.empty() && flushed_.empty(); }
    size_t flushed_count() const noexcept { return flushed_.size(); }

    void flush_prepaint(Window& window, PrepaintContext& root_cx) {
        size_t guard = 0;
        while (!pending_.empty() && guard++ < 16) {
            std::vector<DeferredOverlayEntry> wave;
            wave.swap(pending_);
            std::stable_sort(wave.begin(), wave.end(),
                             [](const DeferredOverlayEntry& a, const DeferredOverlayEntry& b) {
                                 if (a.priority != b.priority) return a.priority < b.priority;
                                 return a.sequence < b.sequence;
                             });
            for (auto& entry : wave) {
                if (entry.prepaint_fn) {
                    entry.prepaint_fn(window, root_cx);
                }
                flushed_.push_back(std::move(entry));
            }
        }
        std::stable_sort(flushed_.begin(), flushed_.end(),
                         [](const DeferredOverlayEntry& a, const DeferredOverlayEntry& b) {
                             if (a.priority != b.priority) return a.priority < b.priority;
                             return a.sequence < b.sequence;
                         });
    }

    void flush_paint(Scene& scene, PaintContext& root_cx) {
        for (auto& entry : flushed_) {
            if (entry.paint_fn) {
                entry.paint_fn(scene, root_cx);
            }
        }
    }

private:
    std::vector<DeferredOverlayEntry> pending_;
    std::vector<DeferredOverlayEntry> flushed_;
    uint64_t next_seq_ = 0;
};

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
    DeferredOverlayQueue* deferred_queue = nullptr;
    Rect viewport_rect{};

    void flush_deferred(Window& window) {
        if (deferred_queue) deferred_queue->flush_prepaint(window, *this);
    }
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
    DeferredOverlayQueue* deferred_queue = nullptr;
    uint64_t active_drop_target_id = 0;

    void flush_deferred(Scene& scene) {
        if (deferred_queue) deferred_queue->flush_paint(scene, *this);
    }
};

/// Base interface for any UI element in PrismaUI (Div, Canvas, VirtualList, DeferredElement, or custom elements).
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
