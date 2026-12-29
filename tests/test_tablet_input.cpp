#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

TEST_CASE("Win32 MI_WP_SIGNATURE 24-bit mask rejects non-pen extra info values", "[input][tablet][win32]") {
    // Valid Windows Ink pen signatures: 0xFF515700..0xFF51577F
    CHECK(is_win32_synthetic_pen_or_touch_extra_info(0xFF515700ull));
    CHECK(is_win32_synthetic_pen_or_touch_extra_info(0xFF515707ull));
    CHECK(is_win32_synthetic_pen_or_touch_extra_info(0xFF51577Full));
    CHECK(is_win32_synthetic_pen_extra_info(0xFF515701ull));
    CHECK(!is_win32_synthetic_touch_extra_info(0xFF515701ull));

    // Valid Windows touch signatures: 0xFF515780..0xFF5157FF
    CHECK(is_win32_synthetic_pen_or_touch_extra_info(0xFF515780ull));
    CHECK(is_win32_synthetic_pen_or_touch_extra_info(0xFF5157FFull));
    CHECK(is_win32_synthetic_touch_extra_info(0xFF515785ull));
    CHECK(!is_win32_synthetic_pen_extra_info(0xFF515785ull));

    // Arbitrary or all-ones extra info values must NOT match (regression test for `& 0xFF515700u` mask bug).
    CHECK(!is_win32_synthetic_pen_or_touch_extra_info(0x00000000ull));
    CHECK(!is_win32_synthetic_pen_or_touch_extra_info(0xFFFFFFFFull));
    CHECK(!is_win32_synthetic_pen_or_touch_extra_info(0xFFFFFFFFFFFFFFFFull));
    CHECK(!is_win32_synthetic_pen_or_touch_extra_info(0xFF515800ull));
    CHECK(!is_win32_synthetic_pen_or_touch_extra_info(0xFF5156FFull));
    CHECK(!is_win32_synthetic_pen_or_touch_extra_info(0x7F515700ull));
}

