#if defined(__linux__) && defined(PRISMAUI_HAS_X11)

#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#ifdef PRISMAUI_HAS_XI2
#include <X11/extensions/XInput2.h>
#endif

#include "x11_window.h"
#include "posix_exec.h"
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef Status
#undef Status
#endif
#ifdef None
#undef None
#endif
constexpr unsigned long kX11None = 0L;
#include "prismaui/input/actions.h"

namespace prismaui {

namespace {

Modifiers x11_mods(unsigned int state) {
    Modifiers m{};
    m.shift = (state & ShiftMask) != 0;
    m.ctrl  = (state & ControlMask) != 0;
    m.alt   = (state & Mod1Mask) != 0;
    m.super = (state & Mod4Mask) != 0;
    return m;
}

uint32_t keysym_to_key_code(KeySym ks) {
    switch (ks) {
        case XK_Escape:    return key::Escape;
        case XK_Return:
        case XK_KP_Enter:  return key::Enter;
        case XK_Tab:
        case XK_ISO_Left_Tab: return key::Tab;
        case XK_space:     return key::Space;
        case XK_BackSpace: return key::Backspace;
        case XK_Delete:    return key::Delete;
        case XK_Home:      return key::Home;
        case XK_End:       return key::End;
        case XK_Left:      return key::Left;
        case XK_Up:        return key::Up;
        case XK_Right:     return key::Right;
        case XK_Down:      return key::Down;
        case XK_Page_Up:   return key::PageUp;
        case XK_Page_Down: return key::PageDown;
        case XK_Insert:    return key::Insert;
        case XK_Shift_L:
        case XK_Shift_R:   return key::Shift;
        case XK_Control_L:
        case XK_Control_R: return key::Control;
        case XK_Alt_L:
        case XK_Alt_R:     return key::Alt;
        case XK_Super_L:
        case XK_Super_R:
        case XK_Meta_L:
        case XK_Meta_R:    return key::Super;
        case XK_bracketleft:  return key::BracketLeft;
        case XK_bracketright: return key::BracketRight;
        case XK_backslash:    return key::Backslash;
        case XK_minus:        return key::Minus;
        case XK_equal:
        case XK_plus:         return key::Equal;
        case XK_comma:        return key::Comma;
        case XK_period:       return key::Period;
        case XK_slash:        return key::Slash;
        case XK_semicolon:    return key::Semicolon;
        case XK_apostrophe:   return key::Quote;
        case XK_grave:        return key::Backquote;
        default: break;
    }
    if (ks >= XK_a && ks <= XK_z) return static_cast<uint32_t>('A' + (ks - XK_a));
    if (ks >= XK_A && ks <= XK_Z) return static_cast<uint32_t>(ks);
    if (ks >= XK_0 && ks <= XK_9) return static_cast<uint32_t>(ks);
    if (ks >= XK_F1 && ks <= XK_F12) return 0x70u + static_cast<uint32_t>(ks - XK_F1);
    return 0;
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string decode_file_uri(std::string_view uri) {
    while (!uri.empty() && (uri.back() == '\r' || uri.back() == '\n' || uri.back() == ' ')) {
        uri.remove_suffix(1);
    }
    if (uri.empty() || uri[0] == '#') return {};
    if (uri.rfind("file://", 0) == 0) {
        uri.remove_prefix(7);
        if (uri.rfind("localhost/", 0) == 0) {
            uri.remove_prefix(9);
        }
    }
    std::string out;
    out.reserve(uri.size());
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size()) {
            int hi = hex_nibble(uri[i + 1]);
            int lo = hex_nibble(uri[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(uri[i]);
    }
    return out;
}


std::string encode_file_uri_list(const std::vector<std::string>& paths) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const auto& raw : paths) {
        if (raw.empty()) continue;
        out += "file://";
        if (raw.front() != '/') out.push_back('/');
        for (unsigned char c : raw) {
            const bool unreserved =
                (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                c == '-' || c == '_' || c == '.' || c == '~' || c == '/' || c == ':';
            if (unreserved) {
                out.push_back(static_cast<char>(c));
            } else {
                out.push_back('%');
                out.push_back(kHex[(c >> 4) & 0x0F]);
                out.push_back(kHex[c & 0x0F]);
            }
        }
        out += "\r\n";
    }
    return out;
}

std::vector<std::string> parse_uri_list(std::string_view data) {
    std::vector<std::string> paths;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t nl = data.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
                                    ? data.substr(pos)
                                    : data.substr(pos, nl - pos);
        std::string decoded = decode_file_uri(line);
        if (!decoded.empty()) paths.push_back(std::move(decoded));
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return paths;
}

void emit_utf8_text_events(const char* s, int len, const std::function<void(TextInputEvent&)>& cb) {
    if (!s || len <= 0 || !cb) return;
    int i = 0;
    while (i < len) {
        uint8_t b0 = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0;
        int step = 1;
        if (b0 < 0x80u) {
            cp = b0;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < len) {
            uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            if ((b1 & 0xC0u) == 0x80u) {
                cp = ((static_cast<uint32_t>(b0 & 0x1Fu)) << 6) | (b1 & 0x3Fu);
                step = 2;
            }
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < len) {
            uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
                cp = ((static_cast<uint32_t>(b0 & 0x0Fu)) << 12) |
                     ((static_cast<uint32_t>(b1 & 0x3Fu)) << 6) | (b2 & 0x3Fu);
                step = 3;
            }
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < len) {
            uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            uint8_t b3 = static_cast<uint8_t>(s[i + 3]);
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
                cp = ((static_cast<uint32_t>(b0 & 0x07u)) << 18) |
                     ((static_cast<uint32_t>(b1 & 0x3Fu)) << 12) |
                     ((static_cast<uint32_t>(b2 & 0x3Fu)) << 6) | (b3 & 0x3Fu);
                step = 4;
            }
        }
        i += step;
        if (cp >= 0x20u && cp != 0x7Fu) {
            TextInputEvent te{cp, false};
            cb(te);
        }
    }
}

} // namespace

X11Window::~X11Window() {
    if (display_) {
        if (active_xcursor_) XFreeCursor(display_, active_xcursor_);
        if (hidden_xcursor_) XFreeCursor(display_, hidden_xcursor_);
        if (xic_) { XDestroyIC(xic_); xic_ = nullptr; }
        if (xim_) { XCloseIM(xim_); xim_ = nullptr; }
        if (window_) XDestroyWindow(display_, window_);
        XCloseDisplay(display_);
        display_ = nullptr;
    }
    if (wake_pipe_[0] >= 0) ::close(wake_pipe_[0]);
    if (wake_pipe_[1] >= 0) ::close(wake_pipe_[1]);
}

void X11Window::detect_dpi() {
    dpi_scale_ = 1.0f;
    if (const char* scale_env = std::getenv("GDK_SCALE")) {
        float s = std::strtof(scale_env, nullptr);
        if (s >= 1.0f && s <= 4.0f) { dpi_scale_ = s; return; }
    }
    if (display_) {
        if (char* rms = XResourceManagerString(display_)) {
            XrmInitialize();
            if (XrmDatabase db = XrmGetStringDatabase(rms)) {
                XrmValue val{};
                char* type = nullptr;
                if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &val) && val.addr) {
                    float dpi = std::strtof(val.addr, nullptr);
                    if (dpi >= 96.0f && dpi <= 480.0f) {
                        dpi_scale_ = dpi / 96.0f;
                    }
                }
                XrmDestroyDatabase(db);
            }
        }
    }
}

