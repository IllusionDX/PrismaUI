#ifdef _WIN32

#include "d3d11_backend.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace prismaui {

namespace {

using Microsoft::WRL::ComPtr;

struct alignas(16) DrawParamsCB {
    float viewport[4];
    float rect[4];
    float uv_rect[4];
    float bg_color[4];
    float border_color[4];
    float misc[4];            // x=px_range, y=atlas_w, z=thickness/atlas_h, w=alpha_mode(0=straight,2=premul)
    float clip_rect[4];
    float clip_radii[4];
    float outer_clip_rect[4];
    float outer_clip_radii[4];
};

static const char* kShaderSource = R"HLSL(
cbuffer DrawParams : register(b0) {
    float4 uViewport;
    float4 uRect;
    float4 uUvRect;
    float4 uBgColor;
    float4 uBorderColor;
    float4 uMisc;
    float4 uClipRect;
    float4 uClipRadii;
    float4 uOuterClipRect;
    float4 uOuterClipRadii;
};

struct UberVSIn {
    float4 rect         : INST_RECT;
    float4 inner_rect   : INST_INNER;
    float4 bg_start     : INST_BG0;
    float4 bg_end       : INST_BG1;
    float4 border_color : INST_BORDER;
    float4 radii        : INST_RADII;
    float4 params       : INST_PARAMS;
};

struct UberVSOut {
    float4 pos          : SV_Position;
    float2 screenPx     : TEXCOORD0;
    float2 uv           : TEXCOORD1;
    nointerpolation float4 rect         : TEXCOORD2;
    nointerpolation float4 inner_rect   : TEXCOORD3;
    nointerpolation float4 bg_start     : TEXCOORD4;
    nointerpolation float4 bg_end       : TEXCOORD5;
    nointerpolation float4 border_color : TEXCOORD6;
    nointerpolation float4 radii        : TEXCOORD7;
    nointerpolation float4 params       : TEXCOORD8;
};

UberVSOut VSUber(UberVSIn inp, uint vid : SV_VertexID) {
    float2 corner = float2((vid & 1u) ? 1.0 : 0.0, (vid & 2u) ? 1.0 : 0.0);
    float2 px = inp.rect.xy + corner * inp.rect.zw;
    float2 ndc = float2(
        (px.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (px.y / uViewport.y) * 2.0
    );
    UberVSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    o.screenPx = px;
    o.uv = corner;
    o.rect = inp.rect;
    o.inner_rect = inp.inner_rect;
    o.bg_start = inp.bg_start;
    o.bg_end = inp.bg_end;
    o.border_color = inp.border_color;
    o.radii = inp.radii;
    o.params = inp.params;
    return o;
}

float sdRoundedBox4(float2 p, float2 b, float4 r) {
    r.xy = (p.x > 0.0) ? r.xy : r.zw;
    float rad = (p.y > 0.0) ? r.y : r.x;
    rad = min(rad, min(b.x, b.y));
    float2 q = abs(p) - b + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

float ignDither(float2 pixelPos) {
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    float n = frac(magic.z * frac(dot(floor(pixelPos), magic.xy)));
    return (n - 0.5) / 255.0;
}

float singleClipAlpha(float2 screenPx, float4 crect, float4 cradii) {
    float maxR = max(max(cradii.x, cradii.y), max(cradii.z, cradii.w));
    if (maxR <= 0.25) return 1.0;
    float2 halfSize = crect.zw * 0.5;
    float2 center = crect.xy + halfSize;
    float d = sdRoundedBox4(screenPx - center, halfSize, cradii);
    return saturate(0.5 - d / 0.75);
}

float roundedClipAlpha(float2 screenPx) {
    return singleClipAlpha(screenPx, uClipRect, uClipRadii) *
           singleClipAlpha(screenPx, uOuterClipRect, uOuterClipRadii);
}

float4 PSUber(UberVSOut inp) : SV_Target {
    float clipA = roundedClipAlpha(inp.screenPx);
    if (clipA <= 0.001) discard;

    if (inp.params.z > 1.5) {
        // Inset analytical shadow (params.z == 2.0, params.x == spread_px, params.y == blur_px)
        float2 outerHalf = inp.rect.zw * 0.5;
        float2 outerCenter = inp.rect.xy + outerHalf;
        float dOuter = sdRoundedBox4(inp.screenPx - outerCenter, outerHalf, inp.radii);
        float outerMask = saturate(0.5 - dOuter / 0.75);
        if (outerMask <= 0.001) discard;
        float t = 1.0;
        if (inp.inner_rect.z > 0.0 && inp.inner_rect.w > 0.0) {
            float2 cavHalf = inp.inner_rect.zw * 0.5;
            float2 cavCenter = inp.inner_rect.xy + cavHalf;
            float4 cavRadii = max(inp.radii - inp.params.xxxx, float4(0.0, 0.0, 0.0, 0.0));
            float dCav = sdRoundedBox4(inp.screenPx - cavCenter, cavHalf, cavRadii);
            float sigma = max(0.5, inp.params.y * 0.5);
            t = saturate(0.5 + 0.5 * tanh(dCav / (sigma * 1.15)));
        }
        float alpha = inp.bg_start.a * t * outerMask * clipA;
        if (alpha <= 0.001) discard;
        return float4(inp.bg_start.rgb * alpha, alpha);
    }

    if (inp.params.z > 0.5) {
        float2 halfSize = inp.inner_rect.zw * 0.5;
        float2 center = inp.inner_rect.xy + halfSize;
        float d = sdRoundedBox4(inp.screenPx - center, halfSize, inp.radii);
        float sigma = max(0.5, inp.params.y * 0.5);
        float t = saturate(0.5 - 0.5 * tanh(d / (sigma * 1.15)));
        float alpha = inp.bg_start.a * t * clipA;
        if (alpha <= 0.001) discard;
        return float4(inp.bg_start.rgb * alpha, alpha);
    }

    float2 halfSize = inp.rect.zw * 0.5;
    float2 center = inp.rect.xy + halfSize;
    float d = sdRoundedBox4(inp.screenPx - center, halfSize, inp.radii);

    float aa = 0.75;
    float outerAlpha = saturate(0.5 - d / aa) * clipA;
    if (outerAlpha <= 0.001) discard;

    float4 fill = inp.bg_start;
    if (inp.params.w > 2.5) {
        float cellPx = max(1.0, inp.params.y);
        float2 cell = floor(((inp.screenPx - inp.rect.xy) + inp.inner_rect.xy) / cellPx);
        float s = cell.x + cell.y;
        float parity = s - 2.0 * floor(s * 0.5);
        fill = (parity < 0.5) ? inp.bg_start : inp.bg_end;
    } else if (inp.params.w > 0.5) {
        float gt = (inp.params.w < 1.5) ? inp.uv.y : inp.uv.x;
        fill = lerp(inp.bg_start, inp.bg_end, gt);
        fill.rgb = saturate(fill.rgb + ignDither(inp.pos.xy));
    }

    float bw = inp.params.x;
    float4 col = fill;
    if (bw > 0.0 && inp.border_color.a > 0.001) {
        float innerMask = saturate(0.5 - (d + bw) / aa);
        float4 pBorder = float4(inp.border_color.rgb * inp.border_color.a, inp.border_color.a);
        float4 pFill   = float4(fill.rgb * fill.a, fill.a);
        float4 pMix    = lerp(pBorder, pFill, innerMask);
        return pMix * outerAlpha;
    }
    float outA = col.a * outerAlpha;
    return float4(col.rgb * outA, outA);
}

struct TexVSIn {
    float4 rect   : TEX_RECT;
    float4 uvRect : TEX_UV;
    float4 tint   : TEX_TINT;
    float4 params : TEX_PARAMS;
};

struct TexVSOut {
    float4 pos   : SV_Position;
    float2 uv    : TEXCOORD0;
    nointerpolation float4 tint   : TEXCOORD1;
    nointerpolation float4 params : TEXCOORD2;
};

TexVSOut VSTexInst(TexVSIn inp, uint vid : SV_VertexID) {
    float2 corner = float2((vid & 1u) ? 1.0 : 0.0, (vid & 2u) ? 1.0 : 0.0);
    float2 px = inp.rect.xy + corner * inp.rect.zw;
    float2 ndc = float2(
        (px.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (px.y / uViewport.y) * 2.0
    );
    TexVSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    o.uv = lerp(inp.uvRect.xy, inp.uvRect.zw, corner);
    o.tint = inp.tint;
    o.params = inp.params;
    return o;
}

Texture2D gTex : register(t0);
SamplerState gSamp : register(s0);

float4 PSTexInst(TexVSOut inp) : SV_Target {
    float clipA = roundedClipAlpha(inp.pos.xy);
    if (clipA <= 0.001) discard;
    float4 texel = gTex.Sample(gSamp, inp.uv);
    if (inp.params.w > 2.5) {
        float a = texel.r * inp.tint.a * clipA;
        if (a <= 0.001) discard;
        return float4(inp.tint.rgb * a, a);
    }
    if (inp.params.w > 1.5) {
        float s = inp.tint.a * clipA;
        float4 outC = float4(texel.rgb * inp.tint.rgb * s, texel.a * s);
        if (outC.a <= 0.001 && dot(outC.rgb, outC.rgb) <= 0.00001) discard;
        return outC;
    }
    float4 t = texel * inp.tint;
    float a = t.a * clipA;
    if (a <= 0.001) discard;
    return float4(t.rgb * a, a);
}

float median3(float r, float g, float b) {
    return max(min(r, g), min(max(r, g), b));
}

float4 PSMsdfInst(TexVSOut inp) : SV_Target {
    float clipA = roundedClipAlpha(inp.pos.xy);
    if (clipA <= 0.001) discard;
    float3 msd = gTex.Sample(gSamp, inp.uv).rgb;
    float sd = median3(msd.r, msd.g, msd.b);
    float2 unitRange = float2(inp.params.x, inp.params.x) / max(float2(inp.params.y, inp.params.z), float2(1.0, 1.0));
    float2 screenTexSize = float2(1.0, 1.0) / max(fwidth(inp.uv), float2(1e-5, 1e-5));
    float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
    float alpha = saturate(screenPxRange * (sd - 0.5) + 0.5) * inp.tint.a * clipA;
    if (alpha <= 0.001) discard;
    return float4(inp.tint.rgb * alpha, alpha);
}

struct MeshVSIn {
    float2 pos   : MESH_POS;
    float4 color : MESH_COLOR;
};

struct MeshVSOut {
    float4 pos      : SV_Position;
    float2 screenPx : TEXCOORD0;
    float4 color    : TEXCOORD1;
};

MeshVSOut VSMesh(MeshVSIn inp) {
    float2 ndc = float2(
        (inp.pos.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (inp.pos.y / uViewport.y) * 2.0
    );
    MeshVSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    o.screenPx = inp.pos;
    o.color = inp.color;
    return o;
}

float4 PSMesh(MeshVSOut inp) : SV_Target {
    float clipA = roundedClipAlpha(inp.screenPx);
    float a = inp.color.a * clipA;
    if (a <= 0.001) discard;
    return float4(inp.color.rgb * a, a);
}

struct VSOut {
    float4 pos   : SV_Position;
    float2 local : TEXCOORD0;
    float2 uv    : TEXCOORD1;
};

VSOut VSMain(uint vid : SV_VertexID) {
    float2 corner = float2((vid & 1u) ? 1.0 : 0.0, (vid & 2u) ? 1.0 : 0.0);
    float2 px = uRect.xy + corner * uRect.zw;
    float2 ndc = float2(
        (px.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (px.y / uViewport.y) * 2.0
    );
    VSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    o.local = corner * uRect.zw;
    o.uv = lerp(uUvRect.xy, uUvRect.zw, corner);
    return o;
}

float4 PSTexture(VSOut inp) : SV_Target {
    float clipA = roundedClipAlpha(inp.pos.xy);
    if (clipA <= 0.001) discard;
    float4 texel = gTex.Sample(gSamp, inp.uv);
    if (uMisc.w > 2.5) {
        float a = texel.r * uBgColor.a * clipA;
        if (a <= 0.001) discard;
        return float4(uBgColor.rgb * a, a);
    }
    if (uMisc.w > 1.5) {
        float s = uBgColor.a * clipA;
        return float4(texel.rgb * uBgColor.rgb * s, texel.a * s);
    }
    float4 t = texel * uBgColor;
    float a = t.a * clipA;
    return float4(t.rgb * a, a);
}

float4 PSLine(VSOut inp) : SV_Target {
    float clipA = roundedClipAlpha(inp.pos.xy);
    if (clipA <= 0.001) discard;
    float2 a = uUvRect.xy;
    float2 b = uUvRect.zw;
    float2 p = inp.pos.xy;
    float2 ab = b - a;
    float len2 = max(dot(ab, ab), 1e-5);
    float t = saturate(dot(p - a, ab) / len2);
    float dist = length(p - (a + ab * t));
    float halfT = max(0.5, uMisc.z * 0.5);
    float cov = saturate(halfT + 0.5 - dist) * uBgColor.a * clipA;
    if (cov <= 0.001) discard;
    return float4(uBgColor.rgb * cov, cov);
}
)HLSL";

inline bool rect_equal(const D3D11_RECT& a, const D3D11_RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

inline bool frect_equal(const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

inline bool corners_equal(const Corners& a, const Corners& b) {
    return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
}

} // namespace

D3D11Backend::~D3D11Backend() {
    if (frame_latency_waitable_) {
        CloseHandle(frame_latency_waitable_);
        frame_latency_waitable_ = nullptr;
    }
    layer_pool_.clear();
    destroy_texture(cpu_upload_tex_);
    rtv_.Reset();
    swap_chain_.Reset();
    shared_.reset();
}

bool D3D11Backend::initialize(HWND hwnd, int phys_w, int phys_h,
                              std::shared_ptr<SharedGpuDevice> shared_dev) {
    hwnd_ = hwnd;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);

    if (auto existing = std::dynamic_pointer_cast<SharedD3D11State>(shared_dev);
        existing && existing->device && existing->context) {
        shared_ = std::move(existing);
        device_ = shared_->device;
        context_ = shared_->context;
    } else {
        const D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };
        D3D_FEATURE_LEVEL achieved{};
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

        HRESULT hr_dev = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
            &device_, &achieved, &context_);
        if (FAILED(hr_dev)) return false;

        shared_ = std::make_shared<SharedD3D11State>();
        shared_->device = device_;
        shared_->context = context_;
        shared_->feature_level = achieved;
    }
    HRESULT hr = S_OK;

    ComPtr<IDXGIDevice1> dxgi_dev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_.As(&dxgi_dev)) ||
        FAILED(dxgi_dev->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        return false;
    }
    // Keep GPU command queue at 1 frame max latency so fast wheel zoom and stylus input never rubber-band.
    dxgi_dev->SetMaximumFrameLatency(1);

    DXGI_SWAP_CHAIN_DESC1 sc_desc{};
    sc_desc.Width = static_cast<UINT>(width_);
    sc_desc.Height = static_cast<UINT>(height_);
    sc_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sc_desc.SampleDesc.Count = 1;
    sc_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc_desc.BufferCount = 2;
    sc_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sc_desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    sc_desc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    swap_chain_flags_ = sc_desc.Flags;
    hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sc_desc, nullptr, nullptr, &swap_chain_);
    if (FAILED(hr)) {
        sc_desc.Flags = 0;
        swap_chain_flags_ = 0;
        hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sc_desc, nullptr, nullptr, &swap_chain_);
        if (FAILED(hr)) {
            sc_desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sc_desc, nullptr, nullptr, &swap_chain_);
            if (FAILED(hr)) return false;
        }
    }

    if ((swap_chain_flags_ & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0) {
        ComPtr<IDXGISwapChain2> sc2;
        if (SUCCEEDED(swap_chain_.As(&sc2)) && sc2) {
            sc2->SetMaximumFrameLatency(1);
            frame_latency_waitable_ = sc2->GetFrameLatencyWaitableObject();
            if (frame_latency_waitable_) {
                // Consume the initial signal so post-Present waits synchronize tightly to scanout.
                WaitForSingleObjectEx(frame_latency_waitable_, 0, FALSE);
            }
        }
    }

    factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    if (!create_render_target()) return false;
    if (!create_pipelines()) return false;
    if (!ensure_instance_capacity(512)) return false;
    if (!ensure_tex_instance_capacity(512)) return false;
    if (!ensure_mesh_vertex_capacity(1024)) return false;
    return true;
}

