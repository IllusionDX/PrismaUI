#include "prismaui/input/dnd.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include "prismaui/gfx/scene.h"
#include "prismaui/input/events.h"
#include "prismaui/text/glyph_cache.h"
#include "prismaui/ui/app.h"

namespace prismaui {

void DragController::reset() noexcept {
    pending_ = false;
    active_ = false;
    source_id_ = 0;
    drop_target_id_ = 0;
    press_pos_ = {};
    current_pos_ = {};
    payload_ = {};
}

void DragController::cancel() noexcept {
    reset();
}

void DragController::handle_mouse_down(Vec2 pos, Modifiers /*mods*/, const HitboxRegistry& hitboxes) {
    reset();
    std::vector<const Hitbox*> stack;
    hitboxes.hits_at(pos, stack);
    for (const Hitbox* hb : stack) {
        if (hb->callbacks().on_drag && hb->id != 0) {
            pending_ = true;
            source_id_ = hb->id;
            press_pos_ = pos;
            current_pos_ = pos;
            break;
        }
    }
}

void DragController::update_drop_target(Vec2 pos, Modifiers mods,
                                        const HitboxRegistry& hitboxes, Window& window) {
    drop_target_id_ = 0;
    if (!active_) return;

    std::vector<const Hitbox*> stack;
    hitboxes.hits_at(pos, stack);
    std::vector<uint64_t> ids;
    ids.reserve(stack.size());
    for (const Hitbox* hb : stack) {
        if (hb->id != 0) ids.push_back(hb->id);
    }

    // Hold a local copy of payload across callbacks in case `on_drag_over` cancels or re-renders.
    DragPayload payload_copy = payload_;
    for (uint64_t id : ids) {
        if (!active_) return;
        const Hitbox* hb = hitboxes.find_by_id(id);
        if (!hb) continue;
        auto cbs = hb->shared_callbacks();
        if (!cbs || (!cbs->on_drag_over && !cbs->on_drop)) continue;
        const Vec2 local{pos.x - hb->bounds.x, pos.y - hb->bounds.y};
        bool accepted = false;
        if (cbs->on_drag_over) {
            DragOverEvent doe{pos, local, payload_copy, mods, false};
            cbs->on_drag_over(doe, window);
            accepted = doe.accepted;
        } else if (cbs->on_drop) {
            accepted = true;
        }
        if (accepted && active_) {
            drop_target_id_ = id;
            break;
        }
    }
}

bool DragController::handle_mouse_move(Vec2 pos, bool left_down, Modifiers mods,
                                       const HitboxRegistry& hitboxes, Window& window) {
    current_pos_ = pos;
    if (!left_down) {
        if (active_ || pending_) {
            // Pointer button was released outside the window or during an external grab: cancel cleanly.
            reset();
            window.release_mouse();
            window.request_redraw();
        }
        return false;
    }

    if (pending_ && !active_) {
        const float dx = pos.x - press_pos_.x;
        const float dy = pos.y - press_pos_.y;
        if ((dx * dx + dy * dy) >= (kHysteresisDip * kHysteresisDip)) {
            pending_ = false;
            if (const Hitbox* src = hitboxes.find_by_id(source_id_)) {
                auto cbs = src->shared_callbacks();
                if (cbs && cbs->on_drag) {
                    DragStartEvent dse{press_pos_, pos, mods};
                    std::optional<DragPayload> maybe_payload = cbs->on_drag(dse, window);
                    if (maybe_payload.has_value() && maybe_payload->valid()) {
                        if (maybe_payload->is_external_files()) {
                            FileDragOptions ext_opts{};
                            ext_opts.paths = std::move(maybe_payload->external_files);
                            ext_opts.label = std::move(maybe_payload->label);
                            ext_opts.allow_move = maybe_payload->allow_external_move;
                            auto complete_cb = std::move(maybe_payload->on_external_complete);
                            reset();
                            window.release_mouse();
                            last_external_result_ = window.start_external_file_drag(ext_opts);
                            if (complete_cb) {
                                complete_cb(last_external_result_, window);
                            }
                            return true;
                        }
                        payload_ = std::move(*maybe_payload);
                        active_ = true;
                        if (source_id_ != 0) {
                            window.capture_mouse(source_id_);
                        }
                    }
                }
            }
            if (!active_) {
                reset();
                return false;
            }
        }
    }

    if (active_) {
        update_drop_target(pos, mods, hitboxes, window);
        return active_;
    }
    return false;
}

bool DragController::handle_mouse_up(Vec2 pos, Modifiers mods,
                                     const HitboxRegistry& hitboxes, Window& window) {
    current_pos_ = pos;
    if (!active_) {
        reset();
        return false;
    }

    update_drop_target(pos, mods, hitboxes, window);
    std::shared_ptr<const HitboxCallbacks> drop_cbs;
    Vec2 local{};
    if (drop_target_id_ != 0) {
        if (const Hitbox* target = hitboxes.find_by_id(drop_target_id_)) {
            auto cbs = target->shared_callbacks();
            if (cbs && cbs->on_drop) {
                drop_cbs = std::move(cbs);
                local = {pos.x - target->bounds.x, pos.y - target->bounds.y};
            }
        }
    }

    DragPayload moved_payload = std::move(payload_);
    reset();
    if (drop_cbs && drop_cbs->on_drop) {
        DropEvent de{pos, local, moved_payload, mods, false};
        drop_cbs->on_drop(de, window);
    }
    return true;
}

void DragController::paint_ghost(Scene& scene, GlyphCache* glyphs, float dpi_scale) const {
    if (!active_) return;

    const float gw = std::max(48.0f, payload_.ghost_size.width);
    const float gh = std::max(22.0f, payload_.ghost_size.height);
    const Rect ghost_bounds{current_pos_.x + 10.0f, current_pos_.y + 10.0f, gw, gh};

    ShadowPrimitive sp{};
    sp.bounds = ghost_bounds;
    sp.corner_radii = Corners::all(6.0f);
    sp.shadow = {{0.0f, 6.0f}, 14.0f, -1.0f, {0.0f, 0.0f, 0.0f, 0.45f}};
    scene.paint_shadow(sp);

    QuadPrimitive card{};
    card.bounds = ghost_bounds;
    card.background = rgb(0x1E222A).with_alpha(0.92f);
    card.background_end = card.background;
    card.border_color = payload_.accent.with_alpha(0.90f);
    card.border_width = 1.0f;
    card.corner_radii = Corners::all(6.0f);
    scene.paint_quad(card);

    QuadPrimitive pill{};
    pill.bounds = {ghost_bounds.x + 6.0f, ghost_bounds.y + 6.0f, 4.0f, std::max(8.0f, gh - 12.0f)};
    pill.background = payload_.accent.with_alpha(0.95f);
    pill.background_end = pill.background;
    pill.corner_radii = Corners::all(2.0f);
    scene.paint_quad(pill);

    const std::string& caption = !payload_.label.empty() ? payload_.label : payload_.type_tag;
    if (glyphs && !caption.empty()) {
        const float safe_dpi = std::max(0.5f, dpi_scale);
        FontKey fk{"", 12.0f, false};
        const TextLayout* tl = glyphs->layout_text_elided_ptr(caption, fk, safe_dpi, std::max(16.0f, gw - 22.0f));
        if (!tl) return;
        const float ox = std::round((ghost_bounds.x + 16.0f) * safe_dpi) / safe_dpi;
        const float oy = std::round((ghost_bounds.y + (gh - tl->size.height) * 0.5f) * safe_dpi) / safe_dpi;
        for (const auto& g : tl->glyphs) {
            TextureHandle tex = glyphs->atlas_texture(g.page_index);
            if (!tex.valid()) continue;
            Rect r{ox + g.bounds.x, oy + g.bounds.y, g.bounds.w, g.bounds.h};
            scene.paint_texture(r, tex, g.uv_rect, true, rgb(0xF0F2F5));
        }
    }
}

} // namespace prismaui
