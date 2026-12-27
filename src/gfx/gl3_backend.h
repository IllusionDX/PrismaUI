#pragma once

#ifdef _WIN32

#include <windows.h>
#include <GL/gl.h>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace pui {

/// OpenGL 3.0 / 3.1 (GLSL 130) atomic single-pass renderer with zero external loader dependencies.
/// Uses per-instance-owned WGL context & function pointers (zero singletons, VST3-safe) and
/// dynamic triangle-batch VBOs for 1-draw-call batching of quads, shadows, glyphs, and MSDF icons
/// on any OpenGL 3.0/3.1+ GPU (including Intel HD 2000/3000).
class GL3Backend final : public Renderer, public GpuContext {
public:
    GL3Backend();
    ~GL3Backend() override;

    bool initialize(HWND hwnd, int phys_w, int phys_h);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::OpenGL3; }
    const char* backend_name() const override { return backend_label_.c_str(); }
    void* native_device() const override { return hglrc_; }
    void* native_context() const override { return hdc_; }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

    uint32_t last_draw_call_count() const { return last_draw_calls_; }
    bool has_gl_error() const;

private:
    struct GLProcs;

    struct QuadVertex {
        float pos[2];         // screen px
        float uv[2];          // 0..1 corner
        float rect[4];        // x, y, w, h
        float inner_rect[4];  // shadow inner box
        float bg_start[4];    // rgba
        float bg_end[4];      // rgba
        float border_color[4];// rgba
        float radii[4];       // tr, br, tl, bl
        float params[4];      // bw, blur, mode(0=quad,1=shadow), grad_dir
    };

    struct TexVertex {
        float pos[2];    // screen px
        float uv[2];     // atlas uv
        float tint[4];   // rgba
        float params[4]; // px_range, atlas_w, atlas_h, is_msdf
    };

    struct GpuTextureEntry {
        GLuint gl_id = 0;
        int width = 0;
        int height = 0;
    };

    bool load_gl_procs();
    bool create_pipelines();
    void make_current() const;
    void bind_ui_state();
    void flush_quad_batch(Rect clip_px, Corners clip_radii_px);
    void flush_tex_batch(Rect clip_px, Corners clip_radii_px, GLuint tex_id, bool nearest, bool is_msdf);
    void emit_quad_verts(const float rect[4], const float inner_rect[4],
                         const float bg0[4], const float bg1[4],
                         const float border[4], const float radii[4], const float params[4]);
    void emit_tex_verts(float x, float y, float w, float h,
                        float u0, float v0, float u1, float v1,
                        const float tint[4], const float params[4]);

    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    int width_ = 1;
    int height_ = 1;
    uint32_t last_draw_calls_ = 0;
    int last_vsync_ = -1;
    std::string backend_label_ = "OpenGL 3.1";

    std::unique_ptr<GLProcs> gl_;
    GLuint quad_prog_ = 0;
    GLuint tex_prog_ = 0;
    GLuint msdf_prog_ = 0;
    GLuint line_prog_ = 0;

    GLuint quad_vao_ = 0;
    GLuint quad_vbo_ = 0;
    GLuint tex_vao_ = 0;
    GLuint tex_vbo_ = 0;
    GLuint line_vao_ = 0;
    GLuint line_vbo_ = 0;

    // Uniform locations
    GLint u_quad_viewport_ = -1, u_quad_clip_rect_ = -1, u_quad_clip_radii_ = -1;
    GLint u_tex_viewport_ = -1, u_tex_clip_rect_ = -1, u_tex_clip_radii_ = -1, u_tex_sampler_ = -1;
    GLint u_msdf_viewport_ = -1, u_msdf_clip_rect_ = -1, u_msdf_clip_radii_ = -1, u_msdf_sampler_ = -1;
    GLint u_line_viewport_ = -1, u_line_clip_rect_ = -1, u_line_clip_radii_ = -1;
    GLint u_line_seg_ = -1, u_line_color_ = -1, u_line_thickness_ = -1;

    std::vector<QuadVertex> quad_verts_;
    std::vector<TexVertex> tex_verts_;

    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, GpuTextureEntry> textures_;
    TextureHandle cpu_upload_tex_{};
};

} // namespace pui

#endif // _WIN32
