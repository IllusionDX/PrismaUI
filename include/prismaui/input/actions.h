#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

class Window;
struct KeyEvent;

namespace key {
inline constexpr uint32_t Backspace    = 0x08;
inline constexpr uint32_t Tab          = 0x09;
inline constexpr uint32_t Enter        = 0x0D;
inline constexpr uint32_t Shift        = 0x10;
inline constexpr uint32_t Control      = 0x11;
inline constexpr uint32_t Alt          = 0x12;
inline constexpr uint32_t Escape       = 0x1B;
inline constexpr uint32_t Space        = 0x20;
inline constexpr uint32_t PageUp       = 0x21;
inline constexpr uint32_t PageDown     = 0x22;
inline constexpr uint32_t End          = 0x23;
inline constexpr uint32_t Home         = 0x24;
inline constexpr uint32_t Left         = 0x25;
inline constexpr uint32_t Up           = 0x26;
inline constexpr uint32_t Right        = 0x27;
inline constexpr uint32_t Down         = 0x28;
inline constexpr uint32_t Insert       = 0x2D;
inline constexpr uint32_t Delete       = 0x2E;
inline constexpr uint32_t Super        = 0x5B;
inline constexpr uint32_t F1           = 0x70;
inline constexpr uint32_t F2           = 0x71;
inline constexpr uint32_t F3           = 0x72;
inline constexpr uint32_t F4           = 0x73;
inline constexpr uint32_t F5           = 0x74;
inline constexpr uint32_t F6           = 0x75;
inline constexpr uint32_t F7           = 0x76;
inline constexpr uint32_t F8           = 0x77;
inline constexpr uint32_t F9           = 0x78;
inline constexpr uint32_t F10          = 0x79;
inline constexpr uint32_t F11          = 0x7A;
inline constexpr uint32_t F12          = 0x7B;
inline constexpr uint32_t Semicolon    = 0xBA;
inline constexpr uint32_t Equal        = 0xBB;
inline constexpr uint32_t Comma        = 0xBC;
inline constexpr uint32_t Minus        = 0xBD;
inline constexpr uint32_t Period       = 0xBE;
inline constexpr uint32_t Slash        = 0xBF;
inline constexpr uint32_t Backquote    = 0xC0;
inline constexpr uint32_t BracketLeft  = 0xDB;
inline constexpr uint32_t Backslash    = 0xDC;
inline constexpr uint32_t BracketRight = 0xDD;
inline constexpr uint32_t Quote        = 0xDE;

constexpr bool is_modifier_only(uint32_t kc) noexcept {
    return (kc >= 0x10u && kc <= 0x12u) ||
           (kc == 0x5Bu || kc == 0x5Cu) ||
           (kc >= 0xA0u && kc <= 0xA5u);
}
} // namespace key

struct KeyChord {
    uint32_t key_code = 0;
    Modifiers mods{};

    constexpr bool valid() const noexcept { return key_code != 0; }

    constexpr bool operator==(const KeyChord& o) const noexcept {
        return key_code == o.key_code &&
               mods.ctrl == o.mods.ctrl &&
               mods.shift == o.mods.shift &&
               mods.alt == o.mods.alt &&
               mods.super == o.mods.super;
    }
    constexpr bool operator!=(const KeyChord& o) const noexcept { return !(*this == o); }

    static KeyChord parse(std::string_view spec);
    static std::vector<KeyChord> parse_sequence(std::string_view spec);
    std::string format() const;
};

// Structured keymap context frame pushed onto the UI tree (`div().key_context(...)`).
// Supports bare tags (`"Canvas"`), explicit tag clearing (`"!Modal"`), and key-value attributes (`"mode=brush"`).
class KeyContext {
public:
    struct Entry {
        std::string key;
        std::optional<std::string> value; // `std::nullopt` explicitly clears an inherited key/tag

        bool operator==(const Entry& o) const noexcept { return key == o.key && value == o.value; }
    };

    KeyContext() = default;
    KeyContext(const char* spec) : KeyContext(spec ? std::string_view(spec) : std::string_view{}) {}
    KeyContext(std::string_view spec);
    KeyContext(const std::string& spec) : KeyContext(std::string_view(spec)) {}

    static KeyContext parse(std::string_view spec) { return KeyContext(spec); }

    KeyContext& tag(std::string name) &;
    KeyContext&& tag(std::string name) && { tag(std::move(name)); return std::move(*this); }

    KeyContext& unset(std::string name) &;
    KeyContext&& unset(std::string name) && { unset(std::move(name)); return std::move(*this); }

    KeyContext& set(std::string key, std::string value) &;
    KeyContext&& set(std::string key, std::string value) && {
        set(std::move(key), std::move(value));
        return std::move(*this);
    }

    KeyContext& set_bool(std::string key, bool enabled) & {
        return set(std::move(key), enabled ? "true" : "false");
    }
    KeyContext&& set_bool(std::string key, bool enabled) && {
        set_bool(std::move(key), enabled);
        return std::move(*this);
    }

    bool empty() const noexcept { return entries_.empty(); }
    bool has(std::string_view key) const noexcept;
    std::optional<std::string_view> get(std::string_view key) const noexcept;
    const std::vector<Entry>& entries() const noexcept { return entries_; }
    std::string format() const;

    bool operator==(const KeyContext& o) const noexcept { return entries_ == o.entries_; }
    bool operator!=(const KeyContext& o) const noexcept { return !(*this == o); }

private:
    std::vector<Entry> entries_;
};