TEST_CASE("Tablet pressure, spherical tilt, asymmetric XI2 tilt and multi-monitor coordinate mapping", "[input][tablet]") {
    SECTION("Pressure normalization across deadzones, negative floors and degenerate ranges") {
        CHECK_NEAR(normalize_tablet_pressure(0, 0, 8191), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_tablet_pressure(8191, 0, 8191), 1.0f, 1e-6f);
        CHECK_NEAR(normalize_tablet_pressure(4096, 0, 8192), 0.5f, 1e-6f);

        // Positive hardware deadzone floor (`axMin = 128`)
        CHECK_NEAR(normalize_tablet_pressure(0, 128, 2176), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_tablet_pressure(128, 128, 2176), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_tablet_pressure(1152, 128, 2176), 0.5f, 1e-6f);

        // Signed negative minimum
        CHECK_NEAR(normalize_tablet_pressure(-50, -50, 950), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_tablet_pressure(450, -50, 950), 0.5f, 1e-6f);

        // Degenerate axis bounds
        CHECK_NEAR(normalize_tablet_pressure(0, 0, 0), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_tablet_pressure(1, 0, 0), 1.0f, 1e-6f);
    }

    SECTION("Spherical orientation to planar tilt and non-tilt tablet zero default") {
        // Non-tilt tablets report {0, 0} in raw packet fields; `has_orientation = false` must yield 0 deg, not -90 deg.
        const PlanarTilt no_tilt = spherical_orientation_to_tilt_deg(0.0f, 0.0f, false);
        CHECK_NEAR(no_tilt.tilt_x, 0.0f, 1e-5f);
        CHECK_NEAR(no_tilt.tilt_y, 0.0f, 1e-5f);

        // Perpendicular stylus (altitude = 90 deg) -> 0 deg planar tilt at any azimuth
        for (float az : {0.0f, 45.0f, 90.0f, 180.0f, 270.0f}) {
            const PlanarTilt perp = spherical_orientation_to_tilt_deg(az, 90.0f, true);
            CHECK_NEAR(perp.tilt_x, 0.0f, 1e-4f);
            CHECK_NEAR(perp.tilt_y, 0.0f, 1e-4f);
        }

        // East (+X): azimuth = 90 deg, altitude = 60 deg -> tilt_x = +30 deg, tilt_y = 0 deg
        const PlanarTilt east = spherical_orientation_to_tilt_deg(90.0f, 60.0f, true);
        CHECK_NEAR(east.tilt_x, 30.0f, 0.05f);
        CHECK_NEAR(east.tilt_y, 0.0f, 0.05f);

        // South (+Y toward user): azimuth = 180 deg, altitude = 45 deg -> tilt_x = 0, tilt_y = +45 deg
        const PlanarTilt south = spherical_orientation_to_tilt_deg(180.0f, 45.0f, true);
        CHECK_NEAR(south.tilt_x, 0.0f, 0.05f);
        CHECK_NEAR(south.tilt_y, 45.0f, 0.05f);

        // North (-Y away from user): azimuth = 0 deg, altitude = 60 deg -> tilt_x = 0, tilt_y = -30 deg
        const PlanarTilt north = spherical_orientation_to_tilt_deg(0.0f, 60.0f, true);
        CHECK_NEAR(north.tilt_x, 0.0f, 0.05f);
        CHECK_NEAR(north.tilt_y, -30.0f, 0.05f);

        // Inverted eraser reporting negative altitude (-60 deg at 90 deg azimuth)
        const PlanarTilt inv = spherical_orientation_to_tilt_deg(90.0f, -60.0f, true);
        CHECK_NEAR(inv.tilt_x, 30.0f, 0.05f);
        CHECK_NEAR(inv.tilt_y, 0.0f, 0.05f);
    }

    SECTION("Asymmetric X11 XI2 tilt valuator [-64, +63] preserves exact zero at rest") {
        CHECK_NEAR(normalize_symmetric_tilt_deg(0.0, -64.0, 63.0), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_symmetric_tilt_deg(-64.0, -64.0, 63.0), -64.0f, 1e-4f);
        CHECK_NEAR(normalize_symmetric_tilt_deg(63.0, -64.0, 63.0), 63.0f, 1e-4f);
        CHECK_NEAR(normalize_symmetric_tilt_deg(0.0, -1000.0, 1000.0, 60.0), 0.0f, 1e-6f);
        CHECK_NEAR(normalize_symmetric_tilt_deg(500.0, -1000.0, 1000.0, 60.0), 30.0f, 1e-4f);
    }

    SECTION("Multi-monitor virtual-screen coordinate mapping handles bottom-up and pre-inverted Y extents") {
        // Dual-monitor virtual desktop: left monitor at [-1920, 0], primary at [0, 0], total 3840x1080.
        // Client window at screen (300, 150) with 1.5x HiDPI scale.
        // Positive bottom-up `in_ext_y = 10000`: raw_y = 7500 is 25% from top -> screen_y = 270 -> client_dip_y = (270-150)/1.5 = 80.
        const Vec2 dip_bottom_up = map_tablet_axis_to_client_dip(
            15000, 7500,
            0, 0, 20000, 10000,
            -1920.0, 0.0, 3840.0, 1080.0,
            300.0, 150.0, 1.5f, true);
        // fx = 0.75 -> screen_x = -1920 + 2880 = 960 -> (960 - 300) / 1.5 = 440
        CHECK_NEAR(dip_bottom_up.x, 440.0f, 0.01f);
        CHECK_NEAR(dip_bottom_up.y, 80.0f, 0.01f);

        // Pre-inverted negative `in_ext_y = -10000`: raw_y = 2500 is 25% from top -> identical client_dip_y = 80.
        const Vec2 dip_neg_ext = map_tablet_axis_to_client_dip(
            15000, 2500,
            0, 0, 20000, -10000,
            -1920.0, 0.0, 3840.0, 1080.0,
            300.0, 150.0, 1.5f, true);
        CHECK_NEAR(dip_neg_ext.x, 440.0f, 0.01f);
        CHECK_NEAR(dip_neg_ext.y, 80.0f, 0.01f);
    }
}