bool D3D11Backend::create_render_target() {
    rtv_.Reset();
    ComPtr<ID3D11Texture2D> backbuffer;
    if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&backbuffer)))) return false;
    return SUCCEEDED(device_->CreateRenderTargetView(backbuffer.Get(), nullptr, &rtv_));
}

bool D3D11Backend::ensure_layer_target(size_t idx) {
    if (!device_) return false;
    while (layer_pool_.size() <= idx) {
        layer_pool_.push_back({});
    }
    LayerTarget& lt = layer_pool_[idx];
    if (lt.tex && lt.rtv && lt.srv && lt.width == width_ && lt.height == height_) {
        return true;
    }
    lt = {};
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(width_);
    td.Height = static_cast<UINT>(height_);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(device_->CreateTexture2D(&td, nullptr, &lt.tex)) ||
        FAILED(device_->CreateRenderTargetView(lt.tex.Get(), nullptr, &lt.rtv)) ||
        FAILED(device_->CreateShaderResourceView(lt.tex.Get(), nullptr, &lt.srv))) {
        lt = {};
        return false;
    }
    lt.width = width_;
    lt.height = height_;
    return true;
}

bool D3D11Backend::create_pipelines() {
    auto compile = [](const char* entry, const char* target, ComPtr<ID3DBlob>& blob) -> bool {
        ComPtr<ID3DBlob> err;
        HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), "prismaui.hlsl",
                                nullptr, nullptr, entry, target,
                                D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &err);
        return SUCCEEDED(hr);
    };

    ComPtr<ID3DBlob> vs_uber, ps_uber, vs_tex_inst, ps_tex_inst, ps_msdf_inst, vs_mesh, ps_mesh, vs_quad, ps_tex, ps_line;
    if (!compile("VSUber", "vs_4_0", vs_uber) ||
        !compile("PSUber", "ps_4_0", ps_uber) ||
        !compile("VSTexInst", "vs_4_0", vs_tex_inst) ||
        !compile("PSTexInst", "ps_4_0", ps_tex_inst) ||
        !compile("PSMsdfInst", "ps_4_0", ps_msdf_inst) ||
        !compile("VSMesh", "vs_4_0", vs_mesh) ||
        !compile("PSMesh", "ps_4_0", ps_mesh) ||
        !compile("VSMain", "vs_4_0", vs_quad) ||
        !compile("PSTexture", "ps_4_0", ps_tex) ||
        !compile("PSLine", "ps_4_0", ps_line)) {
        return false;
    }

    if (FAILED(device_->CreateVertexShader(vs_uber->GetBufferPointer(), vs_uber->GetBufferSize(), nullptr, &uber_vs_)) ||
        FAILED(device_->CreatePixelShader(ps_uber->GetBufferPointer(), ps_uber->GetBufferSize(), nullptr, &uber_ps_)) ||
        FAILED(device_->CreateVertexShader(vs_tex_inst->GetBufferPointer(), vs_tex_inst->GetBufferSize(), nullptr, &tex_inst_vs_)) ||
        FAILED(device_->CreatePixelShader(ps_tex_inst->GetBufferPointer(), ps_tex_inst->GetBufferSize(), nullptr, &tex_inst_ps_)) ||
        FAILED(device_->CreatePixelShader(ps_msdf_inst->GetBufferPointer(), ps_msdf_inst->GetBufferSize(), nullptr, &msdf_inst_ps_)) ||
        FAILED(device_->CreateVertexShader(vs_mesh->GetBufferPointer(), vs_mesh->GetBufferSize(), nullptr, &mesh_vs_)) ||
        FAILED(device_->CreatePixelShader(ps_mesh->GetBufferPointer(), ps_mesh->GetBufferSize(), nullptr, &mesh_ps_)) ||
        FAILED(device_->CreateVertexShader(vs_quad->GetBufferPointer(), vs_quad->GetBufferSize(), nullptr, &quad_vs_)) ||
        FAILED(device_->CreatePixelShader(ps_tex->GetBufferPointer(), ps_tex->GetBufferSize(), nullptr, &tex_ps_)) ||
        FAILED(device_->CreatePixelShader(ps_line->GetBufferPointer(), ps_line->GetBufferSize(), nullptr, &line_ps_))) {
        return false;
    }

    const D3D11_INPUT_ELEMENT_DESC layout_desc[] = {
        {"INST_RECT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, rect),         D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INST_INNER",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, inner_rect),   D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INST_BG",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, bg_start),     D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INST_BG",     1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, bg_end),       D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INST_BORDER", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, border_color), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INST_RADII",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, radii),        D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INST_PARAMS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(QuadInstance, params),       D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    if (FAILED(device_->CreateInputLayout(layout_desc, static_cast<UINT>(std::size(layout_desc)),
                                          vs_uber->GetBufferPointer(), vs_uber->GetBufferSize(),
                                          &uber_layout_))) {
        return false;
    }

    const D3D11_INPUT_ELEMENT_DESC tex_layout_desc[] = {
        {"TEX_RECT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(TexInstance, rect),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEX_UV",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(TexInstance, uv_rect), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEX_TINT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(TexInstance, tint),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEX_PARAMS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(TexInstance, params),  D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    if (FAILED(device_->CreateInputLayout(tex_layout_desc, static_cast<UINT>(std::size(tex_layout_desc)),
                                          vs_tex_inst->GetBufferPointer(), vs_tex_inst->GetBufferSize(),
                                          &tex_inst_layout_))) {
        return false;
    }

    const D3D11_INPUT_ELEMENT_DESC mesh_layout_desc[] = {
        {"MESH_POS",   0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(MeshVertex, pos),   D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"MESH_COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(MeshVertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device_->CreateInputLayout(mesh_layout_desc, static_cast<UINT>(std::size(mesh_layout_desc)),
                                          vs_mesh->GetBufferPointer(), vs_mesh->GetBufferSize(),
                                          &mesh_layout_))) {
        return false;
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(DrawParamsCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&cbd, nullptr, &cb_params_))) return false;

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device_->CreateBlendState(&bd, &blend_state_))) return false;

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = TRUE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(device_->CreateRasterizerState(&rd, &raster_state_))) return false;

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(device_->CreateSamplerState(&sd, &linear_sampler_))) return false;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (FAILED(device_->CreateSamplerState(&sd, &point_sampler_))) return false;

    return true;
}

