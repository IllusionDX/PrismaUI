#include "prismaui/input/tablet.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace prismaui {

size_t compute_wintab_packet_stride(uint32_t pkt_mask) noexcept {
    size_t stride = 0;
    if (pkt_mask & wintab_pkt::kStatus)          stride += sizeof(uint32_t);
    if (pkt_mask & wintab_pkt::kTime)            stride += sizeof(uint32_t);
    if (pkt_mask & wintab_pkt::kButtons)         stride += sizeof(uint32_t);
    if (pkt_mask & wintab_pkt::kX)               stride += sizeof(int32_t);
    if (pkt_mask & wintab_pkt::kY)               stride += sizeof(int32_t);
    if (pkt_mask & wintab_pkt::kNormalPressure)  stride += sizeof(uint32_t);
    if (pkt_mask & wintab_pkt::kTangentPressure) stride += sizeof(uint32_t);
    if (pkt_mask & wintab_pkt::kOrientation)     stride += sizeof(int32_t) * 3u;
    return stride;
}

bool parse_wintab_packet_bytes(std::span<const uint8_t> packet_bytes,
                               uint32_t pkt_mask,
                               ParsedWinTabPacket& out_pkt) noexcept {
    const size_t stride = compute_wintab_packet_stride(pkt_mask);
    if (stride == 0 || packet_bytes.size() < stride) {
        return false;
    }

    out_pkt = ParsedWinTabPacket{};
    const uint8_t* ptr = packet_bytes.data();
    auto read_field = [&ptr](auto& dst) {
        std::memcpy(&dst, ptr, sizeof(dst));
        ptr += sizeof(dst);
    };

    if (pkt_mask & wintab_pkt::kStatus)          read_field(out_pkt.status);
    if (pkt_mask & wintab_pkt::kTime)            read_field(out_pkt.time_ms);
    if (pkt_mask & wintab_pkt::kButtons)         read_field(out_pkt.buttons);
    if (pkt_mask & wintab_pkt::kX)               read_field(out_pkt.x);
    if (pkt_mask & wintab_pkt::kY)               read_field(out_pkt.y);
    if (pkt_mask & wintab_pkt::kNormalPressure)  read_field(out_pkt.normal_pressure);
    if (pkt_mask & wintab_pkt::kTangentPressure) read_field(out_pkt.tangent_pressure);
    if (pkt_mask & wintab_pkt::kOrientation) {
        read_field(out_pkt.orient_azimuth);
        read_field(out_pkt.orient_altitude);
        read_field(out_pkt.orient_twist);
    }
    return true;
}

MouseSuppressionDecision evaluate_win32_mouse_suppression(bool is_synthetic_pen_or_touch,
                                                          bool wintab_context_active,
                                                          bool wintab_in_proximity,
                                                          bool wintab_tip_down,
                                                          uint64_t now_us,
                                                          uint64_t last_wintab_packet_us,
                                                          uint64_t stale_timeout_us) noexcept {
    if (is_synthetic_pen_or_touch) {
        return MouseSuppressionDecision::SuppressSyntheticPenOrTouch;
    }
    if (!wintab_context_active) {
        return MouseSuppressionDecision::AllowMouse;
    }
    const bool any_proximity = wintab_in_proximity || wintab_tip_down;
    if (!any_proximity) {
        return MouseSuppressionDecision::AllowMouse;
    }
    const bool recent_wintab = (last_wintab_packet_us != 0) &&
                               (now_us >= last_wintab_packet_us) &&
                               ((now_us - last_wintab_packet_us) < stale_timeout_us);
    if (recent_wintab) {
        return MouseSuppressionDecision::SuppressActiveWinTab;
    }
    return MouseSuppressionDecision::RecoverStaleWinTabAndAllowMouse;
}

float normalize_tablet_pressure(int64_t raw_pressure,
                                int64_t min_pressure,
                                int64_t max_pressure) noexcept {
    if (max_pressure <= min_pressure) {
        return raw_pressure > min_pressure ? 1.0f : 0.0f;
    }
    if (raw_pressure <= min_pressure) return 0.0f;
    if (raw_pressure >= max_pressure) return 1.0f;
    const double span = static_cast<double>(max_pressure - min_pressure);
    const double norm = static_cast<double>(raw_pressure - min_pressure) / span;
    return static_cast<float>(std::clamp(norm, 0.0, 1.0));
}

