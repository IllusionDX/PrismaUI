#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)

#include "wayland_window.h"
#include "posix_exec.h"

#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "prismaui/input/actions.h"

namespace prismaui {

namespace {

int create_anonymous_shm_fd(size_t size) {
    if (size == 0 || size > static_cast<size_t>(INT32_MAX)) return -1;
#if defined(__linux__) && defined(MFD_CLOEXEC)
    {
        int mfd = memfd_create("prismaui-shm", MFD_CLOEXEC);
        if (mfd >= 0) {
            int falloc_res = 0;
            do { falloc_res = posix_fallocate(mfd, 0, static_cast<off_t>(size)); } while (falloc_res == EINTR);
            if (falloc_res == 0 || ftruncate(mfd, static_cast<off_t>(size)) == 0) return mfd;
            close(mfd);
        }
    }
#endif
    const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
    std::string tmpl = (runtime_dir && runtime_dir[0] != '\0')
        ? (std::string(runtime_dir) + "/prismaui-shm-XXXXXX")
        : std::string("/tmp/prismaui-shm-XXXXXX");
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
#if defined(__linux__)
    int fd = mkostemp(buf.data(), O_CLOEXEC);
#else
    int fd = mkstemp(buf.data());
    if (fd >= 0) fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
    if (fd < 0) return -1;
    unlink(buf.data());
    int falloc_res = 0;
    do { falloc_res = posix_fallocate(fd, 0, static_cast<off_t>(size)); } while (falloc_res == EINTR);
    if (falloc_res != 0 && ftruncate(fd, static_cast<off_t>(size)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

uint32_t evdev_to_keycode(uint32_t k) {
    switch (k) {
        case KEY_ENTER:
        case KEY_KPENTER:   return key::Enter;
        case KEY_ESC:       return key::Escape;
        case KEY_TAB:       return key::Tab;
        case KEY_SPACE:     return key::Space;
        case KEY_BACKSPACE: return key::Backspace;
        case KEY_DELETE:    return key::Delete;
        case KEY_LEFT:      return key::Left;
        case KEY_RIGHT:     return key::Right;
        case KEY_UP:        return key::Up;
        case KEY_DOWN:      return key::Down;
        case KEY_HOME:      return key::Home;
        case KEY_END:       return key::End;
        case KEY_PAGEUP:    return key::PageUp;
        case KEY_PAGEDOWN:  return key::PageDown;
        case KEY_INSERT:    return key::Insert;
        case KEY_LEFTSHIFT:
        case KEY_RIGHTSHIFT: return key::Shift;
        case KEY_LEFTCTRL:
        case KEY_RIGHTCTRL: return key::Control;
        case KEY_LEFTALT:
        case KEY_RIGHTALT:  return key::Alt;
        case KEY_LEFTMETA:
        case KEY_RIGHTMETA: return key::Super;
        case KEY_LEFTBRACE:  return key::BracketLeft;
        case KEY_RIGHTBRACE: return key::BracketRight;
        case KEY_BACKSLASH:  return key::Backslash;
        case KEY_MINUS:      return key::Minus;
        case KEY_EQUAL:      return key::Equal;
        case KEY_COMMA:      return key::Comma;
        case KEY_DOT:        return key::Period;
        case KEY_SLASH:      return key::Slash;
        case KEY_SEMICOLON:  return key::Semicolon;
        case KEY_APOSTROPHE: return key::Quote;
        case KEY_GRAVE:      return key::Backquote;
        case KEY_0: return '0'; case KEY_1: return '1';
        case KEY_2: return '2'; case KEY_3: return '3';
        case KEY_4: return '4'; case KEY_5: return '5';
        case KEY_6: return '6'; case KEY_7: return '7';
        case KEY_8: return '8'; case KEY_9: return '9';
        case KEY_A: return 'A'; case KEY_B: return 'B';
        case KEY_C: return 'C'; case KEY_D: return 'D';
        case KEY_E: return 'E'; case KEY_F: return 'F';
        case KEY_G: return 'G'; case KEY_H: return 'H';
        case KEY_I: return 'I'; case KEY_J: return 'J';
        case KEY_K: return 'K'; case KEY_L: return 'L';
        case KEY_M: return 'M'; case KEY_N: return 'N';
        case KEY_O: return 'O'; case KEY_P: return 'P';
        case KEY_Q: return 'Q'; case KEY_R: return 'R';
        case KEY_S: return 'S'; case KEY_T: return 'T';
        case KEY_U: return 'U'; case KEY_V: return 'V';
        case KEY_W: return 'W'; case KEY_X: return 'X';
        case KEY_Y: return 'Y'; case KEY_Z: return 'Z';
        default: break;
    }
    if (k >= KEY_F1 && k <= KEY_F10) return 0x70u + (k - KEY_F1);
    if (k == KEY_F11) return 0x7Au;
    if (k == KEY_F12) return 0x7Bu;
    return 0;
}

uint32_t evdev_to_ascii(uint32_t k, bool shift) {
    if (k == KEY_SPACE) return ' ';
    if (k >= KEY_1 && k <= KEY_9) {
        const char* normal = "123456789";
        const char* shifted = "!@#$%^&*(";
        return static_cast<uint32_t>(shift ? shifted[k - KEY_1] : normal[k - KEY_1]);
    }
    if (k == KEY_0) return static_cast<uint32_t>(shift ? ')' : '0');
    uint32_t kc = evdev_to_keycode(k);
    if (kc >= 'A' && kc <= 'Z') {
        return static_cast<uint32_t>((shift ? 'A' : 'a') + (kc - 'A'));
    }
    return 0;
}

#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
const char* cursor_kind_to_xcursor(CursorKind kind) {
    switch (kind) {
        case CursorKind::Hand:      return "pointer";
        case CursorKind::IBeam:     return "text";
        case CursorKind::ResizeEW:  return "ew-resize";
        case CursorKind::ResizeNS:  return "ns-resize";
        case CursorKind::Crosshair: return "crosshair";
        default:                    return "left_ptr";
    }
}
#endif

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
#if defined(WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION)
    [](void* data, wl_surface*, int32_t factor) {
        static_cast<WaylandWindow*>(data)->on_surface_scale(factor);
    },
    [](void*, wl_surface*, uint32_t) {}
#endif
};

const wl_pointer_listener kPointerListener = {
    [](void* data, wl_pointer*, uint32_t serial, wl_surface* surf, wl_fixed_t sx, wl_fixed_t sy) {
        static_cast<WaylandWindow*>(data)->on_pointer_enter(serial, surf, sx, sy);
    },
    [](void* data, wl_pointer*, uint32_t, wl_surface* surf) {
        static_cast<WaylandWindow*>(data)->on_pointer_leave(surf);
    },
    [](void* data, wl_pointer*, uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
        static_cast<WaylandWindow*>(data)->on_pointer_motion(sx, sy);
    },
    [](void* data, wl_pointer*, uint32_t serial, uint32_t, uint32_t button, uint32_t state) {
        static_cast<WaylandWindow*>(data)->on_pointer_button(serial, button, state);
    },
    [](void* data, wl_pointer*, uint32_t, uint32_t axis, wl_fixed_t value) {
        static_cast<WaylandWindow*>(data)->on_pointer_axis(axis, value);
    },
    [](void*, wl_pointer*) {},
    [](void*, wl_pointer*, uint32_t) {},
    [](void*, wl_pointer*, uint32_t, uint32_t) {},
    [](void*, wl_pointer*, uint32_t, int32_t) {}
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
    , [](void*, wl_pointer*, uint32_t, int32_t) {}
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
    , [](void*, wl_pointer*, uint32_t, uint32_t) {}
#endif
};

const wl_keyboard_listener kKeyboardListener = {
    [](void*, wl_keyboard*, uint32_t, int32_t fd, uint32_t) {
        if (fd >= 0) close(fd);
    },
    [](void* data, wl_keyboard*, uint32_t, wl_surface*, wl_array*) {
        static_cast<WaylandWindow*>(data)->on_keyboard_focus(true);
    },
    [](void* data, wl_keyboard*, uint32_t, wl_surface*) {
        static_cast<WaylandWindow*>(data)->on_keyboard_focus(false);
    },
    [](void* data, wl_keyboard*, uint32_t, uint32_t, uint32_t k, uint32_t state) {
        static_cast<WaylandWindow*>(data)->on_keyboard_key(k, state);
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
    [](void* data, xdg_toplevel*, int32_t width, int32_t height, wl_array* states) {
        static_cast<WaylandWindow*>(data)->on_xdg_configure(width, height, states);
    },
    [](void* data, xdg_toplevel*) {
        static_cast<WaylandWindow*>(data)->on_xdg_close();
    },
    [](void*, xdg_toplevel*, int32_t, int32_t) {},
    [](void*, xdg_toplevel*, wl_array*) {}
};
#endif

#ifdef PRISMAUI_HAS_WAYLAND_TABLET
constexpr uint32_t kLinuxBtnStylus  = 0x14bu;
constexpr uint32_t kLinuxBtnStylus2 = 0x14cu;

const zwp_tablet_tool_v2_listener kTabletToolListener = {
    // type
    [](void* data, zwp_tablet_tool_v2*, uint32_t tool_type) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        ts->is_eraser = (tool_type == ZWP_TABLET_TOOL_V2_TYPE_ERASER);
    },
    // hardware_serial
    [](void*, zwp_tablet_tool_v2*, uint32_t, uint32_t) {},
    // hardware_id_wacom
    [](void*, zwp_tablet_tool_v2*, uint32_t, uint32_t) {},
    // capability
    [](void*, zwp_tablet_tool_v2*, uint32_t) {},
    // done
    [](void*, zwp_tablet_tool_v2*) {},
    // removed
    [](void* data, zwp_tablet_tool_v2* tool) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (ts && ts->owner) ts->owner->on_tablet_tool_removed(tool);
    },
    // proximity_in
    [](void* data, zwp_tablet_tool_v2*, uint32_t serial, zwp_tablet_v2*, wl_surface* surf) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (ts && ts->owner) ts->owner->on_tablet_tool_proximity_in(*ts, serial, surf);
    },
    // proximity_out
    [](void* data, zwp_tablet_tool_v2*) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (ts && ts->owner) ts->owner->on_tablet_tool_proximity_out(*ts);
    },
    // down
    [](void* data, zwp_tablet_tool_v2*, uint32_t /*serial*/) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        ts->tip_down = true;
        if (ts->pressure <= 0.0f) ts->pressure = 1.0f;
        ts->dirty = true;
    },
    // up
    [](void* data, zwp_tablet_tool_v2*) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        ts->tip_down = false;
        ts->pressure = 0.0f;
        ts->dirty = true;
    },
    // motion
    [](void* data, zwp_tablet_tool_v2*, wl_fixed_t x, wl_fixed_t y) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        ts->pos = {static_cast<float>(wl_fixed_to_double(x)),
                   static_cast<float>(wl_fixed_to_double(y))};
        ts->dirty = true;
    },
    // pressure (0..65535)
    [](void* data, zwp_tablet_tool_v2*, uint32_t pressure) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        ts->pressure = std::clamp(static_cast<float>(pressure) / 65535.0f, 0.0f, 1.0f);
        ts->dirty = true;
    },
    // distance
    [](void*, zwp_tablet_tool_v2*, uint32_t) {},
    // tilt (wl_fixed degrees)
    [](void* data, zwp_tablet_tool_v2*, wl_fixed_t tx, wl_fixed_t ty) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        ts->tilt_x = std::clamp(static_cast<float>(wl_fixed_to_double(tx)), -90.0f, 90.0f);
        ts->tilt_y = std::clamp(static_cast<float>(wl_fixed_to_double(ty)), -90.0f, 90.0f);
        ts->dirty = true;
    },
    // rotation (wl_fixed degrees)
    [](void* data, zwp_tablet_tool_v2*, wl_fixed_t deg) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        double d = wl_fixed_to_double(deg);
        while (d < 0.0) d += 360.0;
        while (d >= 360.0) d -= 360.0;
        ts->twist = static_cast<float>(d);
        ts->dirty = true;
    },
    // slider (-65535..65535)
    [](void* data, zwp_tablet_tool_v2*, int32_t position) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        ts->tangential_pressure = std::clamp(static_cast<float>(position) / 65535.0f, -1.0f, 1.0f);
        ts->dirty = true;
    },
    // wheel
    [](void*, zwp_tablet_tool_v2*, wl_fixed_t, int32_t) {},
    // button
    [](void* data, zwp_tablet_tool_v2*, uint32_t, uint32_t button, uint32_t state) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (!ts) return;
        const bool down = (state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED);
        if (button == kLinuxBtnStylus) ts->barrel_down = down;
        else if (button == kLinuxBtnStylus2) ts->secondary_barrel_down = down;
        ts->dirty = true;
    },
    // frame
    [](void* data, zwp_tablet_tool_v2*, uint32_t time_ms) {
        auto* ts = static_cast<WaylandWindow::WaylandTabletToolState*>(data);
        if (ts && ts->owner) ts->owner->on_tablet_tool_frame(*ts, time_ms);
    }
};

