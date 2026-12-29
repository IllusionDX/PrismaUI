#if defined(__EMSCRIPTEN__) && defined(PRISMAUI_HAS_WEBGPU)

#include "webgpu_backend.h"

#include <emscripten/html5_webgpu.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace prismaui {

namespace {

static const char* kWgslQuad = R"WGSL(
struct Uniforms {
    viewport: vec4<f32>,
    clip_rect: vec4<f32>,
    clip_radii: vec4<f32>,
    outer_clip_rect: vec4<f32>,
    outer_clip_radii: vec4<f32>,
    line_seg: vec4<f32>,
    line_color: vec4<f32>,
    line_params: vec4<f32>,
};
@group(0) @binding(0) var<uniform> u: Uniforms;

struct VSIn {
    @location(0) pos: vec2<f32>,
    @location(1) uv: vec2<f32>,
    @location(2) rect: vec4<f32>,
    @location(3) inner_rect: vec4<f32>,
    @location(4) bg_start: vec4<f32>,
    @location(5) bg_end: vec4<f32>,
    @location(6) border_color: vec4<f32>,
    @location(7) radii: vec4<f32>,
    @location(8) params: vec4<f32>,
};

struct VSOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) screen_px: vec2<f32>,
    @location(1) uv: vec2<f32>,
    @location(2) @interpolate(flat) rect: vec4<f32>,
    @location(3) @interpolate(flat) inner_rect: vec4<f32>,
    @location(4) @interpolate(flat) bg_start: vec4<f32>,
    @location(5) @interpolate(flat) bg_end: vec4<f32>,
    @location(6) @interpolate(flat) border_color: vec4<f32>,
    @location(7) @interpolate(flat) radii: vec4<f32>,
    @location(8) @interpolate(flat) params: vec4<f32>,
};

@vertex
fn vs_main(i: VSIn) -> VSOut {
    var o: VSOut;
    let ndc = vec2<f32>((i.pos.x / u.viewport.x) * 2.0 - 1.0, 1.0 - (i.pos.y / u.viewport.y) * 2.0);
    o.clip_pos = vec4<f32>(ndc, 0.0, 1.0);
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

fn sdRoundedBox4(p: vec2<f32>, b: vec2<f32>, r: vec4<f32>) -> f32 {
    let rr = select(r.zw, r.xy, p.x > 0.0);
    let rad = min(select(rr.x, rr.y, p.y > 0.0), min(b.x, b.y));
    let q = abs(p) - b + vec2<f32>(rad);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2<f32>(0.0))) - rad;
}

fn ignDither(pixel_pos: vec2<f32>) -> f32 {
    let magic = vec3<f32>(0.06711056, 0.00583715, 52.9829189);
    return (fract(magic.z * fract(dot(floor(pixel_pos), magic.xy))) - 0.5) / 255.0;
}

fn singleClipAlpha(screen_px: vec2<f32>, crect: vec4<f32>, cradii: vec4<f32>) -> f32 {
    let maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) { return 1.0; }
    let ch = crect.zw * 0.5;
    return clamp(0.5 - sdRoundedBox4(screen_px - (crect.xy + ch), ch, cradii) / 0.75, 0.0, 1.0);
}

@fragment
fn fs_main(i: VSOut) -> @location(0) vec4<f32> {
    let clipA = singleClipAlpha(i.screen_px, u.clip_rect, u.clip_radii) *
                singleClipAlpha(i.screen_px, u.outer_clip_rect, u.outer_clip_radii);
    if (clipA <= 0.001) { discard; }

    if (i.params.z > 1.5) {
        let ohs = i.rect.zw * 0.5;
        let dOuter = sdRoundedBox4(i.screen_px - (i.rect.xy + ohs), ohs, i.radii);
        let outerMask = clamp(0.5 - dOuter / 0.75, 0.0, 1.0);
        if (outerMask <= 0.001) { discard; }
        var t = 1.0;
        if (i.inner_rect.z > 0.0 && i.inner_rect.w > 0.0) {
            let chs = i.inner_rect.zw * 0.5;
            let cRad = max(i.radii - vec4<f32>(i.params.x), vec4<f32>(0.0));
            let dCav = sdRoundedBox4(i.screen_px - (i.inner_rect.xy + chs), chs, cRad);
            let sigma = max(0.5, i.params.y * 0.5);
            t = clamp(0.5 + 0.5 * tanh(dCav / (sigma * 1.15)), 0.0, 1.0);
        }
        let alpha = i.bg_start.a * t * outerMask * clipA;
        if (alpha <= 0.001) { discard; }
        return vec4<f32>(i.bg_start.rgb * alpha, alpha);
    }
    if (i.params.z > 0.5) {
        let hs = i.inner_rect.zw * 0.5;
        let d = sdRoundedBox4(i.screen_px - (i.inner_rect.xy + hs), hs, i.radii);
        let sigma = max(0.5, i.params.y * 0.5);
        let t = clamp(0.5 - 0.5 * tanh(d / (sigma * 1.15)), 0.0, 1.0);
        let alpha = i.bg_start.a * t * clipA;
        if (alpha <= 0.001) { discard; }
        return vec4<f32>(i.bg_start.rgb * alpha, alpha);
    }

    let hs = i.rect.zw * 0.5;
    let d = sdRoundedBox4(i.screen_px - (i.rect.xy + hs), hs, i.radii);
    let outerA = clamp(0.5 - d / 0.75, 0.0, 1.0) * clipA;
    if (outerA <= 0.001) { discard; }

    var fill = i.bg_start;
    if (i.params.w > 2.5) {
        let cellPx = max(1.0, i.params.y);
        let cell = floor(((i.screen_px - i.rect.xy) + i.inner_rect.xy) / cellPx);
        let s = cell.x + cell.y;
        let parity = s - 2.0 * floor(s * 0.5);
        fill = select(i.bg_end, i.bg_start, parity < 0.5);
    } else if (i.params.w > 0.5) {
        let gt = select(i.uv.x, i.uv.y, i.params.w < 1.5);
        fill = mix(i.bg_start, i.bg_end, gt);
        fill = vec4<f32>(clamp(fill.rgb + vec3<f32>(ignDither(i.screen_px)), vec3<f32>(0.0), vec3<f32>(1.0)), fill.a);
    }

    let bw = i.params.x;
    if (bw > 0.0 && i.border_color.a > 0.001) {
        let innerMask = clamp(0.5 - (d + bw) / 0.75, 0.0, 1.0);
        let pBorder = vec4<f32>(i.border_color.rgb * i.border_color.a, i.border_color.a);
        let pFill   = vec4<f32>(fill.rgb * fill.a, fill.a);
        return mix(pBorder, pFill, innerMask) * outerA;
    }
    let outA = fill.a * outerA;
    return vec4<f32>(fill.rgb * outA, outA);
}
)WGSL";