PlanarTilt spherical_orientation_to_tilt_deg(float azimuth_deg,
                                             float altitude_deg,
                                             bool has_orientation) noexcept {
    if (!has_orientation || !std::isfinite(azimuth_deg) || !std::isfinite(altitude_deg)) {
        return {0.0f, 0.0f};
    }
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kDegToRad = kPi / 180.0;
    constexpr double kRadToDeg = 180.0 / kPi;

    // Inverted erasers on some WinTab drivers report negative altitude in [-90, 0].
    const double alt_clamped = std::clamp(std::fabs(static_cast<double>(altitude_deg)), 0.0, 90.0);
    if (alt_clamped >= 89.995) {
        return {0.0f, 0.0f};
    }

    const double az_rad = static_cast<double>(azimuth_deg) * kDegToRad;
    const double alt_rad = alt_clamped * kDegToRad;
    const double cos_alt = std::cos(alt_rad);
    const double sin_alt = std::sin(alt_rad);

    // Exact projection onto X-Z and Y-Z planes matching W3C PointerEvents / Win32 WM_POINTER tiltX/tiltY:
    //   azimuth = 0 deg (North / -Y) -> tilt_x = 0,          tilt_y = -(90 - alt)
    //   azimuth = 90 deg (East / +X) -> tilt_x = +(90 - alt), tilt_y = 0
    const double tx = std::atan2(std::sin(az_rad) * cos_alt, sin_alt) * kRadToDeg;
    const double ty = std::atan2(-std::cos(az_rad) * cos_alt, sin_alt) * kRadToDeg;
    return {
        static_cast<float>(std::clamp(tx, -90.0, 90.0)),
        static_cast<float>(std::clamp(ty, -90.0, 90.0))
    };
}

float normalize_symmetric_tilt_deg(double raw_value,
                                   double min_value,
                                   double max_value,
                                   double max_angle_deg) noexcept {
    if (!(max_value > min_value) || !std::isfinite(raw_value)) {
        return 0.0f;
    }
    const double clamped = std::clamp(raw_value, min_value, max_value);
    if (min_value < 0.0 && max_value > 0.0) {
        if (std::fabs(clamped) <= 1e-9) return 0.0f;
        // If hardware bounds already represent degrees directly (e.g. [-64, 63], [-60, 60], [-90, 90]),
        // preserve degree units when within standard stylus degree ranges; otherwise scale to max_angle_deg.
        const double peak = std::max(-min_value, max_value);
        if (peak >= 45.0 && peak <= 90.0) {
            return static_cast<float>(std::clamp(clamped, -90.0, 90.0));
        }
        const double scale = (clamped < 0.0) ? (-min_value) : max_value;
        return static_cast<float>(std::clamp((clamped / scale) * max_angle_deg, -90.0, 90.0));
    }
    const double norm = (clamped - min_value) / (max_value - min_value);
    return static_cast<float>(std::clamp((norm * 2.0 - 1.0) * max_angle_deg, -90.0, 90.0));
}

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
                                   bool tablet_y_origin_bottom) noexcept {
    const double safe_dpi = (dpi_scale > 0.01f) ? static_cast<double>(dpi_scale) : 1.0;

    double fx = 0.0;
    if (in_ext_x > 0) {
        fx = static_cast<double>(raw_x - in_org_x) / static_cast<double>(in_ext_x);
    } else if (in_ext_x < 0) {
        fx = 1.0 - static_cast<double>(raw_x - in_org_x) / static_cast<double>(-in_ext_x);
    }

    double fy = 0.0;
    if (in_ext_y > 0) {
        const double raw_fy = static_cast<double>(raw_y - in_org_y) / static_cast<double>(in_ext_y);
        fy = tablet_y_origin_bottom ? (1.0 - raw_fy) : raw_fy;
    } else if (in_ext_y < 0) {
        // Negative `in_ext_y` indicates the driver already flipped Y to top-down coordinates.
        fy = static_cast<double>(raw_y - in_org_y) / static_cast<double>(-in_ext_y);
    }

    const double screen_x = sys_org_x + fx * sys_ext_x;
    const double screen_y = sys_org_y + fy * sys_ext_y;
    return {
        static_cast<float>((screen_x - client_origin_screen_x) / safe_dpi),
        static_cast<float>((screen_y - client_origin_screen_y) / safe_dpi)
    };
}

namespace {

PointerSample to_pointer_sample(const RawTabletPacket& pkt, bool force_zero_pressure = false) noexcept {
    PointerSample s{};
    s.position = pkt.position_dip;
    s.pressure = force_zero_pressure ? 0.0f : std::clamp(pkt.pressure, 0.0f, 1.0f);
    s.tangential_pressure = std::clamp(pkt.tangential_pressure, -1.0f, 1.0f);
    s.tilt_x = pkt.tilt_x;
    s.tilt_y = pkt.tilt_y;
    s.twist = pkt.twist;
    s.timestamp_us = pkt.timestamp_us;
    return s;
}

uint32_t build_buttons_mask(const RawTabletPacket& pkt, bool tip_active) noexcept {
    uint32_t mask = 0;
    if (tip_active) mask |= pointer_buttons::Left;
    if (pkt.barrel_down) mask |= pointer_buttons::Barrel;
    if (pkt.secondary_barrel_down) mask |= pointer_buttons::Right;
    if (pkt.is_eraser) mask |= pointer_buttons::Eraser;
    return mask;
}

} // namespace

