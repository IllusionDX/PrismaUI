#ifdef __EMSCRIPTEN__

#include "wasm_window.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include "prismaui/input/actions.h"

namespace prismaui {

namespace {

Modifiers wasm_mods(EM_BOOL shift, EM_BOOL ctrl, EM_BOOL alt, EM_BOOL meta) {
    Modifiers m{};
    m.shift = shift != 0;
    m.ctrl  = ctrl != 0;
    m.alt   = alt != 0;
    m.super = meta != 0;
    return m;
}

uint32_t dom_key_to_keycode(const char* key_str, unsigned long keyCode) {
    if (!key_str) return static_cast<uint32_t>(keyCode);
    if (std::strcmp(key_str, "Escape") == 0)    return key::Escape;
    if (std::strcmp(key_str, "Enter") == 0)     return key::Enter;
    if (std::strcmp(key_str, "Tab") == 0)       return key::Tab;
    if (std::strcmp(key_str, " ") == 0)         return key::Space;
    if (std::strcmp(key_str, "Backspace") == 0) return key::Backspace;
    if (std::strcmp(key_str, "Delete") == 0)    return key::Delete;
    if (std::strcmp(key_str, "Home") == 0)      return key::Home;
    if (std::strcmp(key_str, "End") == 0)       return key::End;
    if (std::strcmp(key_str, "ArrowLeft") == 0) return key::Left;
    if (std::strcmp(key_str, "ArrowUp") == 0)   return key::Up;
    if (std::strcmp(key_str, "ArrowRight") == 0)return key::Right;
    if (std::strcmp(key_str, "ArrowDown") == 0) return key::Down;
    if (std::strcmp(key_str, "Shift") == 0)     return key::Shift;
    if (std::strcmp(key_str, "Control") == 0)   return key::Control;
    if (std::strcmp(key_str, "Alt") == 0)       return key::Alt;
    if (std::strcmp(key_str, "Meta") == 0 || std::strcmp(key_str, "OS") == 0) return key::Super;
    if (key_str[0] != '\0' && key_str[1] == '\0') {
        unsigned char c = static_cast<unsigned char>(key_str[0]);
        if (c >= 'a' && c <= 'z') return static_cast<uint32_t>('A' + (c - 'a'));
        return static_cast<uint32_t>(c);
    }
    return static_cast<uint32_t>(keyCode);
}

const char* cursor_to_css(CursorKind kind) {
    switch (kind) {
        case CursorKind::Hand:      return "pointer";
        case CursorKind::IBeam:     return "text";
        case CursorKind::ResizeEW:  return "ew-resize";
        case CursorKind::ResizeNS:  return "ns-resize";
        case CursorKind::Crosshair: return "crosshair";
        case CursorKind::Hidden:    return "none";
        case CursorKind::ZoomIn:    return "zoom-in";
        case CursorKind::ZoomOut:   return "zoom-out";
        default:                    return "default";
    }
}

EM_BOOL s_mouse_cb(int type, const EmscriptenMouseEvent* e, void* ud) {
    return static_cast<WasmWindow*>(ud)->on_mouse_cb(type, e);
}
EM_BOOL s_wheel_cb(int, const EmscriptenWheelEvent* e, void* ud) {
    return static_cast<WasmWindow*>(ud)->on_wheel_cb(e);
}
EM_BOOL s_touch_cb(int type, const EmscriptenTouchEvent* e, void* ud) {
    return static_cast<WasmWindow*>(ud)->on_touch_cb(type, e);
}
EM_BOOL s_key_cb(int type, const EmscriptenKeyboardEvent* e, void* ud) {
    return static_cast<WasmWindow*>(ud)->on_key_cb(type, e);
}
EM_BOOL s_resize_cb(int, const EmscriptenUiEvent* e, void* ud) {
    return static_cast<WasmWindow*>(ud)->on_resize_cb(e);
}
void s_raf_cb(void* ud) {
    static_cast<WasmWindow*>(ud)->on_raf_tick();
}

} // namespace

WasmWindow::~WasmWindow() {
    close();
}

bool WasmWindow::init_canvas(const std::string& selector, const std::string& title,
                             int dip_w, int dip_h, bool embedded, PlatformWindowCallbacks cbs) {
    canvas_selector_ = selector.empty() ? "#canvas" : selector;
    cbs_ = std::move(cbs);
    is_child_ = embedded;
    dip_w_ = std::max(1, dip_w);
    dip_h_ = std::max(1, dip_h);

    if (!title.empty() && !embedded) {
        emscripten_set_window_title(title.c_str());
    }

    sync_canvas_size();

    const char* sel = canvas_selector_.c_str();
    emscripten_set_mousedown_callback(sel, this, EM_TRUE, s_mouse_cb);
    emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, EM_TRUE, s_mouse_cb);
    emscripten_set_mousemove_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, EM_TRUE, s_mouse_cb);
    emscripten_set_wheel_callback(sel, this, EM_TRUE, s_wheel_cb);
    emscripten_set_touchstart_callback(sel, this, EM_TRUE, s_touch_cb);
    emscripten_set_touchmove_callback(sel, this, EM_TRUE, s_touch_cb);
    emscripten_set_touchend_callback(sel, this, EM_TRUE, s_touch_cb);
    emscripten_set_touchcancel_callback(sel, this, EM_TRUE, s_touch_cb);
    EM_ASM({
        var el = document.querySelector(UTF8ToString($0));
        if (!el || el.__prismauiPenBound) return;
        el.__prismauiPenBound = true;
        var selfPtr = $1;
        var forward = function(act, ev) {
            if (ev.pointerType !== 'pen') return;
            ev.preventDefault();
            var rect = el.getBoundingClientRect();
            var isEraser = (ev.button === 5 || (ev.buttons & 32) !== 0) ? 1 : 0;
            var mask = 0;
            if (act !== 2 && act !== 3 && ((ev.buttons & 1) !== 0 || isEraser)) mask |= 1;
            if ((ev.buttons & 2) !== 0) mask |= 2;
            if ((ev.buttons & 4) !== 0) mask |= 4;
            if ((ev.buttons & 2) !== 0 && ev.pressure === 0) mask |= 8;
            _prismaui_wasm_pen_event(
                selfPtr, act, ev.pointerId || 1, isEraser, mask,
                ev.clientX - rect.left, ev.clientY - rect.top,
                ev.pressure || 0.0, ev.tangentialPressure || 0.0,
                ev.tiltX || 0.0, ev.tiltY || 0.0, ev.twist || 0.0,
                ev.timeStamp || 0.0,
                ev.shiftKey ? 1 : 0, ev.ctrlKey ? 1 : 0, ev.altKey ? 1 : 0, ev.metaKey ? 1 : 0);
        };
        el.addEventListener('pointerdown',   function(e) { forward(0, e); }, {passive: false});
        el.addEventListener('pointermove',   function(e) { forward(1, e); }, {passive: false});
        el.addEventListener('pointerup',     function(e) { forward(2, e); }, {passive: false});
        el.addEventListener('pointercancel', function(e) { forward(3, e); }, {passive: false});
    }, sel, this);
    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, EM_TRUE, s_key_cb);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, EM_TRUE, s_key_cb);
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, EM_TRUE, s_resize_cb);

    open_ = true;
    return true;
}