const zwp_tablet_seat_v2_listener kTabletSeatListener = {
    [](void* data, zwp_tablet_seat_v2*, zwp_tablet_v2* tablet) {
        static_cast<WaylandWindow*>(data)->on_tablet_added(tablet);
    },
    [](void* data, zwp_tablet_seat_v2*, zwp_tablet_tool_v2* tool) {
        static_cast<WaylandWindow*>(data)->on_tablet_tool_added(tool);
    },
    [](void* data, zwp_tablet_seat_v2*, zwp_tablet_pad_v2* pad) {
        static_cast<WaylandWindow*>(data)->on_tablet_pad_added(pad);
    }
};
#endif

} // namespace

WaylandWindow::~WaylandWindow() {
    destroy_wayland_resources();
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
    if (!shm_ || w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
    if (shm_buffer_ && shm_w_ == w && shm_h_ == h) return true;

    release_shm();
    size_t stride = static_cast<size_t>(w) * 4u;
    size_t size = stride * static_cast<size_t>(h);
    if (size == 0 || size > static_cast<size_t>(INT32_MAX)) return false;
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

    if (wl_surface_get_version(surface_) >= 3u) {
        wl_surface_set_buffer_scale(surface_, std::max(1, static_cast<int32_t>(std::lround(dpi_scale_))));
    }
    wl_surface_attach(surface_, shm_buffer_, 0, 0);
    if (wl_surface_get_version(surface_) >= 4u) {
        wl_surface_damage_buffer(surface_, x0, y0, x1 - x0, y1 - y0);
    } else {
        wl_surface_damage(surface_, 0, 0, dip_w_, dip_h_);
    }
    wl_surface_commit(surface_);
    wl_display_flush(display_);
    return true;
}

#ifdef PRISMAUI_HAS_EGL
wl_egl_window* WaylandWindow::ensure_egl_window() {
    if (!surface_) return nullptr;
    if (!egl_window_) {
        if (wl_surface_get_version(surface_) >= 3u) {
            wl_surface_set_buffer_scale(surface_, std::max(1, static_cast<int32_t>(std::lround(dpi_scale_))));
        }
        egl_window_ = wl_egl_window_create(surface_, std::max(1, phys_w_), std::max(1, phys_h_));
    }
    return egl_window_;
}

void WaylandWindow::destroy_egl_window() {
    if (egl_window_) {
        wl_egl_window_destroy(egl_window_);
        egl_window_ = nullptr;
    }
}
#endif

void WaylandWindow::on_registry_global(wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
    if (std::strcmp(iface, wl_compositor_interface.name) == 0) {
#if defined(WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION)
        uint32_t want_ver = std::min<uint32_t>(version, 6u);
#else
        uint32_t want_ver = std::min<uint32_t>(version, 4u);
#endif
        compositor_ = static_cast<wl_compositor*>(wl_registry_bind(reg, name, &wl_compositor_interface, want_ver));
    } else if (std::strcmp(iface, wl_shm_interface.name) == 0) {
        shm_ = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
    } else if (std::strcmp(iface, wl_subcompositor_interface.name) == 0) {
        subcompositor_ = static_cast<wl_subcompositor*>(wl_registry_bind(reg, name, &wl_subcompositor_interface, 1));
    } else if (std::strcmp(iface, wl_seat_interface.name) == 0) {
        seat_ = static_cast<wl_seat*>(wl_registry_bind(reg, name, &wl_seat_interface, std::min(version, 5u)));
        wl_seat_add_listener(seat_, &kSeatListener, this);
#ifdef PRISMAUI_HAS_WAYLAND_TABLET
        ensure_tablet_seat();
#endif
    }
#ifdef PRISMAUI_HAS_WAYLAND_TABLET
    else if (std::strcmp(iface, zwp_tablet_manager_v2_interface.name) == 0) {
        tablet_manager_ = static_cast<zwp_tablet_manager_v2*>(
            wl_registry_bind(reg, name, &zwp_tablet_manager_v2_interface, 1u));
        ensure_tablet_seat();
    }
#endif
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

void WaylandWindow::apply_wayland_cursor() {
    if (!pointer_) return;
    if (cursor_ == CursorKind::Hidden) {
        wl_pointer_set_cursor(pointer_, last_pointer_enter_serial_, nullptr, 0, 0);
        if (display_) wl_display_flush(display_);
        return;
    }
#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
    if (!shm_ || !compositor_) return;
    if (!cursor_theme_) {
        int px_size = std::max(16, static_cast<int>(std::lround(24.0f * dpi_scale_)));
        cursor_theme_ = wl_cursor_theme_load(nullptr, px_size, shm_);
    }
    if (!cursor_surface_) {
        cursor_surface_ = wl_compositor_create_surface(compositor_);
    }
    if (!cursor_theme_ || !cursor_surface_) return;
    wl_cursor* cur = wl_cursor_theme_get_cursor(cursor_theme_, cursor_kind_to_xcursor(cursor_));
    if (!cur && cursor_ != CursorKind::Default) {
        cur = wl_cursor_theme_get_cursor(cursor_theme_, "left_ptr");
    }
    if (!cur || cur->image_count == 0) return;
    wl_cursor_image* img = cur->images[0];
    wl_buffer* buf = wl_cursor_image_get_buffer(img);
    if (!buf) return;
    int32_t scale = std::max(1, static_cast<int32_t>(std::lround(dpi_scale_)));
    wl_surface_set_buffer_scale(cursor_surface_, scale);
    wl_pointer_set_cursor(pointer_, last_pointer_enter_serial_, cursor_surface_,
                          static_cast<int32_t>(img->hotspot_x) / scale,
                          static_cast<int32_t>(img->hotspot_y) / scale);
    wl_surface_attach(cursor_surface_, buf, 0, 0);
    wl_surface_damage(cursor_surface_, 0, 0, static_cast<int32_t>(img->width), static_cast<int32_t>(img->height));
    wl_surface_commit(cursor_surface_);
    if (display_) wl_display_flush(display_);
#endif
}

void WaylandWindow::on_pointer_enter(uint32_t serial, wl_surface* surf, wl_fixed_t sx, wl_fixed_t sy) {
    pointer_in_main_surface_ = (surf != nullptr && surf == surface_);
    if (!pointer_in_main_surface_) return;
    last_pointer_enter_serial_ = serial;
    Vec2 pos{static_cast<float>(wl_fixed_to_double(sx)),
             static_cast<float>(wl_fixed_to_double(sy))};
    last_mouse_ = pos;
    has_last_mouse_ = true;
    apply_wayland_cursor();
    if (cbs_.on_mouse_move) {
        MouseMoveEvent ev{};
        ev.position = pos;
        ev.delta = {};
        ev.left_down   = (buttons_mask_ & pointer_buttons::Left) != 0;
        ev.right_down  = (buttons_mask_ & pointer_buttons::Right) != 0;
        ev.middle_down = (buttons_mask_ & pointer_buttons::Middle) != 0;
        ev.mods = mods_;
        cbs_.on_mouse_move(ev);
    }
}

void WaylandWindow::on_pointer_leave(wl_surface* surf) {
    if (surf != surface_) return;
    pointer_in_main_surface_ = false;
    buttons_mask_ = 0;
    if (cbs_.on_mouse_move) {
        MouseMoveEvent ev{};
        ev.position = {-10000.0f, -10000.0f};
        ev.mods = mods_;
        cbs_.on_mouse_move(ev);
    }
}

void WaylandWindow::on_pointer_motion(wl_fixed_t sx, wl_fixed_t sy) {
    if (!pointer_in_main_surface_) return;
    Vec2 pos{static_cast<float>(wl_fixed_to_double(sx)),
             static_cast<float>(wl_fixed_to_double(sy))};
    Vec2 delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
    last_mouse_ = pos;
    has_last_mouse_ = true;
    if (cbs_.on_mouse_move) {
        MouseMoveEvent ev{};
        ev.position = pos;
        ev.delta = delta;
        ev.left_down   = (buttons_mask_ & pointer_buttons::Left) != 0;
        ev.right_down  = (buttons_mask_ & pointer_buttons::Right) != 0;
        ev.middle_down = (buttons_mask_ & pointer_buttons::Middle) != 0;
        ev.mods = mods_;
        cbs_.on_mouse_move(ev);
    }
}

void WaylandWindow::on_pointer_button(uint32_t serial, uint32_t button, uint32_t state) {
    last_button_serial_ = serial;
    MouseButton mb = MouseButton::Left;
    uint32_t bit = 0;
    if (button == BTN_LEFT)        { mb = MouseButton::Left;   bit = pointer_buttons::Left; }
    else if (button == BTN_RIGHT)  { mb = MouseButton::Right;  bit = pointer_buttons::Right; }
    else if (button == BTN_MIDDLE) { mb = MouseButton::Middle; bit = pointer_buttons::Middle; }
    else return;

    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
        buttons_mask_ |= bit;
        if (cbs_.on_mouse_down) {
            MouseDownEvent ev{};
            ev.position = last_mouse_;
            ev.button = mb;
            ev.mods = mods_;
            cbs_.on_mouse_down(ev);
        }
    } else {
        buttons_mask_ &= ~bit;
        if (cbs_.on_mouse_up) {
            MouseUpEvent ev{};
            ev.position = last_mouse_;
            ev.button = mb;
            ev.mods = mods_;
            cbs_.on_mouse_up(ev);
        }
    }
}

void WaylandWindow::on_pointer_axis(uint32_t axis, wl_fixed_t value) {
    if (!cbs_.on_mouse_wheel) return;
    float v = static_cast<float>(wl_fixed_to_double(value));
    MouseWheelEvent ev{};
    ev.position = last_mouse_;
    ev.mods = mods_;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        ev.delta_y = -v * 0.1f;
    } else {
        ev.delta_x = -v * 0.1f;
    }
    cbs_.on_mouse_wheel(ev);
}

