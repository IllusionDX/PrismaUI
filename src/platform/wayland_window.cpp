#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)

#include "wayland_window.h"

#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace pui {

namespace {

int create_anonymous_shm_fd(size_t size) {
#if defined(__linux__) && defined(MFD_CLOEXEC)
    int fd = memfd_create("prismaui-shm", MFD_CLOEXEC);
    if (fd >= 0) {
        if (ftruncate(fd, static_cast<off_t>(size)) == 0) return fd;
        close(fd);
    }
#endif
    char tmpl[] = "/tmp/prismaui-shm-XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    unlink(tmpl);
    if (ftruncate(fd, static_cast<off_t>(size)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

KeyCode evdev_to_keycode(uint32_t key) {
    switch (key) {
        case KEY_ENTER:
        case KEY_KPENTER:   return KeyCode::Enter;
        case KEY_ESC:       return KeyCode::Escape;
        case KEY_TAB:       return KeyCode::Tab;
        case KEY_SPACE:     return KeyCode::Space;
        case KEY_BACKSPACE: return KeyCode::Backspace;
        case KEY_DELETE:    return KeyCode::Delete;
        case KEY_LEFT:      return KeyCode::Left;
        case KEY_RIGHT:     return KeyCode::Right;
        case KEY_UP:        return KeyCode::Up;
        case KEY_DOWN:      return KeyCode::Down;
        case KEY_HOME:      return KeyCode::Home;
        case KEY_END:       return KeyCode::End;
        case KEY_0: return KeyCode::D0; case KEY_1: return KeyCode::D1;
        case KEY_2: return KeyCode::D2; case KEY_3: return KeyCode::D3;
        case KEY_4: return KeyCode::D4; case KEY_5: return KeyCode::D5;
        case KEY_6: return KeyCode::D6; case KEY_7: return KeyCode::D7;
        case KEY_8: return KeyCode::D8; case KEY_9: return KeyCode::D9;
        case KEY_A: return KeyCode::A;  case KEY_B: return KeyCode::B;
        case KEY_C: return KeyCode::C;  case KEY_D: return KeyCode::D;
        case KEY_E: return KeyCode::E;  case KEY_F: return KeyCode::F;
        case KEY_G: return KeyCode::G;  case KEY_H: return KeyCode::H;
        case KEY_I: return KeyCode::I;  case KEY_J: return KeyCode::J;
        case KEY_K: return KeyCode::K;  case KEY_L: return KeyCode::L;
        case KEY_M: return KeyCode::M;  case KEY_N: return KeyCode::N;
        case KEY_O: return KeyCode::O;  case KEY_P: return KeyCode::P;
        case KEY_Q: return KeyCode::Q;  case KEY_R: return KeyCode::R;
        case KEY_S: return KeyCode::S;  case KEY_T: return KeyCode::T;
        case KEY_U: return KeyCode::U;  case KEY_V: return KeyCode::V;
        case KEY_W: return KeyCode::W;  case KEY_X: return KeyCode::X;
        case KEY_Y: return KeyCode::Y;  case KEY_Z: return KeyCode::Z;
        default: return KeyCode::Unknown;
    }
}

char evdev_to_ascii(uint32_t key, bool shift) {
    if (key == KEY_SPACE) return ' ';
    if (key >= KEY_1 && key <= KEY_9) {
        const char* normal = "123456789";
        const char* shifted = "!@#$%^&*(";
        return shift ? shifted[key - KEY_1] : normal[key - KEY_1];
    }
    if (key == KEY_0) return shift ? ')' : '0';
    KeyCode kc = evdev_to_keycode(key);
    if (kc >= KeyCode::A && kc <= KeyCode::Z) {
        char base = static_cast<char>((shift ? 'A' : 'a') + (static_cast<int>(kc) - static_cast<int>(KeyCode::A)));
        return base;
    }
    return 0;
}

std::string run_command_stdout(const std::string& cmd) {
    FILE* f = popen(cmd.c_str(), "r");
    if (!f) return {};
    std::string out;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), f)) out += buf;
    int rc = pclose(f);
    if (rc != 0) return {};
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

// ---- Wayland C listener trampolines ----

const wl_registry_listener kRegistryListener = {
    [](void* data, wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
        static_cast<WaylandWindow*>(data)->on_registry_global(reg, name, iface, version);
    },
    [](void*, wl_registry*, uint32_t) {}
};

const wl_surface_listener kSurfaceListener = {
    [](void*, wl_surface*, wl_output*) {},
    [](void*, wl_surface*, wl_output*) {},
    // wl_surface_listener version 6 adds preferred_buffer_scale; keep standard 2-field base
};

const wl_pointer_listener kPointerListener = {
    [](void* data, wl_pointer*, uint32_t serial, wl_surface*, wl_fixed_t sx, wl_fixed_t sy) {
        static_cast<WaylandWindow*>(data)->on_pointer_enter(serial, sx, sy);
    },
    [](void*, wl_pointer*, uint32_t, wl_surface*) {},
    [](void* data, wl_pointer*, uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
        static_cast<WaylandWindow*>(data)->on_pointer_motion(sx, sy);
    },
    [](void* data, wl_pointer*, uint32_t, uint32_t, uint32_t button, uint32_t state) {
        static_cast<WaylandWindow*>(data)->on_pointer_button(button, state);
    },
    [](void* data, wl_pointer*, uint32_t, uint32_t axis, wl_fixed_t value) {
        static_cast<WaylandWindow*>(data)->on_pointer_axis(axis, value);
    },
    [](void*, wl_pointer*) {},
    [](void*, wl_pointer*, uint32_t) {},
    [](void*, wl_pointer*, uint32_t, uint32_t) {},
    [](void*, wl_pointer*, uint32_t, int32_t) {}
};

const wl_keyboard_listener kKeyboardListener = {
    [](void*, wl_keyboard*, uint32_t, int32_t fd, uint32_t) {
        if (fd >= 0) close(fd);
    },
    [](void*, wl_keyboard*, uint32_t, wl_surface*, wl_array*) {},
    [](void*, wl_keyboard*, uint32_t, wl_surface*) {},
    [](void* data, wl_keyboard*, uint32_t, uint32_t, uint32_t key, uint32_t state) {
        static_cast<WaylandWindow*>(data)->on_keyboard_key(key, state);
    },
    [](void* data, wl_keyboard*, uint32_t, uint32_t mods_depressed, uint32_t, uint32_t, uint32_t) {
        static_cast<WaylandWindow*>(data)->on_keyboard_modifiers(mods_depressed);
    },
    [](void*, wl_keyboard*, int32_t, int32_t) {}
};

const wl_seat_listener kSeatListener = {
    [](void* data, wl_seat*, uint32_t caps) {
        static_cast<WaylandWindow*>(data)->on_seat_capabilities(caps);
    },
    [](void*, wl_seat*, const char*) {}
};

#ifdef PRISMAUI_HAS_WAYLAND_XDG
const xdg_wm_base_listener kXdgWmBaseListener = {
    [](void*, xdg_wm_base* base, uint32_t serial) {
        xdg_wm_base_pong(base, serial);
    }
};

const xdg_surface_listener kXdgSurfaceListener = {
    [](void*, xdg_surface* xsurf, uint32_t serial) {
        xdg_surface_ack_configure(xsurf, serial);
    }
};

const xdg_toplevel_listener kXdgToplevelListener = {
    [](void* data, xdg_toplevel*, int32_t width, int32_t height, wl_array*) {
        static_cast<WaylandWindow*>(data)->on_xdg_configure(width, height);
    },
    [](void* data, xdg_toplevel*) {
        static_cast<WaylandWindow*>(data)->on_xdg_close();
    },
    [](void*, xdg_toplevel*, int32_t, int32_t) {},
    [](void*, xdg_toplevel*, wl_array*) {}
};
#endif

} // namespace

WaylandWindow::~WaylandWindow() {
    close();
}

void WaylandWindow::release_shm() {
    if (shm_buffer_) {
        wl_buffer_destroy(shm_buffer_);
        shm_buffer_ = nullptr;
    }
    if (shm_data_) {
        munmap(shm_data_, shm_size_);
        shm_data_ = nullptr;
    }
    shm_size_ = 0;
    shm_w_ = 0;
    shm_h_ = 0;
}

bool WaylandWindow::ensure_shm_buffer(int w, int h) {
    if (!shm_ || w <= 0 || h <= 0) return false;
    if (shm_buffer_ && shm_w_ == w && shm_h_ == h) return true;

    release_shm();
    size_t stride = static_cast<size_t>(w) * 4;
    size_t size = stride * static_cast<size_t>(h);
    int fd = create_anonymous_shm_fd(size);
    if (fd < 0) return false;

    void* map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        ::close(fd);
        return false;
    }