void WasmWindow::sync_canvas_size() {
    dpi_scale_ = std::max(1.0f, static_cast<float>(emscripten_get_device_pixel_ratio()));
    double css_w = 0.0, css_h = 0.0;
    if (emscripten_get_element_css_size(canvas_selector_.c_str(), &css_w, &css_h) == EMSCRIPTEN_RESULT_SUCCESS &&
        css_w >= 1.0 && css_h >= 1.0) {
        dip_w_ = static_cast<int>(std::lround(css_w));
        dip_h_ = static_cast<int>(std::lround(css_h));
    }
    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w_ * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h_ * dpi_scale_)));
    emscripten_set_canvas_element_size(canvas_selector_.c_str(), phys_w_, phys_h_);
}

bool WasmWindow::create_toplevel(const std::string& title, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) {
    return init_canvas("#canvas", title, dip_w, dip_h, false, std::move(cbs));
}

bool WasmWindow::create_embedded(void* native_parent, int dip_w, int dip_h,
                                 PlatformWindowCallbacks cbs) {
    std::string sel = native_parent ? std::string(static_cast<const char*>(native_parent)) : "#canvas";
    return init_canvas(sel, {}, dip_w, dip_h, true, std::move(cbs));
}

void WasmWindow::set_bounds(int dip_w, int dip_h) {
    dip_w_ = std::max(1, dip_w);
    dip_h_ = std::max(1, dip_h);
    emscripten_set_element_css_size(canvas_selector_.c_str(), dip_w_, dip_h_);
    sync_canvas_size();
    if (cbs_.on_resize) cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
}

