#pragma once

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "prismaui/prismaui.h"
#include "../src/gfx/software_backend.h"
#include "../src/platform/platform_factory.h"
#if defined(_WIN32) || defined(__linux__)
#include "../src/gfx/vulkan_backend.h"
#endif
#ifdef _WIN32
#include "../src/gfx/d3d11_backend.h"
#include "../src/gfx/gl3_backend.h"
#include "../src/platform/dwrite_rasterizer.h"
#endif

#define CHECK_NEAR(a, b, eps) \
    CHECK(static_cast<double>(a) == Catch::Approx(static_cast<double>(b)).margin(static_cast<double>(eps)))

namespace prismaui::test_support {

class HeadlessWindow : public Window {
public:
    explicit HeadlessWindow(GpuContext& gpu) : gpu_(gpu) {}
    Size viewport_size() const override { return {800, 600}; }
    float dpi_scale() const override { return 1.0f; }
    GpuContext& gpu() override { return gpu_; }
    Vec2 mouse_position() const override { return mouse_; }
    void set_cursor(CursorKind c) override { cursor_ = c; }
    void capture_mouse(uint64_t id) override { captured_ = id; }
    void release_mouse() override { captured_ = 0; }
    uint64_t captured_hitbox() const override { return captured_; }
    void request_redraw() override {}

    void post_to_ui(std::function<void()> task) override {
        if (!task) return;
        std::lock_guard<std::mutex> lock(ui_task_mtx_);
        ui_tasks_.push_back(std::move(task));
    }

    size_t drain_ui_tasks() {
        std::vector<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(ui_task_mtx_);
            batch.swap(ui_tasks_);
        }
        for (auto& fn : batch) {
            if (fn) fn();
        }
        return batch.size();
    }

    TimerId set_timeout(uint32_t delay_ms, TimerCallback cb) override {
        if (!cb) return 0;
        TimerId id = next_timer_id_++;
        timers_.push_back({id, std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms), false, std::move(cb)});
        return id;
    }

    void cancel_timer(TimerId id) override {
        for (auto& t : timers_) {
            if (t.id == id) t.cancelled = true;
        }
    }

    size_t fire_due_timers() {
        size_t fired = 0;
        const auto now = std::chrono::steady_clock::now();
        for (size_t i = 0; i < timers_.size(); ++i) {
            if (timers_[i].cancelled || timers_[i].due > now) continue;
            timers_[i].cancelled = true;
            auto cb = timers_[i].cb;
            if (cb) {
                cb(*this);
                ++fired;
            }
        }
        return fired;
    }

    void* sync_child_viewport_surface(uint64_t elem_id, Rect bounds_dip, bool visible) override {
        auto& slot = child_surfaces_[elem_id];
        if (!slot.handle) {
            slot.handle = reinterpret_cast<void*>(static_cast<uintptr_t>(0xBEEF0000ull + elem_id));
        }
        slot.bounds = bounds_dip;
        slot.visible = visible;
        return slot.handle;
    }

    struct MockChildSurface {
        void* handle = nullptr;
        Rect bounds{};
        bool visible = false;
    };

    ExternalDragResult start_external_file_drag(const FileDragOptions& drag) override {
        last_file_drag_ = drag;
        ++external_drag_calls_;
        return mock_external_drag_result_;
    }

    Vec2 mouse_{};
    CursorKind cursor_ = CursorKind::Default;
    uint64_t captured_ = 0;
    std::unordered_map<uint64_t, MockChildSurface> child_surfaces_;
    FileDragOptions last_file_drag_{};
    uint32_t external_drag_calls_ = 0;
    ExternalDragResult mock_external_drag_result_ = ExternalDragResult::Copied;
private:
    struct MockTimer {
        TimerId id = 0;
        std::chrono::steady_clock::time_point due{};
        bool cancelled = false;
        TimerCallback cb;
    };
    GpuContext& gpu_;
    std::mutex ui_task_mtx_;
    std::vector<std::function<void()>> ui_tasks_;
    TimerId next_timer_id_ = 1;
    std::vector<MockTimer> timers_;
};

class MockFontRasterizer final : public FontRasterizer {
public:
    int rasterize_calls = 0;

    FontMetrics measure_font(const FontKey& font, float /*dpi_scale*/) override {
        return {font.size_px * 0.8f, font.size_px * 0.2f, font.size_px * 1.25f};
    }

    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override {
        ++rasterize_calls;
        RasterizedGlyph g{};
        g.metrics.advance_x = font.size_px * 0.6f;
        if (codepoint <= 0x20u) return g;
        int w = std::max(1, static_cast<int>(std::lround(font.size_px * 0.5f * dpi_scale)));
        int h = std::max(1, static_cast<int>(std::lround(font.size_px * 0.7f * dpi_scale)));
        g.metrics.width_px = w;
        g.metrics.height_px = h;
        g.metrics.bearing_x_px = 0.0f;
        g.metrics.bearing_y_px = static_cast<float>(h);
        g.alpha8.assign(static_cast<size_t>(w) * h, 255);
        return g;
    }
};