void WaylandWindow::on_keyboard_key(uint32_t k, uint32_t state) {
    bool pressed = (state == WL_KEYBOARD_KEY_STATE_PRESSED);
    uint32_t kc = evdev_to_keycode(k);
    if (kc != 0 && cbs_.on_key) {
        KeyEvent ev{};
        ev.key_code = kc;
        ev.pressed = pressed;
        ev.mods = mods_;
        cbs_.on_key(ev);
    }
    if (pressed && cbs_.on_text_input && !mods_.ctrl && !mods_.alt && !mods_.super) {
        uint32_t cp = evdev_to_ascii(k, mods_.shift);
        if (cp >= 0x20u) {
            TextInputEvent tev{cp, false};
            cbs_.on_text_input(tev);
        }
    }
}

void WaylandWindow::on_keyboard_modifiers(uint32_t mods_depressed) {
    mods_.shift = (mods_depressed & (1u << 0)) != 0;
    mods_.ctrl  = (mods_depressed & (1u << 2)) != 0;
    mods_.alt   = (mods_depressed & (1u << 3)) != 0;
    mods_.super = (mods_depressed & (1u << 6)) != 0;
}

void WaylandWindow::on_surface_scale(int32_t factor) {
    float next = std::max(1.0f, static_cast<float>(factor));
    if (std::abs(next - dpi_scale_) > 0.01f) {
        dpi_scale_ = next;
#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
        if (cursor_theme_) {
            wl_cursor_theme_destroy(cursor_theme_);
            cursor_theme_ = nullptr;
        }
#endif
        if (surface_) {
            wl_surface_set_buffer_scale(surface_, std::max(1, factor));
        }
        update_surface_size(dip_w_, dip_h_);
    }
}