bool X11Window::init_common(int dip_w, int dip_h, ::Window parent, bool embedded,
                            const std::string& title, PlatformWindowCallbacks cbs) {
    cbs_ = std::move(cbs);
    is_child_ = embedded;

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

    display_ = XOpenDisplay(nullptr);
    if (!display_) return false;
    {
        Bool detectable = False;
        XkbSetDetectableAutoRepeat(display_, True, &detectable);
    }
    detect_dpi();

    int screen = DefaultScreen(display_);
    ::Window root = embedded ? parent : RootWindow(display_, screen);
    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h * dpi_scale_)));

    XSetWindowAttributes swa{};
    swa.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask |
                     ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                     EnterWindowMask | LeaveWindowMask | FocusChangeMask |
                     PropertyChangeMask;
    swa.background_pixmap = kX11None;

    const int init_x = (!embedded && initial_pos_px_.has_value()) ? static_cast<int>(std::lround(initial_pos_px_->x)) : 0;
    const int init_y = (!embedded && initial_pos_px_.has_value()) ? static_cast<int>(std::lround(initial_pos_px_->y)) : 0;
    window_ = XCreateWindow(
        display_, root, init_x, init_y,
        static_cast<unsigned int>(phys_w_), static_cast<unsigned int>(phys_h_),
        0, CopyFromParent, InputOutput, CopyFromParent,
        CWEventMask | CWBackPixmap, &swa);
    if (!window_) return false;

    wm_delete_             = XInternAtom(display_, "WM_DELETE_WINDOW", False);
    atom_wm_protocols_     = XInternAtom(display_, "WM_PROTOCOLS", False);
    atom_clipboard_        = XInternAtom(display_, "CLIPBOARD", False);
    atom_utf8_             = XInternAtom(display_, "UTF8_STRING", False);
    atom_targets_          = XInternAtom(display_, "TARGETS", False);
    atom_clip_prop_        = XInternAtom(display_, "PRISMAUI_CLIP_DATA", False);
    atom_incr_             = XInternAtom(display_, "INCR", False);
    atom_xdnd_aware_       = XInternAtom(display_, "XdndAware", False);
    atom_xdnd_enter_       = XInternAtom(display_, "XdndEnter", False);
    atom_xdnd_position_    = XInternAtom(display_, "XdndPosition", False);
    atom_xdnd_status_      = XInternAtom(display_, "XdndStatus", False);
    atom_xdnd_drop_        = XInternAtom(display_, "XdndDrop", False);
    atom_xdnd_finished_    = XInternAtom(display_, "XdndFinished", False);
    atom_xdnd_selection_   = XInternAtom(display_, "XdndSelection", False);
    atom_xdnd_action_copy_ = XInternAtom(display_, "XdndActionCopy", False);
    atom_xdnd_action_move_ = XInternAtom(display_, "XdndActionMove", False);
    atom_xdnd_leave_       = XInternAtom(display_, "XdndLeave", False);
    atom_xdnd_type_list_   = XInternAtom(display_, "XdndTypeList", False);
    atom_uri_list_         = XInternAtom(display_, "text/uri-list", False);
    atom_xdnd_prop_        = XInternAtom(display_, "PRISMAUI_XDND_DATA", False);

    // Build 1x1 blank invisible cursor for CursorKind::Hidden
    {
        char zero_bits = 0;
        Pixmap blank = XCreateBitmapFromData(display_, window_, &zero_bits, 1, 1);
        if (blank != kX11None) {
            XColor dummy{};
            hidden_xcursor_ = XCreatePixmapCursor(display_, blank, blank, &dummy, &dummy, 0, 0);
            XFreePixmap(display_, blank);
        }
    }

    if (!embedded) {
        XSetWMProtocols(display_, window_, &wm_delete_, 1);
        XStoreName(display_, window_, title.c_str());
        Atom net_wm_name = XInternAtom(display_, "_NET_WM_NAME", False);
        XChangeProperty(display_, window_, net_wm_name, atom_utf8_, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(title.c_str()),
                        static_cast<int>(title.size()));

        if (decorations_ == WindowDecorations::ClientSide || kind_ == WindowKind::PopUp) {
            struct MotifHints {
                unsigned long flags;
                unsigned long functions;
                unsigned long decorations;
                long input_mode;
                unsigned long status;
            } hints{2UL, 0UL, 0UL, 0L, 0UL};
            Atom motif = XInternAtom(display_, "_MOTIF_WM_HINTS", False);
            XChangeProperty(display_, window_, motif, motif, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(&hints), 5);
        }
        if (kind_ == WindowKind::FloatingUtility) {
            Atom wm_type = XInternAtom(display_, "_NET_WM_WINDOW_TYPE", False);
            Atom util_type = XInternAtom(display_, "_NET_WM_WINDOW_TYPE_UTILITY", False);
            XChangeProperty(display_, window_, wm_type, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(&util_type), 1);
        }
        if (owner_xid_ != 0) {
            XSetTransientForHint(display_, window_, owner_xid_);
        }
        if (initial_pos_px_.has_value()) {
            XSizeHints sh{};
            sh.flags = USPosition;
            sh.x = init_x;
            sh.y = init_y;
            XSetWMNormalHints(display_, window_, &sh);
        }
        if (always_on_top_) {
            Atom wm_state = XInternAtom(display_, "_NET_WM_STATE", False);
            Atom above = XInternAtom(display_, "_NET_WM_STATE_ABOVE", False);
            XChangeProperty(display_, window_, wm_state, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(&above), 1);
        }
    }

    // Advertise XDND v5 support
    unsigned long xdnd_ver = 5;
    XChangeProperty(display_, window_, atom_xdnd_aware_, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&xdnd_ver), 1);

    init_xinput2();
    XSetLocaleModifiers("");
    xim_ = XOpenIM(display_, nullptr, nullptr, nullptr);
    if (xim_) {
        xic_ = XCreateIC(xim_, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                         XNClientWindow, window_, XNFocusWindow, window_, nullptr);
    }

    open_ = true;
    return true;
}

void X11Window::configure_window_style(WindowDecorations decorations, WindowKind kind, bool always_on_top) {
    decorations_ = decorations;
    kind_ = kind;
    always_on_top_ = always_on_top;
}

void X11Window::configure_window_placement(std::optional<Vec2> initial_pos_px, void* owner_native_handle) {
    initial_pos_px_ = initial_pos_px;
    owner_xid_ = static_cast<::Window>(reinterpret_cast<uintptr_t>(owner_native_handle));
}

Rect X11Window::outer_bounds_px() const {
    if (!display_ || !window_) {
        return {0.0f, 0.0f, static_cast<float>(phys_w_), static_cast<float>(phys_h_)};
    }
    int rx = 0, ry = 0;
    ::Window child_ret = 0;
    XTranslateCoordinates(display_, window_, DefaultRootWindow(display_), 0, 0, &rx, &ry, &child_ret);
    return {static_cast<float>(rx), static_cast<float>(ry),
            static_cast<float>(phys_w_), static_cast<float>(phys_h_)};
}

void X11Window::set_outer_position_px(int screen_x, int screen_y) {
    if (!display_ || !window_) return;
    XMoveWindow(display_, window_, screen_x, screen_y);
    XFlush(display_);
}

void X11Window::bring_to_front() {
    if (!display_ || !window_) return;
    XRaiseWindow(display_, window_);
    XFlush(display_);
}

void* X11Window::create_child_viewport_surface(Rect bounds_dip) {
    if (!display_ || !window_) return nullptr;
    const int x = static_cast<int>(std::lround(bounds_dip.x * dpi_scale_));
    const int y = static_cast<int>(std::lround(bounds_dip.y * dpi_scale_));
    const unsigned int w = static_cast<unsigned int>(std::max(1, static_cast<int>(std::lround(bounds_dip.w * dpi_scale_))));
    const unsigned int h = static_cast<unsigned int>(std::max(1, static_cast<int>(std::lround(bounds_dip.h * dpi_scale_))));
    ::Window child = XCreateSimpleWindow(display_, window_, x, y, w, h, 0, 0, 0);
    if (!child) return nullptr;
    XMapWindow(display_, child);
    XFlush(display_);
    return reinterpret_cast<void*>(static_cast<uintptr_t>(child));
}

void X11Window::update_child_viewport_surface(void* child_handle, Rect bounds_dip, bool visible) {
    if (!display_ || !child_handle) return;
    const ::Window child = static_cast<::Window>(reinterpret_cast<uintptr_t>(child_handle));
    if (!visible) {
        XUnmapWindow(display_, child);
        XFlush(display_);
        return;
    }
    const int x = static_cast<int>(std::lround(bounds_dip.x * dpi_scale_));
    const int y = static_cast<int>(std::lround(bounds_dip.y * dpi_scale_));
    const unsigned int w = static_cast<unsigned int>(std::max(1, static_cast<int>(std::lround(bounds_dip.w * dpi_scale_))));
    const unsigned int h = static_cast<unsigned int>(std::max(1, static_cast<int>(std::lround(bounds_dip.h * dpi_scale_))));
    XMoveResizeWindow(display_, child, x, y, w, h);
    XMapWindow(display_, child);
    XFlush(display_);
}

void X11Window::destroy_child_viewport_surface(void* child_handle) {
    if (!display_ || !child_handle) return;
    const ::Window child = static_cast<::Window>(reinterpret_cast<uintptr_t>(child_handle));
    XDestroyWindow(display_, child);
    XFlush(display_);
}

bool X11Window::create_toplevel(const std::string& title, int dip_w, int dip_h, PlatformWindowCallbacks cbs) {
    return init_common(dip_w, dip_h, 0, false, title, std::move(cbs));
}

