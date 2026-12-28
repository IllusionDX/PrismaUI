#include "prismaui/input/actions.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include "prismaui/input/events.h"

namespace prismaui {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string s;
    s.reserve(sv.size());
    for (char c : sv) {
        s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return s;
}

std::string_view trim_ascii(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool is_falsy_value(std::string_view v) noexcept {
    return v.empty() || v == "false" || v == "0";
}

uint32_t parse_single_key_token(std::string_view low) {
    if (low == "escape" || low == "esc") return key::Escape;
    if (low == "enter" || low == "return") return key::Enter;
    if (low == "tab") return key::Tab;
    if (low == "space") return key::Space;
    if (low == "backspace") return key::Backspace;
    if (low == "delete" || low == "del") return key::Delete;
    if (low == "insert" || low == "ins") return key::Insert;
    if (low == "home") return key::Home;
    if (low == "end") return key::End;
    if (low == "pageup" || low == "pgup") return key::PageUp;
    if (low == "pagedown" || low == "pgdn") return key::PageDown;
    if (low == "left") return key::Left;
    if (low == "up") return key::Up;
    if (low == "right") return key::Right;
    if (low == "down") return key::Down;
    if (low == "[" || low == "bracketleft") return key::BracketLeft;
    if (low == "]" || low == "bracketright") return key::BracketRight;
    if (low == "\\" || low == "backslash") return key::Backslash;
    if (low == "-" || low == "minus") return key::Minus;
    if (low == "=" || low == "+" || low == "equal" || low == "plus") return key::Equal;
    if (low == "," || low == "comma") return key::Comma;
    if (low == "." || low == "period") return key::Period;
    if (low == "/" || low == "slash") return key::Slash;
    if (low == ";" || low == "semicolon") return key::Semicolon;
    if (low == "'" || low == "quote") return key::Quote;
    if (low == "`" || low == "backquote") return key::Backquote;

    if (low.size() == 1) {
        const unsigned char ch = static_cast<unsigned char>(low[0]);
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            return static_cast<uint32_t>(std::toupper(ch));
        }
    }
    if (low.size() >= 2 && low[0] == 'f' && std::isdigit(static_cast<unsigned char>(low[1]))) {
        int fnum = std::atoi(std::string(low.substr(1)).c_str());
        if (fnum >= 1 && fnum <= 24) {
            return 0x70u + static_cast<uint32_t>(fnum - 1);
        }
    }
    return 0;
}

std::string format_keycode(uint32_t kc) {
    switch (kc) {
        case key::Escape:       return "escape";
        case key::Enter:        return "enter";
        case key::Tab:          return "tab";
        case key::Space:        return "space";
        case key::Backspace:    return "backspace";
        case key::Delete:       return "delete";
        case key::Insert:       return "insert";
        case key::Home:         return "home";
        case key::End:          return "end";
        case key::PageUp:       return "pageup";
        case key::PageDown:     return "pagedown";
        case key::Left:         return "left";
        case key::Up:           return "up";
        case key::Right:        return "right";
        case key::Down:         return "down";
        case key::BracketLeft:  return "[";
        case key::BracketRight: return "]";
        case key::Backslash:    return "\\";
        case key::Minus:        return "-";
        case key::Equal:        return "=";
        case key::Comma:        return ",";
        case key::Period:       return ".";
        case key::Slash:        return "/";
        case key::Semicolon:    return ";";
        case key::Quote:        return "'";
        case key::Backquote:    return "`";
        default: break;
    }
    if ((kc >= 'A' && kc <= 'Z') || (kc >= '0' && kc <= '9')) {
        return std::string(1, static_cast<char>(std::tolower(static_cast<unsigned char>(kc))));
    }
    if (kc >= 0x70u && kc <= 0x87u) {
        return "f" + std::to_string((kc - 0x70u) + 1u);
    }
    return {};
}

} // namespace