    wl_shm_pool* pool = wl_shm_create_pool(shm_, fd, static_cast<int32_t>(size));
    ::close(fd);
    if (!pool) {
        munmap(map, size);
        return false;
    }

    shm_buffer_ = wl_shm_pool_create_buffer(pool, 0, w, h, static_cast<int32_t>(stride), WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    if (!shm_buffer_) {
        munmap(map, size);
        return false;
    }

    shm_data_ = static_cast<uint32_t*>(map);
    shm_size_ = size;
    shm_w_ = w;
    shm_h_ = h;
    return true;
}

bool WaylandWindow::present_shm_bgra8(const uint32_t* pixels, int w, int h,
                                      int dx, int dy, int dw, int dh) {
    if (!display_ || !surface_ || !pixels || w <= 0 || h <= 0) return false;
    if (!ensure_shm_buffer(w, h)) return false;

    int x0 = std::clamp(dx, 0, w);
    int y0 = std::clamp(dy, 0, h);
    int x1 = std::clamp(dx + dw, 0, w);
    int y1 = std::clamp(dy + dh, 0, h);
    if (x1 <= x0 || y1 <= y0) return true;

    for (int y = y0; y < y1; ++y) {
        std::memcpy(shm_data_ + static_cast<size_t>(y) * w + x0,
                    pixels + static_cast<size_t>(y) * w + x0,
                    static_cast<size_t>(x1 - x0) * sizeof(uint32_t));
    }

    wl_surface_attach(surface_, shm_buffer_, 0, 0);
    wl_surface_damage_buffer(surface_, x0, y0, x1 - x0, y1 - y0);
    wl_surface_commit(surface_);
    wl_display_flush(display_);
    return true;
}

#ifdef PRISMAUI_HAS_EGL
wl_egl_window* WaylandWindow::ensure_egl_window() {
    if (!surface_) return nullptr;
    if (!egl_window_) {
        egl_window_ = wl_egl_window_create(surface_, std::max(1, phys_w_), std::max(1, phys_h_));
    }
    return egl_window_;
}
#endif

void WaylandWindow::on_registry_global(wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
    if (std::strcmp(iface, wl_compositor_interface.name) == 0) {
        compositor_ = static_cast<wl_compositor*>(wl_registry_bind(reg, name, &wl_compositor_interface, std::min(version, 4u)));
    } else if (std::strcmp(iface, wl_shm_interface.name) == 0) {
        shm_ = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
    } else if (std::strcmp(iface, wl_subcompositor_interface.name) == 0) {
        subcompositor_ = static_cast<wl_subcompositor*>(wl_registry_bind(reg, name, &wl_subcompositor_interface, 1));
    } else if (std::strcmp(iface, wl_seat_interface.name) == 0) {
        seat_ = static_cast<wl_seat*>(wl_registry_bind(reg, name, &wl_seat_interface, std::min(version, 5u)));
        wl_seat_add_listener(seat_, &kSeatListener, this);
    }
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    else if (std::strcmp(iface, xdg_wm_base_interface.name) == 0) {
        xdg_wm_base_ = static_cast<xdg_wm_base*>(wl_registry_bind(reg, name, &xdg_wm_base_interface, std::min(version, 2u)));
        xdg_wm_base_add_listener(xdg_wm_base_, &kXdgWmBaseListener, this);
    }
#endif
}

void WaylandWindow::on_seat_capabilities(uint32_t caps) {
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer_) {
        pointer_ = wl_seat_get_pointer(seat_);
        wl_pointer_add_listener(pointer_, &kPointerListener, this);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && pointer_) {
        wl_pointer_destroy(pointer_);
        pointer_ = nullptr;
    }

    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard_) {
        keyboard_ = wl_seat_get_keyboard(seat_);
        wl_keyboard_add_listener(keyboard_, &kKeyboardListener, this);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && keyboard_) {
        wl_keyboard_destroy(keyboard_);
        keyboard_ = nullptr;
    }
}