bool X11Window::create_embedded(void* native_parent, int dip_w, int dip_h, PlatformWindowCallbacks cbs) {
    ::Window parent = static_cast<::Window>(reinterpret_cast<uintptr_t>(native_parent));
    if (!parent) return false;
    bool ok = init_common(dip_w, dip_h, parent, true, "", std::move(cbs));
    if (ok) show();
    return ok;
}

void X11Window::set_bounds(int dip_w, int dip_h) {
    if (!display_ || !window_) return;
    phys_w_ = std::max(1, static_cast<int>(std::lround(dip_w * dpi_scale_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(dip_h * dpi_scale_)));
    XResizeWindow(display_, window_, static_cast<unsigned int>(phys_w_), static_cast<unsigned int>(phys_h_));
    XFlush(display_);
}

void X11Window::show() {
    if (display_ && window_) {
        XMapWindow(display_, window_);
        XFlush(display_);
    }
}

void X11Window::close() {
    open_ = false;
    wake_event_loop();
}

void X11Window::set_title(std::string_view title) {
    if (!display_ || !window_ || is_child_) return;
    std::string s(title);
    XStoreName(display_, window_, s.c_str());
    Atom net_wm_name = XInternAtom(display_, "_NET_WM_NAME", False);
    XChangeProperty(display_, window_, net_wm_name, atom_utf8_, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(s.data()), static_cast<int>(s.size()));
    XFlush(display_);
}

void X11Window::set_min_size(int min_dip_w, int min_dip_h) {
    min_dip_w_ = std::max(0, min_dip_w);
    min_dip_h_ = std::max(0, min_dip_h);
    if (!display_ || !window_ || is_child_) return;
    XSizeHints* hints = XAllocSizeHints();
    if (!hints) return;
    hints->flags = 0;
    if (min_dip_w_ > 0 || min_dip_h_ > 0) {
        hints->flags |= PMinSize;
        hints->min_width = std::max(1, static_cast<int>(std::lround(min_dip_w_ * dpi_scale_)));
        hints->min_height = std::max(1, static_cast<int>(std::lround(min_dip_h_ * dpi_scale_)));
    }
    if (max_dip_w_ > 0 || max_dip_h_ > 0) {
        hints->flags |= PMaxSize;
        hints->max_width = max_dip_w_ > 0 ? static_cast<int>(std::lround(max_dip_w_ * dpi_scale_)) : 32767;
        hints->max_height = max_dip_h_ > 0 ? static_cast<int>(std::lround(max_dip_h_ * dpi_scale_)) : 32767;
    }
    XSetWMNormalHints(display_, window_, hints);
    XFree(hints);
    XFlush(display_);
}

void X11Window::set_max_size(int max_dip_w, int max_dip_h) {
    max_dip_w_ = std::max(0, max_dip_w);
    max_dip_h_ = std::max(0, max_dip_h);
    set_min_size(min_dip_w_, min_dip_h_);
}

bool X11Window::is_maximized() const {
    if (!display_ || !window_ || is_child_) return false;
    Atom net_state = XInternAtom(display_, "_NET_WM_STATE", False);
    Atom max_h = XInternAtom(display_, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
    Atom max_v = XInternAtom(display_, "_NET_WM_STATE_MAXIMIZED_VERT", False);
    Atom actual_type = kX11None;
    int actual_fmt = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char* data = nullptr;
    bool has_h = false, has_v = false;
    if (XGetWindowProperty(display_, window_, net_state, 0, 64, False, XA_ATOM,
                           &actual_type, &actual_fmt, &nitems, &bytes_after, &data) == Success && data) {
        auto* atoms = reinterpret_cast<Atom*>(data);
        for (unsigned long i = 0; i < nitems; ++i) {
            if (atoms[i] == max_h) has_h = true;
            if (atoms[i] == max_v) has_v = true;
        }
        XFree(data);
    }
    return has_h && has_v;
}

void X11Window::set_window_icon_rgba8(int width, int height, const uint8_t* rgba8) {
    if (!display_ || !window_ || is_child_ || !rgba8 || width <= 0 || height <= 0) return;
    // EWMH _NET_WM_ICON expects an array of `unsigned long`: [width, height, ARGB32...]
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<unsigned long> icon_data(2u + count);
    icon_data[0] = static_cast<unsigned long>(width);
    icon_data[1] = static_cast<unsigned long>(height);
    for (size_t i = 0; i < count; ++i) {
        unsigned long r = rgba8[i * 4 + 0];
        unsigned long g = rgba8[i * 4 + 1];
        unsigned long b = rgba8[i * 4 + 2];
        unsigned long a = rgba8[i * 4 + 3];
        icon_data[2u + i] = (a << 24) | (r << 16) | (g << 8) | b;
    }
    Atom net_icon = XInternAtom(display_, "_NET_WM_ICON", False);
    XChangeProperty(display_, window_, net_icon, XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(icon_data.data()),
                    static_cast<int>(icon_data.size()));
    XFlush(display_);
}

void X11Window::minimize() {
    if (display_ && window_ && !is_child_) {
        XIconifyWindow(display_, window_, DefaultScreen(display_));
        XFlush(display_);
    }
}

void X11Window::toggle_maximize() {
    if (!display_ || !window_ || is_child_) return;
    XEvent xev{};
    xev.xclient.type = ClientMessage;
    xev.xclient.serial = 0;
    xev.xclient.send_event = True;
    xev.xclient.display = display_;
    xev.xclient.window = window_;
    xev.xclient.message_type = XInternAtom(display_, "_NET_WM_STATE", False);
    xev.xclient.format = 32;
    xev.xclient.data.l[0] = 2; // _NET_WM_STATE_TOGGLE
    xev.xclient.data.l[1] = static_cast<long>(XInternAtom(display_, "_NET_WM_STATE_MAXIMIZED_HORZ", False));
    xev.xclient.data.l[2] = static_cast<long>(XInternAtom(display_, "_NET_WM_STATE_MAXIMIZED_VERT", False));
    xev.xclient.data.l[3] = 1;
    XSendEvent(display_, DefaultRootWindow(display_), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &xev);
    XFlush(display_);
}

void X11Window::start_system_move() {
    if (!display_ || !window_ || is_child_) return;
    ::Window root_ret = 0, child_ret = 0;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    XQueryPointer(display_, window_, &root_ret, &child_ret, &rx, &ry, &wx, &wy, &mask);
    XUngrabPointer(display_, CurrentTime);

    XEvent xev{};
    xev.xclient.type = ClientMessage;
    xev.xclient.display = display_;
    xev.xclient.window = window_;
    xev.xclient.message_type = XInternAtom(display_, "_NET_WM_MOVERESIZE", False);
    xev.xclient.format = 32;
    xev.xclient.data.l[0] = rx;
    xev.xclient.data.l[1] = ry;
    xev.xclient.data.l[2] = 8; // _NET_WM_MOVERESIZE_MOVE
    xev.xclient.data.l[3] = Button1;
    xev.xclient.data.l[4] = 1;
    XSendEvent(display_, DefaultRootWindow(display_), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &xev);
    XFlush(display_);
}

void X11Window::set_pointer_lock(bool locked) {
    if (pointer_locked_ == locked) return;
    pointer_locked_ = locked;
    if (!display_ || !window_) return;
    if (locked) {
        pointer_lock_anchor_x_ = static_cast<int>(std::lround(last_mouse_.x * dpi_scale_));
        pointer_lock_anchor_y_ = static_cast<int>(std::lround(last_mouse_.y * dpi_scale_));
        if (hidden_xcursor_) XDefineCursor(display_, window_, hidden_xcursor_);
        XGrabPointer(display_, window_, False,
                     ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, window_, hidden_xcursor_, CurrentTime);
    } else {
        XUngrabPointer(display_, CurrentTime);
        CursorKind restore = cursor_;
        cursor_ = static_cast<CursorKind>(255);
        set_cursor(restore);
    }
    XFlush(display_);
}

std::vector<MonitorInfo> X11Window::monitors() const {
    if (!display_) return PlatformWindow::monitors();
    int scr = DefaultScreen(display_);
    MonitorInfo m{};
    m.name = "X11 Screen " + std::to_string(scr);
    m.bounds_px = {0.0f, 0.0f,
                   static_cast<float>(DisplayWidth(display_, scr)),
                   static_cast<float>(DisplayHeight(display_, scr))};
    m.work_area_px = m.bounds_px;
    m.dpi_scale = dpi_scale_;
    m.is_primary = true;
    return {m};
}

void X11Window::set_cursor(CursorKind kind) {
    if (!display_ || !window_ || cursor_ == kind) return;
    cursor_ = kind;
    if (active_xcursor_) {
        XFreeCursor(display_, active_xcursor_);
        active_xcursor_ = 0;
    }
    if (kind == CursorKind::Hidden) {
        if (hidden_xcursor_) {
            XDefineCursor(display_, window_, hidden_xcursor_);
            XFlush(display_);
        }
        return;
    }
    unsigned int shape = XC_left_ptr;
    switch (kind) {
        case CursorKind::Hand:      shape = XC_hand2; break;
        case CursorKind::IBeam:     shape = XC_xterm; break;
        case CursorKind::ResizeEW:  shape = XC_sb_h_double_arrow; break;
        case CursorKind::ResizeNS:  shape = XC_sb_v_double_arrow; break;
        case CursorKind::Crosshair: shape = XC_crosshair; break;
        default:                    shape = XC_left_ptr; break;
    }
    active_xcursor_ = XCreateFontCursor(display_, shape);
    XDefineCursor(display_, window_, active_xcursor_);
    XFlush(display_);
}

void X11Window::set_capture(bool capture) {
    if (!display_ || !window_ || captured_ == capture) return;
    captured_ = capture;
    if (capture) {
        ::Cursor cur = (cursor_ == CursorKind::Hidden && hidden_xcursor_) ? hidden_xcursor_ : active_xcursor_;
        XGrabPointer(display_, window_, False,
                     ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, kX11None, cur, CurrentTime);
    } else {
        XUngrabPointer(display_, CurrentTime);
    }
    XFlush(display_);
}

void X11Window::set_text_input_rect(Rect cursor_dip) {
    ime_cursor_rect_ = cursor_dip;
    if (!display_ || !xic_) return;
    XPoint spot{};
    spot.x = static_cast<short>(std::clamp<long>(std::lround(cursor_dip.x * dpi_scale_), -32767, 32767));
    spot.y = static_cast<short>(std::clamp<long>(std::lround((cursor_dip.y + cursor_dip.h) * dpi_scale_), -32767, 32767));
    XVaNestedList attr = XVaCreateNestedList(0, XNSpotLocation, &spot, nullptr);
    if (attr) {
        XSetICValues(xic_, XNPreeditAttributes, attr, nullptr);
        XFree(attr);
    }
}

void X11Window::invalidate() {
    wake_event_loop();
}

void X11Window::set_animation_timer(bool active) {
    anim_timer_ = active;
}

WindowAppearance X11Window::appearance() const {
    if (const char* theme = std::getenv("GTK_THEME")) {
        std::string s(theme);
        if (s.find("light") != std::string::npos || s.find("Light") != std::string::npos) {
            return WindowAppearance::Light;
        }
    }
    return WindowAppearance::Dark;
}

std::string X11Window::read_selection_property(::Window win, Atom prop) const {
    if (!display_ || prop == kX11None) return {};
    Atom actual_type = kX11None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned long bytes_after = 0;
    unsigned char* data = nullptr;
    std::string out;

    if (XGetWindowProperty(display_, win, prop, 0, 1024 * 1024, True, AnyPropertyType,
                           &actual_type, &actual_format, &nitems, &bytes_after, &data) == Success && data) {
        if (actual_type != atom_incr_ && actual_format == 8 && nitems > 0) {
            out.assign(reinterpret_cast<const char*>(data), static_cast<size_t>(nitems));
        }
        XFree(data);
    }
    return out;
}

std::string X11Window::clipboard_text() const {
    if (!display_ || !window_) return owned_clipboard_;
    ::Window owner = XGetSelectionOwner(display_, atom_clipboard_);
    if (owner == kX11None) return {};
    if (owner == window_) return owned_clipboard_;

    auto try_target = [&](Atom target) -> std::optional<std::string> {
        XDeleteProperty(display_, window_, atom_clip_prop_);
        XConvertSelection(display_, atom_clipboard_, target, atom_clip_prop_, window_, CurrentTime);
        XFlush(display_);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
        XEvent ev{};
        while (std::chrono::steady_clock::now() < deadline) {
            if (XCheckTypedWindowEvent(display_, window_, SelectionNotify, &ev)) {
                if (ev.xselection.property == kX11None) return std::nullopt;
                return read_selection_property(window_, ev.xselection.property);
            }
            struct pollfd pfd{ConnectionNumber(display_), POLLIN, 0};
            poll(&pfd, 1, 10);
        }
        return std::nullopt;
    };

    if (auto utf8 = try_target(atom_utf8_)) return *utf8;
    if (auto latin = try_target(XA_STRING)) return *latin;
    return owned_clipboard_;
}

void X11Window::set_clipboard_text(std::string_view text) const {
    owned_clipboard_ = std::string(text);
    if (display_ && window_) {
        XSetSelectionOwner(display_, atom_clipboard_, window_, CurrentTime);
        XFlush(display_);
    }
}

std::optional<std::string> X11Window::open_file_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_file_dialog_safe(false, opts);
}

std::vector<std::string> X11Window::open_files_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_open_files_dialog_safe(opts);
}

