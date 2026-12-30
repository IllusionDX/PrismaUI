#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
#include "prismaui/gfx/scene.h"
#include "prismaui/input/events.h"
#include "prismaui/layout/flexbox.h"
#include "prismaui/core/state.h"
#include "prismaui/ui/element.h"

namespace prismaui {

class Window;
class ViewRegistry;

enum ViewDirtyFlags : uint8_t {
    ViewDirty_Clean   = 0,
    ViewDirty_Paint   = 1 << 0, // Re-records `paint()` slice only; skips `render()`, Flexbox, and `prepaint()`
    ViewDirty_Subtree = 1 << 1  // Re-runs `render()`, local Flexbox layout, `prepaint()`, and `paint()`
};

// Base class for retained declarative subtrees.
// Owns persistent view state across frames while caching its built `Element` subtree, Flexbox layout,
// `Hitbox` slice, and `RecordedSceneSlice` so clean panels incur zero rebuild or layout overhead
// during high-frequency (240-1000 Hz) sibling canvas updates.
class RetainedView {
public:
    virtual ~RetainedView() = default;

    virtual ElementPtr render(Window& window) = 0;

    // Marks only the recorded display-list slice dirty without rebuilding elements or recalculating layout.
    void invalidate_paint();

    // Marks the declarative element subtree and layout dirty so `render()` re-executes on the next frame.
    void invalidate_subtree();
    void invalidate_layout() { invalidate_subtree(); }

    uint64_t view_id() const noexcept { return view_id_; }
    uint32_t render_count() const noexcept;
    uint32_t layout_count() const noexcept;
    uint32_t paint_count() const noexcept;

private:
    friend class ViewRegistry;
    ViewRegistry* registry_ = nullptr;
    uint64_t view_id_ = 0;
};

template <typename V>
concept RetainedViewLike = std::derived_from<std::remove_cvref_t<V>, RetainedView>;

template <typename V>
struct ViewHandle {
    uint64_t id = 0;
    uint32_t generation = 0;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const ViewHandle& o) const noexcept {
        return id == o.id && generation == o.generation;
    }
    constexpr bool operator!=(const ViewHandle& o) const noexcept { return !(*this == o); }
};

// Per-window retained view registry storing cached subtrees, local layout trees, hitbox slices,
// and recorded `SceneCommand` slices with zero global state.
class ViewRegistry {
public:
    struct ViewRecord {
        std::type_index type{typeid(void)};
        uint32_t generation = 1;
        uint8_t dirty_flags = ViewDirty_Subtree | ViewDirty_Paint;

        std::shared_ptr<RetainedView> instance;
        FrameArena subtree_arena{16 * 1024};
        ElementPtr cached_root;
        std::vector<uint64_t> owned_state_ids;
        SubscriptionGroup owned_subscriptions;

        LayoutTree local_layout;
        LayoutNodeId local_root_id = kInvalidLayoutNode;
        Size measured_intrinsic{};
        Size last_allocated_size{-1.0f, -1.0f};
        float last_dpi_scale = 0.0f;
        float last_root_font_size = 0.0f;
        bool layout_valid = false;

        bool hitboxes_valid = false;
        bool had_mouse_inside = false;
        Vec2 last_origin{-1e9f, -1e9f};
        Vec2 last_mouse_local{-1e9f, -1e9f};
        uint64_t last_focused_id = 0;
        uint64_t last_parent_hitbox_id = 0;
        std::vector<KeyContext> last_context_stack;
        std::vector<GroupScopeEntry> last_group_stack;
        uint64_t last_group_hover_mask = 0;
        std::vector<Hitbox> cached_local_hitboxes;

        bool scene_valid = false;
        RecordedSceneSlice cached_scene_slice;

        uint32_t render_count = 0;
        uint32_t layout_count = 0;
        uint32_t paint_count = 0;

        bool contains_hitbox_id(uint64_t target_id) const noexcept {
            if (target_id == 0) return false;
            for (const auto& hb : cached_local_hitboxes) {
                if (hb.id == target_id) return true;
            }
            return false;
        }
    };

    ViewRegistry() = default;
    ~ViewRegistry() = default;

    ViewRegistry(const ViewRegistry&) = delete;
    ViewRegistry& operator=(const ViewRegistry&) = delete;

    void attach_window(Window* win, std::function<void()> on_dirty) {
        owner_window_ = win;
        on_dirty_ = std::move(on_dirty);
    }

    Window* owner_window() const noexcept { return owner_window_; }

