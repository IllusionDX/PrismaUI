#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/input/actions.h"
#include "prismaui/input/dnd.h"

namespace prismaui {

class Window;
class TextInputHandler;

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
    TextInput,
    Menu,
    MenuItem,
    Panel,
    Canvas,
    Window,
    Toolbar,
    Dialog,
    ListItem,
    TitleBar
};

/// Semantic client-side decoration (CSD) hit-test area for custom titlebars and frameless windows.
enum class WindowControlArea : uint8_t {
    None = 0,
    Drag = 1,
    Minimize = 2,
    Maximize = 3,
    Close = 4
};

enum class MouseButton : uint8_t {
    Left = 0,
    Right = 1,
    Middle = 2
};

/// Unified device type for mouse, digital stylus/tablet pen, eraser tip, and touch input.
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

enum class EventPhase : uint8_t {
    Capture = 0, // Outermost ancestor down to target
    Bubble = 1   // Target up to outermost ancestor
};

namespace pointer_buttons {
constexpr uint32_t Left   = 1u << 0;
constexpr uint32_t Right  = 1u << 1;
constexpr uint32_t Middle = 1u << 2;
constexpr uint32_t Barrel = 1u << 3;
constexpr uint32_t Eraser = 1u << 4;
} // namespace pointer_buttons

struct PointerSample {
    Vec2 position{};
    float pressure = 1.0f;
    float tangential_pressure = 0.0f;
    float tilt_x = 0.0f;
    float tilt_y = 0.0f;
    float twist = 0.0f;
    uint64_t timestamp_us = 0;
};

struct PointerEvent {
    uint32_t pointer_id = 0;
    PointerType pointer_type = PointerType::Mouse;
    PointerAction action = PointerAction::Move;
    bool is_primary = true;
    MouseButton button = MouseButton::Left;
    uint32_t buttons_mask = 0;
    PointerSample sample{};
    std::vector<PointerSample> coalesced;
    Modifiers mods{};
    bool handled = false;
    EventPhase phase = EventPhase::Bubble;

    void stop_propagation() noexcept { handled = true; }
};

enum class CursorKind : uint8_t {
    Default = 0,
    Hand,
    IBeam,
    ResizeEW,
    ResizeNS,
    Crosshair,
    Hidden,
    ZoomIn,
    ZoomOut
};

enum class HitboxBehavior : uint8_t {
    Normal = 0,      // Receives events and bubbles unhandled mouse/wheel events to deeper hitboxes
    BlockMouse = 1,  // Blocks all hit-testing and hover occlusion beneath this hitbox (e.g. modal backdrop, popup card)
    Passthrough = 2  // Non-interactive for pointer hit-testing (pointer-events: none)
};

struct MouseDownEvent {
    Vec2 position{};
    MouseButton button = MouseButton::Left;
    Modifiers mods{};
    uint32_t click_count = 1;
    bool handled = false;
    EventPhase phase = EventPhase::Bubble;

    void stop_propagation() noexcept { handled = true; }
};

struct MouseMoveEvent {
    Vec2 position{};
    Vec2 delta{};
    bool left_down = false;
    bool right_down = false;
    bool middle_down = false;
    Modifiers mods{};
    bool handled = false;

    void stop_propagation() noexcept { handled = true; }
};

struct MouseUpEvent {
    Vec2 position{};
    MouseButton button = MouseButton::Left;
    Modifiers mods{};
    bool handled = false;

    void stop_propagation() noexcept { handled = true; }
};

struct ClickEvent {
    Vec2 position{};
    Modifiers mods{};
    bool from_keyboard = false;
    uint32_t click_count = 1;
};

struct MouseWheelEvent {
    Vec2 position{};
    float delta_y = 0.0f;
    float delta_x = 0.0f;
    Modifiers mods{};
    bool handled = false;
    EventPhase phase = EventPhase::Bubble;

    void stop_propagation() noexcept { handled = true; }
};

struct KeyEvent {
    uint32_t key_code = 0;
    bool pressed = false;
    Modifiers mods{};
    bool handled = false;
    EventPhase phase = EventPhase::Bubble;

    void stop_propagation() noexcept { handled = true; }
};

struct TextInputEvent {
    uint32_t codepoint = 0;
    bool handled = false;

    void stop_propagation() noexcept { handled = true; }
};

/// Cross-platform Input Method Editor (IME) / dead-key composition event (`TextInputClient` contract).
struct ImeCompositionEvent {
    std::string preedit_text;   // Uncommitted composition string (UTF-8)
    std::string committed_text; // Final committed UTF-8 string when `committed == true`
    size_t selection_start = 0; // Caret / clause start byte offset inside `preedit_text`
    size_t selection_end = 0;   // Caret / clause end byte offset inside `preedit_text`
    bool committed = false;
    bool canceled = false;
    bool handled = false;

    void stop_propagation() noexcept { handled = true; }
};