KeyChord KeyChord::parse(std::string_view spec) {
    spec = trim_ascii(spec);
    KeyChord out{};
    if (spec.empty()) return out;

    if (spec == "-") {
        out.key_code = key::Minus;
        return out;
    }

    size_t start = 0;
    while (start < spec.size()) {
        std::string_view part;
        // Preserve a trailing '-' as the Minus key when preceded by a modifier separator (e.g. "ctrl--").
        if (spec[start] == '-' && start + 1 == spec.size()) {
            part = spec.substr(start, 1);
            start = spec.size();
        } else {
            size_t dash = spec.find('-', start);
            if (dash == std::string_view::npos) {
                part = spec.substr(start);
                start = spec.size();
            } else {
                part = spec.substr(start, dash - start);
                start = dash + 1;
            }
        }

        const std::string low = to_lower_ascii(trim_ascii(part));
        if (low.empty()) continue;

        if (low == "ctrl" || low == "control") {
            out.mods.ctrl = true;
        } else if (low == "secondary") {
#ifdef __APPLE__
            out.mods.super = true;
#else
            out.mods.ctrl = true;
#endif
        } else if (low == "super" || low == "meta" || low == "win" || low == "cmd" || low == "command") {
            out.mods.super = true;
        } else if (low == "shift") {
            out.mods.shift = true;
        } else if (low == "alt" || low == "option" || low == "opt") {
            out.mods.alt = true;
        } else {
            uint32_t parsed = parse_single_key_token(low);
            if (parsed != 0) out.key_code = parsed;
        }
    }
    return out;
}

std::vector<KeyChord> KeyChord::parse_sequence(std::string_view spec) {
    std::vector<KeyChord> seq;
    size_t i = 0;
    while (i < spec.size()) {
        while (i < spec.size() && std::isspace(static_cast<unsigned char>(spec[i]))) {
            ++i;
        }
        if (i >= spec.size()) break;
        size_t j = i;
        while (j < spec.size() && !std::isspace(static_cast<unsigned char>(spec[j]))) {
            ++j;
        }
        KeyChord chord = KeyChord::parse(spec.substr(i, j - i));
        if (!chord.valid()) {
            return {};
        }
        seq.push_back(chord);
        i = j;
    }
    return seq;
}

std::string KeyChord::format() const {
    if (!valid()) return {};
    std::string out;
    if (mods.ctrl)  out += "ctrl-";
    if (mods.alt)   out += "alt-";
    if (mods.shift) out += "shift-";
    if (mods.super) out += "super-";
    out += format_keycode(key_code);
    return out;
}

// ---- KeyContext ----

KeyContext::KeyContext(std::string_view spec) {
    size_t i = 0;
    while (i < spec.size()) {
        while (i < spec.size() && std::isspace(static_cast<unsigned char>(spec[i]))) {
            ++i;
        }
        if (i >= spec.size()) break;

        if (spec[i] == '!') {
            ++i;
            size_t start = i;
            while (i < spec.size() && !std::isspace(static_cast<unsigned char>(spec[i]))) {
                ++i;
            }
            if (i > start) {
                unset(std::string(spec.substr(start, i - start)));
            }
            continue;
        }

        size_t key_start = i;
        while (i < spec.size() && !std::isspace(static_cast<unsigned char>(spec[i])) && spec[i] != '=') {
            ++i;
        }
        std::string key_name(spec.substr(key_start, i - key_start));
        if (key_name.empty()) {
            ++i;
            continue;
        }

        if (i < spec.size() && spec[i] == '=') {
            ++i;
            std::string val;
            if (i < spec.size() && (spec[i] == '"' || spec[i] == '\'')) {
                const char quote = spec[i++];
                size_t val_start = i;
                while (i < spec.size() && spec[i] != quote) {
                    ++i;
                }
                val.assign(spec.substr(val_start, i - val_start));
                if (i < spec.size() && spec[i] == quote) ++i;
            } else {
                size_t val_start = i;
                while (i < spec.size() && !std::isspace(static_cast<unsigned char>(spec[i]))) {
                    ++i;
                }
                val.assign(spec.substr(val_start, i - val_start));
            }
            set(std::move(key_name), std::move(val));
        } else {
            tag(std::move(key_name));
        }
    }
}

KeyContext& KeyContext::tag(std::string name) & {
    return set(std::move(name), "true");
}

KeyContext& KeyContext::unset(std::string name) & {
    if (name.empty()) return *this;
    for (auto& e : entries_) {
        if (e.key == name) {
            e.value = std::nullopt;
            return *this;
        }
    }
    entries_.push_back({std::move(name), std::nullopt});
    return *this;
}

KeyContext& KeyContext::set(std::string key, std::string value) & {
    if (key.empty()) return *this;
    for (auto& e : entries_) {
        if (e.key == key) {
            e.value = std::move(value);
            return *this;
        }
    }
    entries_.push_back({std::move(key), std::move(value)});
    return *this;
}

