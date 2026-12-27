#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include "prismaui/core/types.h"

namespace pui {

class Window;

/// Compile-time / runtime FNV-1a 64-bit hash for string element IDs (`div().id("counter")`).
constexpr uint64_t element_id(std::string_view name) {
    uint64_t h = 14695981039346656037ull;
    for (char c : name) {
        h ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        h *= 1099511628211ull;
    }
    return h == 0 ? 1ull : h;
}

enum class WindowAppearance : uint8_t {
    Dark = 0,
    Light = 1
};

enum class Role : uint8_t {
    None = 0,
    Button,
    Checkbox,
    Slider,
    TextBox,
    Menu,
    MenuItem,
    Panel,
    Canvas
};

enum class MouseButton : uint8_t { Left = 0, Right = 1, Middle = 2 };

struct Modifiers {
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
};

enum class PointerType : uint8_t {
    Mouse = 0,
    Pen = 1,
    Eraser = 2,
    Touch = 3
};

enum class PointerAction : uint8_t {
    Down = 0,
    Move = 1,
    Up = 2,
    Cancel = 3
};

namespace pointer_buttons {
constexpr uint32_t Left   = 1u << 0;
constexpr uint32_t Right  = 1u << 1;
constexpr uint32_t Middle = 1u << 2;
constexpr uint32_t Barrel = 1u << 3;
constexpr uint32_t Eraser = 1u << 4;
} // namespace pointer_buttons

/// Single high-frequency pointer sample (mouse, stylus pen/eraser, or touch).
struct PointerSample {
    Vec2 position{};            // logical DIPs
    float pressure = 1.0f;      // 0.0..1.0 (0.0 for hover, 1.0 default for pressed mouse)
    float tilt_x = 0.0f;        // degrees (-90..90)
    float tilt_y = 0.0f;        // degrees (-90..90)
    float twist = 0.0f;         // degrees (0..360)
    uint64_t timestamp_us = 0;  // monotonic microseconds
};

/// Unified cross-platform pointer event carrying optional coalesced high-frequency samples
/// so 240Hz+ drawing tablets never lose intermediate points between rendered frames.
struct PointerEvent {
    uint32_t pointer_id = 0;
    PointerType pointer_type = PointerType::Mouse;
    PointerAction action = PointerAction::Move;
    bool is_primary = true;
    MouseButton button = MouseButton::Left;
    uint32_t buttons_mask = 0;
    PointerSample sample{};
    std::vector<PointerSample> coalesced; // chronological samples (oldest -> newest)
    Modifiers mods{};
    bool handled = false;
};

enum class CursorKind : uint8_t {
    Default = 0,
    Hand,
    IBeam,
    ResizeEW,
    ResizeNS,
    Crosshair,
    Hidden
};

struct MouseDownEvent {
    Vec2 position{};
    MouseButton button = MouseButton::Left;
    Modifiers mods{};
    bool handled = false;
};

struct MouseMoveEvent {
    Vec2 position{};
    Vec2 delta{};
    bool left_down = false;
    bool right_down = false;
    bool middle_down = false;
    Modifiers mods{};
    bool handled = false;
};

struct MouseUpEvent {
    Vec2 position{};
    MouseButton button = MouseButton::Left;
    Modifiers mods{};
    bool handled = false;
};

struct ClickEvent {
    Vec2 position{};
    Modifiers mods{};
    bool from_keyboard = false;
};

struct MouseWheelEvent {
    Vec2 position{};
    float delta_y = 0.0f;
    Modifiers mods{};
    bool handled = false;
};

struct KeyEvent {
    uint32_t key_code = 0; // uppercase ASCII or pui::key::*
    bool pressed = false;
    Modifiers mods{};
    bool handled = false;
};

struct TextInputEvent {
    uint32_t codepoint = 0; // full Unicode scalar value (decoded from WM_CHAR / IME)
    bool handled = false;
};

using MouseDownHandler = std::function<void(MouseDownEvent&)>;
using MouseMoveHandler = std::function<void(MouseMoveEvent&)>;
using MouseUpHandler = std::function<void(MouseUpEvent&)>;
using MouseWheelHandler = std::function<void(MouseWheelEvent&)>;
using PointerHandler = std::function<void(PointerEvent&)>;
using ClickHandler = std::function<void(ClickEvent&, Window&)>;
using KeyHandler = std::function<void(KeyEvent&, Window&)>;
using TextInputHandler = std::function<void(TextInputEvent&, Window&)>;

struct Hitbox {
    uint64_t id = 0;
    Rect bounds{};
    CursorKind cursor = CursorKind::Default;
    bool opaque = true;

    // Accessibility & keyboard focus metadata
    Role role = Role::None;
    std::string aria_label;
    bool tab_stop = false;

    MouseDownHandler on_mouse_down;
    MouseMoveHandler on_mouse_move;
    MouseUpHandler on_mouse_up;
    MouseWheelHandler on_mouse_wheel;
    PointerHandler on_pointer;
    ClickHandler on_click;
    KeyHandler on_key;
    TextInputHandler on_text_input;
    std::function<void()> on_dismiss;
};

/// Per-frame Z-ordered hitbox list populated during `prepaint()`.
/// Events hit-test in reverse paint order (topmost element wins cleanly, zero airspace).
class HitboxRegistry {
public:
    void clear() { hitboxes_.clear(); }

    void insert(Hitbox hb) {
        if (!hb.bounds.empty())
            hitboxes_.push_back(std::move(hb));
    }

    const Hitbox* top_hit(Vec2 pos) const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            if (hitboxes_[i].bounds.contains(pos))
                return &hitboxes_[i];
        }
        return nullptr;
    }

    /// Walks reverse Z-order to find the topmost hitbox containing `pos` that handles mouse wheel.
    /// Allows wheel events over buttons/rows inside a scroll container to bubble to the container.
    const Hitbox* top_wheel_hit(Vec2 pos) const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            if (hitboxes_[i].on_mouse_wheel && hitboxes_[i].bounds.contains(pos))
                return &hitboxes_[i];
        }
        return nullptr;
    }

    /// Finds the topmost dismissible overlay hitbox (used when pressing Escape).
    const Hitbox* top_dismiss_hit() const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            if (hitboxes_[i].on_dismiss)
                return &hitboxes_[i];
        }
        return nullptr;
    }

    const Hitbox* find_by_id(uint64_t id) const {
        if (id == 0) return nullptr;
        for (const auto& hb : hitboxes_) {
            if (hb.id == id) return &hb;
        }
        return nullptr;
    }

    /// Computes next or previous focusable (`tab_stop == true`) hitbox ID for Tab / Shift+Tab navigation.
    uint64_t next_focus_id(uint64_t current_id, bool backwards = false) const {
        std::vector<uint64_t> stops;
        for (const auto& hb : hitboxes_) {
            if (hb.tab_stop && hb.id != 0) stops.push_back(hb.id);
        }
        if (stops.empty()) return 0;
        for (size_t i = 0; i < stops.size(); ++i) {
            if (stops[i] == current_id) {
                if (backwards) return stops[(i + stops.size() - 1) % stops.size()];
                return stops[(i + 1) % stops.size()];
            }
        }
        return backwards ? stops.back() : stops.front();
    }

    const std::vector<Hitbox>& all() const { return hitboxes_; }

private:
    std::vector<Hitbox> hitboxes_;
};

} // namespace pui