std::optional<std::string> X11Window::open_folder_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_folder_dialog_safe(opts);
}

std::optional<std::string> X11Window::save_file_dialog(const FileDialogOptions& opts) const {
    return posix_detail::run_file_dialog_safe(true, opts);
}

ExternalDragResult X11Window::start_external_file_drag(const FileDragOptions& drag) {
    if (!display_ || !window_ || !drag.valid()) return ExternalDragResult::Cancelled;
    owned_xdnd_uri_list_ = encode_file_uri_list(drag.paths);
    if (owned_xdnd_uri_list_.empty()) return ExternalDragResult::Cancelled;

    XChangeProperty(display_, window_, atom_xdnd_type_list_, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&atom_uri_list_), 1);
    XSetSelectionOwner(display_, atom_xdnd_selection_, window_, CurrentTime);
    XFlush(display_);

    ::Window root_ret = 0, child_ret = 0;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(display_, DefaultRootWindow(display_), &root_ret, &child_ret, &rx, &ry, &wx, &wy, &mask) ||
        (mask & Button1Mask) == 0) {
        return ExternalDragResult::Cancelled;
    }

    if (XGrabPointer(display_, window_, False,
                     ButtonMotionMask | PointerMotionMask | ButtonReleaseMask,
                     GrabModeAsync, GrabModeAsync, kX11None, kX11None, CurrentTime) != GrabSuccess) {
        return ExternalDragResult::Cancelled;
    }

    auto find_xdnd_target = [&](int root_x, int root_y) -> ::Window {
        ::Window cur = DefaultRootWindow(display_);
        int cx = root_x, cy = root_y;
        for (int depth = 0; depth < 16; ++depth) {
            ::Window child = 0;
            int dx = 0, dy = 0;
            if (!XTranslateCoordinates(display_, cur, cur, cx, cy, &dx, &dy, &child) || child == 0) {
                break;
            }
            if (child == window_) return 0;
            Atom actual_type = 0;
            int actual_fmt = 0;
            unsigned long nitems = 0, bytes_after = 0;
            unsigned char* prop = nullptr;
            if (XGetWindowProperty(display_, child, atom_xdnd_aware_, 0, 1, False, AnyPropertyType,
                                   &actual_type, &actual_fmt, &nitems, &bytes_after, &prop) == Success && prop) {
                XFree(prop);
                if (nitems >= 1) return child;
            }
            XTranslateCoordinates(display_, cur, child, cx, cy, &cx, &cy, &child_ret);
            cur = child;
        }
        return 0;
    };

    const Atom desired_action = drag.allow_move ? atom_xdnd_action_move_ : atom_xdnd_action_copy_;
    ::Window current_target = 0;
    bool target_accepted = false;
    Atom accepted_action = 0;
    bool dropped = false;
    bool running = true;

    auto send_leave = [&](::Window tgt) {
        if (!tgt) return;
        XEvent lv{};
        lv.xclient.type = ClientMessage;
        lv.xclient.window = tgt;
        lv.xclient.message_type = atom_xdnd_leave_;
        lv.xclient.format = 32;
        lv.xclient.data.l[0] = static_cast<long>(window_);
        XSendEvent(display_, tgt, False, NoEventMask, &lv);
    };

    while (running) {
        XEvent ev{};
        XNextEvent(display_, &ev);
        if (ev.type == SelectionRequest) {
            handle_event(ev);
            continue;
        }
        if (ev.type == ClientMessage && ev.xclient.message_type == atom_xdnd_status_) {
            if (static_cast<::Window>(ev.xclient.data.l[0]) == current_target) {
                target_accepted = (ev.xclient.data.l[1] & 1L) != 0;
                accepted_action = static_cast<Atom>(ev.xclient.data.l[4]);
            }
            continue;
        }
        if (ev.type == KeyPress) {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            if (ks == XK_Escape) {
                send_leave(current_target);
                running = false;
            }
            continue;
        }
        if (ev.type == MotionNotify) {
            ::Window tgt = find_xdnd_target(ev.xmotion.x_root, ev.xmotion.y_root);
            if (tgt != current_target) {
                send_leave(current_target);
                current_target = tgt;
                target_accepted = false;
                accepted_action = 0;
                if (current_target) {
                    XEvent ent{};
                    ent.xclient.type = ClientMessage;
                    ent.xclient.window = current_target;
                    ent.xclient.message_type = atom_xdnd_enter_;
                    ent.xclient.format = 32;
                    ent.xclient.data.l[0] = static_cast<long>(window_);
                    ent.xclient.data.l[1] = (5L << 24);
                    ent.xclient.data.l[2] = static_cast<long>(atom_uri_list_);
                    XSendEvent(display_, current_target, False, NoEventMask, &ent);
                }
            }
            if (current_target) {
                XEvent pos{};
                pos.xclient.type = ClientMessage;
                pos.xclient.window = current_target;
                pos.xclient.message_type = atom_xdnd_position_;
                pos.xclient.format = 32;
                pos.xclient.data.l[0] = static_cast<long>(window_);
                pos.xclient.data.l[2] = (static_cast<long>(ev.xmotion.x_root) << 16) |
                                        (static_cast<long>(ev.xmotion.y_root) & 0xFFFFL);
                pos.xclient.data.l[3] = static_cast<long>(ev.xmotion.time);
                pos.xclient.data.l[4] = static_cast<long>(desired_action);
                XSendEvent(display_, current_target, False, NoEventMask, &pos);
            }
            XFlush(display_);
            continue;
        }
        if (ev.type == ButtonRelease && ev.xbutton.button == Button1) {
            if (current_target && target_accepted) {
                XEvent drp{};
                drp.xclient.type = ClientMessage;
                drp.xclient.window = current_target;
                drp.xclient.message_type = atom_xdnd_drop_;
                drp.xclient.format = 32;
                drp.xclient.data.l[0] = static_cast<long>(window_);
                drp.xclient.data.l[2] = static_cast<long>(ev.xbutton.time);
                XSendEvent(display_, current_target, False, NoEventMask, &drp);
                dropped = true;
            } else {
                send_leave(current_target);
            }
            running = false;
        }
    }

    XUngrabPointer(display_, CurrentTime);
    XFlush(display_);

    if (dropped) {
        return (accepted_action == atom_xdnd_action_move_) ? ExternalDragResult::Moved : ExternalDragResult::Copied;
    }
    return ExternalDragResult::Cancelled;
}