class ColorGlyphMockRasterizer final : public FontRasterizer {
public:
    bool supports_subpixel_positioning() const override { return true; }
    FontMetrics measure_font(const FontKey& font, float) override {
        return {font.size_px * 0.8f, font.size_px * 0.2f, font.size_px * 1.25f};
    }

    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override {
        return rasterize_glyph_by_id(font, codepoint, dpi_scale, 0, codepoint);
    }

    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t subpixel_phase, uint32_t /*fallback_cp*/) override {
        last_subpixel_phase = subpixel_phase;
        RasterizedGlyph g{};
        int w = std::max(4, static_cast<int>(std::lround(font.size_px * 0.5f * dpi_scale)));
        int h = std::max(6, static_cast<int>(std::lround(font.size_px * 0.8f * dpi_scale)));
        g.metrics.width_px = w;
        g.metrics.height_px = h;
        g.metrics.bearing_x_px = 0.0f;
        g.metrics.bearing_y_px = static_cast<float>(h);
        // Make '1' narrower than '8' when proportional so tabular_nums equalization is verifiable!
        g.metrics.advance_x = (glyph_id == '1') ? (font.size_px * 0.35f) : (font.size_px * 0.60f);

        if (glyph_id == 0x1F525u) { // Color emoji glyph (solid bright orange-red #FF6600)
            g.is_color = true;
            g.rgba8.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
            for (size_t i = 0; i < static_cast<size_t>(w) * static_cast<size_t>(h); ++i) {
                g.rgba8[i * 4 + 0] = 0xFFu;
                g.rgba8[i * 4 + 1] = 0x66u;
                g.rgba8[i * 4 + 2] = 0x00u;
                g.rgba8[i * 4 + 3] = 0xFFu;
            }
        } else {
            g.alpha8.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 255u);
        }
        return g;
    }

    uint8_t last_subpixel_phase = 0;
};

class LigatureMockRasterizer final : public FontRasterizer {
public:
    FontMetrics measure_font(const FontKey& font, float) override {
        return {font.size_px * 0.8f, font.size_px * 0.2f, font.size_px * 1.25f};
    }

    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override {
        return rasterize_glyph_by_id(font, codepoint, dpi_scale, 0, codepoint);
    }

    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t /*subpixel_phase*/, uint32_t /*fallback_cp*/) override {
        RasterizedGlyph g{};
        const bool is_fi_lig = (glyph_id == 0xFB01u);
        const float adv = is_fi_lig ? (font.size_px * 1.2f) : (font.size_px * 0.6f);
        const int w = std::max(4, static_cast<int>(std::lround(adv * 0.85f * dpi_scale)));
        const int h = std::max(6, static_cast<int>(std::lround(font.size_px * 0.8f * dpi_scale)));
        g.metrics.width_px = w;
        g.metrics.height_px = h;
        g.metrics.bearing_x_px = 0.0f;
        g.metrics.bearing_y_px = static_cast<float>(h);
        g.metrics.advance_x = adv;
        g.alpha8.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 255u);
        return g;
    }

    bool shape_text_run(std::string_view utf8, const FontKey& font, float /*dpi_scale*/,
                        std::vector<ShapedGlyph>& out_glyphs) override {
        out_glyphs.clear();
        size_t i = 0;
        while (i < utf8.size()) {
            if (i + 1 < utf8.size() && utf8[i] == 'f' && utf8[i + 1] == 'i') {
                ShapedGlyph sg{};
                sg.glyph_id = 0xFB01u;
                sg.codepoint = 0xFB01u;
                sg.cluster_byte = static_cast<uint32_t>(i);
                sg.x_advance = font.size_px * 1.2f;
                sg.is_glyph_index = true;
                out_glyphs.push_back(sg);
                i += 2;
                continue;
            }
            const size_t next = utf8_next_char_boundary(utf8, i);
            ShapedGlyph sg{};
            sg.glyph_id = static_cast<uint8_t>(utf8[i]);
            sg.codepoint = static_cast<uint8_t>(utf8[i]);
            sg.cluster_byte = static_cast<uint32_t>(i);
            sg.x_advance = font.size_px * 0.6f;
            sg.is_glyph_index = false;
            out_glyphs.push_back(sg);
            i = std::max(i + 1, next);
        }
        return true;
    }
};

} // namespace prismaui::test_support
