#pragma once

#include <any>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

class Window;
class HitboxRegistry;
class Scene;
class GlyphCache;

// Outcome of an outbound OS drag-and-drop session (`Window::start_file_drag` / `Div::draggable_files`).
enum class ExternalDragResult : uint8_t {
    Unsupported = 0, // Current platform or headless environment does not run an OS drag loop
    Cancelled = 1,   // Drag session was aborted or released outside any accepting drop target
    Copied = 2,      // Target application accepted a Copy drop (`DROPEFFECT_COPY` / `NSDragOperationCopy`)
    Moved = 3        // Target application accepted a Move drop (`DROPEFFECT_MOVE` / `NSDragOperationMove`)
};

// Outbound filesystem payload dragged from the application to the OS shell (Explorer, Finder, desktop, DAWs).
struct FileDragOptions {
    std::vector<std::string> paths; // UTF-8 filesystem paths
    std::string label;              // Optional display caption
    bool allow_move = false;        // Allow Move in addition to Copy when requested by target

    bool valid() const noexcept { return !paths.empty(); }
};

using ExternalDragCompleteHandler = std::function<void(ExternalDragResult, Window&)>;

// Typed payload carried during an internal or outbound OS Drag & Drop session.
struct DragPayload {
    std::string type_tag;
    std::any data;
    std::string label;
    Color accent = rgb(0x3B82F6);
    Size ghost_size{132.0f, 28.0f};

    // When non-empty, crossing the 4 DIP hysteresis threshold hands off directly to the native OS
    // file drag loop (`CF_HDROP` / `NSDraggingSession` / `XdndSelection` `text/uri-list`).
    std::vector<std::string> external_files;
    bool allow_external_move = false;
    ExternalDragCompleteHandler on_external_complete;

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

    static DragPayload make_files(std::vector<std::string> file_paths,
                                  std::string ghost_label = {},
                                  bool allow_move = false,
                                  ExternalDragCompleteHandler on_complete = {}) {
        DragPayload p;
        p.type_tag = "os::files";
        p.label = std::move(ghost_label);
        p.external_files = std::move(file_paths);
        p.allow_external_move = allow_move;
        p.on_external_complete = std::move(on_complete);
        return p;
    }

    static DragPayload make_files(FileDragOptions opts, ExternalDragCompleteHandler on_complete = {}) {
        return make_files(std::move(opts.paths), std::move(opts.label), opts.allow_move, std::move(on_complete));
    }

    bool is_external_files() const noexcept { return !external_files.empty(); }
    bool valid() const noexcept { return !external_files.empty() || !type_tag.empty() || data.has_value(); }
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

// Per-window Drag & Drop state machine (zero globals, 4 DIP hysteresis threshold).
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
    ExternalDragResult last_external_result() const noexcept { return last_external_result_; }

    // Records a potential drag source on left mouse press (waits for hysteresis before starting).
    void handle_mouse_down(Vec2 pos, Modifiers mods, const HitboxRegistry& hitboxes);

    // Advances drag hysteresis or updates hovered drop target; returns true if drag is active or just handed off to OS.
    bool handle_mouse_move(Vec2 pos, bool left_down, Modifiers mods,
                           const HitboxRegistry& hitboxes, Window& window);

    // Dispatches `on_drop` to an accepted target if dragging; returns true if a drag session ended on this release.
    bool handle_mouse_up(Vec2 pos, Modifiers mods, const HitboxRegistry& hitboxes, Window& window);

    // Renders a floating ghost visual in the top overlay pass while an internal drag is active.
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
    ExternalDragResult last_external_result_ = ExternalDragResult::Unsupported;
};

} // namespace prismaui