static const char* kWgslTex = R"WGSL(
struct Uniforms {
    viewport: vec4<f32>,
    clip_rect: vec4<f32>,
    clip_radii: vec4<f32>,
    outer_clip_rect: vec4<f32>,
    outer_clip_radii: vec4<f32>,
    line_seg: vec4<f32>,
    line_color: vec4<f32>,
    line_params: vec4<f32>,
};
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(1) @binding(0) var uTex: texture_2d<f32>;
@group(1) @binding(1) var uSamp: sampler;

struct VSIn {
    @location(0) pos: vec2<f32>,
    @location(1) uv: vec2<f32>,
    @location(2) tint: vec4<f32>,
    @location(3) params: vec4<f32>,
};

struct VSOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) screen_px: vec2<f32>,
    @location(1) uv: vec2<f32>,
    @location(2) @interpolate(flat) tint: vec4<f32>,
    @location(3) @interpolate(flat) params: vec4<f32>,
};

@vertex
fn vs_main(i: VSIn) -> VSOut {
    var o: VSOut;
    let ndc = vec2<f32>((i.pos.x / u.viewport.x) * 2.0 - 1.0, 1.0 - (i.pos.y / u.viewport.y) * 2.0);
    o.clip_pos = vec4<f32>(ndc, 0.0, 1.0);
    o.screen_px = i.pos;
    o.uv = i.uv;
    o.tint = i.tint;
    o.params = i.params;
    return o;
}

fn sdRoundedBox4(p: vec2<f32>, b: vec2<f32>, r: vec4<f32>) -> f32 {
    let rr = select(r.zw, r.xy, p.x > 0.0);
    let rad = min(select(rr.x, rr.y, p.y > 0.0), min(b.x, b.y));
    let q = abs(p) - b + vec2<f32>(rad);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2<f32>(0.0))) - rad;
}

fn singleClipAlpha(screen_px: vec2<f32>, crect: vec4<f32>, cradii: vec4<f32>) -> f32 {
    let maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) { return 1.0; }
    let ch = crect.zw * 0.5;
    return clamp(0.5 - sdRoundedBox4(screen_px - (crect.xy + ch), ch, cradii) / 0.75, 0.0, 1.0);
}

fn median3(r: f32, g: f32, b: f32) -> f32 {
    return max(min(r, g), min(max(r, g), b));
}

@fragment
fn fs_tex(i: VSOut) -> @location(0) vec4<f32> {
    let clipA = singleClipAlpha(i.screen_px, u.clip_rect, u.clip_radii) *
                singleClipAlpha(i.screen_px, u.outer_clip_rect, u.outer_clip_radii);
    if (clipA <= 0.001) { discard; }
    let texel = textureSample(uTex, uSamp, i.uv);
    if (i.params.w > 2.5) {
        let a = texel.r * i.tint.a * clipA;
        if (a <= 0.001) { discard; }
        return vec4<f32>(i.tint.rgb * a, a);
    }
    if (i.params.w > 1.5) {
        let scale = i.tint.a * clipA;
        let outC = vec4<f32>(texel.rgb * i.tint.rgb * scale, texel.a * scale);
        if (outC.a <= 0.001 && dot(outC.rgb, outC.rgb) <= 0.00001) { discard; }
        return outC;
    }
    let t = texel * i.tint;
    let a = t.a * clipA;
    if (a <= 0.001) { discard; }
    return vec4<f32>(t.rgb * a, a);
}

@fragment
fn fs_msdf(i: VSOut) -> @location(0) vec4<f32> {
    let clipA = singleClipAlpha(i.screen_px, u.clip_rect, u.clip_radii) *
                singleClipAlpha(i.screen_px, u.outer_clip_rect, u.outer_clip_radii);
    if (clipA <= 0.001) { discard; }
    let msd = textureSample(uTex, uSamp, i.uv).rgb;
    let sd = median3(msd.r, msd.g, msd.b);
    let unitRange = vec2<f32>(i.params.x) / max(i.params.yz, vec2<f32>(1.0));
    let screenTexSize = vec2<f32>(1.0) / max(fwidth(i.uv), vec2<f32>(1e-5));
    let screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
    let alpha = clamp(screenPxRange * (sd - 0.5) + 0.5, 0.0, 1.0) * i.tint.a * clipA;
    if (alpha <= 0.001) { discard; }
    return vec4<f32>(i.tint.rgb * alpha, alpha);
}
)WGSL";

static const char* kWgslLine = R"WGSL(
struct Uniforms {
    viewport: vec4<f32>,
    clip_rect: vec4<f32>,
    clip_radii: vec4<f32>,
    outer_clip_rect: vec4<f32>,
    outer_clip_radii: vec4<f32>,
    line_seg: vec4<f32>,
    line_color: vec4<f32>,
    line_params: vec4<f32>,
};
@group(0) @binding(0) var<uniform> u: Uniforms;

struct VSOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) screen_px: vec2<f32>,
};