using MouseDownHandler = std::function<void(MouseDownEvent&)>;
using MouseMoveHandler = std::function<void(MouseMoveEvent&)>;
using MouseUpHandler = std::function<void(MouseUpEvent&)>;
using MouseWheelHandler = std::function<void(MouseWheelEvent&)>;
using PointerHandler = std::function<void(PointerEvent&)>;
using ClickHandler = std::function<void(ClickEvent&, Window&)>;
using KeyHandler = std::function<void(KeyEvent&, Window&)>;
using TextInputCallback = std::function<void(TextInputEvent&, Window&)>;
using ImeCompositionHandler = std::function<void(ImeCompositionEvent&, Window&)>;
using FocusHandler = std::function<void(Window&)>;

struct Hitbox {
    uint64_t id = 0;
    uint64_t parent_id = 0;
    Rect bounds{};
    CursorKind cursor = CursorKind::Default;
    HitboxBehavior behavior = HitboxBehavior::Normal;
    bool opaque = true;

    Role role = Role::None;
    WindowControlArea window_control = WindowControlArea::None;
    std::string aria_label;
    KeyContext key_context;
    std::vector<KeyContext> key_context_chain; // Outermost -> innermost inherited key contexts
    int32_t tab_index = 0;
    bool tab_stop = false;
    bool focusable = false;

    MouseDownHandler on_mouse_down_capture;
    MouseDownHandler on_mouse_down;
    MouseMoveHandler on_mouse_move;
    MouseUpHandler on_mouse_up;
    MouseWheelHandler on_mouse_wheel_capture;
    MouseWheelHandler on_mouse_wheel;
    PointerHandler on_pointer;
    ClickHandler on_click;
    KeyHandler on_key_capture;
    KeyHandler on_key;
    TextInputCallback on_text_input;
    ImeCompositionHandler on_ime_composition;
    TextInputHandler* text_input_handler = nullptr;
    FocusHandler on_focus;
    FocusHandler on_blur;
    std::function<void()> on_dismiss;
    std::function<void()> on_mouse_enter;
    std::function<void()> on_mouse_leave;

    DragStartHandler on_drag;
    DragOverHandler on_drag_over;
    DropHandler on_drop;

    bool is_click_focusable() const noexcept { return focusable || tab_stop; }
    bool is_sequential_tab_stop() const noexcept { return tab_stop && tab_index >= 0 && id != 0; }

    bool has_pointer_handlers() const {
        return static_cast<bool>(on_click) ||
               static_cast<bool>(on_mouse_down_capture) ||
               static_cast<bool>(on_mouse_down) ||
               static_cast<bool>(on_mouse_move) ||
               static_cast<bool>(on_mouse_up) ||
               static_cast<bool>(on_pointer) ||
               static_cast<bool>(on_drag) ||
               static_cast<bool>(on_drag_over) ||
               static_cast<bool>(on_drop) ||
               cursor != CursorKind::Default;
    }
};

/// Per-frame Z-ordered hitbox list populated during `prepaint()`.
/// Resolves Z-ordered hover occlusion, pointer passthrough, parent-child Capture/Bubble chains, and focus traversal.
class HitboxRegistry {
public:
    void clear() {
        hitboxes_.clear();
        hovered_ids_.clear();
        hovered_ancestor_ids_.clear();
        next_auto_id_ = 1;
    }

    uint64_t allocate_auto_id() {
        return 0x8000000000000000ull | (next_auto_id_++);
    }

    void insert(Hitbox hb) {
        if (!hb.bounds.empty()) {
            if (!hb.opaque && hb.behavior == HitboxBehavior::Normal) {
                hb.behavior = HitboxBehavior::Passthrough;
            }
            if (hb.tab_stop) {
                hb.focusable = true;
            }
            hitboxes_.push_back(std::move(hb));
        }
    }