bool KeyContext::has(std::string_view key) const noexcept {
    auto v = get(key);
    return v.has_value() && !is_falsy_value(*v);
}

std::optional<std::string_view> KeyContext::get(std::string_view key) const noexcept {
    for (const auto& e : entries_) {
        if (e.key == key) {
            if (!e.value.has_value()) return std::nullopt;
            return std::string_view(*e.value);
        }
    }
    return std::nullopt;
}

std::string KeyContext::format() const {
    std::string out;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (i > 0) out.push_back(' ');
        const auto& e = entries_[i];
        if (!e.value.has_value()) {
            out.push_back('!');
            out += e.key;
        } else if (*e.value == "true") {
            out += e.key;
        } else {
            out += e.key;
            out.push_back('=');
            out += *e.value;
        }
    }
    return out;
}

// ---- ContextPredicate Compiler & Evaluator ----

namespace {

enum class PredTokKind : uint8_t {
    End = 0,
    Ident,
    LParen,
    RParen,
    Not,
    And,
    Or,
    Eq,
    Neq,
    ChildGt,
    Invalid
};

struct PredToken {
    PredTokKind kind = PredTokKind::End;
    std::string text;
};

class PredLexer {
public:
    explicit PredLexer(std::string_view src) : src_(src) {}

    PredToken next() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        if (pos_ >= src_.size()) return {PredTokKind::End, {}};

        const char c = src_[pos_];
        if (c == '(') { ++pos_; return {PredTokKind::LParen, "("}; }
        if (c == ')') { ++pos_; return {PredTokKind::RParen, ")"}; }
        if (c == '>') { ++pos_; return {PredTokKind::ChildGt, ">"}; }
        if (c == '!') {
            if (pos_ + 1 < src_.size() && src_[pos_ + 1] == '=') {
                pos_ += 2;
                return {PredTokKind::Neq, "!="};
            }
            ++pos_;
            return {PredTokKind::Not, "!"};
        }
        if (c == '&') {
            if (pos_ + 1 < src_.size() && src_[pos_ + 1] == '&') {
                pos_ += 2;
                return {PredTokKind::And, "&&"};
            }
            ++pos_;
            return {PredTokKind::Invalid, "&"};
        }
        if (c == '|') {
            if (pos_ + 1 < src_.size() && src_[pos_ + 1] == '|') {
                pos_ += 2;
                return {PredTokKind::Or, "||"};
            }
            ++pos_;
            return {PredTokKind::Invalid, "|"};
        }
        if (c == '=') {
            if (pos_ + 1 < src_.size() && src_[pos_ + 1] == '=') {
                pos_ += 2;
                return {PredTokKind::Eq, "=="};
            }
            // Also accept single '=' as equality in predicates (`mode = brush`).
            ++pos_;
            return {PredTokKind::Eq, "="};
        }
        if (c == '"' || c == '\'') {
            const char quote = src_[pos_++];
            std::string val;
            while (pos_ < src_.size() && src_[pos_] != quote) {
                if (src_[pos_] == '\\' && pos_ + 1 < src_.size()) {
                    ++pos_;
                }
                val.push_back(src_[pos_++]);
            }
            if (pos_ >= src_.size() || src_[pos_] != quote) {
                return {PredTokKind::Invalid, {}};
            }
            ++pos_;
            return {PredTokKind::Ident, std::move(val)};
        }

        const size_t start = pos_;
        while (pos_ < src_.size()) {
            const char ch = src_[pos_];
            if (std::isspace(static_cast<unsigned char>(ch)) ||
                ch == '(' || ch == ')' || ch == '!' || ch == '&' ||
                ch == '|' || ch == '=' || ch == '>' || ch == '"' || ch == '\'') {
                break;
            }
            ++pos_;
        }
        if (pos_ == start) {
            ++pos_;
            return {PredTokKind::Invalid, {}};
        }
        return {PredTokKind::Ident, std::string(src_.substr(start, pos_ - start))};
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
};

} // namespace