bool D3D11Backend::ensure_instance_capacity(size_t count) {
    if (count <= instance_capacity_) return true;
    size_t cap = std::max<size_t>(512, instance_capacity_ * 2);
    while (cap < count) cap *= 2;
    instance_vb_.Reset();

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(cap * sizeof(QuadInstance));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &instance_vb_))) return false;
    instance_capacity_ = cap;
    return true;
}

bool D3D11Backend::ensure_tex_instance_capacity(size_t count) {
    if (count <= tex_instance_capacity_) return true;
    size_t cap = std::max<size_t>(512, tex_instance_capacity_ * 2);
    while (cap < count) cap *= 2;
    tex_instance_vb_.Reset();

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(cap * sizeof(TexInstance));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &tex_instance_vb_))) return false;
    tex_instance_capacity_ = cap;
    return true;
}

bool D3D11Backend::ensure_mesh_vertex_capacity(size_t count) {
    if (count <= mesh_vertex_capacity_) return true;
    size_t cap = std::max<size_t>(1024, mesh_vertex_capacity_ * 2);
    while (cap < count) cap *= 2;
    mesh_vb_.Reset();

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(cap * sizeof(MeshVertex));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &mesh_vb_))) return false;
    mesh_vertex_capacity_ = cap;
    return true;
}