    WindowControlArea hit_test_window_control(Vec2 pos) const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            const auto& hb = hitboxes_[i];
            if (!hb.bounds.contains(pos)) continue;
            if (hb.window_control != WindowControlArea::None) return hb.window_control;
            if (hb.behavior == HitboxBehavior::BlockMouse || hb.has_pointer_handlers()) {
                return WindowControlArea::None;
            }
        }
        return WindowControlArea::None;
    }

    const Hitbox* top_hit(Vec2 pos) const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            const auto& hb = hitboxes_[i];
            if (hb.behavior == HitboxBehavior::Passthrough) continue;
            if (hb.bounds.contains(pos)) return &hb;
        }
        return nullptr;
    }

    /// Collects Z-ordered hitboxes at `pos` from topmost (innermost) down to the first `BlockMouse` barrier.
    void hits_at(Vec2 pos, std::vector<const Hitbox*>& out) const {
        out.clear();
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            const auto& hb = hitboxes_[i];
            if (hb.behavior == HitboxBehavior::Passthrough) continue;
            if (!hb.bounds.contains(pos)) continue;
            out.push_back(&hb);
            if (hb.behavior == HitboxBehavior::BlockMouse) break;
        }
    }

    const Hitbox* top_wheel_hit(Vec2 pos) const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            const auto& hb = hitboxes_[i];
            if (hb.behavior == HitboxBehavior::Passthrough) continue;
            if (!hb.bounds.contains(pos)) continue;
            if (hb.on_mouse_wheel || hb.on_mouse_wheel_capture) return &hb;
            if (hb.behavior == HitboxBehavior::BlockMouse) break;
        }
        return nullptr;
    }

    const Hitbox* top_dismiss_hit() const {
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            if (hitboxes_[i].on_dismiss) return &hitboxes_[i];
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

    /// Builds the structural ancestor chain from outermost root `[0]` down to `target_id` `[N-1]`.
    void ancestor_chain(uint64_t target_id, std::vector<const Hitbox*>& out_root_to_target) const {
        out_root_to_target.clear();
        uint64_t cur = target_id;
        size_t guard = 0;
        while (cur != 0 && guard++ < hitboxes_.size()) {
            const Hitbox* hb = find_by_id(cur);
            if (!hb) break;
            out_root_to_target.push_back(hb);
            if (hb->parent_id == cur) break;
            cur = hb->parent_id;
        }
        std::reverse(out_root_to_target.begin(), out_root_to_target.end());
    }

    /// Computes true Z-occluded hover set after `prepaint()` completes and before `paint()` runs.
    void resolve_hover(Vec2 mouse_pos, uint64_t captured_id) {
        hovered_ids_.clear();
        hovered_ancestor_ids_.clear();
        if (captured_id != 0) {
            if (const Hitbox* cap = find_by_id(captured_id)) {
                if (cap->bounds.contains(mouse_pos)) {
                    mark_hovered_with_ancestors(captured_id);
                }
            }
            return;
        }
        for (int i = static_cast<int>(hitboxes_.size()) - 1; i >= 0; --i) {
            const auto& hb = hitboxes_[i];
            if (hb.behavior == HitboxBehavior::Passthrough) continue;
            if (!hb.bounds.contains(mouse_pos)) continue;
            if (hb.id != 0) mark_hovered_with_ancestors(hb.id);
            if (hb.behavior == HitboxBehavior::BlockMouse || hb.has_pointer_handlers()) {
                break;
            }
        }
    }

    bool is_hovered(uint64_t id) const {
        return id != 0 && hovered_ids_.find(id) != hovered_ids_.end();
    }

    /// Returns true when `id` itself or any structural descendant hitbox of `id` is currently hovered.
    bool is_within_hovered(uint64_t id) const {
        return id != 0 && hovered_ancestor_ids_.find(id) != hovered_ancestor_ids_.end();
    }

    const std::unordered_set<uint64_t>& hovered_ids() const { return hovered_ids_; }
    const std::unordered_set<uint64_t>& hovered_ancestor_ids() const { return hovered_ancestor_ids_; }

    // Computes the deterministic sequential Tab ring:
    //   1. Elements with `tab_index > 0` sorted ascending (`1, 2, 3...`), preserving UI tree order on ties.
    //   2. Elements with `tab_index == 0` in natural UI tree order.
    //   3. Elements with `tab_index < 0` or `tab_stop == false` are excluded from Tab cycling.
    std::vector<uint64_t> tab_order() const {
        struct Entry {
            uint64_t id = 0;
            int32_t tab_index = 0;
            size_t seq = 0;
        };
        std::vector<Entry> entries;
        std::unordered_set<uint64_t> seen;
        entries.reserve(hitboxes_.size());

        for (size_t i = 0; i < hitboxes_.size(); ++i) {
            const auto& hb = hitboxes_[i];
            if (!hb.is_sequential_tab_stop()) continue;
            if (seen.insert(hb.id).second) {
                entries.push_back({hb.id, hb.tab_index, i});
            }
        }

        std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            const bool a_pos = a.tab_index > 0;
            const bool b_pos = b.tab_index > 0;
            if (a_pos != b_pos) return a_pos; // Positive indices precede zero indices
            if (a_pos && a.tab_index != b.tab_index) return a.tab_index < b.tab_index;
            return a.seq < b.seq;
        });

        std::vector<uint64_t> out;
        out.reserve(entries.size());
        for (const auto& e : entries) {
            out.push_back(e.id);
        }
        return out;
    }

    uint64_t next_focus_id(uint64_t current_id, bool backwards = false) const {
        const std::vector<uint64_t> stops = tab_order();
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
    void mark_hovered_with_ancestors(uint64_t id) {
        if (id == 0) return;
        hovered_ids_.insert(id);
        uint64_t cur = id;
        size_t guard = 0;
        while (cur != 0 && guard++ < hitboxes_.size()) {
            hovered_ancestor_ids_.insert(cur);
            const Hitbox* hb = find_by_id(cur);
            if (!hb || hb->parent_id == cur) break;
            cur = hb->parent_id;
        }
    }

    std::vector<Hitbox> hitboxes_;
    std::unordered_set<uint64_t> hovered_ids_;
    std::unordered_set<uint64_t> hovered_ancestor_ids_;
    uint64_t next_auto_id_ = 1;
};

} // namespace prismaui