void WasmWindow::show() {}

void WasmWindow::close() {
    if (!open_) return;
    open_ = false;
    if (loop_registered_) {
        emscripten_cancel_main_loop();
        loop_registered_ = false;
    }
    const char* sel = canvas_selector_.c_str();
    emscripten_set_mousedown_callback(sel, nullptr, EM_FALSE, nullptr);
    emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, nullptr);
    emscripten_set_mousemove_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, nullptr);
    emscripten_set_wheel_callback(sel, nullptr, EM_FALSE, nullptr);
    emscripten_set_touchstart_callback(sel, nullptr, EM_FALSE, nullptr);
    emscripten_set_touchmove_callback(sel, nullptr, EM_FALSE, nullptr);
    emscripten_set_touchend_callback(sel, nullptr, EM_FALSE, nullptr);
    emscripten_set_touchcancel_callback(sel, nullptr, EM_FALSE, nullptr);
    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, nullptr);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, nullptr);
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, nullptr);
}

void WasmWindow::set_cursor(CursorKind kind) {
    if (cursor_ == kind) return;
    cursor_ = kind;
    const char* css = cursor_to_css(kind);
    EM_ASM({
        var el = document.querySelector(UTF8ToString($0));
        if (el) el.style.cursor = UTF8ToString($1);
    }, canvas_selector_.c_str(), css);
}

void WasmWindow::set_capture(bool) {}

void WasmWindow::invalidate() {}
void WasmWindow::set_animation_timer(bool) {}

WindowAppearance WasmWindow::appearance() const {
    int is_light = EM_ASM_INT({
        return (window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches) ? 1 : 0;
    });
    return is_light ? WindowAppearance::Light : WindowAppearance::Dark;
}

std::string WasmWindow::clipboard_text() const {
    return local_clipboard_;
}

void WasmWindow::set_clipboard_text(std::string_view text) const {
    local_clipboard_ = std::string(text);
    EM_ASM({
        if (navigator.clipboard && navigator.clipboard.writeText) {
            navigator.clipboard.writeText(UTF8ToString($0)).catch(function(){});
        }
    }, local_clipboard_.c_str());
}

std::optional<std::string> WasmWindow::open_file_dialog(const FileDialogOptions&) const {
    return std::nullopt;
}

std::optional<std::string> WasmWindow::save_file_dialog(const FileDialogOptions&) const {
    return std::nullopt;
}

void WasmWindow::wake_event_loop() const {}
void WasmWindow::pump_events() {}
void WasmWindow::wait_events() {}

bool WasmWindow::run_custom_loop(std::function<void()> tick) {
    tick_fn_ = std::move(tick);
    loop_registered_ = true;
    emscripten_set_main_loop_arg(s_raf_cb, this, 0, EM_TRUE);
    return true;
}

void WasmWindow::on_raf_tick() {
    if (tick_fn_) tick_fn_();
}

void WasmWindow::present_canvas2d_bgra8(const uint32_t* pixels, int w, int h,
                                        int dx, int dy, int dw, int dh) {
    if (!pixels || w <= 0 || h <= 0 || dw <= 0 || dh <= 0) return;
    EM_ASM({
        var el = document.querySelector(UTF8ToString($0));
        if (!el) return;
        var ctx = el.getContext('2d');
        if (!ctx) return;
        var ptr = $1, w = $2, h = $3, dx = $4, dy = $5, dw = $6, dh = $7;
        var img = ctx.createImageData(dw, dh);
        var dst = img.data;
        var src = HEAPU8;
        for (var y = 0; y < dh; ++y) {
            var srow = ptr + ((dy + y) * w + dx) * 4;
            var drow = (y * dw) * 4;
            for (var x = 0; x < dw; ++x) {
                var si = srow + x * 4;
                var di = drow + x * 4;
                dst[di]     = src[si + 2];
                dst[di + 1] = src[si + 1];
                dst[di + 2] = src[si];
                dst[di + 3] = 255;
            }
        }
        ctx.putImageData(img, dx, dy);
    }, canvas_selector_.c_str(), pixels, w, h, dx, dy, dw, dh);
}

