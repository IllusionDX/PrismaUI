#include "prismaui/text/glyph_cache.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace prismaui {

namespace {

uint8_t quantize_subpixel_phase(float phys_x, bool enabled) noexcept {
    if (!enabled) return 0;
    float fl = std::floor(phys_x);
    float frac = phys_x - fl;
    int phase = static_cast<int>(std::floor(frac * 4.0f + 0.5f));
    if (phase >= 4) phase = 0;
    return static_cast<uint8_t>(phase & 3);
}

float snap_subpixel_origin(float phys_x, bool enabled) noexcept {
    if (!enabled) return std::round(phys_x);
    float fl = std::floor(phys_x);
    float frac = phys_x - fl;
    int phase = static_cast<int>(std::floor(frac * 4.0f + 0.5f));
    if (phase >= 4) return fl + 1.0f;
    return fl;
}

void append_line_decorations(const FontKey& font, float line_top_y, float ascent, float line_w,
                             std::vector<Rect>& out_rects) {
    if (line_w <= 0.0f) return;
    const float thickness = std::max(1.0f, std::round(font.size_px * 0.075f));
    if (font.underline) {
        const float uy = line_top_y + ascent + std::max(1.0f, font.size_px * 0.12f);
        out_rects.push_back({0.0f, uy, line_w, thickness});
    }
    if (font.strikethrough) {
        const float sy = line_top_y + ascent * 0.68f;
        out_rects.push_back({0.0f, sy, line_w, thickness});
    }
}

} // namespace

