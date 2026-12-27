#pragma once

#if defined(__EMSCRIPTEN__) && defined(PRISMAUI_HAS_WEBGPU)

#include <webgpu/webgpu.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace pui {

/// WebAssembly WebGPU (WGSL) atomic single-pass renderer.
/// Uses Emscripten's pre-initialized WebGPU device (`emscripten_webgpu_get_device()`) and
/// WGSL pipelines for 4-corner SDF quads, analytical shadows, IGN micro-dithered gradients,
/// premultiplied alpha blending, rounded SDF clipping, and MSDF icons.
/// If the browser lacks WebGPU, `initialize()` returns false cleanly for WebGL2/Software fallback.
class WebGPUBackend final : public Renderer, public GpuContext {
public:
    WebGPUBackend() = default;
    ~WebGPUBackend() override;

    bool initialize(const std::string& canvas_selector, int phys_w, int phys_h);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::WebGPU; }
    const char* backend_name() const override { return "WebGPU"; }
    void* native_device() const override { return device_; }
    void* native_context() const override { return queue_; }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

private:
    struct Uniforms {
        float viewport[4];   // w, h, 0, 0
        float clip_rect[4];  // x, y, w, h
        float clip_radii[4]; // tr, br, tl, bl
    };

    struct QuadVertex {
        float pos[2];
        float uv[2];
        float rect[4];
        float inner_rect[4];
        float bg_start[4];
        float bg_end[4];
        float border_color[4];
        float radii[4];
        float params[4];
    };

    struct TexVertex {
        float pos[2];
        float uv[2];
        float tint[4];
        float params[4];
    };

    struct GpuTextureEntry {
        WGPUTexture texture = nullptr;
        WGPUTextureView view = nullptr;
        WGPUBindGroup bind_linear = nullptr;
        WGPUBindGroup bind_nearest = nullptr;
        int width = 0;
        int height = 0;
    };

    bool create_swapchain();
    bool create_pipelines();

    std::string canvas_selector_;
    int width_ = 1;
    int height_ = 1;

    WGPUInstance instance_ = nullptr;
    WGPUSurface surface_ = nullptr;
    WGPUDevice device_ = nullptr;
    WGPUQueue queue_ = nullptr;
    WGPUSwapChain swapchain_ = nullptr;

    WGPUBuffer uniform_buf_ = nullptr;
    WGPUBuffer quad_vb_ = nullptr;
    size_t quad_vb_cap_ = 0;
    WGPUBuffer tex_vb_ = nullptr;
    size_t tex_vb_cap_ = 0;

    WGPUSampler linear_sampler_ = nullptr;
    WGPUSampler nearest_sampler_ = nullptr;

    WGPUBindGroupLayout uniform_bgl_ = nullptr;
    WGPUBindGroupLayout tex_bgl_ = nullptr;
    WGPUBindGroup uniform_bg_ = nullptr;

    WGPURenderPipeline quad_pipeline_ = nullptr;
    WGPURenderPipeline tex_pipeline_ = nullptr;
    WGPURenderPipeline msdf_pipeline_ = nullptr;

    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, GpuTextureEntry> textures_;
    TextureHandle cpu_upload_tex_{};
};

} // namespace pui

#endif // __EMSCRIPTEN__ && PRISMAUI_HAS_WEBGPU
