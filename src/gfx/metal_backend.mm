#if defined(__APPLE__)

#include "metal_backend.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace prismaui {

namespace {

static NSString* const kMetalShaders = @R"MSL(
#include <metal_stdlib>
using namespace metal;

struct Uniforms {
    float4 viewport;         // w, h, 0, 0
    float4 clip_rect;        // x, y, w, h
    float4 clip_radii;       // tr, br, tl, bl
    float4 outer_clip_rect;  // x, y, w, h
    float4 outer_clip_radii; // tr, br, tl, bl
    float4 line_seg;         // x0, y0, x1, y1
    float4 line_color;       // r, g, b, a
    float4 line_params;      // thickness, 0, 0, 0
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
    return (fract(magic.z * fract(dot(floor(pixelPos), magic.xy))) - 0.5) / 255.0;
}

inline float singleClipAlpha(float2 screenPx, float4 clipRect, float4 clipRadii) {
    float maxR = max(max(clipRadii.x, clipRadii.y), max(clipRadii.z, clipRadii.w));
    if (maxR <= 0.25) return 1.0;
    float2 hs = clipRect.zw * 0.5;
    float d = sdRoundedBox4(screenPx - (clipRect.xy + hs), hs, clipRadii);
    return clamp(0.5 - d / 0.75, 0.0, 1.0);
}

inline float dualRoundedClipAlpha(float2 screenPx, constant Uniforms& u) {
    return singleClipAlpha(screenPx, u.clip_rect, u.clip_radii) *
           singleClipAlpha(screenPx, u.outer_clip_rect, u.outer_clip_radii);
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
    float clipA = dualRoundedClipAlpha(i.screen_px, u);
    if (clipA <= 0.001) discard_fragment();

    if (i.params.z > 1.5) {
        float2 ohs = i.rect.zw * 0.5;
        float dOuter = sdRoundedBox4(i.screen_px - (i.rect.xy + ohs), ohs, i.radii);
        float outerMask = clamp(0.5 - dOuter / 0.75, 0.0, 1.0);
        if (outerMask <= 0.001) discard_fragment();
        float t = 1.0;
        if (i.inner_rect.z > 0.0 && i.inner_rect.w > 0.0) {
            float2 chs = i.inner_rect.zw * 0.5;
            float4 cRad = max(i.radii - float4(i.params.x), float4(0.0));
            float dCav = sdRoundedBox4(i.screen_px - (i.inner_rect.xy + chs), chs, cRad);
            float sigma = max(0.5, i.params.y * 0.5);
            t = clamp(0.5 + 0.5 * tanh(dCav / (sigma * 1.15)), 0.0, 1.0);
        }
        float alpha = i.bg_start.a * t * outerMask * clipA;
        if (alpha <= 0.001) discard_fragment();
        return float4(i.bg_start.rgb * alpha, alpha);
    }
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
    if (i.params.w > 2.5) {
        float cellPx = max(1.0, i.params.y);
        float2 cell = floor(((i.screen_px - i.rect.xy) + i.inner_rect.xy) / cellPx);
        float s = cell.x + cell.y;
        float parity = s - 2.0 * floor(s * 0.5);
        fill = (parity < 0.5) ? i.bg_start : i.bg_end;
    } else if (i.params.w > 0.5) {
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
    float clipA = dualRoundedClipAlpha(i.screen_px, u);
    if (clipA <= 0.001) discard_fragment();
    float4 texel = tex.sample(samp, i.uv);
    if (i.params.w > 2.5) {
        float a = texel.r * i.tint.a * clipA;
        if (a <= 0.001) discard_fragment();
        return float4(i.tint.rgb * a, a);
    }
    if (i.params.w > 1.5) {
        float scale = i.tint.a * clipA;
        float4 outC = float4(texel.rgb * i.tint.rgb * scale, texel.a * scale);
        if (outC.a <= 0.001 && dot(outC.rgb, outC.rgb) <= 0.00001) discard_fragment();
        return outC;
    }
    float4 t = texel * i.tint;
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
    float clipA = dualRoundedClipAlpha(i.screen_px, u);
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

struct LineOut {
    float4 clip_pos [[position]];
    float2 screen_px;
};

vertex LineOut line_vs(const device float2* verts [[buffer(0)]],
                       constant Uniforms& u [[buffer(1)]],
                       uint vid [[vertex_id]]) {
    float2 p = verts[vid];
    LineOut o;
    float2 ndc = float2((p.x / u.viewport.x) * 2.0 - 1.0,
                        1.0 - (p.y / u.viewport.y) * 2.0);
    o.clip_pos = float4(ndc, 0.0, 1.0);
    o.screen_px = p;
    return o;
}

fragment float4 line_fs(LineOut i [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float clipA = dualRoundedClipAlpha(i.screen_px, u);
    if (clipA <= 0.001) discard_fragment();
    float2 a = u.line_seg.xy, b = u.line_seg.zw;
    float2 ab = b - a;
    float t = clamp(dot(i.screen_px - a, ab) / max(dot(ab, ab), 1e-5), 0.0, 1.0);
    float dist = length(i.screen_px - (a + ab * t));
    float cov = clamp(max(0.5, u.line_params.x * 0.5) + 0.5 - dist, 0.0, 1.0) * u.line_color.a * clipA;
    if (cov <= 0.001) discard_fragment();
    return float4(u.line_color.rgb * cov, cov);
}

struct MeshIn {
    float2 pos;
    float4 color;
};
struct MeshOut {
    float4 pos [[position]];
    float2 screen_px;
    float4 color;
};
vertex MeshOut mesh_vs(const device MeshIn* verts [[buffer(0)]],
                       constant Uniforms& u [[buffer(1)]],
                       uint vid [[vertex_id]]) {
    MeshIn v = verts[vid];
    MeshOut o;
    o.pos = px_to_ndc(v.pos, u.viewport.xy);
    o.screen_px = v.pos;
    o.color = v.color;
    return o;
}
fragment float4 mesh_fs(MeshOut i [[stage_in]], constant Uniforms& u [[buffer(1)]]) {
    float clipA = eval_dual_clip(i.screen_px, u.clip_rect, u.clip_radii, u.outer_clip_rect, u.outer_clip_radii);
    float a = i.color.a * clipA;
    if (a <= 0.001) discard_fragment();
    return float4(i.color.rgb * a, a);
}
)MSL";

struct MtlUniforms {
    float viewport[4];
    float clip_rect[4];
    float clip_radii[4];
    float outer_clip_rect[4];
    float outer_clip_radii[4];
    float line_seg[4];
    float line_color[4];
    float line_params[4];
};

struct MtlClipState {
    Rect scissor{};
    Rect r0_rect{};
    Corners r0_radii{};
    Rect r1_rect{};
    Corners r1_radii{};
};

inline bool rect_eq(Rect a, Rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

inline bool corners_eq(Corners a, Corners b) {
    return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
}

inline bool clip_eq(const MtlClipState& a, const MtlClipState& b) {
    return rect_eq(a.scissor, b.scissor) &&
           rect_eq(a.r0_rect, b.r0_rect) && corners_eq(a.r0_radii, b.r0_radii) &&
           rect_eq(a.r1_rect, b.r1_rect) && corners_eq(a.r1_radii, b.r1_radii);
}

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

struct MtlMeshVertex {
    float pos[2];
    float color[4];
};

} // namespace

struct MetalBackend::MetalState {
    CAMetalLayer* layer = nil;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLRenderPipelineState> quad_pso = nil;
    id<MTLRenderPipelineState> tex_pso = nil;
    id<MTLRenderPipelineState> msdf_pso = nil;
    id<MTLRenderPipelineState> line_pso = nil;
    id<MTLRenderPipelineState> mesh_pso = nil;
    id<MTLSamplerState> linear_samp = nil;
    id<MTLSamplerState> nearest_samp = nil;
    id<CAMetalDrawable> pending_drawable = nil;
    id<MTLCommandBuffer> pending_cmd = nil;
    id<MTLRenderCommandEncoder> active_enc = nil;
    dispatch_semaphore_t frame_semaphore = nil;

    struct TexEntry {
        id<MTLTexture> tex = nil;
        int width = 0;
        int height = 0;
        TextureFormat format = TextureFormat::Rgba8Unorm;
    };
    std::unordered_map<uint64_t, TexEntry> textures;
    std::vector<id<MTLTexture>> layer_pool;
    int layer_pool_w = 0;
    int layer_pool_h = 0;

    std::vector<MtlQuadVertex> qverts;
    std::vector<MtlTexVertex> tverts;
    std::vector<MtlMeshVertex> mverts;
    std::vector<MtlClipState> scaled_clips;
    std::vector<uint32_t> cmd_order;
    SceneCoalesceScratch coalesce_scratch;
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

void* MetalBackend::active_render_encoder() const {
    return mtl_->active_enc ? (__bridge void*)mtl_->active_enc : nullptr;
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
        mtl_->line_pso = make_pso(@"line_vs", @"line_fs");
        mtl_->mesh_pso = make_pso(@"mesh_vs", @"mesh_fs");
        if (!mtl_->quad_pso || !mtl_->tex_pso || !mtl_->msdf_pso || !mtl_->line_pso || !mtl_->mesh_pso) return false;
        mtl_->frame_semaphore = dispatch_semaphore_create(3);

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
        // Release any unpresented drawable/cmd from a back-to-back render() before requesting a new one.
        mtl_->pending_drawable = nil;
        mtl_->pending_cmd = nil;

        if (mtl_->frame_semaphore) {
            dispatch_semaphore_wait(mtl_->frame_semaphore, DISPATCH_TIME_FOREVER);
        }
        id<CAMetalDrawable> drawable = [mtl_->layer nextDrawable];
        if (!drawable || !drawable.texture) {
            if (mtl_->frame_semaphore) dispatch_semaphore_signal(mtl_->frame_semaphore);
            return;
        }
        const int rt_w = static_cast<int>(drawable.texture.width);
        const int rt_h = static_cast<int>(drawable.texture.height);
        if (rt_w <= 0 || rt_h <= 0) {
            if (mtl_->frame_semaphore) dispatch_semaphore_signal(mtl_->frame_semaphore);
            return;
        }

        id<MTLCommandBuffer> cmd = [mtl_->queue commandBuffer];
        if (!cmd) {
            if (mtl_->frame_semaphore) dispatch_semaphore_signal(mtl_->frame_semaphore);
            return;
        }
        if (mtl_->frame_semaphore) {
            dispatch_semaphore_t sem = mtl_->frame_semaphore;
            [cmd addCompletedHandler:^(id<MTLCommandBuffer>) {
                dispatch_semaphore_signal(sem);
            }];
        }

        // Execute pre-pass GPU callbacks before opening the swapchain render encoder.
        for (const auto& pre_cb : scene.pre_pass_callbacks()) {
            if (pre_cb) pre_cb(*this);
        }

        auto ensure_layer_tex = [&](size_t idx) -> id<MTLTexture> {
            if (mtl_->layer_pool_w != rt_w || mtl_->layer_pool_h != rt_h) {
                mtl_->layer_pool.clear();
                mtl_->layer_pool_w = rt_w;
                mtl_->layer_pool_h = rt_h;
            }
            while (mtl_->layer_pool.size() <= idx) mtl_->layer_pool.push_back(nil);
            if (!mtl_->layer_pool[idx]) {
                MTLTextureDescriptor* td = [MTLTextureDescriptor
                    texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                 width:static_cast<NSUInteger>(rt_w)
                                                height:static_cast<NSUInteger>(rt_h)
                                             mipmapped:NO];
                td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                td.storageMode = MTLStorageModePrivate;
                mtl_->layer_pool[idx] = [mtl_->device newTextureWithDescriptor:td];
            }
            return mtl_->layer_pool[idx];
        };

        auto open_encoder = [&](id<MTLTexture> target_tex, bool clear, Color c) -> id<MTLRenderCommandEncoder> {
            MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
            rpd.colorAttachments[0].texture = target_tex;
            rpd.colorAttachments[0].loadAction = clear ? MTLLoadActionClear : MTLLoadActionLoad;
            rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
            if (clear) {
                float ca = c.a;
                rpd.colorAttachments[0].clearColor = MTLClearColorMake(c.r * ca, c.g * ca, c.b * ca, ca);
            }
            id<MTLRenderCommandEncoder> e = [cmd renderCommandEncoderWithDescriptor:rpd];
            if (e) {
                MTLViewport vp{0.0, 0.0, static_cast<double>(rt_w), static_cast<double>(rt_h), 0.0, 1.0};
                [e setViewport:vp];
            }
            return e;
        };

        float root_ca = clear_color.a > 0.0f ? clear_color.a : 1.0f;
        id<MTLRenderCommandEncoder> enc = open_encoder(drawable.texture, true,
                                                       {clear_color.r, clear_color.g, clear_color.b, root_ca});
        if (!enc) {
            [cmd commit];
            return;
        }
        mtl_->active_enc = enc;
        MTLViewport vp{0.0, 0.0, static_cast<double>(rt_w), static_cast<double>(rt_h), 0.0, 1.0};

        auto& qverts = mtl_->qverts;
        auto& tverts = mtl_->tverts;
        auto& mverts = mtl_->mverts;
        qverts.clear();
        tverts.clear();
        mverts.clear();
        MtlClipState q_cs{};
        MtlClipState t_cs{};
        MtlClipState m_cs{};
        id<MTLTexture> t_tex = nil;
        bool t_near = false, t_msdf = false;

        struct ActiveLayer {
            id<MTLTexture> tex = nil;
            float opacity = 1.0f;
            MtlClipState parent_clip{};
            bool valid = true;
        };
        std::vector<ActiveLayer> active_layers;

        auto clamp_floor_m = [](float v, int max_v) noexcept -> int {
            if (!std::isfinite(v)) return 0;
            const double d = std::floor(static_cast<double>(v));
            if (d <= 0.0) return 0;
            if (d >= static_cast<double>(max_v)) return max_v;
            return static_cast<int>(d);
        };
        auto clamp_ceil_m = [](float v, int max_v) noexcept -> int {
            if (!std::isfinite(v)) return 0;
            const double d = std::ceil(static_cast<double>(v));
            if (d <= 0.0) return 0;
            if (d >= static_cast<double>(max_v)) return max_v;
            return static_cast<int>(d);
        };

        auto set_scissor_and_uniforms = [&](const MtlClipState& cs, MtlUniforms& u) -> bool {
            int sx = clamp_floor_m(cs.scissor.x, rt_w);
            int sy = clamp_floor_m(cs.scissor.y, rt_h);
            int sx2 = clamp_ceil_m(cs.scissor.right(), rt_w);
            int sy2 = clamp_ceil_m(cs.scissor.bottom(), rt_h);
            if (sx2 <= sx || sy2 <= sy) return false;
            MTLScissorRect sc{static_cast<NSUInteger>(sx), static_cast<NSUInteger>(sy),
                              static_cast<NSUInteger>(sx2 - sx), static_cast<NSUInteger>(sy2 - sy)};
            [enc setScissorRect:sc];
            u.viewport[0] = static_cast<float>(rt_w); u.viewport[1] = static_cast<float>(rt_h);
            u.clip_rect[0] = cs.r0_rect.x; u.clip_rect[1] = cs.r0_rect.y;
            u.clip_rect[2] = cs.r0_rect.w; u.clip_rect[3] = cs.r0_rect.h;
            u.clip_radii[0] = cs.r0_radii.tr; u.clip_radii[1] = cs.r0_radii.br;
            u.clip_radii[2] = cs.r0_radii.tl; u.clip_radii[3] = cs.r0_radii.bl;
            u.outer_clip_rect[0] = cs.r1_rect.x; u.outer_clip_rect[1] = cs.r1_rect.y;
            u.outer_clip_rect[2] = cs.r1_rect.w; u.outer_clip_rect[3] = cs.r1_rect.h;
            u.outer_clip_radii[0] = cs.r1_radii.tr; u.outer_clip_radii[1] = cs.r1_radii.br;
            u.outer_clip_radii[2] = cs.r1_radii.tl; u.outer_clip_radii[3] = cs.r1_radii.bl;
            [enc setVertexBytes:&u length:sizeof(u) atIndex:1];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:1];
            return true;
        };

        auto flush_quads = [&]() {
            if (qverts.empty()) return;
            MtlUniforms u{};
            if (set_scissor_and_uniforms(q_cs, u)) {
                id<MTLBuffer> vb = [mtl_->device newBufferWithBytes:qverts.data()
                                                             length:qverts.size() * sizeof(MtlQuadVertex)
                                                            options:MTLResourceStorageModeShared];
                if (vb) {
                    [enc setRenderPipelineState:mtl_->quad_pso];
                    [enc setVertexBuffer:vb offset:0 atIndex:0];
                    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:qverts.size()];
                }
            }
            qverts.clear();
        };

        auto flush_tex = [&]() {
            if (tverts.empty() || !t_tex) { tverts.clear(); return; }
            MtlUniforms u{};
            if (set_scissor_and_uniforms(t_cs, u)) {
                id<MTLBuffer> vb = [mtl_->device newBufferWithBytes:tverts.data()
                                                             length:tverts.size() * sizeof(MtlTexVertex)
                                                            options:MTLResourceStorageModeShared];
                if (vb) {
                    [enc setRenderPipelineState:(t_msdf ? mtl_->msdf_pso : mtl_->tex_pso)];
                    [enc setVertexBuffer:vb offset:0 atIndex:0];
                    [enc setFragmentTexture:t_tex atIndex:0];
                    [enc setFragmentSamplerState:(t_near ? mtl_->nearest_samp : mtl_->linear_samp) atIndex:0];
                    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:tverts.size()];
                }
            }
            tverts.clear();
        };

        auto flush_mesh = [&]() {
            if (mverts.empty()) return;
            MtlUniforms u{};
            if (set_scissor_and_uniforms(m_cs, u)) {
                id<MTLBuffer> vb = [mtl_->device newBufferWithBytes:mverts.data()
                                                             length:mverts.size() * sizeof(MtlMeshVertex)
                                                            options:MTLResourceStorageModeShared];
                if (vb) {
                    [enc setRenderPipelineState:mtl_->mesh_pso];
                    [enc setVertexBuffer:vb offset:0 atIndex:0];
                    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:mverts.size()];
                }
            }
            mverts.clear();
        };

