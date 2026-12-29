#if defined(__linux__) && (defined(PRISMAUI_HAS_GLX) || defined(PRISMAUI_HAS_EGL))

#include "gl3_linux_backend.h"
#include "gl3_shaders.h"

#ifdef PRISMAUI_HAS_GLX
#include <X11/Xlib.h>
#include <GL/glx.h>
#ifdef Status
#undef Status
#endif
#ifdef None
#undef None
#endif
#endif

#ifdef PRISMAUI_HAS_EGL
#include <EGL/egl.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace prismaui {

namespace {

constexpr GLenum kGL_ARRAY_BUFFER       = 0x8892;
constexpr GLenum kGL_STREAM_DRAW        = 0x88E0;
constexpr GLenum kGL_FRAGMENT_SHADER    = 0x8B30;
constexpr GLenum kGL_VERTEX_SHADER      = 0x8B31;
constexpr GLenum kGL_COMPILE_STATUS     = 0x8B81;
constexpr GLenum kGL_LINK_STATUS        = 0x8B82;
constexpr GLenum kGL_TEXTURE0           = 0x84C0;
constexpr GLenum kGL_CLAMP_TO_EDGE      = 0x812F;
constexpr GLenum kGL_FRAMEBUFFER        = 0x8D40;
constexpr GLenum kGL_COLOR_ATTACHMENT0  = 0x8CE0;
constexpr GLenum kGL_FRAMEBUFFER_COMPLETE = 0x8CD5;

using GLchar = char;
using GLsizeiptr = ptrdiff_t;

using PFN_glGenVertexArrays = void(*)(GLsizei, GLuint*);
using PFN_glDeleteVertexArrays = void(*)(GLsizei, const GLuint*);
using PFN_glBindVertexArray = void(*)(GLuint);
using PFN_glGenBuffers = void(*)(GLsizei, GLuint*);
using PFN_glDeleteBuffers = void(*)(GLsizei, const GLuint*);
using PFN_glBindBuffer = void(*)(GLenum, GLuint);
using PFN_glBufferData = void(*)(GLenum, GLsizeiptr, const void*, GLenum);
using PFN_glEnableVertexAttribArray = void(*)(GLuint);
using PFN_glVertexAttribPointer = void(*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
using PFN_glCreateShader = GLuint(*)(GLenum);
using PFN_glDeleteShader = void(*)(GLuint);
using PFN_glShaderSource = void(*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using PFN_glCompileShader = void(*)(GLuint);
using PFN_glGetShaderiv = void(*)(GLuint, GLenum, GLint*);
using PFN_glGetShaderInfoLog = void(*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFN_glCreateProgram = GLuint(*)();
using PFN_glDeleteProgram = void(*)(GLuint);
using PFN_glAttachShader = void(*)(GLuint, GLuint);
using PFN_glBindAttribLocation = void(*)(GLuint, GLuint, const GLchar*);
using PFN_glLinkProgram = void(*)(GLuint);
using PFN_glGetProgramiv = void(*)(GLuint, GLenum, GLint*);
using PFN_glGetProgramInfoLog = void(*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFN_glUseProgram = void(*)(GLuint);
using PFN_glGetUniformLocation = GLint(*)(GLuint, const GLchar*);
using PFN_glUniform1i = void(*)(GLint, GLint);
using PFN_glUniform1f = void(*)(GLint, GLfloat);
using PFN_glUniform2f = void(*)(GLint, GLfloat, GLfloat);
using PFN_glUniform4f = void(*)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
using PFN_glActiveTexture = void(*)(GLenum);
using PFN_glGenFramebuffers = void(*)(GLsizei, GLuint*);
using PFN_glDeleteFramebuffers = void(*)(GLsizei, const GLuint*);
using PFN_glBindFramebuffer = void(*)(GLenum, GLuint);
using PFN_glFramebufferTexture2D = void(*)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFN_glCheckFramebufferStatus = GLenum(*)(GLenum);

#ifdef PRISMAUI_HAS_GLX
using PFN_glXCreateContextAttribsARB = GLXContext(*)(Display*, GLXFBConfig, GLXContext, Bool, const int*);
using PFN_glXSwapIntervalEXT = void(*)(Display*, GLXDrawable, int);
constexpr int kGLX_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
constexpr int kGLX_CONTEXT_MINOR_VERSION_ARB = 0x2092;
#endif

inline bool rect_close(Rect a, Rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

inline bool corners_close(Corners a, Corners b) {
    return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
}

} // namespace

struct GL3LinuxBackend::PlatformState {
    enum class Mode { None, Glx, Egl };
    Mode mode = Mode::None;

#ifdef PRISMAUI_HAS_GLX
    Display* x_display = nullptr;
    ::Window x_window = 0;
    GLXContext glx_ctx = nullptr;
    PFN_glXSwapIntervalEXT glx_swap_interval = nullptr;
#endif

#ifdef PRISMAUI_HAS_EGL
    EGLDisplay egl_display = EGL_NO_DISPLAY;
    EGLSurface egl_surface = EGL_NO_SURFACE;
    EGLContext egl_ctx = EGL_NO_CONTEXT;
#endif

    void* get_proc(const char* name) const {
#ifdef PRISMAUI_HAS_GLX
        if (mode == Mode::Glx) {
            return reinterpret_cast<void*>(
                glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
        }
#endif
#ifdef PRISMAUI_HAS_EGL
        if (mode == Mode::Egl) {
            return reinterpret_cast<void*>(eglGetProcAddress(name));
        }
#endif
        (void)name;
        return nullptr;
    }
};

struct GL3LinuxBackend::GLProcs {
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

GL3LinuxBackend::GL3LinuxBackend()
    : plat_(std::make_unique<PlatformState>())
    , gl_(std::make_unique<GLProcs>()) {}

GL3LinuxBackend::~GL3LinuxBackend() {
    make_current();
    destroy_layer_pool();
    destroy_texture(cpu_upload_tex_);
    for (auto& kv : textures_) {
        if (kv.second.gl_id && !kv.second.imported) glDeleteTextures(1, &kv.second.gl_id);
    }
    textures_.clear();

    if (gl_) {
        if (quad_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &quad_vbo_);
        if (tex_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &tex_vbo_);
        if (line_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &line_vbo_);
        if (mesh_vbo_ && gl_->glDeleteBuffers) gl_->glDeleteBuffers(1, &mesh_vbo_);
        if (quad_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &quad_vao_);
        if (tex_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &tex_vao_);
        if (line_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &line_vao_);
        if (mesh_vao_ && gl_->glDeleteVertexArrays) gl_->glDeleteVertexArrays(1, &mesh_vao_);
        if (quad_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(quad_prog_);
        if (tex_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(tex_prog_);
        if (msdf_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(msdf_prog_);
        if (line_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(line_prog_);
        if (mesh_prog_ && gl_->glDeleteProgram) gl_->glDeleteProgram(mesh_prog_);
    }

#ifdef PRISMAUI_HAS_GLX
    if (plat_->mode == PlatformState::Mode::Glx && plat_->x_display && plat_->glx_ctx) {
        glXMakeCurrent(plat_->x_display, 0L, nullptr);
        glXDestroyContext(plat_->x_display, plat_->glx_ctx);
        plat_->glx_ctx = nullptr;
    }
#endif
#ifdef PRISMAUI_HAS_EGL
    if (plat_->mode == PlatformState::Mode::Egl && plat_->egl_display != EGL_NO_DISPLAY) {
        if (eglGetCurrentContext() == plat_->egl_ctx) {
            eglMakeCurrent(plat_->egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (plat_->egl_surface != EGL_NO_SURFACE) eglDestroySurface(plat_->egl_display, plat_->egl_surface);
        if (plat_->egl_ctx != EGL_NO_CONTEXT) eglDestroyContext(plat_->egl_display, plat_->egl_ctx);
        // Do not call `eglTerminate()` here because `EGLDisplay` is shared per `wl_display` across
        // windows/plugins and `eglInitialize()` is not reference-counted by the EGL spec.
        plat_->egl_surface = EGL_NO_SURFACE;
        plat_->egl_ctx = EGL_NO_CONTEXT;
        plat_->egl_display = EGL_NO_DISPLAY;
    }
#endif
}

void GL3LinuxBackend::destroy_layer_pool() {
    for (auto& lf : layer_pool_) {
        if (lf.fbo && gl_ && gl_->glDeleteFramebuffers) gl_->glDeleteFramebuffers(1, &lf.fbo);
        if (lf.tex) glDeleteTextures(1, &lf.tex);
    }
    layer_pool_.clear();
}

bool GL3LinuxBackend::ensure_layer_fbo(size_t idx) {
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

void* GL3LinuxBackend::native_device() const {
#ifdef PRISMAUI_HAS_GLX
    if (plat_->mode == PlatformState::Mode::Glx) return plat_->glx_ctx;
#endif
#ifdef PRISMAUI_HAS_EGL
    if (plat_->mode == PlatformState::Mode::Egl) return plat_->egl_ctx;
#endif
    return nullptr;
}

void* GL3LinuxBackend::native_context() const {
#ifdef PRISMAUI_HAS_GLX
    if (plat_->mode == PlatformState::Mode::Glx) return plat_->x_display;
#endif
#ifdef PRISMAUI_HAS_EGL
    if (plat_->mode == PlatformState::Mode::Egl) return plat_->egl_display;
#endif
    return nullptr;
}

void GL3LinuxBackend::make_current() const {
#ifdef PRISMAUI_HAS_GLX
    if (plat_->mode == PlatformState::Mode::Glx && plat_->x_display && plat_->glx_ctx) {
        if (glXGetCurrentContext() != plat_->glx_ctx || glXGetCurrentDrawable() != plat_->x_window) {
            glXMakeCurrent(plat_->x_display, plat_->x_window, plat_->glx_ctx);
        }
        return;
    }
#endif
#ifdef PRISMAUI_HAS_EGL
    if (plat_->mode == PlatformState::Mode::Egl && plat_->egl_display != EGL_NO_DISPLAY && plat_->egl_ctx != EGL_NO_CONTEXT) {
        if (eglGetCurrentContext() != plat_->egl_ctx || eglGetCurrentSurface(EGL_DRAW) != plat_->egl_surface) {
            eglMakeCurrent(plat_->egl_display, plat_->egl_surface, plat_->egl_surface, plat_->egl_ctx);
        }
    }
#endif
}

#ifdef PRISMAUI_HAS_GLX
namespace {

bool has_glx_extension(const char* ext_str, const char* name) {
    if (!ext_str || !name) return false;
    const size_t nlen = std::strlen(name);
    const char* p = ext_str;
    while (*p) {
        while (*p == ' ') ++p;
        const char* start = p;
        while (*p && *p != ' ') ++p;
        if (static_cast<size_t>(p - start) == nlen && std::memcmp(start, name, nlen) == 0) {
            return true;
        }
    }
    return false;
}

thread_local bool g_glx_x11_error_seen = false;
int glx_temp_x11_error_handler(Display*, XErrorEvent*) {
    g_glx_x11_error_seen = true;
    return 0;
}

} // namespace

bool GL3LinuxBackend::initialize_x11(void* x11_display, unsigned long x11_window, int phys_w, int phys_h) {
    if (!x11_display || !x11_window) return false;
    Display* dpy = static_cast<Display*>(x11_display);
    int screen = DefaultScreen(dpy);

    XWindowAttributes wa{};
    if (!XGetWindowAttributes(dpy, static_cast<::Window>(x11_window), &wa) || !wa.visual) {
        return false;
    }
    const VisualID target_visual_id = XVisualIDFromVisual(wa.visual);

    static const int fb_attribs[] = {
        GLX_X_RENDERABLE, True,
        GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT,
        GLX_RENDER_TYPE, GLX_RGBA_BIT,
        GLX_DOUBLEBUFFER, True,
        GLX_RED_SIZE, 8,
        GLX_GREEN_SIZE, 8,
        GLX_BLUE_SIZE, 8,
        0
    };

    int fb_count = 0;
    GLXFBConfig* fbc = glXChooseFBConfig(dpy, screen, fb_attribs, &fb_count);
    if (!fbc || fb_count <= 0) return false;

    GLXFBConfig chosen = nullptr;
    for (int i = 0; i < fb_count; ++i) {
        XVisualInfo* vi = glXGetVisualFromFBConfig(dpy, fbc[i]);
        if (vi) {
            const bool match = (vi->visualid == target_visual_id);
            XFree(vi);
            if (match) {
                chosen = fbc[i];
                break;
            }
        }
    }
    XFree(fbc);
    if (!chosen) return false;

    const char* glx_exts = glXQueryExtensionsString(dpy, screen);
    PFN_glXCreateContextAttribsARB create_attribs = nullptr;
    if (has_glx_extension(glx_exts, "GLX_ARB_create_context")) {
        create_attribs = reinterpret_cast<PFN_glXCreateContextAttribsARB>(reinterpret_cast<void*>(
            glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXCreateContextAttribsARB"))));
    }

    GLXContext ctx = nullptr;
    if (create_attribs) {
        g_glx_x11_error_seen = false;
        int (*prev_handler)(Display*, XErrorEvent*) = XSetErrorHandler(&glx_temp_x11_error_handler);
        const int attribs_31[] = {
            kGLX_CONTEXT_MAJOR_VERSION_ARB, 3,
            kGLX_CONTEXT_MINOR_VERSION_ARB, 1,
            0
        };
        ctx = create_attribs(dpy, chosen, nullptr, True, attribs_31);
        XSync(dpy, False);
        if (!ctx || g_glx_x11_error_seen) {
            if (ctx) { glXDestroyContext(dpy, ctx); ctx = nullptr; }
            g_glx_x11_error_seen = false;
            const int attribs_30[] = {
                kGLX_CONTEXT_MAJOR_VERSION_ARB, 3,
                kGLX_CONTEXT_MINOR_VERSION_ARB, 0,
                0
            };
            ctx = create_attribs(dpy, chosen, nullptr, True, attribs_30);
            XSync(dpy, False);
            if (g_glx_x11_error_seen && ctx) {
                glXDestroyContext(dpy, ctx);
                ctx = nullptr;
            }
        }
        XSetErrorHandler(prev_handler);
    }
    if (!ctx) {
        ctx = glXCreateNewContext(dpy, chosen, GLX_RGBA_TYPE, nullptr, True);
    }
    if (!ctx) return false;

    if (!glXMakeCurrent(dpy, static_cast<::Window>(x11_window), ctx)) {
        glXDestroyContext(dpy, ctx);
        return false;
    }

    plat_->mode = PlatformState::Mode::Glx;
    plat_->x_display = dpy;
    plat_->x_window = static_cast<::Window>(x11_window);
    plat_->glx_ctx = ctx;
    plat_->glx_swap_interval = has_glx_extension(glx_exts, "GLX_EXT_swap_control")
        ? reinterpret_cast<PFN_glXSwapIntervalEXT>(reinterpret_cast<void*>(
              glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalEXT"))))
        : nullptr;

    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    return finish_init();
}
#endif

#ifdef PRISMAUI_HAS_EGL
bool GL3LinuxBackend::initialize_wayland(void* wl_display, void* wl_egl_window, int phys_w, int phys_h) {
    if (!wl_display || !wl_egl_window) return false;

    constexpr EGLenum kEGL_PLATFORM_WAYLAND_KHR = 0x31D8;
    using PFN_eglGetPlatformDisplayEXT = EGLDisplay (*)(EGLenum, void*, const EGLint*);
    EGLDisplay edpy = EGL_NO_DISPLAY;
    auto get_plat_dpy = reinterpret_cast<PFN_eglGetPlatformDisplayEXT>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (get_plat_dpy) {
        edpy = get_plat_dpy(kEGL_PLATFORM_WAYLAND_KHR, wl_display, nullptr);
    }
    if (edpy == EGL_NO_DISPLAY) {
        edpy = eglGetDisplay(static_cast<EGLNativeDisplayType>(wl_display));
    }
    if (edpy == EGL_NO_DISPLAY) return false;

    EGLint major = 0, minor = 0;
    if (!eglInitialize(edpy, &major, &minor)) return false;
    if (!eglBindAPI(EGL_OPENGL_API)) return false;

    static const EGLint cfg_attribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 0,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_NONE
    };
    EGLConfig cfg = nullptr;
    EGLint num_cfg = 0;
    if (!eglChooseConfig(edpy, cfg_attribs, &cfg, 1, &num_cfg) || num_cfg < 1) {
        return false;
    }

    static const EGLint ctx_attribs_31[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 1,
        EGL_NONE
    };
    EGLContext ectx = eglCreateContext(edpy, cfg, EGL_NO_CONTEXT, ctx_attribs_31);
    if (ectx == EGL_NO_CONTEXT) {
        static const EGLint ctx_attribs_30[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3,
            EGL_CONTEXT_MINOR_VERSION, 0,
            EGL_NONE
        };
        ectx = eglCreateContext(edpy, cfg, EGL_NO_CONTEXT, ctx_attribs_30);
    }
    if (ectx == EGL_NO_CONTEXT) return false;

    EGLSurface esurf = eglCreateWindowSurface(
        edpy, cfg, reinterpret_cast<EGLNativeWindowType>(wl_egl_window), nullptr);
    if (esurf == EGL_NO_SURFACE) {
        eglDestroyContext(edpy, ectx);
        return false;
    }

    if (!eglMakeCurrent(edpy, esurf, esurf, ectx)) {
        eglDestroySurface(edpy, esurf);
        eglDestroyContext(edpy, ectx);
        return false;
    }

    plat_->mode = PlatformState::Mode::Egl;
    plat_->egl_display = edpy;
    plat_->egl_surface = esurf;
    plat_->egl_ctx = ectx;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    return finish_init();
}
#endif

bool GL3LinuxBackend::finish_init() {
    const char* ver_str = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    int major = 0, minor = 0;
    if (!ver_str || std::sscanf(ver_str, "%d.%d", &major, &minor) < 2 || major < 3) {
        return false;
    }
    backend_label_ = std::string("OpenGL ") + std::to_string(major) + "." + std::to_string(minor) +
        (plat_->mode == PlatformState::Mode::Egl ? " (EGL)" : " (GLX)");
    if (!load_gl_procs()) return false;
    return create_pipelines();
}

bool GL3LinuxBackend::load_gl_procs() {
    auto load = [&](auto& fn, const char* name) -> bool {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(plat_->get_proc(name));
        return fn != nullptr;
    };
    bool ok = true;
    ok &= load(gl_->glGenVertexArrays, "glGenVertexArrays");
    ok &= load(gl_->glDeleteVertexArrays, "glDeleteVertexArrays");
    ok &= load(gl_->glBindVertexArray, "glBindVertexArray");
    ok &= load(gl_->glGenBuffers, "glGenBuffers");
    ok &= load(gl_->glDeleteBuffers, "glDeleteBuffers");
    ok &= load(gl_->glBindBuffer, "glBindBuffer");
    ok &= load(gl_->glBufferData, "glBufferData");
    ok &= load(gl_->glEnableVertexAttribArray, "glEnableVertexAttribArray");
    ok &= load(gl_->glVertexAttribPointer, "glVertexAttribPointer");
    ok &= load(gl_->glCreateShader, "glCreateShader");
    ok &= load(gl_->glDeleteShader, "glDeleteShader");
    ok &= load(gl_->glShaderSource, "glShaderSource");
    ok &= load(gl_->glCompileShader, "glCompileShader");
    ok &= load(gl_->glGetShaderiv, "glGetShaderiv");
    ok &= load(gl_->glGetShaderInfoLog, "glGetShaderInfoLog");
    ok &= load(gl_->glCreateProgram, "glCreateProgram");
    ok &= load(gl_->glDeleteProgram, "glDeleteProgram");
    ok &= load(gl_->glAttachShader, "glAttachShader");
    ok &= load(gl_->glBindAttribLocation, "glBindAttribLocation");
    ok &= load(gl_->glLinkProgram, "glLinkProgram");
    ok &= load(gl_->glGetProgramiv, "glGetProgramiv");
    ok &= load(gl_->glGetProgramInfoLog, "glGetProgramInfoLog");
    ok &= load(gl_->glUseProgram, "glUseProgram");
    ok &= load(gl_->glGetUniformLocation, "glGetUniformLocation");
    ok &= load(gl_->glUniform1i, "glUniform1i");
    ok &= load(gl_->glUniform1f, "glUniform1f");
    ok &= load(gl_->glUniform2f, "glUniform2f");
    ok &= load(gl_->glUniform4f, "glUniform4f");
    ok &= load(gl_->glActiveTexture, "glActiveTexture");

    // Framebuffer objects (core OpenGL 3.0)
    load(gl_->glGenFramebuffers, "glGenFramebuffers");
    load(gl_->glDeleteFramebuffers, "glDeleteFramebuffers");
    load(gl_->glBindFramebuffer, "glBindFramebuffer");
    load(gl_->glFramebufferTexture2D, "glFramebufferTexture2D");
    load(gl_->glCheckFramebufferStatus, "glCheckFramebufferStatus");
    return ok;
}

bool GL3LinuxBackend::create_pipelines() {
    auto compile_shader = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = gl_->glCreateShader(type);
        gl_->glShaderSource(s, 1, &src, nullptr);
        gl_->glCompileShader(s);
        GLint ok = 0;
        gl_->glGetShaderiv(s, kGL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024]{};
            gl_->glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            std::fprintf(stderr, "GLSL compile error: %s\n", log);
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
            char log[1024]{};
            gl_->glGetProgramInfoLog(p, sizeof(log), nullptr, log);
            std::fprintf(stderr, "GLSL link error: %s\n", log);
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

    u_tex_viewport_     = gl_->glGetUniformLocation(tex_prog_, "uViewport");
    u_tex_clip_rect_    = gl_->glGetUniformLocation(tex_prog_, "uClipRect");
    u_tex_clip_radii_   = gl_->glGetUniformLocation(tex_prog_, "uClipRadii");
    u_tex_outer_rect_   = gl_->glGetUniformLocation(tex_prog_, "uOuterClipRect");
    u_tex_outer_radii_  = gl_->glGetUniformLocation(tex_prog_, "uOuterClipRadii");
    u_tex_sampler_      = gl_->glGetUniformLocation(tex_prog_, "uTex");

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
    auto set_quad_attr = [&](GLuint idx, GLint comps, size_t off) {
        gl_->glEnableVertexAttribArray(idx);
        gl_->glVertexAttribPointer(idx, comps, GL_FLOAT, GL_FALSE, sizeof(QuadVertex), reinterpret_cast<const void*>(off));
    };
    set_quad_attr(0, 2, offsetof(QuadVertex, pos));
    set_quad_attr(1, 2, offsetof(QuadVertex, uv));
    set_quad_attr(2, 4, offsetof(QuadVertex, rect));
    set_quad_attr(3, 4, offsetof(QuadVertex, inner_rect));
    set_quad_attr(4, 4, offsetof(QuadVertex, bg_start));
    set_quad_attr(5, 4, offsetof(QuadVertex, bg_end));
    set_quad_attr(6, 4, offsetof(QuadVertex, border_color));
    set_quad_attr(7, 4, offsetof(QuadVertex, radii));
    set_quad_attr(8, 4, offsetof(QuadVertex, params));

    gl_->glGenVertexArrays(1, &tex_vao_);
    gl_->glGenBuffers(1, &tex_vbo_);
    gl_->glBindVertexArray(tex_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, tex_vbo_);
    auto set_tex_attr = [&](GLuint idx, GLint comps, size_t off) {
        gl_->glEnableVertexAttribArray(idx);
        gl_->glVertexAttribPointer(idx, comps, GL_FLOAT, GL_FALSE, sizeof(TexVertex), reinterpret_cast<const void*>(off));
    };
    set_tex_attr(0, 2, offsetof(TexVertex, pos));
    set_tex_attr(1, 2, offsetof(TexVertex, uv));
    set_tex_attr(2, 4, offsetof(TexVertex, tint));
    set_tex_attr(3, 4, offsetof(TexVertex, params));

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
    return true;
}

void GL3LinuxBackend::resize(int phys_w, int phys_h) {
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
}

void GL3LinuxBackend::bind_ui_state() {
    glViewport(0, 0, width_, height_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
}

void GL3LinuxBackend::emit_quad_verts(const float rect[4], const float inner_rect[4],
                                      const float bg0[4], const float bg1[4],
                                      const float border[4], const float radii[4], const float params[4]) {
    const float x0 = rect[0], y0 = rect[1], x1 = rect[0] + rect[2], y1 = rect[1] + rect[3];
    const float corners_xy[6][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y0}, {x1, y1}, {x0, y1}};
    const float corners_uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    for (int i = 0; i < 6; ++i) {
        QuadVertex v{};
        v.pos[0] = corners_xy[i][0]; v.pos[1] = corners_xy[i][1];
        v.uv[0] = corners_uv[i][0];  v.uv[1] = corners_uv[i][1];
        std::memcpy(v.rect, rect, sizeof(v.rect));
        std::memcpy(v.inner_rect, inner_rect, sizeof(v.inner_rect));
        std::memcpy(v.bg_start, bg0, sizeof(v.bg_start));
        std::memcpy(v.bg_end, bg1, sizeof(v.bg_end));
        std::memcpy(v.border_color, border, sizeof(v.border_color));
        std::memcpy(v.radii, radii, sizeof(v.radii));
        std::memcpy(v.params, params, sizeof(v.params));
        quad_verts_.push_back(v);
    }
}

void GL3LinuxBackend::emit_tex_verts(float x, float y, float w, float h,
                                     float u0, float v0, float u1, float v1,
                                     const float tint[4], const float params[4]) {
    const float x1 = x + w, y1 = y + h;
    const float corners_xy[6][2] = {{x, y}, {x1, y}, {x, y1}, {x1, y}, {x1, y1}, {x, y1}};
    const float corners_uv[6][2] = {{u0, v0}, {u1, v0}, {u0, v1}, {u1, v0}, {u1, v1}, {u0, v1}};
    for (int i = 0; i < 6; ++i) {
        TexVertex v{};
        v.pos[0] = corners_xy[i][0]; v.pos[1] = corners_xy[i][1];
        v.uv[0] = corners_uv[i][0];  v.uv[1] = corners_uv[i][1];
        std::memcpy(v.tint, tint, sizeof(v.tint));
        std::memcpy(v.params, params, sizeof(v.params));
        tex_verts_.push_back(v);
    }
}

void GL3LinuxBackend::flush_quad_batch(const ClipStatePx& cs) {
    if (quad_verts_.empty()) return;
    int sx = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx2 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy2 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx2 <= sx || sy2 <= sy) {
        quad_verts_.clear();
        return;
    }
    glScissor(sx, height_ - sy2, sx2 - sx, sy2 - sy);
    gl_->glUseProgram(quad_prog_);
    gl_->glUniform2f(u_quad_viewport_, static_cast<float>(width_), static_cast<float>(height_));
    gl_->glUniform4f(u_quad_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
    gl_->glUniform4f(u_quad_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
    gl_->glUniform4f(u_quad_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
    gl_->glUniform4f(u_quad_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);

    gl_->glBindVertexArray(quad_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, quad_vbo_);
    gl_->glBufferData(kGL_ARRAY_BUFFER,
                      static_cast<GLsizeiptr>(quad_verts_.size() * sizeof(QuadVertex)),
                      quad_verts_.data(), kGL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(quad_verts_.size()));
    ++last_draw_calls_;
    quad_verts_.clear();
}

void GL3LinuxBackend::flush_tex_batch(const ClipStatePx& cs, GLuint tex_id, bool nearest, bool is_msdf) {
    if (tex_verts_.empty() || tex_id == 0) {
        tex_verts_.clear();
        return;
    }
    int sx = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx2 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy2 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx2 <= sx || sy2 <= sy) {
        tex_verts_.clear();
        return;
    }
    glScissor(sx, height_ - sy2, sx2 - sx, sy2 - sy);
    gl_->glActiveTexture(kGL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_id);
    GLint filter = nearest ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);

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
    gl_->glBufferData(kGL_ARRAY_BUFFER,
                      static_cast<GLsizeiptr>(tex_verts_.size() * sizeof(TexVertex)),
                      tex_verts_.data(), kGL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(tex_verts_.size()));
    ++last_draw_calls_;
    tex_verts_.clear();
}

void GL3LinuxBackend::flush_mesh_batch(const ClipStatePx& cs) {
    if (mesh_verts_.empty()) return;
    int sx = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx2 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy2 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx2 <= sx || sy2 <= sy) {
        mesh_verts_.clear();
        return;
    }
    glScissor(sx, height_ - sy2, sx2 - sx, sy2 - sy);
    gl_->glUseProgram(mesh_prog_);
    gl_->glUniform2f(u_mesh_viewport_, static_cast<float>(width_), static_cast<float>(height_));
    gl_->glUniform4f(u_mesh_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
    gl_->glUniform4f(u_mesh_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
    gl_->glUniform4f(u_mesh_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
    gl_->glUniform4f(u_mesh_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);

    gl_->glBindVertexArray(mesh_vao_);
    gl_->glBindBuffer(kGL_ARRAY_BUFFER, mesh_vbo_);
    gl_->glBufferData(kGL_ARRAY_BUFFER,
                      static_cast<GLsizeiptr>(mesh_verts_.size() * sizeof(MeshVertex)),
                      mesh_verts_.data(), kGL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mesh_verts_.size()));
    ++last_draw_calls_;
    mesh_verts_.clear();
}

void GL3LinuxBackend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    make_current();
    for (const auto& pre_cb : scene.pre_pass_callbacks()) {
        if (pre_cb) pre_cb(*this);
    }
    last_draw_calls_ = 0;
    quad_verts_.clear();
    tex_verts_.clear();
    mesh_verts_.clear();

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

    ClipStatePx q_cs{};
    ClipStatePx t_cs{};
    ClipStatePx m_cs{};
    GLuint active_tex_id = 0;
    bool active_tex_nearest = false;
    bool active_tex_msdf = false;
    active_layers_scratch_.clear();
    auto& active_layers = active_layers_scratch_;

    auto flush_all = [&]() {
        flush_quad_batch(q_cs);
        flush_tex_batch(t_cs, active_tex_id, active_tex_nearest, active_tex_msdf);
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
                active_layers.push_back({slot, std::clamp(cmd.layer_opacity, 0.0f, 1.0f), cs});
            }
            continue;
        }
        if (cmd.kind == PrimitiveKind::PopLayer) {
            flush_all();
            if (!active_layers.empty()) {
                ActiveLayer popped = active_layers.back();
                active_layers.pop_back();
                GLuint parent_fbo = active_layers.empty() ? 0 : layer_pool_[active_layers.back().pool_index].fbo;
                gl_->glBindFramebuffer(kGL_FRAMEBUFFER, parent_fbo);
                bind_ui_state();
                if (popped.opacity > 0.0f && !popped.parent_clip.scissor.empty()) {
                    float tint[4] = {1.0f, 1.0f, 1.0f, popped.opacity};
                    float params[4] = {0.0f, 0.0f, 0.0f, 2.0f}; // Premultiplied FBO texture
                    // OpenGL FBO top-of-screen (NDC y=+1) corresponds to V=1.0, bottom to V=0.0
                    emit_tex_verts(0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_),
                                   0.0f, 1.0f, 1.0f, 0.0f, tint, params);
                    flush_tex_batch(popped.parent_clip, layer_pool_[popped.pool_index].tex, true, false);
                }
            }
            continue;
        }

        if (cs.scissor.empty()) continue;

        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            if (!tex_verts_.empty()) flush_tex_batch(t_cs, active_tex_id, active_tex_nearest, active_tex_msdf);
            if (!mesh_verts_.empty()) flush_mesh_batch(m_cs);
            if (!quad_verts_.empty() && !clip_equal(q_cs, cs)) {
                flush_quad_batch(q_cs);
            }
            q_cs = cs;

            if (cmd.kind == PrimitiveKind::Quad) {
                const auto& q = scene.quad(cmd);
                float x = q.bounds.x * dpi_scale;
                float y = q.bounds.y * dpi_scale;
                float w = q.bounds.w * dpi_scale;
                float h = q.bounds.h * dpi_scale;
                if (q.snap_to_pixel) {
                    float rx = std::round(x);
                    float ry = std::round(y);
                    w = std::max(0.0f, std::round(x + w) - rx);
                    h = std::max(0.0f, std::round(y + h) - ry);
                    x = rx; y = ry;
                }
                if (w <= 0.0f || h <= 0.0f) continue;
                float rect[4] = {x, y, w, h};
                const bool is_chk = (q.gradient == GradientDirection::Checkerboard);
                float inner[4] = {is_chk ? (q.pattern_offset.x * dpi_scale) : 0.0f,
                                  is_chk ? (q.pattern_offset.y * dpi_scale) : 0.0f, 0.0f, 0.0f};
                float bg0[4] = {q.background.r, q.background.g, q.background.b, q.background.a};
                float bg1[4] = {q.background_end.r, q.background_end.g, q.background_end.b, q.background_end.a};
                float border[4] = {q.border_color.r, q.border_color.g, q.border_color.b, q.border_color.a};
                float radii[4] = {
                    q.corner_radii.tr * dpi_scale, q.corner_radii.br * dpi_scale,
                    q.corner_radii.tl * dpi_scale, q.corner_radii.bl * dpi_scale
                };
                float bw = q.border_width > 0.0f
                               ? (q.snap_to_pixel ? std::max(1.0f, std::round(q.border_width * dpi_scale))
                                                  : q.border_width * dpi_scale)
                               : 0.0f;
                float cell_px = is_chk ? std::max(1.0f, q.pattern_size * dpi_scale) : 0.0f;
                float params[4] = {bw, cell_px, 0.0f, static_cast<float>(q.gradient)};
                emit_quad_verts(rect, inner, bg0, bg1, border, radii, params);
            } else {
                const auto& s = scene.shadow(cmd);
                float blur = std::max(0.0f, s.shadow.blur * dpi_scale);
                float spread = s.shadow.spread * dpi_scale;
                float bg0[4] = {s.shadow.color.r, s.shadow.color.g, s.shadow.color.b, s.shadow.color.a};
                float zero4[4] = {0, 0, 0, 0};
                if (s.shadow.inset) {
                    float rect[4] = {s.bounds.x * dpi_scale, s.bounds.y * dpi_scale,
                                     s.bounds.w * dpi_scale, s.bounds.h * dpi_scale};
                    float inner[4] = {
                        (s.bounds.x + s.shadow.offset.x) * dpi_scale + spread,
                        (s.bounds.y + s.shadow.offset.y) * dpi_scale + spread,
                        std::max(0.0f, s.bounds.w * dpi_scale - spread * 2.0f),
                        std::max(0.0f, s.bounds.h * dpi_scale - spread * 2.0f)
                    };
                    float radii[4] = {
                        std::max(0.0f, s.corner_radii.tr * dpi_scale),
                        std::max(0.0f, s.corner_radii.br * dpi_scale),
                        std::max(0.0f, s.corner_radii.tl * dpi_scale),
                        std::max(0.0f, s.corner_radii.bl * dpi_scale)
                    };
                    float params[4] = {spread, blur, 2.0f, 0.0f};
                    emit_quad_verts(rect, inner, bg0, zero4, zero4, radii, params);
                } else {
                    float pad = blur * 2.0f + 2.0f;
                    float ix = (s.bounds.x + s.shadow.offset.x) * dpi_scale - spread;
                    float iy = (s.bounds.y + s.shadow.offset.y) * dpi_scale - spread;
                    float iw = std::max(1.0f, s.bounds.w * dpi_scale + spread * 2.0f);
                    float ih = std::max(1.0f, s.bounds.h * dpi_scale + spread * 2.0f);
                    float rect[4] = {ix - pad, iy - pad, iw + pad * 2.0f, ih + pad * 2.0f};
                    float inner[4] = {ix, iy, iw, ih};
                    float radii[4] = {
                        std::max(0.0f, s.corner_radii.tr * dpi_scale + spread),
                        std::max(0.0f, s.corner_radii.br * dpi_scale + spread),
                        std::max(0.0f, s.corner_radii.tl * dpi_scale + spread),
                        std::max(0.0f, s.corner_radii.bl * dpi_scale + spread)
                    };
                    float params[4] = {0.0f, blur, 1.0f, 0.0f};
                    emit_quad_verts(rect, inner, bg0, zero4, zero4, radii, params);
                }
            }
        } else if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            if (!quad_verts_.empty()) flush_quad_batch(q_cs);
            if (!mesh_verts_.empty()) flush_mesh_batch(m_cs);
            const bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            const TextureHandle& th = is_msdf ? scene.msdf_icon(cmd).texture : scene.tex_quad(cmd).texture;
            if (!owns_texture(th)) continue;
            const GpuTextureEntry* te = lookup_texture(th.id);
            if (!te || te->gl_id == 0) continue;
            GLuint gl_id = te->gl_id;
            bool nearest = is_msdf ? false : scene.tex_quad(cmd).nearest_filter;

            if (!tex_verts_.empty() &&
                (gl_id != active_tex_id || nearest != active_tex_nearest || is_msdf != active_tex_msdf || !clip_equal(t_cs, cs))) {
                flush_tex_batch(t_cs, active_tex_id, active_tex_nearest, active_tex_msdf);
            }
            t_cs = cs;
            active_tex_id = gl_id;
            active_tex_nearest = nearest;
            active_tex_msdf = is_msdf;

            if (is_msdf) {
                const auto& ic = scene.msdf_icon(cmd);
                float tint[4] = {ic.tint.r, ic.tint.g, ic.tint.b, ic.tint.a};
                float params[4] = {ic.px_range, static_cast<float>(te->width), static_cast<float>(te->height), 1.0f};
                emit_tex_verts(ic.bounds.x * dpi_scale, ic.bounds.y * dpi_scale,
                               ic.bounds.w * dpi_scale, ic.bounds.h * dpi_scale,
                               ic.uv_rect.x, ic.uv_rect.y, ic.uv_rect.right(), ic.uv_rect.bottom(), tint, params);
            } else {
                const auto& tq = scene.tex_quad(cmd);
                float tint[4] = {tq.tint.r, tq.tint.g, tq.tint.b, tq.tint.a};
                float mode = (te->format == TextureFormat::R8Unorm) ? 3.0f : ((tq.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f);
                float params[4] = {0, 0, 0, mode};
                emit_tex_verts(tq.bounds.x * dpi_scale, tq.bounds.y * dpi_scale,
                               tq.bounds.w * dpi_scale, tq.bounds.h * dpi_scale,
                               tq.uv_rect.x, tq.uv_rect.y, tq.uv_rect.right(), tq.uv_rect.bottom(), tint, params);
            }
        } else if (cmd.kind == PrimitiveKind::TriangleMesh) {
            if (!quad_verts_.empty()) flush_quad_batch(q_cs);
            if (!tex_verts_.empty()) flush_tex_batch(t_cs, active_tex_id, active_tex_nearest, active_tex_msdf);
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
        } else if (cmd.kind == PrimitiveKind::CpuFramebuffer) {
            flush_all();
            const auto& fb = scene.cpu_fb(cmd);
            const auto& v = fb.view;
            if (!v.valid()) continue;
            if (!cpu_upload_tex_.valid() || cpu_upload_tex_.width != v.width || cpu_upload_tex_.height != v.height) {
                destroy_texture(cpu_upload_tex_);
                cpu_upload_tex_ = create_rgba8_texture(v.width, v.height, nullptr);
                cached_tex_id = 0;
                cached_tex_entry = nullptr;
            }
            if (!cpu_upload_tex_.valid()) continue;
            update_rgba8_texture(cpu_upload_tex_, 0, 0, v.width, v.height, v.rgba8_pixels, v.stride_bytes);
            const GpuTextureEntry* te = lookup_texture(cpu_upload_tex_.id);
            if (!te) continue;
            float tint[4] = {1, 1, 1, 1};
            float mode = (v.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f;
            float params[4] = {0, 0, 0, mode};
            emit_tex_verts(fb.bounds.x * dpi_scale, fb.bounds.y * dpi_scale,
                           fb.bounds.w * dpi_scale, fb.bounds.h * dpi_scale,
                           0.0f, 0.0f, 1.0f, 1.0f, tint, params);
            flush_tex_batch(cs, te->gl_id, false, false);
        } else if (cmd.kind == PrimitiveKind::Line) {
            flush_all();
            const auto& ln = scene.line(cmd);
            float ax = ln.p0.x * dpi_scale, ay = ln.p0.y * dpi_scale;
            float bx = ln.p1.x * dpi_scale, by = ln.p1.y * dpi_scale;
            float thick = std::max(1.0f, ln.thickness * dpi_scale);
            float pad = thick + 2.0f;
            float x0 = std::min(ax, bx) - pad, y0 = std::min(ay, by) - pad;
            float x1 = std::max(ax, bx) + pad, y1 = std::max(ay, by) + pad;
            int sx = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
            int sy = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
            int sx2 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
            int sy2 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
            if (sx2 <= sx || sy2 <= sy) continue;

            glScissor(sx, height_ - sy2, sx2 - sx, sy2 - sy);
            gl_->glUseProgram(line_prog_);
            gl_->glUniform2f(u_line_viewport_, static_cast<float>(width_), static_cast<float>(height_));
            gl_->glUniform4f(u_line_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
            gl_->glUniform4f(u_line_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
            gl_->glUniform4f(u_line_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
            gl_->glUniform4f(u_line_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
            gl_->glUniform4f(u_line_seg_, ax, ay, bx, by);
            gl_->glUniform4f(u_line_color_, ln.color.r, ln.color.g, ln.color.b, ln.color.a);
            gl_->glUniform1f(u_line_thickness_, thick);

            const float verts[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
            gl_->glBindVertexArray(line_vao_);
            gl_->glBindBuffer(kGL_ARRAY_BUFFER, line_vbo_);
            gl_->glBufferData(kGL_ARRAY_BUFFER, sizeof(verts), verts, kGL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            ++last_draw_calls_;
        } else if (cmd.kind == PrimitiveKind::CustomGpuDraw) {
            flush_all();
            const auto& cd = scene.custom_draw(cmd);
            if (cd.callback) {
                Rect b_px{cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                          cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale};
                cd.callback(*this, b_px, cs.scissor);
                bind_ui_state();
            }
        }
    }

    flush_all();
    while (!active_layers.empty()) {
        ActiveLayer popped = active_layers.back();
        active_layers.pop_back();
        GLuint parent_fbo = active_layers.empty() ? 0 : layer_pool_[active_layers.back().pool_index].fbo;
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
    glDisable(GL_SCISSOR_TEST);
}

Status GL3LinuxBackend::present(bool vsync) {
    make_current();
    int interval = vsync ? 1 : 0;
#ifdef PRISMAUI_HAS_GLX
    if (plat_->mode == PlatformState::Mode::Glx) {
        if (plat_->glx_swap_interval && interval != last_vsync_) {
            plat_->glx_swap_interval(plat_->x_display, plat_->x_window, interval);
            last_vsync_ = interval;
        }
        glXSwapBuffers(plat_->x_display, plat_->x_window);
        return Status::Ok();
    }
#endif
#ifdef PRISMAUI_HAS_EGL
    if (plat_->mode == PlatformState::Mode::Egl) {
        if (interval != last_vsync_) {
            eglSwapInterval(plat_->egl_display, interval);
            last_vsync_ = interval;
        }
        if (!eglSwapBuffers(plat_->egl_display, plat_->egl_surface)) {
            EGLint err = eglGetError();
            if (err == EGL_CONTEXT_LOST) {
                return Status::error(StatusCode::DeviceLost, "EGL context lost");
            }
            return Status::error(StatusCode::GraphicsError, "eglSwapBuffers failed");
        }
    }
#endif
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

TextureHandle GL3LinuxBackend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool GL3LinuxBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                      const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle GL3LinuxBackend::create_texture(const TextureDesc& desc) {
    if ((false) || desc.width <= 0 || desc.height <= 0) return {};
    make_current();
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

bool GL3LinuxBackend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                const void* data, int stride_bytes) {
    if (!owns_texture(tex) || (false) || !data || w <= 0 || h <= 0) return false;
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

    make_current();
    glBindTexture(GL_TEXTURE_2D, it->second.gl_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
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

TextureHandle GL3LinuxBackend::import_native_texture(const NativeTextureImportDesc& desc) {
    if (!desc.native_view_or_handle || desc.width <= 0 || desc.height <= 0) return {};
    const auto gl_id = static_cast<GLuint>(reinterpret_cast<uintptr_t>(desc.native_view_or_handle));
    if (gl_id == 0) return {};
    const uint64_t id = next_tex_id_++;
    textures_[id] = GpuTextureEntry{gl_id, desc.width, desc.height, desc.format, true};
    return TextureHandle{id, desc.native_view_or_handle, desc.width, desc.height, device_epoch(), desc.format, true};
}

void GL3LinuxBackend::release_imported_texture(TextureHandle& tex) {
    destroy_texture(tex);
}

void* GL3LinuxBackend::native_texture_resource(TextureHandle tex) const {
    if (!owns_texture(tex)) return nullptr;
    auto it = textures_.find(tex.id);
    if (it == textures_.end()) return nullptr;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(it->second.gl_id));
}

void GL3LinuxBackend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex)) {
        auto it = textures_.find(tex.id);
        if (it != textures_.end()) {
            if (!(false) && it->second.gl_id && !it->second.imported) {
                make_current();
                glDeleteTextures(1, &it->second.gl_id);
            }
            textures_.erase(it);
        }
    }
    tex = {};
}

} // namespace prismaui

#endif // __linux__ && (PRISMAUI_HAS_GLX || PRISMAUI_HAS_EGL)
