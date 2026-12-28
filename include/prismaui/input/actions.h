#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/input/events.h"

namespace prismaui {

class Window;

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
    uint32_t key_code = 0;
    Modifiers mods{};

    bool operator==(const KeyChord& o) const {
        return key_code == o.key_code &&
               mods.ctrl == o.mods.ctrl &&
               mods.shift == o.mods.shift &&
               mods.alt == o.mods.alt &&
               mods.super == o.mods.super;
    }

    static KeyChord parse(std::string_view spec);
};

struct KeyBinding {
    KeyChord chord{};
    std::string action;
    std::string context;

    KeyBinding(std::string_view keystroke, std::string action_name, std::string ctx = {})
        : chord(KeyChord::parse(keystroke))
        , action(std::move(action_name))
        , context(std::move(ctx)) {}
};

using ActionHandler = std::function<void(Window&)>;

class ActionRegistry {
public:
    void bind_key(KeyBinding binding);
    void on_action(std::string action_name, ActionHandler handler);
    bool dispatch_action(std::string_view action_name, Window& window) const;
    bool handle_key(const KeyEvent& ev, Window& window, std::string_view active_context = {}) const;

    /// Matches against a hierarchical context chain (`outermost -> innermost`), giving highest priority
    /// to the innermost context, walking outward to ancestors, and falling back to global (`""`) bindings.
    bool handle_key_chain(const KeyEvent& ev, Window& window,
                          const std::vector<std::string>& outer_to_inner_contexts) const;

    const std::vector<KeyBinding>& bindings() const { return bindings_; }

private:
    std::vector<KeyBinding> bindings_;
    std::unordered_map<std::string, ActionHandler> handlers_;
};

} // namespace prismaui