void WaylandWindow::on_pointer_enter(uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
    last_mouse_ = {static_cast<float>(wl_fixed_to_double(sx)),
                   static_cast<float>(wl_fixed_to_double(sy))};
    has_last_mouse_ = true;
}

void WaylandWindow::on_pointer_motion(wl_fixed_t sx, wl_fixed_t sy) {
    Vec2 pos{static_cast<float>(wl_fixed_to_double(sx)),
             static_cast<float>(wl_fixed_to_double(sy))};
    Vec2 delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
    last_mouse_ = pos;
    has_last_mouse_ = true;
    if (cbs_.on_mouse_move) {
        MouseMoveEvent ev{};
        ev.position = pos;
        ev.delta = delta;
        ev.modifiers = mods_;
        cbs_.on_mouse_move(ev);
    }
}

void WaylandWindow::on_pointer_button(uint32_t button, uint32_t state) {
    MouseButton mb = MouseButton::Left;
    if (button == BTN_LEFT) mb = MouseButton::Left;
    else if (button == BTN_RIGHT) mb = MouseButton::Right;
    else if (button == BTN_MIDDLE) mb = MouseButton::Middle;
    else return;

    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
        if (cbs_.on_mouse_down) {
            MouseDownEvent ev{};
            ev.position = last_mouse_;
            ev.button = mb;
            ev.modifiers = mods_;
            cbs_.on_mouse_down(ev);
        }
    } else {
        if (cbs_.on_mouse_up) {
            MouseUpEvent ev{};
            ev.position = last_mouse_;
            ev.button = mb;
            ev.modifiers = mods_;
            cbs_.on_mouse_up(ev);
        }
    }
}

