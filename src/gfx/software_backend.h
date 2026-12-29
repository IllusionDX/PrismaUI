#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>
#include "renderer.h"
#include "software_simd.h"

namespace prismaui {

class SoftwareBackend final : public Renderer, public GpuContext {
public:
    using PresentCallback = std::function<void(const uint32_t* pixels, int w, int h,
                                               int dx, int dy, int dw, int dh)>;

    explicit SoftwareBackend(void* native_hwnd = nullptr,
                             void* native_display = nullptr,
                             PresentCallback custom_present = nullptr,
                             std::shared_ptr<SharedGpuDevice> shared_dev = nullptr);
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
    void* native_device() const override { return shared_dev_.get(); }
    void* native_context() const override { return pixels_; }
    std::shared_ptr<SharedGpuDevice> shared_device() const override;

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;
    TextureHandle create_texture(const TextureDesc& desc) override;
    bool update_texture(TextureHandle tex, int x, int y, int w, int h,
                        const void* data, int stride_bytes) override;
    TextureHandle import_native_texture(const NativeTextureImportDesc& desc) override;
    void release_imported_texture(TextureHandle& tex) override;
    void* native_texture_resource(TextureHandle tex) const override;
    void* native_texture_render_target(TextureHandle tex) const override;

    int width() const { return width_; }
    int height() const { return height_; }
    uint32_t pixel_bgra(int x, int y) const;
    Rect last_dirty_rect_px() const { return last_dirty_px_; }
    void invalidate_all() { full_dirty_ = true; }

    static bool is_simd_supported(SoftwareSimdIsa isa) noexcept { return is_software_simd_supported(isa); }
    static SoftwareSimdIsa best_simd_isa() noexcept { return detect_best_software_simd_isa(); }
    void set_simd_isa(SoftwareSimdIsa isa) noexcept;
    SoftwareSimdIsa active_simd_isa() const noexcept { return simd_ops_->isa; }
    const char* active_simd_name() const noexcept { return simd_ops_->name; }

private:
    struct SoftTexture {
        int width = 0;
        int height = 0;
        TextureFormat format = TextureFormat::Rgba8Unorm;
        bool imported = false;
        uint64_t version = 1;
        std::vector<uint8_t> rgba8;
        std::vector<uint8_t> raw_storage;
        void* external_ptr = nullptr;
    };

    struct SharedState final : public SharedGpuDevice {
        uint64_t next_tex_id = 1;
        std::unordered_map<uint64_t, SoftTexture> textures;
        GpuBackendKind backend_kind() const override { return GpuBackendKind::Software; }
        void* native_device() const override { return const_cast<SharedState*>(this); }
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

    [[maybe_unused]] void* hwnd_ = nullptr;
    [[maybe_unused]] void* native_display_ = nullptr;
    PresentCallback custom_present_;
    [[maybe_unused]] void* mem_dc_ = nullptr;
    [[maybe_unused]] void* dib_bitmap_ = nullptr;
    [[maybe_unused]] void* old_bitmap_ = nullptr;
    uint32_t* pixels_ = nullptr;
    bool in_transparent_layer_ = false;
    std::vector<uint32_t> fallback_fb_;
    std::vector<LayerFrame> layer_stack_;

    int width_ = 0;
    int height_ = 0;
    std::shared_ptr<SharedState> shared_dev_;

    bool full_dirty_ = true;
    float last_dpi_scale_ = 0.0f;
    uint32_t last_clear_px_ = 0;
    std::vector<CmdSnapshot> prev_snapshots_;
    std::vector<CmdSnapshot> curr_snapshots_;
    Rect last_dirty_px_{};
    const SoftwareSimdOps* simd_ops_ = nullptr;
};

} // namespace prismaui