void X11Window::wake_event_loop() const {
    if (wake_pipe_[1] >= 0) {
        char b = 1;
        (void)::write(wake_pipe_[1], &b, 1);
    }
}

void X11Window::collect_poll_fds(std::vector<int>& out_fds) const {
    if (display_) {
        XFlush(display_);
        out_fds.push_back(ConnectionNumber(display_));
    }
    if (wake_pipe_[0] >= 0) {
        out_fds.push_back(wake_pipe_[0]);
    }
}

bool X11Window::has_pending_events() const {
    return display_ != nullptr && XPending(display_) > 0;
}

void X11Window::pump_events() {
    if (!display_) return;
    if (wake_pipe_[0] >= 0) {
        char buf[64];
        bool woke = false;
        while (::read(wake_pipe_[0], buf, sizeof(buf)) > 0) woke = true;
        if (woke && cbs_.on_wake) cbs_.on_wake();
    }
    while (XPending(display_) > 0) {
        XEvent ev{};
        XNextEvent(display_, &ev);
        handle_event(ev);
    }
}

void X11Window::wait_events() {
    wait_events_timeout(anim_timer_ ? 8 : -1);
}

void X11Window::wait_events_timeout(int timeout_ms) {
    if (!display_) return;
    if (XPending(display_) > 0) return;
    struct pollfd fds[2]{};
    fds[0].fd = ConnectionNumber(display_);
    fds[0].events = POLLIN;
    int nfds = 1;
    if (wake_pipe_[0] >= 0) {
        fds[1].fd = wake_pipe_[0];
        fds[1].events = POLLIN;
        nfds = 2;
    }
    int ret = poll(fds, static_cast<nfds_t>(nfds), timeout_ms);
    if (ret > 0 && (fds[0].revents & (POLLERR | POLLHUP))) {
        open_ = false;
    }
}

void X11Window::init_xinput2() {
#ifdef PRISMAUI_HAS_XI2
    if (!display_ || !window_) return;
    int event = 0, error = 0;
    if (!XQueryExtension(display_, "XInputExtension", &xi_opcode_, &event, &error)) {
        xi_opcode_ = -1;
        return;
    }
    int major = 2, minor = 2;
    if (XIQueryVersion(display_, &major, &minor) != Success || major < 2) {
        xi_opcode_ = -1;
        return;
    }

    scan_xi2_devices();

    // Per XInput 2.x spec, XI_HierarchyChanged may ONLY be selected on RootWindow with XIAllDevices;
    // selecting it on a client window with XIAllMasterDevices raises an unconditional BadValue error.
    unsigned char mask_bytes[XIMaskLen(XI_LASTEVENT)] = {};
    XISetMask(mask_bytes, XI_ButtonPress);
    XISetMask(mask_bytes, XI_ButtonRelease);
    XISetMask(mask_bytes, XI_Motion);
#ifdef XI_TouchBegin
    if (minor >= 2) {
        XISetMask(mask_bytes, XI_TouchBegin);
        XISetMask(mask_bytes, XI_TouchUpdate);
        XISetMask(mask_bytes, XI_TouchEnd);
    }
#endif
    XIEventMask evmask{};
    evmask.deviceid = XIAllMasterDevices;
    evmask.mask_len = sizeof(mask_bytes);
    evmask.mask = mask_bytes;
    XISelectEvents(display_, window_, &evmask, 1);

    unsigned char root_mask_bytes[XIMaskLen(XI_LASTEVENT)] = {};
    XISetMask(root_mask_bytes, XI_HierarchyChanged);
    XIEventMask root_mask{};
    root_mask.deviceid = XIAllDevices;
    root_mask.mask_len = sizeof(root_mask_bytes);
    root_mask.mask = root_mask_bytes;
    XISelectEvents(display_, DefaultRootWindow(display_), &root_mask, 1);

    XSelectInput(display_, window_,
                 ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask |
                 EnterWindowMask | LeaveWindowMask | FocusChangeMask | PropertyChangeMask);
    xi2_active_ = true;
#endif
}

void X11Window::scan_xi2_devices() {
#ifdef PRISMAUI_HAS_XI2
    if (!display_) return;
    xi_devices_.clear();

    auto to_lower = [](const char* s) {
        std::string out;
        if (!s) return out;
        while (*s) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*s++))));
        }
        return out;
    };

    int count = 0;
    XIDeviceInfo* devs = XIQueryDevice(display_, XIAllDevices, &count);
    if (!devs) return;

    for (int i = 0; i < count; ++i) {
        const XIDeviceInfo& d = devs[i];
        if (d.use != XISlavePointer && d.use != XIFloatingSlave) continue;

        XiDeviceInfo info{};
        std::string lname = to_lower(d.name);
        if (lname.find("eraser") != std::string::npos) {
            info.type = PointerType::Eraser;
        } else if (lname.find("stylus") != std::string::npos || lname.find("pen") != std::string::npos) {
            info.type = PointerType::Pen;
        }

        for (int c = 0; c < d.num_classes; ++c) {
            const XIAnyClassInfo* cls = d.classes[c];
#ifdef XITouchClass
            if (cls->type == XITouchClass) {
                if (info.type == PointerType::Mouse) info.type = PointerType::Touch;
            }
#endif
            if (cls->type == XIValuatorClass) {
                const auto* v = reinterpret_cast<const XIValuatorClassInfo*>(cls);
                if (v->label == kX11None) continue;
                char* aname = XGetAtomName(display_, v->label);
                if (!aname) continue;
                std::string la = to_lower(aname);
                XFree(aname);

                if (la.find("pressure") != std::string::npos) {
                    info.pressure_axis = v->number;
                    info.pressure_min = v->min;
                    info.pressure_max = (v->max > v->min) ? v->max : (v->min + 1.0);
                    info.last_pressure = static_cast<float>(std::clamp(
                        (v->value - info.pressure_min) / (info.pressure_max - info.pressure_min), 0.0, 1.0));
                    if (info.type == PointerType::Mouse) info.type = PointerType::Pen;
                } else if (la.find("wheel") != std::string::npos || la.find("slider") != std::string::npos) {
                    info.tangential_axis = v->number;
                    info.tangential_min = v->min;
                    info.tangential_max = (v->max > v->min) ? v->max : (v->min + 1.0);
                } else if (la.find("tilt x") != std::string::npos) {
                    info.tilt_x_axis = v->number;
                    info.tilt_x_min = v->min;
                    info.tilt_x_max = (v->max > v->min) ? v->max : (v->min + 60.0);
                    info.last_tilt_x = normalize_symmetric_tilt_deg(v->value, info.tilt_x_min, info.tilt_x_max);
                } else if (la.find("tilt y") != std::string::npos) {
                    info.tilt_y_axis = v->number;
                    info.tilt_y_min = v->min;
                    info.tilt_y_max = (v->max > v->min) ? v->max : (v->min + 60.0);
                    info.last_tilt_y = normalize_symmetric_tilt_deg(v->value, info.tilt_y_min, info.tilt_y_max);
                } else if (la.find("rotation") != std::string::npos || la.find("twist") != std::string::npos) {
                    info.twist_axis = v->number;
                    info.twist_min = v->min;
                    info.twist_max = (v->max > v->min) ? v->max : (v->min + 360.0);
                    double norm = (v->value - info.twist_min) / (info.twist_max - info.twist_min);
                    info.last_twist = static_cast<float>(std::clamp(norm * 360.0, 0.0, 360.0));
                }
            }
        }
        xi_devices_[d.deviceid] = info;
    }
    XIFreeDeviceInfo(devs);