@vertex
fn vs_main(@location(0) pos: vec2<f32>) -> VSOut {
    var o: VSOut;
    let ndc = vec2<f32>((pos.x / u.viewport.x) * 2.0 - 1.0, 1.0 - (pos.y / u.viewport.y) * 2.0);
    o.clip_pos = vec4<f32>(ndc, 0.0, 1.0);
    o.screen_px = pos;
    return o;
}

fn sdRoundedBox4(p: vec2<f32>, b: vec2<f32>, r: vec4<f32>) -> f32 {
    let rr = select(r.zw, r.xy, p.x > 0.0);
    let rad = min(select(rr.x, rr.y, p.y > 0.0), min(b.x, b.y));
    let q = abs(p) - b + vec2<f32>(rad);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2<f32>(0.0))) - rad;
}

fn singleClipAlpha(screen_px: vec2<f32>, crect: vec4<f32>, cradii: vec4<f32>) -> f32 {
    let maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) { return 1.0; }
    let ch = crect.zw * 0.5;
    return clamp(0.5 - sdRoundedBox4(screen_px - (crect.xy + ch), ch, cradii) / 0.75, 0.0, 1.0);
}

@fragment
fn fs_main(i: VSOut) -> @location(0) vec4<f32> {
    let clipA = singleClipAlpha(i.screen_px, u.clip_rect, u.clip_radii) *
                singleClipAlpha(i.screen_px, u.outer_clip_rect, u.outer_clip_radii);
    if (clipA <= 0.001) { discard; }
    let a = u.line_seg.xy;
    let b = u.line_seg.zw;
    let ab = b - a;
    let t = clamp(dot(i.screen_px - a, ab) / max(dot(ab, ab), 1e-5), 0.0, 1.0);
    let dist = length(i.screen_px - (a + ab * t));
    let cov = clamp(max(0.5, u.line_params.x * 0.5) + 0.5 - dist, 0.0, 1.0) * u.line_color.a * clipA;
    if (cov <= 0.001) { discard; }
    return vec4<f32>(u.line_color.rgb * cov, cov);
}
)WGSL";

struct ClipStatePx {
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

inline bool clip_eq(const ClipStatePx& a, const ClipStatePx& b) {
    return rect_eq(a.scissor, b.scissor) &&
           rect_eq(a.r0_rect, b.r0_rect) && corners_eq(a.r0_radii, b.r0_radii) &&
           rect_eq(a.r1_rect, b.r1_rect) && corners_eq(a.r1_radii, b.r1_radii);
}

} // namespace

WebGPUBackend::~WebGPUBackend() {
    destroy_texture(cpu_upload_tex_);
    for (auto& kv : textures_) {
        if (kv.second.bind_linear)  wgpuBindGroupRelease(kv.second.bind_linear);
        if (kv.second.bind_nearest) wgpuBindGroupRelease(kv.second.bind_nearest);
        if (kv.second.view)         wgpuTextureViewRelease(kv.second.view);
        if (kv.second.texture)      wgpuTextureRelease(kv.second.texture);
    }
    textures_.clear();
    if (quad_pipeline_)   wgpuRenderPipelineRelease(quad_pipeline_);
    if (tex_pipeline_)    wgpuRenderPipelineRelease(tex_pipeline_);
    if (msdf_pipeline_)   wgpuRenderPipelineRelease(msdf_pipeline_);
    if (line_pipeline_)   wgpuRenderPipelineRelease(line_pipeline_);
    if (uniform_bg_)      wgpuBindGroupRelease(uniform_bg_);
    if (uniform_bgl_)     wgpuBindGroupLayoutRelease(uniform_bgl_);
    if (tex_bgl_)         wgpuBindGroupLayoutRelease(tex_bgl_);
    if (linear_sampler_)  wgpuSamplerRelease(linear_sampler_);
    if (nearest_sampler_) wgpuSamplerRelease(nearest_sampler_);
    if (uniform_buf_)     wgpuBufferRelease(uniform_buf_);
    if (quad_vb_)         wgpuBufferRelease(quad_vb_);
    if (tex_vb_)          wgpuBufferRelease(tex_vb_);
    if (line_vb_)         wgpuBufferRelease(line_vb_);
    if (swapchain_)       wgpuSwapChainRelease(swapchain_);
    if (surface_)         wgpuSurfaceRelease(surface_);
    if (instance_)        wgpuInstanceRelease(instance_);
}

bool WebGPUBackend::initialize(const std::string& canvas_selector, int phys_w, int phys_h) {
    device_ = emscripten_webgpu_get_device();
    if (!device_) return false;
    queue_ = wgpuDeviceGetQueue(device_);
    if (!queue_) return false;

    canvas_selector_ = canvas_selector;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);

    WGPUInstanceDescriptor idesc{};
    instance_ = wgpuCreateInstance(&idesc);
    if (!instance_) return false;

    WGPUSurfaceDescriptorFromCanvasHTMLSelector canvas_desc{};
    canvas_desc.chain.sType = WGPUSType_SurfaceDescriptorFromCanvasHTMLSelector;
    canvas_desc.selector = canvas_selector_.c_str();
    WGPUSurfaceDescriptor sdesc{};
    sdesc.nextInChain = &canvas_desc.chain;
    surface_ = wgpuInstanceCreateSurface(instance_, &sdesc);
    if (!surface_) return false;

    if (!create_swapchain()) return false;
    return create_pipelines();
}

bool WebGPUBackend::create_swapchain() {
    if (swapchain_) {
        wgpuSwapChainRelease(swapchain_);
        swapchain_ = nullptr;
    }
    WGPUSwapChainDescriptor scd{};
    scd.usage = WGPUTextureUsage_RenderAttachment;
    scd.format = WGPUTextureFormat_BGRA8Unorm;
    scd.width = static_cast<uint32_t>(std::max(1, width_));
    scd.height = static_cast<uint32_t>(std::max(1, height_));
    scd.presentMode = WGPUPresentMode_Fifo;
    swapchain_ = wgpuDeviceCreateSwapChain(device_, surface_, &scd);
    return swapchain_ != nullptr;
}

