#if defined(__APPLE__)

#include "metal_backend.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace pui {

namespace {

static NSString* const kMetalShaders = @R"MSL(
#include <metal_stdlib>
using namespace metal;

struct Uniforms {
    float4 viewport;   // w, h, 0, 0
    float4 clip_rect;  // x, y, w, h
    float4 clip_radii; // tr, br, tl, bl
};

struct QuadVertex {
    float2 pos;
    float2 uv;
    float4 rect;
    float4 inner_rect;
    float4 bg_start;
    float4 bg_end;
    float4 border_color;
    float4 radii;
    float4 params;
};

struct QuadOut {
    float4 clip_pos [[position]];
    float2 screen_px;
    float2 uv;
    float4 rect [[flat]];
    float4 inner_rect [[flat]];
    float4 bg_start [[flat]];
    float4 bg_end [[flat]];
    float4 border_color [[flat]];
    float4 radii [[flat]];
    float4 params [[flat]];
};

inline float sdRoundedBox4(float2 p, float2 b, float4 r) {
    float2 rr = (p.x > 0.0) ? r.xy : r.zw;
    float rad = min((p.y > 0.0) ? rr.y : rr.x, min(b.x, b.y));
    float2 q = abs(p) - b + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

inline float ignDither(float2 pixelPos) {
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return (fract(magic.z * fract(dot(pixelPos, magic.xy))) - 0.5) / 255.0;
}

inline float roundedClipAlpha(float2 screenPx, float4 clipRect, float4 clipRadii) {
    float maxR = max(max(clipRadii.x, clipRadii.y), max(clipRadii.z, clipRadii.w));
    if (maxR <= 0.25) return 1.0;
    float2 hs = clipRect.zw * 0.5;
    float d = sdRoundedBox4(screenPx - (clipRect.xy + hs), hs, clipRadii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

vertex QuadOut quad_vs(const device QuadVertex* verts [[buffer(0)]],
                       constant Uniforms& u [[buffer(1)]],
                       uint vid [[vertex_id]]) {
    QuadVertex i = verts[vid];
    QuadOut o;
    float2 ndc = float2((i.pos.x / u.viewport.x) * 2.0 - 1.0,
                        1.0 - (i.pos.y / u.viewport.y) * 2.0);
    o.clip_pos = float4(ndc, 0.0, 1.0);
    o.screen_px = i.pos;
    o.uv = i.uv;
    o.rect = i.rect;
    o.inner_rect = i.inner_rect;
    o.bg_start = i.bg_start;
    o.bg_end = i.bg_end;
    o.border_color = i.border_color;
    o.radii = i.radii;
    o.params = i.params;
    return o;
}

fragment float4 quad_fs(QuadOut i [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float clipA = roundedClipAlpha(i.screen_px, u.clip_rect, u.clip_radii);
    if (clipA <= 0.001) discard_fragment();

    if (i.params.z > 0.5) {
        float2 hs = i.inner_rect.zw * 0.5;
        float d = sdRoundedBox4(i.screen_px - (i.inner_rect.xy + hs), hs, i.radii);
        float sigma = max(0.5, i.params.y * 0.5);
        float t = clamp(0.5 - 0.5 * tanh(d / (sigma * 1.15)), 0.0, 1.0);
        float alpha = i.bg_start.a * t * clipA;
        if (alpha <= 0.001) discard_fragment();
        return float4(i.bg_start.rgb * alpha, alpha);
    }

    float2 hs = i.rect.zw * 0.5;
    float d = sdRoundedBox4(i.screen_px - (i.rect.xy + hs), hs, i.radii);
    float outerA = clamp(0.5 - d / 0.75, 0.0, 1.0) * clipA;
    if (outerA <= 0.001) discard_fragment();

    float4 fill = i.bg_start;
    if (i.params.w > 0.5) {
        float gt = (i.params.w < 1.5) ? i.uv.y : i.uv.x;
        fill = mix(i.bg_start, i.bg_end, gt);
        fill.rgb = clamp(fill.rgb + ignDither(i.screen_px), 0.0, 1.0);
    }

    float bw = i.params.x;
    if (bw > 0.0 && i.border_color.a > 0.001) {
        float innerMask = clamp(0.5 - (d + bw) / 0.75, 0.0, 1.0);
        float4 pBorder = float4(i.border_color.rgb * i.border_color.a, i.border_color.a);
        float4 pFill   = float4(fill.rgb * fill.a, fill.a);
        return mix(pBorder, pFill, innerMask) * outerA;
    }
    float outA = fill.a * outerA;
    return float4(fill.rgb * outA, outA);
}

struct TexVertex {
    float2 pos;
    float2 uv;
    float4 tint;
    float4 params;
};

struct TexOut {
    float4 clip_pos [[position]];
    float2 screen_px;
    float2 uv;
    float4 tint [[flat]];
    float4 params [[flat]];
};

vertex TexOut tex_vs(const device TexVertex* verts [[buffer(0)]],
                     constant Uniforms& u [[buffer(1)]],
                     uint vid [[vertex_id]]) {
    TexVertex i = verts[vid];
    TexOut o;
    float2 ndc = float2((i.pos.x / u.viewport.x) * 2.0 - 1.0,
                        1.0 - (i.pos.y / u.viewport.y) * 2.0);
    o.clip_pos = float4(ndc, 0.0, 1.0);
    o.screen_px = i.pos;
    o.uv = i.uv;
    o.tint = i.tint;
    o.params = i.params;
    return o;
}

fragment float4 tex_fs(TexOut i [[stage_in]],
                       constant Uniforms& u [[buffer(1)]],
                       texture2d<float> tex [[texture(0)]],
                       sampler samp [[sampler(0)]]) {
    float clipA = roundedClipAlpha(i.screen_px, u.clip_rect, u.clip_radii);
    if (clipA <= 0.001) discard_fragment();
    float4 t = tex.sample(samp, i.uv) * i.tint;
    float a = t.a * clipA;
    if (a <= 0.001) discard_fragment();
    return float4(t.rgb * a, a);
}

inline float median3(float r, float g, float b) {
    return max(min(r, g), min(max(r, g), b));
}

fragment float4 msdf_fs(TexOut i [[stage_in]],
                        constant Uniforms& u [[buffer(1)]],
                        texture2d<float> tex [[texture(0)]],
                        sampler samp [[sampler(0)]]) {
    float clipA = roundedClipAlpha(i.screen_px, u.clip_rect, u.clip_radii);
    if (clipA <= 0.001) discard_fragment();
    float3 msd = tex.sample(samp, i.uv).rgb;
    float sd = median3(msd.r, msd.g, msd.b);
    float2 unitRange = float2(i.params.x) / max(i.params.yz, float2(1.0));
    float2 screenTexSize = float2(1.0) / max(fwidth(i.uv), float2(1e-5));
    float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
    float alpha = clamp(screenPxRange * (sd - 0.5) + 0.5, 0.0, 1.0) * i.tint.a * clipA;
    if (alpha <= 0.001) discard_fragment();
    return float4(i.tint.rgb * alpha, alpha);
}
)MSL";

struct MtlUniforms {
    float viewport[4];
    float clip_rect[4];
    float clip_radii[4];
};

struct MtlQuadVertex {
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

struct MtlTexVertex {
    float pos[2];
    float uv[2];
    float tint[4];
    float params[4];
};

} // namespace

struct MetalBackend::MetalState {
    CAMetalLayer* layer = nil;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLRenderPipelineState> quad_pso = nil;
    id<MTLRenderPipelineState> tex_pso = nil;
    id<MTLRenderPipelineState> msdf_pso = nil;
    id<MTLSamplerState> linear_samp = nil;
    id<MTLSamplerState> nearest_samp = nil;
    id<CAMetalDrawable> pending_drawable = nil;
    id<MTLCommandBuffer> pending_cmd = nil;

    struct TexEntry {
        id<MTLTexture> tex = nil;
        int width = 0;
        int height = 0;
    };
    std::unordered_map<uint64_t, TexEntry> textures;
};

MetalBackend::MetalBackend() : mtl_(std::make_unique<MetalState>()) {}

MetalBackend::~MetalBackend() {
    destroy_texture(cpu_upload_tex_);
    mtl_->textures.clear();
}

void* MetalBackend::native_device() const {
    return (__bridge void*)mtl_->device;
}

void* MetalBackend::native_context() const {
    return (__bridge void*)mtl_->queue;
}

bool MetalBackend::initialize(void* ca_metal_layer, int phys_w, int phys_h) {
    if (!ca_metal_layer) return false;
    @autoreleasepool {
        mtl_->device = MTLCreateSystemDefaultDevice();
        if (!mtl_->device) return false;
        mtl_->queue = [mtl_->device newCommandQueue];
        if (!mtl_->queue) return false;

        mtl_->layer = (__bridge CAMetalLayer*)ca_metal_layer;
        mtl_->layer.device = mtl_->device;
        mtl_->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        mtl_->layer.framebufferOnly = YES;
        width_ = std::max(1, phys_w);
        height_ = std::max(1, phys_h);
        mtl_->layer.drawableSize = CGSizeMake(width_, height_);

        NSError* err = nil;
        id<MTLLibrary> lib = [mtl_->device newLibraryWithSource:kMetalShaders options:nil error:&err];
        if (!lib) return false;

        auto make_pso = [&](NSString* vs_name, NSString* fs_name) -> id<MTLRenderPipelineState> {
            MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
            d.vertexFunction = [lib newFunctionWithName:vs_name];
            d.fragmentFunction = [lib newFunctionWithName:fs_name];
            d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            d.colorAttachments[0].blendingEnabled = YES;
            d.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
            d.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
            d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
            d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
            d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            NSError* perr = nil;
            return [mtl_->device newRenderPipelineStateWithDescriptor:d error:&perr];
        };

        mtl_->quad_pso = make_pso(@"quad_vs", @"quad_fs");
        mtl_->tex_pso  = make_pso(@"tex_vs", @"tex_fs");
        mtl_->msdf_pso = make_pso(@"tex_vs", @"msdf_fs");
        if (!mtl_->quad_pso || !mtl_->tex_pso || !mtl_->msdf_pso) return false;

        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        mtl_->linear_samp = [mtl_->device newSamplerStateWithDescriptor:sd];
        sd.minFilter = MTLSamplerMinMagFilterNearest;
        sd.magFilter = MTLSamplerMinMagFilterNearest;
        mtl_->nearest_samp = [mtl_->device newSamplerStateWithDescriptor:sd];

        return mtl_->linear_samp && mtl_->nearest_samp;
    }
}

void MetalBackend::resize(int phys_w, int phys_h) {
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    @autoreleasepool {
        if (mtl_->layer) {
            mtl_->layer.drawableSize = CGSizeMake(width_, height_);
        }
    }
}

void MetalBackend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    if (!mtl_->layer || !mtl_->device || !mtl_->queue) return;
    @autoreleasepool {
        id<CAMetalDrawable> drawable = [mtl_->layer nextDrawable];
        if (!drawable) return;

        id<MTLCommandBuffer> cmd = [mtl_->queue commandBuffer];
        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = drawable.texture;
        rpd.colorAttachments[0].loadAction = MTLLoadActionClear;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
        rpd.colorAttachments[0].clearColor = MTLClearColorMake(clear_color.r, clear_color.g, clear_color.b, 1.0);

        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rpd];
        MTLViewport vp{0.0, 0.0, static_cast<double>(width_), static_cast<double>(height_), 0.0, 1.0};
        [enc setViewport:vp];

        std::vector<MtlQuadVertex> qverts;
        std::vector<MtlTexVertex> tverts;
        Rect q_clip{0, 0, static_cast<float>(width_), static_cast<float>(height_)};
        Corners q_radii{};
        Rect t_clip = q_clip;
        Corners t_radii{};
        uint64_t t_id = 0;
        bool t_near = false, t_msdf = false;

        auto set_scissor_and_uniforms = [&](Rect clip_px, Corners clip_r) -> bool {
            int sx = std::max(0, static_cast<int>(std::floor(clip_px.x)));
            int sy = std::max(0, static_cast<int>(std::floor(clip_px.y)));
            int sx2 = std::min(width_, static_cast<int>(std::ceil(clip_px.right())));
            int sy2 = std::min(height_, static_cast<int>(std::ceil(clip_px.bottom())));
            if (sx2 <= sx || sy2 <= sy) return false;
            MTLScissorRect sc{static_cast<NSUInteger>(sx), static_cast<NSUInteger>(sy),
                              static_cast<NSUInteger>(sx2 - sx), static_cast<NSUInteger>(sy2 - sy)};
            [enc setScissorRect:sc];
            MtlUniforms u{};
            u.viewport[0] = static_cast<float>(width_); u.viewport[1] = static_cast<float>(height_);
            u.clip_rect[0] = clip_px.x; u.clip_rect[1] = clip_px.y;
            u.clip_rect[2] = clip_px.w; u.clip_rect[3] = clip_px.h;
            u.clip_radii[0] = clip_r.tr; u.clip_radii[1] = clip_r.br;
            u.clip_radii[2] = clip_r.tl; u.clip_radii[3] = clip_r.bl;
            [enc setVertexBytes:&u length:sizeof(u) atIndex:1];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:1];
            return true;
        };

        auto flush_quads = [&]() {
            if (qverts.empty()) return;
            if (set_scissor_and_uniforms(q_clip, q_radii)) {
                id<MTLBuffer> vb = [mtl_->device newBufferWithBytes:qverts.data()
                                                             length:qverts.size() * sizeof(MtlQuadVertex)
                                                            options:MTLResourceStorageModeShared];
                [enc setRenderPipelineState:mtl_->quad_pso];
                [enc setVertexBuffer:vb offset:0 atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:qverts.size()];
            }
            qverts.clear();
        };

        auto flush_tex = [&]() {
            if (tverts.empty() || t_id == 0) { tverts.clear(); return; }
            auto it = mtl_->textures.find(t_id);
            if (it != mtl_->textures.end() && set_scissor_and_uniforms(t_clip, t_radii)) {
                id<MTLBuffer> vb = [mtl_->device newBufferWithBytes:tverts.data()
                                                             length:tverts.size() * sizeof(MtlTexVertex)
                                                            options:MTLResourceStorageModeShared];
                [enc setRenderPipelineState:(t_msdf ? mtl_->msdf_pso : mtl_->tex_pso)];
                [enc setVertexBuffer:vb offset:0 atIndex:0];
                [enc setFragmentTexture:it->second.tex atIndex:0];
                [enc setFragmentSamplerState:(t_near ? mtl_->nearest_samp : mtl_->linear_samp) atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:tverts.size()];
            }
            tverts.clear();
        };

        for (const auto& c : scene.commands()) {
            Rect clip_px{c.clip.x * dpi_scale, c.clip.y * dpi_scale, c.clip.w * dpi_scale, c.clip.h * dpi_scale};
            Corners clip_r{c.clip_radii.tl * dpi_scale, c.clip_radii.tr * dpi_scale,
                           c.clip_radii.br * dpi_scale, c.clip_radii.bl * dpi_scale};

            if (c.kind == PrimitiveKind::Quad || c.kind == PrimitiveKind::Shadow) {
                flush_tex();
                if (!qverts.empty() &&
                    (clip_px.x != q_clip.x || clip_px.y != q_clip.y || clip_px.w != q_clip.w || clip_px.h != q_clip.h ||
                     clip_r.tl != q_radii.tl || clip_r.tr != q_radii.tr || clip_r.br != q_radii.br || clip_r.bl != q_radii.bl)) {
                    flush_quads();
                }
                q_clip = clip_px; q_radii = clip_r;

                float rect[4]{}, inner[4]{}, bg0[4]{}, bg1[4]{}, border[4]{}, rad[4]{}, prm[4]{};
                if (c.kind == PrimitiveKind::Quad) {
                    const auto& q = c.quad;
                    float x = q.bounds.x * dpi_scale, y = q.bounds.y * dpi_scale;
                    float w = q.bounds.w * dpi_scale, h = q.bounds.h * dpi_scale;
                    if (q.snap_to_pixel) {
                        float rx = std::round(x), ry = std::round(y);
                        w = std::max(1.0f, std::round(x + w) - rx);
                        h = std::max(1.0f, std::round(y + h) - ry);
                        x = rx; y = ry;
                    }
                    rect[0] = x; rect[1] = y; rect[2] = w; rect[3] = h;
                    std::memcpy(inner, rect, sizeof(inner));
                    bg0[0] = q.background.r; bg0[1] = q.background.g; bg0[2] = q.background.b; bg0[3] = q.background.a;
                    bg1[0] = q.background_end.r; bg1[1] = q.background_end.g; bg1[2] = q.background_end.b; bg1[3] = q.background_end.a;
                    border[0] = q.border_color.r; border[1] = q.border_color.g; border[2] = q.border_color.b; border[3] = q.border_color.a;
                    rad[0] = q.corner_radii.tr * dpi_scale; rad[1] = q.corner_radii.br * dpi_scale;
                    rad[2] = q.corner_radii.tl * dpi_scale; rad[3] = q.corner_radii.bl * dpi_scale;
                    prm[0] = q.border_width > 0.0f ? std::max(1.0f, std::round(q.border_width * dpi_scale)) : 0.0f;
                    prm[3] = q.gradient == GradientDirection::Vertical ? 1.0f
                           : (q.gradient == GradientDirection::Horizontal ? 2.0f : 0.0f);
                } else {
                    const auto& s = c.shadow;
                    float blur = std::max(0.0f, s.shadow.blur * dpi_scale);
                    float spread = s.shadow.spread * dpi_scale;
                    float pad = blur * 2.0f + 2.0f;
                    inner[0] = (s.bounds.x + s.shadow.offset.x) * dpi_scale - spread;
                    inner[1] = (s.bounds.y + s.shadow.offset.y) * dpi_scale - spread;
                    inner[2] = std::max(1.0f, s.bounds.w * dpi_scale + spread * 2.0f);
                    inner[3] = std::max(1.0f, s.bounds.h * dpi_scale + spread * 2.0f);
                    rect[0] = inner[0] - pad; rect[1] = inner[1] - pad;
                    rect[2] = inner[2] + pad * 2.0f; rect[3] = inner[3] + pad * 2.0f;
                    bg0[0] = s.shadow.color.r; bg0[1] = s.shadow.color.g; bg0[2] = s.shadow.color.b; bg0[3] = s.shadow.color.a;
                    rad[0] = s.corner_radii.tr * dpi_scale; rad[1] = s.corner_radii.br * dpi_scale;
                    rad[2] = s.corner_radii.tl * dpi_scale; rad[3] = s.corner_radii.bl * dpi_scale;
                    prm[1] = blur; prm[2] = 1.0f;
                }
                const float x0 = rect[0], y0 = rect[1], x1 = rect[0] + rect[2], y1 = rect[1] + rect[3];
                const float xy[6][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y0}, {x1, y1}, {x0, y1}};
                const float uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
                for (int i = 0; i < 6; ++i) {
                    MtlQuadVertex v{};
                    v.pos[0] = xy[i][0]; v.pos[1] = xy[i][1];
                    v.uv[0] = uv[i][0]; v.uv[1] = uv[i][1];
                    std::memcpy(v.rect, rect, sizeof(rect));
                    std::memcpy(v.inner_rect, inner, sizeof(inner));
                    std::memcpy(v.bg_start, bg0, sizeof(bg0));
                    std::memcpy(v.bg_end, bg1, sizeof(bg1));
                    std::memcpy(v.border_color, border, sizeof(border));
                    std::memcpy(v.radii, rad, sizeof(rad));
                    std::memcpy(v.params, prm, sizeof(prm));
                    qverts.push_back(v);
                }
            } else if (c.kind == PrimitiveKind::TextureQuad || c.kind == PrimitiveKind::MsdfIcon) {
                flush_quads();
                bool is_msdf = (c.kind == PrimitiveKind::MsdfIcon);
                uint64_t tid = is_msdf ? c.msdf_icon.texture.id : c.texture_quad.texture.id;
                auto it = mtl_->textures.find(tid);
                if (it == mtl_->textures.end()) continue;
                bool near = is_msdf ? false : c.texture_quad.nearest_filter;
                if (!tverts.empty() &&
                    (tid != t_id || near != t_near || is_msdf != t_msdf ||
                     clip_px.x != t_clip.x || clip_px.y != t_clip.y || clip_px.w != t_clip.w || clip_px.h != t_clip.h ||
                     clip_r.tl != t_radii.tl || clip_r.tr != t_radii.tr || clip_r.br != t_radii.br || clip_r.bl != t_radii.bl)) {
                    flush_tex();
                }
                t_clip = clip_px; t_radii = clip_r; t_id = tid; t_near = near; t_msdf = is_msdf;

                float x = (is_msdf ? c.msdf_icon.bounds.x : c.texture_quad.bounds.x) * dpi_scale;
                float y = (is_msdf ? c.msdf_icon.bounds.y : c.texture_quad.bounds.y) * dpi_scale;
                float w = (is_msdf ? c.msdf_icon.bounds.w : c.texture_quad.bounds.w) * dpi_scale;
                float h = (is_msdf ? c.msdf_icon.bounds.h : c.texture_quad.bounds.h) * dpi_scale;
                Rect uvr = is_msdf ? c.msdf_icon.uv_rect : c.texture_quad.uv_rect;
                Color tc = is_msdf ? c.msdf_icon.tint : c.texture_quad.tint;
                float tint[4] = {tc.r, tc.g, tc.b, tc.a};
                float prm[4] = {is_msdf ? c.msdf_icon.px_range : 0.0f,
                                static_cast<float>(it->second.width), static_cast<float>(it->second.height),
                                is_msdf ? 1.0f : 0.0f};
                const float xy[6][2] = {{x, y}, {x + w, y}, {x, y + h}, {x + w, y}, {x + w, y + h}, {x, y + h}};
                const float uv[6][2] = {{uvr.x, uvr.y}, {uvr.right(), uvr.y}, {uvr.x, uvr.bottom()},
                                        {uvr.right(), uvr.y}, {uvr.right(), uvr.bottom()}, {uvr.x, uvr.bottom()}};
                for (int i = 0; i < 6; ++i) {
                    MtlTexVertex v{};
                    v.pos[0] = xy[i][0]; v.pos[1] = xy[i][1];
                    v.uv[0] = uv[i][0]; v.uv[1] = uv[i][1];
                    std::memcpy(v.tint, tint, sizeof(tint));
                    std::memcpy(v.params, prm, sizeof(prm));
                    tverts.push_back(v);
                }
            } else if (c.kind == PrimitiveKind::CustomGpuDraw) {
                flush_quads();
                flush_tex();
                if (c.custom_draw) {
                    Rect b_px{c.custom_bounds.x * dpi_scale, c.custom_bounds.y * dpi_scale,
                              c.custom_bounds.w * dpi_scale, c.custom_bounds.h * dpi_scale};
                    c.custom_draw(*this, b_px, clip_px);
                }
            }
        }

        flush_quads();
        flush_tex();
        [enc endEncoding];

        mtl_->pending_drawable = drawable;
        mtl_->pending_cmd = cmd;
    }
}