        auto flush_all = [&]() {
            flush_quads();
            flush_tex();
            flush_mesh();
        };

        const auto& scene_clips = scene.clips();
        mtl_->scaled_clips.resize(scene_clips.size());
        for (size_t i = 0; i < scene_clips.size(); ++i) {
            const SceneClip& sc = scene_clips[i];
            MtlClipState& cs = mtl_->scaled_clips[i];
            cs.scissor = {sc.scissor.x * dpi_scale, sc.scissor.y * dpi_scale,
                          sc.scissor.w * dpi_scale, sc.scissor.h * dpi_scale};
            cs.r0_rect = {sc.clip_rect.x * dpi_scale, sc.clip_rect.y * dpi_scale,
                          sc.clip_rect.w * dpi_scale, sc.clip_rect.h * dpi_scale};
            cs.r0_radii = {sc.clip_radii.tl * dpi_scale, sc.clip_radii.tr * dpi_scale,
                           sc.clip_radii.br * dpi_scale, sc.clip_radii.bl * dpi_scale};
            cs.r1_rect = {sc.outer_clip_rect.x * dpi_scale, sc.outer_clip_rect.y * dpi_scale,
                          sc.outer_clip_rect.w * dpi_scale, sc.outer_clip_rect.h * dpi_scale};
            cs.r1_radii = {sc.outer_clip_radii.tl * dpi_scale, sc.outer_clip_radii.tr * dpi_scale,
                           sc.outer_clip_radii.br * dpi_scale, sc.outer_clip_radii.bl * dpi_scale};
        }