void WaylandWindow::update_surface_size(int dip_w, int dip_h) {
    dip_w_ = std::max(1, dip_w);
    dip_h_ = std::max(1, dip_h);
    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w_ * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h_ * dpi_scale_)));
    if (surface_) {
        wl_surface_set_buffer_scale(surface_, std::max(1, static_cast<int32_t>(std::lround(dpi_scale_))));
    }
#ifdef PRISMAUI_HAS_EGL
    if (egl_window_) {
        wl_egl_window_resize(egl_window_, phys_w_, phys_h_, 0, 0);
    }
#endif
    if (cbs_.on_resize) {
        cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
    }
}

void WaylandWindow::on_xdg_configure(int32_t width, int32_t height, wl_array* states) {
    configured_ = true;
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (states) {
        bool is_max = false;
        const auto* begin = static_cast<const uint32_t*>(states->data);
        const size_t count = states->size / sizeof(uint32_t);
        for (size_t i = 0; i < count; ++i) {
            if (begin[i] == XDG_TOPLEVEL_STATE_MAXIMIZED) {
                is_max = true;
                break;
            }
        }
        maximized_ = is_max;
    }
#else
    (void)states;
#endif
    int nw = (width > 0) ? width : dip_w_;
    int nh = (height > 0) ? height : dip_h_;
    if (nw != dip_w_ || nh != dip_h_) {
        update_surface_size(nw, nh);
    }
}