Status MetalBackend::present(bool vsync) {
    @autoreleasepool {
        if (mtl_->layer && vsync != last_vsync_) {
            mtl_->layer.displaySyncEnabled = vsync ? YES : NO;
            last_vsync_ = vsync;
        }
        if (mtl_->pending_cmd && mtl_->pending_drawable) {
            [mtl_->pending_cmd presentDrawable:mtl_->pending_drawable];
            [mtl_->pending_cmd commit];
        }
        mtl_->pending_drawable = nil;
        mtl_->pending_cmd = nil;
    }
    return Status::Ok();
}

TextureHandle MetalBackend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    if (!mtl_->device || width <= 0 || height <= 0) return {};
    @autoreleasepool {
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:static_cast<NSUInteger>(width)
                                        height:static_cast<NSUInteger>(height)
                                     mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> tex = [mtl_->device newTextureWithDescriptor:td];
        if (!tex) return {};
        if (initial_rgba8) {
            MTLRegion r = MTLRegionMake2D(0, 0, static_cast<NSUInteger>(width), static_cast<NSUInteger>(height));
            [tex replaceRegion:r mipmapLevel:0 withBytes:initial_rgba8 bytesPerRow:static_cast<NSUInteger>(width * 4)];
        }
        uint64_t id = next_tex_id_++;
        mtl_->textures[id] = MetalState::TexEntry{tex, width, height};
        return TextureHandle{id, (__bridge void*)tex, width, height};
    }
}

bool MetalBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                        const uint8_t* rgba8, int stride_bytes) {
    auto it = mtl_->textures.find(tex.id);
    if (it == mtl_->textures.end() || !rgba8 || w <= 0 || h <= 0) return false;
    @autoreleasepool {
        MTLRegion r = MTLRegionMake2D(static_cast<NSUInteger>(std::max(0, x)),
                                      static_cast<NSUInteger>(std::max(0, y)),
                                      static_cast<NSUInteger>(w),
                                      static_cast<NSUInteger>(h));
        NSUInteger bpr = static_cast<NSUInteger>(stride_bytes > 0 ? stride_bytes : w * 4);
        [it->second.tex replaceRegion:r mipmapLevel:0 withBytes:rgba8 bytesPerRow:bpr];
        return true;
    }
}

void MetalBackend::destroy_texture(TextureHandle& tex) {
    mtl_->textures.erase(tex.id);
    tex = {};
}

} // namespace pui

#endif // __APPLE__
