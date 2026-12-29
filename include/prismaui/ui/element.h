#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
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

// Dual-mode stack view for DFS traversal (`PrepaintContext`, `PaintContext`):
// - Default-constructed `{}` or constructed from `std::vector<T>`: owns internal storage (zero
//   allocations when empty).
// - `ContextStack<T>::borrow(backing)` / `.borrow()`: borrows an ancestor-owned `std::vector<T>`
//   so nested containers, `VirtualList` rows, and `RetainedView` passes share one reusable buffer
//   with zero per-node vector copies.
// - Copy construction and copy assignment snapshot `span()` into owned storage (`external_ = nullptr`)
//   so explicit value copies of `PrepaintContext` or `PaintContext` remain isolated.
template <typename T>
class ContextStack {
public:
    ContextStack() noexcept = default;

    ContextStack(const std::vector<T>& vec) : owned_(vec) {}
    ContextStack(std::vector<T>&& vec) noexcept : owned_(std::move(vec)) {}

    ContextStack(const ContextStack& other)
        : external_(nullptr), owned_(other.begin(), other.end()) {}

    ContextStack(ContextStack&& other) noexcept
        : external_(other.external_), owned_(std::move(other.owned_)) {
        other.external_ = nullptr;
    }

    ContextStack& operator=(const ContextStack& other) {
        if (this != &other) {
            external_ = nullptr;
            owned_.assign(other.begin(), other.end());
        }
        return *this;
    }

    ContextStack& operator=(ContextStack&& other) noexcept {
        if (this != &other) {
            external_ = other.external_;
            owned_ = std::move(other.owned_);
            other.external_ = nullptr;
        }
        return *this;
    }

    static ContextStack borrow(std::vector<T>& backing) noexcept {
        return ContextStack(&backing);
    }

    ContextStack borrow() noexcept {
        return ContextStack(&active());
    }

    bool is_borrowed() const noexcept { return external_ != nullptr; }
    bool empty() const noexcept { return active().empty(); }
    size_t size() const noexcept { return active().size(); }

    const T* data() const noexcept { return active().data(); }
    const T* begin() const noexcept { return active().data(); }
    const T* end() const noexcept { return active().data() + active().size(); }

    std::span<const T> span() const noexcept {
        const auto& v = active();
        return {v.data(), v.size()};
    }

    const T& operator[](size_t i) const noexcept { return active()[i]; }
    const T& back() const noexcept { return active().back(); }

    void push_back(const T& value) { active().push_back(value); }
    void push_back(T&& value) { active().push_back(std::move(value)); }

    void pop_back() noexcept {
        auto& v = active();
        if (!v.empty()) v.pop_back();
    }

    void truncate(size_t target_size) noexcept {
        auto& v = active();
        if (v.size() > target_size) {
            v.resize(target_size);
        }
    }

    std::vector<T> to_vector() const {
        return std::vector<T>(begin(), end());
    }

    operator std::vector<T>() const {
        return to_vector();
    }

    bool equals(std::span<const T> other) const noexcept {
        const auto s = span();
        return s.size() == other.size() && std::equal(s.begin(), s.end(), other.begin());
    }

    bool operator==(const ContextStack& other) const noexcept {
        return equals(other.span());
    }

    bool operator==(const std::vector<T>& other) const noexcept {
        return equals(std::span<const T>(other.data(), other.size()));
    }

private:
    explicit ContextStack(std::vector<T>* ext) noexcept : external_(ext) {}

    std::vector<T>& active() noexcept { return external_ ? *external_ : owned_; }
    const std::vector<T>& active() const noexcept { return external_ ? *external_ : owned_; }

    std::vector<T>* external_ = nullptr;
    std::vector<T> owned_{};
};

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

struct GroupScopeEntry {
    uint64_t group_name_id = 0;
    uint64_t hitbox_id = 0;

    constexpr bool operator==(const GroupScopeEntry&) const noexcept = default;
};

struct LayoutContext {
    LayoutTree& tree;
    GlyphCache* glyphs = nullptr;
    float dpi_scale = 1.0f;
    ImageCache* images = nullptr;
    float root_font_size = 16.0f;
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
    ContextStack<KeyContext> context_stack{};
    DeferredOverlayQueue* deferred_queue = nullptr;
    Rect viewport_rect{};
    ContextStack<GroupScopeEntry> group_stack{};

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
    ContextStack<GroupScopeEntry> group_stack{};

    bool is_group_hovered(uint64_t group_name_id) const {
        if (!hitboxes || group_name_id == 0) return false;
        for (int i = static_cast<int>(group_stack.size()) - 1; i >= 0; --i) {
            const auto& entry = group_stack[static_cast<size_t>(i)];
            if (entry.group_name_id == group_name_id) {
                return hitboxes->is_within_hovered(entry.hitbox_id);
            }
        }
        return false;
    }

    bool is_group_hovered(std::string_view group_name = "default") const {
        return is_group_hovered(element_id(group_name));
    }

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

namespace detail {

// Stack-scoped thread-local declarative build context bound exclusively while building a transient
// frame tree, an isolated `RetainedView` subtree arena, or a `VirtualList` row slice arena.
struct ActiveBuildContext {
    FrameArena* arena = nullptr;
    ImageCache* images = nullptr;
    bool transient_frame = false;
};

inline ActiveBuildContext& current_build_context() noexcept {
    thread_local ActiveBuildContext ctx{};
    return ctx;
}

class ScopedBuildContext {
public:
    ScopedBuildContext(FrameArena* arena, ImageCache* images, bool transient_frame) noexcept
        : prev_(current_build_context()) {
        current_build_context() = {arena, images, transient_frame};
    }

    ~ScopedBuildContext() noexcept {
        current_build_context() = prev_;
    }

    ScopedBuildContext(const ScopedBuildContext&) = delete;
    ScopedBuildContext& operator=(const ScopedBuildContext&) = delete;

private:
    ActiveBuildContext prev_{};
};

} // namespace detail

template <typename TElement, typename... Args>
ElementPtr make_heap_element(Args&&... args) {
    return ElementPtr(new TElement(std::forward<Args>(args)...), ElementDeleter{false});
}

template <typename TElement, typename... Args>
ElementPtr make_arena_element(FrameArena& arena, Args&&... args) {
    TElement* raw = arena.create<TElement>(std::forward<Args>(args)...);
    return ElementPtr(raw, ElementDeleter{true});
}

template <typename TElement, typename... Args>
ElementPtr make_element(Args&&... args) {
    if (FrameArena* arena = detail::current_build_context().arena) {
        return make_arena_element<TElement>(*arena, std::forward<Args>(args)...);
    }
    return make_heap_element<TElement>(std::forward<Args>(args)...);
}

} // namespace prismaui
