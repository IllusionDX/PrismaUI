#pragma once

#ifdef __EMSCRIPTEN__

#include <GLES3/gl3.h>
#include <emscripten/html5.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace prismaui {

/// WebAssembly WebGL 2.0 (GLSL ES 3.00) atomic single-pass renderer.
/// Full feature parity with D3D11/OpenGL3: 4-corner SDF quads, analytical drop shadows,
/// IGN micro-dithered gradients, median-of-3 MSDF icons, premultiplied alpha, and dual rounded SDF clipping.
class WebGL2Backend final : public Renderer, public GpuContext {
public:
    WebGL2Backend() = default;
    ~WebGL2Backend() override;

    bool initialize(const std::string& canvas_selector, int phys_w, int phys_h);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::WebGL2; }
    const char* backend_name() const override { return "WebGL 2.0"; }
    void* native_device() const override { return reinterpret_cast<void*>(static_cast<intptr_t>(ctx_)); }
    void* native_context() const override { return reinterpret_cast<void*>(static_cast<intptr_t>(ctx_)); }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    TextureHandle create_texture(const TextureDesc& desc) override;
    bool update_texture(TextureHandle tex, int x, int y, int w, int h,
                        const void* data, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

private:
    struct ClipStatePx {
        Rect scissor{};
        Rect r0_rect{};
        Corners r0_radii{};
        Rect r1_rect{};
        Corners r1_radii{};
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
        GLuint gl_id = 0;
        int width = 0;
        int height = 0;
        TextureFormat format = TextureFormat::Rgba8Unorm;
    };

    bool create_pipelines();
    void make_current() const;
    void bind_ui_state();
    void flush_quad_batch(const ClipStatePx& cs);
    void flush_tex_batch(const ClipStatePx& cs, GLuint tex_id, bool nearest, bool is_msdf);
    void emit_quad_verts(const float rect[4], const float inner_rect[4],
                         const float bg0[4], const float bg1[4],
                         const float border[4], const float radii[4], const float params[4]);
    void emit_tex_verts(float x, float y, float w, float h,
                        float u0, float v0, float u1, float v1,
                        const float tint[4], const float params[4]);

    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx_ = 0;
    int width_ = 1;
    int height_ = 1;

    GLuint quad_prog_ = 0;
    GLuint tex_prog_ = 0;
    GLuint msdf_prog_ = 0;
    GLuint line_prog_ = 0;

    GLuint quad_vao_ = 0, quad_vbo_ = 0;
    GLuint tex_vao_ = 0, tex_vbo_ = 0;
    GLuint line_vao_ = 0, line_vbo_ = 0;

    GLint u_quad_viewport_ = -1, u_quad_clip_rect_ = -1, u_quad_clip_radii_ = -1;
    GLint u_quad_outer_rect_ = -1, u_quad_outer_radii_ = -1;
    GLint u_tex_viewport_ = -1, u_tex_clip_rect_ = -1, u_tex_clip_radii_ = -1;
    GLint u_tex_outer_rect_ = -1, u_tex_outer_radii_ = -1, u_tex_sampler_ = -1;
    GLint u_msdf_viewport_ = -1, u_msdf_clip_rect_ = -1, u_msdf_clip_radii_ = -1;
    GLint u_msdf_outer_rect_ = -1, u_msdf_outer_radii_ = -1, u_msdf_sampler_ = -1;
    GLint u_line_viewport_ = -1, u_line_clip_rect_ = -1, u_line_clip_radii_ = -1;
    GLint u_line_outer_rect_ = -1, u_line_outer_radii_ = -1;
    GLint u_line_seg_ = -1, u_line_color_ = -1, u_line_thickness_ = -1;

    std::vector<QuadVertex> quad_verts_;
    std::vector<TexVertex> tex_verts_;
    std::vector<ClipStatePx> scaled_clips_;
    std::vector<uint32_t> cmd_order_;
    SceneCoalesceScratch coalesce_scratch_;

    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, GpuTextureEntry> textures_;
    TextureHandle cpu_upload_tex_{};
};

} // namespace prismaui

#endif // __EMSCRIPTEN__