ContextPredicate::ContextPredicate(std::string_view expr)
    : source_(trim_ascii(expr)) {
    if (source_.empty()) {
        valid_ = true;
        return;
    }

    PredLexer lex(source_);
    PredToken cur = lex.next();

    auto advance = [&]() { cur = lex.next(); };

    struct Parser {
        PredToken& cur;
        decltype(advance)& next_tok;
        std::vector<Op>& ops;
        bool ok = true;

        void parse_or() {
            parse_and();
            while (ok && cur.kind == PredTokKind::Or) {
                next_tok();
                parse_and();
                ops.push_back({OpKind::Or, {}, {}});
            }
        }

        void parse_and() {
            parse_unary();
            while (ok && cur.kind == PredTokKind::And) {
                next_tok();
                parse_unary();
                ops.push_back({OpKind::And, {}, {}});
            }
        }

        void parse_unary() {
            if (!ok) return;
            if (cur.kind == PredTokKind::Not) {
                next_tok();
                parse_unary();
                ops.push_back({OpKind::Not, {}, {}});
                return;
            }
            if (cur.kind == PredTokKind::LParen) {
                next_tok();
                parse_or();
                if (cur.kind != PredTokKind::RParen) {
                    ok = false;
                    return;
                }
                next_tok();
                return;
            }
            parse_atom();
        }

        void parse_atom() {
            if (cur.kind != PredTokKind::Ident) {
                ok = false;
                return;
            }
            std::string lhs = std::move(cur.text);
            next_tok();

            if (cur.kind == PredTokKind::Eq || cur.kind == PredTokKind::Neq) {
                const OpKind kind = (cur.kind == PredTokKind::Eq) ? OpKind::Equals : OpKind::NotEquals;
                next_tok();
                if (cur.kind != PredTokKind::Ident) {
                    ok = false;
                    return;
                }
                std::string rhs = std::move(cur.text);
                next_tok();
                ops.push_back({kind, std::move(lhs), std::move(rhs)});
                return;
            }

            if (cur.kind == PredTokKind::ChildGt) {
                int chain_count = 0;
                while (ok && cur.kind == PredTokKind::ChildGt) {
                    next_tok();
                    if (cur.kind != PredTokKind::Ident) {
                        ok = false;
                        return;
                    }
                    std::string rhs = std::move(cur.text);
                    next_tok();
                    ops.push_back({OpKind::AncestorDescendant, std::move(lhs), rhs});
                    if (chain_count > 0) {
                        ops.push_back({OpKind::And, {}, {}});
                    }
                    lhs = std::move(rhs);
                    ++chain_count;
                }
                return;
            }

            ops.push_back({OpKind::HasTag, std::move(lhs), {}});
        }
    };

    Parser p{cur, advance, ops_};
    p.parse_or();
    if (!p.ok || cur.kind != PredTokKind::End) {
        ops_.clear();
        valid_ = false;
    }
}