EM_BOOL WasmWindow::on_mouse_cb(int type, const EmscriptenMouseEvent* e) {
    if (!e || pen_active_) return EM_FALSE;
    Vec2 pos{static_cast<float>(e->targetX), static_cast<float>(e->targetY)};
    Modifiers mods = wasm_mods(e->shiftKey, e->ctrlKey, e->altKey, e->metaKey);

    if (type == EMSCRIPTEN_EVENT_MOUSEDOWN) {
        last_mouse_ = pos;
        has_last_mouse_ = true;
        if (cbs_.on_mouse_down) {
            MouseDownEvent ev{};
            ev.position = pos;
            ev.button = (e->button == 0) ? MouseButton::Left
                      : (e->button == 2) ? MouseButton::Right : MouseButton::Middle;
            ev.mods = mods;
            cbs_.on_mouse_down(ev);
        }
        return EM_TRUE;
    }
    if (type == EMSCRIPTEN_EVENT_MOUSEMOVE) {
        Vec2 delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
        last_mouse_ = pos;
        has_last_mouse_ = true;
        if (cbs_.on_mouse_move) {
            MouseMoveEvent ev{};
            ev.position = pos;
            ev.delta = delta;
            ev.left_down   = (e->buttons & 1) != 0;
            ev.right_down  = (e->buttons & 2) != 0;
            ev.middle_down = (e->buttons & 4) != 0;
            ev.mods = mods;
            cbs_.on_mouse_move(ev);
        }
        return EM_FALSE;
    }
    if (type == EMSCRIPTEN_EVENT_MOUSEUP) {
        if (cbs_.on_mouse_up) {
            MouseUpEvent ev{};
            ev.position = pos;
            ev.button = (e->button == 0) ? MouseButton::Left
                      : (e->button == 2) ? MouseButton::Right : MouseButton::Middle;
            ev.mods = mods;
            cbs_.on_mouse_up(ev);
        }
        return EM_TRUE;
    }
    return EM_FALSE;
}

EM_BOOL WasmWindow::on_wheel_cb(const EmscriptenWheelEvent* e) {
    if (!e || !cbs_.on_mouse_wheel) return EM_FALSE;
    MouseWheelEvent ev{};
    ev.position = {static_cast<float>(e->mouse.targetX), static_cast<float>(e->mouse.targetY)};
    ev.delta_x = static_cast<float>(-e->deltaX) / 100.0f;
    ev.delta_y = static_cast<float>(-e->deltaY) / 100.0f;
    ev.mods = wasm_mods(e->mouse.shiftKey, e->mouse.ctrlKey, e->mouse.altKey, e->mouse.metaKey);
    cbs_.on_mouse_wheel(ev);
    return EM_TRUE;
}

extern "C" EMSCRIPTEN_KEEPALIVE void prismaui_wasm_pen_event(
    void* user_data, int action, uint32_t pointer_id, int is_eraser, uint32_t buttons_mask,
    float x, float y, float pressure, float tangential,
    float tilt_x, float tilt_y, float twist, double time_ms,
    int shift, int ctrl, int alt, int meta) {
    if (!user_data) return;
    static_cast<WasmWindow*>(user_data)->on_pen_pointer_cb(
        action, pointer_id, is_eraser, buttons_mask,
        x, y, pressure, tangential, tilt_x, tilt_y, twist, time_ms,
        shift, ctrl, alt, meta);
}

