#ifdef __EMSCRIPTEN__

#include "webgl2_backend.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace prismaui {

namespace {

static const char* kEsQuadVS = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aRect;
layout(location = 3) in vec4 aInnerRect;
layout(location = 4) in vec4 aBgStart;
layout(location = 5) in vec4 aBgEnd;
layout(location = 6) in vec4 aBorderColor;
layout(location = 7) in vec4 aRadii;
layout(location = 8) in vec4 aParams;

uniform vec2 uViewport;

out vec2 vScreenPx;
out vec2 vUv;
flat out vec4 vRect;
flat out vec4 vInnerRect;
flat out vec4 vBgStart;
flat out vec4 vBgEnd;
flat out vec4 vBorderColor;
flat out vec4 vRadii;
flat out vec4 vParams;

void main() {
    vec2 ndc = vec2((aPos.x / uViewport.x) * 2.0 - 1.0, 1.0 - (aPos.y / uViewport.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos; vUv = aUv; vRect = aRect; vInnerRect = aInnerRect;
    vBgStart = aBgStart; vBgEnd = aBgEnd; vBorderColor = aBorderColor;
    vRadii = aRadii; vParams = aParams;
}
)GLSL";

static const char* kEsQuadFS = R"GLSL(#version 300 es
precision highp float;
in vec2 vScreenPx;
in vec2 vUv;
flat in vec4 vRect;
flat in vec4 vInnerRect;
flat in vec4 vBgStart;
flat in vec4 vBgEnd;
flat in vec4 vBorderColor;
flat in vec4 vRadii;
flat in vec4 vParams;

uniform vec4 uClipRect;
uniform vec4 uClipRadii;
uniform vec4 uOuterClipRect;
uniform vec4 uOuterClipRadii;
out vec4 oColor;

float sdRoundedBox4(vec2 p, vec2 b, vec4 r) {
    vec2 rr = (p.x > 0.0) ? r.xy : r.zw;
    float rad = (p.y > 0.0) ? rr.y : rr.x;
    rad = min(rad, min(b.x, b.y));
    vec2 q = abs(p) - b + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

float ignDither(vec2 pixelPos) {
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    return (fract(magic.z * fract(dot(floor(pixelPos), magic.xy))) - 0.5) / 255.0;
}

float singleClipAlpha(vec2 screenPx, vec4 crect, vec4 cradii) {
    float maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) return 1.0;
    vec2 halfSize = crect.zw * 0.5;
    float d = sdRoundedBox4(screenPx - (crect.xy + halfSize), halfSize, cradii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

void main() {
    float clipA = singleClipAlpha(vScreenPx, uClipRect, uClipRadii) *
                  singleClipAlpha(vScreenPx, uOuterClipRect, uOuterClipRadii);
    if (clipA <= 0.001) discard;

    if (vParams.z > 1.5) {
        vec2 ohs = vRect.zw * 0.5;
        float dOuter = sdRoundedBox4(vScreenPx - (vRect.xy + ohs), ohs, vRadii);
        float outerMask = clamp(0.5 - dOuter / 0.75, 0.0, 1.0);
        if (outerMask <= 0.001) discard;
        float t = 1.0;
        if (vInnerRect.z > 0.0 && vInnerRect.w > 0.0) {
            vec2 chs = vInnerRect.zw * 0.5;
            vec4 cRad = max(vRadii - vec4(vParams.x), vec4(0.0));
            float dCav = sdRoundedBox4(vScreenPx - (vInnerRect.xy + chs), chs, cRad);
            float sigma = max(0.5, vParams.y * 0.5);
            t = clamp(0.5 + 0.5 * tanh(dCav / (sigma * 1.15)), 0.0, 1.0);
        }
        float alpha = vBgStart.a * t * outerMask * clipA;
        if (alpha <= 0.001) discard;
        oColor = vec4(vBgStart.rgb * alpha, alpha);
        return;
    }
    if (vParams.z > 0.5) {
        vec2 halfSize = vInnerRect.zw * 0.5;
        float d = sdRoundedBox4(vScreenPx - (vInnerRect.xy + halfSize), halfSize, vRadii);
        float sigma = max(0.5, vParams.y * 0.5);
        float t = clamp(0.5 - 0.5 * tanh(d / (sigma * 1.15)), 0.0, 1.0);
        float alpha = vBgStart.a * t * clipA;
        if (alpha <= 0.001) discard;
        oColor = vec4(vBgStart.rgb * alpha, alpha);
        return;
    }

    vec2 halfSize = vRect.zw * 0.5;
    float d = sdRoundedBox4(vScreenPx - (vRect.xy + halfSize), halfSize, vRadii);
    float outerAlpha = clamp(0.5 - d / 0.75, 0.0, 1.0) * clipA;
    if (outerAlpha <= 0.001) discard;

    vec4 fill = vBgStart;
    if (vParams.w > 2.5) {
        float cellPx = max(1.0, vParams.y);
        vec2 cell = floor(((vScreenPx - vRect.xy) + vInnerRect.xy) / cellPx);
        float s = cell.x + cell.y;
        float parity = s - 2.0 * floor(s * 0.5);
        fill = (parity < 0.5) ? vBgStart : vBgEnd;
    } else if (vParams.w > 0.5) {
        float gt = (vParams.w < 1.5) ? vUv.y : vUv.x;
        fill = mix(vBgStart, vBgEnd, gt);
        fill.rgb = clamp(fill.rgb + ignDither(vScreenPx), 0.0, 1.0);
    }

    float bw = vParams.x;
    if (bw > 0.0 && vBorderColor.a > 0.001) {
        float innerMask = clamp(0.5 - (d + bw) / 0.75, 0.0, 1.0);
        vec4 pBorder = vec4(vBorderColor.rgb * vBorderColor.a, vBorderColor.a);
        vec4 pFill   = vec4(fill.rgb * fill.a, fill.a);
        oColor = mix(pBorder, pFill, innerMask) * outerAlpha;
        return;
    }
    float outA = fill.a * outerAlpha;
    oColor = vec4(fill.rgb * outA, outA);
}
)GLSL";

static const char* kEsTexVS = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aTint;
layout(location = 3) in vec4 aParams;

uniform vec2 uViewport;
out vec2 vScreenPx;
out vec2 vUv;
flat out vec4 vTint;
flat out vec4 vParams;

void main() {
    vec2 ndc = vec2((aPos.x / uViewport.x) * 2.0 - 1.0, 1.0 - (aPos.y / uViewport.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos; vUv = aUv; vTint = aTint; vParams = aParams;
}
)GLSL";

static const char* kEsTexFS = R"GLSL(#version 300 es
precision highp float;
in vec2 vScreenPx;
in vec2 vUv;
flat in vec4 vTint;
flat in vec4 vParams;

uniform sampler2D uTex;
uniform vec4 uClipRect;
uniform vec4 uClipRadii;
uniform vec4 uOuterClipRect;
uniform vec4 uOuterClipRadii;
out vec4 oColor;

float sdRoundedBox4(vec2 p, vec2 b, vec4 r) {
    vec2 rr = (p.x > 0.0) ? r.xy : r.zw;
    float rad = (p.y > 0.0) ? rr.y : rr.x;
    rad = min(rad, min(b.x, b.y));
    vec2 q = abs(p) - b + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

float singleClipAlpha(vec2 screenPx, vec4 crect, vec4 cradii) {
    float maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) return 1.0;
    vec2 halfSize = crect.zw * 0.5;
    float d = sdRoundedBox4(screenPx - (crect.xy + halfSize), halfSize, cradii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

void main() {
    float clipA = singleClipAlpha(vScreenPx, uClipRect, uClipRadii) *
                  singleClipAlpha(vScreenPx, uOuterClipRect, uOuterClipRadii);
    if (clipA <= 0.001) discard;
    vec4 texel = texture(uTex, vUv);
    if (vParams.w > 2.5) {
        float a = texel.r * vTint.a * clipA;
        if (a <= 0.001) discard;
        oColor = vec4(vTint.rgb * a, a);
        return;
    }
    if (vParams.w > 1.5) {
        float scale = vTint.a * clipA;
        vec4 outC = vec4(texel.rgb * vTint.rgb * scale, texel.a * scale);
        if (outC.a <= 0.001 && dot(outC.rgb, outC.rgb) <= 0.00001) discard;
        oColor = outC;
        return;
    }
    vec4 t = texel * vTint;
    float a = t.a * clipA;
    if (a <= 0.001) discard;
    oColor = vec4(t.rgb * a, a);
}
)GLSL";

static const char* kEsMsdfFS = R"GLSL(#version 300 es
precision highp float;
in vec2 vScreenPx;
in vec2 vUv;
flat in vec4 vTint;
flat in vec4 vParams;

uniform sampler2D uTex;
uniform vec4 uClipRect;
uniform vec4 uClipRadii;
uniform vec4 uOuterClipRect;
uniform vec4 uOuterClipRadii;
out vec4 oColor;

float sdRoundedBox4(vec2 p, vec2 b, vec4 r) {
    vec2 rr = (p.x > 0.0) ? r.xy : r.zw;
    float rad = (p.y > 0.0) ? rr.y : rr.x;
    rad = min(rad, min(b.x, b.y));
    vec2 q = abs(p) - b + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

float singleClipAlpha(vec2 screenPx, vec4 crect, vec4 cradii) {
    float maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) return 1.0;
    vec2 halfSize = crect.zw * 0.5;
    float d = sdRoundedBox4(screenPx - (crect.xy + halfSize), halfSize, cradii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

float median3(float r, float g, float b) {
    return max(min(r, g), min(max(r, g), b));
}

void main() {
    float clipA = singleClipAlpha(vScreenPx, uClipRect, uClipRadii) *
                  singleClipAlpha(vScreenPx, uOuterClipRect, uOuterClipRadii);
    if (clipA <= 0.001) discard;
    vec3 msd = texture(uTex, vUv).rgb;
    float sd = median3(msd.r, msd.g, msd.b);
    vec2 unitRange = vec2(vParams.x, vParams.x) / max(vec2(vParams.y, vParams.z), vec2(1.0, 1.0));
    vec2 screenTexSize = vec2(1.0, 1.0) / max(fwidth(vUv), vec2(1e-5, 1e-5));
    float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
    float alpha = clamp(screenPxRange * (sd - 0.5) + 0.5, 0.0, 1.0) * vTint.a * clipA;
    if (alpha <= 0.001) discard;
    oColor = vec4(vTint.rgb * alpha, alpha);
}
)GLSL";

static const char* kEsLineVS = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
uniform vec2 uViewport;
out vec2 vScreenPx;
void main() {
    vec2 ndc = vec2((aPos.x / uViewport.x) * 2.0 - 1.0, 1.0 - (aPos.y / uViewport.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos;
}
)GLSL";

static const char* kEsLineFS = R"GLSL(#version 300 es
precision highp float;
in vec2 vScreenPx;
uniform vec4 uSeg;
uniform vec4 uColor;
uniform float uThickness;
uniform vec4 uClipRect;
uniform vec4 uClipRadii;
uniform vec4 uOuterClipRect;
uniform vec4 uOuterClipRadii;
out vec4 oColor;

float sdRoundedBox4(vec2 p, vec2 b, vec4 r) {
    vec2 rr = (p.x > 0.0) ? r.xy : r.zw;
    float rad = (p.y > 0.0) ? rr.y : rr.x;
    rad = min(rad, min(b.x, b.y));
    vec2 q = abs(p) - b + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

float singleClipAlpha(vec2 screenPx, vec4 crect, vec4 cradii) {
    float maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) return 1.0;
    vec2 halfSize = crect.zw * 0.5;
    float d = sdRoundedBox4(screenPx - (crect.xy + halfSize), halfSize, cradii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

void main() {
    float clipA = singleClipAlpha(vScreenPx, uClipRect, uClipRadii) *
                  singleClipAlpha(vScreenPx, uOuterClipRect, uOuterClipRadii);
    if (clipA <= 0.001) discard;
    vec2 a = uSeg.xy, b = uSeg.zw;
    vec2 ab = b - a;
    float t = clamp(dot(vScreenPx - a, ab) / max(dot(ab, ab), 1e-5), 0.0, 1.0);
    float dist = length(vScreenPx - (a + ab * t));
    float cov = clamp(max(0.5, uThickness * 0.5) + 0.5 - dist, 0.0, 1.0) * uColor.a * clipA;
    if (cov <= 0.001) discard;
    oColor = vec4(uColor.rgb * cov, cov);
}
)GLSL";

inline bool rect_close(Rect a, Rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

inline bool corners_close(Corners a, Corners b) {
    return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
}

} // namespace

WebGL2Backend::~WebGL2Backend() {
    if (ctx_ > 0) {
        make_current();
        destroy_texture(cpu_upload_tex_);
        for (auto& kv : textures_) {
            if (kv.second.gl_id) glDeleteTextures(1, &kv.second.gl_id);
        }
        textures_.clear();
        if (quad_vbo_) glDeleteBuffers(1, &quad_vbo_);
        if (tex_vbo_)  glDeleteBuffers(1, &tex_vbo_);
        if (line_vbo_) glDeleteBuffers(1, &line_vbo_);
        if (quad_vao_) glDeleteVertexArrays(1, &quad_vao_);
        if (tex_vao_)  glDeleteVertexArrays(1, &tex_vao_);
        if (line_vao_) glDeleteVertexArrays(1, &line_vao_);
        if (quad_prog_) glDeleteProgram(quad_prog_);
        if (tex_prog_)  glDeleteProgram(tex_prog_);
        if (msdf_prog_) glDeleteProgram(msdf_prog_);
        if (line_prog_) glDeleteProgram(line_prog_);
        emscripten_webgl_destroy_context(ctx_);
        ctx_ = 0;
    }
}

void WebGL2Backend::make_current() const {
    if (ctx_ > 0 && emscripten_webgl_get_current_context() != ctx_) {
        emscripten_webgl_make_context_current(ctx_);
    }
}

bool WebGL2Backend::initialize(const std::string& canvas_selector, int phys_w, int phys_h) {
    EmscriptenWebGLContextAttributes attrs{};
    emscripten_webgl_init_context_attributes(&attrs);
    attrs.alpha = EM_TRUE;
    attrs.depth = EM_FALSE;
    attrs.stencil = EM_FALSE;
    attrs.antialias = EM_FALSE;
    attrs.premultipliedAlpha = EM_TRUE;
    attrs.preserveDrawingBuffer = EM_FALSE;
    attrs.powerPreference = EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
    attrs.majorVersion = 2;
    attrs.minorVersion = 0;

    ctx_ = emscripten_webgl_create_context(canvas_selector.c_str(), &attrs);
    if (ctx_ <= 0) return false;
    if (emscripten_webgl_make_context_current(ctx_) != EMSCRIPTEN_RESULT_SUCCESS) {
        emscripten_webgl_destroy_context(ctx_);
        ctx_ = 0;
        return false;
    }
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    return create_pipelines();
}

bool WebGL2Backend::create_pipelines() {
    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    auto link = [&](const char* vs_src, const char* fs_src) -> GLuint {
        GLuint vs = compile(GL_VERTEX_SHADER, vs_src);
        GLuint fs = compile(GL_FRAGMENT_SHADER, fs_src);
        if (!vs || !fs) {
            if (vs) glDeleteShader(vs);
            if (fs) glDeleteShader(fs);
            return 0;
        }
        GLuint p = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs);
        glLinkProgram(p);
        glDeleteShader(vs);
        glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            glDeleteProgram(p);
            return 0;
        }
        return p;
    };

    quad_prog_ = link(kEsQuadVS, kEsQuadFS);
    tex_prog_  = link(kEsTexVS, kEsTexFS);
    msdf_prog_ = link(kEsTexVS, kEsMsdfFS);
    line_prog_ = link(kEsLineVS, kEsLineFS);
    if (!quad_prog_ || !tex_prog_ || !msdf_prog_ || !line_prog_) return false;

    u_quad_viewport_    = glGetUniformLocation(quad_prog_, "uViewport");
    u_quad_clip_rect_   = glGetUniformLocation(quad_prog_, "uClipRect");
    u_quad_clip_radii_  = glGetUniformLocation(quad_prog_, "uClipRadii");
    u_quad_outer_rect_  = glGetUniformLocation(quad_prog_, "uOuterClipRect");
    u_quad_outer_radii_ = glGetUniformLocation(quad_prog_, "uOuterClipRadii");

    u_tex_viewport_     = glGetUniformLocation(tex_prog_, "uViewport");
    u_tex_clip_rect_    = glGetUniformLocation(tex_prog_, "uClipRect");
    u_tex_clip_radii_   = glGetUniformLocation(tex_prog_, "uClipRadii");
    u_tex_outer_rect_   = glGetUniformLocation(tex_prog_, "uOuterClipRect");
    u_tex_outer_radii_  = glGetUniformLocation(tex_prog_, "uOuterClipRadii");
    u_tex_sampler_      = glGetUniformLocation(tex_prog_, "uTex");

    u_msdf_viewport_    = glGetUniformLocation(msdf_prog_, "uViewport");
    u_msdf_clip_rect_   = glGetUniformLocation(msdf_prog_, "uClipRect");
    u_msdf_clip_radii_  = glGetUniformLocation(msdf_prog_, "uClipRadii");
    u_msdf_outer_rect_  = glGetUniformLocation(msdf_prog_, "uOuterClipRect");
    u_msdf_outer_radii_ = glGetUniformLocation(msdf_prog_, "uOuterClipRadii");
    u_msdf_sampler_     = glGetUniformLocation(msdf_prog_, "uTex");

    u_line_viewport_    = glGetUniformLocation(line_prog_, "uViewport");
    u_line_clip_rect_   = glGetUniformLocation(line_prog_, "uClipRect");
    u_line_clip_radii_  = glGetUniformLocation(line_prog_, "uClipRadii");
    u_line_outer_rect_  = glGetUniformLocation(line_prog_, "uOuterClipRect");
    u_line_outer_radii_ = glGetUniformLocation(line_prog_, "uOuterClipRadii");
    u_line_seg_         = glGetUniformLocation(line_prog_, "uSeg");
    u_line_color_       = glGetUniformLocation(line_prog_, "uColor");
    u_line_thickness_   = glGetUniformLocation(line_prog_, "uThickness");

    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    auto set_q = [](GLuint i, GLint n, size_t off) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, n, GL_FLOAT, GL_FALSE, sizeof(QuadVertex), reinterpret_cast<const void*>(off));
    };
    set_q(0, 2, offsetof(QuadVertex, pos));
    set_q(1, 2, offsetof(QuadVertex, uv));
    set_q(2, 4, offsetof(QuadVertex, rect));
    set_q(3, 4, offsetof(QuadVertex, inner_rect));
    set_q(4, 4, offsetof(QuadVertex, bg_start));
    set_q(5, 4, offsetof(QuadVertex, bg_end));
    set_q(6, 4, offsetof(QuadVertex, border_color));
    set_q(7, 4, offsetof(QuadVertex, radii));
    set_q(8, 4, offsetof(QuadVertex, params));

    glGenVertexArrays(1, &tex_vao_);
    glGenBuffers(1, &tex_vbo_);
    glBindVertexArray(tex_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, tex_vbo_);
    auto set_t = [](GLuint i, GLint n, size_t off) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, n, GL_FLOAT, GL_FALSE, sizeof(TexVertex), reinterpret_cast<const void*>(off));
    };
    set_t(0, 2, offsetof(TexVertex, pos));
    set_t(1, 2, offsetof(TexVertex, uv));
    set_t(2, 4, offsetof(TexVertex, tint));
    set_t(3, 4, offsetof(TexVertex, params));

    glGenVertexArrays(1, &line_vao_);
    glGenBuffers(1, &line_vbo_);
    glBindVertexArray(line_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, line_vbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 2, nullptr);
    glBindVertexArray(0);
    return true;
}

void WebGL2Backend::resize(int phys_w, int phys_h) {
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
}

void WebGL2Backend::bind_ui_state() {
    glViewport(0, 0, width_, height_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
}

void WebGL2Backend::emit_quad_verts(const float rect[4], const float inner_rect[4],
                                    const float bg0[4], const float bg1[4],
                                    const float border[4], const float radii[4], const float params[4]) {
    const float x0 = rect[0], y0 = rect[1], x1 = rect[0] + rect[2], y1 = rect[1] + rect[3];
    const float xy[6][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y0}, {x1, y1}, {x0, y1}};
    const float uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    for (int i = 0; i < 6; ++i) {
        QuadVertex v{};
        v.pos[0] = xy[i][0]; v.pos[1] = xy[i][1];
        v.uv[0] = uv[i][0];  v.uv[1] = uv[i][1];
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

void WebGL2Backend::emit_tex_verts(float x, float y, float w, float h,
                                   float u0, float v0, float u1, float v1,
                                   const float tint[4], const float params[4]) {
    const float x1 = x + w, y1 = y + h;
    const float xy[6][2] = {{x, y}, {x1, y}, {x, y1}, {x1, y}, {x1, y1}, {x, y1}};
    const float uv[6][2] = {{u0, v0}, {u1, v0}, {u0, v1}, {u1, v0}, {u1, v1}, {u0, v1}};
    for (int i = 0; i < 6; ++i) {
        TexVertex v{};
        v.pos[0] = xy[i][0]; v.pos[1] = xy[i][1];
        v.uv[0] = uv[i][0];  v.uv[1] = uv[i][1];
        std::memcpy(v.tint, tint, sizeof(v.tint));
        std::memcpy(v.params, params, sizeof(v.params));
        tex_verts_.push_back(v);
    }
}

void WebGL2Backend::flush_quad_batch(const ClipStatePx& cs) {
    if (quad_verts_.empty()) return;
    int sx = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx2 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy2 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx2 <= sx || sy2 <= sy) { quad_verts_.clear(); return; }

    glScissor(sx, height_ - sy2, sx2 - sx, sy2 - sy);
    glUseProgram(quad_prog_);
    glUniform2f(u_quad_viewport_, static_cast<float>(width_), static_cast<float>(height_));
    glUniform4f(u_quad_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
    glUniform4f(u_quad_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
    glUniform4f(u_quad_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
    glUniform4f(u_quad_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quad_verts_.size() * sizeof(QuadVertex)),
                 quad_verts_.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(quad_verts_.size()));
    quad_verts_.clear();
}

void WebGL2Backend::flush_tex_batch(const ClipStatePx& cs, GLuint tex_id, bool nearest, bool is_msdf) {
    if (tex_verts_.empty() || !tex_id) { tex_verts_.clear(); return; }
    int sx = std::max(0, static_cast<int>(std::floor(cs.scissor.x)));
    int sy = std::max(0, static_cast<int>(std::floor(cs.scissor.y)));
    int sx2 = std::min(width_, static_cast<int>(std::ceil(cs.scissor.right())));
    int sy2 = std::min(height_, static_cast<int>(std::ceil(cs.scissor.bottom())));
    if (sx2 <= sx || sy2 <= sy) { tex_verts_.clear(); return; }

    glScissor(sx, height_ - sy2, sx2 - sx, sy2 - sy);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_id);
    GLint filt = nearest ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);

    if (is_msdf) {
        glUseProgram(msdf_prog_);
        glUniform2f(u_msdf_viewport_, static_cast<float>(width_), static_cast<float>(height_));
        glUniform4f(u_msdf_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
        glUniform4f(u_msdf_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
        glUniform4f(u_msdf_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
        glUniform4f(u_msdf_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
        glUniform1i(u_msdf_sampler_, 0);
    } else {
        glUseProgram(tex_prog_);
        glUniform2f(u_tex_viewport_, static_cast<float>(width_), static_cast<float>(height_));
        glUniform4f(u_tex_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
        glUniform4f(u_tex_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
        glUniform4f(u_tex_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
        glUniform4f(u_tex_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
        glUniform1i(u_tex_sampler_, 0);
    }
    glBindVertexArray(tex_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, tex_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tex_verts_.size() * sizeof(TexVertex)),
                 tex_verts_.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(tex_verts_.size()));
    tex_verts_.clear();
}

void WebGL2Backend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    make_current();
    quad_verts_.clear();
    tex_verts_.clear();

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
    GLuint t_id = 0;
    bool t_near = false, t_msdf = false;

    auto flush_all = [&]() {
        flush_quad_batch(q_cs);
        flush_tex_batch(t_cs, t_id, t_near, t_msdf);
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
    scene.build_coalesced_indices(cmd_order_, coalesce_scratch_);

    for (uint32_t cmd_idx : cmd_order_) {
        const SceneCommand& cmd = raw_cmds[cmd_idx];
        const ClipStatePx& cs = scaled_clips_[cmd.clip_id];
        if (cs.scissor.empty()) continue;

        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            if (!tex_verts_.empty()) flush_tex_batch(t_cs, t_id, t_near, t_msdf);
            if (!quad_verts_.empty() && !clip_equal(q_cs, cs)) {
                flush_quad_batch(q_cs);
            }
            q_cs = cs;
            if (cmd.kind == PrimitiveKind::Quad) {
                const auto& q = scene.quad(cmd);
                float x = q.bounds.x * dpi_scale, y = q.bounds.y * dpi_scale;
                float w = q.bounds.w * dpi_scale, h = q.bounds.h * dpi_scale;
                if (q.snap_to_pixel) {
                    float rx = std::round(x), ry = std::round(y);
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
                float rad[4] = {q.corner_radii.tr * dpi_scale, q.corner_radii.br * dpi_scale,
                                q.corner_radii.tl * dpi_scale, q.corner_radii.bl * dpi_scale};
                float bw = q.border_width > 0.0f
                               ? (q.snap_to_pixel ? std::max(1.0f, std::round(q.border_width * dpi_scale))
                                                  : q.border_width * dpi_scale)
                               : 0.0f;
                float cell_px = is_chk ? std::max(1.0f, q.pattern_size * dpi_scale) : 0.0f;
                float prm[4] = {bw, cell_px, 0.0f, static_cast<float>(q.gradient)};
                emit_quad_verts(rect, inner, bg0, bg1, border, rad, prm);
            } else {
                const auto& s = scene.shadow(cmd);
                float blur = std::max(0.0f, s.shadow.blur * dpi_scale);
                float spread = s.shadow.spread * dpi_scale;
                float bg0[4] = {s.shadow.color.r, s.shadow.color.g, s.shadow.color.b, s.shadow.color.a};
                float zero4[4] = {0, 0, 0, 0};
                if (s.shadow.inset) {
                    float rect[4] = {s.bounds.x * dpi_scale, s.bounds.y * dpi_scale, s.bounds.w * dpi_scale, s.bounds.h * dpi_scale};
                    float inner[4] = {(s.bounds.x + s.shadow.offset.x) * dpi_scale + spread,
                                      (s.bounds.y + s.shadow.offset.y) * dpi_scale + spread,
                                      std::max(0.0f, s.bounds.w * dpi_scale - spread * 2.0f),
                                      std::max(0.0f, s.bounds.h * dpi_scale - spread * 2.0f)};
                    float rad[4] = {std::max(0.0f, s.corner_radii.tr * dpi_scale), std::max(0.0f, s.corner_radii.br * dpi_scale),
                                    std::max(0.0f, s.corner_radii.tl * dpi_scale), std::max(0.0f, s.corner_radii.bl * dpi_scale)};
                    float prm[4] = {spread, blur, 2.0f, 0.0f};
                    emit_quad_verts(rect, inner, bg0, zero4, zero4, rad, prm);
                } else {
                    float pad = blur * 2.0f + 2.0f;
                    float ix = (s.bounds.x + s.shadow.offset.x) * dpi_scale - spread;
                    float iy = (s.bounds.y + s.shadow.offset.y) * dpi_scale - spread;
                    float iw = std::max(1.0f, s.bounds.w * dpi_scale + spread * 2.0f);
                    float ih = std::max(1.0f, s.bounds.h * dpi_scale + spread * 2.0f);
                    float rect[4] = {ix - pad, iy - pad, iw + pad * 2.0f, ih + pad * 2.0f};
                    float inner[4] = {ix, iy, iw, ih};
                    float rad[4] = {std::max(0.0f, s.corner_radii.tr * dpi_scale + spread),
                                    std::max(0.0f, s.corner_radii.br * dpi_scale + spread),
                                    std::max(0.0f, s.corner_radii.tl * dpi_scale + spread),
                                    std::max(0.0f, s.corner_radii.bl * dpi_scale + spread)};
                    float prm[4] = {0.0f, blur, 1.0f, 0.0f};
                    emit_quad_verts(rect, inner, bg0, zero4, zero4, rad, prm);
                }
            }
        } else if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            if (!quad_verts_.empty()) flush_quad_batch(q_cs);
            bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            const TextureHandle& th = is_msdf ? scene.msdf_icon(cmd).texture : scene.tex_quad(cmd).texture;
            if (!owns_texture(th)) continue;
            const GpuTextureEntry* te = lookup_texture(th.id);
            if (!te || te->gl_id == 0) continue;
            GLuint gid = te->gl_id;
            bool near = is_msdf ? false : scene.tex_quad(cmd).nearest_filter;
            if (!tex_verts_.empty() && (gid != t_id || near != t_near || is_msdf != t_msdf || !clip_equal(t_cs, cs))) {
                flush_tex_batch(t_cs, t_id, t_near, t_msdf);
            }
            t_cs = cs; t_id = gid; t_near = near; t_msdf = is_msdf;
            if (is_msdf) {
                const auto& ic = scene.msdf_icon(cmd);
                float tint[4] = {ic.tint.r, ic.tint.g, ic.tint.b, ic.tint.a};
                float prm[4] = {ic.px_range, static_cast<float>(te->width), static_cast<float>(te->height), 1.0f};
                emit_tex_verts(ic.bounds.x * dpi_scale, ic.bounds.y * dpi_scale,
                               ic.bounds.w * dpi_scale, ic.bounds.h * dpi_scale,
                               ic.uv_rect.x, ic.uv_rect.y, ic.uv_rect.right(), ic.uv_rect.bottom(), tint, prm);
            } else {
                const auto& tq = scene.tex_quad(cmd);
                float tint[4] = {tq.tint.r, tq.tint.g, tq.tint.b, tq.tint.a};
                float mode = (te->format == TextureFormat::R8Unorm) ? 3.0f : ((tq.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f);
                float prm[4] = {0, 0, 0, mode};
                emit_tex_verts(tq.bounds.x * dpi_scale, tq.bounds.y * dpi_scale,
                               tq.bounds.w * dpi_scale, tq.bounds.h * dpi_scale,
                               tq.uv_rect.x, tq.uv_rect.y, tq.uv_rect.right(), tq.uv_rect.bottom(), tint, prm);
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
            float prm[4] = {0, 0, 0, mode};
            emit_tex_verts(fb.bounds.x * dpi_scale, fb.bounds.y * dpi_scale,
                           fb.bounds.w * dpi_scale, fb.bounds.h * dpi_scale, 0, 0, 1, 1, tint, prm);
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
            glUseProgram(line_prog_);
            glUniform2f(u_line_viewport_, static_cast<float>(width_), static_cast<float>(height_));
            glUniform4f(u_line_clip_rect_, cs.r0_rect.x, cs.r0_rect.y, cs.r0_rect.w, cs.r0_rect.h);
            glUniform4f(u_line_clip_radii_, cs.r0_radii.tr, cs.r0_radii.br, cs.r0_radii.tl, cs.r0_radii.bl);
            glUniform4f(u_line_outer_rect_, cs.r1_rect.x, cs.r1_rect.y, cs.r1_rect.w, cs.r1_rect.h);
            glUniform4f(u_line_outer_radii_, cs.r1_radii.tr, cs.r1_radii.br, cs.r1_radii.tl, cs.r1_radii.bl);
            glUniform4f(u_line_seg_, ax, ay, bx, by);
            glUniform4f(u_line_color_, ln.color.r, ln.color.g, ln.color.b, ln.color.a);
            glUniform1f(u_line_thickness_, thick);
            const float verts[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
            glBindVertexArray(line_vao_);
            glBindBuffer(GL_ARRAY_BUFFER, line_vbo_);
            glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, 6);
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
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
}

Status WebGL2Backend::present(bool) {
    if (ctx_ > 0 && emscripten_is_webgl_context_lost(ctx_)) {
        return Status::error(StatusCode::DeviceLost, "WebGL2 context lost");
    }
    return Status::Ok();
}

TextureHandle WebGL2Backend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool WebGL2Backend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                         const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle WebGL2Backend::create_texture(const TextureDesc& desc) {
    if (desc.width <= 0 || desc.height <= 0) return {};
    GLint internal_fmt = GL_RGBA8;
    GLenum pixel_fmt = GL_RGBA;
    GLenum pixel_type = GL_UNSIGNED_BYTE;
    if (desc.format == TextureFormat::R8Unorm) {
        internal_fmt = GL_R8;
        pixel_fmt = GL_RED;
    } else if (desc.format == TextureFormat::Rgba16Float) {
        internal_fmt = GL_RGBA16F;
        pixel_fmt = GL_RGBA;
        pixel_type = GL_HALF_FLOAT;
    } else if (desc.format != TextureFormat::Rgba8Unorm) {
        return {};
    }
    const int bpp = bytes_per_pixel(desc.format);
    const bool tight = (desc.initial_stride_bytes == 0 || desc.initial_stride_bytes == desc.width * bpp);

    make_current();
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return {};
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, desc.width, desc.height, 0,
                 pixel_fmt, pixel_type, (desc.initial_data && tight) ? desc.initial_data : nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    uint64_t id = next_tex_id_++;
    textures_[id] = GpuTextureEntry{tex, desc.width, desc.height, desc.format};
    TextureHandle th{id, reinterpret_cast<void*>(static_cast<uintptr_t>(tex)),
                     desc.width, desc.height, device_epoch(), desc.format, false};
    if (desc.initial_data && !tight) {
        update_texture(th, 0, 0, desc.width, desc.height, desc.initial_data, desc.initial_stride_bytes);
    }
    return th;
}

bool WebGL2Backend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                   const void* data, int stride_bytes) {
    if (!owns_texture(tex) || !data || w <= 0 || h <= 0) return false;
    auto it = textures_.find(tex.id);
    if (it == textures_.end()) return false;

    GLenum pixel_fmt = GL_RGBA;
    GLenum pixel_type = GL_UNSIGNED_BYTE;
    if (it->second.format == TextureFormat::R8Unorm) {
        pixel_fmt = GL_RED;
    } else if (it->second.format == TextureFormat::Rgba16Float) {
        pixel_type = GL_HALF_FLOAT;
    }
    const int bpp = bytes_per_pixel(it->second.format);
    const int eff_stride = stride_bytes > 0 ? stride_bytes : (w * bpp);
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(it->second.width, x + w);
    const int y1 = std::min(it->second.height, y + h);
    if (x1 <= x0 || y1 <= y0) return false;
    const int rw = x1 - x0;
    const int rh = y1 - y0;
    const int row_bytes = rw * bpp;
    const auto* src_bytes = static_cast<const uint8_t*>(data);
    const uint8_t* src_base = src_bytes + static_cast<size_t>(y0 - y) * static_cast<size_t>(eff_stride)
                            + static_cast<size_t>(x0 - x) * static_cast<size_t>(bpp);

    make_current();
    glBindTexture(GL_TEXTURE_2D, it->second.gl_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (eff_stride == row_bytes) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, rw, rh, pixel_fmt, pixel_type, src_base);
    } else {
        std::vector<uint8_t> packed(static_cast<size_t>(row_bytes) * static_cast<size_t>(rh));
        for (int row = 0; row < rh; ++row) {
            std::memcpy(packed.data() + static_cast<size_t>(row) * static_cast<size_t>(row_bytes),
                        src_base + static_cast<size_t>(row) * static_cast<size_t>(eff_stride),
                        static_cast<size_t>(row_bytes));
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, rw, rh, pixel_fmt, pixel_type, packed.data());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void WebGL2Backend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex)) {
        auto it = textures_.find(tex.id);
        if (it != textures_.end()) {
            make_current();
            if (it->second.gl_id) glDeleteTextures(1, &it->second.gl_id);
            textures_.erase(it);
        }
    }
    tex = {};
}

} // namespace prismaui

#endif // __EMSCRIPTEN__