#endif
}

void X11Window::handle_xi2_event(const void* cookie_data, int evtype) {
#ifdef PRISMAUI_HAS_XI2
    if (evtype == XI_HierarchyChanged) {
        scan_xi2_devices();
        return;
    }

    const auto* xie = static_cast<const XIDeviceEvent*>(cookie_data);
    if (!xie) return;

    Vec2 pos{static_cast<float>(xie->event_x) / dpi_scale_,
             static_cast<float>(xie->event_y) / dpi_scale_};
    Modifiers mods = x11_mods(static_cast<unsigned int>(xie->mods.effective));

#ifdef XI_TouchBegin
    if (evtype == XI_TouchBegin || evtype == XI_TouchUpdate || evtype == XI_TouchEnd) {
        if (!cbs_.on_pointer) return;
        PointerEvent pe{};
        pe.pointer_id = static_cast<uint32_t>(xie->detail);
        pe.pointer_type = PointerType::Touch;
        pe.action = (evtype == XI_TouchBegin) ? PointerAction::Down
                  : (evtype == XI_TouchEnd) ? PointerAction::Up : PointerAction::Move;
        pe.is_primary = true;
        if (evtype != XI_TouchEnd) pe.buttons_mask |= pointer_buttons::Left;
        pe.sample.position = pos;
        pe.sample.pressure = (evtype == XI_TouchEnd) ? 0.0f : 1.0f;
        pe.sample.timestamp_us = static_cast<uint64_t>(xie->time) * 1000ull;
        pe.coalesced.push_back(pe.sample);
        pe.mods = mods;
        last_mouse_ = pos;
        has_last_mouse_ = true;
        cbs_.on_pointer(pe);
        return;
    }
#endif

    auto dev_it = xi_devices_.find(xie->sourceid);
    const bool is_stylus = (dev_it != xi_devices_.end() &&
                            (dev_it->second.type == PointerType::Pen || dev_it->second.type == PointerType::Eraser));

    if (is_stylus && cbs_.on_pointer) {
        XiDeviceInfo& dev = dev_it->second;
        // Ignore legacy X11 wheel pseudo-buttons (4..7) on stylus devices so they don't emit false Down/Up strokes.
        if ((evtype == XI_ButtonPress || evtype == XI_ButtonRelease) &&
            xie->detail >= 4 && xie->detail <= 7) {
            return;
        }

        PointerEvent pe{};
        pe.pointer_id = static_cast<uint32_t>(xie->sourceid);
        pe.pointer_type = dev.type;
        pe.action = (evtype == XI_ButtonPress) ? PointerAction::Down
                  : (evtype == XI_ButtonRelease) ? PointerAction::Up : PointerAction::Move;
        pe.is_primary = true;
        pe.mods = mods;
        pe.button = (xie->detail == 3) ? MouseButton::Right
                  : (xie->detail == 2) ? MouseButton::Middle : MouseButton::Left;

        // X11 XI2 `buttons.mask` reflects state PRIOR to the current press/release event.
        if (xie->buttons.mask_len > 0) {
            if (XIMaskIsSet(xie->buttons.mask, 1)) pe.buttons_mask |= pointer_buttons::Left;
            if (XIMaskIsSet(xie->buttons.mask, 2)) pe.buttons_mask |= pointer_buttons::Barrel;
            if (XIMaskIsSet(xie->buttons.mask, 3)) pe.buttons_mask |= pointer_buttons::Right;
            if (XIMaskIsSet(xie->buttons.mask, 8) || XIMaskIsSet(xie->buttons.mask, 9)) {
                pe.buttons_mask |= pointer_buttons::Barrel;
            }
        }
        if (evtype == XI_ButtonPress) {
            if (xie->detail == 1) pe.buttons_mask |= pointer_buttons::Left;
            else if (xie->detail == 2 || xie->detail == 8 || xie->detail == 9) pe.buttons_mask |= pointer_buttons::Barrel;
            else if (xie->detail == 3) pe.buttons_mask |= pointer_buttons::Right;
        } else if (evtype == XI_ButtonRelease) {
            if (xie->detail == 1) pe.buttons_mask &= ~pointer_buttons::Left;
            else if (xie->detail == 2 || xie->detail == 8 || xie->detail == 9) pe.buttons_mask &= ~pointer_buttons::Barrel;
            else if (xie->detail == 3) pe.buttons_mask &= ~pointer_buttons::Right;
        }
        if (dev.type == PointerType::Eraser) pe.buttons_mask |= pointer_buttons::Eraser;

        // Xorg XI2 omits unchanged valuators from `xie->valuators.mask`; update per-device cached state
        // so steady-pressure strokes never jump to 1.0f or zero out tilt on sparse motion events.
        const double* val = xie->valuators.values;
        for (int axis = 0; axis < xie->valuators.mask_len * 8; ++axis) {
            if (!XIMaskIsSet(xie->valuators.mask, axis)) continue;
            const double v = *val++;
            if (axis == dev.pressure_axis) {
                dev.last_pressure = static_cast<float>(std::clamp(
                    (v - dev.pressure_min) / (dev.pressure_max - dev.pressure_min), 0.0, 1.0));
                dev.has_seen_pressure = true;
            } else if (axis == dev.tangential_axis) {
                dev.last_tangential = static_cast<float>(std::clamp(
                    (v - dev.tangential_min) / (dev.tangential_max - dev.tangential_min), -1.0, 1.0));
            } else if (axis == dev.tilt_x_axis) {
                dev.last_tilt_x = normalize_symmetric_tilt_deg(v, dev.tilt_x_min, dev.tilt_x_max);
            } else if (axis == dev.tilt_y_axis) {
                dev.last_tilt_y = normalize_symmetric_tilt_deg(v, dev.tilt_y_min, dev.tilt_y_max);
            } else if (axis == dev.twist_axis) {
                const double norm = (v - dev.twist_min) / (dev.twist_max - dev.twist_min);
                dev.last_twist = static_cast<float>(std::clamp(norm * 360.0, 0.0, 360.0));
            }
        }

        const bool tip_down = (pe.buttons_mask & pointer_buttons::Left) != 0;
        if (!tip_down) {
            dev.last_pressure = 0.0f;
        }

        PointerSample s{};
        s.position = pos;
        if (!tip_down) {
            s.pressure = 0.0f;
        } else if (dev.pressure_axis >= 0 && dev.has_seen_pressure) {
            s.pressure = dev.last_pressure;
        } else {
            s.pressure = 1.0f;
        }
        s.tangential_pressure = dev.last_tangential;
        s.tilt_x = dev.last_tilt_x;
        s.tilt_y = dev.last_tilt_y;
        s.twist = dev.last_twist;
        s.timestamp_us = static_cast<uint64_t>(xie->time) * 1000ull;

        pe.sample = s;
        pe.coalesced.push_back(s);
        last_mouse_ = pos;
        has_last_mouse_ = true;
        cbs_.on_pointer(pe);
        return;
    }

    if (evtype == XI_ButtonPress) {
        last_mouse_ = pos;
        has_last_mouse_ = true;
        if (xie->detail >= 4 && xie->detail <= 7) {
            if (cbs_.on_mouse_wheel) {
                MouseWheelEvent wev{};
                wev.position = pos;
                wev.mods = mods;
                if (xie->detail == 4 || xie->detail == 5) {
                    wev.delta_y = (xie->detail == 4) ? 1.0f : -1.0f;
                } else {
                    wev.delta_x = (xie->detail == 6) ? 1.0f : -1.0f;
                }
                cbs_.on_mouse_wheel(wev);
            }
            return;
        }
        if (cbs_.on_mouse_down) {
            MouseDownEvent mde{};
            mde.position = pos;
            mde.button = (xie->detail == 1) ? MouseButton::Left
                       : (xie->detail == 3) ? MouseButton::Right : MouseButton::Middle;
            mde.mods = mods;
            cbs_.on_mouse_down(mde);
        }
    } else if (evtype == XI_ButtonRelease) {
        if (xie->detail >= 4 && xie->detail <= 7) return;
        if (cbs_.on_mouse_up) {
            MouseUpEvent mue{};
            mue.position = pos;
            mue.button = (xie->detail == 1) ? MouseButton::Left
                       : (xie->detail == 3) ? MouseButton::Right : MouseButton::Middle;
            mue.mods = mods;
            cbs_.on_mouse_up(mue);
        }
    } else if (evtype == XI_Motion) {
        Vec2 delta{};
        if (pointer_locked_) {
            int ix = static_cast<int>(std::lround(xie->event_x));
            int iy = static_cast<int>(std::lround(xie->event_y));
            if (ignore_next_warp_ && ix == pointer_lock_anchor_x_ && iy == pointer_lock_anchor_y_) {
                ignore_next_warp_ = false;
                return;
            }
            delta = {
                static_cast<float>(ix - pointer_lock_anchor_x_) / dpi_scale_,
                static_cast<float>(iy - pointer_lock_anchor_y_) / dpi_scale_
            };
            ignore_next_warp_ = true;
            XWarpPointer(display_, kX11None, window_, 0, 0, 0, 0, pointer_lock_anchor_x_, pointer_lock_anchor_y_);
            XFlush(display_);
            pos = last_mouse_;
        } else {
            delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
            last_mouse_ = pos;
            has_last_mouse_ = true;
        }
        if (cbs_.on_mouse_move) {
            MouseMoveEvent mme{};
            mme.position = pos;
            mme.delta = delta;
            if (xie->buttons.mask_len > 0) {
                mme.left_down   = XIMaskIsSet(xie->buttons.mask, 1) != 0;
                mme.middle_down = XIMaskIsSet(xie->buttons.mask, 2) != 0;
                mme.right_down  = XIMaskIsSet(xie->buttons.mask, 3) != 0;
            }
            mme.mods = mods;
            cbs_.on_mouse_move(mme);
        }
    }
#else
    (void)cookie_data;
    (void)evtype;
#endif
}