void WebGPUBackend::ensure_uniform_capacity(size_t slot_count) {
    size_t needed = std::max<size_t>(16, slot_count);
    if (needed <= uniform_slot_cap_ && uniform_buf_ && uniform_bg_) return;
    if (uniform_bg_)  { wgpuBindGroupRelease(uniform_bg_); uniform_bg_ = nullptr; }
    if (uniform_buf_) { wgpuBufferRelease(uniform_buf_);   uniform_buf_ = nullptr; }
    uniform_slot_cap_ = std::max(needed, uniform_slot_cap_ * 2);

    WGPUBufferDescriptor ubd{};
    ubd.size = uniform_slot_cap_ * kUniformStride;
    ubd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    uniform_buf_ = wgpuDeviceCreateBuffer(device_, &ubd);

    WGPUBindGroupEntry u_bg_entry{};
    u_bg_entry.binding = 0;
    u_bg_entry.buffer = uniform_buf_;
    u_bg_entry.offset = 0;
    u_bg_entry.size = sizeof(Uniforms);
    WGPUBindGroupDescriptor ubg_desc{};
    ubg_desc.layout = uniform_bgl_;
    ubg_desc.entryCount = 1;
    ubg_desc.entries = &u_bg_entry;
    uniform_bg_ = wgpuDeviceCreateBindGroup(device_, &ubg_desc);
}

bool WebGPUBackend::create_pipelines() {
    WGPUSamplerDescriptor sd{};
    sd.addressModeU = WGPUAddressMode_ClampToEdge;
    sd.addressModeV = WGPUAddressMode_ClampToEdge;
    sd.addressModeW = WGPUAddressMode_ClampToEdge;
    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    sd.maxAnisotropy = 1;
    linear_sampler_ = wgpuDeviceCreateSampler(device_, &sd);
    sd.magFilter = WGPUFilterMode_Nearest;
    sd.minFilter = WGPUFilterMode_Nearest;
    nearest_sampler_ = wgpuDeviceCreateSampler(device_, &sd);

    WGPUBindGroupLayoutEntry u_entry{};
    u_entry.binding = 0;
    u_entry.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    u_entry.buffer.type = WGPUBufferBindingType_Uniform;
    u_entry.buffer.hasDynamicOffset = true;
    u_entry.buffer.minBindingSize = sizeof(Uniforms);
    WGPUBindGroupLayoutDescriptor ubgl_desc{};
    ubgl_desc.entryCount = 1;
    ubgl_desc.entries = &u_entry;
    uniform_bgl_ = wgpuDeviceCreateBindGroupLayout(device_, &ubgl_desc);
    ensure_uniform_capacity(64);

    WGPUBindGroupLayoutEntry t_entries[2]{};
    t_entries[0].binding = 0;
    t_entries[0].visibility = WGPUShaderStage_Fragment;
    t_entries[0].texture.sampleType = WGPUTextureSampleType_Float;
    t_entries[0].texture.viewDimension = WGPUTextureViewDimension_2D;
    t_entries[1].binding = 1;
    t_entries[1].visibility = WGPUShaderStage_Fragment;
    t_entries[1].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutDescriptor tbgl_desc{};
    tbgl_desc.entryCount = 2;
    tbgl_desc.entries = t_entries;
    tex_bgl_ = wgpuDeviceCreateBindGroupLayout(device_, &tbgl_desc);

    WGPUBlendState premul{};
    premul.color = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha};
    premul.alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha};

    WGPUColorTargetState target{};
    target.format = WGPUTextureFormat_BGRA8Unorm;
    target.blend = &premul;
    target.writeMask = WGPUColorWriteMask_All;

    auto make_module = [&](const char* code) -> WGPUShaderModule {
        WGPUShaderModuleWGSLDescriptor wgsl{};
        wgsl.chain.sType = WGPUSType_ShaderModuleWGSLDescriptor;
        wgsl.code = code;
        WGPUShaderModuleDescriptor md{};
        md.nextInChain = &wgsl.chain;
        return wgpuDeviceCreateShaderModule(device_, &md);
    };

    // Quad pipeline
    {
        WGPUShaderModule mod = make_module(kWgslQuad);
        WGPUPipelineLayoutDescriptor pld{};
        pld.bindGroupLayoutCount = 1;
        pld.bindGroupLayouts = &uniform_bgl_;
        WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(device_, &pld);

        WGPUVertexAttribute attrs[9] = {
            {WGPUVertexFormat_Float32x2, offsetof(QuadVertex, pos), 0},
            {WGPUVertexFormat_Float32x2, offsetof(QuadVertex, uv), 1},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, rect), 2},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, inner_rect), 3},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, bg_start), 4},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, bg_end), 5},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, border_color), 6},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, radii), 7},
            {WGPUVertexFormat_Float32x4, offsetof(QuadVertex, params), 8},
        };
        WGPUVertexBufferLayout vbl{};
        vbl.arrayStride = sizeof(QuadVertex);
        vbl.stepMode = WGPUVertexStepMode_Vertex;
        vbl.attributeCount = 9;
        vbl.attributes = attrs;

        WGPUFragmentState fs{};
        fs.module = mod;
        fs.entryPoint = "fs_main";
        fs.targetCount = 1;
        fs.targets = &target;

        WGPURenderPipelineDescriptor rpd{};
        rpd.layout = pl;
        rpd.vertex.module = mod;
        rpd.vertex.entryPoint = "vs_main";
        rpd.vertex.bufferCount = 1;
        rpd.vertex.buffers = &vbl;
        rpd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        rpd.multisample.count = 1;
        rpd.multisample.mask = 0xFFFFFFFFu;
        rpd.fragment = &fs;

        quad_pipeline_ = wgpuDeviceCreateRenderPipeline(device_, &rpd);
        wgpuPipelineLayoutRelease(pl);
        wgpuShaderModuleRelease(mod);
    }

    // Texture & MSDF pipelines
    {
        WGPUShaderModule mod = make_module(kWgslTex);
        WGPUBindGroupLayout bgls[2] = {uniform_bgl_, tex_bgl_};
        WGPUPipelineLayoutDescriptor pld{};
        pld.bindGroupLayoutCount = 2;
        pld.bindGroupLayouts = bgls;
        WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(device_, &pld);

        WGPUVertexAttribute attrs[4] = {
            {WGPUVertexFormat_Float32x2, offsetof(TexVertex, pos), 0},
            {WGPUVertexFormat_Float32x2, offsetof(TexVertex, uv), 1},
            {WGPUVertexFormat_Float32x4, offsetof(TexVertex, tint), 2},
            {WGPUVertexFormat_Float32x4, offsetof(TexVertex, params), 3},
        };
        WGPUVertexBufferLayout vbl{};
        vbl.arrayStride = sizeof(TexVertex);
        vbl.stepMode = WGPUVertexStepMode_Vertex;
        vbl.attributeCount = 4;
        vbl.attributes = attrs;

        auto make_tex_pipe = [&](const char* fs_entry) {
            WGPUFragmentState fs{};
            fs.module = mod;
            fs.entryPoint = fs_entry;
            fs.targetCount = 1;
            fs.targets = &target;

            WGPURenderPipelineDescriptor rpd{};
            rpd.layout = pl;
            rpd.vertex.module = mod;
            rpd.vertex.entryPoint = "vs_main";
            rpd.vertex.bufferCount = 1;
            rpd.vertex.buffers = &vbl;
            rpd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
            rpd.multisample.count = 1;
            rpd.multisample.mask = 0xFFFFFFFFu;
            rpd.fragment = &fs;
            return wgpuDeviceCreateRenderPipeline(device_, &rpd);
        };
        tex_pipeline_ = make_tex_pipe("fs_tex");
        msdf_pipeline_ = make_tex_pipe("fs_msdf");
        wgpuPipelineLayoutRelease(pl);
        wgpuShaderModuleRelease(mod);
    }

    // Line pipeline
    {
        WGPUShaderModule mod = make_module(kWgslLine);
        WGPUPipelineLayoutDescriptor pld{};
        pld.bindGroupLayoutCount = 1;
        pld.bindGroupLayouts = &uniform_bgl_;
        WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(device_, &pld);

        WGPUVertexAttribute attr{WGPUVertexFormat_Float32x2, 0, 0};
        WGPUVertexBufferLayout vbl{};
        vbl.arrayStride = sizeof(float) * 2;
        vbl.stepMode = WGPUVertexStepMode_Vertex;
        vbl.attributeCount = 1;
        vbl.attributes = &attr;

        WGPUFragmentState fs{};
        fs.module = mod;
        fs.entryPoint = "fs_main";
        fs.targetCount = 1;
        fs.targets = &target;

        WGPURenderPipelineDescriptor rpd{};
        rpd.layout = pl;
        rpd.vertex.module = mod;
        rpd.vertex.entryPoint = "vs_main";
        rpd.vertex.bufferCount = 1;
        rpd.vertex.buffers = &vbl;
        rpd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        rpd.multisample.count = 1;
        rpd.multisample.mask = 0xFFFFFFFFu;
        rpd.fragment = &fs;

        line_pipeline_ = wgpuDeviceCreateRenderPipeline(device_, &rpd);
        wgpuPipelineLayoutRelease(pl);
        wgpuShaderModuleRelease(mod);
    }

    return quad_pipeline_ && tex_pipeline_ && msdf_pipeline_ && line_pipeline_;
}

