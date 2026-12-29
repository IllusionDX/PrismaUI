#pragma once

namespace prismaui::gl3_shaders {

// Pure GLSL 1.30 (OpenGL 3.0+) shaders shared across Windows (WGL) and Linux (GLX/EGL).
// Supports dual nested rounded SDF clip intersection, premultiplied vs straight alpha textures,
// 4-corner SDF quads, outer & inset analytical shadows, IGN micro-dither, median-of-3 MSDF icons,
// and anti-aliased vector triangle meshes (`PathBuilder`).

inline constexpr const char* kQuadVS = R"GLSL(
#version 130
in vec2 aPos;
in vec2 aUv;
in vec4 aRect;
in vec4 aInnerRect;
in vec4 aBgStart;
in vec4 aBgEnd;
in vec4 aBorderColor;
in vec4 aRadii;
in vec4 aParams;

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
    vec2 ndc = vec2(
        (aPos.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (aPos.y / uViewport.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos;
    vUv = aUv;
    vRect = aRect;
    vInnerRect = aInnerRect;
    vBgStart = aBgStart;
    vBgEnd = aBgEnd;
    vBorderColor = aBorderColor;
    vRadii = aRadii;
    vParams = aParams;
}
)GLSL";

inline constexpr const char* kQuadFS = R"GLSL(
#version 130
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
    float n = fract(magic.z * fract(dot(floor(pixelPos), magic.xy)));
    return (n - 0.5) / 255.0;
}

float singleClipAlpha(vec2 screenPx, vec4 crect, vec4 cradii) {
    float maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) return 1.0;
    vec2 halfSize = crect.zw * 0.5;
    vec2 center = crect.xy + halfSize;
    float d = sdRoundedBox4(screenPx - center, halfSize, cradii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

float roundedClipAlpha(vec2 screenPx) {
    return singleClipAlpha(screenPx, uClipRect, uClipRadii) *
           singleClipAlpha(screenPx, uOuterClipRect, uOuterClipRadii);
}

void main() {
    float clipA = roundedClipAlpha(vScreenPx);
    if (clipA <= 0.001) discard;

    if (vParams.z > 1.5) {
        // Inset analytical shadow (vParams.z == 2.0, vParams.x == spread_px, vParams.y == blur_px)
        vec2 outerHalf = vRect.zw * 0.5;
        vec2 outerCenter = vRect.xy + outerHalf;
        float dOuter = sdRoundedBox4(vScreenPx - outerCenter, outerHalf, vRadii);
        float outerMask = clamp(0.5 - dOuter / 0.75, 0.0, 1.0);
        if (outerMask <= 0.001) discard;
        float t = 1.0;
        if (vInnerRect.z > 0.0 && vInnerRect.w > 0.0) {
            vec2 cavHalf = vInnerRect.zw * 0.5;
            vec2 cavCenter = vInnerRect.xy + cavHalf;
            vec4 cavRadii = max(vRadii - vec4(vParams.x), vec4(0.0));
            float dCav = sdRoundedBox4(vScreenPx - cavCenter, cavHalf, cavRadii);
            float sigma = max(0.5, vParams.y * 0.5);
            t = clamp(0.5 + 0.5 * tanh(dCav / (sigma * 1.15)), 0.0, 1.0);
        }
        float alpha = vBgStart.a * t * outerMask * clipA;
        if (alpha <= 0.001) discard;
        oColor = vec4(vBgStart.rgb * alpha, alpha);
        return;
    }

    if (vParams.z > 0.5) {
        // Outer analytical drop shadow (vParams.z == 1.0)
        vec2 halfSize = vInnerRect.zw * 0.5;
        vec2 center = vInnerRect.xy + halfSize;
        float d = sdRoundedBox4(vScreenPx - center, halfSize, vRadii);
        float sigma = max(0.5, vParams.y * 0.5);
        float t = clamp(0.5 - 0.5 * tanh(d / (sigma * 1.15)), 0.0, 1.0);
        float alpha = vBgStart.a * t * clipA;
        if (alpha <= 0.001) discard;
        oColor = vec4(vBgStart.rgb * alpha, alpha);
        return;
    }

    vec2 halfSize = vRect.zw * 0.5;
    vec2 center = vRect.xy + halfSize;
    float d = sdRoundedBox4(vScreenPx - center, halfSize, vRadii);

    float aa = 0.75;
    float outerAlpha = clamp(0.5 - d / aa, 0.0, 1.0) * clipA;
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
        float innerMask = clamp(0.5 - (d + bw) / aa, 0.0, 1.0);
        vec4 pBorder = vec4(vBorderColor.rgb * vBorderColor.a, vBorderColor.a);
        vec4 pFill   = vec4(fill.rgb * fill.a, fill.a);
        oColor = mix(pBorder, pFill, innerMask) * outerAlpha;
        return;
    }
    float outA = fill.a * outerAlpha;
    oColor = vec4(fill.rgb * outA, outA);
}
)GLSL";

inline constexpr const char* kTexVS = R"GLSL(
#version 130
in vec2 aPos;
in vec2 aUv;
in vec4 aTint;
in vec4 aParams;

uniform vec2 uViewport;

out vec2 vScreenPx;
out vec2 vUv;
flat out vec4 vTint;
flat out vec4 vParams;

void main() {
    vec2 ndc = vec2(
        (aPos.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (aPos.y / uViewport.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos;
    vUv = aUv;
    vTint = aTint;
    vParams = aParams;
}
)GLSL";

inline constexpr const char* kTexFS = R"GLSL(
#version 130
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
    vec2 center = crect.xy + halfSize;
    float d = sdRoundedBox4(screenPx - center, halfSize, cradii);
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
        // Premultiplied source texture (vParams.w == 2.0): scale by tint.a * clipA without re-multiplying by texel.a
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

inline constexpr const char* kMsdfFS = R"GLSL(
#version 130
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
    vec2 center = crect.xy + halfSize;
    float d = sdRoundedBox4(screenPx - center, halfSize, cradii);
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

inline constexpr const char* kLineVS = R"GLSL(
#version 130
in vec2 aPos;
uniform vec2 uViewport;
out vec2 vScreenPx;
void main() {
    vec2 ndc = vec2((aPos.x / uViewport.x) * 2.0 - 1.0, 1.0 - (aPos.y / uViewport.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos;
}
)GLSL";

inline constexpr const char* kLineFS = R"GLSL(
#version 130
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
    vec2 center = crect.xy + halfSize;
    float d = sdRoundedBox4(screenPx - center, halfSize, cradii);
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

inline constexpr const char* kMeshVS = R"GLSL(
#version 130
in vec2 aPos;
in vec4 aColor;
uniform vec2 uViewport;
out vec2 vScreenPx;
out vec4 vColor;
void main() {
    vec2 ndc = vec2((aPos.x / uViewport.x) * 2.0 - 1.0, 1.0 - (aPos.y / uViewport.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreenPx = aPos;
    vColor = aColor;
}
)GLSL";

inline constexpr const char* kMeshFS = R"GLSL(
#version 130
in vec2 vScreenPx;
in vec4 vColor;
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
    vec2 center = crect.xy + halfSize;
    float d = sdRoundedBox4(screenPx - center, halfSize, cradii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

void main() {
    float clipA = singleClipAlpha(vScreenPx, uClipRect, uClipRadii) *
                  singleClipAlpha(vScreenPx, uOuterClipRect, uOuterClipRadii);
    float a = vColor.a * clipA;
    if (a <= 0.001) discard;
    oColor = vec4(vColor.rgb * a, a);
}
)GLSL";

} // namespace prismaui::gl3_shaders