void WaylandWindow::on_pointer_axis(uint32_t axis, wl_fixed_t value) {
    if (!cbs_.on_mouse_wheel) return;
    float v = static_cast<float>(wl_fixed_to_double(value));
    MouseWheelEvent ev{};
    ev.position = last_mouse_;
    ev.modifiers = mods_;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        ev.delta_y = -v * 0.1f;
    } else {
        ev.delta_x = -v * 0.1f;
    }
    cbs_.on_mouse_wheel(ev);
}

void WaylandWindow::on_keyboard_key(uint32_t key, uint32_t state) {
    bool pressed = (state == WL_KEYBOARD_KEY_STATE_PRESSED);
    if (cbs_.on_key) {
        KeyEvent ev{};
        ev.key = evdev_to_keycode(key);
        ev.pressed = pressed;
        ev.modifiers = mods_;
        cbs_.on_key(ev);
    }
    if (pressed && cbs_.on_text_input && !mods_.ctrl && !mods_.alt) {
        char ch = evdev_to_ascii(key, mods_.shift);
        if (ch >= 0x20) {
            TextInputEvent tev{};
            tev.text.assign(1, ch);
            cbs_.on_text_input(tev);
        }
    }
}

void WaylandWindow::on_keyboard_modifiers(uint32_t mods_depressed) {
    // Standard XKB modifier bitmask positions: Shift=0, Ctrl=2, Alt=3, Super=6
    mods_.shift = (mods_depressed & (1u << 0)) != 0;
    mods_.ctrl  = (mods_depressed & (1u << 2)) != 0;
    mods_.alt   = (mods_depressed & (1u << 3)) != 0;
    mods_.super = (mods_depressed & (1u << 6)) != 0;
}

void WaylandWindow::on_surface_scale(int32_t factor) {
    float next = std::max(1.0f, static_cast<float>(factor));
    if (std::abs(next - dpi_scale_) > 0.01f) {
        dpi_scale_ = next;
        update_surface_size(dip_w_, dip_h_);
    }
}

void WaylandWindow::update_surface_size(int dip_w, int dip_h) {
    dip_w_ = std::max(1, dip_w);
    dip_h_ = std::max(1, dip_h);
    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w_ * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h_ * dpi_scale_)));
#ifdef PRISMAUI_HAS_EGL
    if (egl_window_) {
        wl_egl_window_resize(egl_window_, phys_w_, phys_h_, 0, 0);
    }
#endif
    if (cbs_.on_resize) {
        cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
    }
}

void WaylandWindow::on_xdg_configure(int32_t width, int32_t height) {
    configured_ = true;
    int nw = (width > 0) ? width : dip_w_;
    int nh = (height > 0) ? height : dip_h_;
    if (nw != dip_w_ || nh != dip_h_) {
        update_surface_size(nw, nh);
    }
}

void WaylandWindow::on_xdg_close() {
    open_ = false;
    if (cbs_.on_close) cbs_.on_close();
}