void WaylandWindow::on_keyboard_focus(bool active) {
    if (!active) {
        mods_ = {};
    }
    if (cbs_.on_window_focus) cbs_.on_window_focus(active);
}

void WaylandWindow::on_xdg_close() {
    if (cbs_.on_close_requested && !cbs_.on_close_requested()) {
        return; // Close vetoed by application
    }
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

#if defined(__linux__)
    if (pipe2(wake_pipe_, O_NONBLOCK | O_CLOEXEC) != 0) {
        wake_pipe_[0] = wake_pipe_[1] = -1;
    }
#else
    if (pipe(wake_pipe_) == 0) {
        fcntl(wake_pipe_[0], F_SETFL, O_NONBLOCK);
        fcntl(wake_pipe_[1], F_SETFL, O_NONBLOCK);
        fcntl(wake_pipe_[0], F_SETFD, FD_CLOEXEC);
        fcntl(wake_pipe_[1], F_SETFD, FD_CLOEXEC);
    }
#endif

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    wl_display_roundtrip(display_);
    wl_display_roundtrip(display_);

    if (!compositor_) {
        destroy_wayland_resources();
        return false;
    }

    surface_ = wl_compositor_create_surface(compositor_);
    if (!surface_) {
        destroy_wayland_resources();
        return false;
    }
    wl_surface_add_listener(surface_, &kSurfaceListener, this);

#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (!xdg_wm_base_) {
        destroy_wayland_resources();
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
    destroy_wayland_resources();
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

#if defined(__linux__)
    if (pipe2(wake_pipe_, O_NONBLOCK | O_CLOEXEC) != 0) {
        wake_pipe_[0] = wake_pipe_[1] = -1;
    }
#else
    if (pipe(wake_pipe_) == 0) {
        fcntl(wake_pipe_[0], F_SETFL, O_NONBLOCK);
        fcntl(wake_pipe_[1], F_SETFL, O_NONBLOCK);
        fcntl(wake_pipe_[0], F_SETFD, FD_CLOEXEC);
        fcntl(wake_pipe_[1], F_SETFD, FD_CLOEXEC);
    }
#endif

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    wl_display_roundtrip(display_);

    if (!compositor_ || !subcompositor_) {
        destroy_wayland_resources();
        return false;
    }

    surface_ = wl_compositor_create_surface(compositor_);
    if (!surface_) {
        destroy_wayland_resources();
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

void* WaylandWindow::create_child_viewport_surface(Rect bounds_dip) {
    if (!compositor_ || !subcompositor_ || !surface_) return nullptr;
    wl_surface* child_surf = wl_compositor_create_surface(compositor_);
    if (!child_surf) return nullptr;
    wl_subsurface* sub = wl_subcompositor_get_subsurface(subcompositor_, child_surf, surface_);
    if (!sub) {
        wl_surface_destroy(child_surf);
        return nullptr;
    }
    wl_subsurface_set_position(sub,
                               static_cast<int32_t>(std::lround(bounds_dip.x)),
                               static_cast<int32_t>(std::lround(bounds_dip.y)));
    wl_subsurface_set_desync(sub);
    child_subsurfaces_[child_surf] = sub;
    if (display_) wl_display_flush(display_);
    return child_surf;
}

void WaylandWindow::update_child_viewport_surface(void* child_handle, Rect bounds_dip, bool visible) {
    auto* child_surf = static_cast<wl_surface*>(child_handle);
    auto it = child_subsurfaces_.find(child_surf);
    if (it == child_subsurfaces_.end() || !it->second) return;
    if (!visible) {
        wl_surface_attach(child_surf, nullptr, 0, 0);
        wl_surface_commit(child_surf);
    } else {
        wl_subsurface_set_position(it->second,
                                   static_cast<int32_t>(std::lround(bounds_dip.x)),
                                   static_cast<int32_t>(std::lround(bounds_dip.y)));
    }
    if (surface_) wl_surface_commit(surface_);
    if (display_) wl_display_flush(display_);
}

void WaylandWindow::destroy_child_viewport_surface(void* child_handle) {
    auto* child_surf = static_cast<wl_surface*>(child_handle);
    auto it = child_subsurfaces_.find(child_surf);
    if (it == child_subsurfaces_.end()) return;
    if (it->second) wl_subsurface_destroy(it->second);
    if (it->first) wl_surface_destroy(it->first);
    child_subsurfaces_.erase(it);
    if (display_) wl_display_flush(display_);
}

void WaylandWindow::minimize() {
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_ && display_) {
        xdg_toplevel_set_minimized(xdg_toplevel_);
        wl_display_flush(display_);
    }
#endif
}

void WaylandWindow::toggle_maximize() {
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_ && display_) {
        maximized_ = !maximized_;
        if (maximized_) xdg_toplevel_set_maximized(xdg_toplevel_);
        else xdg_toplevel_unset_maximized(xdg_toplevel_);
        wl_display_flush(display_);
    }
#endif
}