void D3D11Backend::resize(int phys_w, int phys_h) {
    int nw = std::max(1, phys_w);
    int nh = std::max(1, phys_h);
    if (nw == width_ && nh == height_) return;
    width_ = nw;
    height_ = nh;
    if (!swap_chain_) return;

    context_->OMSetRenderTargets(0, nullptr, nullptr);
    rtv_.Reset();
    layer_pool_.clear();
    HRESULT hr = swap_chain_->ResizeBuffers(0, static_cast<UINT>(width_), static_cast<UINT>(height_),
                                            DXGI_FORMAT_UNKNOWN, swap_chain_flags_);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        device_lost_ = true;
        return;
    }
    if (SUCCEEDED(hr)) {
        create_render_target();
    }
}

void D3D11Backend::bind_ui_state(ID3D11RenderTargetView* active_rtv) {
    ID3D11RenderTargetView* rtvs[] = {active_rtv};
    context_->OMSetRenderTargets(1, rtvs, nullptr);
    context_->OMSetDepthStencilState(nullptr, 0);
    context_->GSSetShader(nullptr, nullptr, 0);
    context_->HSSetShader(nullptr, nullptr, 0);
    context_->DSSetShader(nullptr, nullptr, 0);

    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
    context_->RSSetViewports(1, &vp);
    context_->RSSetState(raster_state_.Get());

    float blend_factor[4] = {0, 0, 0, 0};
    context_->OMSetBlendState(blend_state_.Get(), blend_factor, 0xFFFFFFFFu);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    ID3D11Buffer* cbs[] = {cb_params_.Get()};
    context_->VSSetConstantBuffers(0, 1, cbs);
    context_->PSSetConstantBuffers(0, 1, cbs);
}