void WebGPUBackend::resize(int phys_w, int phys_h) {
    int nw = std::max(1, phys_w);
    int nh = std::max(1, phys_h);
    if (nw == width_ && nh == height_) return;
    width_ = nw;
    height_ = nh;
    if (device_ && surface_) create_swapchain();
}

void WebGPUBackend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    if (!device_ || !queue_ || !swapchain_) return;
    WGPUTextureView backbuffer = wgpuSwapChainGetCurrentTextureView(swapchain_);
    if (!backbuffer) return;

    auto& qverts = qverts_scratch_;
    auto& tverts = tverts_scratch_;
    auto& lverts = lverts_scratch_;
    auto& uniform_staging = uniform_staging_scratch_;
    qverts.clear();
    tverts.clear();
    lverts.clear();
    uniform_staging.clear();

    struct DrawOp {
        enum Kind { Quad, Tex, Msdf, Line, Custom } kind;
        uint32_t first_vert = 0;
        uint32_t vert_count = 0;
        uint32_t uniform_slot = 0;
        ClipStatePx clip{};
        uint64_t tex_id = 0;
        bool nearest = false;
        CustomGpuDrawHandle custom_cb;
        Rect custom_bounds_px{};
    };
    std::vector<DrawOp> ops;

    auto push_uniform_slot = [&](const ClipStatePx& cs, const float* seg, const float* col, float thick) -> uint32_t {
        uint32_t slot = static_cast<uint32_t>(uniform_staging.size() / kUniformStride);
        uniform_staging.resize((slot + 1) * kUniformStride, 0);
        Uniforms u{};
        u.viewport[0] = static_cast<float>(width_);
        u.viewport[1] = static_cast<float>(height_);
        u.clip_rect[0] = cs.r0_rect.x; u.clip_rect[1] = cs.r0_rect.y;
        u.clip_rect[2] = cs.r0_rect.w; u.clip_rect[3] = cs.r0_rect.h;
        u.clip_radii[0] = cs.r0_radii.tr; u.clip_radii[1] = cs.r0_radii.br;
        u.clip_radii[2] = cs.r0_radii.tl; u.clip_radii[3] = cs.r0_radii.bl;
        u.outer_clip_rect[0] = cs.r1_rect.x; u.outer_clip_rect[1] = cs.r1_rect.y;
        u.outer_clip_rect[2] = cs.r1_rect.w; u.outer_clip_rect[3] = cs.r1_rect.h;
        u.outer_clip_radii[0] = cs.r1_radii.tr; u.outer_clip_radii[1] = cs.r1_radii.br;
        u.outer_clip_radii[2] = cs.r1_radii.tl; u.outer_clip_radii[3] = cs.r1_radii.bl;
        if (seg) std::memcpy(u.line_seg, seg, sizeof(u.line_seg));
        if (col) std::memcpy(u.line_color, col, sizeof(u.line_color));
        u.line_params[0] = thick;
        std::memcpy(uniform_staging.data() + static_cast<size_t>(slot) * kUniformStride, &u, sizeof(u));
        return slot;
    };

    const auto& scene_clips = scene.clips();
    std::vector<ClipStatePx> scaled_clips(scene_clips.size());
    for (size_t i = 0; i < scene_clips.size(); ++i) {
        const SceneClip& sc = scene_clips[i];
        ClipStatePx& cs = scaled_clips[i];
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
    ops.reserve(cmd_order_.size());

    for (uint32_t cmd_idx : cmd_order_) {
        const SceneCommand& cmd = raw_cmds[cmd_idx];
        const ClipStatePx& cs = scaled_clips[cmd.clip_id];
        if (cs.scissor.empty()) continue;

        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            uint32_t start = static_cast<uint32_t>(qverts.size());
            float rect[4]{}, inner[4]{}, bg0[4]{}, bg1[4]{}, border[4]{}, rad[4]{}, prm[4]{};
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
                const auto& s = scene.shadow(cmd);
                float blur = std::max(0.0f, s.shadow.blur * dpi_scale);
                float spread = s.shadow.spread * dpi_scale;
                bg0[0] = s.shadow.color.r; bg0[1] = s.shadow.color.g; bg0[2] = s.shadow.color.b; bg0[3] = s.shadow.color.a;
                if (s.shadow.inset) {
                    rect[0] = s.bounds.x * dpi_scale; rect[1] = s.bounds.y * dpi_scale;
                    rect[2] = s.bounds.w * dpi_scale; rect[3] = s.bounds.h * dpi_scale;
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
                QuadVertex v{};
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
            if (!ops.empty() && ops.back().kind == DrawOp::Quad && clip_eq(ops.back().clip, cs)) {
                ops.back().vert_count += 6;
            } else {
                uint32_t slot = push_uniform_slot(cs, nullptr, nullptr, 0.0f);
                ops.push_back({DrawOp::Quad, start, 6, slot, cs, 0, false, {}, {}});
            }
        } else if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            const TextureHandle& th = is_msdf ? scene.msdf_icon(cmd).texture : scene.tex_quad(cmd).texture;
            if (!owns_texture(th)) continue;
            const GpuTextureEntry* te = lookup_texture(th.id);
            if (!te) continue;
            uint32_t start = static_cast<uint32_t>(tverts.size());
            Rect b_dip = is_msdf ? scene.msdf_icon(cmd).bounds : scene.tex_quad(cmd).bounds;
            float x = b_dip.x * dpi_scale;
            float y = b_dip.y * dpi_scale;
            float w = b_dip.w * dpi_scale;
            float h = b_dip.h * dpi_scale;
            Rect uvr = is_msdf ? scene.msdf_icon(cmd).uv_rect : scene.tex_quad(cmd).uv_rect;
            Color tc = is_msdf ? scene.msdf_icon(cmd).tint : scene.tex_quad(cmd).tint;
            float tint[4] = {tc.r, tc.g, tc.b, tc.a};
            float mode = is_msdf ? 1.0f : (te->format == TextureFormat::R8Unorm ? 3.0f : (scene.tex_quad(cmd).alpha_mode == AlphaMode::Premultiplied ? 2.0f : 0.0f));
            float prm[4] = {is_msdf ? scene.msdf_icon(cmd).px_range : 0.0f,
                            static_cast<float>(te->width), static_cast<float>(te->height),
                            mode};
            const float xy[6][2] = {{x, y}, {x + w, y}, {x, y + h}, {x + w, y}, {x + w, y + h}, {x, y + h}};
            const float uv[6][2] = {{uvr.x, uvr.y}, {uvr.right(), uvr.y}, {uvr.x, uvr.bottom()},
                                    {uvr.right(), uvr.y}, {uvr.right(), uvr.bottom()}, {uvr.x, uvr.bottom()}};
            for (int i = 0; i < 6; ++i) {
                TexVertex v{};
                v.pos[0] = xy[i][0]; v.pos[1] = xy[i][1];
                v.uv[0] = uv[i][0]; v.uv[1] = uv[i][1];
                std::memcpy(v.tint, tint, sizeof(tint));
                std::memcpy(v.params, prm, sizeof(prm));
                tverts.push_back(v);
            }
            bool near = is_msdf ? false : scene.tex_quad(cmd).nearest_filter;
            DrawOp::Kind k = is_msdf ? DrawOp::Msdf : DrawOp::Tex;
            if (!ops.empty() && ops.back().kind == k && ops.back().tex_id == th.id &&
                ops.back().nearest == near && clip_eq(ops.back().clip, cs)) {
                ops.back().vert_count += 6;
            } else {
                uint32_t slot = push_uniform_slot(cs, nullptr, nullptr, 0.0f);
                ops.push_back({k, start, 6, slot, cs, th.id, near, {}, {}});
            }
        } else if (cmd.kind == PrimitiveKind::CpuFramebuffer) {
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
            uint32_t start = static_cast<uint32_t>(tverts.size());
            float x = fb.bounds.x * dpi_scale, y = fb.bounds.y * dpi_scale;
            float w = fb.bounds.w * dpi_scale, h = fb.bounds.h * dpi_scale;
            float tint[4] = {1, 1, 1, 1};
            float mode = (v.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f;
            float prm[4] = {0, 0, 0, mode};
            const float xy[6][2] = {{x, y}, {x + w, y}, {x, y + h}, {x + w, y}, {x + w, y + h}, {x, y + h}};
            const float uv[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
            for (int i = 0; i < 6; ++i) {
                TexVertex tv{};
                tv.pos[0] = xy[i][0]; tv.pos[1] = xy[i][1];
                tv.uv[0] = uv[i][0]; tv.uv[1] = uv[i][1];
                std::memcpy(tv.tint, tint, sizeof(tint));
                std::memcpy(tv.params, prm, sizeof(prm));
                tverts.push_back(tv);
            }
            uint32_t slot = push_uniform_slot(cs, nullptr, nullptr, 0.0f);
            ops.push_back({DrawOp::Tex, start, 6, slot, cs, cpu_upload_tex_.id, false, {}, {}});
        } else if (cmd.kind == PrimitiveKind::Line) {
            const auto& ln = scene.line(cmd);
            uint32_t start = static_cast<uint32_t>(lverts.size() / 2);
            float ax = ln.p0.x * dpi_scale, ay = ln.p0.y * dpi_scale;
            float bx = ln.p1.x * dpi_scale, by = ln.p1.y * dpi_scale;
            float thick = std::max(1.0f, ln.thickness * dpi_scale);
            float pad = thick + 2.0f;
            float x0 = std::min(ax, bx) - pad, y0 = std::min(ay, by) - pad;
            float x1 = std::max(ax, bx) + pad, y1 = std::max(ay, by) + pad;
            const float v12[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
            lverts.insert(lverts.end(), v12, v12 + 12);
            float seg[4] = {ax, ay, bx, by};
            float col[4] = {ln.color.r, ln.color.g, ln.color.b, ln.color.a};
            uint32_t slot = push_uniform_slot(cs, seg, col, thick);
            ops.push_back({DrawOp::Line, start, 6, slot, cs, 0, false, {}, {}});
        } else if (cmd.kind == PrimitiveKind::CustomGpuDraw) {
            const auto& cd = scene.custom_draw(cmd);
            if (cd.callback) {
                Rect b_px{cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                          cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale};
                ops.push_back({DrawOp::Custom, 0, 0, 0, cs, 0, false, cd.callback, b_px});
            }
        }
    }

    auto ensure_vb = [&](WGPUBuffer& buf, size_t& cap, size_t bytes) {
        if (bytes == 0) return;
        if (bytes > cap) {
            if (buf) wgpuBufferRelease(buf);
            cap = std::max(bytes, cap * 2);
            WGPUBufferDescriptor bd{};
            bd.size = cap;
            bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
            buf = wgpuDeviceCreateBuffer(device_, &bd);
        }
    };

    if (!uniform_staging.empty()) {
        ensure_uniform_capacity(uniform_staging.size() / kUniformStride);
        wgpuQueueWriteBuffer(queue_, uniform_buf_, 0, uniform_staging.data(), uniform_staging.size());
    }
    if (!qverts.empty()) {
        size_t bytes = qverts.size() * sizeof(QuadVertex);
        ensure_vb(quad_vb_, quad_vb_cap_, bytes);
        wgpuQueueWriteBuffer(queue_, quad_vb_, 0, qverts.data(), bytes);
    }
    if (!tverts.empty()) {
        size_t bytes = tverts.size() * sizeof(TexVertex);
        ensure_vb(tex_vb_, tex_vb_cap_, bytes);
        wgpuQueueWriteBuffer(queue_, tex_vb_, 0, tverts.data(), bytes);
    }
    if (!lverts.empty()) {
        size_t bytes = lverts.size() * sizeof(float);
        ensure_vb(line_vb_, line_vb_cap_, bytes);
        wgpuQueueWriteBuffer(queue_, line_vb_, 0, lverts.data(), bytes);
    }

    float ca_a = clear_color.a > 0.0f ? clear_color.a : 1.0f;
    WGPUCommandEncoderDescriptor ced{};
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device_, &ced);

    WGPURenderPassColorAttachment ca{};
    ca.view = backbuffer;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue = {clear_color.r * ca_a, clear_color.g * ca_a, clear_color.b * ca_a, ca_a};
    WGPURenderPassDescriptor rpd{};
    rpd.colorAttachmentCount = 1;
    rpd.colorAttachments = &ca;

    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rpd);
    active_pass_ = pass;
    wgpuRenderPassEncoderSetViewport(pass, 0, 0, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f);

    for (const auto& op : ops) {
        int sx = std::max(0, static_cast<int>(std::floor(op.clip.scissor.x)));
        int sy = std::max(0, static_cast<int>(std::floor(op.clip.scissor.y)));
        int sx2 = std::min(width_, static_cast<int>(std::ceil(op.clip.scissor.right())));
        int sy2 = std::min(height_, static_cast<int>(std::ceil(op.clip.scissor.bottom())));
        if (sx2 <= sx || sy2 <= sy) continue;
        wgpuRenderPassEncoderSetScissorRect(pass, static_cast<uint32_t>(sx), static_cast<uint32_t>(sy),
                                            static_cast<uint32_t>(sx2 - sx), static_cast<uint32_t>(sy2 - sy));
        if (op.kind == DrawOp::Custom) {
            op.custom_cb(*this, op.custom_bounds_px, op.clip.scissor);
            wgpuRenderPassEncoderSetViewport(pass, 0, 0, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f);
            continue;
        }
        uint32_t dyn_off = op.uniform_slot * static_cast<uint32_t>(kUniformStride);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, uniform_bg_, 1, &dyn_off);

        if (op.kind == DrawOp::Quad && quad_vb_) {
            wgpuRenderPassEncoderSetPipeline(pass, quad_pipeline_);
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, quad_vb_, 0, qverts.size() * sizeof(QuadVertex));
            wgpuRenderPassEncoderDraw(pass, op.vert_count, 1, op.first_vert, 0);
        } else if ((op.kind == DrawOp::Tex || op.kind == DrawOp::Msdf) && tex_vb_) {
            auto it = textures_.find(op.tex_id);
            if (it == textures_.end()) continue;
            wgpuRenderPassEncoderSetPipeline(pass, op.kind == DrawOp::Msdf ? msdf_pipeline_ : tex_pipeline_);
            wgpuRenderPassEncoderSetBindGroup(pass, 1, op.nearest ? it->second.bind_nearest : it->second.bind_linear, 0, nullptr);
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, tex_vb_, 0, tverts.size() * sizeof(TexVertex));
            wgpuRenderPassEncoderDraw(pass, op.vert_count, 1, op.first_vert, 0);
        } else if (op.kind == DrawOp::Line && line_vb_) {
            wgpuRenderPassEncoderSetPipeline(pass, line_pipeline_);
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, line_vb_, 0, lverts.size() * sizeof(float));
            wgpuRenderPassEncoderDraw(pass, op.vert_count, 1, op.first_vert, 0);
        }
    }

    active_pass_ = nullptr;
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    WGPUCommandBufferDescriptor cbd{};
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, &cbd);
    wgpuQueueSubmit(queue_, 1, &cb);
    wgpuCommandBufferRelease(cb);
    wgpuCommandEncoderRelease(enc);
    wgpuTextureViewRelease(backbuffer);
}