void WaylandWindow::start_system_move() {
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_ && seat_ && display_) {
        xdg_toplevel_move(xdg_toplevel_, seat_, last_button_serial_);
        wl_display_flush(display_);
    }
#endif
}

void WaylandWindow::show() {
    if (display_ && surface_) {
        wl_surface_commit(surface_);
        wl_display_flush(display_);
    }
}

void WaylandWindow::close() {
    // Defer Wayland proxy/display teardown to `~WaylandWindow()` so calling `close()` from inside
    // `wl_display_dispatch_pending()` or while a renderer still references `wl_egl_window`/`wl_display`
    // never causes a use-after-free.
    open_ = false;
    wake_event_loop();
}

void WaylandWindow::destroy_wayland_resources() {
    open_ = false;
    if (poll_read_prepared_ && display_) {
        wl_display_cancel_read(display_);
        poll_read_prepared_ = false;
    }
    for (auto& kv : child_subsurfaces_) {
        if (kv.second) wl_subsurface_destroy(kv.second);
        if (kv.first) wl_surface_destroy(kv.first);
    }
    child_subsurfaces_.clear();
    release_shm();
#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
    if (cursor_surface_) { wl_surface_destroy(cursor_surface_); cursor_surface_ = nullptr; }
    if (cursor_theme_)   { wl_cursor_theme_destroy(cursor_theme_); cursor_theme_ = nullptr; }
#endif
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
#ifdef PRISMAUI_HAS_WAYLAND_TABLET
    for (auto& kv : tablet_tools_) {
        if (kv.second && kv.second->cursor_surface) {
            wl_surface_destroy(kv.second->cursor_surface);
            kv.second->cursor_surface = nullptr;
        }
        if (kv.first) zwp_tablet_tool_v2_destroy(kv.first);
    }
    tablet_tools_.clear();
    for (auto* pad : tablet_pads_) {
        if (pad) zwp_tablet_pad_v2_destroy(pad);
    }
    tablet_pads_.clear();
    for (auto* tab : tablets_) {
        if (tab) zwp_tablet_v2_destroy(tab);
    }
    tablets_.clear();
    if (tablet_seat_)    { zwp_tablet_seat_v2_destroy(tablet_seat_);       tablet_seat_ = nullptr; }
    if (tablet_manager_) { zwp_tablet_manager_v2_destroy(tablet_manager_); tablet_manager_ = nullptr; }
#endif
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

void WaylandWindow::set_cursor(CursorKind kind) {
    if (cursor_ == kind) return;
    cursor_ = kind;
    apply_wayland_cursor();
#ifdef PRISMAUI_HAS_WAYLAND_TABLET
    for (auto& kv : tablet_tools_) {
        if (kv.second && kv.second->in_surface) {
            apply_tablet_tool_cursor(*kv.second);
        }
    }
#endif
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
    std::string out;
    if (!posix_detail::exec_process({"wl-paste", "--no-newline"}, {}, &out)) {
        return {};
    }
    return out;
}

void WaylandWindow::set_clipboard_text(std::string_view text) const {
    (void)posix_detail::exec_process({"wl-copy"}, text, nullptr);
}

void WaylandWindow::set_title(std::string_view title) {
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_) {
        std::string s(title);
        xdg_toplevel_set_title(xdg_toplevel_, s.c_str());
        if (display_) wl_display_flush(display_);
    }
#else
    (void)title;
#endif
}

void WaylandWindow::set_min_size(int min_dip_w, int min_dip_h) {
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_) {
        xdg_toplevel_set_min_size(xdg_toplevel_, std::max(0, min_dip_w), std::max(0, min_dip_h));
        if (display_) wl_display_flush(display_);
    }
#else
    (void)min_dip_w; (void)min_dip_h;
#endif
}

void WaylandWindow::set_max_size(int max_dip_w, int max_dip_h) {
#ifdef PRISMAUI_HAS_WAYLAND_XDG
    if (xdg_toplevel_) {
        xdg_toplevel_set_max_size(xdg_toplevel_, std::max(0, max_dip_w), std::max(0, max_dip_h));
        if (display_) wl_display_flush(display_);
    }
#else
    (void)max_dip_w; (void)max_dip_h;
#endif
}

std::optional<std::string> WaylandWindow::open_file_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_file_dialog_safe(false, opts);
}

std::vector<std::string> WaylandWindow::open_files_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_open_files_dialog_safe(opts);
}

