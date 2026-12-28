#include "prismaui/input/actions.h"

#include <cctype>
#include <cstdlib>

namespace prismaui {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string s;
    s.reserve(sv.size());
    for (char c : sv) s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return s;
}

} // namespace

KeyChord KeyChord::parse(std::string_view spec) {
    KeyChord out{};
    size_t start = 0;
    while (start <= spec.size()) {
        size_t dash = spec.find('-', start);
        std::string_view part = (dash == std::string_view::npos)
                                    ? spec.substr(start)
                                    : spec.substr(start, dash - start);
        std::string low = to_lower_ascii(part);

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
        } else if (low == "alt" || low == "option") {
            out.mods.alt = true;
        } else if (low == "escape" || low == "esc") {
            out.key_code = key::Escape;
        } else if (low == "enter" || low == "return") {
            out.key_code = key::Enter;
        } else if (low == "tab") {
            out.key_code = key::Tab;
        } else if (low == "space") {
            out.key_code = key::Space;
        } else if (low == "backspace") {
            out.key_code = key::Backspace;
        } else if (low == "delete" || low == "del") {
            out.key_code = key::Delete;
        } else if (low == "home") {
            out.key_code = key::Home;
        } else if (low == "end") {
            out.key_code = key::End;
        } else if (low == "left") {
            out.key_code = key::Left;
        } else if (low == "up") {
            out.key_code = key::Up;
        } else if (low == "right") {
            out.key_code = key::Right;
        } else if (low == "down") {
            out.key_code = key::Down;
        } else if (low.size() == 1) {
            out.key_code = static_cast<uint32_t>(std::toupper(static_cast<unsigned char>(low[0])));
        } else if (low.size() >= 2 && low[0] == 'f') {
            int fnum = std::atoi(low.c_str() + 1);
            if (fnum >= 1 && fnum <= 12) {
                out.key_code = 0x70u + static_cast<uint32_t>(fnum - 1);
            }
        }

        if (dash == std::string_view::npos) break;
        start = dash + 1;
    }
    return out;
}

void ActionRegistry::bind_key(KeyBinding binding) {
    bindings_.push_back(std::move(binding));
}

void ActionRegistry::on_action(std::string action_name, ActionHandler handler) {
    handlers_[std::move(action_name)] = std::move(handler);
}

bool ActionRegistry::dispatch_action(std::string_view action_name, Window& window) const {
    auto it = handlers_.find(std::string(action_name));
    if (it == handlers_.end() || !it->second) return false;
    it->second(window);
    return true;
}

bool ActionRegistry::handle_key_chain(const KeyEvent& ev, Window& window,
                                      const std::vector<std::string>& outer_to_inner_contexts) const {
    if (!ev.pressed) return false;
    KeyChord pressed{ev.key_code, ev.mods};

    // Walk from innermost context outward to outermost ancestor context
    for (int ci = static_cast<int>(outer_to_inner_contexts.size()) - 1; ci >= 0; --ci) {
        const std::string& ctx = outer_to_inner_contexts[static_cast<size_t>(ci)];
        if (ctx.empty()) continue;
        for (int i = static_cast<int>(bindings_.size()) - 1; i >= 0; --i) {
            const auto& b = bindings_[static_cast<size_t>(i)];
            if (b.context == ctx && b.chord == pressed) {
                if (dispatch_action(b.action, window)) return true;
            }
        }
    }

    // Fallback to global bindings (empty context)
    for (int i = static_cast<int>(bindings_.size()) - 1; i >= 0; --i) {
        const auto& b = bindings_[static_cast<size_t>(i)];
        if (b.context.empty() && b.chord == pressed) {
            if (dispatch_action(b.action, window)) return true;
        }
    }
    return false;
}

bool ActionRegistry::handle_key(const KeyEvent& ev, Window& window, std::string_view active_context) const {
    if (active_context.empty()) {
        return handle_key_chain(ev, window, {});
    }
    return handle_key_chain(ev, window, {std::string(active_context)});
}

} // namespace prismaui