bool WaylandWindow::create_toplevel(const std::string& title, int dip_w, int dip_h,
                                    PlatformWindowCallbacks cbs) {
    cbs_ = std::move(cbs);
    is_child_ = false;
    dip_w_ = std::max(1, dip_w);
    dip_h_ = std::max(1, dip_h);

    display_ = wl_display_connect(nullptr);
    if (!display_) return false;

    if (pipe(wake_pipe_) == 0) {
        fcntl(wake_pipe_[0], F_SETFL, O_NONBLOCK);
        fcntl(wake_pipe_[1], F_SETFL, O_NONBLOCK);
    }

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    wl_display_roundtrip(display_);
    wl_display_roundtrip(display_);

    if (!compositor_) {
        close();
        return false;
    }

    surface_ = wl_compositor_create_surface(compositor_);
    if (!surface_) {
        close();
        return false;
    }
    wl_surface_add_listener(surface_, &kSurfaceListener, this);

#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (!xdg_wm_base_) {
        close();
        return false;
    }
    xdg_surface_ = xdg_wm_base_get_xdg_surface(xdg_wm_base_, surface_);
    xdg_surface_add_listener(xdg_surface_, &kXdgSurfaceListener, this);
    xdg_toplevel_ = xdg_surface_get_toplevel(xdg_surface_);
    xdg_toplevel_add_listener(xdg_toplevel_, &kXdgToplevelListener, this);
    xdg_toplevel_set_title(xdg_toplevel_, title.c_str());
    xdg_toplevel_set_app_id(xdg_toplevel_, "prismaui");
    wl_surface_commit(surface_);
    wl_display_roundtrip(display_);
#else
    (void)title;
    close();
    return false;
#endif

    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w_ * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h_ * dpi_scale_)));
    open_ = true;
    return true;
}

bool WaylandWindow::create_embedded(void* native_parent, int dip_w, int dip_h,
                                    PlatformWindowCallbacks cbs) {
    if (!native_parent) return false;
    cbs_ = std::move(cbs);
    is_child_ = true;
    dip_w_ = std::max(1, dip_w);
    dip_h_ = std::max(1, dip_h);

    display_ = wl_display_connect(nullptr);
    if (!display_) return false;

    if (pipe(wake_pipe_) == 0) {
        fcntl(wake_pipe_[0], F_SETFL, O_NONBLOCK);
        fcntl(wake_pipe_[1], F_SETFL, O_NONBLOCK);
    }

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    wl_display_roundtrip(display_);

    if (!compositor_ || !subcompositor_) {
        close();
        return false;
    }

    surface_ = wl_compositor_create_surface(compositor_);
    if (!surface_) {
        close();
        return false;
    }
    subsurface_ = wl_subcompositor_get_subsurface(
        subcompositor_, surface_, static_cast<wl_surface*>(native_parent));
    if (subsurface_) {
        wl_subsurface_set_desync(subsurface_);
    }

    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w_ * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h_ * dpi_scale_)));
    open_ = true;
    return true;
}

void WaylandWindow::set_bounds(int dip_w, int dip_h) {
    update_surface_size(dip_w, dip_h);
}

void WaylandWindow::show() {
    if (display_ && surface_) {
        wl_surface_commit(surface_);
        wl_display_flush(display_);
    }
}

void WaylandWindow::close() {
    open_ = false;
    release_shm();
#ifdef PRISMAUI_HAS_EGL
    if (egl_window_) {
        wl_egl_window_destroy(egl_window_);
        egl_window_ = nullptr;
    }
#endif
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_) { xdg_toplevel_destroy(xdg_toplevel_); xdg_toplevel_ = nullptr; }
    if (xdg_surface_)  { xdg_surface_destroy(xdg_surface_);   xdg_surface_ = nullptr; }
    if (xdg_wm_base_)  { xdg_wm_base_destroy(xdg_wm_base_);   xdg_wm_base_ = nullptr; }
#endif
    if (subsurface_)    { wl_subsurface_destroy(subsurface_);       subsurface_ = nullptr; }
    if (surface_)       { wl_surface_destroy(surface_);             surface_ = nullptr; }
    if (pointer_)       { wl_pointer_destroy(pointer_);             pointer_ = nullptr; }
    if (keyboard_)      { wl_keyboard_destroy(keyboard_);           keyboard_ = nullptr; }
    if (seat_)          { wl_seat_destroy(seat_);                   seat_ = nullptr; }
    if (subcompositor_) { wl_subcompositor_destroy(subcompositor_); subcompositor_ = nullptr; }
    if (shm_)           { wl_shm_destroy(shm_);                     shm_ = nullptr; }
    if (compositor_)    { wl_compositor_destroy(compositor_);       compositor_ = nullptr; }
    if (registry_)      { wl_registry_destroy(registry_);           registry_ = nullptr; }
    if (display_)       { wl_display_disconnect(display_);          display_ = nullptr; }
    if (wake_pipe_[0] >= 0) { ::close(wake_pipe_[0]); wake_pipe_[0] = -1; }
    if (wake_pipe_[1] >= 0) { ::close(wake_pipe_[1]); wake_pipe_[1] = -1; }
}