TEST_CASE("TabletPacketCoalescer splits contact transitions inside single multi-packet drains", "[input][tablet][coalescer]") {
    TabletPacketCoalescer coalescer;
    Modifiers mods{};

    auto make_pkt = [](float x, float y, float p, bool tip, bool barrel = false, bool eraser = false) {
        RawTabletPacket pkt{};
        pkt.pointer_id = 1;
        pkt.position_dip = {x, y};
        pkt.pressure = p;
        pkt.tip_down = tip;
        pkt.barrel_down = barrel;
        pkt.is_eraser = eraser;
        return pkt;
    };

    SECTION("Single 8-packet drain straddling Hover -> Down -> Drag(x3) -> Up -> Hover preserves all transitions") {
        const RawTabletPacket batch[] = {
            make_pkt(10.0f, 10.0f, 0.0f, false),
            make_pkt(12.0f, 11.0f, 0.0f, false),
            make_pkt(15.0f, 12.0f, 0.18f, true),
            make_pkt(20.0f, 14.0f, 0.45f, true),
            make_pkt(26.0f, 17.0f, 0.72f, true),
            make_pkt(32.0f, 20.0f, 0.30f, true),
            make_pkt(35.0f, 22.0f, 0.0f, false),
            make_pkt(40.0f, 25.0f, 0.0f, false),
        };

        std::vector<PointerEvent> out;
        coalescer.process_packets(batch, mods, out);

        REQUIRE(out.size() == 5u);
        // 1. Coalesced initial hover
        CHECK(out[0].action == PointerAction::Move);
        CHECK(out[0].coalesced.size() == 2u);
        CHECK(out[0].buttons_mask == 0u);
        CHECK_NEAR(out[0].sample.pressure, 0.0f, 1e-6f);

        // 2. Exact stroke-start Down
        CHECK(out[1].action == PointerAction::Down);
        CHECK((out[1].buttons_mask & pointer_buttons::Left) != 0u);
        CHECK_NEAR(out[1].sample.position.x, 15.0f, 1e-4f);
        CHECK_NEAR(out[1].sample.pressure, 0.18f, 1e-4f);

        // 3. Coalesced in-contact drag (3 sub-frame samples preserved in chronological order)
        CHECK(out[2].action == PointerAction::Move);
        REQUIRE(out[2].coalesced.size() == 3u);
        CHECK_NEAR(out[2].coalesced[0].pressure, 0.45f, 1e-4f);
        CHECK_NEAR(out[2].coalesced[1].pressure, 0.72f, 1e-4f);
        CHECK_NEAR(out[2].coalesced[2].pressure, 0.30f, 1e-4f);
        CHECK((out[2].buttons_mask & pointer_buttons::Left) != 0u);

        // 4. Exact stroke-end Up (never lost even though earlier packets in the batch had tip_down=true)
        CHECK(out[3].action == PointerAction::Up);
        CHECK((out[3].buttons_mask & pointer_buttons::Left) == 0u);
        CHECK_NEAR(out[3].sample.pressure, 0.0f, 1e-6f);
        CHECK_NEAR(out[3].sample.position.x, 35.0f, 1e-4f);

        // 5. Trailing hover
        CHECK(out[4].action == PointerAction::Move);
        CHECK(out[4].buttons_mask == 0u);
        CHECK(!coalescer.is_tip_down());
    }

    SECTION("Hovering barrel button does not synthesize tip-down Left contact, and proximity loss mid-stroke emits Cancel") {
        const RawTabletPacket hover_barrel[] = {
            make_pkt(50.0f, 60.0f, 0.0f, false, true, false),
            make_pkt(55.0f, 65.0f, 0.55f, true, false, false),
        };
        std::vector<PointerEvent> out;
        coalescer.process_packets(hover_barrel, mods, out);
        REQUIRE(out.size() == 2u);
        CHECK(out[0].action == PointerAction::Move);
        CHECK((out[0].buttons_mask & pointer_buttons::Barrel) != 0u);
        CHECK((out[0].buttons_mask & pointer_buttons::Left) == 0u);

        CHECK(out[1].action == PointerAction::Down);
        CHECK(coalescer.is_tip_down());

        std::vector<PointerEvent> cancel_out;
        coalescer.set_proximity(false, mods, cancel_out);
        REQUIRE(cancel_out.size() == 1u);
        CHECK(cancel_out[0].action == PointerAction::Cancel);
        CHECK_NEAR(cancel_out[0].sample.pressure, 0.0f, 1e-6f);
        CHECK(!coalescer.in_proximity());
        CHECK(!coalescer.is_tip_down());
    }

    SECTION("Mid-stroke Pen-to-Eraser inversion cleanly terminates Pen stroke before starting Eraser stroke") {
        const RawTabletPacket invert_batch[] = {
            make_pkt(10.0f, 10.0f, 0.5f, true, false, false),
            make_pkt(14.0f, 12.0f, 0.6f, true, false, true),
        };
        std::vector<PointerEvent> out;
        coalescer.process_packets(invert_batch, mods, out);
        REQUIRE(out.size() == 3u);
        CHECK(out[0].action == PointerAction::Down);
        CHECK(out[0].pointer_type == PointerType::Pen);
        CHECK(out[1].action == PointerAction::Up);
        CHECK(out[1].pointer_type == PointerType::Pen);
        CHECK(out[2].action == PointerAction::Down);
        CHECK(out[2].pointer_type == PointerType::Eraser);
        CHECK((out[2].buttons_mask & pointer_buttons::Eraser) != 0u);
    }
}

