#pragma once

#if defined(__linux__) && (defined(PRISMAUI_HAS_GLX) || defined(PRISMAUI_HAS_EGL))

#include <GL/gl.h>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "renderer.h"

namespace prismaui {

/// Linux OpenGL 3.0 / 3.1 (GLSL 130) atomic single-pass renderer supporting both:
/// - GLX on X11 (`initialize_x11`)
/// - EGL on Wayland (`initialize_wayland`)
/// Uses per-instance-owned context & function pointers (zero singletons, VST3-safe) and shares
/// the exact same GLSL 1.30 SDF/MSDF/premultiplied/dual-rounded-clip/TriangleMesh shaders as Windows `GL3Backend`.
class GL3LinuxBackend final : public Renderer, public GpuContext {
public:
    GL3LinuxBackend();
    ~GL3LinuxBackend() override;

#ifdef PRISMAUI_HAS_GLX
    bool initialize_x11(void* x11_display, unsigned long x11_window, int phys_w, int phys_h);
#endif
#ifdef PRISMAUI_HAS_EGL
    bool initialize_wayland(void* wl_display, void* wl_egl_window, int phys_w, int phys_h);
#endif

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::OpenGL3; }
    const char* backend_name() const override { return backend_label_.c_str(); }
    void* native_device() const override;
    void* native_context() const override;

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

    uint32_t last_draw_call_count() const { return last_draw_calls_; }

private:
    struct GLProcs;
    struct PlatformState;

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

    struct MeshVertex {
        float pos[2];
        float color[4];
    };

    struct GpuTextureEntry {
        GLuint gl_id = 0;
        int width = 0;
        int height = 0;
        TextureFormat format = TextureFormat::Rgba8Unorm;
        bool imported = false;
    };

    struct LayerFbo {
        GLuint fbo = 0;
        GLuint tex = 0;
        int width = 0;
        int height = 0;
    };

    struct ActiveLayer {
        size_t pool_index = 0;
        float opacity = 1.0f;
        ClipStatePx parent_clip{};
    };

    bool finish_init();
    bool load_gl_procs();
    bool create_pipelines();
    void destroy_layer_pool();
    bool ensure_layer_fbo(size_t idx);
    void make_current() const;
    void bind_ui_state();
    void flush_quad_batch(const ClipStatePx& cs);
    void flush_tex_batch(const ClipStatePx& cs, GLuint tex_id, bool nearest, bool is_msdf);
    void flush_mesh_batch(const ClipStatePx& cs);
    void emit_quad_verts(const float rect[4], const float inner_rect[4],
                         const float bg0[4], const float bg1[4],
                         const float border[4], const float radii[4], const float params[4]);
    void emit_tex_verts(float x, float y, float w, float h,
                        float u0, float v0, float u1, float v1,
                        const float tint[4], const float params[4]);

    int width_ = 1;
    int height_ = 1;
    uint32_t last_draw_calls_ = 0;
    int last_vsync_ = -1;
    std::string backend_label_ = "OpenGL 3.1";

    std::unique_ptr<PlatformState> plat_;
    std::unique_ptr<GLProcs> gl_;

    GLuint quad_prog_ = 0;
    GLuint tex_prog_ = 0;
    GLuint msdf_prog_ = 0;
    GLuint line_prog_ = 0;
    GLuint mesh_prog_ = 0;

    GLuint quad_vao_ = 0;
    GLuint quad_vbo_ = 0;
    GLuint tex_vao_ = 0;
    GLuint tex_vbo_ = 0;
    GLuint line_vao_ = 0;
    GLuint line_vbo_ = 0;
    GLuint mesh_vao_ = 0;
    GLuint mesh_vbo_ = 0;

    GLint u_quad_viewport_ = -1, u_quad_clip_rect_ = -1, u_quad_clip_radii_ = -1;
    GLint u_quad_outer_rect_ = -1, u_quad_outer_radii_ = -1;
    GLint u_tex_viewport_ = -1, u_tex_clip_rect_ = -1, u_tex_clip_radii_ = -1;
    GLint u_tex_outer_rect_ = -1, u_tex_outer_radii_ = -1, u_tex_sampler_ = -1;
    GLint u_msdf_viewport_ = -1, u_msdf_clip_rect_ = -1, u_msdf_clip_radii_ = -1;
    GLint u_msdf_outer_rect_ = -1, u_msdf_outer_radii_ = -1, u_msdf_sampler_ = -1;
    GLint u_line_viewport_ = -1, u_line_clip_rect_ = -1, u_line_clip_radii_ = -1;
    GLint u_line_outer_rect_ = -1, u_line_outer_radii_ = -1;
    GLint u_line_seg_ = -1, u_line_color_ = -1, u_line_thickness_ = -1;
    GLint u_mesh_viewport_ = -1, u_mesh_clip_rect_ = -1, u_mesh_clip_radii_ = -1;
    GLint u_mesh_outer_rect_ = -1, u_mesh_outer_radii_ = -1;

    std::vector<QuadVertex> quad_verts_;
    std::vector<TexVertex> tex_verts_;
    std::vector<MeshVertex> mesh_verts_;
    std::vector<LayerFbo> layer_pool_;

    std::vector<ClipStatePx> scaled_clips_;
    std::vector<uint32_t> cmd_order_;
    SceneCoalesceScratch coalesce_scratch_;
    std::vector<ActiveLayer> active_layers_scratch_;

    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, GpuTextureEntry> textures_;
    TextureHandle cpu_upload_tex_{};
};

} // namespace prismaui

#endif // __linux__ && (PRISMAUI_HAS_GLX || PRISMAUI_HAS_EGL)