    template <RetainedViewLike V, typename... Args>
    ViewHandle<V> create(Args&&... args) {
        using StoredV = std::remove_cvref_t<V>;
        const uint64_t id = next_id_++;
        const uint32_t gen = 1;
        auto ptr = std::make_shared<StoredV>(std::forward<Args>(args)...);
        ptr->registry_ = this;
        ptr->view_id_ = id;

        ViewRecord rec{};
        rec.type = std::type_index(typeid(StoredV));
        rec.generation = gen;
        rec.dirty_flags = ViewDirty_Subtree | ViewDirty_Paint;
        rec.instance = std::move(ptr);
        records_.emplace(id, std::move(rec));
        return ViewHandle<V>{id, gen};
    }

    template <RetainedViewLike V>
    V* get(ViewHandle<V> handle) const {
        using StoredV = std::remove_cvref_t<V>;
        auto it = records_.find(handle.id);
        if (it == records_.end()) return nullptr;
        if (it->second.generation != handle.generation ||
            it->second.type != std::type_index(typeid(StoredV))) {
            return nullptr;
        }
        return static_cast<StoredV*>(it->second.instance.get());
    }

    void attach_subscription(uint64_t view_id, Subscription sub) {
        if (auto* rec = find_record(view_id)) {
            rec->owned_subscriptions.add(std::move(sub));
        }
    }

    template <RetainedViewLike V>
    bool destroy(ViewHandle<V> handle) {
        auto it = records_.find(handle.id);
        if (it == records_.end() || it->second.generation != handle.generation) return false;
        if (it->second.instance) {
            it->second.instance->registry_ = nullptr;
            it->second.instance->view_id_ = 0;
        }
        records_.erase(it);
        return true;
    }

    ViewRecord* find_record(uint64_t id, uint32_t generation = 0);
    const ViewRecord* find_record(uint64_t id, uint32_t generation = 0) const;

    void mark_paint_dirty(uint64_t id);
    void mark_subtree_dirty(uint64_t id);
    void mark_all_dirty();

    size_t size() const noexcept { return records_.size(); }
    void clear();

private:
    Window* owner_window_ = nullptr;
    std::function<void()> on_dirty_;
    uint64_t next_id_ = 1;
    std::unordered_map<uint64_t, ViewRecord> records_;
};

// Declarative element mounting a retained `ViewHandle<V>` inside an outer Flexbox parent.
class RetainedViewElement : public Element {
public:
    RetainedViewElement(ViewRegistry* registry, uint64_t view_id, uint32_t generation)
        : registry_(registry), view_id_(view_id), generation_(generation) {}

    RetainedViewElement(RetainedViewElement&&) noexcept = default;
    RetainedViewElement& operator=(RetainedViewElement&&) noexcept = default;

#define PUI_RVIEW_METHOD(name, params, body) \
    RetainedViewElement&  name params &  { body return *this; } \
    RetainedViewElement&& name params && { body return std::move(*this); }

    PUI_RVIEW_METHOD(flex_1, (), { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; })
    PUI_RVIEW_METHOD(flex_grow, (float v = 1.0f), { style_.flex_grow = v; })
    PUI_RVIEW_METHOD(flex_shrink, (float v = 1.0f), { style_.flex_shrink = v; })
    PUI_RVIEW_METHOD(flex_none, (), { style_.flex_grow = 0.0f; style_.flex_shrink = 0.0f; })
    PUI_RVIEW_METHOD(w, (float px_val), { style_.width = Length::px(px_val); })
    PUI_RVIEW_METHOD(h, (float px_val), { style_.height = Length::px(px_val); })
    PUI_RVIEW_METHOD(w_pct, (float pct), { style_.width = Length::percent(pct); })
    PUI_RVIEW_METHOD(h_pct, (float pct), { style_.height = Length::percent(pct); })
    PUI_RVIEW_METHOD(w_full, (), { style_.width = Length::percent(100.0f); })
    PUI_RVIEW_METHOD(h_full, (), { style_.height = Length::percent(100.0f); })
    PUI_RVIEW_METHOD(size_full, (), { style_.width = Length::percent(100.0f); style_.height = Length::percent(100.0f); })
    PUI_RVIEW_METHOD(min_w, (float px_val), { style_.min_width = px_val; })
    PUI_RVIEW_METHOD(min_h, (float px_val), { style_.min_height = px_val; })
    PUI_RVIEW_METHOD(max_w, (float px_val), { style_.max_width = px_val; })
    PUI_RVIEW_METHOD(max_h, (float px_val), { style_.max_height = px_val; })
    PUI_RVIEW_METHOD(clip, (bool enabled = true), { clip_ = enabled; })

#undef PUI_RVIEW_METHOD

    ElementPtr into_any() && {
        return make_element<RetainedViewElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    ViewRegistry* registry_ = nullptr;
    uint64_t view_id_ = 0;
    uint32_t generation_ = 0;
    FlexStyle style_{};
    bool clip_ = false;
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
};

} // namespace prismaui
