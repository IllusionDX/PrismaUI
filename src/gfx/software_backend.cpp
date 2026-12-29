#include "software_backend.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>



#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__) && defined(PRISMAUI_HAS_X11)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#ifdef None
#undef None
#endif
#ifdef Status
#undef Status
#endif
#endif

namespace prismaui {

namespace {

inline uint32_t pack_bgra(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return static_cast<uint32_t>(b)
         | (static_cast<uint32_t>(g) << 8)
         | (static_cast<uint32_t>(r) << 16)
         | (static_cast<uint32_t>(a) << 24);
}

inline uint8_t to_u8(float v) {
    float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(c * 255.0f + 0.5f);
}

// IEEE-754 binary16 to float32 conversion for CPU fallback sampling of Rgba16Float brush canvases.
inline float half_to_float(uint16_t h) noexcept {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    const uint32_t exp  = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            uint32_t m = mant;
            uint32_t e = 127 - 15 + 1;
            while ((m & 0x0400u) == 0) {
                m <<= 1;
                --e;
            }
            m &= 0x03FFu;
            bits = sign | (e << 23) | (m << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(float));
    return out;
}

inline void convert_row_to_rgba8(const SoftwareSimdOps& simd,
                                 TextureFormat fmt, const uint8_t* src, uint8_t* dst_rgba8, int pixel_count) {
    if (fmt == TextureFormat::Rgba8Unorm) {
        std::memcpy(dst_rgba8, src, static_cast<size_t>(pixel_count) * 4);
    } else if (fmt == TextureFormat::Bgra8Unorm) {
        simd.swizzle_bgra_to_rgba(src, dst_rgba8, pixel_count);
    } else if (fmt == TextureFormat::Rgba16Float) {
        for (int i = 0; i < pixel_count; ++i) {
            uint16_t ch[4]{};
            std::memcpy(ch, src + static_cast<size_t>(i) * 8, 8);
            dst_rgba8[i * 4 + 0] = to_u8(half_to_float(ch[0]));
            dst_rgba8[i * 4 + 1] = to_u8(half_to_float(ch[1]));
            dst_rgba8[i * 4 + 2] = to_u8(half_to_float(ch[2]));
            dst_rgba8[i * 4 + 3] = to_u8(half_to_float(ch[3]));
        }
    } else if (fmt == TextureFormat::R8Unorm) {
        for (int i = 0; i < pixel_count; ++i) {
            dst_rgba8[i * 4 + 0] = 255;
            dst_rgba8[i * 4 + 1] = 255;
            dst_rgba8[i * 4 + 2] = 255;
            dst_rgba8[i * 4 + 3] = src[i];
        }
    }
}

inline uint8_t mul_u8(uint8_t a, uint8_t b) {
    uint32_t t = static_cast<uint32_t>(a) * b + 128u;
    return static_cast<uint8_t>((t + (t >> 8)) >> 8);
}

// Porter-Duff SrcOver: straight-alpha source over premultiplied-BGRA8 destination.
// When dst alpha == 255 (main backbuffer), out_a == 255 identically.
inline void blend_u8(uint32_t& dst_px, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    if (sa == 0) return;
    if (sa == 255) {
        dst_px = pack_bgra(sr, sg, sb, 255);
        return;
    }
    uint32_t dst = dst_px;
    uint32_t inv = 255u - sa;
    uint32_t tb = sb * sa + (dst & 0xFFu) * inv + 128u;
    uint32_t tg = sg * sa + ((dst >> 8) & 0xFFu) * inv + 128u;
    uint32_t tr = sr * sa + ((dst >> 16) & 0xFFu) * inv + 128u;
    uint32_t ob = (tb + (tb >> 8)) >> 8;
    uint32_t og = (tg + (tg >> 8)) >> 8;
    uint32_t or_ = (tr + (tr >> 8)) >> 8;
    uint32_t da = (dst >> 24) & 0xFFu;
    uint32_t oa = (da == 255u) ? 255u : (sa + (((da * inv + 128u) + ((da * inv + 128u) >> 8)) >> 8));
    dst_px = ob | (og << 8) | (or_ << 16) | (std::min<uint32_t>(255u, oa) << 24);
}

// Porter-Duff SrcOver: premultiplied-alpha source over premultiplied-BGRA8 destination.
inline void blend_premul_u8(uint32_t& dst_px, uint8_t pr, uint8_t pg, uint8_t pb, uint8_t sa) {
    if (sa == 0 && pr == 0 && pg == 0 && pb == 0) return;
    if (sa == 255) {
        dst_px = pack_bgra(pr, pg, pb, 255);
        return;
    }
    uint32_t dst = dst_px;
    uint32_t inv = 255u - sa;
    uint32_t tb = (dst & 0xFFu) * inv + 128u;
    uint32_t tg = ((dst >> 8) & 0xFFu) * inv + 128u;
    uint32_t tr = ((dst >> 16) & 0xFFu) * inv + 128u;
    uint32_t ob = std::min<uint32_t>(255u, pb + ((tb + (tb >> 8)) >> 8));
    uint32_t og = std::min<uint32_t>(255u, pg + ((tg + (tg >> 8)) >> 8));
    uint32_t or_ = std::min<uint32_t>(255u, pr + ((tr + (tr >> 8)) >> 8));
    uint32_t da = (dst >> 24) & 0xFFu;
    uint32_t oa = (da == 255u) ? 255u : (sa + (((da * inv + 128u) + ((da * inv + 128u) >> 8)) >> 8));
    dst_px = ob | (og << 8) | (or_ << 16) | (std::min<uint32_t>(255u, oa) << 24);
}

inline uint64_t hash_bytes(uint64_t h, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

inline Rect union_rect(Rect a, Rect b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    float x0 = std::min(a.x, b.x);
    float y0 = std::min(a.y, b.y);
    float x1 = std::max(a.right(), b.right());
    float y1 = std::max(a.bottom(), b.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
}

inline float sd_rounded_box4(float px, float py, float bx, float by,
                             float r_tr, float r_br, float r_tl, float r_bl) {
    float r = (px > 0.0f) ? ((py > 0.0f) ? r_br : r_tr)
                          : ((py > 0.0f) ? r_bl : r_tl);
    r = std::min({r, bx, by});
    float qx = std::abs(px) - bx + r;
    float qy = std::abs(py) - by + r;
    if (qx <= 0.0f || qy <= 0.0f) {
        return std::max(qx, qy) - r;
    }
    return std::sqrt(qx * qx + qy * qy) - r;
}

inline uint8_t eval_rclip_u8(float x_center, float y_center, Rect rc, Corners r) {
    float hx = rc.w * 0.5f;
    float hy = rc.h * 0.5f;
    float cx = rc.x + hx;
    float cy = rc.y + hy;
    float d = sd_rounded_box4(x_center - cx, y_center - cy, hx, hy, r.tr, r.br, r.tl, r.bl);
    if (d >= 0.5f) return 0u;
    if (d <= -0.5f) return 255u;
    return static_cast<uint8_t>((0.5f - d) * 255.0f + 0.5f);
}

struct ShadowLut {
    std::array<uint8_t, 257> table{};
    ShadowLut() {
        for (int i = 0; i <= 256; ++i) {
            float u = -4.0f + (8.0f * static_cast<float>(i)) / 256.0f;
            float t = std::clamp(0.5f - 0.5f * std::tanh(u), 0.0f, 1.0f);
            table[static_cast<size_t>(i)] = static_cast<uint8_t>(t * 255.0f + 0.5f);
        }
    }
    inline uint8_t lookup(float u) const {
        if (u <= -4.0f) return 255;
        if (u >= 4.0f) return 0;
        int idx = static_cast<int>((u + 4.0f) * 32.0f + 0.5f);
        return table[static_cast<size_t>(std::clamp(idx, 0, 256))];
    }
};

const ShadowLut& shadow_lut() {
    static const ShadowLut lut;
    return lut;
}

} // namespace

uint8_t SoftwareBackend::ClipMaskPx::coverage(float px_center, float py_center) const {
    uint8_t cov = 255u;
    if (has_r0) {
        cov = eval_rclip_u8(px_center, py_center, r0_rect, r0_radii);
        if (cov == 0u) return 0u;
    }
    if (has_r1) {
        uint8_t c1 = eval_rclip_u8(px_center, py_center, r1_rect, r1_radii);
        cov = mul_u8(cov, c1);
    }
    return cov;
}

SoftwareBackend::SoftwareBackend(void* native_hwnd, void* native_display,
                                 PresentCallback custom_present,
                                 std::shared_ptr<SharedGpuDevice> shared_dev)
    : hwnd_(native_hwnd)
    , native_display_(native_display)
    , custom_present_(std::move(custom_present))
    , simd_ops_(&get_software_simd_ops(SoftwareSimdIsa::Auto)) {
    if (auto cast_dev = std::dynamic_pointer_cast<SharedState>(shared_dev)) {
        shared_dev_ = std::move(cast_dev);
    } else {
        shared_dev_ = std::make_shared<SharedState>();
    }
}

std::shared_ptr<SharedGpuDevice> SoftwareBackend::shared_device() const {
    return shared_dev_;
}

void SoftwareBackend::set_simd_isa(SoftwareSimdIsa isa) noexcept {
    simd_ops_ = &get_software_simd_ops(isa);
    full_dirty_ = true;
}

SoftwareBackend::~SoftwareBackend() {
    release_dib();
}

void SoftwareBackend::release_dib() {
#ifdef _WIN32
    if (mem_dc_) {
        if (old_bitmap_) {
            SelectObject(static_cast<HDC>(mem_dc_), static_cast<HGDIOBJ>(old_bitmap_));
            old_bitmap_ = nullptr;
        }
        if (dib_bitmap_) {
            DeleteObject(static_cast<HGDIOBJ>(dib_bitmap_));
            dib_bitmap_ = nullptr;
        }
        DeleteDC(static_cast<HDC>(mem_dc_));
        mem_dc_ = nullptr;
    }
#endif
    pixels_ = nullptr;
}

void SoftwareBackend::resize(int phys_w, int phys_h) {
    int nw = std::max(1, phys_w);
    int nh = std::max(1, phys_h);
    if (nw == width_ && nh == height_ && pixels_ != nullptr) return;
    width_ = nw;
    height_ = nh;
    full_dirty_ = true;
    prev_snapshots_.clear();

    release_dib();

#ifdef _WIN32
    if (hwnd_) {
        HDC wnd_dc = GetDC(static_cast<HWND>(hwnd_));
        if (wnd_dc) {
            HDC mdc = CreateCompatibleDC(wnd_dc);
            if (mdc) {
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = width_;
                bmi.bmiHeader.biHeight = -height_;
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                void* bits = nullptr;
                HBITMAP bmp = CreateDIBSection(mdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
                if (bmp && bits) {
                    old_bitmap_ = SelectObject(mdc, bmp);
                    mem_dc_ = mdc;
                    dib_bitmap_ = bmp;
                    pixels_ = static_cast<uint32_t*>(bits);
                    std::fill(pixels_, pixels_ + static_cast<size_t>(width_) * height_, 0xFF141414u);
                    ReleaseDC(static_cast<HWND>(hwnd_), wnd_dc);
                    return;
                }
                if (bmp) DeleteObject(bmp);
                DeleteDC(mdc);
            }
            ReleaseDC(static_cast<HWND>(hwnd_), wnd_dc);
        }
    }
#endif

    fallback_fb_.assign(static_cast<size_t>(width_) * height_, 0xFF141414u);
    pixels_ = fallback_fb_.data();
}

uint32_t SoftwareBackend::pixel_bgra(int x, int y) const {
    if (!pixels_ || x < 0 || y < 0 || x >= width_ || y >= height_) return 0;
    return pixels_[static_cast<size_t>(y) * width_ + x];
}

SoftwareBackend::CmdSnapshot SoftwareBackend::snapshot_command(const SceneCommand& cmd, const Scene& scene, float dpi_scale) const {
    CmdSnapshot snap{};
    const SceneClip& sc = scene.clip(cmd);
    uint64_t h = 14695981039346656037ull;
    h = hash_bytes(h, &cmd.kind, sizeof(cmd.kind));
    h = hash_bytes(h, &sc.scissor, sizeof(sc.scissor));
    h = hash_bytes(h, &sc.clip_rect, sizeof(sc.clip_rect));
    h = hash_bytes(h, &sc.clip_radii, sizeof(sc.clip_radii));
    h = hash_bytes(h, &sc.outer_clip_rect, sizeof(sc.outer_clip_rect));
    h = hash_bytes(h, &sc.outer_clip_radii, sizeof(sc.outer_clip_radii));
    Rect clip_px{
        sc.scissor.x * dpi_scale, sc.scissor.y * dpi_scale,
        sc.scissor.w * dpi_scale, sc.scissor.h * dpi_scale
    };

    switch (cmd.kind) {
        case PrimitiveKind::Quad: {
            const auto& q = scene.quad(cmd);
            h = hash_bytes(h, &q.bounds, sizeof(q.bounds));
            h = hash_bytes(h, &q.background, sizeof(q.background));
            h = hash_bytes(h, &q.background_end, sizeof(q.background_end));
            h = hash_bytes(h, &q.gradient, sizeof(q.gradient));
            h = hash_bytes(h, &q.border_color, sizeof(q.border_color));
            h = hash_bytes(h, &q.border_width, sizeof(q.border_width));
            h = hash_bytes(h, &q.corner_radii, sizeof(q.corner_radii));
            h = hash_bytes(h, &q.snap_to_pixel, sizeof(q.snap_to_pixel));
            h = hash_bytes(h, &q.pattern_size, sizeof(q.pattern_size));
            h = hash_bytes(h, &q.pattern_offset, sizeof(q.pattern_offset));
            Rect b{
                std::floor(q.bounds.x * dpi_scale) - 1.0f,
                std::floor(q.bounds.y * dpi_scale) - 1.0f,
                std::ceil(q.bounds.w * dpi_scale) + 2.0f,
                std::ceil(q.bounds.h * dpi_scale) + 2.0f
            };
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
        case PrimitiveKind::Shadow: {
            const auto& s = scene.shadow(cmd);
            h = hash_bytes(h, &s.bounds, sizeof(s.bounds));
            h = hash_bytes(h, &s.corner_radii, sizeof(s.corner_radii));
            h = hash_bytes(h, &s.shadow.offset, sizeof(s.shadow.offset));
            h = hash_bytes(h, &s.shadow.blur, sizeof(s.shadow.blur));
            h = hash_bytes(h, &s.shadow.spread, sizeof(s.shadow.spread));
            h = hash_bytes(h, &s.shadow.color, sizeof(s.shadow.color));
            h = hash_bytes(h, &s.shadow.inset, sizeof(s.shadow.inset));
            if (s.shadow.inset) {
                Rect b{std::floor(s.bounds.x * dpi_scale) - 1.0f,
                       std::floor(s.bounds.y * dpi_scale) - 1.0f,
                       std::ceil(s.bounds.w * dpi_scale) + 2.0f,
                       std::ceil(s.bounds.h * dpi_scale) + 2.0f};
                snap.phys_bounds = b.intersect(clip_px);
            } else {
                float blur_px = std::max(0.0f, s.shadow.blur * dpi_scale);
                float spread_px = s.shadow.spread * dpi_scale;
                float pad = std::max(0.5f, blur_px * 0.5f) * 3.5f + 2.0f;
                float bx = (s.bounds.x + s.shadow.offset.x) * dpi_scale - spread_px;
                float by = (s.bounds.y + s.shadow.offset.y) * dpi_scale - spread_px;
                float bw = std::max(1.0f, s.bounds.w * dpi_scale + spread_px * 2.0f);
                float bh = std::max(1.0f, s.bounds.h * dpi_scale + spread_px * 2.0f);
                Rect b{std::floor(bx - pad), std::floor(by - pad), std::ceil(bw + pad * 2.0f), std::ceil(bh + pad * 2.0f)};
                snap.phys_bounds = b.intersect(clip_px);
            }
            break;
        }
        case PrimitiveKind::TextureQuad: {
            const auto& tq = scene.tex_quad(cmd);
            h = hash_bytes(h, &tq.bounds, sizeof(tq.bounds));
            h = hash_bytes(h, &tq.uv_rect, sizeof(tq.uv_rect));
            h = hash_bytes(h, &tq.tint, sizeof(tq.tint));
            h = hash_bytes(h, &tq.alpha_mode, sizeof(tq.alpha_mode));
            h = hash_bytes(h, &tq.has_quad_pts, sizeof(tq.has_quad_pts));
            if (tq.has_quad_pts) {
                h = hash_bytes(h, tq.quad_pts, sizeof(tq.quad_pts));
            }
            h = hash_bytes(h, &tq.texture.id, sizeof(tq.texture.id));
            auto it = shared_dev_->textures.find(tq.texture.id);
            uint64_t ver = (it != shared_dev_->textures.end() && owns_texture(tq.texture)) ? it->second.version : 0;
            h = hash_bytes(h, &ver, sizeof(ver));
            Rect b{
                std::floor(tq.bounds.x * dpi_scale),
                std::floor(tq.bounds.y * dpi_scale),
                std::ceil(tq.bounds.w * dpi_scale) + 1.0f,
                std::ceil(tq.bounds.h * dpi_scale) + 1.0f
            };
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
        case PrimitiveKind::MsdfIcon: {
            const auto& ic = scene.msdf_icon(cmd);
            h = hash_bytes(h, &ic.bounds, sizeof(ic.bounds));
            h = hash_bytes(h, &ic.uv_rect, sizeof(ic.uv_rect));
            h = hash_bytes(h, &ic.tint, sizeof(ic.tint));
            h = hash_bytes(h, &ic.texture.id, sizeof(ic.texture.id));
            auto it = shared_dev_->textures.find(ic.texture.id);
            uint64_t ver = (it != shared_dev_->textures.end() && owns_texture(ic.texture)) ? it->second.version : 0;
            h = hash_bytes(h, &ver, sizeof(ver));
            Rect b{
                std::floor(ic.bounds.x * dpi_scale),
                std::floor(ic.bounds.y * dpi_scale),
                std::ceil(ic.bounds.w * dpi_scale) + 1.0f,
                std::ceil(ic.bounds.h * dpi_scale) + 1.0f
            };
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
        case PrimitiveKind::CpuFramebuffer: {
            const auto& fb = scene.cpu_fb(cmd);
            h = 0;
            Rect b{fb.bounds.x * dpi_scale, fb.bounds.y * dpi_scale,
                   fb.bounds.w * dpi_scale, fb.bounds.h * dpi_scale};
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
        case PrimitiveKind::Line: {
            const auto& ln = scene.line(cmd);
            h = hash_bytes(h, &ln.p0, sizeof(ln.p0));
            h = hash_bytes(h, &ln.p1, sizeof(ln.p1));
            h = hash_bytes(h, &ln.color, sizeof(ln.color));
            h = hash_bytes(h, &ln.thickness, sizeof(ln.thickness));
            float pad = ln.thickness * dpi_scale + 2.0f;
            float x0 = std::min(ln.p0.x, ln.p1.x) * dpi_scale - pad;
            float y0 = std::min(ln.p0.y, ln.p1.y) * dpi_scale - pad;
            float x1 = std::max(ln.p0.x, ln.p1.x) * dpi_scale + pad;
            float y1 = std::max(ln.p0.y, ln.p1.y) * dpi_scale + pad;
            snap.phys_bounds = Rect{x0, y0, x1 - x0, y1 - y0}.intersect(clip_px);
            break;
        }
        case PrimitiveKind::TriangleMesh: {
            const auto m = scene.mesh(cmd);
            h = hash_bytes(h, &m.vertex_count, sizeof(m.vertex_count));
            const auto& verts = scene.mesh_vertices();
            if (static_cast<size_t>(m.first_vertex) + static_cast<size_t>(m.vertex_count) <= verts.size() &&
                m.vertex_count > 0) {
                h = hash_bytes(h, verts.data() + m.first_vertex,
                               static_cast<size_t>(m.vertex_count) * sizeof(PathVertex));
            }
            Rect b{
                std::floor(m.bounds.x * dpi_scale) - 1.0f,
                std::floor(m.bounds.y * dpi_scale) - 1.0f,
                std::ceil(m.bounds.w * dpi_scale) + 2.0f,
                std::ceil(m.bounds.h * dpi_scale) + 2.0f
            };
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
        case PrimitiveKind::PushLayer: {
            const auto lp = scene.layer(cmd);
            h = hash_bytes(h, &lp.opacity, sizeof(lp.opacity));
            h = hash_bytes(h, &lp.bounds, sizeof(lp.bounds));
            Rect b{
                std::floor(lp.bounds.x * dpi_scale),
                std::floor(lp.bounds.y * dpi_scale),
                std::ceil(lp.bounds.w * dpi_scale),
                std::ceil(lp.bounds.h * dpi_scale)
            };
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
        case PrimitiveKind::PopLayer: {
            snap.phys_bounds = clip_px;
            break;
        }
        case PrimitiveKind::CustomGpuDraw: {
            const auto& cd = scene.custom_draw(cmd);
            h = 0;
            Rect b{cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                   cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale};
            snap.phys_bounds = b.intersect(clip_px);
            break;
        }
    }
    snap.hash = h;
    return snap;
}

void SoftwareBackend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    if (!pixels_ || width_ <= 0 || height_ <= 0) return;
    for (const auto& pre_cb : scene.pre_pass_callbacks()) {
        if (pre_cb) pre_cb(*this);
    }

    const uint8_t cr = to_u8(clear_color.r);
    const uint8_t cg = to_u8(clear_color.g);
    const uint8_t cb = to_u8(clear_color.b);
    const uint8_t ca = to_u8(clear_color.a > 0.0f ? clear_color.a : 1.0f);
    const uint32_t clear_px = pack_bgra(cr, cg, cb, ca);
    const Rect full_rect{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)};

    const auto& cmds = scene.commands();
    const auto& mesh_verts = scene.mesh_vertices();
    curr_snapshots_.clear();
    curr_snapshots_.reserve(cmds.size());
    for (const auto& cmd : cmds) {
        curr_snapshots_.push_back(snapshot_command(cmd, scene, dpi_scale));
    }

    Rect dirty{};
    if (full_dirty_ || clear_px != last_clear_px_ || std::fabs(dpi_scale - last_dpi_scale_) > 1e-4f) {
        dirty = full_rect;
    } else {
        const size_t min_n = std::min(prev_snapshots_.size(), curr_snapshots_.size());
        for (size_t i = 0; i < min_n; ++i) {
            if (curr_snapshots_[i].hash == 0 || prev_snapshots_[i].hash != curr_snapshots_[i].hash) {
                dirty = union_rect(dirty, prev_snapshots_[i].phys_bounds);
                dirty = union_rect(dirty, curr_snapshots_[i].phys_bounds);
            }
        }
        for (size_t i = min_n; i < prev_snapshots_.size(); ++i) {
            dirty = union_rect(dirty, prev_snapshots_[i].phys_bounds);
        }
        for (size_t i = min_n; i < curr_snapshots_.size(); ++i) {
            dirty = union_rect(dirty, curr_snapshots_[i].phys_bounds);
        }
        dirty = dirty.intersect(full_rect);
    }

    full_dirty_ = false;
    last_dpi_scale_ = dpi_scale;
    last_clear_px_ = clear_px;
    prev_snapshots_.swap(curr_snapshots_);
    last_dirty_px_ = dirty;

    if (dirty.empty()) return;

    int dx0 = std::max(0, static_cast<int>(std::floor(dirty.x)));
    int dy0 = std::max(0, static_cast<int>(std::floor(dirty.y)));
    int dx1 = std::min(width_, static_cast<int>(std::ceil(dirty.right())));
    int dy1 = std::min(height_, static_cast<int>(std::ceil(dirty.bottom())));
    const uint8_t clr_b = static_cast<uint8_t>(clear_px & 0xFFu);
    const uint8_t clr_g = static_cast<uint8_t>((clear_px >> 8) & 0xFFu);
    const uint8_t clr_r = static_cast<uint8_t>((clear_px >> 16) & 0xFFu);
    for (int y = dy0; y < dy1; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * width_;
        simd_ops_->fill_span(row + dx0, dx1 - dx0, clr_r, clr_g, clr_b, 255);
    }

    uint32_t* root_pixels = pixels_;
    in_transparent_layer_ = false;
    layer_stack_.clear();

    auto pop_one_layer = [&]() {
        if (layer_stack_.empty()) return;
        LayerFrame lf = std::move(layer_stack_.back());
        layer_stack_.pop_back();
        pixels_ = lf.saved_pixels;
        in_transparent_layer_ = lf.saved_in_layer;

        const uint8_t op_u8 = to_u8(lf.opacity);
        if (op_u8 == 0 || lf.x1 <= lf.x0 || lf.y1 <= lf.y0) return;

        const int span_w = lf.x1 - lf.x0;
        for (int y = lf.y0; y < lf.y1; ++y) {
            const uint32_t* src_row = lf.buffer.data() + static_cast<size_t>(y) * width_ + lf.x0;
            uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_ + lf.x0;
            simd_ops_->composite_layer_span(dst_row, src_row, span_w, op_u8);
        }
    };

    for (const auto& cmd : cmds) {
        if (cmd.kind == PrimitiveKind::PushLayer) {
            const auto lp = scene.layer(cmd);
            Rect lb_px{
                lp.bounds.x * dpi_scale, lp.bounds.y * dpi_scale,
                lp.bounds.w * dpi_scale, lp.bounds.h * dpi_scale
            };
            Rect eff_px = lb_px.intersect(dirty);
            LayerFrame lf{};
            lf.saved_pixels = pixels_;
            lf.saved_in_layer = in_transparent_layer_;
            lf.opacity = lp.opacity;
            if (!eff_px.empty()) {
                lf.x0 = std::max(0, static_cast<int>(std::floor(eff_px.x)));
                lf.y0 = std::max(0, static_cast<int>(std::floor(eff_px.y)));
                lf.x1 = std::min(width_, static_cast<int>(std::ceil(eff_px.right())));
                lf.y1 = std::min(height_, static_cast<int>(std::ceil(eff_px.bottom())));
            }
            lf.buffer.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_), 0u);
            layer_stack_.push_back(std::move(lf));
            pixels_ = layer_stack_.back().buffer.data();
            in_transparent_layer_ = true;
            continue;
        }
        if (cmd.kind == PrimitiveKind::PopLayer) {
            pop_one_layer();
            continue;
        }

        const SceneClip& sc = scene.clip(cmd);
        Rect orig_clip_px{
            sc.scissor.x * dpi_scale, sc.scissor.y * dpi_scale,
            sc.scissor.w * dpi_scale, sc.scissor.h * dpi_scale
        };
        Rect clip_px = orig_clip_px.intersect(dirty);
        if (clip_px.empty()) continue;

        ClipMaskPx cm{};
        cm.scissor = clip_px;
        cm.r0_rect = {sc.clip_rect.x * dpi_scale, sc.clip_rect.y * dpi_scale,
                      sc.clip_rect.w * dpi_scale, sc.clip_rect.h * dpi_scale};
        cm.r0_radii = {sc.clip_radii.tl * dpi_scale, sc.clip_radii.tr * dpi_scale,
                       sc.clip_radii.br * dpi_scale, sc.clip_radii.bl * dpi_scale};
        cm.has_r0 = std::max({cm.r0_radii.tl, cm.r0_radii.tr, cm.r0_radii.br, cm.r0_radii.bl}) > 0.25f;

        cm.r1_rect = {sc.outer_clip_rect.x * dpi_scale, sc.outer_clip_rect.y * dpi_scale,
                      sc.outer_clip_rect.w * dpi_scale, sc.outer_clip_rect.h * dpi_scale};
        cm.r1_radii = {sc.outer_clip_radii.tl * dpi_scale, sc.outer_clip_radii.tr * dpi_scale,
                       sc.outer_clip_radii.br * dpi_scale, sc.outer_clip_radii.bl * dpi_scale};
        cm.has_r1 = std::max({cm.r1_radii.tl, cm.r1_radii.tr, cm.r1_radii.br, cm.r1_radii.bl}) > 0.25f;

        switch (cmd.kind) {
            case PrimitiveKind::Quad:
                draw_quad(scene.quad(cmd), cm, dpi_scale);
                break;
            case PrimitiveKind::Shadow:
                draw_shadow(scene.shadow(cmd), cm, dpi_scale);
                break;
            case PrimitiveKind::TextureQuad:
                draw_texture(scene.tex_quad(cmd), cm, dpi_scale);
                break;
            case PrimitiveKind::MsdfIcon:
                draw_msdf_icon(scene.msdf_icon(cmd), cm, dpi_scale);
                break;
            case PrimitiveKind::CpuFramebuffer:
                draw_cpu_fb(scene.cpu_fb(cmd), cm, dpi_scale);
                break;
            case PrimitiveKind::Line:
                draw_line(scene.line(cmd), cm, dpi_scale);
                break;
            case PrimitiveKind::TriangleMesh:
                draw_triangle_mesh(scene.mesh(cmd), mesh_verts, cm, dpi_scale);
                break;
            case PrimitiveKind::CustomGpuDraw: {
                const auto& cd = scene.custom_draw(cmd);
                if (cd.callback) {
                    Rect b_px = {
                        cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                        cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale
                    };
                    cd.callback(*this, b_px, clip_px);
                }
                break;
            }
            case PrimitiveKind::PushLayer:
            case PrimitiveKind::PopLayer:
                break;
        }
    }

    while (!layer_stack_.empty()) {
        pop_one_layer();
    }
    pixels_ = root_pixels;
    in_transparent_layer_ = false;
}

void SoftwareBackend::draw_quad(const QuadPrimitive& q, const ClipMaskPx& cm, float scale) {
    float x0 = q.bounds.x * scale;
    float y0 = q.bounds.y * scale;
    float x1 = q.bounds.right() * scale;
    float y1 = q.bounds.bottom() * scale;
    if (q.snap_to_pixel) {
        x0 = std::round(x0);
        y0 = std::round(y0);
        x1 = std::round(x1);
        y1 = std::round(y1);
    }
    float w = std::max(0.0f, x1 - x0);
    float h = std::max(0.0f, y1 - y0);

    int ix0 = std::max(0, static_cast<int>(std::floor(std::max(x0, cm.scissor.x))));
    int iy0 = std::max(0, static_cast<int>(std::floor(std::max(y0, cm.scissor.y))));
    int ix1 = std::min(width_, static_cast<int>(std::ceil(std::min(x1, cm.scissor.right()))));
    int iy1 = std::min(height_, static_cast<int>(std::ceil(std::min(y1, cm.scissor.bottom()))));
    if (ix1 <= ix0 || iy1 <= iy0) return;

    float r_tl = q.corner_radii.tl * scale;
    float r_tr = q.corner_radii.tr * scale;
    float r_br = q.corner_radii.br * scale;
    float r_bl = q.corner_radii.bl * scale;
    float max_r = std::min({std::max({r_tl, r_tr, r_br, r_bl}), w * 0.5f, h * 0.5f});
    float bw = q.border_width * scale;
    if (q.snap_to_pixel && bw > 0.0f) bw = std::max(1.0f, std::round(bw));

    const bool has_rounded_clip = cm.has_any_rounded();
    const bool has_border = (bw > 0.0f && !q.border_color.is_transparent());
    const uint8_t br_u8 = to_u8(q.border_color.r);
    const uint8_t bg_u8 = to_u8(q.border_color.g);
    const uint8_t bb_u8 = to_u8(q.border_color.b);
    const uint8_t ba_u8 = to_u8(q.border_color.a);

    const uint8_t sr_u8 = to_u8(q.background.r);
    const uint8_t sg_u8 = to_u8(q.background.g);
    const uint8_t sb_u8 = to_u8(q.background.b);
    const uint8_t sa_u8 = to_u8(q.background.a);
    const uint8_t er_u8 = to_u8(q.background_end.r);
    const uint8_t eg_u8 = to_u8(q.background_end.g);
    const uint8_t eb_u8 = to_u8(q.background_end.b);
    const uint8_t ea_u8 = to_u8(q.background_end.a);

    const float checker_cell_px = std::max(1.0f, q.pattern_size * scale);
    const float checker_origin_x = x0 - q.pattern_offset.x * scale;
    const float checker_origin_y = y0 - q.pattern_offset.y * scale;

    if (max_r <= 0.25f && !has_border && !has_rounded_clip) {
        const int span_w = ix1 - ix0;
        if (q.gradient == GradientDirection::None) {
            for (int y = iy0; y < iy1; ++y) {
                simd_ops_->fill_span(pixels_ + static_cast<size_t>(y) * width_ + ix0, span_w,
                                     sr_u8, sg_u8, sb_u8, sa_u8);
            }
            return;
        }
        if (q.gradient == GradientDirection::Checkerboard) {
            for (int y = iy0; y < iy1; ++y) {
                const float fy = static_cast<float>(y) + 0.5f;
                const int row_par = static_cast<int>(std::floor((fy - checker_origin_y) / checker_cell_px)) & 1;
                simd_ops_->checkerboard_span(pixels_ + static_cast<size_t>(y) * width_ + ix0,
                                             ix0, span_w, checker_origin_x, checker_cell_px, row_par,
                                             sr_u8, sg_u8, sb_u8, sa_u8,
                                             er_u8, eg_u8, eb_u8, ea_u8);
            }
            return;
        }
        if (q.gradient == GradientDirection::Horizontal) {
            const float inv_w_grad = w > 0.0f ? (1.0f / w) : 0.0f;
            for (int y = iy0; y < iy1; ++y) {
                simd_ops_->horiz_gradient_span(pixels_ + static_cast<size_t>(y) * width_ + ix0,
                                               ix0, span_w, x0, inv_w_grad,
                                               q.background, q.background_end);
            }
            return;
        }
        const float inv_h = h > 0.0f ? (1.0f / h) : 0.0f;
        for (int y = iy0; y < iy1; ++y) {
            const float gt = std::clamp((static_cast<float>(y) + 0.5f - y0) * inv_h, 0.0f, 1.0f);
            const uint8_t r = to_u8(q.background.r + (q.background_end.r - q.background.r) * gt);
            const uint8_t g = to_u8(q.background.g + (q.background_end.g - q.background.g) * gt);
            const uint8_t b = to_u8(q.background.b + (q.background_end.b - q.background.b) * gt);
            const uint8_t a = to_u8(q.background.a + (q.background_end.a - q.background.a) * gt);
            simd_ops_->fill_span(pixels_ + static_cast<size_t>(y) * width_ + ix0, span_w, r, g, b, a);
        }
        return;
    }

    float margin = std::max(max_r, bw) + 1.5f;
    int safe_x0 = std::clamp(static_cast<int>(std::ceil(x0 + margin)), ix0, ix1);
    int safe_x1 = std::clamp(static_cast<int>(std::floor(x1 - margin)), safe_x0, ix1);
    int safe_y0 = std::clamp(static_cast<int>(std::ceil(y0 + margin)), iy0, iy1);
    int safe_y1 = std::clamp(static_cast<int>(std::floor(y1 - margin)), safe_y0, iy1);
    auto shrink_safe_for_rclip = [&](Rect rc, Corners cr) {
        float mr = std::max({cr.tl, cr.tr, cr.br, cr.bl}) + 1.5f;
        safe_x0 = std::max(safe_x0, std::clamp(static_cast<int>(std::ceil(rc.x + mr)), ix0, ix1));
        safe_x1 = std::min(safe_x1, std::clamp(static_cast<int>(std::floor(rc.right() - mr)), safe_x0, ix1));
        safe_y0 = std::max(safe_y0, std::clamp(static_cast<int>(std::ceil(rc.y + mr)), iy0, iy1));
        safe_y1 = std::min(safe_y1, std::clamp(static_cast<int>(std::floor(rc.bottom() - mr)), safe_y0, iy1));
    };
    if (cm.has_r0) shrink_safe_for_rclip(cm.r0_rect, cm.r0_radii);
    if (cm.has_r1) shrink_safe_for_rclip(cm.r1_rect, cm.r1_radii);

    float cx = x0 + w * 0.5f;
    float cy = y0 + h * 0.5f;
    float hx = w * 0.5f;
    float hy = h * 0.5f;
    float inv_w = w > 0.0f ? (1.0f / w) : 0.0f;
    float inv_h = h > 0.0f ? (1.0f / h) : 0.0f;

    auto draw_sdf_span = [&](uint32_t* row, int sx0, int sx1, int y, float py, int row_par,
                             uint8_t row_r, uint8_t row_g, uint8_t row_b, uint8_t row_a) {
        if (sx1 <= sx0) return;
        if (!has_rounded_clip) {
            SdfQuadSpanParams sp{};
            sp.cx = cx;
            sp.py = py;
            sp.hx = hx;
            sp.hy = hy;
            sp.r_tr = r_tr;
            sp.r_br = r_br;
            sp.r_tl = r_tl;
            sp.r_bl = r_bl;
            sp.border_width = bw;
            sp.has_border = has_border;
            sp.is_horiz_gradient = (q.gradient == GradientDirection::Horizontal);
            sp.is_checkerboard = (q.gradient == GradientDirection::Checkerboard);
            sp.checker_row_parity = row_par;
            sp.checker_origin_x = checker_origin_x;
            sp.checker_cell_px = checker_cell_px;
            sp.grad_x0 = x0;
            sp.grad_inv_w = inv_w;
            sp.grad_start = q.background;
            sp.grad_end = q.background_end;
            sp.fill_r = row_r;
            sp.fill_g = row_g;
            sp.fill_b = row_b;
            sp.fill_a = row_a;
            sp.fill2_r = er_u8;
            sp.fill2_g = eg_u8;
            sp.fill2_b = eb_u8;
            sp.fill2_a = ea_u8;
            sp.border_r = br_u8;
            sp.border_g = bg_u8;
            sp.border_b = bb_u8;
            sp.border_a = ba_u8;
            simd_ops_->sdf_quad_span(row + sx0, sx0, sx1 - sx0, sp);
            return;
        }
        float fy = static_cast<float>(y) + 0.5f;
        for (int x = sx0; x < sx1; ++x) {
            float fx = static_cast<float>(x) + 0.5f;
            uint8_t clip_cov = has_rounded_clip ? cm.coverage(fx, fy) : 255u;
            if (clip_cov == 0u) continue;

            float d = sd_rounded_box4(fx - cx, py, hx, hy, r_tr, r_br, r_tl, r_bl);
            if (d >= 0.5f) continue;

            uint8_t cov = (d <= -0.5f) ? 255u : static_cast<uint8_t>((0.5f - d) * 255.0f + 0.5f);
            cov = mul_u8(cov, clip_cov);
            if (has_border && d > -bw) {
                blend_u8(row[x], br_u8, bg_u8, bb_u8, mul_u8(ba_u8, cov));
            } else {
                uint8_t fr = row_r, fg = row_g, fb = row_b, fa = row_a;
                if (q.gradient == GradientDirection::Checkerboard) {
                    const int cx_idx = static_cast<int>(std::floor((fx - checker_origin_x) / checker_cell_px));
                    if ((cx_idx ^ row_par) & 1) {
                        fr = er_u8; fg = eg_u8; fb = eb_u8; fa = ea_u8;
                    }
                } else if (q.gradient == GradientDirection::Horizontal) {
                    float gt = std::clamp((fx - x0) * inv_w, 0.0f, 1.0f);
                    fr = to_u8(q.background.r + (q.background_end.r - q.background.r) * gt);
                    fg = to_u8(q.background.g + (q.background_end.g - q.background.g) * gt);
                    fb = to_u8(q.background.b + (q.background_end.b - q.background.b) * gt);
                    fa = to_u8(q.background.a + (q.background_end.a - q.background.a) * gt);
                }
                if (fa > 0) {
                    blend_u8(row[x], fr, fg, fb, mul_u8(fa, cov));
                }
            }
        }
    };

    for (int y = iy0; y < iy1; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * width_;
        const float fy = static_cast<float>(y) + 0.5f;
        const float py = fy - cy;
        const int row_par = (q.gradient == GradientDirection::Checkerboard)
            ? (static_cast<int>(std::floor((fy - checker_origin_y) / checker_cell_px)) & 1)
            : 0;

        uint8_t row_r = sr_u8, row_g = sg_u8, row_b = sb_u8, row_a = sa_u8;
        if (q.gradient == GradientDirection::Vertical) {
            float gt = std::clamp((fy - y0) * inv_h, 0.0f, 1.0f);
            row_r = to_u8(q.background.r + (q.background_end.r - q.background.r) * gt);
            row_g = to_u8(q.background.g + (q.background_end.g - q.background.g) * gt);
            row_b = to_u8(q.background.b + (q.background_end.b - q.background.b) * gt);
            row_a = to_u8(q.background.a + (q.background_end.a - q.background.a) * gt);
        }

        if (y >= safe_y0 && y < safe_y1 && safe_x1 > safe_x0 && q.gradient != GradientDirection::Horizontal) {
            draw_sdf_span(row, ix0, safe_x0, y, py, row_par, row_r, row_g, row_b, row_a);
            if (q.gradient == GradientDirection::Checkerboard) {
                simd_ops_->checkerboard_span(row + safe_x0, safe_x0, safe_x1 - safe_x0,
                                             checker_origin_x, checker_cell_px, row_par,
                                             sr_u8, sg_u8, sb_u8, sa_u8,
                                             er_u8, eg_u8, eb_u8, ea_u8);
            } else {
                simd_ops_->fill_span(row + safe_x0, safe_x1 - safe_x0, row_r, row_g, row_b, row_a);
            }
            draw_sdf_span(row, safe_x1, ix1, y, py, row_par, row_r, row_g, row_b, row_a);
        } else {
            draw_sdf_span(row, ix0, ix1, y, py, row_par, row_r, row_g, row_b, row_a);
        }
    }
}

void SoftwareBackend::draw_shadow(const ShadowPrimitive& sp, const ClipMaskPx& cm, float scale) {
    const uint8_t sr = to_u8(sp.shadow.color.r);
    const uint8_t sg = to_u8(sp.shadow.color.g);
    const uint8_t sb = to_u8(sp.shadow.color.b);
    const uint8_t sa = to_u8(sp.shadow.color.a);
    if (sa == 0) return;

    float blur_px = std::max(0.0f, sp.shadow.blur * scale);
    float spread_px = sp.shadow.spread * scale;
    float sigma = std::max(0.5f, blur_px * 0.5f);
    float inv_sigma = 1.0f / (sigma * 1.15f);
    const ShadowLut& lut = shadow_lut();
    const bool has_rclip = cm.has_any_rounded();

    if (sp.shadow.inset) {
        // Inner sunken shadow clipped strictly to `sp.bounds` (with `sp.corner_radii`)
        const float ox = sp.bounds.x * scale;
        const float oy = sp.bounds.y * scale;
        const float ow = sp.bounds.w * scale;
        const float oh = sp.bounds.h * scale;
        int ix0 = std::max(0, static_cast<int>(std::floor(std::max(ox, cm.scissor.x))));
        int iy0 = std::max(0, static_cast<int>(std::floor(std::max(oy, cm.scissor.y))));
        int ix1 = std::min(width_, static_cast<int>(std::ceil(std::min(ox + ow, cm.scissor.right()))));
        int iy1 = std::min(height_, static_cast<int>(std::ceil(std::min(oy + oh, cm.scissor.bottom()))));
        if (ix1 <= ix0 || iy1 <= iy0) return;

        const float or_tr = sp.corner_radii.tr * scale;
        const float or_br = sp.corner_radii.br * scale;
        const float or_tl = sp.corner_radii.tl * scale;
        const float or_bl = sp.corner_radii.bl * scale;
        const float ocx = ox + ow * 0.5f;
        const float ocy = oy + oh * 0.5f;
        const float ohx = ow * 0.5f;
        const float ohy = oh * 0.5f;

        // Cavity box shifted by `offset` and shrunk by `spread`
        const float cx0 = ox + sp.shadow.offset.x * scale + spread_px;
        const float cy0 = oy + sp.shadow.offset.y * scale + spread_px;
        const float cw  = std::max(0.0f, ow - spread_px * 2.0f);
        const float ch  = std::max(0.0f, oh - spread_px * 2.0f);
        const float ccx = cx0 + cw * 0.5f;
        const float ccy = cy0 + ch * 0.5f;
        const float chx = cw * 0.5f;
        const float chy = ch * 0.5f;
        const float cr_tr = std::max(0.0f, or_tr - spread_px);
        const float cr_br = std::max(0.0f, or_br - spread_px);
        const float cr_tl = std::max(0.0f, or_tl - spread_px);
        const float cr_bl = std::max(0.0f, or_bl - spread_px);

        for (int y = iy0; y < iy1; ++y) {
            uint32_t* row = pixels_ + static_cast<size_t>(y) * width_;
            const float fy = static_cast<float>(y) + 0.5f;
            for (int x = ix0; x < ix1; ++x) {
                const float fx = static_cast<float>(x) + 0.5f;
                uint8_t clip_cov = has_rclip ? cm.coverage(fx, fy) : 255u;
                if (clip_cov == 0u) continue;

                const float d_outer = sd_rounded_box4(fx - ocx, fy - ocy, ohx, ohy, or_tr, or_br, or_tl, or_bl);
                if (d_outer >= 0.5f) continue;
                const uint8_t outer_cov = (d_outer <= -0.5f)
                    ? 255u
                    : static_cast<uint8_t>((0.5f - d_outer) * 255.0f + 0.5f);

                const float d_cav = sd_rounded_box4(fx - ccx, fy - ccy, chx, chy, cr_tr, cr_br, cr_tl, cr_bl);
                // lut(-u) evaluates 0.5 + 0.5*tanh(u): 255 outside/near cavity edge, fading to 0 deep inside!
                const uint8_t t = lut.lookup(-d_cav * inv_sigma);
                if (t == 0u) continue;
                const uint8_t eff_a = mul_u8(mul_u8(sa, t), mul_u8(outer_cov, clip_cov));
                blend_u8(row[x], sr, sg, sb, eff_a);
            }
        }
        return;
    }

    float pad = sigma * 3.5f + 2.0f;
    float bx = (sp.bounds.x + sp.shadow.offset.x) * scale - spread_px;
    float by = (sp.bounds.y + sp.shadow.offset.y) * scale - spread_px;
    float bw = std::max(1.0f, sp.bounds.w * scale + spread_px * 2.0f);
    float bh = std::max(1.0f, sp.bounds.h * scale + spread_px * 2.0f);

    int ix0 = std::max(0, static_cast<int>(std::floor(std::max(bx - pad, cm.scissor.x))));
    int iy0 = std::max(0, static_cast<int>(std::floor(std::max(by - pad, cm.scissor.y))));
    int ix1 = std::min(width_, static_cast<int>(std::ceil(std::min(bx + bw + pad, cm.scissor.right()))));
    int iy1 = std::min(height_, static_cast<int>(std::ceil(std::min(by + bh + pad, cm.scissor.bottom()))));
    if (ix1 <= ix0 || iy1 <= iy0) return;

    float r_tr = std::max(0.0f, sp.corner_radii.tr * scale + spread_px);
    float r_br = std::max(0.0f, sp.corner_radii.br * scale + spread_px);
    float r_tl = std::max(0.0f, sp.corner_radii.tl * scale + spread_px);
    float r_bl = std::max(0.0f, sp.corner_radii.bl * scale + spread_px);
    float max_r = std::max({r_tr, r_br, r_tl, r_bl});

    float cx = bx + bw * 0.5f;
    float cy = by + bh * 0.5f;
    float hx = bw * 0.5f;
    float hy = bh * 0.5f;

    float core_inset = max_r + sigma * 3.5f;
    int core_x0 = std::clamp(static_cast<int>(std::ceil(bx + core_inset)), ix0, ix1);
    int core_x1 = std::clamp(static_cast<int>(std::floor(bx + bw - core_inset)), core_x0, ix1);
    int core_y0 = std::clamp(static_cast<int>(std::ceil(by + core_inset)), iy0, iy1);
    int core_y1 = std::clamp(static_cast<int>(std::floor(by + bh - core_inset)), core_y0, iy1);
    if (has_rclip) { core_x1 = core_x0; }

    auto shadow_span = [&](uint32_t* row, int sx0, int sx1, int y, float py) {
        float fy = static_cast<float>(y) + 0.5f;
        for (int x = sx0; x < sx1; ++x) {
            float fx = static_cast<float>(x) + 0.5f;
            uint8_t clip_cov = has_rclip ? cm.coverage(fx, fy) : 255u;
            if (clip_cov == 0u) continue;
            float d = sd_rounded_box4(fx - cx, py, hx, hy, r_tr, r_br, r_tl, r_bl);
            uint8_t t = lut.lookup(d * inv_sigma);
            if (t == 0) continue;
            blend_u8(row[x], sr, sg, sb, mul_u8(mul_u8(sa, t), clip_cov));
        }
    };

    for (int y = iy0; y < iy1; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * width_;
        float py = (static_cast<float>(y) + 0.5f) - cy;
        if (y >= core_y0 && y < core_y1 && core_x1 > core_x0) {
            shadow_span(row, ix0, core_x0, y, py);
            simd_ops_->fill_span(row + core_x0, core_x1 - core_x0, sr, sg, sb, sa);
            shadow_span(row, core_x1, ix1, y, py);
        } else {
            shadow_span(row, ix0, ix1, y, py);
        }
    }
}

void SoftwareBackend::draw_texture(const TextureQuadPrimitive& tq, const ClipMaskPx& cm, float scale) {
    if (!owns_texture(tq.texture)) return;
    auto it = shared_dev_->textures.find(tq.texture.id);
    if (it == shared_dev_->textures.end()) return;
    const SoftTexture& st = it->second;
    if (st.width <= 0 || st.height <= 0) return;

    float x0 = tq.bounds.x * scale;
    float y0 = tq.bounds.y * scale;
    float w  = tq.bounds.w * scale;
    float h  = tq.bounds.h * scale;
    if (w <= 0.0f || h <= 0.0f) return;

    auto clamp_floor_i = [](float v, int max_v) noexcept -> int {
        if (!std::isfinite(v)) return 0;
        const double d = std::floor(static_cast<double>(v));
        if (d <= 0.0) return 0;
        if (d >= static_cast<double>(max_v)) return max_v;
        return static_cast<int>(d);
    };
    auto clamp_ceil_i = [](float v, int max_v) noexcept -> int {
        if (!std::isfinite(v)) return 0;
        const double d = std::ceil(static_cast<double>(v));
        if (d <= 0.0) return 0;
        if (d >= static_cast<double>(max_v)) return max_v;
        return static_cast<int>(d);
    };
    int ix0 = clamp_floor_i(std::max(x0, cm.scissor.x), width_);
    int iy0 = clamp_floor_i(std::max(y0, cm.scissor.y), height_);
    int ix1 = clamp_ceil_i(std::min(x0 + w, cm.scissor.right()), width_);
    int iy1 = clamp_ceil_i(std::min(y0 + h, cm.scissor.bottom()), height_);
    if (ix1 <= ix0 || iy1 <= iy0) return;

    const bool has_rounded_clip = cm.has_any_rounded();
    const bool premul = (tq.alpha_mode == AlphaMode::Premultiplied);
    const uint8_t tr = to_u8(tq.tint.r);
    const uint8_t tg = to_u8(tq.tint.g);
    const uint8_t tb = to_u8(tq.tint.b);
    const uint8_t ta = to_u8(tq.tint.a);
    if (ta == 0) return;
    const bool white_tint = (tr == 255 && tg == 255 && tb == 255 && ta == 255);

    const double u_scale = (static_cast<double>(tq.uv_rect.w) * st.width) / static_cast<double>(w);
    const double v_scale = (static_cast<double>(tq.uv_rect.h) * st.height) / static_cast<double>(h);
    const int64_t du_fp = static_cast<int64_t>(u_scale * 65536.0);
    const int64_t u_start_fp = static_cast<int64_t>(
        (static_cast<double>(tq.uv_rect.x) * st.width + (static_cast<double>(ix0) + 0.5 - x0) * u_scale) * 65536.0);
    const int64_t max_sx = static_cast<int64_t>(st.width - 1);
    const int64_t max_sy = static_cast<int64_t>(st.height - 1);
    const int span_w = ix1 - ix0;
    const int64_t sx_first = (u_start_fp >> 16);
    const bool is_1to1_unclamped = !has_rounded_clip &&
                                   (std::fabs(u_scale - 1.0) <= 1e-4) &&
                                   (sx_first >= 0) &&
                                   (sx_first <= static_cast<int64_t>(st.width) - static_cast<int64_t>(span_w));

    if (st.format == TextureFormat::R8Unorm && st.rgba8.empty() && !st.raw_storage.empty()) {
        for (int y = iy0; y < iy1; ++y) {
            const double sy_d = static_cast<double>(tq.uv_rect.y) * st.height + (static_cast<double>(y) + 0.5 - y0) * v_scale;
            int sy = static_cast<int>(std::clamp<int64_t>(std::isfinite(sy_d) ? static_cast<int64_t>(sy_d) : 0, 0, max_sy));
            const uint8_t* src_r8_row = st.raw_storage.data() + static_cast<size_t>(sy) * static_cast<size_t>(st.width);
            uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_;
            if (is_1to1_unclamped) {
                const uint8_t* cov_span = src_r8_row + static_cast<size_t>(sx_first);
                if (ta == 255u) {
                    for (int i = 0; i < span_w; ++i) {
                        const uint8_t a = cov_span[i];
                        if (a == 255u) {
                            dst_row[ix0 + i] = pack_bgra(tr, tg, tb, 255u);
                        } else if (a > 0u) {
                            blend_u8(dst_row[ix0 + i], tr, tg, tb, a);
                        }
                    }
                } else {
                    for (int i = 0; i < span_w; ++i) {
                        const uint8_t a = mul_u8(cov_span[i], ta);
                        if (a > 0u) {
                            blend_u8(dst_row[ix0 + i], tr, tg, tb, a);
                        }
                    }
                }
                continue;
            }
            int64_t u_fp = u_start_fp;
            const float fy = static_cast<float>(y) + 0.5f;
            for (int x = ix0; x < ix1; ++x) {
                int sx = static_cast<int>(std::clamp<int64_t>(u_fp >> 16, 0, max_sx));
                u_fp += du_fp;
                const uint8_t cov = src_r8_row[static_cast<size_t>(sx)];
                if (cov == 0u) continue;
                const uint8_t clip_cov = has_rounded_clip ? cm.coverage(static_cast<float>(x) + 0.5f, fy) : 255u;
                if (clip_cov == 0u) continue;
                blend_u8(dst_row[x], tr, tg, tb, mul_u8(mul_u8(cov, ta), clip_cov));
            }
        }
        return;
    }

    if (st.rgba8.empty()) return;

    for (int y = iy0; y < iy1; ++y) {
        const double sy_d = static_cast<double>(tq.uv_rect.y) * st.height + (static_cast<double>(y) + 0.5 - y0) * v_scale;
        int sy = static_cast<int>(std::clamp<int64_t>(std::isfinite(sy_d) ? static_cast<int64_t>(sy_d) : 0, 0, max_sy));
        const uint8_t* src_row = st.rgba8.data() + static_cast<size_t>(sy) * st.width * 4;
        uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_;
        if (is_1to1_unclamped) {
            simd_ops_->blit_rgba8_1to1(dst_row + ix0,
                                       src_row + static_cast<size_t>(sx_first) * 4u,
                                       span_w, tr, tg, tb, ta, premul);
            continue;
        }
        int64_t u_fp = u_start_fp;
        float fy = static_cast<float>(y) + 0.5f;

        if (white_tint && !has_rounded_clip && !premul) {
            for (int x = ix0; x < ix1; ++x) {
                int sx = static_cast<int>(std::clamp<int64_t>(u_fp >> 16, 0, max_sx));
                u_fp += du_fp;
                const uint8_t* p = src_row + static_cast<size_t>(sx) * 4u;
                uint8_t a = p[3];
                if (a == 255) {
                    dst_row[x] = pack_bgra(p[0], p[1], p[2], 255);
                } else if (a > 0) {
                    blend_u8(dst_row[x], p[0], p[1], p[2], a);
                }
            }
        } else {
            for (int x = ix0; x < ix1; ++x) {
                int sx = static_cast<int>(std::clamp<int64_t>(u_fp >> 16, 0, max_sx));
                u_fp += du_fp;
                const uint8_t* p = src_row + static_cast<size_t>(sx) * 4u;
                if (p[3] == 0 && !premul) continue;
                uint8_t clip_cov = has_rounded_clip ? cm.coverage(static_cast<float>(x) + 0.5f, fy) : 255u;
                if (clip_cov == 0u) continue;
                if (premul) {
                    uint8_t eff_cov = mul_u8(ta, clip_cov);
                    blend_premul_u8(dst_row[x],
                                    mul_u8(mul_u8(p[0], tr), eff_cov),
                                    mul_u8(mul_u8(p[1], tg), eff_cov),
                                    mul_u8(mul_u8(p[2], tb), eff_cov),
                                    mul_u8(p[3], eff_cov));
                } else {
                    uint8_t a = mul_u8(mul_u8(p[3], ta), clip_cov);
                    blend_u8(dst_row[x], mul_u8(p[0], tr), mul_u8(p[1], tg), mul_u8(p[2], tb), a);
                }
            }
        }
    }
}

void SoftwareBackend::draw_msdf_icon(const MsdfIconPrimitive& icon, const ClipMaskPx& cm, float scale) {
    if (!owns_texture(icon.texture)) return;
    auto it = shared_dev_->textures.find(icon.texture.id);
    if (it == shared_dev_->textures.end()) return;
    const SoftTexture& st = it->second;
    if (st.width <= 0 || st.height <= 0 || st.rgba8.empty()) return;

    float x0 = icon.bounds.x * scale;
    float y0 = icon.bounds.y * scale;
    float w  = icon.bounds.w * scale;
    float h  = icon.bounds.h * scale;
    if (w <= 0.0f || h <= 0.0f) return;

    int ix0 = std::max(0, static_cast<int>(std::floor(std::max(x0, cm.scissor.x))));
    int iy0 = std::max(0, static_cast<int>(std::floor(std::max(y0, cm.scissor.y))));
    int ix1 = std::min(width_, static_cast<int>(std::ceil(std::min(x0 + w, cm.scissor.right()))));
    int iy1 = std::min(height_, static_cast<int>(std::ceil(std::min(y0 + h, cm.scissor.bottom()))));
    if (ix1 <= ix0 || iy1 <= iy0) return;

    float src_w = std::max(1.0f, icon.uv_rect.w * static_cast<float>(st.width));
    float src_h = std::max(1.0f, icon.uv_rect.h * static_cast<float>(st.height));
    float screen_px_range = std::max(1.0f, 0.5f * (w / src_w + h / src_h) * icon.px_range);

    const uint8_t tr = to_u8(icon.tint.r);
    const uint8_t tg = to_u8(icon.tint.g);
    const uint8_t tb = to_u8(icon.tint.b);
    const uint8_t ta = to_u8(icon.tint.a);
    const bool has_rclip = cm.has_any_rounded();

    auto sample_bilinear = [&](float u, float v, float& r, float& g, float& b) {
        float fx = std::clamp(u * static_cast<float>(st.width) - 0.5f, 0.0f, static_cast<float>(st.width - 1));
        float fy = std::clamp(v * static_cast<float>(st.height) - 0.5f, 0.0f, static_cast<float>(st.height - 1));
        int x_lo = static_cast<int>(fx);
        int y_lo = static_cast<int>(fy);
        int x_hi = std::min(st.width - 1, x_lo + 1);
        int y_hi = std::min(st.height - 1, y_lo + 1);
        float tx = fx - static_cast<float>(x_lo);
        float ty = fy - static_cast<float>(y_lo);

        const uint8_t* p00 = &st.rgba8[(static_cast<size_t>(y_lo) * st.width + x_lo) * 4];
        const uint8_t* p10 = &st.rgba8[(static_cast<size_t>(y_lo) * st.width + x_hi) * 4];
        const uint8_t* p01 = &st.rgba8[(static_cast<size_t>(y_hi) * st.width + x_lo) * 4];
        const uint8_t* p11 = &st.rgba8[(static_cast<size_t>(y_hi) * st.width + x_hi) * 4];

        auto bilerp = [&](int ch) {
            float top = p00[ch] * (1.0f - tx) + p10[ch] * tx;
            float bot = p01[ch] * (1.0f - tx) + p11[ch] * tx;
            return (top * (1.0f - ty) + bot * ty) * (1.0f / 255.0f);
        };
        r = bilerp(0);
        g = bilerp(1);
        b = bilerp(2);
    };

    for (int y = iy0; y < iy1; ++y) {
        uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_;
        float fy = static_cast<float>(y) + 0.5f;
        float lv = (fy - y0) / h;
        float v = icon.uv_rect.y + lv * icon.uv_rect.h;
        for (int x = ix0; x < ix1; ++x) {
            float fx = static_cast<float>(x) + 0.5f;
            uint8_t clip_cov = has_rclip ? cm.coverage(fx, fy) : 255u;
            if (clip_cov == 0u) continue;
            float lu = (fx - x0) / w;
            float u = icon.uv_rect.x + lu * icon.uv_rect.w;
            float r, g, b;
            sample_bilinear(u, v, r, g, b);
            float sd = std::max(std::min(r, g), std::min(std::max(r, g), b));
            float alpha = std::clamp(screen_px_range * (sd - 0.5f) + 0.5f, 0.0f, 1.0f);
            if (alpha > 0.001f) {
                blend_u8(dst_row[x], tr, tg, tb, mul_u8(mul_u8(ta, to_u8(alpha)), clip_cov));
            }
        }
    }
}

void SoftwareBackend::draw_cpu_fb(const CpuFramebufferPrimitive& fb, const ClipMaskPx& cm, float scale) {
    if (!fb.view.valid()) return;
    float x0 = fb.bounds.x * scale;
    float y0 = fb.bounds.y * scale;
    float w  = fb.bounds.w * scale;
    float h  = fb.bounds.h * scale;
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(w) || !std::isfinite(h) || w <= 0.0f || h <= 0.0f) {
        return;
    }

    auto clamp_floor_i = [](float v, int max_v) noexcept -> int {
        if (!std::isfinite(v)) return 0;
        const double d = std::floor(static_cast<double>(v));
        if (d <= 0.0) return 0;
        if (d >= static_cast<double>(max_v)) return max_v;
        return static_cast<int>(d);
    };
    auto clamp_ceil_i = [](float v, int max_v) noexcept -> int {
        if (!std::isfinite(v)) return 0;
        const double d = std::ceil(static_cast<double>(v));
        if (d <= 0.0) return 0;
        if (d >= static_cast<double>(max_v)) return max_v;
        return static_cast<int>(d);
    };
    int ix0 = clamp_floor_i(std::max(x0, cm.scissor.x), width_);
    int iy0 = clamp_floor_i(std::max(y0, cm.scissor.y), height_);
    int ix1 = clamp_ceil_i(std::min(x0 + w, cm.scissor.right()), width_);
    int iy1 = clamp_ceil_i(std::min(y0 + h, cm.scissor.bottom()), height_);
    if (ix1 <= ix0 || iy1 <= iy0) return;

    const double u_scale = static_cast<double>(fb.view.width) / static_cast<double>(w);
    const double v_scale = static_cast<double>(fb.view.height) / static_cast<double>(h);
    const int64_t du_fp = static_cast<int64_t>(u_scale * 65536.0);
    const int64_t u_start_fp = static_cast<int64_t>((static_cast<double>(ix0) + 0.5 - x0) * u_scale * 65536.0);
    const int64_t max_sx = static_cast<int64_t>(fb.view.width - 1);
    const int64_t max_sy = static_cast<int64_t>(fb.view.height - 1);
    const bool premul = (fb.view.alpha_mode == AlphaMode::Premultiplied);
    const bool has_rclip = cm.has_any_rounded();
    const int span_w = ix1 - ix0;
    const int64_t sx_first = (u_start_fp >> 16);
    const bool is_1to1_unclamped = !has_rclip &&
                                   (std::fabs(u_scale - 1.0) <= 1e-4) &&
                                   (sx_first >= 0) &&
                                   (sx_first <= static_cast<int64_t>(fb.view.width) - static_cast<int64_t>(span_w));

    for (int y = iy0; y < iy1; ++y) {
        float fy = static_cast<float>(y) + 0.5f;
        const double sy_d = (static_cast<double>(y) + 0.5 - y0) * v_scale;
        int sy = static_cast<int>(std::clamp<int64_t>(std::isfinite(sy_d) ? static_cast<int64_t>(sy_d) : 0, 0, max_sy));
        const uint8_t* src_row = fb.view.rgba8_pixels + static_cast<size_t>(sy) * static_cast<size_t>(fb.view.stride_bytes);
        uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_;
        if (is_1to1_unclamped) {
            simd_ops_->blit_rgba8_1to1(dst_row + ix0,
                                       src_row + static_cast<size_t>(sx_first) * 4u,
                                       span_w, 255, 255, 255, 255, premul);
            continue;
        }
        int64_t u_fp = u_start_fp;
        for (int x = ix0; x < ix1; ++x) {
            int sx = static_cast<int>(std::clamp<int64_t>(u_fp >> 16, 0, max_sx));
            u_fp += du_fp;
            uint8_t clip_cov = has_rclip ? cm.coverage(static_cast<float>(x) + 0.5f, fy) : 255u;
            if (clip_cov == 0u) continue;
            const uint8_t* p = src_row + static_cast<size_t>(sx) * 4u;
            if (premul) {
                blend_premul_u8(dst_row[x],
                                mul_u8(p[0], clip_cov),
                                mul_u8(p[1], clip_cov),
                                mul_u8(p[2], clip_cov),
                                mul_u8(p[3], clip_cov));
            } else {
                blend_u8(dst_row[x], p[0], p[1], p[2], mul_u8(p[3], clip_cov));
            }
        }
    }
}

void SoftwareBackend::draw_line(const LinePrimitive& ln, const ClipMaskPx& cm, float scale) {
    float x0 = ln.p0.x * scale, y0 = ln.p0.y * scale;
    float x1 = ln.p1.x * scale, y1 = ln.p1.y * scale;
    float half_t = std::max(0.5f, ln.thickness * scale * 0.5f);

    int min_x = std::max(0, static_cast<int>(std::floor(std::max(std::min(x0, x1) - half_t - 1.0f, cm.scissor.x))));
    int min_y = std::max(0, static_cast<int>(std::floor(std::max(std::min(y0, y1) - half_t - 1.0f, cm.scissor.y))));
    int max_x = std::min(width_, static_cast<int>(std::ceil(std::min(std::max(x0, x1) + half_t + 1.0f, cm.scissor.right()))));
    int max_y = std::min(height_, static_cast<int>(std::ceil(std::min(std::max(y0, y1) + half_t + 1.0f, cm.scissor.bottom()))));

    const uint8_t lr = to_u8(ln.color.r);
    const uint8_t lg = to_u8(ln.color.g);
    const uint8_t lb = to_u8(ln.color.b);
    const uint8_t la = to_u8(ln.color.a);
    const bool has_rclip = cm.has_any_rounded();

    float dx = x1 - x0, dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    for (int y = min_y; y < max_y; ++y) {
        uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_;
        float py = static_cast<float>(y) + 0.5f;
        for (int x = min_x; x < max_x; ++x) {
            float px = static_cast<float>(x) + 0.5f;
            uint8_t clip_cov = has_rclip ? cm.coverage(px, py) : 255u;
            if (clip_cov == 0u) continue;
            float t = len2 > 1e-5f ? std::clamp(((px - x0) * dx + (py - y0) * dy) / len2, 0.0f, 1.0f) : 0.0f;
            float cx = x0 + dx * t - px;
            float cy = y0 + dy * t - py;
            float dist = std::sqrt(cx * cx + cy * cy);
            float cov = std::clamp(half_t + 0.5f - dist, 0.0f, 1.0f);
            if (cov > 0.001f) {
                blend_u8(dst_row[x], lr, lg, lb, mul_u8(mul_u8(la, to_u8(cov)), clip_cov));
            }
        }
    }
}

void SoftwareBackend::draw_triangle_mesh(const TriangleMeshPrimitive& mesh,
                                         const std::vector<PathVertex>& verts,
                                         const ClipMaskPx& cm, float scale) {
    const size_t first_v = static_cast<size_t>(mesh.first_vertex);
    const size_t count_v = static_cast<size_t>(mesh.vertex_count);
    if (count_v < 3 || first_v > verts.size() || count_v > verts.size() - first_v) return;
    const bool has_rclip = cm.has_any_rounded();

    for (size_t i = first_v; i + 2 < first_v + count_v; i += 3) {
        PathVertex v0 = verts[i];
        PathVertex v1 = verts[i + 1];
        PathVertex v2 = verts[i + 2];
        v0.pos = {v0.pos.x * scale, v0.pos.y * scale};
        v1.pos = {v1.pos.x * scale, v1.pos.y * scale};
        v2.pos = {v2.pos.x * scale, v2.pos.y * scale};

        float area = (v1.pos.x - v0.pos.x) * (v2.pos.y - v0.pos.y) -
                     (v1.pos.y - v0.pos.y) * (v2.pos.x - v0.pos.x);
        if (std::fabs(area) <= 1e-5f) continue;
        if (area < 0.0f) {
            std::swap(v1, v2);
            area = -area;
        }
        const float inv_area = 1.0f / area;

        const float min_fx = std::min({v0.pos.x, v1.pos.x, v2.pos.x});
        const float min_fy = std::min({v0.pos.y, v1.pos.y, v2.pos.y});
        const float max_fx = std::max({v0.pos.x, v1.pos.x, v2.pos.x});
        const float max_fy = std::max({v0.pos.y, v1.pos.y, v2.pos.y});

        const int ix0 = std::max(0, static_cast<int>(std::floor(std::max(min_fx, cm.scissor.x))));
        const int iy0 = std::max(0, static_cast<int>(std::floor(std::max(min_fy, cm.scissor.y))));
        const int ix1 = std::min(width_, static_cast<int>(std::ceil(std::min(max_fx, cm.scissor.right()))));
        const int iy1 = std::min(height_, static_cast<int>(std::ceil(std::min(max_fy, cm.scissor.bottom()))));
        if (ix1 <= ix0 || iy1 <= iy0) continue;

        const bool same_color =
            (v0.color.r == v1.color.r && v1.color.r == v2.color.r &&
             v0.color.g == v1.color.g && v1.color.g == v2.color.g &&
             v0.color.b == v1.color.b && v1.color.b == v2.color.b &&
             v0.color.a == v1.color.a && v1.color.a == v2.color.a);
        const uint8_t cr = to_u8(v0.color.r);
        const uint8_t cg = to_u8(v0.color.g);
        const uint8_t cb = to_u8(v0.color.b);
        const uint8_t ca = to_u8(v0.color.a);

        // Top-left fill rule prevents double-blending along shared internal mesh edges.
        auto is_top_left = [](Vec2 a, Vec2 b) -> bool {
            const float dy = b.y - a.y;
            const float dx = b.x - a.x;
            return (dy < 0.0f) || (std::fabs(dy) <= 1e-6f && dx > 0.0f);
        };
        const float bias0 = is_top_left(v1.pos, v2.pos) ? 0.0f : -1e-5f;
        const float bias1 = is_top_left(v2.pos, v0.pos) ? 0.0f : -1e-5f;
        const float bias2 = is_top_left(v0.pos, v1.pos) ? 0.0f : -1e-5f;

        for (int y = iy0; y < iy1; ++y) {
            uint32_t* dst_row = pixels_ + static_cast<size_t>(y) * width_;
            const float py = static_cast<float>(y) + 0.5f;
            for (int x = ix0; x < ix1; ++x) {
                const float px = static_cast<float>(x) + 0.5f;
                const float w0 = (v2.pos.x - v1.pos.x) * (py - v1.pos.y) - (v2.pos.y - v1.pos.y) * (px - v1.pos.x);
                const float w1 = (v0.pos.x - v2.pos.x) * (py - v2.pos.y) - (v0.pos.y - v2.pos.y) * (px - v2.pos.x);
                const float w2 = (v1.pos.x - v0.pos.x) * (py - v0.pos.y) - (v1.pos.y - v0.pos.y) * (px - v0.pos.x);
                if (w0 < bias0 || w1 < bias1 || w2 < bias2) continue;

                const uint8_t clip_cov = has_rclip ? cm.coverage(px, py) : 255u;
                if (clip_cov == 0u) continue;

                if (same_color) {
                    blend_u8(dst_row[x], cr, cg, cb, mul_u8(ca, clip_cov));
                } else {
                    const float b0 = w0 * inv_area;
                    const float b1 = w1 * inv_area;
                    const float b2 = std::max(0.0f, 1.0f - b0 - b1);
                    const float a = v0.color.a * b0 + v1.color.a * b1 + v2.color.a * b2;
                    if (a <= 0.001f) continue;
                    const float r = v0.color.r * b0 + v1.color.r * b1 + v2.color.r * b2;
                    const float g = v0.color.g * b0 + v1.color.g * b1 + v2.color.g * b2;
                    const float b = v0.color.b * b0 + v1.color.b * b1 + v2.color.b * b2;
                    blend_u8(dst_row[x], to_u8(r), to_u8(g), to_u8(b), mul_u8(to_u8(a), clip_cov));
                }
            }
        }
    }
}

Status SoftwareBackend::present(bool /*vsync*/) {
    if (!pixels_ || width_ <= 0 || height_ <= 0 || last_dirty_px_.empty()) return Status::Ok();
    int dx0 = std::max(0, static_cast<int>(std::floor(last_dirty_px_.x)));
    int dy0 = std::max(0, static_cast<int>(std::floor(last_dirty_px_.y)));
    int dx1 = std::min(width_, static_cast<int>(std::ceil(last_dirty_px_.right())));
    int dy1 = std::min(height_, static_cast<int>(std::ceil(last_dirty_px_.bottom())));
    int dw = dx1 - dx0;
    int dh = dy1 - dy0;
    if (dw <= 0 || dh <= 0) return Status::Ok();

    if (custom_present_) {
        custom_present_(pixels_, width_, height_, dx0, dy0, dw, dh);
        return Status::Ok();
    }

#ifdef _WIN32
    if (!hwnd_) return Status::Ok();
    HWND hwnd = static_cast<HWND>(hwnd_);
    HDC hdc = GetDC(hwnd);
    if (!hdc) return Status::error(StatusCode::PlatformError, "GetDC failed during software present");
    if (mem_dc_) {
        BitBlt(hdc, dx0, dy0, dw, dh, static_cast<HDC>(mem_dc_), dx0, dy0, SRCCOPY);
    } else {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width_;
        bmi.bmiHeader.biHeight = -height_;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(hdc, dx0, dy0, dw, dh, dx0, height_ - dy1, 0, height_,
                          pixels_, &bmi, DIB_RGB_COLORS);
    }
    ReleaseDC(hwnd, hdc);
#elif defined(__linux__) && defined(PRISMAUI_HAS_X11)
    if (!native_display_ || !hwnd_) return Status::Ok();
    Display* dpy = static_cast<Display*>(native_display_);
    ::Window win = static_cast<::Window>(reinterpret_cast<uintptr_t>(hwnd_));
    int screen = DefaultScreen(dpy);
    XImage* img = XCreateImage(
        dpy, DefaultVisual(dpy, screen), static_cast<unsigned int>(DefaultDepth(dpy, screen)),
        ZPixmap, 0, reinterpret_cast<char*>(pixels_),
        static_cast<unsigned int>(width_), static_cast<unsigned int>(height_), 32,
        width_ * 4);
    if (img) {
        GC gc = XCreateGC(dpy, win, 0, nullptr);
        if (gc) {
            XPutImage(dpy, win, gc, img, dx0, dy0, dx0, dy0,
                      static_cast<unsigned int>(dw), static_cast<unsigned int>(dh));
            XFreeGC(dpy, gc);
        }
        img->data = nullptr;
        XDestroyImage(img);
        XFlush(dpy);
    }
#endif
    return Status::Ok();
}

TextureHandle SoftwareBackend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool SoftwareBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                           const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle SoftwareBackend::create_texture(const TextureDesc& desc) {
    if (desc.width <= 0 || desc.height <= 0 || desc.width > 16384 || desc.height > 16384 || !shared_dev_) return {};
    const int bpp = bytes_per_pixel(desc.format);
    const uint64_t id = shared_dev_->next_tex_id++;

    SoftTexture st{};
    st.width = desc.width;
    st.height = desc.height;
    st.format = desc.format;
    if (desc.format != TextureFormat::R8Unorm) {
        st.rgba8.resize(static_cast<size_t>(desc.width) * static_cast<size_t>(desc.height) * 4, 0);
    }
    st.raw_storage.resize(static_cast<size_t>(desc.width) * static_cast<size_t>(desc.height) * static_cast<size_t>(bpp), 0);

    shared_dev_->textures[id] = std::move(st);
    TextureHandle th{
        id,
        reinterpret_cast<void*>(static_cast<uintptr_t>(id)),
        desc.width,
        desc.height,
        device_epoch(),
        desc.format,
        false
    };
    if (desc.initial_data) {
        update_texture(th, 0, 0, desc.width, desc.height, desc.initial_data,
                       desc.initial_stride_bytes > 0 ? desc.initial_stride_bytes : (desc.width * bpp));
    }
    return th;
}

bool SoftwareBackend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                     const void* data, int stride_bytes) {
    if (!owns_texture(tex) || !data || w <= 0 || h <= 0 || !shared_dev_) return false;
    auto it = shared_dev_->textures.find(tex.id);
    if (it == shared_dev_->textures.end()) return false;
    SoftTexture& st = it->second;
    const int bpp = bytes_per_pixel(st.format);
    const int eff_stride = stride_bytes > 0 ? stride_bytes : (w * bpp);

    const int64_t x0_64 = std::max<int64_t>(0, x);
    const int64_t y0_64 = std::max<int64_t>(0, y);
    const int64_t x1_64 = std::min<int64_t>(st.width, static_cast<int64_t>(x) + static_cast<int64_t>(w));
    const int64_t y1_64 = std::min<int64_t>(st.height, static_cast<int64_t>(y) + static_cast<int64_t>(h));
    if (x1_64 <= x0_64 || y1_64 <= y0_64) return false;
    const int x0 = static_cast<int>(x0_64);
    const int y0 = static_cast<int>(y0_64);
    const int x1 = static_cast<int>(x1_64);
    const int y1 = static_cast<int>(y1_64);

    const auto* src_bytes = static_cast<const uint8_t*>(data);
    const int span_px = x1 - x0;
    for (int row = y0; row < y1; ++row) {
        const uint8_t* src = src_bytes + static_cast<size_t>(row - y) * static_cast<size_t>(eff_stride)
                           + static_cast<size_t>(x0 - x) * static_cast<size_t>(bpp);
        if (!st.raw_storage.empty()) {
            uint8_t* raw_dst = st.raw_storage.data()
                             + (static_cast<size_t>(row) * static_cast<size_t>(st.width) + static_cast<size_t>(x0)) * static_cast<size_t>(bpp);
            std::memcpy(raw_dst, src, static_cast<size_t>(span_px) * static_cast<size_t>(bpp));
        }
        if (!st.rgba8.empty()) {
            uint8_t* rgba_dst = st.rgba8.data() + (static_cast<size_t>(row) * static_cast<size_t>(st.width) + static_cast<size_t>(x0)) * 4;
            convert_row_to_rgba8(*simd_ops_, st.format, src, rgba_dst, span_px);
        }
    }
    ++st.version;
    return true;
}

TextureHandle SoftwareBackend::import_native_texture(const NativeTextureImportDesc& desc) {
    if (!desc.native_view_or_handle || desc.width <= 0 || desc.height <= 0 || !shared_dev_) return {};
    const int bpp = bytes_per_pixel(desc.format);
    const uint64_t id = shared_dev_->next_tex_id++;

    SoftTexture st{};
    st.width = desc.width;
    st.height = desc.height;
    st.format = desc.format;
    st.imported = true;
    st.external_ptr = desc.native_view_or_handle;
    st.rgba8.resize(static_cast<size_t>(desc.width) * static_cast<size_t>(desc.height) * 4, 0);

    const auto* ext_bytes = static_cast<const uint8_t*>(desc.native_view_or_handle);
    for (int row = 0; row < desc.height; ++row) {
        convert_row_to_rgba8(
            *simd_ops_,
            desc.format,
            ext_bytes + static_cast<size_t>(row) * static_cast<size_t>(desc.width) * static_cast<size_t>(bpp),
            st.rgba8.data() + static_cast<size_t>(row) * static_cast<size_t>(desc.width) * 4,
            desc.width);
    }
    shared_dev_->textures[id] = std::move(st);
    return TextureHandle{
        id,
        desc.native_view_or_handle,
        desc.width,
        desc.height,
        device_epoch(),
        desc.format,
        true
    };
}

void SoftwareBackend::release_imported_texture(TextureHandle& tex) {
    destroy_texture(tex);
}

void* SoftwareBackend::native_texture_resource(TextureHandle tex) const {
    if (!owns_texture(tex) || !shared_dev_) return nullptr;
    auto it = shared_dev_->textures.find(tex.id);
    if (it == shared_dev_->textures.end()) return nullptr;
    if (it->second.imported) return it->second.external_ptr;
    return const_cast<uint8_t*>(it->second.raw_storage.data());
}

void* SoftwareBackend::native_texture_render_target(TextureHandle tex) const {
    return native_texture_resource(tex);
}

void SoftwareBackend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex) && shared_dev_) {
        shared_dev_->textures.erase(tex.id);
        full_dirty_ = true;
    }
    tex = {};
}

} // namespace prismaui