Status WebGPUBackend::present(bool) {
    return Status::Ok();
}

TextureHandle WebGPUBackend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool WebGPUBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                         const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle WebGPUBackend::create_texture(const TextureDesc& desc) {
    if (!device_ || !queue_ || desc.width <= 0 || desc.height <= 0) return {};
    WGPUTextureDescriptor td{};
    td.dimension = WGPUTextureDimension_2D;
    td.size = {static_cast<uint32_t>(desc.width), static_cast<uint32_t>(desc.height), 1};
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    switch (desc.format) {
        case TextureFormat::R8Unorm:     td.format = WGPUTextureFormat_R8Unorm; break;
        case TextureFormat::Bgra8Unorm:  td.format = WGPUTextureFormat_BGRA8Unorm; break;
        case TextureFormat::Rgba16Float: td.format = WGPUTextureFormat_RGBA16Float; break;
        case TextureFormat::Rgba8Unorm:
        default:                         td.format = WGPUTextureFormat_RGBA8Unorm; break;
    }
    td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    if ((desc.usage & static_cast<uint8_t>(TextureUsage::RenderTarget)) != 0) {
        td.usage |= WGPUTextureUsage_RenderAttachment;
    }

    GpuTextureEntry entry{};
    entry.width = desc.width;
    entry.height = desc.height;
    entry.format = desc.format;
    entry.texture = wgpuDeviceCreateTexture(device_, &td);
    if (!entry.texture) return {};
    entry.view = wgpuTextureCreateView(entry.texture, nullptr);

    auto make_bg = [&](WGPUSampler samp) {
        WGPUBindGroupEntry entries[2]{};
        entries[0].binding = 0;
        entries[0].textureView = entry.view;
        entries[1].binding = 1;
        entries[1].sampler = samp;
        WGPUBindGroupDescriptor bgd{};
        bgd.layout = tex_bgl_;
        bgd.entryCount = 2;
        bgd.entries = entries;
        return wgpuDeviceCreateBindGroup(device_, &bgd);
    };
    entry.bind_linear = make_bg(linear_sampler_);
    entry.bind_nearest = make_bg(nearest_sampler_);

    uint64_t id = next_tex_id_++;
    textures_[id] = entry;
    TextureHandle h{id, entry.view, desc.width, desc.height, device_epoch(), desc.format, false};
    if (desc.initial_data) {
        const int bpp = bytes_per_pixel(desc.format);
        update_texture(h, 0, 0, desc.width, desc.height, desc.initial_data,
                       desc.initial_stride_bytes > 0 ? desc.initial_stride_bytes : (desc.width * bpp));
    }
    return h;
}