TEST_CASE("WinTab dynamic packet stride and multi-packet parsing without tangent pressure", "[input][tablet][wintab][regression]") {
    using namespace prismaui::wintab_pkt;

    auto append_val = [](std::vector<uint8_t>& buf, auto val) {
        const size_t pos = buf.size();
        buf.resize(pos + sizeof(val));
        std::memcpy(buf.data() + pos, &val, sizeof(val));
    };

    SECTION("Packet mask without kTangentPressure parses 3 consecutive packets with zero 4-byte shift") {
        const uint32_t mask = kStatus | kTime | kButtons | kX | kY | kNormalPressure | kOrientation;
        const size_t stride = compute_wintab_packet_stride(mask);
        REQUIRE(stride == 36u); // 6*4 + 3*4 = 36 bytes (NOT 40 bytes!)

        std::vector<uint8_t> stream;
        for (int i = 0; i < 3; ++i) {
            append_val(stream, uint32_t(i == 2 ? 0x10u : 0x00u)); // status (eraser on packet 2)
            append_val(stream, uint32_t(1000 + i * 5));           // time_ms
            append_val(stream, uint32_t(1u + i));                 // buttons
            append_val(stream, int32_t(10000 + i * 250));         // x
            append_val(stream, int32_t(20000 + i * 500));         // y
            append_val(stream, uint32_t(512u + i * 200u));        // normal_pressure
            append_val(stream, int32_t(900 + i * 10));            // orient_azimuth
            append_val(stream, int32_t(450 + i * 20));            // orient_altitude
            append_val(stream, int32_t(15 + i * 5));              // orient_twist
        }
        REQUIRE(stream.size() == 3u * stride);

        for (int i = 0; i < 3; ++i) {
            ParsedWinTabPacket pkt{};
            REQUIRE(parse_wintab_packet_bytes(
                std::span<const uint8_t>(stream.data() + static_cast<size_t>(i) * stride, stride),
                mask, pkt));
            CHECK(pkt.status == uint32_t(i == 2 ? 0x10u : 0x00u));
            CHECK(pkt.time_ms == uint32_t(1000 + i * 5));
            CHECK(pkt.buttons == uint32_t(1u + i));
            CHECK(pkt.x == int32_t(10000 + i * 250));
            CHECK(pkt.y == int32_t(20000 + i * 500));
            CHECK(pkt.normal_pressure == uint32_t(512u + i * 200u));
            CHECK(pkt.tangent_pressure == 0u);
            CHECK(pkt.orient_azimuth == int32_t(900 + i * 10));
            CHECK(pkt.orient_altitude == int32_t(450 + i * 20));
            CHECK(pkt.orient_twist == int32_t(15 + i * 5));
        }
    }

    SECTION("Packet mask with kTangentPressure parses 40-byte stride and rejects truncated buffers") {
        const uint32_t mask = kStatus | kTime | kButtons | kX | kY | kNormalPressure | kTangentPressure | kOrientation;
        const size_t stride = compute_wintab_packet_stride(mask);
        REQUIRE(stride == 40u);

        std::vector<uint8_t> buf;
        append_val(buf, uint32_t(0u));
        append_val(buf, uint32_t(42u));
        append_val(buf, uint32_t(1u));
        append_val(buf, int32_t(500));
        append_val(buf, int32_t(600));
        append_val(buf, uint32_t(4096u));
        append_val(buf, uint32_t(777u));
        append_val(buf, int32_t(1200));
        append_val(buf, int32_t(600));
        append_val(buf, int32_t(90));
        REQUIRE(buf.size() == 40u);

        ParsedWinTabPacket pkt{};
        REQUIRE(parse_wintab_packet_bytes(buf, mask, pkt));
        CHECK(pkt.normal_pressure == 4096u);
        CHECK(pkt.tangent_pressure == 777u);
        CHECK(pkt.orient_azimuth == 1200);
        CHECK(pkt.orient_twist == 90);

        // Truncated buffer must fail cleanly instead of reading past bounds
        CHECK(!parse_wintab_packet_bytes(std::span<const uint8_t>(buf.data(), 36u), mask, pkt));
    }
}