std::optional<std::string> WaylandWindow::open_folder_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_folder_dialog_safe(opts);
}

std::optional<std::string> WaylandWindow::save_file_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_file_dialog_safe(true, opts);
}

void WaylandWindow::wake_event_loop() const {
    if (wake_pipe_[1] >= 0) {
        char b = 1;
        ssize_t ignored = ::write(wake_pipe_[1], &b, 1);
        (void)ignored;
    }
}

void WaylandWindow::collect_poll_fds(std::vector<int>& out_fds) const {
    if (display_) {
        wl_display_flush(display_);
        out_fds.push_back(wl_display_get_fd(display_));
    }
    if (wake_pipe_[0] >= 0) {
        out_fds.push_back(wake_pipe_[0]);
    }
}

bool WaylandWindow::has_pending_events() const {
    if (!display_) return false;
    return wl_display_get_error(display_) != 0;
}

bool WaylandWindow::prepare_poll() {
    if (!display_) return true;
    if (wl_display_get_error(display_) != 0) {
        open_ = false;
        return false;
    }
    if (wl_display_prepare_read(display_) != 0) {
        if (wl_display_dispatch_pending(display_) < 0) {
            open_ = false;
        }
        return false;
    }
    if (wl_display_flush(display_) < 0 && errno != EAGAIN) {
        wl_display_cancel_read(display_);
        open_ = false;
        return false;
    }
    poll_read_prepared_ = true;
    return true;
}

void WaylandWindow::finish_poll(bool fd_ready) {
    if (!display_ || !poll_read_prepared_) return;
    poll_read_prepared_ = false;
    if (fd_ready) {
        struct pollfd pfd{wl_display_get_fd(display_), POLLIN, 0};
        if (poll(&pfd, 1, 0) > 0) {
            if (pfd.revents & (POLLERR | POLLHUP)) {
                wl_display_cancel_read(display_);
                open_ = false;
                return;
            }
            if (pfd.revents & POLLIN) {
                if (wl_display_read_events(display_) < 0 || wl_display_dispatch_pending(display_) < 0) {
                    open_ = false;
                }
                return;
            }
        }
    }
    wl_display_cancel_read(display_);
}

void WaylandWindow::pump_events() {
    if (!display_) return;
    if (wl_display_get_error(display_) != 0) {
        open_ = false;
        return;
    }
    while (wl_display_prepare_read(display_) != 0) {
        if (wl_display_dispatch_pending(display_) < 0) {
            open_ = false;
            return;
        }
    }
    if (wl_display_flush(display_) < 0 && errno != EAGAIN) {
        wl_display_cancel_read(display_);
        open_ = false;
        return;
    }

    struct pollfd pfd{wl_display_get_fd(display_), POLLIN, 0};
    if (poll(&pfd, 1, 0) > 0) {
        if (pfd.revents & (POLLERR | POLLHUP)) {
            wl_display_cancel_read(display_);
            open_ = false;
            return;
        }
        if (pfd.revents & POLLIN) {
            if (wl_display_read_events(display_) < 0 || wl_display_dispatch_pending(display_) < 0) {
                open_ = false;
                return;
            }
        } else {
            wl_display_cancel_read(display_);
        }
    } else {
        wl_display_cancel_read(display_);
    }

    if (wake_pipe_[0] >= 0) {
        char buf[64];
        bool woke = false;
        while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) woke = true;
        if (woke && cbs_.on_wake) cbs_.on_wake();
    }
}

void WaylandWindow::wait_events() {
    wait_events_timeout(anim_timer_ ? 8 : -1);
}

void WaylandWindow::wait_events_timeout(int timeout_ms) {
    if (!display_) return;
    if (wl_display_get_error(display_) != 0) {
        open_ = false;
        return;
    }
    while (wl_display_prepare_read(display_) != 0) {
        if (wl_display_dispatch_pending(display_) < 0) {
            open_ = false;
            return;
        }
    }
    short wl_events = POLLIN;
    if (wl_display_flush(display_) < 0) {
        if (errno == EAGAIN) {
            wl_events |= POLLOUT;
        } else {
            wl_display_cancel_read(display_);
            open_ = false;
            return;
        }
    }

    struct pollfd fds[2]{};
    fds[0].fd = wl_display_get_fd(display_);
    fds[0].events = wl_events;
    int nfds = 1;
    if (wake_pipe_[0] >= 0) {
        fds[1].fd = wake_pipe_[0];
        fds[1].events = POLLIN;
        nfds = 2;
    }

    int ret = poll(fds, static_cast<nfds_t>(nfds), timeout_ms);
    if (ret > 0 && (fds[0].revents & (POLLERR | POLLHUP))) {
        wl_display_cancel_read(display_);
        open_ = false;
        return;
    }
    if (ret > 0 && (fds[0].revents & POLLIN)) {
        if (wl_display_read_events(display_) < 0 || wl_display_dispatch_pending(display_) < 0) {
            open_ = false;
            return;
        }
    } else {
        wl_display_cancel_read(display_);
    }

    if (nfds == 2 && (fds[1].revents & POLLIN)) {
        char buf[64];
        while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) {}
        if (cbs_.on_wake) cbs_.on_wake();
    }
}


#ifdef PRISMAUI_HAS_WAYLAND_TABLET
void WaylandWindow::ensure_tablet_seat() {
    if (tablet_manager_ && seat_ && !tablet_seat_) {
        tablet_seat_ = zwp_tablet_manager_v2_get_tablet_seat(tablet_manager_, seat_);
        if (tablet_seat_) {
            zwp_tablet_seat_v2_add_listener(tablet_seat_, &kTabletSeatListener, this);
        }
    }
}