        uint64_t cached_tex_id = 0;
        const MetalState::TexEntry* cached_tex_entry = nullptr;
        auto lookup_tex = [&](uint64_t id) -> const MetalState::TexEntry* {
            if (id == cached_tex_id && cached_tex_entry) return cached_tex_entry;
            auto it = mtl_->textures.find(id);
            if (it == mtl_->textures.end()) return nullptr;
            cached_tex_id = id;
            cached_tex_entry = &it->second;
            return cached_tex_entry;
        };

        const auto& raw_cmds = scene.commands();
        const auto& scene_mesh = scene.mesh_vertices();
        scene.build_coalesced_indices(mtl_->cmd_order, mtl_->coalesce_scratch);

        for (uint32_t cmd_idx : mtl_->cmd_order) {
            const SceneCommand& c = raw_cmds[cmd_idx];
            const MtlClipState& cs = mtl_->scaled_clips[c.clip_id];

            if (c.kind == PrimitiveKind::PushLayer) {
                flush_all();
                id<MTLTexture> ltex = ensure_layer_tex(active_layers.size());
                if (ltex) {
                    [enc endEncoding];
                    enc = open_encoder(ltex, true, {0, 0, 0, 0});
                    mtl_->active_enc = enc;
                    active_layers.push_back({ltex, std::clamp(c.layer_opacity, 0.0f, 1.0f), cs, enc != nil});
                } else {
                    active_layers.push_back({nil, 0.0f, cs, false});
                }
                continue;
            }
            if (c.kind == PrimitiveKind::PopLayer) {
                flush_all();
                if (!active_layers.empty()) {
                    ActiveLayer popped = active_layers.back();
                    active_layers.pop_back();
                    if (!popped.valid) continue;
                    [enc endEncoding];
                    id<MTLTexture> parent_tex = drawable.texture;
                    for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
                        if (it->valid && it->tex) { parent_tex = it->tex; break; }
                    }
                    enc = open_encoder(parent_tex, false, {});
                    mtl_->active_enc = enc;
                    if (enc && popped.opacity > 0.0f && !popped.parent_clip.scissor.empty()) {
                        t_cs = popped.parent_clip; t_tex = popped.tex; t_near = true; t_msdf = false;
                        float tint[4] = {1, 1, 1, popped.opacity};
                        float prm[4] = {0, 0, 0, 2.0f};
                        const float rw_f = static_cast<float>(rt_w), rh_f = static_cast<float>(rt_h);
                        const float xy[6][2] = {{0, 0}, {rw_f, 0}, {0, rh_f}, {rw_f, 0}, {rw_f, rh_f}, {0, rh_f}};
                        const float uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
                        for (int i = 0; i < 6; ++i) {
                            MtlTexVertex tv{};
                            tv.pos[0] = xy[i][0]; tv.pos[1] = xy[i][1];
                            tv.uv[0] = uv[i][0]; tv.uv[1] = uv[i][1];
                            std::memcpy(tv.tint, tint, sizeof(tint));
                            std::memcpy(tv.params, prm, sizeof(prm));
                            tverts.push_back(tv);
                        }
                        flush_tex();
                    }
                }
                continue;
            }