size_t GlyphCache::CacheKeyHash::operator()(const CacheKey& k) const noexcept {
    size_t h = std::hash<std::string>{}(k.family);
    auto mix = [&](size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(static_cast<size_t>(k.size_tenths));
    mix(static_cast<size_t>(k.dpi_percent));
    mix(static_cast<size_t>(k.weight));
    mix(k.italic ? 1u : 0u);
    mix(k.is_glyph_index ? 1u : 0u);
    mix(static_cast<size_t>(k.subpixel_phase));
    mix(static_cast<size_t>(k.glyph_or_cp));
    return h;
}

size_t GlyphCache::LayoutCacheKeyHash::operator()(const LayoutCacheKey& k) const noexcept {
    size_t h = std::hash<std::string>{}(k.text);
    auto mix = [&](size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(std::hash<std::string>{}(k.family));
    if (!k.ellipsis.empty()) mix(std::hash<std::string>{}(k.ellipsis));
    mix(static_cast<size_t>(k.size_tenths));
    mix(static_cast<size_t>(k.dpi_percent));
    mix(static_cast<size_t>(k.letter_spacing_hundredths));
    mix(static_cast<size_t>(k.max_width_tenths));
    mix(static_cast<size_t>(k.weight));
    mix(static_cast<size_t>(k.flags) | (static_cast<size_t>(k.mode) << 8));
    return h;
}

GlyphCache::LayoutCacheKey GlyphCache::make_layout_key(std::string_view utf8, const FontKey& font, float dpi_scale,
                                                       uint8_t mode, float max_width, std::string_view ellipsis) const {
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    LayoutCacheKey k{};
    k.text.assign(utf8);
    k.family = font.family;
    k.ellipsis.assign(ellipsis);
    k.size_tenths = static_cast<int>(std::lround(font.size_px * 10.0f));
    k.dpi_percent = static_cast<int>(std::lround(clamped_dpi * 100.0f));
    k.letter_spacing_hundredths = static_cast<int>(std::lround(font.letter_spacing * 100.0f));
    k.max_width_tenths = static_cast<int>(std::lround(max_width * 10.0f));
    k.weight = font.effective_weight();
    k.flags = static_cast<uint8_t>(
        (font.italic ? 1u : 0u) |
        (font.tabular_nums ? 2u : 0u) |
        (font.underline ? 4u : 0u) |
        (font.strikethrough ? 8u : 0u) |
        (use_subpx ? 16u : 0u));
    k.mode = mode;
    return k;
}

void GlyphCache::touch_layout_pages(const TextLayout& layout) noexcept {
    for (const auto& g : layout.glyphs) {
        if (g.page_index < pages_.size()) {
            pages_[g.page_index].last_used_frame = frame_tick_;
        }
    }
}

void GlyphCache::store_layout_cache(LayoutCacheKey key, const TextLayout& layout) {
    if (layout_cache_.size() >= max_layout_entries_ && !layout_cache_.empty()) {
        auto oldest = layout_cache_.begin();
        for (auto it = layout_cache_.begin(); it != layout_cache_.end(); ++it) {
            if (it->second.last_used < oldest->second.last_used) oldest = it;
        }
        layout_cache_.erase(oldest);
    }
    layout_cache_[std::move(key)] = LayoutCacheEntry{layout, ++layout_tick_};
}

GlyphCache::GlyphCache(FontRasterizer& rasterizer, GpuContext& gpu, int atlas_size, size_t max_pages)
    : rasterizer_(rasterizer)
    , gpu_(gpu)
    , atlas_size_(std::max(128, atlas_size))
    , max_pages_(std::max<size_t>(2, max_pages)) {}

GlyphCache::~GlyphCache() {
    for (auto& p : pages_) {
        if (p.tex.valid()) gpu_.destroy_texture(p.tex);
    }
    pages_.clear();
}

void GlyphCache::clear() {
    entries_.clear();
    layout_cache_.clear();
    for (auto& p : pages_) {
        if (p.tex.valid()) gpu_.destroy_texture(p.tex);
    }
    pages_.clear();
}

uint32_t GlyphCache::add_atlas_page(int min_dim) {
    int dim = atlas_size_;
    while (dim < min_dim && dim < 4096) dim *= 2;
    std::vector<uint8_t> zeros(static_cast<size_t>(dim) * dim * 4, 0);
    AtlasPage page{};
    page.tex = gpu_.create_rgba8_texture(dim, dim, zeros.data());
    page.cursor_x = 1;
    page.cursor_y = 1;
    page.shelf_h = 0;
    page.last_used_frame = frame_tick_;
    uint32_t idx = static_cast<uint32_t>(pages_.size());
    pages_.push_back(page);
    return idx;
}

bool GlyphCache::evict_lru_page(int min_dim, uint32_t& out_page) {
    uint64_t oldest_frame = std::numeric_limits<uint64_t>::max();
    uint32_t victim = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < pages_.size(); ++i) {
        const auto& p = pages_[i];
        if (!p.tex.valid()) continue;
        // Never evict an atlas page already referenced in the current frame!
        if (p.last_used_frame >= frame_tick_) continue;
        if (p.tex.width < min_dim || p.tex.height < min_dim) continue;
        if (p.last_used_frame < oldest_frame) {
            oldest_frame = p.last_used_frame;
            victim = i;
        }
    }
    if (victim == 0xFFFFFFFFu) return false;

    AtlasPage& vp = pages_[victim];
    std::vector<uint8_t> zeros(static_cast<size_t>(vp.tex.width) * vp.tex.height * 4, 0);
    gpu_.update_rgba8_texture(vp.tex, 0, 0, vp.tex.width, vp.tex.height, zeros.data(), vp.tex.width * 4);
    vp.cursor_x = 1;
    vp.cursor_y = 1;
    vp.shelf_h = 0;
    vp.last_used_frame = frame_tick_;

    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.page_index == victim) {
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
    layout_cache_.clear();
    ++eviction_count_;
    out_page = victim;
    return true;
}

bool GlyphCache::alloc_in_page(AtlasPage& page, int w, int h, int& out_x, int& out_y) {
    if (!page.tex.valid()) return false;
    constexpr int kPad = 1;
    if (w + kPad * 2 > page.tex.width || h + kPad * 2 > page.tex.height) return false;
    if (page.cursor_x + w + kPad > page.tex.width) {
        page.cursor_x = kPad;
        page.cursor_y += page.shelf_h + kPad;
        page.shelf_h = 0;
    }
    if (page.cursor_y + h + kPad > page.tex.height) {
        return false;
    }
    out_x = page.cursor_x;
    out_y = page.cursor_y;
    page.cursor_x += w + kPad;
    page.shelf_h = std::max(page.shelf_h, h);
    page.last_used_frame = frame_tick_;
    return true;
}

bool GlyphCache::alloc_glyph_rect(int w, int h, uint32_t& out_page, int& out_x, int& out_y) {
    constexpr int kPad = 1;
    if (w <= 0 || h <= 0 || w + kPad * 2 > 4096 || h + kPad * 2 > 4096) return false;
    for (uint32_t i = 0; i < pages_.size(); ++i) {
        if (alloc_in_page(pages_[i], w, h, out_x, out_y)) {
            out_page = i;
            return true;
        }
    }

    const int req_dim = std::max(w, h) + kPad * 2;
    if (pages_.size() >= max_pages_) {
        uint32_t evicted_idx = 0;
        if (evict_lru_page(req_dim, evicted_idx) &&
            alloc_in_page(pages_[evicted_idx], w, h, out_x, out_y)) {
            out_page = evicted_idx;
            return true;
        }
    }

    uint32_t new_idx = add_atlas_page(req_dim);
    if (new_idx < pages_.size() && alloc_in_page(pages_[new_idx], w, h, out_x, out_y)) {
        out_page = new_idx;
        return true;
    }
    return false;
}

const CachedGlyph& GlyphCache::get_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale,
                                         uint8_t subpixel_phase) {
    return get_shaped_glyph(font, codepoint, false, codepoint, dpi_scale, subpixel_phase);
}

