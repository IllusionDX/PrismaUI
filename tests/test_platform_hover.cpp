#if defined(__linux__) && defined(PRISMAUI_HAS_X11)
#include "platform/x11_window.h"
#endif

#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)
#include "platform/wayland_window.h"
namespace prismaui {
struct WaylandWindowTestAccess {
    static void bind(WaylandWindow& w, wl_surface* surf, PlatformWindowCallbacks cbs) {
        w.surface_ = surf;
        w.cbs_ = std::move(cbs);
    }
    static void reset(WaylandWindow& w) {
        w.surface_ = nullptr;
        w.cbs_ = {};
    }
};
} // namespace prismaui
#endif

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <utility>

#if defined(__linux__) && defined(PRISMAUI_HAS_X11)
TEST_CASE("X11Window subscribes to Enter/Leave masks and handles EnterNotify/LeaveNotify cleanly",
          "[platform][x11][hover][regression]") {
    prismaui::X11Window win;
    int move_count = 0;
    prismaui::Vec2 last_pos{};
    prismaui::PlatformWindowCallbacks cbs{};
    cbs.on_mouse_move = [&](const prismaui::MouseMoveEvent& ev) {
        ++move_count;
        last_pos = ev.position;
    };
    if (!win.create_toplevel("x11-hover-test", 200, 120, std::move(cbs))) {
        SUCCEED("No X11 DISPLAY available on this host");
        return;
    }

    // Both core X11 and XInput2 paths must keep EnterWindowMask | LeaveWindowMask active.
    XWindowAttributes attrs{};
    REQUIRE(XGetWindowAttributes(win.x11_display(), win.x11_window(), &attrs) != 0);
    CHECK((attrs.your_event_mask & EnterWindowMask) != 0);
    CHECK((attrs.your_event_mask & LeaveWindowMask) != 0);

    // Real EnterNotify activates hover at exact position.
    XEvent enter_ev{};
    enter_ev.xcrossing.type = EnterNotify;
    enter_ev.xcrossing.display = win.x11_display();
    enter_ev.xcrossing.window = win.x11_window();
    enter_ev.xcrossing.mode = NotifyNormal;
    enter_ev.xcrossing.detail = NotifyAncestor;
    enter_ev.xcrossing.x = 32;
    enter_ev.xcrossing.y = 14;
    XSendEvent(win.x11_display(), win.x11_window(), False, EnterWindowMask, &enter_ev);
    XSync(win.x11_display(), False);
    for (int i = 0; i < 10 && move_count < 1; ++i) win.pump_events();
    REQUIRE(move_count == 1);
    CHECK(last_pos.x == Catch::Approx(32.0f / win.dpi_scale()).margin(0.5f));
    CHECK(last_pos.y == Catch::Approx(14.0f / win.dpi_scale()).margin(0.5f));

    // Grab-induced LeaveNotify (button press / popup menu) must NOT clear hover.
    XEvent grab_leave{};
    grab_leave.xcrossing.type = LeaveNotify;
    grab_leave.xcrossing.display = win.x11_display();
    grab_leave.xcrossing.window = win.x11_window();
    grab_leave.xcrossing.mode = NotifyGrab;
    grab_leave.xcrossing.detail = NotifyAncestor;
    XSendEvent(win.x11_display(), win.x11_window(), False, LeaveWindowMask, &grab_leave);
    XSync(win.x11_display(), False);
    for (int i = 0; i < 5; ++i) win.pump_events();
    CHECK(move_count == 1);

    // Real LeaveNotify clears hover via the off-screen sentinel.
    XEvent leave_ev{};
    leave_ev.xcrossing.type = LeaveNotify;
    leave_ev.xcrossing.display = win.x11_display();
    leave_ev.xcrossing.window = win.x11_window();
    leave_ev.xcrossing.mode = NotifyNormal;
    leave_ev.xcrossing.detail = NotifyAncestor;
    XSendEvent(win.x11_display(), win.x11_window(), False, LeaveWindowMask, &leave_ev);
    XSync(win.x11_display(), False);
    for (int i = 0; i < 10 && move_count < 2; ++i) win.pump_events();
    REQUIRE(move_count == 2);
    CHECK(last_pos.x < -1000.0f);
    CHECK(last_pos.y < -1000.0f);

    win.close();
}
#endif

#if defined(__linux__) && defined(PRISMAUI_HAS_WAYLAND)
TEST_CASE("WaylandWindow dispatches MouseMoveEvent on pointer enter and clears hover on leave",
          "[platform][wayland][hover][regression]") {
    prismaui::WaylandWindow win;
    int move_count = 0;
    prismaui::Vec2 last_pos{};
    prismaui::Vec2 last_delta{99.0f, 99.0f};
    prismaui::PlatformWindowCallbacks cbs{};
    cbs.on_mouse_move = [&](const prismaui::MouseMoveEvent& ev) {
        ++move_count;
        last_pos = ev.position;
        last_delta = ev.delta;
    };
    auto* fake_surf = reinterpret_cast<wl_surface*>(static_cast<uintptr_t>(0x1));
    prismaui::WaylandWindowTestAccess::bind(win, fake_surf, std::move(cbs));

    // Entering directly onto a control must dispatch MouseMoveEvent immediately with zero delta.
    win.on_pointer_enter(1, fake_surf, wl_fixed_from_double(42.5), wl_fixed_from_double(18.0));
    REQUIRE(move_count == 1);
    CHECK(last_pos.x == Catch::Approx(42.5f).margin(0.05f));
    CHECK(last_pos.y == Catch::Approx(18.0f).margin(0.05f));
    CHECK(last_delta.x == Catch::Approx(0.0f));
    CHECK(last_delta.y == Catch::Approx(0.0f));

    // Leaving the main surface must clear hover via the off-screen sentinel.
    win.on_pointer_leave(fake_surf);
    REQUIRE(move_count == 2);
    CHECK(last_pos.x < -1000.0f);
    CHECK(last_pos.y < -1000.0f);

    // Events for a foreign surface must be ignored.
    auto* other_surf = reinterpret_cast<wl_surface*>(static_cast<uintptr_t>(0x2));
    win.on_pointer_enter(2, other_surf, wl_fixed_from_double(10.0), wl_fixed_from_double(10.0));
    CHECK(move_count == 2);

    prismaui::WaylandWindowTestAccess::reset(win);
}
#endif
