#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/input/events.h"

namespace pui {

class Window;

/// Portable virtual key codes (platform backends translate OS scan/VK codes into these).
namespace key {
inline constexpr uint32_t Escape = 0x1B;
inline constexpr uint32_t Enter  = 0x0D;
inline constexpr uint32_t Tab    = 0x09;
inline constexpr uint32_t Space  = 0x20;
inline constexpr uint32_t Backspace = 0x08;
inline constexpr uint32_t Delete = 0x2E;
inline constexpr uint32_t End    = 0x23;
inline constexpr uint32_t Home   = 0x24;
inline constexpr uint32_t Left   = 0x25;
inline constexpr uint32_t Up     = 0x26;
inline constexpr uint32_t Right  = 0x27;
inline constexpr uint32_t Down   = 0x28;
} // namespace key

struct KeyChord {
    uint32_t key_code = 0; // uppercase ASCII 'A'..'Z', '0'..'9', or pui::key::*
    Modifiers mods{};

    bool operator==(const KeyChord& o) const {
        return key_code == o.key_code &&
               mods.ctrl == o.mods.ctrl &&
               mods.shift == o.mods.shift &&
               mods.alt == o.mods.alt;
    }

    /// Parses shortcut strings: "secondary-o", "ctrl-shift-z", "alt-f4", "escape", "space".
    /// "secondary" maps to Ctrl on Windows/Linux (and Cmd on macOS).
    static KeyChord parse(std::string_view spec);
};

struct KeyBinding {
    KeyChord chord{};
    std::string action;
    std::string context; // optional scope filter (empty = global)

    KeyBinding(std::string_view keystroke, std::string action_name, std::string ctx = {})
        : chord(KeyChord::parse(keystroke))
        , action(std::move(action_name))
        , context(std::move(ctx)) {}
};

using ActionHandler = std::function<void(Window&)>;

/// Per-surface (zero-singleton) Action & KeyBinding registry.
/// Define an action once, bind it to shortcuts/menus/buttons, and dispatch cleanly.
class ActionRegistry {
public:
    void bind_key(KeyBinding binding);
    void on_action(std::string action_name, ActionHandler handler);

    /// Dispatches a named action immediately; returns true if a handler was registered.
    bool dispatch_action(std::string_view action_name, Window& window) const;

    /// Matches a KeyEvent against bound KeyBindings and dispatches the first matching action.
    bool handle_key(const KeyEvent& ev, Window& window, std::string_view active_context = {}) const;

    const std::vector<KeyBinding>& bindings() const { return bindings_; }

private:
    std::vector<KeyBinding> bindings_;
    std::unordered_map<std::string, ActionHandler> handlers_;
};

} // namespace pui