void WaylandWindow::set_cursor(CursorKind) {
    // Cursor shape protocol / wl_cursor_theme hook point
}

void WaylandWindow::set_capture(bool) {
    // Wayland delivers implicit pointer grab while any mouse button is held
}

void WaylandWindow::invalidate() {
    wake_event_loop();
}

void WaylandWindow::set_animation_timer(bool active) {
    anim_timer_ = active;
    if (active) wake_event_loop();
}

WindowAppearance WaylandWindow::appearance() const {
    const char* gtk = std::getenv("GTK_THEME");
    if (gtk && (std::strstr(gtk, "light") || std::strstr(gtk, "Light"))) {
        return WindowAppearance::Light;
    }
    return WindowAppearance::Dark;
}

std::string WaylandWindow::clipboard_text() const {
    return run_command_stdout("wl-paste --no-newline 2>/dev/null");
}

void WaylandWindow::set_clipboard_text(std::string_view text) const {
    FILE* f = popen("wl-copy 2>/dev/null", "w");
    if (!f) return;
    std::fwrite(text.data(), 1, text.size(), f);
    pclose(f);
}

std::optional<std::string> WaylandWindow::open_file_dialog(const FileDialogOptions& opts) const {
    std::string cmd = "zenity --file-selection";
    if (!opts.title.empty()) cmd += " --title=\"" + opts.title + "\"";
    cmd += " 2>/dev/null";
    std::string path = run_command_stdout(cmd);
    if (path.empty()) return std::nullopt;
    return path;
}

std::optional<std::string> WaylandWindow::save_file_dialog(const FileDialogOptions& opts) const {
    std::string cmd = "zenity --file-selection --save --confirm-overwrite";
    if (!opts.title.empty()) cmd += " --title=\"" + opts.title + "\"";
    if (!opts.default_name.empty()) cmd += " --filename=\"" + opts.default_name + "\"";
    cmd += " 2>/dev/null";
    std::string path = run_command_stdout(cmd);
    if (path.empty()) return std::nullopt;
    return path;
}

void WaylandWindow::wake_event_loop() const {
    if (wake_pipe_[1] >= 0) {
        char b = 1;
        ssize_t ignored = ::write(wake_pipe_[1], &b, 1);
        (void)ignored;
    }
}

void WaylandWindow::pump_events() {
    if (!display_) return;
    wl_display_dispatch_pending(display_);
    wl_display_flush(display_);

    if (wake_pipe_[0] >= 0) {
        char buf[64];
        bool woke = false;
        while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) woke = true;
        if (woke && cbs_.on_wake) cbs_.on_wake();
    }
}

void WaylandWindow::wait_events() {
    if (!display_) return;
    while (wl_display_prepare_read(display_) != 0) {
        wl_display_dispatch_pending(display_);
    }
    wl_display_flush(display_);

    struct pollfd fds[2]{};
    fds[0].fd = wl_display_get_fd(display_);
    fds[0].events = POLLIN;
    int nfds = 1;
    if (wake_pipe_[0] >= 0) {
        fds[1].fd = wake_pipe_[0];
        fds[1].events = POLLIN;
        nfds = 2;
    }

    int timeout_ms = anim_timer_ ? 8 : -1;
    int ret = poll(fds, static_cast<nfds_t>(nfds), timeout_ms);
    if (ret > 0 && (fds[0].revents & POLLIN)) {
        wl_display_read_events(display_);
        wl_display_dispatch_pending(display_);
    } else {
        wl_display_cancel_read(display_);
    }

    if (nfds == 2 && (fds[1].revents & POLLIN)) {
        char buf[64];
        while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) {}
        if (cbs_.on_wake) cbs_.on_wake();
    }
}

} // namespace pui

#endif // __linux__ && PRISMAUI_HAS_WAYLAND