// Precompiled boolean predicate evaluated against an active `outer -> inner` stack of `KeyContext` frames.
// Grammar:
//   expr   := and ('||' and)*
//   and    := unary ('&&' unary)*
//   unary  := '!' unary | '(' expr ')' | atom
//   atom   := ident ('==' value | '!=' value | '>' ident)*
class ContextPredicate {
public:
    struct EvalResult {
        bool matched = false;
        int depth = -1; // Deepest positive context frame index (`0..N-1`), or `-1` for global / pure-negation
    };

    ContextPredicate() = default;
    ContextPredicate(const char* expr) : ContextPredicate(expr ? std::string_view(expr) : std::string_view{}) {}
    ContextPredicate(std::string_view expr);
    ContextPredicate(const std::string& expr) : ContextPredicate(std::string_view(expr)) {}

    static ContextPredicate parse(std::string_view expr) { return ContextPredicate(expr); }

    bool is_global() const noexcept { return ops_.empty() && valid_; }
    bool valid() const noexcept { return valid_; }
    const std::string& source() const noexcept { return source_; }

    EvalResult evaluate(std::span<const KeyContext> outer_to_inner) const noexcept;
    bool matches(std::span<const KeyContext> outer_to_inner) const noexcept {
        return evaluate(outer_to_inner).matched;
    }

private:
    enum class OpKind : uint8_t {
        HasTag = 0,
        Equals,
        NotEquals,
        AncestorDescendant,
        Not,
        And,
        Or
    };

    struct Op {
        OpKind kind = OpKind::HasTag;
        std::string lhs;
        std::string rhs;
    };

    std::string source_;
    std::vector<Op> ops_; // Postfix (RPN) instruction stream for allocation-free evaluation
    bool valid_ = true;
};

struct KeyBinding {
    std::vector<KeyChord> chords;
    std::string action;
    ContextPredicate predicate;
    bool is_unbind = false;

    KeyBinding() = default;

    KeyBinding(std::string_view keystrokes, std::string action_name, std::string_view context_expr = {})
        : chords(KeyChord::parse_sequence(keystrokes))
        , action(std::move(action_name))
        , predicate(context_expr)
        , is_unbind(false) {}

    KeyBinding(std::vector<KeyChord> chord_sequence, std::string action_name, ContextPredicate pred = {})
        : chords(std::move(chord_sequence))
        , action(std::move(action_name))
        , predicate(std::move(pred))
        , is_unbind(false) {}

    // Creates an explicit unbind rule that shadows earlier-registered bindings for `keystrokes`
    // at the same or outer context depth.
    static KeyBinding unbind(std::string_view keystrokes, std::string_view context_expr = {}) {
        KeyBinding b;
        b.chords = KeyChord::parse_sequence(keystrokes);
        b.predicate = ContextPredicate(context_expr);
        b.is_unbind = true;
        return b;
    }

    bool valid() const noexcept {
        if (chords.empty() || !predicate.valid()) return false;
        for (const auto& c : chords) {
            if (!c.valid()) return false;
        }
        return is_unbind || !action.empty();
    }

    std::string format_chords() const;
};

enum class KeyMatchStatus : uint8_t {
    None = 0,       // No binding matched
    Pending = 1,    // Matched a multi-chord prefix; waiting for next chord
    Dispatched = 2, // Exact binding matched and its registered action handler ran
    Unbound = 3,    // Explicitly disabled by an active `KeyBinding::unbind` rule
    Cancelled = 4   // Pending multi-chord sequence was cancelled (e.g. via Escape)
};

struct KeyMatchResult {
    KeyMatchStatus status = KeyMatchStatus::None;
    std::string action;

    constexpr bool consumed() const noexcept {
        return status == KeyMatchStatus::Pending ||
               status == KeyMatchStatus::Dispatched ||
               status == KeyMatchStatus::Cancelled;
    }
};

using ActionHandler = std::function<void(Window&)>;

class ActionRegistry {
public:
    void bind_key(KeyBinding binding);
    void unbind_key(std::string_view keystrokes, std::string_view context_expr = {});
    void clear_bindings();

    void on_action(std::string action_name, ActionHandler handler);
    bool has_action(std::string_view action_name) const;
    bool dispatch_action(std::string_view action_name, Window& window) const;

    KeyMatchResult match_key_chain(const KeyEvent& ev, Window& window,
                                   std::span<const KeyContext> outer_to_inner_contexts);
    KeyMatchResult match_key(const KeyEvent& ev, Window& window,
                             std::string_view active_context = {});

    bool handle_key_chain(const KeyEvent& ev, Window& window,
                          std::span<const KeyContext> outer_to_inner_contexts);
    bool handle_key(const KeyEvent& ev, Window& window,
                    std::string_view active_context = {});

    bool has_pending_chords() const noexcept { return !pending_chords_.empty(); }
    std::span<const KeyChord> pending_chords() const noexcept { return pending_chords_; }
    std::string format_pending_chords() const;
    void reset_pending_chords() noexcept { pending_chords_.clear(); }

    void set_chord_timeout_ms(uint32_t timeout_ms) noexcept { chord_timeout_ms_ = timeout_ms; }
    uint32_t chord_timeout_ms() const noexcept { return chord_timeout_ms_; }

    const std::vector<KeyBinding>& bindings() const noexcept { return bindings_; }

private:
    std::vector<KeyBinding> bindings_;
    std::unordered_map<std::string, ActionHandler> handlers_;
    std::vector<KeyChord> pending_chords_;
    std::chrono::steady_clock::time_point last_chord_time_{};
    uint32_t chord_timeout_ms_ = 1500;
};

} // namespace prismaui