void WasmWindow::on_pen_pointer_cb(
    int action, uint32_t pointer_id, int is_eraser, uint32_t buttons_mask,
    float x, float y, float pressure, float tangential,
    float tilt_x, float tilt_y, float twist, double time_ms,
    int shift, int ctrl, int alt, int meta) {
    pen_active_ = (action != 2 && action != 3);
    if (!cbs_.on_pointer) return;
    PointerEvent pe{};
    pe.pointer_id = pointer_id;
    pe.pointer_type = is_eraser ? PointerType::Eraser : PointerType::Pen;
    pe.is_primary = true;
    pe.action = (action == 0) ? PointerAction::Down
              : (action == 2) ? PointerAction::Up
              : (action == 3) ? PointerAction::Cancel
              : PointerAction::Move;
    pe.buttons_mask = buttons_mask;
    if (is_eraser) pe.buttons_mask |= pointer_buttons::Eraser;
    pe.button = (buttons_mask & pointer_buttons::Right) ? MouseButton::Right : MouseButton::Left;
    pe.sample.position = {x, y};
    pe.sample.pressure = (pe.action == PointerAction::Up || pe.action == PointerAction::Cancel)
                             ? 0.0f
                             : std::clamp(pressure, 0.0f, 1.0f);
    pe.sample.tangential_pressure = std::clamp(tangential, -1.0f, 1.0f);
    pe.sample.tilt_x = std::clamp(tilt_x, -90.0f, 90.0f);
    pe.sample.tilt_y = std::clamp(tilt_y, -90.0f, 90.0f);
    pe.sample.twist = std::clamp(twist, 0.0f, 360.0f);
    pe.sample.timestamp_us = static_cast<uint64_t>(std::max(0.0, time_ms) * 1000.0);
    pe.coalesced.push_back(pe.sample);
    pe.mods = wasm_mods(shift != 0, ctrl != 0, alt != 0, meta != 0);
    cbs_.on_pointer(pe);
}

EM_BOOL WasmWindow::on_touch_cb(int type, const EmscriptenTouchEvent* e) {
    if (!e || !cbs_.on_pointer || e->numTouches <= 0) return EM_FALSE;
    int idx = 0;
    for (int i = 0; i < e->numTouches; ++i) {
        if (e->touches[i].isChanged) { idx = i; break; }
    }
    const EmscriptenTouchPoint& tp = e->touches[idx];
    PointerEvent pe{};
    pe.pointer_id = static_cast<uint32_t>(tp.identifier);
    pe.pointer_type = PointerType::Touch;
    pe.is_primary = true;
    pe.action = (type == EMSCRIPTEN_EVENT_TOUCHSTART) ? PointerAction::Down
              : (type == EMSCRIPTEN_EVENT_TOUCHEND) ? PointerAction::Up
              : (type == EMSCRIPTEN_EVENT_TOUCHCANCEL) ? PointerAction::Cancel
              : PointerAction::Move;
    if (pe.action == PointerAction::Down || pe.action == PointerAction::Move) {
        pe.buttons_mask |= pointer_buttons::Left;
    }
    pe.sample.position = {static_cast<float>(tp.targetX), static_cast<float>(tp.targetY)};
    pe.sample.pressure = (pe.buttons_mask & pointer_buttons::Left) ? 1.0f : 0.0f;
    pe.coalesced.push_back(pe.sample);
    pe.mods = wasm_mods(e->shiftKey, e->ctrlKey, e->altKey, e->metaKey);
    cbs_.on_pointer(pe);
    return EM_TRUE;
}

EM_BOOL WasmWindow::on_key_cb(int type, const EmscriptenKeyboardEvent* e) {
    if (!e) return EM_FALSE;
    Modifiers mods = wasm_mods(e->shiftKey, e->ctrlKey, e->altKey, e->metaKey);
    uint32_t kc = dom_key_to_keycode(e->key, e->keyCode);
    if (cbs_.on_key && kc != 0) {
        KeyEvent ke{kc, type == EMSCRIPTEN_EVENT_KEYDOWN, mods, false};
        cbs_.on_key(ke);
    }
    if (type == EMSCRIPTEN_EVENT_KEYDOWN && !mods.ctrl && !mods.alt && !mods.super && cbs_.on_text_input) {
        if (e->key[0] != '\0' && e->key[1] == '\0') {
            unsigned char ch = static_cast<unsigned char>(e->key[0]);
            if (ch >= 0x20u && ch != 0x7Fu) {
                TextInputEvent te{ch, false};
                cbs_.on_text_input(te);
            }
        }
    }
    return EM_FALSE;
}

EM_BOOL WasmWindow::on_resize_cb(const EmscriptenUiEvent*) {
    int old_w = phys_w_, old_h = phys_h_;
    float old_dpi = dpi_scale_;
    sync_canvas_size();
    if ((phys_w_ != old_w || phys_h_ != old_h || std::abs(dpi_scale_ - old_dpi) > 0.01f) && cbs_.on_resize) {
        cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
    }
    return EM_FALSE;
}

} // namespace prismaui

#endif // __EMSCRIPTEN__