TEST_CASE("Win32 mouse suppression recovers from stale WinTab proximity without freezing clicks", "[input][tablet][wintab][regression]") {
    constexpr uint64_t kTimeoutUs = 120000ull;

    // 1. Synthetic pen/touch mouse messages are always suppressed regardless of WinTab state
    CHECK(evaluate_win32_mouse_suppression(true, false, false, false, 500000ull, 0ull, kTimeoutUs)
          == MouseSuppressionDecision::SuppressSyntheticPenOrTouch);

    // 2. Real mouse with no active WinTab context is always allowed
    CHECK(evaluate_win32_mouse_suppression(false, false, true, true, 500000ull, 499000ull, kTimeoutUs)
          == MouseSuppressionDecision::AllowMouse);

    // 3. Real mouse while WinTab is open but pen is NOT in proximity is allowed
    CHECK(evaluate_win32_mouse_suppression(false, true, false, false, 500000ull, 499000ull, kTimeoutUs)
          == MouseSuppressionDecision::AllowMouse);

    // 4. Active WinTab stream (packet arrived 20ms ago < 120ms) suppresses duplicate system mouse
    CHECK(evaluate_win32_mouse_suppression(false, true, true, true, 500000ull, 480000ull, kTimeoutUs)
          == MouseSuppressionDecision::SuppressActiveWinTab);

    // 5. Stale WinTab proximity (driver missed WT_PROXIMITY(0), last packet 250ms ago >= 120ms)
    //    MUST recover and allow real physical mouse clicks instead of freezing the UI!
    CHECK(evaluate_win32_mouse_suppression(false, true, true, false, 750000ull, 500000ull, kTimeoutUs)
          == MouseSuppressionDecision::RecoverStaleWinTabAndAllowMouse);

    // 6. Stuck proximity at startup (in_proximity=true, last_wintab_packet_us=0) MUST recover immediately
    CHECK(evaluate_win32_mouse_suppression(false, true, true, false, 100000ull, 0ull, kTimeoutUs)
          == MouseSuppressionDecision::RecoverStaleWinTabAndAllowMouse);
}
