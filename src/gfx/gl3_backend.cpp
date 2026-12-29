#ifdef _WIN32

#include "gl3_backend.h"
#include "gl3_shaders.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace prismaui {

namespace {

constexpr GLenum kGL_ARRAY_BUFFER         = 0x8892;
constexpr GLenum kGL_STREAM_DRAW          = 0x88E0;
constexpr GLenum kGL_FRAGMENT_SHADER      = 0x8B30;
constexpr GLenum kGL_VERTEX_SHADER        = 0x8B31;
constexpr GLenum kGL_COMPILE_STATUS       = 0x8B81;
constexpr GLenum kGL_LINK_STATUS          = 0x8B82;
constexpr GLenum kGL_TEXTURE0             = 0x84C0;
constexpr GLenum kGL_CLAMP_TO_EDGE        = 0x812F;
constexpr GLenum kGL_FRAMEBUFFER          = 0x8D40;
constexpr GLenum kGL_COLOR_ATTACHMENT0    = 0x8CE0;
constexpr GLenum kGL_FRAMEBUFFER_COMPLETE = 0x8CD5;

constexpr int kWGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
constexpr int kWGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;

using GLchar = char;
using GLsizeiptr = ptrdiff_t;

using PFN_wglCreateContextAttribsARB = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
using PFN_wglSwapIntervalEXT = BOOL(WINAPI*)(int);

using PFN_glGenVertexArrays = void(APIENTRY*)(GLsizei, GLuint*);
using PFN_glDeleteVertexArrays = void(APIENTRY*)(GLsizei, const GLuint*);
using PFN_glBindVertexArray = void(APIENTRY*)(GLuint);
using PFN_glGenBuffers = void(APIENTRY*)(GLsizei, GLuint*);
using PFN_glDeleteBuffers = void(APIENTRY*)(GLsizei, const GLuint*);
using PFN_glBindBuffer = void(APIENTRY*)(GLenum, GLuint);
using PFN_glBufferData = void(APIENTRY*)(GLenum, GLsizeiptr, const void*, GLenum);
using PFN_glEnableVertexAttribArray = void(APIENTRY*)(GLuint);
using PFN_glVertexAttribPointer = void(APIENTRY*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
using PFN_glCreateShader = GLuint(APIENTRY*)(GLenum);
using PFN_glDeleteShader = void(APIENTRY*)(GLuint);
using PFN_glShaderSource = void(APIENTRY*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using PFN_glCompileShader = void(APIENTRY*)(GLuint);
using PFN_glGetShaderiv = void(APIENTRY*)(GLuint, GLenum, GLint*);
using PFN_glGetShaderInfoLog = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFN_glCreateProgram = GLuint(APIENTRY*)();
using PFN_glDeleteProgram = void(APIENTRY*)(GLuint);
using PFN_glAttachShader = void(APIENTRY*)(GLuint, GLuint);
using PFN_glBindAttribLocation = void(APIENTRY*)(GLuint, GLuint, const GLchar*);
using PFN_glLinkProgram = void(APIENTRY*)(GLuint);
using PFN_glGetProgramiv = void(APIENTRY*)(GLuint, GLenum, GLint*);
using PFN_glGetProgramInfoLog = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFN_glUseProgram = void(APIENTRY*)(GLuint);
using PFN_glGetUniformLocation = GLint(APIENTRY*)(GLuint, const GLchar*);
using PFN_glUniform1i = void(APIENTRY*)(GLint, GLint);
using PFN_glUniform1f = void(APIENTRY*)(GLint, GLfloat);
using PFN_glUniform2f = void(APIENTRY*)(GLint, GLfloat, GLfloat);
using PFN_glUniform4f = void(APIENTRY*)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
using PFN_glActiveTexture = void(APIENTRY*)(GLenum);
using PFN_glGenFramebuffers = void(APIENTRY*)(GLsizei, GLuint*);
using PFN_glDeleteFramebuffers = void(APIENTRY*)(GLsizei, const GLuint*);
using PFN_glBindFramebuffer = void(APIENTRY*)(GLenum, GLuint);
using PFN_glFramebufferTexture2D = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFN_glCheckFramebufferStatus = GLenum(APIENTRY*)(GLenum);

inline bool rect_close(Rect a, Rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

inline bool corners_close(Corners a, Corners b) {
    return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
}

} // namespace

struct GL3Backend::GLProcs {
    PFN_wglSwapIntervalEXT wglSwapIntervalEXT = nullptr;
    PFN_glGenVertexArrays glGenVertexArrays = nullptr;
    PFN_glDeleteVertexArrays glDeleteVertexArrays = nullptr;
    PFN_glBindVertexArray glBindVertexArray = nullptr;
    PFN_glGenBuffers glGenBuffers = nullptr;
    PFN_glDeleteBuffers glDeleteBuffers = nullptr;
    PFN_glBindBuffer glBindBuffer = nullptr;
    PFN_glBufferData glBufferData = nullptr;
    PFN_glEnableVertexAttribArray glEnableVertexAttribArray = nullptr;
    PFN_glVertexAttribPointer glVertexAttribPointer = nullptr;
    PFN_glCreateShader glCreateShader = nullptr;
    PFN_glDeleteShader glDeleteShader = nullptr;
    PFN_glShaderSource glShaderSource = nullptr;
    PFN_glCompileShader glCompileShader = nullptr;
    PFN_glGetShaderiv glGetShaderiv = nullptr;
    PFN_glGetShaderInfoLog glGetShaderInfoLog = nullptr;
    PFN_glCreateProgram glCreateProgram = nullptr;
    PFN_glDeleteProgram glDeleteProgram = nullptr;
    PFN_glAttachShader glAttachShader = nullptr;
    PFN_glBindAttribLocation glBindAttribLocation = nullptr;
    PFN_glLinkProgram glLinkProgram = nullptr;
    PFN_glGetProgramiv glGetProgramiv = nullptr;
    PFN_glGetProgramInfoLog glGetProgramInfoLog = nullptr;
    PFN_glUseProgram glUseProgram = nullptr;
    PFN_glGetUniformLocation glGetUniformLocation = nullptr;
    PFN_glUniform1i glUniform1i = nullptr;
    PFN_glUniform1f glUniform1f = nullptr;
    PFN_glUniform2f glUniform2f = nullptr;
    PFN_glUniform4f glUniform4f = nullptr;
    PFN_glActiveTexture glActiveTexture = nullptr;
    PFN_glGenFramebuffers glGenFramebuffers = nullptr;
    PFN_glDeleteFramebuffers glDeleteFramebuffers = nullptr;
    PFN_glBindFramebuffer glBindFramebuffer = nullptr;
    PFN_glFramebufferTexture2D glFramebufferTexture2D = nullptr;
    PFN_glCheckFramebufferStatus glCheckFramebufferStatus = nullptr;

    bool has_fbo() const {
        return glGenFramebuffers && glDeleteFramebuffers &&
               glBindFramebuffer && glFramebufferTexture2D && glCheckFramebufferStatus;
    }
};

GL3Backend::GL3Backend() = default;

GL3Backend::~GL3Backend() {
    shutdown();
}

void GL3Backend::shutdown() {
    initialized_ = false;
    if (hdc_ && hglrc_) {
        if (make_current()) {
            destroy_layer_pool();
            if (cpu_upload_tex_.valid()) {
                auto it = textures_.find(cpu_upload_tex_.id);
                if (it != textures_.end()) {
                    if (it->second.gl_id && !it->second.imported) glDeleteTextures(1, &it->second.gl_id);
                    textures_.erase(it);
                }
                cpu_upload_tex_ = {};
            }
            for (auto& kv : textures_) {
                if (kv.second.gl_id && !kv.second.imported) glDeleteTextures(1, &kv.second.gl_id);
            }
            textures_.clear();
            if (gl_) {
                if (quad_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(quad_prog_);
                if (tex_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(tex_prog_);
                if (msdf_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(msdf_prog_);
                if (line_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(line_prog_);
                if (mesh_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(mesh_prog_);
                if (quad_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &quad_vbo_);
                if (tex_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &tex_vbo_);
                if (line_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &line_vbo_);
                if (mesh_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &mesh_vbo_);
                if (quad_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &quad_vao_);
                if (tex_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &tex_vao_);
                if (line_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &line_vao_);
                if (mesh_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &mesh_vao_);
            }
        } else {
            layer_pool_.clear();
            textures_.clear();
            cpu_upload_tex_ = {};
        }
        if (wglGetCurrentContext() == hglrc_) {
            wglMakeCurrent(nullptr, nullptr);
        }
        wglDeleteContext(hglrc_);
        hglrc_ = nullptr;
    } else {
        layer_pool_.clear();
        textures_.clear();
        cpu_upload_tex_ = {};
    }
    quad_prog_ = tex_prog_ = msdf_prog_ = line_prog_ = mesh_prog_ = 0;
    quad_vbo_ = tex_vbo_ = line_vbo_ = mesh_vbo_ = 0;
    quad_vao_ = tex_vao_ = line_vao_ = mesh_vao_ = 0;
    gl_.reset();
    if (hwnd_ && hdc_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }
    hwnd_ = nullptr;
}

void GL3Backend::destroy_layer_pool() {
    for (auto& lf : layer_pool_) {
        if (lf.fbo && gl_ && gl_->glDeleteFramebuffers) gl_->glDeleteFramebuffers(1, &lf.fbo);
        if (lf.tex) glDeleteTextures(1, &lf.tex);
    }
    layer_pool_.clear();
}

bool GL3Backend::ensure_layer_fbo(size_t idx) {
    if (!gl_ || !gl_->has_fbo()) return false;
    while (layer_pool_.size() <= idx) {
        layer_pool_.push_back({});
    }
    LayerFbo& lf = layer_pool_[idx];
    if (lf.fbo && lf.tex && lf.width == width_ && lf.height == height_) {
        return true;
    }
    if (lf.fbo) { gl_->glDeleteFramebuffers(1, &lf.fbo); lf.fbo = 0; }
    if (lf.tex) { glDeleteTextures(1, &lf.tex); lf.tex = 0; }

    glGenTextures(1, &lf.tex);
    if (!lf.tex) return false;
    glBindTexture(GL_TEXTURE_2D, lf.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kGL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kGL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);

    gl_->glGenFramebuffers(1, &lf.fbo);
    gl_->glBindFramebuffer(kGL_FRAMEBUFFER, lf.fbo);
    gl_->glFramebufferTexture2D(kGL_FRAMEBUFFER, kGL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, lf.tex, 0);
    const bool complete = (gl_->glCheckFramebufferStatus(kGL_FRAMEBUFFER) == kGL_FRAMEBUFFER_COMPLETE);
    if (!complete) {
        gl_->glBindFramebuffer(kGL_FRAMEBUFFER, 0);
        gl_->glDeleteFramebuffers(1, &lf.fbo);
        glDeleteTextures(1, &lf.tex);
        lf = {};
        return false;
    }
    lf.width = width_;
    lf.height = height_;
    return true;
}

bool GL3Backend::make_current() const {
    if (!hdc_ || !hglrc_) return false;
    if (wglGetCurrentContext() == hglrc_ && wglGetCurrentDC() == hdc_) return true;
    return wglMakeCurrent(hdc_, hglrc_) != FALSE;
}

bool GL3Backend::has_gl_error() const {
    if (!initialized_ || !hdc_ || !hglrc_) return false;
    if (!make_current()) return true;
    return glGetError() != GL_NO_ERROR;
}

bool GL3Backend::load_gl_procs() {
    gl_ = std::make_unique<GLProcs>();
    auto load = [](const char* name) -> void* {
        void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
        if (!p || p == reinterpret_cast<void*>(1) || p == reinterpret_cast<void*>(2) ||
            p == reinterpret_cast<void*>(3) || p == reinterpret_cast<void*>(-1)) {
            HMODULE mod = GetModuleHandleW(L"opengl32.dll");
            if (mod) p = reinterpret_cast<void*>(GetProcAddress(mod, name));
        }
        return p;
    };

#define LOAD_GL(fn) gl_->fn = reinterpret_cast<PFN_##fn>(load(#fn)); if (!gl_->fn) return false
    LOAD_GL(glGenVertexArrays);
    LOAD_GL(glDeleteVertexArrays);
    LOAD_GL(glBindVertexArray);
    LOAD_GL(glGenBuffers);
    LOAD_GL(glDeleteBuffers);
    LOAD_GL(glBindBuffer);
    LOAD_GL(glBufferData);
    LOAD_GL(glEnableVertexAttribArray);
    LOAD_GL(glVertexAttribPointer);
    LOAD_GL(glCreateShader);
    LOAD_GL(glDeleteShader);
    LOAD_GL(glShaderSource);
    LOAD_GL(glCompileShader);
    LOAD_GL(glGetShaderiv);
    LOAD_GL(glGetShaderInfoLog);
    LOAD_GL(glCreateProgram);
    LOAD_GL(glDeleteProgram);
    LOAD_GL(glAttachShader);
    LOAD_GL(glBindAttribLocation);
    LOAD_GL(glLinkProgram);
    LOAD_GL(glGetProgramiv);
    LOAD_GL(glGetProgramInfoLog);
    LOAD_GL(glUseProgram);
    LOAD_GL(glGetUniformLocation);
    LOAD_GL(glUniform1i);
    LOAD_GL(glUniform1f);
    LOAD_GL(glUniform2f);
    LOAD_GL(glUniform4f);
    LOAD_GL(glActiveTexture);
#undef LOAD_GL

    gl_->glGenFramebuffers = reinterpret_cast<PFN_glGenFramebuffers>(load("glGenFramebuffers"));
    gl_->glDeleteFramebuffers = reinterpret_cast<PFN_glDeleteFramebuffers>(load("glDeleteFramebuffers"));
    gl_->glBindFramebuffer = reinterpret_cast<PFN_glBindFramebuffer>(load("glBindFramebuffer"));
    gl_->glFramebufferTexture2D = reinterpret_cast<PFN_glFramebufferTexture2D>(load("glFramebufferTexture2D"));
    gl_->glCheckFramebufferStatus = reinterpret_cast<PFN_glCheckFramebufferStatus>(load("glCheckFramebufferStatus"));

    gl_->wglSwapIntervalEXT = reinterpret_cast<PFN_wglSwapIntervalEXT>(load("wglSwapIntervalEXT"));
    return true;
}

bool GL3Backend::initialize(HWND hwnd, int phys_w, int phys_h) {
    shutdown();
    if (!hwnd) return false;
    hwnd_ = hwnd;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);

    hdc_ = GetDC(hwnd_);
    if (!hdc_) {
        hwnd_ = nullptr;
        return false;
    }

    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    if (GetPixelFormat(hdc_) == 0) {
        int pf = ChoosePixelFormat(hdc_, &pfd);
        if (pf == 0 || !SetPixelFormat(hdc_, pf, &pfd)) {
            shutdown();
            return false;
        }
    }

    HGLRC legacy = wglCreateContext(hdc_);
    if (!legacy) {
        shutdown();
        return false;
    }
    if (!wglMakeCurrent(hdc_, legacy)) {
        wglDeleteContext(legacy);
        shutdown();
        return false;
    }

    auto create_attribs = reinterpret_cast<PFN_wglCreateContextAttribsARB>(reinterpret_cast<void*>(
        wglGetProcAddress("wglCreateContextAttribsARB")));
    HGLRC modern = nullptr;
    if (create_attribs) {
        const int attribs_31[] = {kWGL_CONTEXT_MAJOR_VERSION_ARB, 3, kWGL_CONTEXT_MINOR_VERSION_ARB, 1, 0};
        modern = create_attribs(hdc_, nullptr, attribs_31);
        if (!modern) {
            const int attribs_30[] = {kWGL_CONTEXT_MAJOR_VERSION_ARB, 3, kWGL_CONTEXT_MINOR_VERSION_ARB, 0, 0};
            modern = create_attribs(hdc_, nullptr, attribs_30);
        }
    }

    if (modern) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(legacy);
        hglrc_ = modern;
        if (!wglMakeCurrent(hdc_, hglrc_)) {
            shutdown();
            return false;
        }
    } else {
        hglrc_ = legacy;
    }

    const char* ver_str = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    int major = 0, minor = 0;
#ifdef _MSC_VER
    if (!ver_str || sscanf_s(ver_str, "%d.%d", &major, &minor) < 2 || major < 3) {
#else
    if (!ver_str || std::sscanf(ver_str, "%d.%d", &major, &minor) < 2 || major < 3) {
#endif
        shutdown();
        return false;
    }
    backend_label_ = "OpenGL " + std::to_string(major) + "." + std::to_string(minor);

    if (!load_gl_procs() || !create_pipelines()) {
        shutdown();
        return false;
    }
    initialized_ = true;
    return true;
}

bool GL3Backend::create_pipelines() {
    while (glGetError() != GL_NO_ERROR) {}
    auto compile_shader = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = gl_->glCreateShader(type);
        gl_->glShaderSource(s, 1, &src, nullptr);
        gl_->glCompileShader(s);
        GLint ok = 0;
        gl_->glGetShaderiv(s, kGL_COMPILE_STATUS, &ok);
        if (!ok) {
            gl_->glDeleteShader(s);
            return 0;
        }
        return s;
    };

    auto link_prog = [&](const char* vs_src, const char* fs_src,
                         const std::vector<std::pair<GLuint, const char*>>& attribs) -> GLuint {
        GLuint vs = compile_shader(kGL_VERTEX_SHADER, vs_src);
        GLuint fs = compile_shader(kGL_FRAGMENT_SHADER, fs_src);
        if (!vs || !fs) {
            if (vs) gl_->glDeleteShader(vs);
            if (fs) gl_->glDeleteShader(fs);
            return 0;
        }
        GLuint p = gl_->glCreateProgram();
        gl_->glAttachShader(p, vs);
        gl_->glAttachShader(p, fs);
        for (const auto& a : attribs) gl_->glBindAttribLocation(p, a.first, a.second);
        gl_->glLinkProgram(p);
        gl_->glDeleteShader(vs);
        gl_->glDeleteShader(fs);
        GLint ok = 0;
        gl_->glGetProgramiv(p, kGL_LINK_STATUS, &ok);
        if (!ok) {
            gl_->glDeleteProgram(p);
            return 0;
        }
        return p;
    };

    quad_prog_ = link_prog(gl3_shaders::kQuadVS, gl3_shaders::kQuadFS, {
        {0, "aPos"}, {1, "aUv"}, {2, "aRect"}, {3, "aInnerRect"},
        {4, "aBgStart"}, {5, "aBgEnd"}, {6, "aBorderColor"}, {7, "aRadii"}, {8, "aParams"}
    });
    tex_prog_ = link_prog(gl3_shaders::kTexVS, gl3_shaders::kTexFS, {
        {0, "aPos"}, {1, "aUv"}, {2, "aTint"}, {3, "aParams"}
    });
    msdf_prog_ = link_prog(gl3_shaders::kTexVS, gl3_shaders::kMsdfFS, {
        {0, "aPos"}, {1, "aUv"}, {2, "aTint"}, {3, "aParams"}
    });
    line_prog_ = link_prog(gl3_shaders::kLineVS, gl3_shaders::kLineFS, {{0, "aPos"}});
    mesh_prog_ = link_prog(gl3_shaders::kMeshVS, gl3_shaders::kMeshFS, {{0, "aPos"}, {1, "aColor"}});
    if (!quad_prog_ || !tex_prog_ || !msdf_prog_ || !line_prog_ || !mesh_prog_) return false;

    u_quad_viewport_    = gl_->glGetUniformLocation(quad_prog_, "uViewport");
    u_quad_clip_rect_   = gl_->glGetUniformLocation(quad_prog_, "uClipRect");
    u_quad_clip_radii_  = gl_->glGetUniformLocation(quad_prog_, "uClipRadii");
    u_quad_outer_rect_  = gl_->glGetUniformLocation(quad_prog_, "uOuterClipRect");
    u_quad_outer_radii_ = gl_->glGetUniformLocation(quad_prog_, "uOuterClipRadii");

    u_tex_viewport_    = gl_->glGetUniformLocation(tex_prog_, "uViewport");
    u_tex_clip_rect_   = gl_->glGetUniformLocation(tex_prog_, "uClipRect");
    u_tex_clip_radii_  = gl_->glGetUniformLocation(tex_prog_, "uClipRadii");
    u_tex_outer_rect_  = gl_->glGetUniformLocation(tex_prog_, "uOuterClipRect");
    u_tex_outer_radii_ = gl_->glGetUniformLocation(tex_prog_, "uOuterClipRadii");
    u_tex_sampler_     = gl_->glGetUniformLocation(tex_prog_, "uTex");

    u_msdf_viewport_    = gl_->glGetUniformLocation(msdf_prog_, "uViewport");
    u_msdf_clip_rect_   = gl_->glGetUniformLocation(msdf_prog_, "uClipRect");
    u_msdf_clip_radii_  = gl_->glGetUniformLocation(msdf_prog_, "uClipRadii");
    u_msdf_outer_rect_  = gl_->glGetUniformLocation(msdf_prog_, "uOuterClipRect");
    u_msdf_outer_radii_ = gl_->glGetUniformLocation(msdf_prog_, "uOuterClipRadii");
    u_msdf_sampler_     = gl_->glGetUniformLocation(msdf_prog_, "uTex");

    u_line_viewport_    = gl_->glGetUniformLocation(line_prog_, "uViewport");
    u_line_clip_rect_   = gl_->glGetUniformLocation(line_prog_, "uClipRect");
    u_line_clip_radii_  = gl_->glGetUniformLocation(line_prog_, "uClipRadii");
    u_line_outer_rect_  = gl_->glGetUniformLocation(line_prog_, "uOuterClipRect");
    u_line_outer_radii_ = gl_->glGetUniformLocation(line_prog_, "uOuterClipRadii");
    u_line_seg_         = gl_->glGetUniformLocation(line_prog_, "uSeg");
    u_line_color_       = gl_->glGetUniformLocation(line_prog_, "uColor");
    u_line_thickness_   = gl_->glGetUniformLocation(line_prog_, "uThickness");

    u_mesh_viewport_    = gl_->glGetUniformLocation(mesh_prog_, "uViewport");
    u_mesh_clip_rect_   = gl_->glGetUniformLocation(mesh_prog_, "uClipRect");
    u_mesh_clip_radii_  = gl_->glGetUniformLocation(mesh_prog_, "uClipRadii");
    u_mesh_outer_rect_  = gl_->glGetUniformLocation(mesh_prog_, "uOuterClipRect");
    u_mesh_outer_radii_ = gl_->glGetUniformLocation(mesh_prog_, "uOuterClipRadii");

    gl_->glGenVertexArrays(1, &quad_vao_);
    gl_->glGenBuffers(1, &quad_vbo_);
    gl_->glBindVertexArray(quad_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, quad_vbo_);
    auto set_qa = [&](GLuint idx, GLint comps, size_t off) {
        gl_->glEnableVertexAttribArray(idx);
        gl_->glVertexAttribPointer(idx, comps, GL_FLOAT, GL_FALSE, sizeof(QuadVertex), reinterpret_cast<const void*>(off));
    };
    set_qa(0, 2, offsetof(QuadVertex, pos));
    set_qa(1, 2, offsetof(QuadVertex, uv));
    set_qa(2, 4, offsetof(QuadVertex, rect));
    set_qa(3, 4, offsetof(QuadVertex, inner_rect));
    set_qa(4, 4, offsetof(QuadVertex, bg_start));
    set_qa(5, 4, offsetof(QuadVertex, bg_end));
    set_qa(6, 4, offsetof(QuadVertex, border_color));
    set_qa(7, 4, offsetof(QuadVertex, radii));
    set_qa(8, 4, offsetof(QuadVertex, params));

    gl_->glGenVertexArrays(1, &tex_vao_);
    gl_->glGenBuffers(1, &tex_vbo_);
    gl_->glBindVertexArray(tex_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, tex_vbo_);
    auto set_ta = [&](GLuint idx, GLint comps, size_t off) {
        gl_->glEnableVertexAttribArray(idx);
        gl_->glVertexAttribPointer(idx, comps, GL_FLOAT, GL_FALSE, sizeof(TexVertex), reinterpret_cast<const void*>(off));
    };
    set_ta(0, 2, offsetof(TexVertex, pos));
    set_ta(1, 2, offsetof(TexVertex, uv));
    set_ta(2, 4, offsetof(TexVertex, tint));
    set_ta(3, 4, offsetof(TexVertex, params));

    gl_->glGenVertexArrays(1, &line_vao_);
    gl_->glGenBuffers(1, &line_vbo_);
    gl_->glBindVertexArray(line_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, line_vbo_);
    gl_->glEnableVertexAttribArray(0);
    gl_->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 2, nullptr);

    gl_->glGenVertexArrays(1, &mesh_vao_);
    gl_->glGenBuffers(1, &mesh_vbo_);
    gl_->glBindVertexArray(mesh_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, mesh_vbo_);
    gl_->glEnableVertexAttribArray(0);
    gl_->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, pos)));
    gl_->glEnableVertexAttribArray(1);
    gl_->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, color)));

    gl_->glBindVertexArray(0);
    return glGetError() == GL_NO_ERROR;
}

