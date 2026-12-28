#pragma once

#include <cstdint>
#include <span>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/input/events.h"

namespace prismaui {

/// Selects the active desktop tablet input backend on platforms supporting multiple drivers (Windows).
enum class TabletBackendMode : uint8_t {
    WindowsInk = 0, // Modern Win32 `WM_POINTER` (`PT_PEN` / `PT_TOUCH`) with `GetPointerPenInfoHistory`
    WinTab = 1,     // Direct `wintab32.dll` (`WT_PACKET`) context with active `WM_POINTER` pen isolation
    Auto = 2        // Prefer `WinTab` if `wintab32.dll` opens an active device context; otherwise `WindowsInk`
};

struct PlanarTilt {
    float tilt_x = 0.0f; // Degrees in [-90, +90], positive toward right (+X)
    float tilt_y = 0.0f; // Degrees in [-90, +90], positive toward bottom (+Y, toward user)
};

// Official Win32 `MI_WP_SIGNATURE` filtering helpers for `GetMessageExtraInfo()` on mouse messages.
// Masking with `0xFFFFFF00u` checks all 24 signature bits so arbitrary non-zero extra-info values
// (such as `0xFFFFFFFFu`) are never misclassified as synthetic pen or touch events.
inline constexpr uint32_t kWin32MiWpSignatureMask      = 0xFFFFFF00u;
inline constexpr uint32_t kWin32MiWpPenOrTouchMask     = 0xFFFFFF80u;
inline constexpr uint32_t kWin32MiWpSignaturePen       = 0xFF515700u;
inline constexpr uint32_t kWin32MiWpSignatureTouch     = 0xFF515780u;

constexpr bool is_win32_synthetic_pen_or_touch_extra_info(uint64_t extra_info) noexcept {
    return (static_cast<uint32_t>(extra_info) & kWin32MiWpSignatureMask) == kWin32MiWpSignaturePen;
}

constexpr bool is_win32_synthetic_pen_extra_info(uint64_t extra_info) noexcept {
    return (static_cast<uint32_t>(extra_info) & kWin32MiWpPenOrTouchMask) == kWin32MiWpSignaturePen;
}

constexpr bool is_win32_synthetic_touch_extra_info(uint64_t extra_info) noexcept {
    return (static_cast<uint32_t>(extra_info) & kWin32MiWpPenOrTouchMask) == kWin32MiWpSignatureTouch;
}

/// Normalizes a raw hardware pressure reading in `[min_pressure, max_pressure]` into `[0.0f, 1.0f]`.
/// Safely handles non-zero pressure deadzones (`min_pressure > 0`), negative floors, and degenerate spans.
float normalize_tablet_pressure(int64_t raw_pressure,
                                int64_t min_pressure,
                                int64_t max_pressure) noexcept;

/// Converts spherical stylus orientation (`azimuth_deg` clockwise from North/-Y, `altitude_deg` above
/// tablet surface where 90 deg is perpendicular; negative altitude indicates inverted eraser) into
/// W3C / `WM_POINTER` planar tilt angles `(tilt_x, tilt_y)` in degrees `[-90, +90]`.
/// Returns `{0, 0}` when `has_orientation` is false so non-tilt tablets never report a phantom -90 deg tilt.
PlanarTilt spherical_orientation_to_tilt_deg(float azimuth_deg,
                                             float altitude_deg,
                                             bool has_orientation = true) noexcept;

/// Normalizes a signed tilt valuator (such as Linux X11 XI2 `[-64, +63]` or `[-60, +60]`) to degrees
/// while preserving exact `0.0f` when `raw_value == 0.0` even on asymmetric hardware axis bounds.
float normalize_symmetric_tilt_deg(double raw_value,
                                   double min_value,
                                   double max_value,
                                   double max_angle_deg = 60.0) noexcept;

/// Maps raw tablet logical coordinates `(raw_x, raw_y)` through tablet input extents and virtual-desktop
/// screen extents into client-area DIP coordinates.
/// Handles both positive bottom-left tablet Y extents (`tablet_y_origin_bottom == true` and `in_ext_y > 0`)
/// and pre-inverted negative `in_ext_y < 0` drivers without double-flipping the Y axis.
Vec2 map_tablet_axis_to_client_dip(int64_t raw_x,
                                   int64_t raw_y,
                                   int64_t in_org_x,
                                   int64_t in_org_y,
                                   int64_t in_ext_x,
                                   int64_t in_ext_y,
                                   double sys_org_x,
                                   double sys_org_y,
                                   double sys_ext_x,
                                   double sys_ext_y,
                                   double client_origin_screen_x,
                                   double client_origin_screen_y,
                                   float dpi_scale,
                                   bool tablet_y_origin_bottom = true) noexcept;

struct RawTabletPacket {
    uint32_t pointer_id = 1;
    Vec2 position_dip{};
    float pressure = 0.0f;
    float tangential_pressure = 0.0f;
    float tilt_x = 0.0f;
    float tilt_y = 0.0f;
    float twist = 0.0f;
    uint64_t timestamp_us = 0;
    bool tip_down = false;
    bool barrel_down = false;
    bool secondary_barrel_down = false;
    bool is_eraser = false;
};

/// Stateful packet stream coalescer for queued tablet drivers (WinTab `WTPacketsGet`, Wayland frames).
/// Coalesces contiguous same-state hover or drag samples into `PointerEvent::coalesced` while splitting
/// contact transitions (`Down`, `Move`, `Up`) and tool inversions (`Pen` <-> `Eraser`) cleanly so a
/// multi-packet drain straddling stroke start or stroke lift never drops `Down` or `Up`.
class TabletPacketCoalescer {
public:
    void reset() noexcept {
        in_proximity_ = false;
        tip_was_down_ = false;
        last_eraser_ = false;
        last_pointer_id_ = 1;
        last_pos_ = {};
    }

    bool in_proximity() const noexcept { return in_proximity_; }
    bool is_tip_down() const noexcept { return tip_was_down_; }

    void set_proximity(bool entering, Modifiers mods, std::vector<PointerEvent>& out_events);

    void process_packets(std::span<const RawTabletPacket> packets,
                         Modifiers mods,
                         std::vector<PointerEvent>& out_events);

private:
    bool in_proximity_ = false;
    bool tip_was_down_ = false;
    bool last_eraser_ = false;
    uint32_t last_pointer_id_ = 1;
    Vec2 last_pos_{};
};

} // namespace prismaui
