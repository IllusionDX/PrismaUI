#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace pui {

/// High-speed CPU BGRA8 software renderer + Win32 GDI DIBSection presenter.
/// Implements the exact same atomic Scene & GpuContext interface as D3D11Backend:
/// - Integer fixed-point alpha blending + 3-region interior span fills for rounded/gradient quads
/// - 256-entry LUT analytical drop shadows with flat-edge fast paths
/// - Fixed-point 16.16 UV texture/glyph rasterizer
/// - Persistent Win32 GDI CreateDIBSection + BitBlt (works on any Windows without a GPU)
class SoftwareBackend final : public Renderer, public GpuContext {
public:
    using PresentCallback = std::function<void(const uint32_t* pixels, int w, int h,
                                               int dx, int dy, int dw, int dh)>;

    explicit SoftwareBackend(void* native_hwnd = nullptr,
                             void* native_display = nullptr,
                             PresentCallback custom_present = nullptr);
    ~SoftwareBackend() override;

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::Software; }
    const char* backend_name() const override {
#ifdef _WIN32
        return "Software GDI";
#else
        return "Software CPU";
#endif
    }
    void* native_device() const override { return nullptr; }
    void* native_context() const override { return nullptr; }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

    // Readback for headless pixel-verification tests (BGRA8: 0xAARRGGBB).
    int width() const { return width_; }
    int height() const { return height_; }
    uint32_t pixel_bgra(int x, int y) const;
    Rect last_dirty_rect_px() const { return last_dirty_px_; }
    void invalidate_all() { full_dirty_ = true; }

private:
    struct SoftTexture {
        int width = 0;
        int height = 0;
        uint64_t version = 1;
        std::vector<uint8_t> rgba8;
    };

    struct CmdSnapshot {
        uint64_t hash = 0;
        Rect phys_bounds{};
    };

    void release_dib();
    CmdSnapshot snapshot_command(const SceneCommand& cmd, float dpi_scale) const;
    void draw_quad(const QuadPrimitive& q, Rect clip, Rect rounded_clip, Corners clip_radii, float scale);
    void draw_shadow(const ShadowPrimitive& s, Rect clip, float scale);
    void draw_texture(const TextureQuadPrimitive& tq, Rect clip, Rect rounded_clip, Corners clip_radii, float scale);
    void draw_msdf_icon(const MsdfIconPrimitive& icon, Rect clip, float scale);
    void draw_cpu_fb(const CpuFramebufferPrimitive& fb, Rect clip, float scale);
    void draw_line(const LinePrimitive& ln, Rect clip, float scale);

    void* hwnd_ = nullptr;
    void* native_display_ = nullptr;
    PresentCallback custom_present_;
    void* mem_dc_ = nullptr;
    void* dib_bitmap_ = nullptr;
    void* old_bitmap_ = nullptr;
    uint32_t* pixels_ = nullptr; // points to DIBSection bits (when hwnd_ != nullptr) or fallback_fb_
    std::vector<uint32_t> fallback_fb_;

    int width_ = 0;
    int height_ = 0;
    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, SoftTexture> textures_;

    // Dirty-rect tracking for partial CPU rasterization & partial GDI BitBlt
    bool full_dirty_ = true;
    uint32_t last_clear_px_ = 0;
    std::vector<CmdSnapshot> prev_snapshots_;
    std::vector<CmdSnapshot> curr_snapshots_;
    Rect last_dirty_px_{};
};

} // namespace pui
