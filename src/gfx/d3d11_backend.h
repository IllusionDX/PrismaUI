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

class D3D11Backend final : public Renderer, public GpuContext {
public:
    D3D11Backend() = default;
    ~D3D11Backend() override;

    bool initialize(HWND hwnd, int phys_w, int phys_h);

    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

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

    struct ClipStatePx {
        D3D11_RECT scissor{0, 0, 0, 0};
        Rect r0_rect{};
        Corners r0_radii{};
        Rect r1_rect{};
        Corners r1_radii{};
    };

    struct QuadInstance {
        float rect[4];
        float inner_rect[4];
        float bg_start[4];
        float bg_end[4];
        float border_color[4];
        float radii[4];
        float params[4];
    };

    struct TexInstance {
        float rect[4];
        float uv_rect[4];
        float tint[4];
        float params[4]; // x=px_range, y=atlas_w, z=atlas_h, w=mode (0=straight, 1=msdf, 2=premul)
    };

    struct MeshVertex {
        float pos[2];
        float color[4];
    };

    struct LayerTarget {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        int width = 0;
        int height = 0;
    };

    struct ActiveLayer {
        size_t pool_index = 0;
        float opacity = 1.0f;
        ClipStatePx parent_clip{};
    };

    bool create_render_target();
    bool create_pipelines();
    bool ensure_instance_capacity(size_t count);
    bool ensure_tex_instance_capacity(size_t count);
    bool ensure_mesh_vertex_capacity(size_t count);
    bool ensure_layer_target(size_t idx);
    void flush_quad_batch(const ClipStatePx& cs);
    void flush_tex_batch(const ClipStatePx& cs, ID3D11ShaderResourceView* srv, bool nearest, bool is_msdf);
    void flush_mesh_batch(const ClipStatePx& cs);
    void bind_ui_state(ID3D11RenderTargetView* active_rtv);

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
    Microsoft::WRL::ComPtr<ID3D11VertexShader> mesh_vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> mesh_ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> mesh_layout_;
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
    Microsoft::WRL::ComPtr<ID3D11Buffer> mesh_vb_;
    size_t mesh_vertex_capacity_ = 0;
    std::vector<MeshVertex> mesh_batch_;
    std::vector<LayerTarget> layer_pool_;
    std::vector<uint8_t> upload_repack_;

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