void D3D11Backend::flush_quad_batch(const ClipStatePx& cs) {
    if (quad_batch_.empty()) return;
    if (!ensure_instance_capacity(quad_batch_.size())) {
        quad_batch_.clear();
        return;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(instance_vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, quad_batch_.data(), quad_batch_.size() * sizeof(QuadInstance));
        context_->Unmap(instance_vb_.Get(), 0);
    }

    DrawParamsCB cb{};
    cb.viewport[0] = static_cast<float>(width_);
    cb.viewport[1] = static_cast<float>(height_);
    cb.clip_rect[0] = cs.r0_rect.x; cb.clip_rect[1] = cs.r0_rect.y;
    cb.clip_rect[2] = cs.r0_rect.w; cb.clip_rect[3] = cs.r0_rect.h;
    cb.clip_radii[0] = cs.r0_radii.tr; cb.clip_radii[1] = cs.r0_radii.br;
    cb.clip_radii[2] = cs.r0_radii.tl; cb.clip_radii[3] = cs.r0_radii.bl;
    cb.outer_clip_rect[0] = cs.r1_rect.x; cb.outer_clip_rect[1] = cs.r1_rect.y;
    cb.outer_clip_rect[2] = cs.r1_rect.w; cb.outer_clip_rect[3] = cs.r1_rect.h;
    cb.outer_clip_radii[0] = cs.r1_radii.tr; cb.outer_clip_radii[1] = cs.r1_radii.br;
    cb.outer_clip_radii[2] = cs.r1_radii.tl; cb.outer_clip_radii[3] = cs.r1_radii.bl;
    if (SUCCEEDED(context_->Map(cb_params_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        context_->Unmap(cb_params_.Get(), 0);
    }

    UINT stride = sizeof(QuadInstance);
    UINT offset = 0;
    ID3D11Buffer* vbs[] = {instance_vb_.Get()};
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context_->RSSetScissorRects(1, &cs.scissor);
    context_->IASetInputLayout(uber_layout_.Get());
    context_->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
    context_->VSSetShader(uber_vs_.Get(), nullptr, 0);
    context_->PSSetShader(uber_ps_.Get(), nullptr, 0);

    context_->DrawInstanced(4, static_cast<UINT>(quad_batch_.size()), 0, 0);
    ++last_draw_calls_;
    quad_batch_.clear();
}

void D3D11Backend::flush_tex_batch(const ClipStatePx& cs, ID3D11ShaderResourceView* srv, bool nearest, bool is_msdf) {
    if (tex_batch_.empty() || !srv) {
        tex_batch_.clear();
        return;
    }
    if (!ensure_tex_instance_capacity(tex_batch_.size())) {
        tex_batch_.clear();
        return;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(tex_instance_vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, tex_batch_.data(), tex_batch_.size() * sizeof(TexInstance));
        context_->Unmap(tex_instance_vb_.Get(), 0);
    }

    DrawParamsCB cb{};
    cb.viewport[0] = static_cast<float>(width_);
    cb.viewport[1] = static_cast<float>(height_);
    cb.clip_rect[0] = cs.r0_rect.x; cb.clip_rect[1] = cs.r0_rect.y;
    cb.clip_rect[2] = cs.r0_rect.w; cb.clip_rect[3] = cs.r0_rect.h;
    cb.clip_radii[0] = cs.r0_radii.tr; cb.clip_radii[1] = cs.r0_radii.br;
    cb.clip_radii[2] = cs.r0_radii.tl; cb.clip_radii[3] = cs.r0_radii.bl;
    cb.outer_clip_rect[0] = cs.r1_rect.x; cb.outer_clip_rect[1] = cs.r1_rect.y;
    cb.outer_clip_rect[2] = cs.r1_rect.w; cb.outer_clip_rect[3] = cs.r1_rect.h;
    cb.outer_clip_radii[0] = cs.r1_radii.tr; cb.outer_clip_radii[1] = cs.r1_radii.br;
    cb.outer_clip_radii[2] = cs.r1_radii.tl; cb.outer_clip_radii[3] = cs.r1_radii.bl;
    if (SUCCEEDED(context_->Map(cb_params_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        context_->Unmap(cb_params_.Get(), 0);
    }

    UINT stride = sizeof(TexInstance);
    UINT offset = 0;
    ID3D11Buffer* vbs[] = {tex_instance_vb_.Get()};
    ID3D11ShaderResourceView* srvs[] = {srv};
    ID3D11SamplerState* samps[] = {(nearest && !is_msdf) ? point_sampler_.Get() : linear_sampler_.Get()};

    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context_->RSSetScissorRects(1, &cs.scissor);
    context_->IASetInputLayout(tex_inst_layout_.Get());
    context_->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
    context_->VSSetShader(tex_inst_vs_.Get(), nullptr, 0);
    context_->PSSetShader(is_msdf ? msdf_inst_ps_.Get() : tex_inst_ps_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, srvs);
    context_->PSSetSamplers(0, 1, samps);

    context_->DrawInstanced(4, static_cast<UINT>(tex_batch_.size()), 0, 0);
    ++last_draw_calls_;

    ID3D11ShaderResourceView* null_srv[] = {nullptr};
    context_->PSSetShaderResources(0, 1, null_srv);
    tex_batch_.clear();
}

void D3D11Backend::flush_mesh_batch(const ClipStatePx& cs) {
    if (mesh_batch_.empty()) return;
    if (!ensure_mesh_vertex_capacity(mesh_batch_.size())) {
        mesh_batch_.clear();
        return;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(mesh_vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, mesh_batch_.data(), mesh_batch_.size() * sizeof(MeshVertex));
        context_->Unmap(mesh_vb_.Get(), 0);
    }

    DrawParamsCB cb{};
    cb.viewport[0] = static_cast<float>(width_);
    cb.viewport[1] = static_cast<float>(height_);
    cb.clip_rect[0] = cs.r0_rect.x; cb.clip_rect[1] = cs.r0_rect.y;
    cb.clip_rect[2] = cs.r0_rect.w; cb.clip_rect[3] = cs.r0_rect.h;
    cb.clip_radii[0] = cs.r0_radii.tr; cb.clip_radii[1] = cs.r0_radii.br;
    cb.clip_radii[2] = cs.r0_radii.tl; cb.clip_radii[3] = cs.r0_radii.bl;
    cb.outer_clip_rect[0] = cs.r1_rect.x; cb.outer_clip_rect[1] = cs.r1_rect.y;
    cb.outer_clip_rect[2] = cs.r1_rect.w; cb.outer_clip_rect[3] = cs.r1_rect.h;
    cb.outer_clip_radii[0] = cs.r1_radii.tr; cb.outer_clip_radii[1] = cs.r1_radii.br;
    cb.outer_clip_radii[2] = cs.r1_radii.tl; cb.outer_clip_radii[3] = cs.r1_radii.bl;
    if (SUCCEEDED(context_->Map(cb_params_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        context_->Unmap(cb_params_.Get(), 0);
    }

    UINT stride = sizeof(MeshVertex);
    UINT offset = 0;
    ID3D11Buffer* vbs[] = {mesh_vb_.Get()};
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->RSSetScissorRects(1, &cs.scissor);
    context_->IASetInputLayout(mesh_layout_.Get());
    context_->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
    context_->VSSetShader(mesh_vs_.Get(), nullptr, 0);
    context_->PSSetShader(mesh_ps_.Get(), nullptr, 0);

    context_->Draw(static_cast<UINT>(mesh_batch_.size()), 0);
    ++last_draw_calls_;
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    mesh_batch_.clear();
}

void D3D11Backend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    if (!rtv_ || !context_ || device_lost_) return;
    if (occluded_ && swap_chain_) {
        HRESULT test_hr = swap_chain_->Present(0, DXGI_PRESENT_TEST);
        if (test_hr == DXGI_STATUS_OCCLUDED) {
            Sleep(16);
            return;
        }
        occluded_ = false;
    }
    if (frame_latency_waitable_) {
        WaitForSingleObjectEx(frame_latency_waitable_, 50, FALSE);
    }

    for (const auto& pre_cb : scene.pre_pass_callbacks()) {
        if (pre_cb) pre_cb(*this);
    }

    last_draw_calls_ = 0;
    float ca = clear_color.a > 0.0f ? clear_color.a : 1.0f;
    const float clear_rgba[4] = {clear_color.r * ca, clear_color.g * ca, clear_color.b * ca, ca};
    context_->ClearRenderTargetView(rtv_.Get(), clear_rgba);
    ID3D11RenderTargetView* current_rtv = rtv_.Get();
    bind_ui_state(current_rtv);

    auto update_cb = [&](const DrawParamsCB& cb) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context_->Map(cb_params_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &cb, sizeof(cb));
            context_->Unmap(cb_params_.Get(), 0);
        }
    };

    auto clip_equal = [](const ClipStatePx& a, const ClipStatePx& b) {
        return rect_equal(a.scissor, b.scissor) &&
               frect_equal(a.r0_rect, b.r0_rect) && corners_equal(a.r0_radii, b.r0_radii) &&
               frect_equal(a.r1_rect, b.r1_rect) && corners_equal(a.r1_radii, b.r1_radii);
    };

    quad_batch_.clear();
    tex_batch_.clear();
    mesh_batch_.clear();
    ClipStatePx batch_cs{};
    ClipStatePx tex_cs{};
    ClipStatePx mesh_cs{};
    ID3D11ShaderResourceView* tex_srv = nullptr;
    bool tex_nearest = false;
    bool tex_is_msdf = false;
    active_layers_scratch_.clear();
    auto& active_layers = active_layers_scratch_;

    auto flush_all = [&]() {
        flush_quad_batch(batch_cs);
        flush_tex_batch(tex_cs, tex_srv, tex_nearest, tex_is_msdf);
        flush_mesh_batch(mesh_cs);
    };

    const auto& scene_clips = scene.clips();
    scaled_clips_.resize(scene_clips.size());
    for (size_t i = 0; i < scene_clips.size(); ++i) {
        const SceneClip& sc = scene_clips[i];
        Rect cmd_clip_px{
            sc.scissor.x * dpi_scale, sc.scissor.y * dpi_scale,
            sc.scissor.w * dpi_scale, sc.scissor.h * dpi_scale
        };
        ClipStatePx& cs = scaled_clips_[i];
        cs.scissor = {
            std::max<LONG>(0L, static_cast<LONG>(std::floor(cmd_clip_px.x))),
            std::max<LONG>(0L, static_cast<LONG>(std::floor(cmd_clip_px.y))),
            std::min<LONG>(static_cast<LONG>(width_), static_cast<LONG>(std::ceil(cmd_clip_px.right()))),
            std::min<LONG>(static_cast<LONG>(height_), static_cast<LONG>(std::ceil(cmd_clip_px.bottom())))
        };
        cs.r0_rect = {sc.clip_rect.x * dpi_scale, sc.clip_rect.y * dpi_scale,
                      sc.clip_rect.w * dpi_scale, sc.clip_rect.h * dpi_scale};
        cs.r0_radii = {sc.clip_radii.tl * dpi_scale, sc.clip_radii.tr * dpi_scale,
                       sc.clip_radii.br * dpi_scale, sc.clip_radii.bl * dpi_scale};
        cs.r1_rect = {sc.outer_clip_rect.x * dpi_scale, sc.outer_clip_rect.y * dpi_scale,
                      sc.outer_clip_rect.w * dpi_scale, sc.outer_clip_rect.h * dpi_scale};
        cs.r1_radii = {sc.outer_clip_radii.tl * dpi_scale, sc.outer_clip_radii.tr * dpi_scale,
                       sc.outer_clip_radii.br * dpi_scale, sc.outer_clip_radii.bl * dpi_scale};
    }

    const auto& raw_cmds = scene.commands();
    const auto& scene_mesh = scene.mesh_vertices();
    scene.build_coalesced_indices(cmd_order_, coalesce_scratch_);

    for (uint32_t cmd_idx : cmd_order_) {
        const SceneCommand& cmd = raw_cmds[cmd_idx];
        const ClipStatePx& cs = scaled_clips_[cmd.clip_id];

        if (cmd.kind == PrimitiveKind::PushLayer) {
            flush_all();
            const size_t slot = active_layers.size();
            if (ensure_layer_target(slot)) {
                ID3D11ShaderResourceView* null_srv[] = {nullptr};
                context_->PSSetShaderResources(0, 1, null_srv);
                current_rtv = layer_pool_[slot].rtv.Get();
                const float zero_rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                context_->ClearRenderTargetView(current_rtv, zero_rgba);
                bind_ui_state(current_rtv);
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
                current_rtv = rtv_.Get();
                for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
                    if (it->valid) {
                        current_rtv = layer_pool_[it->pool_index].rtv.Get();
                        break;
                    }
                }
                bind_ui_state(current_rtv);
                if (popped.opacity > 0.0f &&
                    popped.parent_clip.scissor.right > popped.parent_clip.scissor.left &&
                    popped.parent_clip.scissor.bottom > popped.parent_clip.scissor.top) {
                    TexInstance inst{};
                    inst.rect[0] = 0.0f; inst.rect[1] = 0.0f;
                    inst.rect[2] = static_cast<float>(width_); inst.rect[3] = static_cast<float>(height_);
                    inst.uv_rect[0] = 0.0f; inst.uv_rect[1] = 0.0f;
                    inst.uv_rect[2] = 1.0f; inst.uv_rect[3] = 1.0f;
                    inst.tint[0] = 1.0f; inst.tint[1] = 1.0f; inst.tint[2] = 1.0f; inst.tint[3] = popped.opacity;
                    inst.params[3] = 2.0f; // Premultiplied
                    tex_batch_.push_back(inst);
                    flush_tex_batch(popped.parent_clip, layer_pool_[popped.pool_index].srv.Get(), true, false);
                }
            }
            continue;
        }

        if (cs.scissor.right <= cs.scissor.left || cs.scissor.bottom <= cs.scissor.top) continue;

        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            if (!tex_batch_.empty()) flush_tex_batch(tex_cs, tex_srv, tex_nearest, tex_is_msdf);
            if (!mesh_batch_.empty()) flush_mesh_batch(mesh_cs);
            if (!quad_batch_.empty() && !clip_equal(batch_cs, cs)) {
                flush_quad_batch(batch_cs);
            }
            batch_cs = cs;

            if (cmd.kind == PrimitiveKind::Shadow) {
                const auto& sp = scene.shadow(cmd);
                float blur_px = std::max(0.0f, sp.shadow.blur * dpi_scale);
                float spread_px = sp.shadow.spread * dpi_scale;
                QuadInstance inst{};
                inst.bg_start[0] = sp.shadow.color.r;
                inst.bg_start[1] = sp.shadow.color.g;
                inst.bg_start[2] = sp.shadow.color.b;
                inst.bg_start[3] = sp.shadow.color.a;
                if (sp.shadow.inset) {
                    inst.rect[0] = sp.bounds.x * dpi_scale;
                    inst.rect[1] = sp.bounds.y * dpi_scale;
                    inst.rect[2] = sp.bounds.w * dpi_scale;
                    inst.rect[3] = sp.bounds.h * dpi_scale;
                    inst.inner_rect[0] = (sp.bounds.x + sp.shadow.offset.x) * dpi_scale + spread_px;
                    inst.inner_rect[1] = (sp.bounds.y + sp.shadow.offset.y) * dpi_scale + spread_px;
                    inst.inner_rect[2] = std::max(0.0f, sp.bounds.w * dpi_scale - spread_px * 2.0f);
                    inst.inner_rect[3] = std::max(0.0f, sp.bounds.h * dpi_scale - spread_px * 2.0f);
                    inst.radii[0] = std::max(0.0f, sp.corner_radii.tr * dpi_scale);
                    inst.radii[1] = std::max(0.0f, sp.corner_radii.br * dpi_scale);
                    inst.radii[2] = std::max(0.0f, sp.corner_radii.tl * dpi_scale);
                    inst.radii[3] = std::max(0.0f, sp.corner_radii.bl * dpi_scale);
                    inst.params[0] = spread_px;
                    inst.params[1] = blur_px;
                    inst.params[2] = 2.0f;
                } else {
                    float pad = blur_px * 2.0f + 2.0f;
                    float bx = (sp.bounds.x + sp.shadow.offset.x) * dpi_scale - spread_px;
                    float by = (sp.bounds.y + sp.shadow.offset.y) * dpi_scale - spread_px;
                    float bw = std::max(1.0f, sp.bounds.w * dpi_scale + spread_px * 2.0f);
                    float bh = std::max(1.0f, sp.bounds.h * dpi_scale + spread_px * 2.0f);
                    inst.rect[0] = bx - pad; inst.rect[1] = by - pad;
                    inst.rect[2] = bw + pad * 2.0f; inst.rect[3] = bh + pad * 2.0f;
                    inst.inner_rect[0] = bx; inst.inner_rect[1] = by;
                    inst.inner_rect[2] = bw; inst.inner_rect[3] = bh;
                    inst.radii[0] = std::max(0.0f, sp.corner_radii.tr * dpi_scale + spread_px);
                    inst.radii[1] = std::max(0.0f, sp.corner_radii.br * dpi_scale + spread_px);
                    inst.radii[2] = std::max(0.0f, sp.corner_radii.tl * dpi_scale + spread_px);
                    inst.radii[3] = std::max(0.0f, sp.corner_radii.bl * dpi_scale + spread_px);
                    inst.params[1] = blur_px;
                    inst.params[2] = 1.0f;
                }
                quad_batch_.push_back(inst);
            } else {
                const auto& q = scene.quad(cmd);
                float x0 = q.bounds.x * dpi_scale;
                float y0 = q.bounds.y * dpi_scale;
                float x1 = q.bounds.right() * dpi_scale;
                float y1 = q.bounds.bottom() * dpi_scale;
                if (q.snap_to_pixel) {
                    x0 = std::round(x0); y0 = std::round(y0);
                    x1 = std::round(x1); y1 = std::round(y1);
                }
                float w = std::max(0.0f, x1 - x0);
                float h = std::max(0.0f, y1 - y0);
                if (w <= 0.0f || h <= 0.0f) continue;

                float bw = q.border_width * dpi_scale;
                if (q.snap_to_pixel && bw > 0.0f) bw = std::max(1.0f, std::round(bw));

                QuadInstance inst{};
                inst.rect[0] = x0; inst.rect[1] = y0; inst.rect[2] = w; inst.rect[3] = h;
                inst.bg_start[0] = q.background.r; inst.bg_start[1] = q.background.g;
                inst.bg_start[2] = q.background.b; inst.bg_start[3] = q.background.a;
                inst.bg_end[0] = q.background_end.r; inst.bg_end[1] = q.background_end.g;
                inst.bg_end[2] = q.background_end.b; inst.bg_end[3] = q.background_end.a;
                inst.border_color[0] = q.border_color.r; inst.border_color[1] = q.border_color.g;
                inst.border_color[2] = q.border_color.b; inst.border_color[3] = q.border_color.a;
                inst.radii[0] = q.corner_radii.tr * dpi_scale;
                inst.radii[1] = q.corner_radii.br * dpi_scale;
                inst.radii[2] = q.corner_radii.tl * dpi_scale;
                inst.radii[3] = q.corner_radii.bl * dpi_scale;
                if (q.gradient == GradientDirection::Checkerboard) {
                    inst.inner_rect[0] = q.pattern_offset.x * dpi_scale;
                    inst.inner_rect[1] = q.pattern_offset.y * dpi_scale;
                    inst.params[1] = std::max(1.0f, q.pattern_size * dpi_scale);
                }
                inst.params[0] = bw;
                inst.params[2] = 0.0f;
                inst.params[3] = static_cast<float>(q.gradient);
                quad_batch_.push_back(inst);
            }
            continue;
        }

        if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            if (!quad_batch_.empty()) flush_quad_batch(batch_cs);
            if (!mesh_batch_.empty()) flush_mesh_batch(mesh_cs);
            const bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            const TextureHandle& th = is_msdf ? scene.msdf_icon(cmd).texture : scene.tex_quad(cmd).texture;
            if (!owns_texture(th)) continue;
            auto* srv = static_cast<ID3D11ShaderResourceView*>(th.native_srv);
            if (!srv) continue;
            const bool nearest = is_msdf ? false : scene.tex_quad(cmd).nearest_filter;

            if (!tex_batch_.empty() &&
                (srv != tex_srv || nearest != tex_nearest || is_msdf != tex_is_msdf || !clip_equal(tex_cs, cs))) {
                flush_tex_batch(tex_cs, tex_srv, tex_nearest, tex_is_msdf);
            }
            tex_cs = cs;
            tex_srv = srv;
            tex_nearest = nearest;
            tex_is_msdf = is_msdf;

            TexInstance inst{};
            if (is_msdf) {
                const auto& m = scene.msdf_icon(cmd);
                inst.rect[0] = m.bounds.x * dpi_scale;
                inst.rect[1] = m.bounds.y * dpi_scale;
                inst.rect[2] = m.bounds.w * dpi_scale;
                inst.rect[3] = m.bounds.h * dpi_scale;
                inst.uv_rect[0] = m.uv_rect.x;
                inst.uv_rect[1] = m.uv_rect.y;
                inst.uv_rect[2] = m.uv_rect.right();
                inst.uv_rect[3] = m.uv_rect.bottom();
                inst.tint[0] = m.tint.r; inst.tint[1] = m.tint.g;
                inst.tint[2] = m.tint.b; inst.tint[3] = m.tint.a;
                inst.params[0] = m.px_range;
                inst.params[1] = static_cast<float>(std::max(1, m.texture.width));
                inst.params[2] = static_cast<float>(std::max(1, m.texture.height));
                inst.params[3] = 1.0f;
            } else {
                const auto& t = scene.tex_quad(cmd);
                inst.rect[0] = t.bounds.x * dpi_scale;
                inst.rect[1] = t.bounds.y * dpi_scale;
                inst.rect[2] = t.bounds.w * dpi_scale;
                inst.rect[3] = t.bounds.h * dpi_scale;
                inst.uv_rect[0] = t.uv_rect.x;
                inst.uv_rect[1] = t.uv_rect.y;
                inst.uv_rect[2] = t.uv_rect.right();
                inst.uv_rect[3] = t.uv_rect.bottom();
                inst.tint[0] = t.tint.r; inst.tint[1] = t.tint.g;
                inst.tint[2] = t.tint.b; inst.tint[3] = t.tint.a;
                inst.params[3] = (t.texture.format == TextureFormat::R8Unorm) ? 3.0f : ((t.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f);
            }
            tex_batch_.push_back(inst);
            continue;
        }

        if (cmd.kind == PrimitiveKind::TriangleMesh) {
            if (!quad_batch_.empty()) flush_quad_batch(batch_cs);
            if (!tex_batch_.empty()) flush_tex_batch(tex_cs, tex_srv, tex_nearest, tex_is_msdf);
            if (!mesh_batch_.empty() && !clip_equal(mesh_cs, cs)) {
                flush_mesh_batch(mesh_cs);
            }
            mesh_cs = cs;
            const uint32_t first = cmd.payload_index;
            const uint32_t cnt = cmd.vertex_count;
            if (static_cast<size_t>(first) + static_cast<size_t>(cnt) <= scene_mesh.size()) {
                for (uint32_t i = 0; i < cnt; ++i) {
                    const PathVertex& pv = scene_mesh[first + i];
                    mesh_batch_.push_back({{pv.pos.x * dpi_scale, pv.pos.y * dpi_scale},
                                           {pv.color.r, pv.color.g, pv.color.b, pv.color.a}});
                }
            }
            continue;
        }

        flush_all();
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context_->RSSetScissorRects(1, &cs.scissor);
        context_->IASetInputLayout(nullptr);

        auto fill_cb_clips = [&](DrawParamsCB& cb) {
            cb.viewport[0] = static_cast<float>(width_);
            cb.viewport[1] = static_cast<float>(height_);
            cb.clip_rect[0] = cs.r0_rect.x; cb.clip_rect[1] = cs.r0_rect.y;
            cb.clip_rect[2] = cs.r0_rect.w; cb.clip_rect[3] = cs.r0_rect.h;
            cb.clip_radii[0] = cs.r0_radii.tr; cb.clip_radii[1] = cs.r0_radii.br;
            cb.clip_radii[2] = cs.r0_radii.tl; cb.clip_radii[3] = cs.r0_radii.bl;
            cb.outer_clip_rect[0] = cs.r1_rect.x; cb.outer_clip_rect[1] = cs.r1_rect.y;
            cb.outer_clip_rect[2] = cs.r1_rect.w; cb.outer_clip_rect[3] = cs.r1_rect.h;
            cb.outer_clip_radii[0] = cs.r1_radii.tr; cb.outer_clip_radii[1] = cs.r1_radii.br;
            cb.outer_clip_radii[2] = cs.r1_radii.tl; cb.outer_clip_radii[3] = cs.r1_radii.bl;
        };

        switch (cmd.kind) {
            case PrimitiveKind::CpuFramebuffer: {
                const auto& fb = scene.cpu_fb(cmd);
                const auto& v = fb.view;
                if (!cpu_upload_tex_.valid() || cpu_upload_tex_.width != v.width || cpu_upload_tex_.height != v.height) {
                    destroy_texture(cpu_upload_tex_);
                    cpu_upload_tex_ = create_rgba8_texture(v.width, v.height, nullptr);
                }
                if (cpu_upload_tex_.valid()) {
                    update_rgba8_texture(cpu_upload_tex_, 0, 0, v.width, v.height, v.rgba8_pixels, v.stride_bytes);
                    DrawParamsCB cb{};
                    fill_cb_clips(cb);
                    cb.rect[0] = fb.bounds.x * dpi_scale;
                    cb.rect[1] = fb.bounds.y * dpi_scale;
                    cb.rect[2] = fb.bounds.w * dpi_scale;
                    cb.rect[3] = fb.bounds.h * dpi_scale;
                    cb.uv_rect[2] = 1.0f;
                    cb.uv_rect[3] = 1.0f;
                    cb.bg_color[0] = cb.bg_color[1] = cb.bg_color[2] = cb.bg_color[3] = 1.0f;
                    cb.misc[3] = (v.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f;
                    update_cb(cb);
                    ID3D11ShaderResourceView* srvs[] = {static_cast<ID3D11ShaderResourceView*>(cpu_upload_tex_.native_srv)};
                    ID3D11SamplerState* samps[] = {linear_sampler_.Get()};
                    context_->VSSetShader(quad_vs_.Get(), nullptr, 0);
                    context_->PSSetShader(tex_ps_.Get(), nullptr, 0);
                    context_->PSSetShaderResources(0, 1, srvs);
                    context_->PSSetSamplers(0, 1, samps);
                    context_->Draw(4, 0);
                    ++last_draw_calls_;
                    ID3D11ShaderResourceView* null_srv[] = {nullptr};
                    context_->PSSetShaderResources(0, 1, null_srv);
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
                DrawParamsCB cb{};
                fill_cb_clips(cb);
                cb.rect[0] = bx0; cb.rect[1] = by0; cb.rect[2] = bx1 - bx0; cb.rect[3] = by1 - by0;
                cb.uv_rect[0] = x0; cb.uv_rect[1] = y0; cb.uv_rect[2] = x1; cb.uv_rect[3] = y1;
                cb.bg_color[0] = ln.color.r;
                cb.bg_color[1] = ln.color.g;
                cb.bg_color[2] = ln.color.b;
                cb.bg_color[3] = ln.color.a;
                cb.misc[2] = ln.thickness * dpi_scale;
                update_cb(cb);
                context_->VSSetShader(quad_vs_.Get(), nullptr, 0);
                context_->PSSetShader(line_ps_.Get(), nullptr, 0);
                context_->Draw(4, 0);
                ++last_draw_calls_;
                break;
            }
            case PrimitiveKind::CustomGpuDraw: {
                const auto& cd = scene.custom_draw(cmd);
                if (cd.callback) {
                    Rect b_px{
                        cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                        cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale
                    };
                    Rect c_px{
                        static_cast<float>(cs.scissor.left), static_cast<float>(cs.scissor.top),
                        static_cast<float>(cs.scissor.right - cs.scissor.left),
                        static_cast<float>(cs.scissor.bottom - cs.scissor.top)
                    };
                    cd.callback(*this, b_px, c_px);
                    bind_ui_state(current_rtv);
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
        current_rtv = rtv_.Get();
        for (auto it = active_layers.rbegin(); it != active_layers.rend(); ++it) {
            if (it->valid) {
                current_rtv = layer_pool_[it->pool_index].rtv.Get();
                break;
            }
        }
        bind_ui_state(current_rtv);
        if (popped.opacity > 0.0f &&
            popped.parent_clip.scissor.right > popped.parent_clip.scissor.left &&
            popped.parent_clip.scissor.bottom > popped.parent_clip.scissor.top) {
            TexInstance inst{};
            inst.rect[0] = 0.0f; inst.rect[1] = 0.0f;
            inst.rect[2] = static_cast<float>(width_); inst.rect[3] = static_cast<float>(height_);
            inst.uv_rect[0] = 0.0f; inst.uv_rect[1] = 0.0f;
            inst.uv_rect[2] = 1.0f; inst.uv_rect[3] = 1.0f;
            inst.tint[0] = 1.0f; inst.tint[1] = 1.0f; inst.tint[2] = 1.0f; inst.tint[3] = popped.opacity;
            inst.params[3] = 2.0f;
            tex_batch_.push_back(inst);
            flush_tex_batch(popped.parent_clip, layer_pool_[popped.pool_index].srv.Get(), true, false);
        }
    }
}

Status D3D11Backend::present(bool vsync) {
    if (device_lost_) {
        return Status::error(StatusCode::DeviceLost, "D3D11 device removed or reset during resize");
    }
    if (!swap_chain_) return Status::Ok();
    HRESULT hr = swap_chain_->Present(vsync ? 1 : 0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        device_lost_ = true;
        return Status::error(StatusCode::DeviceLost, "D3D11 device removed or reset during present");
    }
    if (FAILED(hr)) {
        return Status::error(StatusCode::GraphicsError, "D3D11 SwapChain::Present failed");
    }
    if (hr == DXGI_STATUS_OCCLUDED) {
        occluded_ = true;
        Sleep(16);
    } else {
        occluded_ = false;
    }
    return Status::Ok();
}

namespace {

DXGI_FORMAT to_dxgi_format(TextureFormat fmt) noexcept {
    switch (fmt) {
        case TextureFormat::R8Unorm:     return DXGI_FORMAT_R8_UNORM;
        case TextureFormat::Bgra8Unorm:  return DXGI_FORMAT_B8G8R8A8_UNORM;
        case TextureFormat::Rgba16Float: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case TextureFormat::Rgba8Unorm:
        default:                         return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
}

} // namespace

TextureHandle D3D11Backend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.usage = static_cast<uint8_t>(TextureUsage::Sampled);
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool D3D11Backend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                        const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle D3D11Backend::create_texture(const TextureDesc& desc) {
    if (!device_ || !shared_ || desc.width <= 0 || desc.height <= 0) return {};
    const int bpp = bytes_per_pixel(desc.format);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(desc.width);
    td.Height = static_cast<UINT>(desc.height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = to_dxgi_format(desc.format);
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if ((desc.usage & static_cast<uint8_t>(TextureUsage::RenderTarget)) != 0) {
        td.BindFlags |= D3D11_BIND_RENDER_TARGET;
    }
    if ((desc.usage & static_cast<uint8_t>(TextureUsage::Storage)) != 0 &&
        shared_->feature_level >= D3D_FEATURE_LEVEL_11_0) {
        td.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
    }

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = desc.initial_data;
    init.SysMemPitch = static_cast<UINT>(desc.initial_stride_bytes > 0 ? desc.initial_stride_bytes : (desc.width * bpp));

    GpuTextureEntry entry{};
    entry.width = desc.width;
    entry.height = desc.height;
    entry.format = desc.format;
    if (FAILED(device_->CreateTexture2D(&td, desc.initial_data ? &init : nullptr, &entry.texture))) {
        return {};
    }
    if (FAILED(device_->CreateShaderResourceView(entry.texture.Get(), nullptr, &entry.srv))) {
        return {};
    }
    if ((td.BindFlags & D3D11_BIND_RENDER_TARGET) != 0) {
        device_->CreateRenderTargetView(entry.texture.Get(), nullptr, &entry.rtv);
    }

    const uint64_t id = shared_->next_tex_id++;
    void* srv_ptr = entry.srv.Get();
    shared_->textures[id] = std::move(entry);
    return TextureHandle{id, srv_ptr, desc.width, desc.height, device_epoch(), desc.format, false};
}

bool D3D11Backend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                  const void* data, int stride_bytes) {
    if (!owns_texture(tex) || !context_ || !shared_ || !data || w <= 0 || h <= 0) return false;
    auto it = shared_->textures.find(tex.id);
    if (it == shared_->textures.end() || !it->second.texture) return false;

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

    D3D11_BOX box{};
    box.left = static_cast<UINT>(x0);
    box.top = static_cast<UINT>(y0);
    box.right = static_cast<UINT>(x1);
    box.bottom = static_cast<UINT>(y1);
    box.front = 0;
    box.back = 1;

    if (eff_stride == rw * bpp) {
        context_->UpdateSubresource(it->second.texture.Get(), 0, &box, src_base, static_cast<UINT>(rw * bpp), 0);
    } else {
        upload_repack_.resize(static_cast<size_t>(rw) * static_cast<size_t>(rh) * static_cast<size_t>(bpp));
        for (int row = 0; row < rh; ++row) {
            std::memcpy(upload_repack_.data() + static_cast<size_t>(row) * static_cast<size_t>(rw * bpp),
                        src_base + static_cast<size_t>(row) * static_cast<size_t>(eff_stride),
                        static_cast<size_t>(rw * bpp));
        }
        context_->UpdateSubresource(it->second.texture.Get(), 0, &box, upload_repack_.data(),
                                    static_cast<UINT>(rw * bpp), 0);
    }
    return true;
}

TextureHandle D3D11Backend::import_native_texture(const NativeTextureImportDesc& desc) {
    if (!shared_ || !desc.native_view_or_handle || desc.width <= 0 || desc.height <= 0) return {};
    GpuTextureEntry entry{};
    entry.srv = static_cast<ID3D11ShaderResourceView*>(desc.native_view_or_handle);
    if (desc.native_resource) {
        entry.texture = static_cast<ID3D11Texture2D*>(desc.native_resource);
    }
    entry.width = desc.width;
    entry.height = desc.height;
    entry.format = desc.format;
    entry.imported = true;

    const uint64_t id = shared_->next_tex_id++;
    shared_->textures[id] = std::move(entry);
    return TextureHandle{id, desc.native_view_or_handle, desc.width, desc.height, device_epoch(), desc.format, true};
}

void D3D11Backend::release_imported_texture(TextureHandle& tex) {
    destroy_texture(tex);
}

void* D3D11Backend::native_texture_resource(TextureHandle tex) const {
    if (!owns_texture(tex) || !shared_) return nullptr;
    auto it = shared_->textures.find(tex.id);
    return (it != shared_->textures.end()) ? it->second.texture.Get() : nullptr;
}

void* D3D11Backend::native_texture_render_target(TextureHandle tex) const {
    if (!owns_texture(tex) || !shared_) return nullptr;
    auto it = shared_->textures.find(tex.id);
    return (it != shared_->textures.end()) ? it->second.rtv.Get() : nullptr;
}

void D3D11Backend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex) && shared_) {
        shared_->textures.erase(tex.id);
    }
    tex = {};
}

} // namespace prismaui

#endif // _WIN32