const CachedGlyph& GlyphCache::get_shaped_glyph(const FontKey& font, uint32_t glyph_id, bool is_glyph_index,
                                                uint32_t fallback_codepoint, float dpi_scale,
                                                uint8_t subpixel_phase) {
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    const uint8_t eff_phase = use_subpx ? static_cast<uint8_t>(subpixel_phase & 3u) : 0u;

    CacheKey key{};
    key.family = font.family;
    key.size_tenths = static_cast<int>(std::lround(font.size_px * 10.0f));
    key.dpi_percent = static_cast<int>(std::lround(clamped_dpi * 100.0f));
    key.weight = font.effective_weight();
    key.italic = font.italic;
    key.is_glyph_index = is_glyph_index;
    key.subpixel_phase = eff_phase;
    key.glyph_or_cp = glyph_id;

    auto it = entries_.find(key);
    if (it != entries_.end()) {
        if (it->second.page_index < pages_.size()) {
            pages_[it->second.page_index].last_used_frame = frame_tick_;
        }
        return it->second;
    }

    RasterizedGlyph rg = (is_glyph_index || eff_phase != 0)
        ? rasterizer_.rasterize_glyph_by_id(font, glyph_id, clamped_dpi, eff_phase, fallback_codepoint)
        : rasterizer_.rasterize_glyph(font, glyph_id, clamped_dpi);

    CachedGlyph cg{};
    cg.metrics = rg.metrics;
    cg.is_color = rg.is_color;
    cg.valid = true;

    const size_t px_count = (rg.metrics.width_px > 0 && rg.metrics.height_px > 0)
        ? static_cast<size_t>(rg.metrics.width_px) * static_cast<size_t>(rg.metrics.height_px)
        : 0;
    const bool has_rgba = rg.is_color && rg.rgba8.size() >= px_count * 4;
    const bool has_alpha = rg.alpha8.size() >= px_count;

    if (px_count > 0 && (has_rgba || has_alpha)) {
        uint32_t page_idx = 0;
        int ax = 0, ay = 0;
        if (alloc_glyph_rect(rg.metrics.width_px, rg.metrics.height_px, page_idx, ax, ay)) {
            AtlasPage& page = pages_[page_idx];
            const uint8_t* upload_ptr = nullptr;
            if (has_rgba) {
                upload_ptr = rg.rgba8.data();
                cg.is_color = true;
            } else {
                upload_scratch_.resize(px_count * 4);
                for (size_t i = 0; i < px_count; ++i) {
                    upload_scratch_[i * 4 + 0] = 255;
                    upload_scratch_[i * 4 + 1] = 255;
                    upload_scratch_[i * 4 + 2] = 255;
                    upload_scratch_[i * 4 + 3] = rg.alpha8[i];
                }
                upload_ptr = upload_scratch_.data();
                cg.is_color = false;
            }
            gpu_.update_rgba8_texture(page.tex, ax, ay, rg.metrics.width_px, rg.metrics.height_px,
                                      upload_ptr, rg.metrics.width_px * 4);

            const float inv_w = 1.0f / static_cast<float>(page.tex.width);
            const float inv_h = 1.0f / static_cast<float>(page.tex.height);
            cg.page_index = page_idx;
            cg.uv_rect = {
                static_cast<float>(ax) * inv_w,
                static_cast<float>(ay) * inv_h,
                static_cast<float>(rg.metrics.width_px) * inv_w,
                static_cast<float>(rg.metrics.height_px) * inv_h
            };
        } else {
            cg.metrics.width_px = 0;
            cg.metrics.height_px = 0;
        }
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

size_t TextLayout::hit_test_point(Vec2 local_pt) const {
    if (clusters.empty()) return 0;
    const float lh = std::max(1.0f, line_height);
    int target_line = static_cast<int>(std::floor(local_pt.y / lh));
    target_line = std::clamp(target_line, 0, std::max(0, line_count - 1));
    return hit_test_x(local_pt.x, target_line);
}

std::vector<Rect> TextLayout::rects_for_range(size_t byte_start, size_t byte_end) const {
    std::vector<Rect> rects;
    if (byte_end <= byte_start || clusters.empty()) return rects;
    const float lh = std::max(1.0f, line_height);

    bool active_line_open = false;
    int active_line = -1;
    float cur_x0 = 0.0f;
    float cur_x1 = 0.0f;

    for (const auto& c : clusters) {
        if (c.byte_end <= byte_start || c.byte_start >= byte_end) continue;
        const size_t c_len = std::max<size_t>(1, c.byte_end - c.byte_start);
        float x0 = c.x_start;
        float x1 = c.x_end;
        if (byte_start > c.byte_start && byte_start < c.byte_end) {
            float t = static_cast<float>(byte_start - c.byte_start) / static_cast<float>(c_len);
            x0 = c.x_start + (c.x_end - c.x_start) * t;
        }
        if (byte_end < c.byte_end && byte_end > c.byte_start) {
            float t = static_cast<float>(byte_end - c.byte_start) / static_cast<float>(c_len);
            x1 = c.x_start + (c.x_end - c.x_start) * t;
        }
        if (x1 <= x0) continue;

        if (!active_line_open || c.line_index != active_line) {
            if (active_line_open && cur_x1 > cur_x0) {
                rects.push_back({cur_x0, static_cast<float>(active_line) * lh, cur_x1 - cur_x0, lh});
            }
            active_line_open = true;
            active_line = c.line_index;
            cur_x0 = x0;
            cur_x1 = x1;
        } else {
            cur_x0 = std::min(cur_x0, x0);
            cur_x1 = std::max(cur_x1, x1);
        }
    }

    if (active_line_open && cur_x1 > cur_x0) {
        rects.push_back({cur_x0, static_cast<float>(active_line) * lh, cur_x1 - cur_x0, lh});
    }
    return rects;
}

Vec2 TextLayout::cursor_pos_for_byte(size_t byte_offset) const {
    if (clusters.empty()) return {0.0f, 0.0f};
    const float lh = std::max(1.0f, line_height);
    for (const auto& c : clusters) {
        if (byte_offset <= c.byte_start) {
            return {c.x_start, static_cast<float>(c.line_index) * lh};
        }
        if (byte_offset < c.byte_end) {
            const size_t len = std::max<size_t>(1, c.byte_end - c.byte_start);
            const float t = static_cast<float>(byte_offset - c.byte_start) / static_cast<float>(len);
            return {c.x_start + (c.x_end - c.x_start) * t, static_cast<float>(c.line_index) * lh};
        }
    }
    const auto& last = clusters.back();
    return {last.x_end, static_cast<float>(last.line_index) * lh};
}

TextLayout GlyphCache::layout_text(std::string_view utf8, const FontKey& font, float dpi_scale) {
    LayoutCacheKey lkey = make_layout_key(utf8, font, dpi_scale, 0, 0.0f, {});
    if (auto it = layout_cache_.find(lkey); it != layout_cache_.end()) {
        it->second.last_used = ++layout_tick_;
        touch_layout_pages(it->second.layout);
        return it->second.layout;
    }

    TextLayout out{};
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    auto adv_fn = [&](uint32_t cp) { return get_glyph(font, cp, clamped_dpi, 0).metrics.advance_x; };
    ShapedRun shaped = shape_text(rasterizer_, utf8, font, clamped_dpi, adv_fn);
    const FontMetrics& fm = shaped.metrics;

    out.line_height = fm.line_height;
    out.ascent = fm.ascent;
    out.descent = fm.descent;

    const float half_leading = std::max(0.0f, (fm.line_height - (fm.ascent + fm.descent)) * 0.5f);
    const float baseline_y = half_leading + fm.ascent;
    float pen_x = 0.0f;

    size_t idx = 0;
    while (idx < shaped.glyphs.size()) {
        const uint32_t cluster_b = shaped.glyphs[idx].cluster_byte;
        size_t next_idx = idx + 1;
        while (next_idx < shaped.glyphs.size() && shaped.glyphs[next_idx].cluster_byte == cluster_b) {
            ++next_idx;
        }
        const size_t next_byte = (next_idx < shaped.glyphs.size())
            ? static_cast<size_t>(shaped.glyphs[next_idx].cluster_byte)
            : utf8.size();

        const float cluster_x0 = pen_x;
        for (size_t k = idx; k < next_idx; ++k) {
            const ShapedGlyph& sg = shaped.glyphs[k];
            const float target_phys_x = (pen_x + sg.x_offset) * clamped_dpi;
            const uint8_t phase = quantize_subpixel_phase(target_phys_x, use_subpx);
            const CachedGlyph& cg = get_shaped_glyph(font, sg.glyph_id, sg.is_glyph_index, sg.codepoint,
                                                     clamped_dpi, phase);
            if (cg.metrics.width_px > 0 && cg.metrics.height_px > 0) {
                const float snapped_origin_x = snap_subpixel_origin(target_phys_x, use_subpx);
                const float phys_x = snapped_origin_x + cg.metrics.bearing_x_px;
                const float phys_y = std::round((baseline_y - sg.y_offset) * clamped_dpi - cg.metrics.bearing_y_px);
                PositionedGlyph pg{};
                pg.bounds = {
                    phys_x / clamped_dpi,
                    phys_y / clamped_dpi,
                    static_cast<float>(cg.metrics.width_px) / clamped_dpi,
                    static_cast<float>(cg.metrics.height_px) / clamped_dpi
                };
                pg.uv_rect = cg.uv_rect;
                pg.page_index = cg.page_index;
                pg.is_color = cg.is_color;
                out.glyphs.push_back(pg);
            }
            pen_x += sg.x_advance;
        }

        out.clusters.push_back({static_cast<size_t>(cluster_b),
                                std::max(static_cast<size_t>(cluster_b), next_byte),
                                cluster_x0, pen_x, 0});
        idx = next_idx;
    }

    append_line_decorations(font, half_leading, fm.ascent, pen_x, out.decoration_rects);
    out.line_count = 1;
    out.size = {pen_x, fm.line_height};
    store_layout_cache(std::move(lkey), out);
    return out;
}

TextLayout GlyphCache::layout_text_wrapped(std::string_view utf8, const FontKey& font, float dpi_scale, float max_width) {
    if (max_width <= 0.0f) return layout_text(utf8, font, dpi_scale);

    LayoutCacheKey lkey = make_layout_key(utf8, font, dpi_scale, 1, max_width, {});
    if (auto it = layout_cache_.find(lkey); it != layout_cache_.end()) {
        it->second.last_used = ++layout_tick_;
        touch_layout_pages(it->second.layout);
        return it->second.layout;
    }

    TextLayout out{};
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    auto adv_fn = [&](uint32_t cp) { return get_glyph(font, cp, clamped_dpi, 0).metrics.advance_x; };
    const FontMetrics fm = rasterizer_.measure_font(font, clamped_dpi);
    out.line_height = fm.line_height;
    out.ascent = fm.ascent;
    out.descent = fm.descent;

    struct Token {
        size_t start;
        size_t end;
        bool is_newline;
        bool is_space;
        ShapedRun run;
    };

    std::vector<Token> tokens;
    size_t i = 0;
    while (i < utf8.size()) {
        const size_t ts = i;
        if (utf8[i] == '\n') {
            tokens.push_back({ts, i + 1, true, false, {}});
            ++i;
            continue;
        }
        if (utf8[i] == ' ' || utf8[i] == '\t') {
            while (i < utf8.size() && (utf8[i] == ' ' || utf8[i] == '\t')) ++i;
            ShapedRun r = shape_text(rasterizer_, utf8.substr(ts, i - ts), font, clamped_dpi, adv_fn);
            tokens.push_back({ts, i, false, true, std::move(r)});
            continue;
        }
        while (i < utf8.size() && utf8[i] != ' ' && utf8[i] != '\t' && utf8[i] != '\n') ++i;
        ShapedRun r = shape_text(rasterizer_, utf8.substr(ts, i - ts), font, clamped_dpi, adv_fn);
        tokens.push_back({ts, i, false, false, std::move(r)});
    }

    float pen_x = 0.0f;
    float max_line_w = 0.0f;
    int line = 0;

    auto finish_line = [&]() {
        append_line_decorations(font, static_cast<float>(line) * fm.line_height, fm.ascent, pen_x, out.decoration_rects);
        max_line_w = std::max(max_line_w, pen_x);
        pen_x = 0.0f;
        ++line;
    };

    auto emit_token = [&](const Token& tok) {
        size_t idx = 0;
        while (idx < tok.run.glyphs.size()) {
            const uint32_t rel_cluster = tok.run.glyphs[idx].cluster_byte;
            size_t next_idx = idx + 1;
            while (next_idx < tok.run.glyphs.size() && tok.run.glyphs[next_idx].cluster_byte == rel_cluster) {
                ++next_idx;
            }
            const size_t rel_next_byte = (next_idx < tok.run.glyphs.size())
                ? static_cast<size_t>(tok.run.glyphs[next_idx].cluster_byte)
                : (tok.end - tok.start);

            float cluster_adv = 0.0f;
            for (size_t k = idx; k < next_idx; ++k) cluster_adv += tok.run.glyphs[k].x_advance;

            if (pen_x > 0.0f && pen_x + cluster_adv > max_width) {
                finish_line();
            }

            const float cluster_x0 = pen_x;
            for (size_t k = idx; k < next_idx; ++k) {
                const ShapedGlyph& sg = tok.run.glyphs[k];
                const float target_phys_x = (pen_x + sg.x_offset) * clamped_dpi;
                const uint8_t phase = quantize_subpixel_phase(target_phys_x, use_subpx);
                const CachedGlyph& cg = get_shaped_glyph(font, sg.glyph_id, sg.is_glyph_index, sg.codepoint,
                                                         clamped_dpi, phase);
                if (cg.metrics.width_px > 0 && cg.metrics.height_px > 0) {
                    const float snapped_x = snap_subpixel_origin(target_phys_x, use_subpx);
                    const float phys_x = snapped_x + cg.metrics.bearing_x_px;
                    const float baseline_y = static_cast<float>(line) * fm.line_height + fm.ascent - sg.y_offset;
                    const float phys_y = std::round(baseline_y * clamped_dpi - cg.metrics.bearing_y_px);
                    out.glyphs.push_back({
                        {phys_x / clamped_dpi, phys_y / clamped_dpi,
                         static_cast<float>(cg.metrics.width_px) / clamped_dpi,
                         static_cast<float>(cg.metrics.height_px) / clamped_dpi},
                        cg.uv_rect,
                        cg.page_index,
                        cg.is_color
                    });
                }
                pen_x += sg.x_advance;
            }

            out.clusters.push_back({
                tok.start + static_cast<size_t>(rel_cluster),
                tok.start + std::max(static_cast<size_t>(rel_cluster), rel_next_byte),
                cluster_x0,
                pen_x,
                line
            });
            idx = next_idx;
        }
    };

    for (const auto& tok : tokens) {
        if (tok.is_newline) {
            finish_line();
            continue;
        }
        if (tok.is_space && pen_x == 0.0f) continue;
        if (!tok.is_space && pen_x > 0.0f && pen_x + tok.run.width_dip > max_width) {
            finish_line();
        }
        emit_token(tok);
    }

    append_line_decorations(font, static_cast<float>(line) * fm.line_height, fm.ascent, pen_x, out.decoration_rects);
    max_line_w = std::max(max_line_w, pen_x);
    out.line_count = line + 1;
    out.size = {max_line_w, static_cast<float>(out.line_count) * fm.line_height};
    store_layout_cache(std::move(lkey), out);
    return out;
}

TextLayout GlyphCache::layout_text_elided(std::string_view utf8, const FontKey& font, float dpi_scale,
                                          float max_width, std::string_view ellipsis) {
    if (max_width <= 0.0f) return {};
    LayoutCacheKey lkey = make_layout_key(utf8, font, dpi_scale, 2, max_width, ellipsis);
    if (auto it = layout_cache_.find(lkey); it != layout_cache_.end()) {
        it->second.last_used = ++layout_tick_;
        touch_layout_pages(it->second.layout);
        return it->second.layout;
    }

    TextLayout full = layout_text(utf8, font, dpi_scale);
    if (full.size.width <= max_width) {
        store_layout_cache(std::move(lkey), full);
        return full;
    }

    float ell_w = measure_text(ellipsis, font, dpi_scale).width;
    if (ell_w >= max_width) {
        TextLayout res = layout_text(ellipsis, font, dpi_scale);
        store_layout_cache(std::move(lkey), res);
        return res;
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
    TextLayout res = layout_text(truncated, font, dpi_scale);
    store_layout_cache(std::move(lkey), res);
    return res;
}

Size GlyphCache::measure_text(std::string_view utf8, const FontKey& font, float dpi_scale) {
    LayoutCacheKey lkey = make_layout_key(utf8, font, dpi_scale, 0, 0.0f, {});
    if (auto it = layout_cache_.find(lkey); it != layout_cache_.end()) {
        it->second.last_used = ++layout_tick_;
        touch_layout_pages(it->second.layout);
        return it->second.layout.size;
    }
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    auto adv_fn = [&](uint32_t cp) { return get_glyph(font, cp, clamped_dpi, 0).metrics.advance_x; };
    ShapedRun shaped = shape_text(rasterizer_, utf8, font, clamped_dpi, adv_fn);
    return {shaped.width_dip, shaped.metrics.line_height};
}

} // namespace prismaui