ContextPredicate::EvalResult ContextPredicate::evaluate(std::span<const KeyContext> outer_to_inner) const noexcept {
    if (!valid_) return {false, -1};
    if (ops_.empty()) return {true, -1};

    // Resolve the effective innermost value and frame depth for `key`.
    // Returns `{value_view, depth}` where `depth == -1` if unset or explicitly cleared (`!Tag`).
    auto resolve_effective = [&](std::string_view key) noexcept -> std::pair<std::optional<std::string_view>, int> {
        for (int d = static_cast<int>(outer_to_inner.size()) - 1; d >= 0; --d) {
            const auto& frame = outer_to_inner[static_cast<size_t>(d)];
            for (const auto& entry : frame.entries()) {
                if (entry.key == key) {
                    if (!entry.value.has_value()) {
                        return {std::nullopt, -1};
                    }
                    return {std::string_view(*entry.value), d};
                }
            }
        }
        return {std::nullopt, -1};
    };

    auto is_cleared_after = [&](std::string_view key, int depth) noexcept -> bool {
        for (size_t d = static_cast<size_t>(depth + 1); d < outer_to_inner.size(); ++d) {
            for (const auto& entry : outer_to_inner[d].entries()) {
                if (entry.key == key && (!entry.value.has_value() || is_falsy_value(*entry.value))) {
                    return true;
                }
            }
        }
        return false;
    };

    EvalResult stack[64]{};
    size_t sp = 0;

    for (const Op& op : ops_) {
        switch (op.kind) {
            case OpKind::HasTag: {
                if (sp >= 64) return {false, -1};
                auto [val, depth] = resolve_effective(op.lhs);
                const bool matched = val.has_value() && !is_falsy_value(*val);
                stack[sp++] = {matched, matched ? depth : -1};
                break;
            }
            case OpKind::Equals: {
                if (sp >= 64) return {false, -1};
                auto [val, depth] = resolve_effective(op.lhs);
                const bool matched = val.has_value() && (*val == op.rhs);
                stack[sp++] = {matched, matched ? depth : -1};
                break;
            }
            case OpKind::NotEquals: {
                if (sp >= 64) return {false, -1};
                auto [val, depth] = resolve_effective(op.lhs);
                (void)depth;
                const bool matched = !val.has_value() || (*val != op.rhs);
                stack[sp++] = {matched, -1};
                break;
            }
            case OpKind::AncestorDescendant: {
                if (sp >= 64) return {false, -1};
                int earliest_anc = -1;
                for (int d = 0; d < static_cast<int>(outer_to_inner.size()); ++d) {
                    if (outer_to_inner[static_cast<size_t>(d)].has(op.lhs) && !is_cleared_after(op.lhs, d)) {
                        earliest_anc = d;
                        break;
                    }
                }
                int deepest_desc = -1;
                if (earliest_anc >= 0) {
                    for (int d = static_cast<int>(outer_to_inner.size()) - 1; d > earliest_anc; --d) {
                        if (outer_to_inner[static_cast<size_t>(d)].has(op.rhs) && !is_cleared_after(op.rhs, d)) {
                            deepest_desc = d;
                            break;
                        }
                    }
                }
                stack[sp++] = {deepest_desc > earliest_anc && earliest_anc >= 0, deepest_desc};
                break;
            }
            case OpKind::Not: {
                if (sp < 1) return {false, -1};
                stack[sp - 1].matched = !stack[sp - 1].matched;
                stack[sp - 1].depth = -1;
                break;
            }
            case OpKind::And: {
                if (sp < 2) return {false, -1};
                EvalResult rhs = stack[--sp];
                EvalResult& lhs = stack[sp - 1];
                const bool both = lhs.matched && rhs.matched;
                lhs.matched = both;
                lhs.depth = both ? std::max(lhs.depth, rhs.depth) : -1;
                break;
            }
            case OpKind::Or: {
                if (sp < 2) return {false, -1};
                EvalResult rhs = stack[--sp];
                EvalResult& lhs = stack[sp - 1];
                if (lhs.matched && rhs.matched) {
                    lhs.depth = std::max(lhs.depth, rhs.depth);
                } else if (rhs.matched) {
                    lhs = rhs;
                } else if (!lhs.matched) {
                    lhs.depth = -1;
                }
                break;
            }
        }
    }

    return sp == 1 ? stack[0] : EvalResult{false, -1};
}

std::string KeyBinding::format_chords() const {
    std::string out;
    for (size_t i = 0; i < chords.size(); ++i) {
        if (i > 0) out.push_back(' ');
        out += chords[i].format();
    }
    return out;
}

// ---- ActionRegistry ----

void ActionRegistry::bind_key(KeyBinding binding) {
    if (binding.valid()) {
        bindings_.push_back(std::move(binding));
    }
}

void ActionRegistry::unbind_key(std::string_view keystrokes, std::string_view context_expr) {
    bind_key(KeyBinding::unbind(keystrokes, context_expr));
}

void ActionRegistry::clear_bindings() {
    bindings_.clear();
    pending_chords_.clear();
}

void ActionRegistry::on_action(std::string action_name, ActionHandler handler) {
    handlers_[std::move(action_name)] = std::move(handler);
}

bool ActionRegistry::has_action(std::string_view action_name) const {
    auto it = handlers_.find(std::string(action_name));
    return it != handlers_.end() && static_cast<bool>(it->second);
}

bool ActionRegistry::dispatch_action(std::string_view action_name, Window& window) const {
    auto it = handlers_.find(std::string(action_name));
    if (it == handlers_.end() || !it->second) return false;
    it->second(window);
    return true;
}

std::string ActionRegistry::format_pending_chords() const {
    std::string out;
    for (size_t i = 0; i < pending_chords_.size(); ++i) {
        if (i > 0) out.push_back(' ');
        out += pending_chords_[i].format();
    }
    return out;
}

