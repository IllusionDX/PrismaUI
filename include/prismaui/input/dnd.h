#pragma once

#include <any>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include "prismaui/core/types.h"

namespace prismaui {

class Window;
class HitboxRegistry;
class Scene;
class GlyphCache;

/// Typed payload carried during an internal Drag & Drop session.
struct DragPayload {
    std::string type_tag;
    std::any data;
    std::string label;
    Color accent = rgb(0x3B82F6);
    Size ghost_size{132.0f, 28.0f};

    template <typename T>
    static DragPayload make(std::string tag, T value, std::string ghost_label = {},
                            Color badge_accent = rgb(0x3B82F6)) {
        DragPayload p;
        p.type_tag = std::move(tag);
        p.data = std::decay_t<T>(std::move(value));
        p.label = std::move(ghost_label);
        p.accent = badge_accent;
        return p;
    }

    bool valid() const noexcept { return !type_tag.empty() || data.has_value(); }
    bool is(std::string_view tag) const noexcept { return type_tag == tag; }

    template <typename T>
    const T* as() const noexcept {
        return std::any_cast<T>(&data);
    }
};

struct DragStartEvent {
    Vec2 start_position{};
    Vec2 current_position{};
    Modifiers mods{};
};

struct DragOverEvent {
    Vec2 position{};
    Vec2 local_position{};
    const DragPayload& payload;
    Modifiers mods{};
    bool accepted = false;

    void accept() noexcept { accepted = true; }
};

struct DropEvent {
    Vec2 position{};
    Vec2 local_position{};
    const DragPayload& payload;
    Modifiers mods{};
    bool handled = false;

    void accept() noexcept { handled = true; }
};

using DragStartHandler = std::function<std::optional<DragPayload>(const DragStartEvent&, Window&)>;
using DragOverHandler = std::function<void(DragOverEvent&, Window&)>;
using DropHandler = std::function<void(DropEvent&, Window&)>;

/// Per-window internal Drag & Drop state machine (zero globals, 4 DIP hysteresis threshold).
class DragController {
public:
    static constexpr float kHysteresisDip = 4.0f;

    void reset() noexcept;
    void cancel() noexcept;

    bool is_dragging() const noexcept { return active_; }
    uint64_t source_hitbox_id() const noexcept { return source_id_; }
    uint64_t hovered_drop_target_id() const noexcept { return active_ ? drop_target_id_ : 0; }
    const DragPayload* active_payload() const noexcept { return active_ ? &payload_ : nullptr; }
    Vec2 pointer_position() const noexcept { return current_pos_; }

    /// Records a potential drag source on left mouse press (waits for hysteresis before starting).
    void handle_mouse_down(Vec2 pos, Modifiers mods, const HitboxRegistry& hitboxes);

    /// Advances drag hysteresis or updates hovered drop target; returns true if drag is active or just started.
    bool handle_mouse_move(Vec2 pos, bool left_down, Modifiers mods,
                           const HitboxRegistry& hitboxes, Window& window);

    /// Dispatches `on_drop` to an accepted target if dragging; returns true if a drag session ended on this release.
    bool handle_mouse_up(Vec2 pos, Modifiers mods, const HitboxRegistry& hitboxes, Window& window);

    /// Renders a floating ghost visual in the top overlay pass while dragging.
    void paint_ghost(Scene& scene, GlyphCache* glyphs = nullptr, float dpi_scale = 1.0f) const;

private:
    void update_drop_target(Vec2 pos, Modifiers mods, const HitboxRegistry& hitboxes, Window& window);

    bool pending_ = false;
    bool active_ = false;
    uint64_t source_id_ = 0;
    uint64_t drop_target_id_ = 0;
    Vec2 press_pos_{};
    Vec2 current_pos_{};
    DragPayload payload_{};
};

} // namespace prismaui
