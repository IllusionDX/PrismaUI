#include "prismaui/text/glyph_cache.h"

#include <algorithm>
#include <cmath>

namespace pui {

namespace {

// Minimal UTF-8 decoder returning codepoint and advancing index.
uint32_t decode_utf8(std::string_view s, size_t& i) {
    uint8_t c0 = static_cast<uint8_t>(s[i++]);
    if (c0 < 0x80) return c0;
    if ((c0 & 0xE0) == 0xC0 && i < s.size()) {
        uint8_t c1 = static_cast<uint8_t>(s[i++]);
        return ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
    }
    if ((c0 & 0xF0) == 0xE0 && i + 1 < s.size()) {
        uint8_t c1 = static_cast<uint8_t>(s[i++]);
        uint8_t c2 = static_cast<uint8_t>(s[i++]);
        return ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
    }
    if ((c0 & 0xF8) == 0xF0 && i + 2 < s.size()) {
        uint8_t c1 = static_cast<uint8_t>(s[i++]);
        uint8_t c2 = static_cast<uint8_t>(s[i++]);
        uint8_t c3 = static_cast<uint8_t>(s[i++]);
        return ((c0 & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
    }
    return 0xFFFDu;
}

} // namespace

size_t GlyphCache::CacheKeyHash::operator()(const CacheKey& k) const noexcept {
    size_t h = std::hash<std::string>{}(k.family);
    auto mix = [&](size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(static_cast<size_t>(k.size_tenths));
    mix(static_cast<size_t>(k.dpi_percent));
    mix(k.bold ? 1u : 0u);
    mix(static_cast<size_t>(k.codepoint));
    return h;
}

GlyphCache::GlyphCache(FontRasterizer& rasterizer, GpuContext& gpu, int atlas_size)
    : rasterizer_(rasterizer)
    , gpu_(gpu)
    , atlas_size_(std::max(128, atlas_size)) {}

GlyphCache::~GlyphCache() {
    if (atlas_tex_.valid()) {
        gpu_.destroy_texture(atlas_tex_);
    }
}

void GlyphCache::clear() {
    entries_.clear();
    cursor_x_ = 1;
    cursor_y_ = 1;
    shelf_h_ = 0;
    if (atlas_tex_.valid()) {
        std::vector<uint8_t> zeros(static_cast<size_t>(atlas_size_) * atlas_size_ * 4, 0);
        gpu_.update_rgba8_texture(atlas_tex_, 0, 0, atlas_size_, atlas_size_, zeros.data(), atlas_size_ * 4);
    }
}

void GlyphCache::ensure_atlas_texture() {
    if (atlas_tex_.valid()) return;
    std::vector<uint8_t> zeros(static_cast<size_t>(atlas_size_) * atlas_size_ * 4, 0);
    atlas_tex_ = gpu_.create_rgba8_texture(atlas_size_, atlas_size_, zeros.data());
}

bool GlyphCache::alloc_shelf(int w, int h, int& out_x, int& out_y) {
    constexpr int kPad = 1;
    if (cursor_x_ + w + kPad > atlas_size_) {
        cursor_x_ = kPad;
        cursor_y_ += shelf_h_ + kPad;
        shelf_h_ = 0;
    }
    if (cursor_y_ + h + kPad > atlas_size_) {
        return false;
    }
    out_x = cursor_x_;
    out_y = cursor_y_;
    cursor_x_ += w + kPad;
    shelf_h_ = std::max(shelf_h_, h);
    return true;
}

const CachedGlyph& GlyphCache::get_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    float clamped_dpi = std::max(0.5f, dpi_scale);
    CacheKey key{};
    key.family = font.family;
    key.size_tenths = static_cast<int>(std::lround(font.size_px * 10.0f));
    key.dpi_percent = static_cast<int>(std::lround(clamped_dpi * 100.0f));
    key.bold = font.bold;
    key.codepoint = codepoint;

    auto it = entries_.find(key);
    if (it != entries_.end()) {
        return it->second;
    }

    RasterizedGlyph rg = rasterizer_.rasterize_glyph(font, codepoint, clamped_dpi);
    CachedGlyph cg{};
    cg.metrics = rg.metrics;
    cg.valid = true;

    if (rg.metrics.width_px > 0 && rg.metrics.height_px > 0 &&
        rg.alpha8.size() >= static_cast<size_t>(rg.metrics.width_px) * rg.metrics.height_px) {
        ensure_atlas_texture();
        int ax = 0, ay = 0;
        if (!alloc_shelf(rg.metrics.width_px, rg.metrics.height_px, ax, ay)) {
            clear();
            alloc_shelf(rg.metrics.width_px, rg.metrics.height_px, ax, ay);
        }

        // Convert A8 coverage to white+alpha RGBA8 so standard alpha blending + tint works in 1 shader.
        const size_t px_count = static_cast<size_t>(rg.metrics.width_px) * rg.metrics.height_px;
        upload_scratch_.resize(px_count * 4);
        for (size_t i = 0; i < px_count; ++i) {
            upload_scratch_[i * 4 + 0] = 255;
            upload_scratch_[i * 4 + 1] = 255;
            upload_scratch_[i * 4 + 2] = 255;
            upload_scratch_[i * 4 + 3] = rg.alpha8[i];
        }
        gpu_.update_rgba8_texture(atlas_tex_, ax, ay, rg.metrics.width_px, rg.metrics.height_px,
                                  upload_scratch_.data(), rg.metrics.width_px * 4);

        const float inv = 1.0f / static_cast<float>(atlas_size_);
        cg.uv_rect = {
            static_cast<float>(ax) * inv,
            static_cast<float>(ay) * inv,
            static_cast<float>(rg.metrics.width_px) * inv,
            static_cast<float>(rg.metrics.height_px) * inv
        };
    }

    auto [inserted, _] = entries_.emplace(std::move(key), cg);
    return inserted->second;
}

size_t TextLayout::hit_test_x(float x_dip, int line_index) const {
    if (clusters.empty()) return 0;
    size_t last_end = 0;
    bool seen_line = false;
    for (const auto& c : clusters) {
        if (c.line_index != line_index) continue;
        if (!seen_line && x_dip <= c.x_start) return c.byte_start;
        seen_line = true;
        float mid = (c.x_start + c.x_end) * 0.5f;
        if (x_dip < mid) return c.byte_start;
        last_end = c.byte_end;
    }
    return last_end;
}

TextLayout GlyphCache::layout_text(std::string_view utf8, const FontKey& font, float dpi_scale) {
    TextLayout out{};
    float clamped_dpi = std::max(0.5f, dpi_scale);
    FontMetrics fm = rasterizer_.measure_font(font, clamped_dpi);

    float half_leading = std::max(0.0f, (fm.line_height - (fm.ascent + fm.descent)) * 0.5f);
    float baseline_y = half_leading + fm.ascent;
    float pen_x = 0.0f;
    size_t i = 0;
    while (i < utf8.size()) {
        size_t byte_start = i;
        uint32_t cp = decode_utf8(utf8, i);
        const CachedGlyph& g = get_glyph(font, cp, clamped_dpi);
        if (g.metrics.width_px > 0 && g.metrics.height_px > 0) {
            float phys_x = std::round(pen_x * clamped_dpi + g.metrics.bearing_x_px);
            float phys_y = std::round(baseline_y * clamped_dpi - g.metrics.bearing_y_px);
            PositionedGlyph pg{};
            pg.bounds = {
                phys_x / clamped_dpi,
                phys_y / clamped_dpi,
                static_cast<float>(g.metrics.width_px) / clamped_dpi,
                static_cast<float>(g.metrics.height_px) / clamped_dpi
            };
            pg.uv_rect = g.uv_rect;
            out.glyphs.push_back(pg);
        }
        out.clusters.push_back({byte_start, i, pen_x, pen_x + g.metrics.advance_x, 0});
        pen_x += g.metrics.advance_x;
    }

    out.line_count = 1;
    out.size = {pen_x, fm.line_height};
    return out;
}

TextLayout GlyphCache::layout_text_wrapped(std::string_view utf8, const FontKey& font, float dpi_scale, float max_width) {
    if (max_width <= 0.0f) return layout_text(utf8, font, dpi_scale);

    TextLayout out{};
    float clamped_dpi = std::max(0.5f, dpi_scale);
    FontMetrics fm = rasterizer_.measure_font(font, clamped_dpi);

    struct Token {
        size_t start;
        size_t end;
        bool is_newline;
        bool is_space;
        float width;
    };

    std::vector<Token> tokens;
    size_t i = 0;
    while (i < utf8.size()) {
        size_t ts = i;
        if (utf8[i] == '\n') {
            tokens.push_back({ts, i + 1, true, false, 0.0f});
            ++i;
            continue;
        }
        if (utf8[i] == ' ' || utf8[i] == '\t') {
            float w = 0.0f;
            while (i < utf8.size() && (utf8[i] == ' ' || utf8[i] == '\t')) {
                uint32_t cp = decode_utf8(utf8, i);
                w += get_glyph(font, cp, clamped_dpi).metrics.advance_x;
            }
            tokens.push_back({ts, i, false, true, w});
            continue;
        }
        float w = 0.0f;
        while (i < utf8.size() && utf8[i] != ' ' && utf8[i] != '\t' && utf8[i] != '\n') {
            uint32_t cp = decode_utf8(utf8, i);
            w += get_glyph(font, cp, clamped_dpi).metrics.advance_x;
        }
        tokens.push_back({ts, i, false, false, w});
    }

    float pen_x = 0.0f;
    float max_line_w = 0.0f;
    int line = 0;

    auto emit_range = [&](size_t a, size_t b) {
        size_t pos = a;
        while (pos < b) {
            size_t bs = pos;
            uint32_t cp = decode_utf8(utf8, pos);
            const CachedGlyph& g = get_glyph(font, cp, clamped_dpi);
            if (pen_x > 0.0f && pen_x + g.metrics.advance_x > max_width) {
                max_line_w = std::max(max_line_w, pen_x);
                pen_x = 0.0f;
                ++line;
            }
            if (g.metrics.width_px > 0 && g.metrics.height_px > 0) {
                float phys_x = std::round(pen_x * clamped_dpi + g.metrics.bearing_x_px);
                float phys_y = std::round((line * fm.line_height + fm.ascent) * clamped_dpi - g.metrics.bearing_y_px);
                out.glyphs.push_back({
                    {phys_x / clamped_dpi, phys_y / clamped_dpi,
                     static_cast<float>(g.metrics.width_px) / clamped_dpi,
                     static_cast<float>(g.metrics.height_px) / clamped_dpi},
                    g.uv_rect
                });
            }
            out.clusters.push_back({bs, pos, pen_x, pen_x + g.metrics.advance_x, line});
            pen_x += g.metrics.advance_x;
        }
    };

    for (const auto& tok : tokens) {
        if (tok.is_newline) {
            max_line_w = std::max(max_line_w, pen_x);
            pen_x = 0.0f;
            ++line;
            continue;
        }
        if (tok.is_space && pen_x == 0.0f) {
            continue; // trim leading space on wrapped lines
        }
        if (!tok.is_space && pen_x > 0.0f && pen_x + tok.width > max_width) {
            max_line_w = std::max(max_line_w, pen_x);
            pen_x = 0.0f;
            ++line;
        }
        emit_range(tok.start, tok.end);
    }

    max_line_w = std::max(max_line_w, pen_x);
    out.line_count = line + 1;
    out.size = {max_line_w, static_cast<float>(out.line_count) * fm.line_height};
    return out;
}

TextLayout GlyphCache::layout_text_elided(std::string_view utf8, const FontKey& font, float dpi_scale,
                                          float max_width, std::string_view ellipsis) {
    if (max_width <= 0.0f) return {};
    TextLayout full = layout_text(utf8, font, dpi_scale);
    if (full.size.width <= max_width) return full;

    float ell_w = measure_text(ellipsis, font, dpi_scale).width;
    if (ell_w >= max_width) {
        return layout_text(ellipsis, font, dpi_scale);
    }

    float budget = max_width - ell_w;
    size_t cut_byte = 0;
    for (const auto& c : full.clusters) {
        if (c.x_end <= budget) {
            cut_byte = c.byte_end;
        } else {
            break;
        }
    }
    std::string truncated;
    truncated.reserve(cut_byte + ellipsis.size());
    truncated.append(utf8.data(), cut_byte);
    truncated.append(ellipsis.data(), ellipsis.size());
    return layout_text(truncated, font, dpi_scale);
}

Size GlyphCache::measure_text(std::string_view utf8, const FontKey& font, float dpi_scale) {
    float clamped_dpi = std::max(0.5f, dpi_scale);
    FontMetrics fm = rasterizer_.measure_font(font, clamped_dpi);
    float pen_x = 0.0f;
    size_t i = 0;
    while (i < utf8.size()) {
        uint32_t cp = decode_utf8(utf8, i);
        const CachedGlyph& g = get_glyph(font, cp, clamped_dpi);
        pen_x += g.metrics.advance_x;
    }
    return {pen_x, fm.line_height};
}

} // namespace pui
