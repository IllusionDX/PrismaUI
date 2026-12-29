#pragma once

#if defined(__APPLE__)

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace prismaui {

/// Native macOS Metal atomic single-pass renderer.
/// Full feature parity with D3D11/OpenGL3/WebGPU: 4-corner SDF quads, analytical shadows,
/// IGN micro-dithered gradients, median-of-3 MSDF icons, premultiplied alpha, lines, CPU framebuffers,
/// and dual nested rounded SDF clipping.
/// Zero singletons: owns its `MTLDevice`, `MTLCommandQueue`, and pipelines per instance (VST3-safe).
class MetalBackend final : public Renderer, public GpuContext {
public:
    MetalBackend();
    ~MetalBackend() override;

    bool initialize(void* ca_metal_layer, int phys_w, int phys_h);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::Metal; }
    const char* backend_name() const override { return "Metal"; }
    void* native_device() const override;          // id<MTLDevice>
    void* native_context() const override;         // id<MTLCommandQueue>
    void* active_render_encoder() const override;  // id<MTLRenderCommandEncoder> during CustomGpuDraw

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    TextureHandle create_texture(const TextureDesc& desc) override;
    bool update_texture(TextureHandle tex, int x, int y, int w, int h,
                        const void* data, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

private:
    struct MetalState;
    std::unique_ptr<MetalState> mtl_;

    int width_ = 1;
    int height_ = 1;
    bool last_vsync_ = true;
    uint64_t next_tex_id_ = 1;
    TextureHandle cpu_upload_tex_{};
};

} // namespace prismaui

#endif // __APPLE__