void GL3Backend::resize(int phys_w, int phys_h) {
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
}

void GL3Backend::bind_ui_state() {
    glViewport(0, 0, width_, height_);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

void GL3Backend::emit_quad_verts(const float rect[4], const float inner_rect[4],
                                 const float bg0[4], const float bg1[4],
                                 const float border[4], const float radii[4], const float params[4]) {
    auto make_v = [&](float cx, float cy) {
        QuadVertex v{};
        v.pos[0] = rect[0] + cx * rect[2];
        v.pos[1] = rect[1] + cy * rect[3];
        v.uv[0] = cx;
        v.uv[1] = cy;
        std::memcpy(v.rect, rect, sizeof(v.rect));
        std::memcpy(v.inner_rect, inner_rect, sizeof(v.inner_rect));
        std::memcpy(v.bg_start, bg0, sizeof(v.bg_start));
        std::memcpy(v.bg_end, bg1, sizeof(v.bg_end));
        std::memcpy(v.border_color, border, sizeof(v.border_color));
        std::memcpy(v.radii, radii, sizeof(v.radii));
        std::memcpy(v.params, params, sizeof(v.params));
        return v;
    };
    QuadVertex v00 = make_v(0, 0), v10 = make_v(1, 0), v01 = make_v(0, 1), v11 = make_v(1, 1);
    quad_verts_.push_back(v00); quad_verts_.push_back(v10); quad_verts_.push_back(v01);
    quad_verts_.push_back(v10); quad_verts_.push_back(v11); quad_verts_.push_back(v01);
}

void GL3Backend::emit_tex_verts(float x, float y, float w, float h,
                                float u0, float v0, float u1, float v1,
                                const float tint[4], const float params[4]) {
    auto make_v = [&](float px, float py, float u, float v) {
        TexVertex tv{};
        tv.pos[0] = px; tv.pos[1] = py;
        tv.uv[0] = u; tv.uv[1] = v;
        std::memcpy(tv.tint, tint, sizeof(tv.tint));
        std::memcpy(tv.params, params, sizeof(tv.params));
        return tv;
    };
    TexVertex t00 = make_v(x, y, u0, v0), t10 = make_v(x + w, y, u1, v0);
    TexVertex t01 = make_v(x, y + h, u0, v1), t11 = make_v(x + w, y + h, u1, v1);
    tex_verts_.push_back(t00); tex_verts_.push_back(t10); tex_verts_.push_back(t01);
    tex_verts_.push_back(t10); tex_verts_.push_back(t11); tex_verts_.push_back(t01);
}

void GL3Backend::flush_quad_batch(const ClipStatePx& cs) {
    if (quad_verts_.empty()) return;
    int sx0 = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy0 = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx1 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy1 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx1 <= sx0 || sy1 <= sy0) { quad_verts_.clear(); return; }

    glScissor(sx0, height_ - sy1, sx1 - sx0, sy1 - sy0);
    gl_->glUseProgram(quad_prog_);
    gl_->glUniform2f(u_quad_viewport_, static_cast<float>(width_), static_cast<float>(height_));
    gl_->glUniform4f(u_quad_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
    gl_->glUniform4f(u_quad_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
    gl_->glUniform4f(u_quad_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
    gl_->glUniform4f(u_quad_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);

    gl_->glBindVertexArray(quad_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, quad_vbo_);
    gl_->glBufferData(kGL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quad_verts_.size() * sizeof(QuadVertex)),
                      quad_verts_.data(), kGL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(quad_verts_.size()));
    ++last_draw_calls_;
    quad_verts_.clear();
}

void GL3Backend::flush_tex_batch(const ClipStatePx& cs, GLuint tex_id, bool nearest, bool is_msdf) {
    if (tex_verts_.empty() || tex_id == 0) { tex_verts_.clear(); return; }
    int sx0 = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy0 = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx1 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy1 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx1 <= sx0 || sy1 <= sy0) { tex_verts_.clear(); return; }

    glScissor(sx0, height_ - sy1, sx1 - sx0, sy1 - sy0);
    gl_->glActiveTexture(kGL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_id);
    GLint filt = (nearest && !is_msdf) ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);

    if (is_msdf) {
        gl_->glUseProgram(msdf_prog_);
        gl_->glUniform2f(u_msdf_viewport_, static_cast<float>(width_), static_cast<float>(height_));
        gl_->glUniform4f(u_msdf_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
        gl_->glUniform4f(u_msdf_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
        gl_->glUniform4f(u_msdf_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
        gl_->glUniform4f(u_msdf_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
        gl_->glUniform1i(u_msdf_sampler_, 0);
    } else {
        gl_->glUseProgram(tex_prog_);
        gl_->glUniform2f(u_tex_viewport_, static_cast<float>(width_), static_cast<float>(height_));
        gl_->glUniform4f(u_tex_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
        gl_->glUniform4f(u_tex_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
        gl_->glUniform4f(u_tex_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
        gl_->glUniform4f(u_tex_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
        gl_->glUniform1i(u_tex_sampler_, 0);
    }

    gl_->glBindVertexArray(tex_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, tex_vbo_);
    gl_->glBufferData(kGL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tex_verts_.size() * sizeof(TexVertex)),
                      tex_verts_.data(), kGL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(tex_verts_.size()));
    ++last_draw_calls_;
    tex_verts_.clear();
}

void GL3Backend::flush_mesh_batch(const ClipStatePx& cs) {
    if (mesh_verts_.empty()) return;
    int sx0 = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy0 = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx1 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy1 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx1 <= sx0 || sy1 <= sy0) { mesh_verts_.clear(); return; }

    glScissor(sx0, height_ - sy1, sx1 - sx0, sy1 - sy0);
    gl_->glUseProgram(mesh_prog_);
    gl_->glUniform2f(u_mesh_viewport_, static_cast<float>(width_), static_cast<float>(height_));
    gl_->glUniform4f(u_mesh_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
    gl_->glUniform4f(u_mesh_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
    gl_->glUniform4f(u_mesh_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
    gl_->glUniform4f(u_mesh_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);

    gl_->glBindVertexArray(mesh_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, mesh_vbo_);
    gl_->glBufferData(kGL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh_verts_.size() * sizeof(MeshVertex)),
                      mesh_verts_.data(), kGL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mesh_verts_.size()));
    ++last_draw_calls_;
    mesh_verts_.clear();
}

void GL3Backend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    if (!initialized_ || !hdc_ || !hglrc_ || !gl_) return;
    if (!make_current()) return;
    for (const auto& pre_cb : scene.pre_pass_callbacks()) {
        if (pre_cb) pre_cb(*this);
    }
    last_draw_calls_ = 0;

    if (gl_->has_fbo()) {
        gl_->glBindFramebuffer(kGL_FRAMEBUFFER, 0);
    }

    float ca = clear_color.a > 0.0f ? clear_color.a : 1.0f;
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, width_, height_);
    glClearColor(clear_color.r * ca, clear_color.g * ca, clear_color.b * ca, ca);
    glClear(GL_COLOR_BUFFER_BIT);
    bind_ui_state();

    auto clip_equal = [](const ClipStatePx& a, const ClipStatePx& b) {
        return rect_close(a.scissor, b.scissor) &&
               rect_close(a.r0_rect, b.r0_rect) && corners_close(a.r0_radii, b.r0_radii) &&
               rect_close(a.r1_rect, b.r1_rect) && corners_close(a.r1_radii, b.r1_radii);
    };

    quad_verts_.clear();
    tex_verts_.clear();
    mesh_verts_.clear();
    ClipStatePx q_cs{};
    ClipStatePx t_cs{};
    ClipStatePx m_cs{};
    GLuint t_id = 0; bool t_nearest = false; bool t_msdf = false;
    active_layers_scratch_.clear();
    auto& active_layers = active_layers_scratch_;

    auto flush_all = [&]() {
        flush_quad_batch(q_cs);
        flush_tex_batch(t_cs, t_id, t_nearest, t_msdf);
        flush_mesh_batch(m_cs);
    };

    const auto& scene_clips = scene.clips();
    scaled_clips_.resize(scene_clips.size());
    for (size_t i = 0; i < scene_clips.size(); ++i) {
        const SceneClip& sc = scene_clips[i];
        ClipStatePx& cs = scaled_clips_[i];
        cs.scissor = {sc.scissor.x * dpi_scale, sc.scissor.y * dpi_scale, sc.scissor.w * dpi_scale, sc.scissor.h * dpi_scale};
        cs.r0_rect = {sc.clip_rect.x * dpi_scale, sc.clip_rect.y * dpi_scale, sc.clip_rect.w * dpi_scale, sc.clip_rect.h * dpi_scale};
        cs.r0_radii = {sc.clip_radii.tl * dpi_scale, sc.clip_radii.tr * dpi_scale, sc.clip_radii.br * dpi_scale, sc.clip_radii.bl * dpi_scale};
        cs.r1_rect = {sc.outer_clip_rect.x * dpi_scale, sc.outer_clip_rect.y * dpi_scale, sc.outer_clip_rect.w * dpi_scale, sc.outer_clip_rect.h * dpi_scale};
        cs.r1_radii = {sc.outer_clip_radii.tl * dpi_scale, sc.outer_clip_radii.tr * dpi_scale, sc.outer_clip_radii.br * dpi_scale, sc.outer_clip_radii.bl * dpi_scale};
    }

    uint64_t cached_tex_id = 0;
    const GpuTextureEntry* cached_tex_entry = nullptr;
    auto lookup_texture = [&](uint64_t id) -> const GpuTextureEntry* {
        if (id == cached_tex_id && cached_tex_entry) return cached_tex_entry;
        auto it = textures_.find(id);
        if (it == textures_.end()) return nullptr;
        cached_tex_id = id;
        cached_tex_entry = &it->second;
        return cached_tex_entry;
    };

    const auto& raw_cmds = scene.commands();
    const auto& scene_mesh = scene.mesh_vertices();
    scene.build_coalesced_indices(cmd_order_, coalesce_scratch_);

    for (uint32_t cmd_idx : cmd_order_) {
        const SceneCommand& cmd = raw_cmds[cmd_idx];
        const ClipStatePx& cs = scaled_clips_[cmd.clip_id];

        if (cmd.kind == PrimitiveKind::PushLayer) {
            flush_all();
            const size_t slot = active_layers.size();
            if (ensure_layer_fbo(slot)) {
                gl_->glBindFramebuffer(kGL_FRAMEBUFFER, layer_pool_[slot].fbo);
                glDisable(GL_SCISSOR_TEST);
                glViewport(0, 0, width_, height_);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                bind_ui_state();
                active_layers.push_back({slot, std::clamp(cmd.layer_opacity, 0.0f, 1.0f), cs, true});
            } else {
                active_layers.push_back({0, 0.0f, cs, false});
            }
            continue;
        }
        if (cmd.kind == PrimitiveKind::PopLayer) {
            flush_all();
            if (!active_layers.empty()) {
                ActiveLayer popped = active_layers.back();
                active_layers.pop_back();
                if (!popped.valid) continue;
                GLuint parent_fbo = 0;
                for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
                    if (it->valid) {
                        parent_fbo = layer_pool_[it->pool_index].fbo;
                        break;
                    }
                }
                gl_->glBindFramebuffer(kGL_FRAMEBUFFER, parent_fbo);
                bind_ui_state();
                if (popped.opacity > 0.0f && !popped.parent_clip.scissor.empty()) {
                    float tint[4] = {1.0f, 1.0f, 1.0f, popped.opacity};
                    float params[4] = {0.0f, 0.0f, 0.0f, 2.0f};
                    emit_tex_verts(0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_),
                                   0.0f, 1.0f, 1.0f, 0.0f, tint, params);
                    flush_tex_batch(popped.parent_clip, layer_pool_[popped.pool_index].tex, true, false);
                }
            }
            continue;
        }

        if (cs.scissor.empty()) continue;

        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            if (!tex_verts_.empty()) flush_tex_batch(t_cs, t_id, t_nearest, t_msdf);
            if (!mesh_verts_.empty()) flush_mesh_batch(m_cs);
            if (!quad_verts_.empty() && !clip_equal(q_cs, cs)) {
                flush_quad_batch(q_cs);
            }
            q_cs = cs;

            if (cmd.kind == PrimitiveKind::Shadow) {
                const auto& sp = scene.shadow(cmd);
                float blur_px = std::max(0.0f, sp.shadow.blur * dpi_scale);
                float spread_px = sp.shadow.spread * dpi_scale;
                float bg0[4] = {sp.shadow.color.r, sp.shadow.color.g, sp.shadow.color.b, sp.shadow.color.a};
                float zero4[4] = {0, 0, 0, 0};
                if (sp.shadow.inset) {
                    float rect[4] = {sp.bounds.x * dpi_scale, sp.bounds.y * dpi_scale,
                                     sp.bounds.w * dpi_scale, sp.bounds.h * dpi_scale};
                    float inner[4] = {
                        (sp.bounds.x + sp.shadow.offset.x) * dpi_scale + spread_px,
                        (sp.bounds.y + sp.shadow.offset.y) * dpi_scale + spread_px,
                        std::max(0.0f, sp.bounds.w * dpi_scale - spread_px * 2.0f),
                        std::max(0.0f, sp.bounds.h * dpi_scale - spread_px * 2.0f)
                    };
                    float radii[4] = {
                        std::max(0.0f, sp.corner_radii.tr * dpi_scale),
                        std::max(0.0f, sp.corner_radii.br * dpi_scale),
                        std::max(0.0f, sp.corner_radii.tl * dpi_scale),
                        std::max(0.0f, sp.corner_radii.bl * dpi_scale)
                    };
                    float params[4] = {spread_px, blur_px, 2.0f, 0.0f};
                    emit_quad_verts(rect, inner, bg0, zero4, zero4, radii, params);
                } else {
                    float pad = blur_px * 2.0f + 2.0f;
                    float bx = (sp.bounds.x + sp.shadow.offset.x) * dpi_scale - spread_px;
                    float by = (sp.bounds.y + sp.shadow.offset.y) * dpi_scale - spread_px;
                    float bw = std::max(1.0f, sp.bounds.w * dpi_scale + spread_px * 2.0f);
                    float bh = std::max(1.0f, sp.bounds.h * dpi_scale + spread_px * 2.0f);
                    float rect[4] = {bx - pad, by - pad, bw + pad * 2.0f, bh + pad * 2.0f};
                    float inner[4] = {bx, by, bw, bh};
                    float radii[4] = {
                        std::max(0.0f, sp.corner_radii.tr * dpi_scale + spread_px),
                        std::max(0.0f, sp.corner_radii.br * dpi_scale + spread_px),
                        std::max(0.0f, sp.corner_radii.tl * dpi_scale + spread_px),
                        std::max(0.0f, sp.corner_radii.bl * dpi_scale + spread_px)
                    };
                    float params[4] = {0.0f, blur_px, 1.0f, 0.0f};
                    emit_quad_verts(rect, inner, bg0, zero4, zero4, radii, params);
                }
            } else {
                const auto& q = scene.quad(cmd);
                float x0 = q.bounds.x * dpi_scale, y0 = q.bounds.y * dpi_scale;
                float x1 = q.bounds.right() * dpi_scale, y1 = q.bounds.bottom() * dpi_scale;
                if (q.snap_to_pixel) { x0 = std::round(x0); y0 = std::round(y0); x1 = std::round(x1); y1 = std::round(y1); }
                float w = std::max(0.0f, x1 - x0), h = std::max(0.0f, y1 - y0);
                if (w <= 0.0f || h <= 0.0f) continue;
                float bw = q.border_width * dpi_scale;
                if (q.snap_to_pixel && bw > 0.0f) bw = std::max(1.0f, std::round(bw));
                float rect[4] = {x0, y0, w, h};
                const bool is_chk = (q.gradient == GradientDirection::Checkerboard);
                float inner[4] = {is_chk ? (q.pattern_offset.x * dpi_scale) : 0.0f,
                                  is_chk ? (q.pattern_offset.y * dpi_scale) : 0.0f, 0.0f, 0.0f};
                float bg0[4] = {q.background.r, q.background.g, q.background.b, q.background.a};
                float bg1[4] = {q.background_end.r, q.background_end.g, q.background_end.b, q.background_end.a};
                float bd[4]  = {q.border_color.r, q.border_color.g, q.border_color.b, q.border_color.a};
                float radii[4] = {q.corner_radii.tr * dpi_scale, q.corner_radii.br * dpi_scale,
                                  q.corner_radii.tl * dpi_scale, q.corner_radii.bl * dpi_scale};
                float cell_px = is_chk ? std::max(1.0f, q.pattern_size * dpi_scale) : 0.0f;
                float params[4] = {bw, cell_px, 0.0f, static_cast<float>(q.gradient)};
                emit_quad_verts(rect, inner, bg0, bg1, bd, radii, params);
            }
            continue;
        }

        if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            if (!quad_verts_.empty()) flush_quad_batch(q_cs);
            if (!mesh_verts_.empty()) flush_mesh_batch(m_cs);
            const bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            const TextureHandle& th = is_msdf ? scene.msdf_icon(cmd).texture : scene.tex_quad(cmd).texture;
            if (!owns_texture(th)) continue;
            const GpuTextureEntry* te = lookup_texture(th.id);
            if (!te || te->gl_id == 0) continue;
            GLuint gl_tex = te->gl_id;
            const bool nearest = is_msdf ? false : scene.tex_quad(cmd).nearest_filter;

            if (!tex_verts_.empty() &&
                (gl_tex != t_id || nearest != t_nearest || is_msdf != t_msdf || !clip_equal(t_cs, cs))) {
                flush_tex_batch(t_cs, t_id, t_nearest, t_msdf);
            }
            t_cs = cs;
            t_id = gl_tex; t_nearest = nearest; t_msdf = is_msdf;

            if (is_msdf) {
                const auto& m = scene.msdf_icon(cmd);
                float tint[4] = {m.tint.r, m.tint.g, m.tint.b, m.tint.a};
                float params[4] = {m.px_range, static_cast<float>(std::max(1, m.texture.width)),
                                   static_cast<float>(std::max(1, m.texture.height)), 1.0f};
                emit_tex_verts(m.bounds.x * dpi_scale, m.bounds.y * dpi_scale,
                               m.bounds.w * dpi_scale, m.bounds.h * dpi_scale,
                               m.uv_rect.x, m.uv_rect.y, m.uv_rect.right(), m.uv_rect.bottom(), tint, params);
            } else {
                const auto& t = scene.tex_quad(cmd);
                float tint[4] = {t.tint.r, t.tint.g, t.tint.b, t.tint.a};
                float mode = (te->format == TextureFormat::R8Unorm) ? 3.0f : ((t.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f);
                float params[4] = {0, 0, 0, mode};
                emit_tex_verts(t.bounds.x * dpi_scale, t.bounds.y * dpi_scale,
                               t.bounds.w * dpi_scale, t.bounds.h * dpi_scale,
                               t.uv_rect.x, t.uv_rect.y, t.uv_rect.right(), t.uv_rect.bottom(), tint, params);
            }
            continue;
        }

        if (cmd.kind == PrimitiveKind::TriangleMesh) {
            if (!quad_verts_.empty()) flush_quad_batch(q_cs);
            if (!tex_verts_.empty()) flush_tex_batch(t_cs, t_id, t_nearest, t_msdf);
            if (!mesh_verts_.empty() && !clip_equal(m_cs, cs)) {
                flush_mesh_batch(m_cs);
            }
            m_cs = cs;
            const uint32_t first = cmd.payload_index;
            const uint32_t cnt = cmd.vertex_count;
            if (static_cast<size_t>(first) + static_cast<size_t>(cnt) <= scene_mesh.size()) {
                for (uint32_t i = 0; i < cnt; ++i) {
                    const PathVertex& pv = scene_mesh[first + i];
                    mesh_verts_.push_back({{pv.pos.x * dpi_scale, pv.pos.y * dpi_scale},
                                           {pv.color.r, pv.color.g, pv.color.b, pv.color.a}});
                }
            }
            continue;
        }

        flush_all();

        switch (cmd.kind) {
            case PrimitiveKind::CpuFramebuffer: {
                const auto& fb = scene.cpu_fb(cmd);
                const auto& v = fb.view;
                if (!cpu_upload_tex_.valid() || cpu_upload_tex_.width != v.width || cpu_upload_tex_.height != v.height) {
                    destroy_texture(cpu_upload_tex_);
                    cpu_upload_tex_ = create_rgba8_texture(v.width, v.height, nullptr);
                    cached_tex_id = 0;
                    cached_tex_entry = nullptr;
                }
                if (cpu_upload_tex_.valid()) {
                    update_rgba8_texture(cpu_upload_tex_, 0, 0, v.width, v.height, v.rgba8_pixels, v.stride_bytes);
                    const GpuTextureEntry* te = lookup_texture(cpu_upload_tex_.id);
                    if (te) {
                        float tint[4] = {1, 1, 1, 1};
                        float mode = (v.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f;
                        float params[4] = {0, 0, 0, mode};
                        emit_tex_verts(fb.bounds.x * dpi_scale, fb.bounds.y * dpi_scale,
                                       fb.bounds.w * dpi_scale, fb.bounds.h * dpi_scale,
                                       0, 0, 1, 1, tint, params);
                        flush_tex_batch(cs, te->gl_id, false, false);
                    }
                }
                break;
            }
            case PrimitiveKind::Line: {
                const auto& ln = scene.line(cmd);
                float x0 = ln.p0.x * dpi_scale, y0 = ln.p0.y * dpi_scale;
                float x1 = ln.p1.x * dpi_scale, y1 = ln.p1.y * dpi_scale;
                float pad = ln.thickness * dpi_scale + 2.0f;
                float bx0 = std::min(x0, x1) - pad, by0 = std::min(y0, y1) - pad;
                float bx1 = std::max(x0, x1) + pad, by1 = std::max(y0, y1) + pad;
                float verts[12] = {bx0, by0, bx1, by0, bx0, by1, bx1, by0, bx1, by1, bx0, by1};

                int sx0 = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
                int sy0 = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
                int sx1 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
                int sy1 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
                if (sx1 <= sx0 || sy1 <= sy0) break;

                glScissor(sx0, height_ - sy1, sx1 - sx0, sy1 - sy0);
                gl_->glUseProgram(line_prog_);
                gl_->glUniform2f(u_line_viewport_, static_cast<float>(width_), static_cast<float>(height_));
                gl_->glUniform4f(u_line_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
                gl_->glUniform4f(u_line_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
                gl_->glUniform4f(u_line_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
                gl_->glUniform4f(u_line_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
                gl_->glUniform4f(u_line_seg_, x0, y0, x1, y1);
                gl_->glUniform4f(u_line_color_, ln.color.r, ln.color.g, ln.color.b, ln.color.a);
                gl_->glUniform1f(u_line_thickness_, ln.thickness * dpi_scale);
                gl_->glBindVertexArray(line_vao_);
                gl_->glBindBuffer(kGL_ARRAY_BUFFER, line_vbo_);
                gl_->glBufferData(kGL_ARRAY_BUFFER, sizeof(verts), verts, kGL_STREAM_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, 6);
                ++last_draw_calls_;
                break;
            }
            case PrimitiveKind::CustomGpuDraw: {
                const auto& cd = scene.custom_draw(cmd);
                if (cd.callback) {
                    Rect b_px{cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                              cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale};
                    cd.callback(*this, b_px, cs.scissor);
                    if (gl_->has_fbo()) {
                        GLuint cur_fbo = 0;
                        for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
                            if (it->valid) { cur_fbo = layer_pool_[it->pool_index].fbo; break; }
                        }
                        gl_->glBindFramebuffer(kGL_FRAMEBUFFER, cur_fbo);
                    }
                    bind_ui_state();
                }
                break;
            }
            default: break;
        }
    }

    flush_all();
    while (!active_layers.empty()) {
        ActiveLayer popped = active_layers.back();
        active_layers.pop_back();
        if (!popped.valid) continue;
        GLuint parent_fbo = 0;
        for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
            if (it->valid) { parent_fbo = layer_pool_[it->pool_index].fbo; break; }
        }
        gl_->glBindFramebuffer(kGL_FRAMEBUFFER, parent_fbo);
        bind_ui_state();
        if (popped.opacity > 0.0f && !popped.parent_clip.scissor.empty()) {
            float tint[4] = {1.0f, 1.0f, 1.0f, popped.opacity};
            float params[4] = {0.0f, 0.0f, 0.0f, 2.0f};
            emit_tex_verts(0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_),
                           0.0f, 1.0f, 1.0f, 0.0f, tint, params);
            flush_tex_batch(popped.parent_clip, layer_pool_[popped.pool_index].tex, true, false);
        }
    }
    gl_->glBindVertexArray(0);
}

Status GL3Backend::present(bool vsync) {
    if (!initialized_ || !hdc_ || !hglrc_ || !gl_) return Status::error(StatusCode::GraphicsError, "OpenGL context not initialized");
    if (!make_current()) return Status::error(StatusCode::GraphicsError, "WGL make_current failed");
    int want = vsync ? 1 : 0;
    if (gl_->wglSwapIntervalEXT && last_vsync_ != want) {
        gl_->wglSwapIntervalEXT(want);
        last_vsync_ = want;
    }
    if (!SwapBuffers(hdc_)) {
        return Status::error(StatusCode::GraphicsError, "WGL SwapBuffers failed");
    }
    return Status::Ok();
}

namespace {

constexpr GLenum kGL_BGRA_EXT = 0x80E1;
constexpr GLint  kGL_RGBA16F_EXT = 0x881A;
constexpr GLenum kGL_HALF_FLOAT_EXT = 0x140B;
constexpr GLint  kGL_R8_EXT = 0x8229;
constexpr GLenum kGL_RED_CORE = 0x1903;

void gl_format_info(TextureFormat fmt, GLint& internal_fmt, GLenum& pixel_fmt, GLenum& pixel_type) noexcept {
    switch (fmt) {
        case TextureFormat::R8Unorm:
            internal_fmt = kGL_R8_EXT;
            pixel_fmt = kGL_RED_CORE;
            pixel_type = GL_UNSIGNED_BYTE;
            break;
        case TextureFormat::Bgra8Unorm:
            internal_fmt = GL_RGBA8;
            pixel_fmt = kGL_BGRA_EXT;
            pixel_type = GL_UNSIGNED_BYTE;
            break;
        case TextureFormat::Rgba16Float:
            internal_fmt = kGL_RGBA16F_EXT;
            pixel_fmt = GL_RGBA;
            pixel_type = kGL_HALF_FLOAT_EXT;
            break;
        case TextureFormat::Rgba8Unorm:
        default:
            internal_fmt = GL_RGBA8;
            pixel_fmt = GL_RGBA;
            pixel_type = GL_UNSIGNED_BYTE;
            break;
    }
}

} // namespace

TextureHandle GL3Backend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool GL3Backend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                      const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle GL3Backend::create_texture(const TextureDesc& desc) {
    if (!initialized_ || !hdc_ || !hglrc_ || desc.width <= 0 || desc.height <= 0) return {};
    if (!make_current()) return {};
    GLuint tex_id = 0;
    glGenTextures(1, &tex_id);
    if (!tex_id) return {};

    GLint internal_fmt = GL_RGBA8;
    GLenum pixel_fmt = GL_RGBA;
    GLenum pixel_type = GL_UNSIGNED_BYTE;
    gl_format_info(desc.format, internal_fmt, pixel_fmt, pixel_type);
    const int bpp = bytes_per_pixel(desc.format);

    glBindTexture(GL_TEXTURE_2D, tex_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kGL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kGL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    const bool tight = (desc.initial_stride_bytes == 0 || desc.initial_stride_bytes == desc.width * bpp);
    glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, desc.width, desc.height, 0,
                 pixel_fmt, pixel_type, (desc.initial_data && tight) ? desc.initial_data : nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);

    const uint64_t id = next_tex_id_++;
    textures_[id] = GpuTextureEntry{tex_id, desc.width, desc.height, desc.format, false};
    TextureHandle th{id, reinterpret_cast<void*>(static_cast<uintptr_t>(tex_id)),
                      desc.width, desc.height, device_epoch(), desc.format, false};
    if (desc.initial_data && !tight) {
        update_texture(th, 0, 0, desc.width, desc.height, desc.initial_data, desc.initial_stride_bytes);
    }
    return th;
}

bool GL3Backend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                const void* data, int stride_bytes) {
    if (!initialized_ || !owns_texture(tex) || !hdc_ || !hglrc_ || !data || w <= 0 || h <= 0) return false;
    auto it = textures_.find(tex.id);
    if (it == textures_.end() || !it->second.gl_id) return false;

    GLint internal_fmt = GL_RGBA8;
    GLenum pixel_fmt = GL_RGBA;
    GLenum pixel_type = GL_UNSIGNED_BYTE;
    gl_format_info(it->second.format, internal_fmt, pixel_fmt, pixel_type);
    const int bpp = bytes_per_pixel(it->second.format);
    const int eff_stride = stride_bytes > 0 ? stride_bytes : (w * bpp);

    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(it->second.width, x + w);
    const int y1 = std::min(it->second.height, y + h);
    if (x1 <= x0 || y1 <= y0) return false;
    const int rw = x1 - x0;
    const int rh = y1 - y0;
    const auto* src_bytes = static_cast<const uint8_t*>(data);
    const uint8_t* src_base = src_bytes
                            + static_cast<size_t>(y0 - y) * static_cast<size_t>(eff_stride)
                            + static_cast<size_t>(x0 - x) * static_cast<size_t>(bpp);

    if (!make_current()) return false;
    glBindTexture(GL_TEXTURE_2D, it->second.gl_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    if (eff_stride == rw * bpp) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, rw, rh, pixel_fmt, pixel_type, src_base);
    } else {
        std::vector<uint8_t> packed(static_cast<size_t>(rw) * static_cast<size_t>(rh) * static_cast<size_t>(bpp));
        for (int row = 0; row < rh; ++row) {
            std::memcpy(packed.data() + static_cast<size_t>(row) * static_cast<size_t>(rw * bpp),
                        src_base + static_cast<size_t>(row) * static_cast<size_t>(eff_stride),
                        static_cast<size_t>(rw * bpp));
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, rw, rh, pixel_fmt, pixel_type, packed.data());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

TextureHandle GL3Backend::import_native_texture(const NativeTextureImportDesc& desc) {
    if (!desc.native_view_or_handle || desc.width <= 0 || desc.height <= 0) return {};
    const auto gl_id = static_cast<GLuint>(reinterpret_cast<uintptr_t>(desc.native_view_or_handle));
    if (gl_id == 0) return {};
    const uint64_t id = next_tex_id_++;
    textures_[id] = GpuTextureEntry{gl_id, desc.width, desc.height, desc.format, true};
    return TextureHandle{id, desc.native_view_or_handle, desc.width, desc.height, device_epoch(), desc.format, true};
}

void GL3Backend::release_imported_texture(TextureHandle& tex) {
    destroy_texture(tex);
}

void* GL3Backend::native_texture_resource(TextureHandle tex) const {
    if (!owns_texture(tex)) return nullptr;
    auto it = textures_.find(tex.id);
    if (it == textures_.end()) return nullptr;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(it->second.gl_id));
}

void GL3Backend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex)) {
        auto it = textures_.find(tex.id);
        if (it != textures_.end()) {
            if (initialized_ && hdc_ && hglrc_ && it->second.gl_id && !it->second.imported) {
                if (make_current()) {
                    glDeleteTextures(1, &it->second.gl_id);
                }
            }
            textures_.erase(it);
        }
    }
    tex = {};
}

} // namespace prismaui

#endif // _WIN32