void X11Window::handle_event(XEvent& ev) {
#ifdef PRISMAUI_HAS_XI2
    if (xi2_active_ && ev.type == GenericEvent && ev.xcookie.extension == xi_opcode_) {
        if (XGetEventData(display_, &ev.xcookie)) {
            handle_xi2_event(ev.xcookie.data, ev.xcookie.evtype);
            XFreeEventData(display_, &ev.xcookie);
        }
        return;
    }
#endif
    switch (ev.type) {
        case ConfigureNotify: {
            int nw = std::max(1, ev.xconfigure.width);
            int nh = std::max(1, ev.xconfigure.height);
            if (nw != phys_w_ || nh != phys_h_) {
                phys_w_ = nw;
                phys_h_ = nh;
                if (cbs_.on_resize) cbs_.on_resize(phys_w_, phys_h_, dpi_scale_);
            }
            break;
        }
        case Expose:
            if (ev.xexpose.count == 0 && cbs_.on_paint) cbs_.on_paint();
            break;

        case ButtonPress: {
            Vec2 pos{ev.xbutton.x / dpi_scale_, ev.xbutton.y / dpi_scale_};
            last_mouse_ = pos;
            has_last_mouse_ = true;
            if (ev.xbutton.button >= Button4 && ev.xbutton.button <= 7) {
                MouseWheelEvent wev{};
                wev.position = pos;
                wev.mods = x11_mods(ev.xbutton.state);
                if (ev.xbutton.button == Button4 || ev.xbutton.button == Button5) {
                    wev.delta_y = (ev.xbutton.button == Button4) ? 1.0f : -1.0f;
                } else {
                    wev.delta_x = (ev.xbutton.button == 6) ? 1.0f : -1.0f;
                }
                if (cbs_.on_mouse_wheel) cbs_.on_mouse_wheel(wev);
                break;
            }
            MouseDownEvent mde{};
            mde.position = pos;
            mde.button = (ev.xbutton.button == Button1) ? MouseButton::Left
                       : (ev.xbutton.button == Button3) ? MouseButton::Right : MouseButton::Middle;
            mde.mods = x11_mods(ev.xbutton.state);
            if (cbs_.on_mouse_down) cbs_.on_mouse_down(mde);
            break;
        }
        case ButtonRelease: {
            if (ev.xbutton.button >= Button4 && ev.xbutton.button <= 7) break;
            Vec2 pos{ev.xbutton.x / dpi_scale_, ev.xbutton.y / dpi_scale_};
            MouseUpEvent mue{};
            mue.position = pos;
            mue.button = (ev.xbutton.button == Button1) ? MouseButton::Left
                       : (ev.xbutton.button == Button3) ? MouseButton::Right : MouseButton::Middle;
            mue.mods = x11_mods(ev.xbutton.state);
            if (cbs_.on_mouse_up) cbs_.on_mouse_up(mue);
            break;
        }
        case MotionNotify: {
            Vec2 pos{ev.xmotion.x / dpi_scale_, ev.xmotion.y / dpi_scale_};
            Vec2 delta{};
            if (pointer_locked_) {
                if (ignore_next_warp_ && ev.xmotion.x == pointer_lock_anchor_x_ && ev.xmotion.y == pointer_lock_anchor_y_) {
                    ignore_next_warp_ = false;
                    break;
                }
                delta = {
                    static_cast<float>(ev.xmotion.x - pointer_lock_anchor_x_) / dpi_scale_,
                    static_cast<float>(ev.xmotion.y - pointer_lock_anchor_y_) / dpi_scale_
                };
                ignore_next_warp_ = true;
                XWarpPointer(display_, kX11None, window_, 0, 0, 0, 0, pointer_lock_anchor_x_, pointer_lock_anchor_y_);
                XFlush(display_);
                pos = last_mouse_;
            } else {
                delta = has_last_mouse_ ? (pos - last_mouse_) : Vec2{};
                last_mouse_ = pos;
                has_last_mouse_ = true;
            }
            MouseMoveEvent mme{};
            mme.position = pos;
            mme.delta = delta;
            mme.left_down   = (ev.xmotion.state & Button1Mask) != 0;
            mme.middle_down = (ev.xmotion.state & Button2Mask) != 0;
            mme.right_down  = (ev.xmotion.state & Button3Mask) != 0;
            mme.mods = x11_mods(ev.xmotion.state);
            if (cbs_.on_mouse_move) cbs_.on_mouse_move(mme);
            break;
        }
        case EnterNotify: {
            if (ev.xcrossing.mode == NotifyGrab || ev.xcrossing.mode == NotifyUngrab) break;
            if (ev.xcrossing.detail == NotifyInferior) break;
            if (pointer_locked_) break;
            Vec2 pos{ev.xcrossing.x / dpi_scale_, ev.xcrossing.y / dpi_scale_};
            last_mouse_ = pos;
            has_last_mouse_ = true;
            if (cbs_.on_mouse_move) {
                MouseMoveEvent mme{};
                mme.position = pos;
                mme.delta = {};
                mme.left_down   = (ev.xcrossing.state & Button1Mask) != 0;
                mme.middle_down = (ev.xcrossing.state & Button2Mask) != 0;
                mme.right_down  = (ev.xcrossing.state & Button3Mask) != 0;
                mme.mods = x11_mods(ev.xcrossing.state);
                cbs_.on_mouse_move(mme);
            }
            break;
        }
        case LeaveNotify: {
            if (ev.xcrossing.mode == NotifyGrab || ev.xcrossing.mode == NotifyUngrab) break;
            if (ev.xcrossing.detail == NotifyInferior) break;
            if (!pointer_locked_ && cbs_.on_mouse_move) {
                MouseMoveEvent mme{};
                mme.position = {-10000.0f, -10000.0f};
                mme.delta = {};
                mme.mods = x11_mods(ev.xcrossing.state);
                cbs_.on_mouse_move(mme);
            }
            break;
        }
        case FocusIn:
            if (xic_) XSetICFocus(xic_);
            if (cbs_.on_window_focus) cbs_.on_window_focus(true);
            break;
        case FocusOut:
            set_pointer_lock(false);
            set_capture(false);
            if (xic_) XUnsetICFocus(xic_);
            if (cbs_.on_window_focus) cbs_.on_window_focus(false);
            break;
        case KeyPress:
        case KeyRelease: {
            if (xic_ && XFilterEvent(&ev, kX11None)) break;
            if (ev.type == KeyRelease && XEventsQueued(display_, QueuedAfterReading) > 0) {
                // Fallback auto-repeat filter when XkbSetDetectableAutoRepeat is unavailable.
                XEvent next_ev{};
                XPeekEvent(display_, &next_ev);
                if (next_ev.type == KeyPress &&
                    next_ev.xkey.time == ev.xkey.time &&
                    next_ev.xkey.keycode == ev.xkey.keycode) {
                    break;
                }
            }
            char stack_buf[64]{};
            std::string dyn_buf;
            const char* text_ptr = stack_buf;
            KeySym ks = NoSymbol;
            int n = 0;
            bool has_keysym = true;
            bool has_chars = true;
            if (ev.type == KeyPress && xic_) {
                int lookup_status = 0;
                n = Xutf8LookupString(xic_, &ev.xkey, stack_buf, static_cast<int>(sizeof(stack_buf) - 1), &ks, &lookup_status);
                if (lookup_status == XBufferOverflow && n > 0) {
                    dyn_buf.resize(static_cast<size_t>(n));
                    n = Xutf8LookupString(xic_, &ev.xkey, dyn_buf.data(), n, &ks, &lookup_status);
                    text_ptr = dyn_buf.data();
                }
                has_keysym = (lookup_status == XLookupKeySym || lookup_status == XLookupBoth);
                has_chars  = (lookup_status == XLookupChars || lookup_status == XLookupBoth);
                if (!has_chars) n = 0;
            } else {
                n = XLookupString(&ev.xkey, stack_buf, static_cast<int>(sizeof(stack_buf) - 1), &ks, nullptr);
            }
            KeyEvent ke{};
            ke.key_code = has_keysym ? keysym_to_key_code(ks) : 0u;
            ke.pressed = (ev.type == KeyPress);
            ke.mods = x11_mods(ev.xkey.state);
            if (ke.key_code != 0 && cbs_.on_key) cbs_.on_key(ke);
            if (ev.type == KeyPress && !ke.mods.ctrl && !ke.mods.alt && !ke.mods.super && n > 0) {
                if (cbs_.on_ime_composition && n > 1) {
                    ImeCompositionEvent ice{};
                    ice.committed_text.assign(text_ptr, static_cast<size_t>(n));
                    ice.committed = true;
                    cbs_.on_ime_composition(ice);
                    if (ice.handled) break;
                }
                if (cbs_.on_text_input) {
                    emit_utf8_text_events(text_ptr, n, cbs_.on_text_input);
                }
            }
            break;
        }
        case SelectionRequest: {
            XSelectionRequestEvent* req = &ev.xselectionrequest;
            XSelectionEvent reply{};
            reply.type = SelectionNotify;
            reply.display = req->display;
            reply.requestor = req->requestor;
            reply.selection = req->selection;
            reply.target = req->target;
            reply.time = req->time;
            reply.property = kX11None;
            Atom prop = (req->property != kX11None) ? req->property : req->target;
            if (req->selection == atom_xdnd_selection_) {
                if (req->target == atom_uri_list_ || req->target == atom_utf8_ || req->target == XA_STRING) {
                    XChangeProperty(display_, req->requestor, prop, req->target, 8, PropModeReplace,
                                    reinterpret_cast<const unsigned char*>(owned_xdnd_uri_list_.data()),
                                    static_cast<int>(owned_xdnd_uri_list_.size()));
                    reply.property = prop;
                } else if (req->target == atom_targets_) {
                    Atom targets[4] = {atom_targets_, atom_uri_list_, atom_utf8_, XA_STRING};
                    XChangeProperty(display_, req->requestor, prop, XA_ATOM, 32, PropModeReplace,
                                    reinterpret_cast<const unsigned char*>(targets), 4);
                    reply.property = prop;
                }
            } else if (req->selection == atom_clipboard_) {
                if (req->target == atom_utf8_ || req->target == XA_STRING) {
                    XChangeProperty(display_, req->requestor, prop, req->target, 8, PropModeReplace,
                                    reinterpret_cast<const unsigned char*>(owned_clipboard_.data()),
                                    static_cast<int>(owned_clipboard_.size()));
                    reply.property = prop;
                } else if (req->target == atom_targets_) {
                    Atom targets[3] = {atom_targets_, atom_utf8_, XA_STRING};
                    XChangeProperty(display_, req->requestor, prop, XA_ATOM, 32, PropModeReplace,
                                    reinterpret_cast<const unsigned char*>(targets), 3);
                    reply.property = prop;
                }
            }
            XSendEvent(display_, req->requestor, False, 0, reinterpret_cast<XEvent*>(&reply));
            XFlush(display_);
            break;
        }
        case SelectionNotify: {
            // Handle XDND v5 file drop selection payload
            if (ev.xselection.selection == atom_xdnd_selection_ && ev.xselection.property != kX11None) {
                std::string raw = read_selection_property(window_, ev.xselection.property);
                auto paths = parse_uri_list(raw);
                if (!paths.empty() && cbs_.on_file_drop) {
                    cbs_.on_file_drop(std::move(paths));
                }
                if (xdnd_source_ != 0) {
                    XEvent fin{};
                    fin.xclient.type = ClientMessage;
                    fin.xclient.window = xdnd_source_;
                    fin.xclient.message_type = atom_xdnd_finished_;
                    fin.xclient.format = 32;
                    fin.xclient.data.l[0] = static_cast<long>(window_);
                    fin.xclient.data.l[1] = 1;
                    fin.xclient.data.l[2] = static_cast<long>(atom_xdnd_action_copy_);
                    XSendEvent(display_, xdnd_source_, False, NoEventMask, &fin);
                    XFlush(display_);
                    xdnd_source_ = 0;
                }
            }
            break;
        }
        case ClientMessage: {
            if (ev.xclient.message_type == atom_wm_protocols_ &&
                static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete_) {
                if (cbs_.on_close_requested && !cbs_.on_close_requested()) {
                    break; // Close vetoed by application
                }
                open_ = false;
                if (cbs_.on_close) cbs_.on_close();
            } else if (ev.xclient.message_type == atom_xdnd_enter_) {
                xdnd_source_ = static_cast<::Window>(ev.xclient.data.l[0]);
                xdnd_version_ = (ev.xclient.data.l[1] >> 24) & 0xFF;
            } else if (ev.xclient.message_type == atom_xdnd_position_) {
                ::Window src = static_cast<::Window>(ev.xclient.data.l[0]);
                xdnd_source_ = src;
                XEvent status{};
                status.xclient.type = ClientMessage;
                status.xclient.window = src;
                status.xclient.message_type = atom_xdnd_status_;
                status.xclient.format = 32;
                status.xclient.data.l[0] = static_cast<long>(window_);
                status.xclient.data.l[1] = 1; // accept drop
                status.xclient.data.l[2] = 0;
                status.xclient.data.l[3] = 0;
                status.xclient.data.l[4] = static_cast<long>(atom_xdnd_action_copy_);
                XSendEvent(display_, src, False, NoEventMask, &status);
                XFlush(display_);
            } else if (ev.xclient.message_type == atom_xdnd_drop_) {
                xdnd_source_ = static_cast<::Window>(ev.xclient.data.l[0]);
                ::Time drop_time = (xdnd_version_ >= 1)
                                       ? static_cast<::Time>(ev.xclient.data.l[2])
                                       : CurrentTime;
                XConvertSelection(display_, atom_xdnd_selection_, atom_uri_list_,
                                  atom_xdnd_prop_, window_, drop_time);
                XFlush(display_);
            }
            break;
        }
        default: break;
    }
}

} // namespace prismaui

#endif // __linux__ && PRISMAUI_HAS_X11