bool WebGPUBackend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                   const void* data, int stride_bytes) {
    if (!owns_texture(tex) || !queue_ || !data || w <= 0 || h <= 0) return false;
    auto it = textures_.find(tex.id);
    if (it == textures_.end()) return false;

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

    WGPUImageCopyTexture dst{};
    dst.texture = it->second.texture;
    dst.origin = {static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), 0};
    WGPUTextureDataLayout layout{};
    layout.bytesPerRow = static_cast<uint32_t>(row_bytes);
    layout.rowsPerImage = static_cast<uint32_t>(rh);
    WGPUExtent3D extent{static_cast<uint32_t>(rw), static_cast<uint32_t>(rh), 1};

    if (eff_stride == row_bytes) {
        wgpuQueueWriteTexture(queue_, &dst, src_base, static_cast<size_t>(row_bytes) * static_cast<size_t>(rh), &layout, &extent);
    } else {
        std::vector<uint8_t> packed(static_cast<size_t>(row_bytes) * static_cast<size_t>(rh));
        for (int row = 0; row < rh; ++row) {
            std::memcpy(packed.data() + static_cast<size_t>(row) * static_cast<size_t>(row_bytes),
                        src_base + static_cast<size_t>(row) * static_cast<size_t>(eff_stride),
                        static_cast<size_t>(row_bytes));
        }
        wgpuQueueWriteTexture(queue_, &dst, packed.data(), packed.size(), &layout, &extent);
    }
    return true;
}

void WebGPUBackend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex)) {
        auto it = textures_.find(tex.id);
        if (it != textures_.end()) {
            if (it->second.bind_linear)  wgpuBindGroupRelease(it->second.bind_linear);
            if (it->second.bind_nearest) wgpuBindGroupRelease(it->second.bind_nearest);
            if (it->second.view)         wgpuTextureViewRelease(it->second.view);
            if (it->second.texture)      wgpuTextureRelease(it->second.texture);
            textures_.erase(it);
        }
    }
    tex = {};
}

} // namespace prismaui

#endif // __EMSCRIPTEN__ && PRISMAUI_HAS_WEBGPU
