#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>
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

namespace prismaui {

class Window;
class TransitionStore;
class GlyphCache;
class VectorCache;
class ImageCache;

struct DeferredOverlayEntry {
    int priority = 1;
    uint64_t sequence = 0;
    std::function<void(Window&, struct PrepaintContext&)> prepaint_fn;
    std::function<void(Scene&, struct PaintContext&)> paint_fn;
};

// Per-frame out-of-tree overlay queue allowing popups, tooltips, and menus (`deferred` / `anchored`)
// to escape ancestor `overflow_hidden` clips and render/hit-test above the base UI tree in priority order.
class DeferredOverlayQueue {
public:
    void clear() {
        pending_.clear();
        flushed_.clear();
        next_seq_ = 0;
    }

    void enqueue(int priority,
                 std::function<void(Window&, struct PrepaintContext&)> prepaint_fn,
                 std::function<void(Scene&, struct PaintContext&)> paint_fn) {
        pending_.push_back({priority, next_seq_++, std::move(prepaint_fn), std::move(paint_fn)});
    }

    bool empty() const { return pending_.empty() && flushed_.empty(); }

    void flush_prepaint(Window& window, struct PrepaintContext& cx) {
        // An overlay's prepaint may enqueue a nested child overlay (such as a submenu),
        // so drain iteratively until no new entries arrive (capped at 16 nesting levels).
        size_t guard = 0;
        while (!pending_.empty() && guard++ < 16) {
            std::vector<DeferredOverlayEntry> batch;
            batch.swap(pending_);
            std::stable_sort(batch.begin(), batch.end(),
                             [](const DeferredOverlayEntry& a, const DeferredOverlayEntry& b) {
                                 if (a.priority != b.priority) return a.priority < b.priority;
                                 return a.sequence < b.sequence;
                             });
            for (auto& entry : batch) {
                if (entry.prepaint_fn) entry.prepaint_fn(window, cx);
                flushed_.push_back(std::move(entry));
            }
        }
        if (flushed_.size() > 1) {
            std::stable_sort(flushed_.begin(), flushed_.end(),
                             [](const DeferredOverlayEntry& a, const DeferredOverlayEntry& b) {
                                 if (a.priority != b.priority) return a.priority < b.priority;
                                 return a.sequence < b.sequence;
                             });
        }
    }

    void flush_paint(Scene& scene, struct PaintContext& cx) {
        for (auto& entry : flushed_) {
            if (entry.paint_fn) entry.paint_fn(scene, cx);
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
    ImageCache* images = nullptr;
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
    std::vector<KeyContext> context_stack{};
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
    VectorCache* vectors = nullptr;
    ImageCache* images = nullptr;

    void flush_deferred(Scene& scene) {
        if (deferred_queue) deferred_queue->flush_paint(scene, *this);
    }
};

// Base interface for any declarative UI element in PrismaUI.
class Element {
public:
    virtual ~Element() = default;

    virtual LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) = 0;
    virtual void prepaint(Rect bounds, Window& window, PrepaintContext& cx) = 0;
    virtual void paint(Rect bounds, Scene& scene, PaintContext& cx) = 0;
};

template <typename T>
concept ElementLike = std::derived_from<std::remove_cvref_t<T>, Element>;

// Custom deleter supporting both heap-allocated elements (`delete p`) and zero-heap
// `FrameArena`-allocated elements (whose destructors run during `FrameArena::reset()`).
struct ElementDeleter {
    bool arena_allocated = false;

    constexpr ElementDeleter() noexcept = default;
    explicit constexpr ElementDeleter(bool from_arena) noexcept : arena_allocated(from_arena) {}
    template <typename T>
    constexpr ElementDeleter(std::default_delete<T>) noexcept : arena_allocated(false) {}

    void operator()(Element* p) const noexcept {
        if (!p) return;
        if (!arena_allocated) {
            delete p;
        }
    }
};

using ElementPtr = std::unique_ptr<Element, ElementDeleter>;

template <typename TElement, typename... Args>
ElementPtr make_heap_element(Args&&... args) {
    return ElementPtr(new TElement(std::forward<Args>(args)...), ElementDeleter{false});
}

template <typename TElement, typename... Args>
ElementPtr make_arena_element(FrameArena& arena, Args&&... args) {
    TElement* raw = arena.create<TElement>(std::forward<Args>(args)...);
    return ElementPtr(raw, ElementDeleter{true});
}

} // namespace prismaui