void TabletPacketCoalescer::set_proximity(bool entering,
                                          Modifiers mods,
                                          std::vector<PointerEvent>& out_events) {
    if (entering) {
        in_proximity_ = true;
        return;
    }
    if (tip_was_down_) {
        PointerEvent cancel_ev{};
        cancel_ev.pointer_id = last_pointer_id_;
        cancel_ev.pointer_type = last_eraser_ ? PointerType::Eraser : PointerType::Pen;
        cancel_ev.action = PointerAction::Cancel;
        cancel_ev.is_primary = true;
        cancel_ev.button = MouseButton::Left;
        cancel_ev.buttons_mask = last_eraser_ ? pointer_buttons::Eraser : 0u;
        cancel_ev.sample.position = last_pos_;
        cancel_ev.sample.pressure = 0.0f;
        cancel_ev.coalesced.push_back(cancel_ev.sample);
        cancel_ev.mods = mods;
        out_events.push_back(std::move(cancel_ev));
    }
    in_proximity_ = false;
    tip_was_down_ = false;
}

void TabletPacketCoalescer::process_packets(std::span<const RawTabletPacket> packets,
                                            Modifiers mods,
                                            std::vector<PointerEvent>& out_events) {
    if (packets.empty()) return;
    in_proximity_ = true;

    PointerEvent pending_move{};
    bool has_pending_move = false;

    auto flush_pending_move = [&]() {
        if (!has_pending_move) return;
        pending_move.sample = pending_move.coalesced.back();
        out_events.push_back(std::move(pending_move));
        pending_move = PointerEvent{};
        has_pending_move = false;
    };

    for (const RawTabletPacket& pkt : packets) {
        const bool now_down = pkt.tip_down;
        const PointerType tool_type = pkt.is_eraser ? PointerType::Eraser : PointerType::Pen;

        // If the stylus inverted mid-stream while touching, cancel the old tool before starting new state.
        if (tip_was_down_ && pkt.is_eraser != last_eraser_) {
            flush_pending_move();
            PointerEvent up_ev{};
            up_ev.pointer_id = last_pointer_id_;
            up_ev.pointer_type = last_eraser_ ? PointerType::Eraser : PointerType::Pen;
            up_ev.action = PointerAction::Up;
            up_ev.is_primary = true;
            up_ev.button = down_button_;
            RawTabletPacket prev_pkt = pkt;
            prev_pkt.is_eraser = last_eraser_;
            up_ev.buttons_mask = build_buttons_mask(prev_pkt, false);
            up_ev.sample = to_pointer_sample(pkt, true);
            up_ev.coalesced.push_back(up_ev.sample);
            up_ev.mods = mods;
            out_events.push_back(std::move(up_ev));
            tip_was_down_ = false;
            down_button_ = MouseButton::Left;
        }

        last_eraser_ = pkt.is_eraser;
        last_pointer_id_ = pkt.pointer_id;
        last_pos_ = pkt.position_dip;

        if (now_down && !tip_was_down_) {
            flush_pending_move();
            PointerEvent down_ev{};
            down_ev.pointer_id = pkt.pointer_id;
            down_ev.pointer_type = tool_type;
            down_ev.action = PointerAction::Down;
            down_ev.is_primary = true;
            down_button_ = pkt.secondary_barrel_down ? MouseButton::Right : MouseButton::Left;
            down_ev.button = down_button_;
            down_ev.buttons_mask = build_buttons_mask(pkt, true);
            down_ev.sample = to_pointer_sample(pkt, false);
            if (down_ev.sample.pressure <= 0.0f) {
                down_ev.sample.pressure = 1.0f / 65535.0f;
            }
            down_ev.coalesced.push_back(down_ev.sample);
            down_ev.mods = mods;
            out_events.push_back(std::move(down_ev));
            tip_was_down_ = true;
        } else if (!now_down && tip_was_down_) {
            flush_pending_move();
            PointerEvent up_ev{};
            up_ev.pointer_id = pkt.pointer_id;
            up_ev.pointer_type = tool_type;
            up_ev.action = PointerAction::Up;
            up_ev.is_primary = true;
            up_ev.button = down_button_;
            up_ev.buttons_mask = build_buttons_mask(pkt, false);
            up_ev.sample = to_pointer_sample(pkt, true);
            up_ev.coalesced.push_back(up_ev.sample);
            up_ev.mods = mods;
            out_events.push_back(std::move(up_ev));
            tip_was_down_ = false;
            down_button_ = MouseButton::Left;
        } else {
            const uint32_t mask = build_buttons_mask(pkt, now_down);
            if (has_pending_move &&
                (pending_move.pointer_type != tool_type ||
                 pending_move.pointer_id != pkt.pointer_id ||
                 pending_move.buttons_mask != mask)) {
                flush_pending_move();
            }
            if (!has_pending_move) {
                pending_move.pointer_id = pkt.pointer_id;
                pending_move.pointer_type = tool_type;
                pending_move.action = PointerAction::Move;
                pending_move.is_primary = true;
                pending_move.button = pkt.secondary_barrel_down ? MouseButton::Right : MouseButton::Left;
                pending_move.buttons_mask = mask;
                pending_move.mods = mods;
                has_pending_move = true;
            }
            pending_move.coalesced.push_back(to_pointer_sample(pkt, !now_down));
        }
    }

    flush_pending_move();
}

} // namespace prismaui
