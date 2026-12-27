#if defined(__EMSCRIPTEN__) && defined(PRISMAUI_HAS_WEBGPU)

#include "webgpu_backend.h"

#include <emscripten/html5_webgpu.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace pui {

namespace {

static const char* kWgslQuad = R"WGSL(
struct Uniforms {
    viewport: vec4<f32>,
    clip_rect: vec4<f32>,
    clip_radii: vec4<f32>,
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
    return (fract(magic.z * fract(dot(pixel_pos, magic.xy))) - 0.5) / 255.0;
}

@fragment
fn fs_main(i: VSOut) -> @location(0) vec4<f32> {
    var clipA: f32 = 1.0;
    let maxR = max(max(u.clip_radii.x, u.clip_radii.y), max(u.clip_radii.z, u.clip_radii.w));
    if (maxR > 0.25) {
        let ch = u.clip_rect.zw * 0.5;
        clipA = clamp(0.5 - sdRoundedBox4(i.screen_px - (u.clip_rect.xy + ch), ch, u.clip_radii) / 0.75, 0.0, 1.0);
        if (clipA <= 0.001) { discard; }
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
    if (i.params.w > 0.5) {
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

fn median3(r: f32, g: f32, b: f32) -> f32 {
    return max(min(r, g), min(max(r, g), b));
}

@fragment
fn fs_tex(i: VSOut) -> @location(0) vec4<f32> {
    var clipA: f32 = 1.0;
    let maxR = max(max(u.clip_radii.x, u.clip_radii.y), max(u.clip_radii.z, u.clip_radii.w));
    if (maxR > 0.25) {
        let ch = u.clip_rect.zw * 0.5;
        clipA = clamp(0.5 - sdRoundedBox4(i.screen_px - (u.clip_rect.xy + ch), ch, u.clip_radii) / 0.75, 0.0, 1.0);
        if (clipA <= 0.001) { discard; }
    }
    let t = textureSample(uTex, uSamp, i.uv) * i.tint;
    let a = t.a * clipA;
    if (a <= 0.001) { discard; }
    return vec4<f32>(t.rgb * a, a);
}

@fragment
fn fs_msdf(i: VSOut) -> @location(0) vec4<f32> {
    var clipA: f32 = 1.0;
    let maxR = max(max(u.clip_radii.x, u.clip_radii.y), max(u.clip_radii.z, u.clip_radii.w));
    if (maxR > 0.25) {
        let ch = u.clip_rect.zw * 0.5;
        clipA = clamp(0.5 - sdRoundedBox4(i.screen_px - (u.clip_rect.xy + ch), ch, u.clip_radii) / 0.75, 0.0, 1.0);
        if (clipA <= 0.001) { discard; }
    }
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
    if (uniform_bg_)      wgpuBindGroupRelease(uniform_bg_);
    if (uniform_bgl_)     wgpuBindGroupLayoutRelease(uniform_bgl_);
    if (tex_bgl_)         wgpuBindGroupLayoutRelease(tex_bgl_);
    if (linear_sampler_)  wgpuSamplerRelease(linear_sampler_);
    if (nearest_sampler_) wgpuSamplerRelease(nearest_sampler_);
    if (uniform_buf_)     wgpuBufferRelease(uniform_buf_);
    if (quad_vb_)         wgpuBufferRelease(quad_vb_);
    if (tex_vb_)          wgpuBufferRelease(tex_vb_);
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

bool WebGPUBackend::create_pipelines() {
    WGPUBufferDescriptor ubd{};
    ubd.size = sizeof(Uniforms);
    ubd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    uniform_buf_ = wgpuDeviceCreateBuffer(device_, &ubd);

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
    WGPUBindGroupLayoutDescriptor ubgl_desc{};
    ubgl_desc.entryCount = 1;
    ubgl_desc.entries = &u_entry;
    uniform_bgl_ = wgpuDeviceCreateBindGroupLayout(device_, &ubgl_desc);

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

    return quad_pipeline_ && tex_pipeline_ && msdf_pipeline_;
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

    // Collect vertex streams for quads/shadows and textured quads
    std::vector<QuadVertex> qverts;
    std::vector<TexVertex> tverts;
    struct DrawOp {
        enum Kind { Quad, Tex, Msdf } kind;
        uint32_t first_vert = 0;
        uint32_t vert_count = 0;
        Rect clip_px{};
        uint64_t tex_id = 0;
        bool nearest = false;
    };
    std::vector<DrawOp> ops;

    for (const auto& cmd : scene.commands()) {
        Rect clip_px{cmd.clip.x * dpi_scale, cmd.clip.y * dpi_scale, cmd.clip.w * dpi_scale, cmd.clip.h * dpi_scale};
        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            uint32_t start = static_cast<uint32_t>(qverts.size());
            float rect[4]{}, inner[4]{}, bg0[4]{}, bg1[4]{}, border[4]{}, rad[4]{}, prm[4]{};
            if (cmd.kind == PrimitiveKind::Quad) {
                const auto& q = cmd.quad;
                rect[0] = q.bounds.x * dpi_scale; rect[1] = q.bounds.y * dpi_scale;
                rect[2] = q.bounds.w * dpi_scale; rect[3] = q.bounds.h * dpi_scale;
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
                const auto& s = cmd.shadow;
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
            if (!ops.empty() && ops.back().kind == DrawOp::Quad &&
                ops.back().clip_px.x == clip_px.x && ops.back().clip_px.y == clip_px.y &&
                ops.back().clip_px.w == clip_px.w && ops.back().clip_px.h == clip_px.h) {
                ops.back().vert_count += 6;
            } else {
                ops.push_back({DrawOp::Quad, start, 6, clip_px, 0, false});
            }
        } else if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            uint64_t tid = is_msdf ? cmd.msdf_icon.texture.id : cmd.texture_quad.texture.id;
            auto it = textures_.find(tid);
            if (it == textures_.end()) continue;
            uint32_t start = static_cast<uint32_t>(tverts.size());
            float x = (is_msdf ? cmd.msdf_icon.bounds.x : cmd.texture_quad.bounds.x) * dpi_scale;
            float y = (is_msdf ? cmd.msdf_icon.bounds.y : cmd.texture_quad.bounds.y) * dpi_scale;
            float w = (is_msdf ? cmd.msdf_icon.bounds.w : cmd.texture_quad.bounds.w) * dpi_scale;
            float h = (is_msdf ? cmd.msdf_icon.bounds.h : cmd.texture_quad.bounds.h) * dpi_scale;
            Rect uvr = is_msdf ? cmd.msdf_icon.uv_rect : cmd.texture_quad.uv_rect;
            Color tc = is_msdf ? cmd.msdf_icon.tint : cmd.texture_quad.tint;
            float tint[4] = {tc.r, tc.g, tc.b, tc.a};
            float prm[4] = {is_msdf ? cmd.msdf_icon.px_range : 0.0f,
                            static_cast<float>(it->second.width), static_cast<float>(it->second.height),
                            is_msdf ? 1.0f : 0.0f};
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
            bool near = is_msdf ? false : cmd.texture_quad.nearest_filter;
            DrawOp::Kind k = is_msdf ? DrawOp::Msdf : DrawOp::Tex;
            if (!ops.empty() && ops.back().kind == k && ops.back().tex_id == tid && ops.back().nearest == near &&
                ops.back().clip_px.x == clip_px.x && ops.back().clip_px.y == clip_px.y &&
                ops.back().clip_px.w == clip_px.w && ops.back().clip_px.h == clip_px.h) {
                ops.back().vert_count += 6;
            } else {
                ops.push_back({k, start, 6, clip_px, tid, near});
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

    Uniforms u{};
    u.viewport[0] = static_cast<float>(width_);
    u.viewport[1] = static_cast<float>(height_);
    u.clip_rect[2] = static_cast<float>(width_);
    u.clip_rect[3] = static_cast<float>(height_);
    wgpuQueueWriteBuffer(queue_, uniform_buf_, 0, &u, sizeof(u));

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

    WGPUCommandEncoderDescriptor ced{};
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device_, &ced);

    WGPURenderPassColorAttachment ca{};
    ca.view = backbuffer;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue = {clear_color.r, clear_color.g, clear_color.b, 1.0};
    WGPURenderPassDescriptor rpd{};
    rpd.colorAttachmentCount = 1;
    rpd.colorAttachments = &ca;

    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rpd);
    wgpuRenderPassEncoderSetViewport(pass, 0, 0, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, uniform_bg_, 0, nullptr);

    for (const auto& op : ops) {
        int sx = std::max(0, static_cast<int>(std::floor(op.clip_px.x)));
        int sy = std::max(0, static_cast<int>(std::floor(op.clip_px.y)));
        int sx2 = std::min(width_, static_cast<int>(std::ceil(op.clip_px.right())));
        int sy2 = std::min(height_, static_cast<int>(std::ceil(op.clip_px.bottom())));
        if (sx2 <= sx || sy2 <= sy) continue;
        wgpuRenderPassEncoderSetScissorRect(pass, static_cast<uint32_t>(sx), static_cast<uint32_t>(sy),
                                            static_cast<uint32_t>(sx2 - sx), static_cast<uint32_t>(sy2 - sy));
        if (op.kind == DrawOp::Quad && quad_vb_) {
            wgpuRenderPassEncoderSetPipeline(pass, quad_pipeline_);
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, quad_vb_, 0, qverts.size() * sizeof(QuadVertex));
            wgpuRenderPassEncoderDraw(pass, op.vert_count, 1, op.first_vert, 0);
        } else if (tex_vb_) {
            auto it = textures_.find(op.tex_id);
            if (it == textures_.end()) continue;
            wgpuRenderPassEncoderSetPipeline(pass, op.kind == DrawOp::Msdf ? msdf_pipeline_ : tex_pipeline_);
            wgpuRenderPassEncoderSetBindGroup(pass, 1, op.nearest ? it->second.bind_nearest : it->second.bind_linear, 0, nullptr);
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, tex_vb_, 0, tverts.size() * sizeof(TexVertex));
            wgpuRenderPassEncoderDraw(pass, op.vert_count, 1, op.first_vert, 0);
        }
    }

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
    // Browser WebGPU swapchain presents automatically at end of requestAnimationFrame
    return Status::Ok();
}

TextureHandle WebGPUBackend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    if (!device_ || !queue_ || width <= 0 || height <= 0) return {};
    WGPUTextureDescriptor td{};
    td.dimension = WGPUTextureDimension_2D;
    td.size = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;

    GpuTextureEntry entry{};
    entry.width = width;
    entry.height = height;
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
    TextureHandle h{id, entry.view, width, height};
    if (initial_rgba8) {
        update_rgba8_texture(h, 0, 0, width, height, initial_rgba8, width * 4);
    }
    return h;
}

bool WebGPUBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                         const uint8_t* rgba8, int stride_bytes) {
    auto it = textures_.find(tex.id);
    if (it == textures_.end() || !queue_ || !rgba8 || w <= 0 || h <= 0) return false;
    WGPUImageCopyTexture dst{};
    dst.texture = it->second.texture;
    dst.origin = {static_cast<uint32_t>(std::max(0, x)), static_cast<uint32_t>(std::max(0, y)), 0};
    WGPUTextureDataLayout layout{};
    layout.bytesPerRow = static_cast<uint32_t>(stride_bytes > 0 ? stride_bytes : w * 4);
    layout.rowsPerImage = static_cast<uint32_t>(h);
    WGPUExtent3D extent{static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    wgpuQueueWriteTexture(queue_, &dst, rgba8, static_cast<size_t>(layout.bytesPerRow) * h, &layout, &extent);
    return true;
}

void WebGPUBackend::destroy_texture(TextureHandle& tex) {
    auto it = textures_.find(tex.id);
    if (it != textures_.end()) {
        if (it->second.bind_linear)  wgpuBindGroupRelease(it->second.bind_linear);
        if (it->second.bind_nearest) wgpuBindGroupRelease(it->second.bind_nearest);
        if (it->second.view)         wgpuTextureViewRelease(it->second.view);
        if (it->second.texture)      wgpuTextureRelease(it->second.texture);
        textures_.erase(it);
    }
    tex = {};
}

} // namespace pui

#endif // __EMSCRIPTEN__ && PRISMAUI_HAS_WEBGPU
