#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace pui {

class SoftwareBackend final : public Renderer, public GpuContext {
public:
    using PresentCallback = std::function<void(const uint32_t* pixels, int w, int h,
                                               int dx, int dy, int dw, int dh)>;

    explicit SoftwareBackend(void* native_hwnd = nullptr,
                             void* native_display = nullptr,
                             PresentCallback custom_present = nullptr);
    ~SoftwareBackend() override;

    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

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

    struct LayerFrame {
        uint32_t* saved_pixels = nullptr;
        bool saved_in_layer = false;
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        float opacity = 1.0f;
        std::vector<uint32_t> buffer;
    };

    struct ClipMaskPx {
        Rect scissor{};
        Rect r0_rect{};
        Corners r0_radii{};
        Rect r1_rect{};
        Corners r1_radii{};
        bool has_r0 = false;
        bool has_r1 = false;

        bool has_any_rounded() const { return has_r0 || has_r1; }
        uint8_t coverage(float px_center, float py_center) const;
    };

    void release_dib();
    CmdSnapshot snapshot_command(const SceneCommand& cmd, const Scene& scene, float dpi_scale) const;
    void draw_quad(const QuadPrimitive& q, const ClipMaskPx& cm, float scale);
    void draw_shadow(const ShadowPrimitive& s, const ClipMaskPx& cm, float scale);
    void draw_texture(const TextureQuadPrimitive& tq, const ClipMaskPx& cm, float scale);
    void draw_msdf_icon(const MsdfIconPrimitive& icon, const ClipMaskPx& cm, float scale);
    void draw_cpu_fb(const CpuFramebufferPrimitive& fb, const ClipMaskPx& cm, float scale);
    void draw_line(const LinePrimitive& ln, const ClipMaskPx& cm, float scale);
    void draw_triangle_mesh(const TriangleMeshPrimitive& mesh, const std::vector<PathVertex>& verts,
                            const ClipMaskPx& cm, float scale);

    void* hwnd_ = nullptr;
    void* native_display_ = nullptr;
    PresentCallback custom_present_;
    void* mem_dc_ = nullptr;
    void* dib_bitmap_ = nullptr;
    void* old_bitmap_ = nullptr;
    uint32_t* pixels_ = nullptr;
    bool in_transparent_layer_ = false;
    std::vector<uint32_t> fallback_fb_;
    std::vector<LayerFrame> layer_stack_;

    int width_ = 0;
    int height_ = 0;
    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, SoftTexture> textures_;

    bool full_dirty_ = true;
    uint32_t last_clear_px_ = 0;
    std::vector<CmdSnapshot> prev_snapshots_;
    std::vector<CmdSnapshot> curr_snapshots_;
    Rect last_dirty_px_{};
};

} // namespace pui