            if (!enc || cs.scissor.empty()) continue;

            if (c.kind == PrimitiveKind::Quad || c.kind == PrimitiveKind::Shadow) {
                flush_tex();
                flush_mesh();
                if (!qverts.empty() && !clip_eq(q_cs, cs)) {
                    flush_quads();
                }
                q_cs = cs;

                float rect[4]{}, inner[4]{}, bg0[4]{}, bg1[4]{}, border[4]{}, rad[4]{}, prm[4]{};
                if (c.kind == PrimitiveKind::Quad) {
                    const auto& q = scene.quad(c);
                    float x = q.bounds.x * dpi_scale, y = q.bounds.y * dpi_scale;
                    float w = q.bounds.w * dpi_scale, h = q.bounds.h * dpi_scale;
                    if (q.snap_to_pixel) {
                        float rx = std::round(x), ry = std::round(y);
                        w = std::max(0.0f, std::round(x + w) - rx);
                        h = std::max(0.0f, std::round(y + h) - ry);
                        x = rx; y = ry;
                    }
                    if (w <= 0.0f || h <= 0.0f) continue;
                    rect[0] = x; rect[1] = y; rect[2] = w; rect[3] = h;
                    bg0[0] = q.background.r; bg0[1] = q.background.g; bg0[2] = q.background.b; bg0[3] = q.background.a;
                    bg1[0] = q.background_end.r; bg1[1] = q.background_end.g; bg1[2] = q.background_end.b; bg1[3] = q.background_end.a;
                    border[0] = q.border_color.r; border[1] = q.border_color.g; border[2] = q.border_color.b; border[3] = q.border_color.a;
                    rad[0] = q.corner_radii.tr * dpi_scale; rad[1] = q.corner_radii.br * dpi_scale;
                    rad[2] = q.corner_radii.tl * dpi_scale; rad[3] = q.corner_radii.bl * dpi_scale;
                    prm[0] = q.border_width > 0.0f
                                 ? (q.snap_to_pixel ? std::max(1.0f, std::round(q.border_width * dpi_scale))
                                                    : q.border_width * dpi_scale)
                                 : 0.0f;
                    if (q.gradient == GradientDirection::Checkerboard) {
                        inner[0] = q.pattern_offset.x * dpi_scale;
                        inner[1] = q.pattern_offset.y * dpi_scale;
                        prm[1] = std::max(1.0f, q.pattern_size * dpi_scale);
                    }
                    prm[3] = static_cast<float>(q.gradient);
                } else {
                    const auto& s = scene.shadow(c);
                    float blur = std::max(0.0f, s.shadow.blur * dpi_scale);
                    float spread = s.shadow.spread * dpi_scale;
                    bg0[0] = s.shadow.color.r; bg0[1] = s.shadow.color.g; bg0[2] = s.shadow.color.b; bg0[3] = s.shadow.color.a;
                    if (s.shadow.inset) {
                        rect[0] = s.bounds.x * dpi_scale;
                        rect[1] = s.bounds.y * dpi_scale;
                        rect[2] = std::max(1.0f, s.bounds.w * dpi_scale);
                        rect[3] = std::max(1.0f, s.bounds.h * dpi_scale);
                        inner[0] = (s.bounds.x + s.shadow.offset.x) * dpi_scale + spread;
                        inner[1] = (s.bounds.y + s.shadow.offset.y) * dpi_scale + spread;
                        inner[2] = std::max(0.0f, s.bounds.w * dpi_scale - spread * 2.0f);
                        inner[3] = std::max(0.0f, s.bounds.h * dpi_scale - spread * 2.0f);
                        rad[0] = std::max(0.0f, s.corner_radii.tr * dpi_scale);
                        rad[1] = std::max(0.0f, s.corner_radii.br * dpi_scale);
                        rad[2] = std::max(0.0f, s.corner_radii.tl * dpi_scale);
                        rad[3] = std::max(0.0f, s.corner_radii.bl * dpi_scale);
                        prm[0] = spread; prm[1] = blur; prm[2] = 2.0f;
                    } else {
                        float pad = blur * 2.0f + 2.0f;
                        inner[0] = (s.bounds.x + s.shadow.offset.x) * dpi_scale - spread;
                        inner[1] = (s.bounds.y + s.shadow.offset.y) * dpi_scale - spread;
                        inner[2] = std::max(1.0f, s.bounds.w * dpi_scale + spread * 2.0f);
                        inner[3] = std::max(1.0f, s.bounds.h * dpi_scale + spread * 2.0f);
                        rect[0] = inner[0] - pad; rect[1] = inner[1] - pad;
                        rect[2] = inner[2] + pad * 2.0f; rect[3] = inner[3] + pad * 2.0f;
                        rad[0] = std::max(0.0f, s.corner_radii.tr * dpi_scale + spread);
                        rad[1] = std::max(0.0f, s.corner_radii.br * dpi_scale + spread);
                        rad[2] = std::max(0.0f, s.corner_radii.tl * dpi_scale + spread);
                        rad[3] = std::max(0.0f, s.corner_radii.bl * dpi_scale + spread);
                        prm[1] = blur; prm[2] = 1.0f;
                    }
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
                flush_mesh();
                const bool is_msdf = (c.kind == PrimitiveKind::MsdfIcon);
                const TextureHandle& th = is_msdf ? scene.msdf_icon(c).texture : scene.tex_quad(c).texture;
                if (!owns_texture(th)) continue;
                const MetalState::TexEntry* te = lookup_tex(th.id);
                if (!te || !te->tex) continue;
                const bool near = is_msdf ? false : scene.tex_quad(c).nearest_filter;
                if (!tverts.empty() && (te->tex != t_tex || near != t_near || is_msdf != t_msdf || !clip_eq(t_cs, cs))) {
                    flush_tex();
                }
                t_cs = cs; t_tex = te->tex; t_near = near; t_msdf = is_msdf;

                Rect b_dip = is_msdf ? scene.msdf_icon(c).bounds : scene.tex_quad(c).bounds;
                float x = b_dip.x * dpi_scale;
                float y = b_dip.y * dpi_scale;
                float w = b_dip.w * dpi_scale;
                float h = b_dip.h * dpi_scale;
                Rect uvr = is_msdf ? scene.msdf_icon(c).uv_rect : scene.tex_quad(c).uv_rect;
                Color tc = is_msdf ? scene.msdf_icon(c).tint : scene.tex_quad(c).tint;
                float tint[4] = {tc.r, tc.g, tc.b, tc.a};
                float mode = is_msdf ? 1.0f : (te->format == TextureFormat::R8Unorm ? 3.0f : (scene.tex_quad(c).alpha_mode == AlphaMode::Premultiplied ? 2.0f : 0.0f));
                float prm[4] = {is_msdf ? scene.msdf_icon(c).px_range : 0.0f,
                                static_cast<float>(te->width), static_cast<float>(te->height),
                                mode};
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
            } else if (c.kind == PrimitiveKind::CpuFramebuffer) {
                flush_all();
                const auto& fb = scene.cpu_fb(c);
                const auto& v = fb.view;
                if (!v.valid() || v.width > 16384 || v.height > 16384) continue;
                // Allocate a transient immutable texture per draw so multiple CpuFramebuffers in one frame
                // or in-flight GPU reads from frame N-1 are never overwritten by CPU `replaceRegion:`.
                MTLTextureDescriptor* td = [MTLTextureDescriptor
                    texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                 width:static_cast<NSUInteger>(v.width)
                                                height:static_cast<NSUInteger>(v.height)
                                             mipmapped:NO];
                td.usage = MTLTextureUsageShaderRead;
                id<MTLTexture> frame_tex = [mtl_->device newTextureWithDescriptor:td];
                if (!frame_tex) continue;
                MTLRegion r = MTLRegionMake2D(0, 0, static_cast<NSUInteger>(v.width), static_cast<NSUInteger>(v.height));
                [frame_tex replaceRegion:r mipmapLevel:0 withBytes:v.rgba8_pixels
                             bytesPerRow:static_cast<NSUInteger>(v.stride_bytes)];
                t_cs = cs; t_tex = frame_tex; t_near = false; t_msdf = false;
                float x = fb.bounds.x * dpi_scale, y = fb.bounds.y * dpi_scale;
                float w = fb.bounds.w * dpi_scale, h = fb.bounds.h * dpi_scale;
                float tint[4] = {1, 1, 1, 1};
                float mode = (v.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f;
                float prm[4] = {0, 0, 0, mode};
                const float xy[6][2] = {{x, y}, {x + w, y}, {x, y + h}, {x + w, y}, {x + w, y + h}, {x, y + h}};
                const float uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
                for (int i = 0; i < 6; ++i) {
                    MtlTexVertex tv{};
                    tv.pos[0] = xy[i][0]; tv.pos[1] = xy[i][1];
                    tv.uv[0] = uv[i][0]; tv.uv[1] = uv[i][1];
                    std::memcpy(tv.tint, tint, sizeof(tint));
                    std::memcpy(tv.params, prm, sizeof(prm));
                    tverts.push_back(tv);
                }
                flush_tex();
            } else if (c.kind == PrimitiveKind::TriangleMesh) {
                flush_quads();
                flush_tex();
                const size_t fv = static_cast<size_t>(c.payload_index);
                const size_t cv = static_cast<size_t>(c.vertex_count);
                if (cv < 3 || fv > scene_mesh.size() || cv > scene_mesh.size() - fv) continue;
                if (!mverts.empty() && !clip_eq(m_cs, cs)) {
                    flush_mesh();
                }
                m_cs = cs;
                mverts.reserve(mverts.size() + cv);
                for (size_t i = 0; i < cv; ++i) {
                    const PathVertex& pv = scene_mesh[fv + i];
                    MtlMeshVertex mv{};
                    mv.pos[0] = pv.pos.x * dpi_scale;
                    mv.pos[1] = pv.pos.y * dpi_scale;
                    mv.color[0] = pv.color.r; mv.color[1] = pv.color.g;
                    mv.color[2] = pv.color.b; mv.color[3] = pv.color.a;
                    mverts.push_back(mv);
                }
            } else if (c.kind == PrimitiveKind::Line) {
                flush_all();
                const auto& ln = scene.line(c);
                float ax = ln.p0.x * dpi_scale, ay = ln.p0.y * dpi_scale;
                float bx = ln.p1.x * dpi_scale, by = ln.p1.y * dpi_scale;
                float thick = std::max(1.0f, ln.thickness * dpi_scale);
                float pad = thick + 2.0f;
                float x0 = std::min(ax, bx) - pad, y0 = std::min(ay, by) - pad;
                float x1 = std::max(ax, bx) + pad, y1 = std::max(ay, by) + pad;
                MtlUniforms u{};
                u.line_seg[0] = ax; u.line_seg[1] = ay; u.line_seg[2] = bx; u.line_seg[3] = by;
                u.line_color[0] = ln.color.r; u.line_color[1] = ln.color.g;
                u.line_color[2] = ln.color.b; u.line_color[3] = ln.color.a;
                u.line_params[0] = thick;
                if (set_scissor_and_uniforms(cs, u)) {
                    const float verts[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
                    [enc setRenderPipelineState:mtl_->line_pso];
                    [enc setVertexBytes:verts length:sizeof(verts) atIndex:0];
                    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
                }
            } else if (c.kind == PrimitiveKind::CustomGpuDraw) {
                flush_all();
                const auto& cd = scene.custom_draw(c);
                if (cd.callback) {
                    MtlUniforms dummy{};
                    if (set_scissor_and_uniforms(cs, dummy)) {
                        Rect b_px{cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                                  cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale};
                        cd.callback(*this, b_px, cs.scissor);
                        [enc setViewport:vp];
                    }
                }
            }
        }

        flush_all();
        while (!active_layers.empty()) {
            ActiveLayer popped = active_layers.back();
            active_layers.pop_back();
            if (!popped.valid) continue;
            [enc endEncoding];
            id<MTLTexture> parent_tex = drawable.texture;
            for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
                if (it->valid && it->tex) { parent_tex = it->tex; break; }
            }
            enc = open_encoder(parent_tex, false, {});
            mtl_->active_enc = enc;
            if (enc && popped.opacity > 0.0f && !popped.parent_clip.scissor.empty()) {
                t_cs = popped.parent_clip; t_tex = popped.tex; t_near = true; t_msdf = false;
                float tint[4] = {1, 1, 1, popped.opacity};
                float prm[4] = {0, 0, 0, 2.0f};
                const float rw_f = static_cast<float>(rt_w), rh_f = static_cast<float>(rt_h);
                const float xy[6][2] = {{0, 0}, {rw_f, 0}, {0, rh_f}, {rw_f, 0}, {rw_f, rh_f}, {0, rh_f}};
                const float uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
                for (int i = 0; i < 6; ++i) {
                    MtlTexVertex tv{};
                    tv.pos[0] = xy[i][0]; tv.pos[1] = xy[i][1];
                    tv.uv[0] = uv[i][0]; tv.uv[1] = uv[i][1];
                    std::memcpy(tv.tint, tint, sizeof(tint));
                    std::memcpy(tv.params, prm, sizeof(prm));
                    tverts.push_back(tv);
                }
                flush_tex();
            }
        }
        mtl_->active_enc = nil;
        if (enc) [enc endEncoding];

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
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.usage = static_cast<uint8_t>(TextureUsage::Sampled);
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool MetalBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                        const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle MetalBackend::create_texture(const TextureDesc& desc) {
    if (!mtl_->device || desc.width <= 0 || desc.height <= 0 || desc.width > 16384 || desc.height > 16384) return {};
    @autoreleasepool {
        MTLPixelFormat mtl_fmt = MTLPixelFormatRGBA8Unorm;
        switch (desc.format) {
            case TextureFormat::R8Unorm:     mtl_fmt = MTLPixelFormatR8Unorm; break;
            case TextureFormat::Bgra8Unorm:  mtl_fmt = MTLPixelFormatBGRA8Unorm; break;
            case TextureFormat::Rgba16Float: mtl_fmt = MTLPixelFormatRGBA16Float; break;
            case TextureFormat::Rgba8Unorm:
            default:                         mtl_fmt = MTLPixelFormatRGBA8Unorm; break;
        }
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:mtl_fmt
                                         width:static_cast<NSUInteger>(desc.width)
                                        height:static_cast<NSUInteger>(desc.height)
                                     mipmapped:NO];
        MTLTextureUsage usage = MTLTextureUsageShaderRead;
        if ((desc.usage & static_cast<uint8_t>(TextureUsage::RenderTarget)) != 0) {
            usage |= MTLTextureUsageRenderTarget;
        }
        if ((desc.usage & static_cast<uint8_t>(TextureUsage::Storage)) != 0) {
            usage |= MTLTextureUsageShaderWrite;
        }
        td.usage = usage;
        id<MTLTexture> tex = [mtl_->device newTextureWithDescriptor:td];
        if (!tex) return {};

        const uint64_t id = next_tex_id_++;
        mtl_->textures[id] = MetalState::TexEntry{tex, desc.width, desc.height, desc.format};
        TextureHandle th{id, (__bridge void*)tex, desc.width, desc.height, device_epoch(), desc.format, false};
        if (desc.initial_data) {
            const int bpp = bytes_per_pixel(desc.format);
            update_texture(th, 0, 0, desc.width, desc.height, desc.initial_data,
                           desc.initial_stride_bytes > 0 ? desc.initial_stride_bytes : (desc.width * bpp));
        }
        return th;
    }
}

bool MetalBackend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                  const void* data, int stride_bytes) {
    if (!owns_texture(tex) || !data || w <= 0 || h <= 0) return false;
    auto it = mtl_->textures.find(tex.id);
    if (it == mtl_->textures.end() || !it->second.tex) return false;

    const int bpp = bytes_per_pixel(it->second.format);
    const int64_t x0_64 = std::max<int64_t>(0, x);
    const int64_t y0_64 = std::max<int64_t>(0, y);
    const int64_t x1_64 = std::min<int64_t>(it->second.width, static_cast<int64_t>(x) + static_cast<int64_t>(w));
    const int64_t y1_64 = std::min<int64_t>(it->second.height, static_cast<int64_t>(y) + static_cast<int64_t>(h));
    if (x1_64 <= x0_64 || y1_64 <= y0_64) return false;
    const int x0 = static_cast<int>(x0_64);
    const int y0 = static_cast<int>(y0_64);
    const int rw = static_cast<int>(x1_64 - x0_64);
    const int rh = static_cast<int>(y1_64 - y0_64);
    const int row_bytes = rw * bpp;
    const int eff_stride = stride_bytes > 0 ? stride_bytes : (w * bpp);
    if (eff_stride < row_bytes) return false;
    const auto* src_bytes = static_cast<const uint8_t*>(data);
    const uint8_t* src_base = src_bytes
                            + static_cast<size_t>(y0 - y) * static_cast<size_t>(eff_stride)
                            + static_cast<size_t>(x0 - x) * static_cast<size_t>(bpp);

    @autoreleasepool {
        MTLRegion r = MTLRegionMake2D(static_cast<NSUInteger>(x0),
                                      static_cast<NSUInteger>(y0),
                                      static_cast<NSUInteger>(rw),
                                      static_cast<NSUInteger>(rh));
        if (eff_stride == row_bytes) {
            [it->second.tex replaceRegion:r mipmapLevel:0 withBytes:src_base bytesPerRow:static_cast<NSUInteger>(row_bytes)];
        } else {
            std::vector<uint8_t> packed(static_cast<size_t>(row_bytes) * static_cast<size_t>(rh));
            for (int row = 0; row < rh; ++row) {
                std::memcpy(packed.data() + static_cast<size_t>(row) * static_cast<size_t>(row_bytes),
                            src_base + static_cast<size_t>(row) * static_cast<size_t>(eff_stride),
                            static_cast<size_t>(row_bytes));
            }
            [it->second.tex replaceRegion:r mipmapLevel:0 withBytes:packed.data() bytesPerRow:static_cast<NSUInteger>(row_bytes)];
        }
        return true;
    }
}

void MetalBackend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex)) {
        mtl_->textures.erase(tex.id);
    }
    tex = {};
}

} // namespace prismaui

#endif // __APPLE__