KeyMatchResult ActionRegistry::match_key_chain(const KeyEvent& ev, Window& window,
                                               std::span<const KeyContext> outer_to_inner_contexts) {
    if (!ev.pressed || ev.key_code == 0 || key::is_modifier_only(ev.key_code)) {
        return {KeyMatchStatus::None, {}};
    }

    const auto now = std::chrono::steady_clock::now();
    if (!pending_chords_.empty() && chord_timeout_ms_ > 0) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_chord_time_).count();
        if (elapsed > static_cast<long long>(chord_timeout_ms_)) {
            pending_chords_.clear();
        }
    }

    const KeyChord pressed{ev.key_code, ev.mods};
    const bool had_pending = !pending_chords_.empty();

    std::vector<KeyChord> trial = pending_chords_;
    trial.push_back(pressed);

    struct ActiveEntry {
        size_t index = 0;
        int depth = -1;
        const KeyBinding* binding = nullptr;
    };

    std::vector<ActiveEntry> active;
    active.reserve(bindings_.size());
    for (size_t i = 0; i < bindings_.size(); ++i) {
        const auto& b = bindings_[i];
        auto res = b.predicate.evaluate(outer_to_inner_contexts);
        if (res.matched) {
            active.push_back({i, res.depth, &b});
        }
    }

    auto outranks = [](const ActiveEntry& hi, const ActiveEntry& lo) noexcept {
        if (hi.depth != lo.depth) return hi.depth > lo.depth;
        return hi.index > lo.index;
    };

    auto starts_with = [](const std::vector<KeyChord>& full, const std::vector<KeyChord>& prefix) noexcept {
        if (full.size() < prefix.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i) {
            if (full[i] != prefix[i]) return false;
        }
        return true;
    };

    // An `unbind` rule shadows all lower-priority bindings with the exact same chord sequence.
    auto is_shadowed_by_unbind = [&](const ActiveEntry& cand) noexcept {
        if (cand.binding->is_unbind) return false;
        for (const auto& u : active) {
            if (!u.binding->is_unbind) continue;
            if (u.binding->chords == cand.binding->chords && outranks(u, cand)) {
                return true;
            }
        }
        return false;
    };

    const ActiveEntry* best_exact = nullptr;
    const ActiveEntry* best_prefix = nullptr;
    const ActiveEntry* best_unbind = nullptr;

    for (const auto& entry : active) {
        const auto& b = *entry.binding;
        if (!starts_with(b.chords, trial)) continue;

        if (b.is_unbind) {
            if (b.chords.size() == trial.size()) {
                if (!best_unbind || outranks(entry, *best_unbind)) {
                    best_unbind = &entry;
                }
            }
            continue;
        }

        if (is_shadowed_by_unbind(entry)) continue;

        if (b.chords.size() == trial.size()) {
            if (has_action(b.action)) {
                if (!best_exact || outranks(entry, *best_exact)) {
                    best_exact = &entry;
                }
            }
        } else {
            if (has_action(b.action)) {
                if (!best_prefix || outranks(entry, *best_prefix)) {
                    best_prefix = &entry;
                }
            }
        }
    }

    if (best_prefix && (!best_exact || outranks(*best_prefix, *best_exact))) {
        pending_chords_ = std::move(trial);
        last_chord_time_ = now;
        return {KeyMatchStatus::Pending, {}};
    }

    if (best_exact) {
        pending_chords_.clear();
        const std::string act = best_exact->binding->action;
        if (dispatch_action(act, window)) {
            return {KeyMatchStatus::Dispatched, act};
        }
    }

    pending_chords_.clear();

    if (had_pending && ev.key_code == key::Escape &&
        !ev.mods.ctrl && !ev.mods.alt && !ev.mods.shift && !ev.mods.super) {
        return {KeyMatchStatus::Cancelled, {}};
    }

    if (!had_pending && best_unbind) {
        return {KeyMatchStatus::Unbound, {}};
    }

    return {KeyMatchStatus::None, {}};
}

KeyMatchResult ActionRegistry::match_key(const KeyEvent& ev, Window& window, std::string_view active_context) {
    if (active_context.empty()) {
        return match_key_chain(ev, window, {});
    }
    const KeyContext ctx(active_context);
    return match_key_chain(ev, window, std::span<const KeyContext>(&ctx, 1));
}

bool ActionRegistry::handle_key_chain(const KeyEvent& ev, Window& window,
                                      std::span<const KeyContext> outer_to_inner_contexts) {
    return match_key_chain(ev, window, outer_to_inner_contexts).consumed();
}

bool ActionRegistry::handle_key(const KeyEvent& ev, Window& window, std::string_view active_context) {
    return match_key(ev, window, active_context).consumed();
}

} // namespace prismaui