void WaylandWindow::apply_tablet_tool_cursor(WaylandTabletToolState& ts) {
    if (!ts.tool || !ts.in_surface) return;
    if (cursor_ == CursorKind::Hidden) {
        zwp_tablet_tool_v2_set_cursor(ts.tool, ts.enter_serial, nullptr, 0, 0);
        if (display_) wl_display_flush(display_);
        return;
    }
#ifdef PRISMAUI_HAS_WAYLAND_CURSOR
    if (!shm_ || !compositor_) return;
    if (!cursor_theme_) {
        int px_size = std::max(16, static_cast<int>(std::lround(24.0f * dpi_scale_)));
        cursor_theme_ = wl_cursor_theme_load(nullptr, px_size, shm_);
    }
    if (!ts.cursor_surface) {
        // Dedicated wl_surface per tablet tool so its role never conflicts with wl_pointer's cursor_surface_.
        ts.cursor_surface = wl_compositor_create_surface(compositor_);
    }
    if (!cursor_theme_ || !ts.cursor_surface) return;
    wl_cursor* cur = wl_cursor_theme_get_cursor(cursor_theme_, cursor_kind_to_xcursor(cursor_));
    if (!cur && cursor_ != CursorKind::Default) {
        cur = wl_cursor_theme_get_cursor(cursor_theme_, "left_ptr");
    }
    if (!cur || cur->image_count == 0) return;
    wl_cursor_image* img = cur->images[0];
    wl_buffer* buf = wl_cursor_image_get_buffer(img);
    if (!buf) return;
    int32_t scale = std::max(1, static_cast<int32_t>(std::lround(dpi_scale_)));
    if (wl_surface_get_version(ts.cursor_surface) >= 3u) {
        wl_surface_set_buffer_scale(ts.cursor_surface, scale);
    }
    zwp_tablet_tool_v2_set_cursor(ts.tool, ts.enter_serial, ts.cursor_surface,
                                  static_cast<int32_t>(img->hotspot_x) / scale,
                                  static_cast<int32_t>(img->hotspot_y) / scale);
    wl_surface_attach(ts.cursor_surface, buf, 0, 0);
    wl_surface_damage(ts.cursor_surface, 0, 0, static_cast<int32_t>(img->width), static_cast<int32_t>(img->height));
    wl_surface_commit(ts.cursor_surface);
    if (display_) wl_display_flush(display_);
#endif
}

void WaylandWindow::on_tablet_added(zwp_tablet_v2* tablet) {
    if (tablet) tablets_.push_back(tablet);
}

void WaylandWindow::on_tablet_pad_added(zwp_tablet_pad_v2* pad) {
    if (pad) tablet_pads_.push_back(pad);
}

void WaylandWindow::on_tablet_tool_added(zwp_tablet_tool_v2* tool) {
    if (!tool) return;
    auto state = std::make_unique<WaylandTabletToolState>();
    state->owner = this;
    state->tool = tool;
    state->pointer_id = next_tablet_tool_id_++;
    WaylandTabletToolState* raw = state.get();
    tablet_tools_[tool] = std::move(state);
    zwp_tablet_tool_v2_add_listener(tool, &kTabletToolListener, raw);
}

void WaylandWindow::on_tablet_tool_removed(zwp_tablet_tool_v2* tool) {
    auto it = tablet_tools_.find(tool);
    if (it == tablet_tools_.end()) return;
    if (it->second && it->second->in_surface) {
        on_tablet_tool_proximity_out(*it->second);
    }
    if (it->second && it->second->cursor_surface) {
        wl_surface_destroy(it->second->cursor_surface);
        it->second->cursor_surface = nullptr;
    }
    if (it->first) zwp_tablet_tool_v2_destroy(it->first);
    tablet_tools_.erase(it);
}

void WaylandWindow::on_tablet_tool_proximity_in(WaylandTabletToolState& ts, uint32_t serial, wl_surface* surf) {
    ts.in_surface = (surf != nullptr && surf == surface_);
    if (ts.in_surface) {
        ts.enter_serial = serial;
        last_button_serial_ = serial;
        std::vector<PointerEvent> events;
        ts.coalescer.set_proximity(true, mods_, events);
        apply_tablet_tool_cursor(ts);
    }
}

void WaylandWindow::on_tablet_tool_proximity_out(WaylandTabletToolState& ts) {
    if (ts.in_surface) {
        std::vector<PointerEvent> events;
        ts.coalescer.set_proximity(false, mods_, events);
        if (cbs_.on_pointer) {
            for (auto& ev : events) cbs_.on_pointer(ev);
        }
    }
    ts.in_surface = false;
    ts.tip_down = false;
    ts.pressure = 0.0f;
    ts.dirty = false;
}

void WaylandWindow::on_tablet_tool_frame(WaylandTabletToolState& ts, uint32_t time_ms) {
    if (!ts.in_surface || !ts.dirty) {
        ts.dirty = false;
        return;
    }
    ts.dirty = false;
    last_button_serial_ = ts.enter_serial;
    if (!cbs_.on_pointer) return;

    RawTabletPacket pkt{};
    pkt.pointer_id = ts.pointer_id;
    pkt.position_dip = ts.pos;
    pkt.pressure = ts.tip_down ? ts.pressure : 0.0f;
    pkt.tangential_pressure = ts.tangential_pressure;
    pkt.tilt_x = ts.tilt_x;
    pkt.tilt_y = ts.tilt_y;
    pkt.twist = ts.twist;
    pkt.timestamp_us = static_cast<uint64_t>(time_ms) * 1000ull;
    pkt.tip_down = ts.tip_down;
    pkt.barrel_down = ts.barrel_down;
    pkt.secondary_barrel_down = ts.secondary_barrel_down;
    pkt.is_eraser = ts.is_eraser;

    std::vector<PointerEvent> events;
    ts.coalescer.process_packets(std::span<const RawTabletPacket>(&pkt, 1), mods_, events);
    for (auto& ev : events) {
        last_mouse_ = ev.sample.position;
        has_last_mouse_ = true;
        cbs_.on_pointer(ev);
    }
}
#endif

} // namespace prismaui

#endif // __linux__ && PRISMAUI_HAS_WAYLAND
