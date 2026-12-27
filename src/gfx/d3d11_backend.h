#pragma once

#ifdef _WIN32

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace pui {

/// Direct3D 11 atomic single-pass renderer with:
/// - Instanced SDF uber-shader for rounded rects (independent 4 corners), crisp pixel-snapped borders,
///   vertical/horizontal gradients with IGN micro-dither, and analytical single-pass drop shadows.
/// - Shared ID3D11Device lent to user code so custom canvases, textures, and shaders draw zero-copy
///   in the exact same frame pass.
class D3D11Backend final : public Renderer, public GpuContext {
public:
    D3D11Backend() = default;
    ~D3D11Backend() override;

    bool initialize(HWND hwnd, int phys_w, int phys_h);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::D3D11; }
    const char* backend_name() const override { return "Direct3D 11"; }
    void* native_device() const override { return device_.Get(); }
    void* native_context() const override { return context_.Get(); }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

    uint32_t last_draw_call_count() const { return last_draw_calls_; }

private:
    struct GpuTextureEntry {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        int width = 0;
        int height = 0;
    };

    // Per-instance payload for the instanced SDF uber-shader (StructuredBuffer<QuadInstance>).
    struct QuadInstance {
        float rect[4];         // screen px: x, y, w, h (expanded for shadows)
        float inner_rect[4];   // for shadows: original box x, y, w, h; unused for normal quads
        float bg_start[4];     // rgba
        float bg_end[4];       // rgba
        float border_color[4]; // rgba
        float radii[4];        // tr, br, tl, bl (px)
        float params[4];       // border_width, blur_sigma, mode (0=quad, 1=shadow), grad_dir (0=none,1=v,2=h)
    };

    // Per-instance payload for instanced TextureQuad & MsdfIcon batching (FL10_0+ classic VB).
    struct TexInstance {
        float rect[4];    // screen px: x, y, w, h
        float uv_rect[4]; // u0, v0, u1, v1
        float tint[4];    // r, g, b, a
        float params[4];  // msdf_px_range, atlas_w, atlas_h, is_msdf (0=tex, 1=msdf)
    };

    bool create_render_target();
    bool create_pipelines();
    bool ensure_instance_capacity(size_t count);
    bool ensure_tex_instance_capacity(size_t count);
    void flush_quad_batch(const D3D11_RECT& scissor, Rect clip_px, Corners clip_radii_px);
    void flush_tex_batch(const D3D11_RECT& scissor, Rect clip_px, Corners clip_radii_px,
                         ID3D11ShaderResourceView* srv, bool nearest, bool is_msdf);
    void bind_ui_state();

    HWND hwnd_ = nullptr;
    int width_ = 1;
    int height_ = 1;
    uint32_t last_draw_calls_ = 0;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> uber_vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> uber_ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> uber_layout_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> tex_inst_vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> tex_inst_ps_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> msdf_inst_ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> tex_inst_layout_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> quad_vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> tex_ps_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> line_ps_;

    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_params_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> instance_vb_;
    size_t instance_capacity_ = 0;
    std::vector<QuadInstance> quad_batch_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> tex_instance_vb_;
    size_t tex_instance_capacity_ = 0;
    std::vector<TexInstance> tex_batch_;

    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_state_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_state_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> linear_sampler_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> point_sampler_;

    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, GpuTextureEntry> textures_;
    TextureHandle cpu_upload_tex_{};
};

} // namespace pui

#endif // _WIN32
