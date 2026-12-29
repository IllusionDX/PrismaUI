#include "prismaui/text/glyph_cache.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace prismaui {

const TextLayout& empty_text_layout() noexcept {
    static const TextLayout kEmpty{};
    return kEmpty;
}

namespace {

const std::shared_ptr<const TextLayout>& empty_text_layout_shared() {
    static const std::shared_ptr<const TextLayout> kEmptyShared = std::make_shared<const TextLayout>();
    return kEmptyShared;
}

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

void append_line_decorations(const FontKey& font, float x_start, float line_top_y, float ascent, float span_w,
                             Color color, bool has_custom_color,
                             std::vector<Rect>& out_rects,
                             std::vector<TextDecorationQuad>& out_styled) {
    if (span_w <= 0.0f) return;
    const float thickness = std::max(1.0f, std::round(font.size_px * 0.075f));
    if (font.underline) {
        const float uy = line_top_y + ascent + std::max(1.0f, font.size_px * 0.12f);
        Rect r{x_start, uy, span_w, thickness};
        out_rects.push_back(r);
        out_styled.push_back({r, color, has_custom_color});
    }
    if (font.strikethrough) {
        const float sy = line_top_y + ascent * 0.68f;
        Rect r{x_start, sy, span_w, thickness};
        out_rects.push_back(r);
        out_styled.push_back({r, color, has_custom_color});
    }
}

uint32_t decode_cp_for_cluster(std::string_view utf8, size_t pos, size_t& out_next) noexcept {
    if (pos >= utf8.size()) {
        out_next = utf8.size();
        return 0;
    }
    const auto b0 = static_cast<uint8_t>(utf8[pos]);
    if (b0 < 0x80u) {
        out_next = pos + 1;
        return b0;
    }
    if ((b0 & 0xE0u) == 0xC0u && pos + 1 < utf8.size()) {
        out_next = pos + 2;
        return ((static_cast<uint32_t>(b0 & 0x1Fu) << 6) |
                static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 1]) & 0x3Fu));
    }
    if ((b0 & 0xF0u) == 0xE0u && pos + 2 < utf8.size()) {
        out_next = pos + 3;
        return ((static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                (static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 1]) & 0x3Fu) << 6) |
                static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 2]) & 0x3Fu));
    }
    if ((b0 & 0xF8u) == 0xF0u && pos + 3 < utf8.size()) {
        out_next = pos + 4;
        return ((static_cast<uint32_t>(b0 & 0x07u) << 18) |
                (static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 1]) & 0x3Fu) << 12) |
                (static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 2]) & 0x3Fu) << 6) |
                static_cast<uint32_t>(static_cast<uint8_t>(utf8[pos + 3]) & 0x3Fu));
    }
    out_next = pos + 1;
    return 0xFFFDu;
}

bool is_cluster_extending_codepoint(uint32_t cp) noexcept {
    // Unicode combining diacritical marks, variation selectors, zero-width joiners, and skin-tone modifiers
    // attach to the preceding base character and must never become independent caret stops inside a cluster.
    return (cp >= 0x0300u && cp <= 0x036Fu) ||
           (cp >= 0x0483u && cp <= 0x0489u) ||
           (cp >= 0x0591u && cp <= 0x05BDu) ||
           (cp >= 0x064Bu && cp <= 0x065Fu) ||
           (cp >= 0x1AB0u && cp <= 0x1AFFu) ||
           (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
           (cp == 0x200Cu || cp == 0x200Du) ||
           (cp >= 0x20D0u && cp <= 0x20FFu) ||
           (cp >= 0xFE00u && cp <= 0xFE0Fu) ||
           (cp >= 0xFE20u && cp <= 0xFE2Fu) ||
           (cp >= 0x1F3FBu && cp <= 0x1F3FFu) ||
           (cp >= 0xE0100u && cp <= 0xE01EFu);
}

// Returns the absolute UTF-8 byte offsets of distinct grapheme-cluster base units inside `[c.byte_start, c.byte_end)`,
// followed by `c.byte_end` as the sentinel trailing offset.
// - Single scalar or base+combining mark (`"e\xCC\x81"`): `{byte_start, byte_end}` (1 unit)
// - Multi-letter ligature (`"fi"`): `{0, 1, 2}` (2 units, allowing mid-ligature caret placement)
void collect_cluster_grapheme_stops(std::string_view source_text, size_t byte_start, size_t byte_end,
                                    std::vector<size_t>& out_stops) {
    out_stops.clear();
    if (byte_end <= byte_start || source_text.empty() || byte_end > source_text.size()) {
        out_stops.push_back(byte_start);
        out_stops.push_back(std::max(byte_start, byte_end));
        return;
    }

    size_t pos = byte_start;
    bool prev_was_zwj = false;
    while (pos < byte_end) {
        size_t next = pos + 1;
        uint32_t cp = decode_cp_for_cluster(source_text, pos, next);
        next = std::min(next, byte_end);
        if (out_stops.empty()) {
            out_stops.push_back(pos);
        } else if (!prev_was_zwj && !is_cluster_extending_codepoint(cp)) {
            out_stops.push_back(pos);
        }
        prev_was_zwj = (cp == 0x200Du);
        pos = next;
    }
    if (out_stops.empty()) {
        out_stops.push_back(byte_start);
    }
    out_stops.push_back(byte_end);
}

float cluster_fraction_for_byte(std::string_view source_text, const GlyphCluster& c, size_t target_byte) {
    if (target_byte <= c.byte_start) return 0.0f;
    if (target_byte >= c.byte_end) return 1.0f;
    if (source_text.empty() || c.byte_end > source_text.size()) {
        const size_t len = std::max<size_t>(1, c.byte_end - c.byte_start);
        return static_cast<float>(target_byte - c.byte_start) / static_cast<float>(len);
    }

    std::vector<size_t> stops;
    collect_cluster_grapheme_stops(source_text, c.byte_start, c.byte_end, stops);
    const size_t units = stops.size() > 1 ? (stops.size() - 1) : 1;
    if (units <= 1) {
        return 0.0f;
    }
    for (size_t i = 0; i < units; ++i) {
        if (target_byte <= stops[i]) {
            return static_cast<float>(i) / static_cast<float>(units);
        }
        if (target_byte < stops[i + 1]) {
            return static_cast<float>(i) / static_cast<float>(units);
        }
    }
    return 1.0f;
}

TextLineMetrics line_metrics_or_fallback(const TextLayout& tl, int line_index) {
    if (line_index >= 0 && static_cast<size_t>(line_index) < tl.lines.size()) {
        return tl.lines[static_cast<size_t>(line_index)];
    }
    const float lh = std::max(1.0f, tl.line_height);
    TextLineMetrics m{};
    m.line_index = std::max(0, line_index);
    m.top_y = static_cast<float>(m.line_index) * lh;
    m.height = lh;
    m.ascent = tl.ascent;
    m.descent = tl.descent;
    m.baseline_y = m.top_y + tl.ascent;
    return m;
}

int find_line_for_y(const TextLayout& tl, float y_dip) {
    if (!tl.lines.empty()) {
        if (y_dip < tl.lines.front().top_y) return 0;
        for (size_t i = 0; i < tl.lines.size(); ++i) {
            if (y_dip < tl.lines[i].top_y + tl.lines[i].height) {
                return static_cast<int>(i);
            }
        }
        return static_cast<int>(tl.lines.size() - 1);
    }
    const float lh = std::max(1.0f, tl.line_height);
    int idx = static_cast<int>(std::floor(y_dip / lh));
    return std::clamp(idx, 0, std::max(0, tl.line_count - 1));
}

uint64_t hash_highlights_fnv1a(Color base_color, std::span<const TextHighlight> highlights) noexcept {
    uint64_t h = 14695981039346656037ull;
    auto mix_bytes = [&](const void* ptr, size_t len) {
        const auto* p = static_cast<const uint8_t*>(ptr);
        for (size_t i = 0; i < len; ++i) {
            h ^= static_cast<uint64_t>(p[i]);
            h *= 1099511628211ull;
        }
    };
    auto mix_u64 = [&](uint64_t v) { mix_bytes(&v, sizeof(v)); };
    auto mix_f32 = [&](float v) {
        int32_t q = static_cast<int32_t>(std::lround(v * 1000.0f));
        mix_bytes(&q, sizeof(q));
    };
    auto mix_color = [&](const Color& c) {
        mix_f32(c.r);
        mix_f32(c.g);
        mix_f32(c.b);
        mix_f32(c.a);
    };

    mix_color(base_color);
    mix_u64(highlights.size());
    for (const auto& hl : highlights) {
        mix_u64(hl.range.start);
        mix_u64(hl.range.end);
        const auto& s = hl.style;
        if (s.family.has_value()) mix_bytes(s.family->data(), s.family->size());
        if (s.size_px.has_value()) { mix_u64(1); mix_f32(*s.size_px); }
        if (s.weight.has_value()) { mix_u64(2); mix_u64(*s.weight); }
        if (s.italic.has_value()) { mix_u64(3); mix_u64(*s.italic ? 1 : 0); }
        if (s.letter_spacing.has_value()) { mix_u64(4); mix_f32(*s.letter_spacing); }
        if (s.tabular_nums.has_value()) { mix_u64(5); mix_u64(*s.tabular_nums ? 1 : 0); }
        if (s.color.has_value()) { mix_u64(6); mix_color(*s.color); }
        if (s.background.has_value()) {
            mix_u64(7);
            mix_color(*s.background);
            mix_f32(s.background_corners.tl);
        }
        if (s.underline.has_value()) { mix_u64(8); mix_u64(*s.underline ? 1 : 0); }
        if (s.underline_color.has_value()) { mix_u64(9); mix_color(*s.underline_color); }
        if (s.strikethrough.has_value()) { mix_u64(10); mix_u64(*s.strikethrough ? 1 : 0); }
        if (s.strikethrough_color.has_value()) { mix_u64(11); mix_color(*s.strikethrough_color); }
    }
    return h;
}

template <typename TKeyA, typename TKeyB>
bool cache_key_equal_impl(const TKeyA& a, const TKeyB& b) noexcept {
    return a.glyph_or_cp == b.glyph_or_cp &&
           a.size_tenths == b.size_tenths &&
           a.dpi_percent == b.dpi_percent &&
           a.weight == b.weight &&
           a.italic == b.italic &&
           a.is_glyph_index == b.is_glyph_index &&
           a.subpixel_phase == b.subpixel_phase &&
           std::string_view(a.family) == std::string_view(b.family);
}

template <typename TKey>
size_t cache_key_hash_impl(const TKey& k) noexcept {
    size_t h = std::hash<std::string_view>{}(std::string_view(k.family));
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

template <typename TKeyA, typename TKeyB>
bool layout_key_equal_impl(const TKeyA& a, const TKeyB& b) noexcept {
    return a.mode == b.mode &&
           a.flags == b.flags &&
           a.weight == b.weight &&
           a.style_digest == b.style_digest &&
           a.size_tenths == b.size_tenths &&
           a.dpi_percent == b.dpi_percent &&
           a.letter_spacing_hundredths == b.letter_spacing_hundredths &&
           a.max_width_tenths == b.max_width_tenths &&
           std::string_view(a.text) == std::string_view(b.text) &&
           std::string_view(a.family) == std::string_view(b.family) &&
           std::string_view(a.ellipsis) == std::string_view(b.ellipsis);
}

template <typename TKey>
size_t layout_key_hash_impl(const TKey& k) noexcept {
    size_t h = std::hash<std::string_view>{}(std::string_view(k.text));
    auto mix = [&](size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(std::hash<std::string_view>{}(std::string_view(k.family)));
    const std::string_view ell(k.ellipsis);
    if (!ell.empty()) mix(std::hash<std::string_view>{}(ell));
    mix(static_cast<size_t>(k.style_digest));
    mix(static_cast<size_t>(k.size_tenths));
    mix(static_cast<size_t>(k.dpi_percent));
    mix(static_cast<size_t>(k.letter_spacing_hundredths));
    mix(static_cast<size_t>(k.max_width_tenths));
    mix(static_cast<size_t>(k.weight));
    mix(static_cast<size_t>(k.flags) | (static_cast<size_t>(k.mode) << 8));
    return h;
}

} // namespace

size_t GlyphCache::CacheKeyHash::operator()(const CacheKey& k) const noexcept {
    return cache_key_hash_impl(k);
}

size_t GlyphCache::CacheKeyHash::operator()(const CacheKeyView& k) const noexcept {
    return cache_key_hash_impl(k);
}

bool GlyphCache::CacheKeyEqual::operator()(const CacheKey& a, const CacheKey& b) const noexcept {
    return cache_key_equal_impl(a, b);
}

bool GlyphCache::CacheKeyEqual::operator()(const CacheKey& a, const CacheKeyView& b) const noexcept {
    return cache_key_equal_impl(a, b);
}

bool GlyphCache::CacheKeyEqual::operator()(const CacheKeyView& a, const CacheKey& b) const noexcept {
    return cache_key_equal_impl(a, b);
}

bool GlyphCache::CacheKeyEqual::operator()(const CacheKeyView& a, const CacheKeyView& b) const noexcept {
    return cache_key_equal_impl(a, b);
}

size_t GlyphCache::LayoutCacheKeyHash::operator()(const LayoutCacheKey& k) const noexcept {
    return layout_key_hash_impl(k);
}

size_t GlyphCache::LayoutCacheKeyHash::operator()(const LayoutCacheKeyView& k) const noexcept {
    return layout_key_hash_impl(k);
}

bool GlyphCache::LayoutCacheKeyEqual::operator()(const LayoutCacheKey& a, const LayoutCacheKey& b) const noexcept {
    return layout_key_equal_impl(a, b);
}

bool GlyphCache::LayoutCacheKeyEqual::operator()(const LayoutCacheKey& a, const LayoutCacheKeyView& b) const noexcept {
    return layout_key_equal_impl(a, b);
}

bool GlyphCache::LayoutCacheKeyEqual::operator()(const LayoutCacheKeyView& a, const LayoutCacheKey& b) const noexcept {
    return layout_key_equal_impl(a, b);
}

bool GlyphCache::LayoutCacheKeyEqual::operator()(const LayoutCacheKeyView& a, const LayoutCacheKeyView& b) const noexcept {
    return layout_key_equal_impl(a, b);
}

GlyphCache::LayoutCacheKeyView GlyphCache::make_layout_key_view(
    std::string_view utf8, const FontKey& font, float dpi_scale,
    uint8_t mode, float max_width, std::string_view ellipsis,
    uint64_t style_digest) const noexcept {
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    LayoutCacheKeyView k{};
    k.text = utf8;
    k.family = font.family;
    k.ellipsis = ellipsis;
    k.style_digest = style_digest;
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

GlyphCache::LayoutCacheKey GlyphCache::materialize_layout_key(const LayoutCacheKeyView& view) {
    LayoutCacheKey k{};
    k.text.assign(view.text);
    k.family.assign(view.family);
    k.ellipsis.assign(view.ellipsis);
    k.style_digest = view.style_digest;
    k.size_tenths = view.size_tenths;
    k.dpi_percent = view.dpi_percent;
    k.letter_spacing_hundredths = view.letter_spacing_hundredths;
    k.max_width_tenths = view.max_width_tenths;
    k.weight = view.weight;
    k.flags = view.flags;
    k.mode = view.mode;
    return k;
}

void GlyphCache::lru_push_front(LayoutCacheEntry* node) noexcept {
    node->lru_prev = nullptr;
    node->lru_next = lru_head_;
    if (lru_head_) {
        lru_head_->lru_prev = node;
    } else {
        lru_tail_ = node;
    }
    lru_head_ = node;
}

void GlyphCache::lru_unlink(LayoutCacheEntry* node) noexcept {
    if (node->lru_prev) {
        node->lru_prev->lru_next = node->lru_next;
    } else if (lru_head_ == node) {
        lru_head_ = node->lru_next;
    }
    if (node->lru_next) {
        node->lru_next->lru_prev = node->lru_prev;
    } else if (lru_tail_ == node) {
        lru_tail_ = node->lru_prev;
    }
    node->lru_prev = nullptr;
    node->lru_next = nullptr;
}

void GlyphCache::lru_promote(LayoutCacheEntry* node) noexcept {
    if (lru_head_ == node) return;
    lru_unlink(node);
    lru_push_front(node);
}

void GlyphCache::clear_layout_cache_preserving_borrowed() {
    for (LayoutCacheEntry* cur = lru_head_; cur != nullptr; cur = cur->lru_next) {
        if (cur->raw_borrowed_frame == frame_tick_ && cur->layout) {
            retired_frame_layouts_.push_back(std::move(cur->layout));
        }
    }
    lru_head_ = nullptr;
    lru_tail_ = nullptr;
    layout_cache_.clear();
}

void GlyphCache::touch_layout_pages(const TextLayout& layout) noexcept {
    for (const auto& g : layout.glyphs) {
        if (g.page_index < pages_.size()) {
            pages_[g.page_index].last_used_frame = frame_tick_;
        }
    }
}

std::shared_ptr<const TextLayout> GlyphCache::find_layout_cached(const LayoutCacheKeyView& key_view,
                                                                 bool mark_raw_borrow) {
    auto it = layout_cache_.find(key_view);
    if (it == layout_cache_.end()) {
        return nullptr;
    }
    lru_promote(&it->second);
    if (mark_raw_borrow) {
        it->second.raw_borrowed_frame = frame_tick_;
    }
    touch_layout_pages(*it->second.layout);
    return it->second.layout;
}

std::shared_ptr<const TextLayout> GlyphCache::store_layout_cache(LayoutCacheKey key,
                                                                 std::shared_ptr<const TextLayout> layout,
                                                                 bool mark_raw_borrow) {
    if (auto existing = layout_cache_.find(key); existing != layout_cache_.end()) {
        if (existing->second.raw_borrowed_frame == frame_tick_ &&
            existing->second.layout && existing->second.layout != layout) {
            retired_frame_layouts_.push_back(std::move(existing->second.layout));
        }
        existing->second.layout = std::move(layout);
        if (mark_raw_borrow) {
            existing->second.raw_borrowed_frame = frame_tick_;
        }
        lru_promote(&existing->second);
        return existing->second.layout;
    }

    while (layout_cache_.size() >= max_layout_entries_ && lru_tail_ != nullptr) {
        LayoutCacheEntry* victim = lru_tail_;
        const LayoutCacheKey* victim_key = victim->key_ptr;
        lru_unlink(victim);
        if (!victim_key) break;
        auto vit = layout_cache_.find(*victim_key);
        if (vit == layout_cache_.end()) break;
        if (vit->second.raw_borrowed_frame == frame_tick_ && vit->second.layout) {
            retired_frame_layouts_.push_back(std::move(vit->second.layout));
        }
        layout_cache_.erase(vit);
        ++layout_eviction_count_;
    }

    LayoutCacheEntry entry{};
    entry.layout = std::move(layout);
    if (mark_raw_borrow) {
        entry.raw_borrowed_frame = frame_tick_;
    }
    auto [ins_it, _] = layout_cache_.emplace(std::move(key), std::move(entry));
    ins_it->second.key_ptr = &ins_it->first;
    lru_push_front(&ins_it->second);
    return ins_it->second.layout;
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
    lru_head_ = nullptr;
    lru_tail_ = nullptr;
    layout_cache_.clear();
    retired_frame_layouts_.clear();
    for (auto& p : pages_) {
        if (p.tex.valid()) gpu_.destroy_texture(p.tex);
    }
    pages_.clear();
}

TextureHandle GlyphCache::create_atlas_texture(int dim, bool want_color) {
    TextureDesc desc{};
    desc.width = dim;
    desc.height = dim;
    desc.format = want_color ? TextureFormat::Rgba8Unorm : TextureFormat::R8Unorm;
    desc.usage = static_cast<uint8_t>(TextureUsage::Sampled);
    desc.initial_data = nullptr;
    TextureHandle tex = gpu_.create_texture(desc);
    if (!tex.valid() && !want_color) {
        tex = gpu_.create_rgba8_texture(dim, dim, nullptr);
    }
    return tex;
}

uint32_t GlyphCache::add_atlas_page(int min_dim, bool want_color) {
    int dim = atlas_size_;
    while (dim < min_dim && dim < 4096) dim *= 2;
    AtlasPage page{};
    page.tex = create_atlas_texture(dim, want_color);
    page.cursor_x = 1;
    page.cursor_y = 1;
    page.shelf_h = 0;
    page.last_used_frame = frame_tick_;
    page.is_color = want_color;
    uint32_t idx = static_cast<uint32_t>(pages_.size());
    pages_.push_back(page);
    return idx;
}

bool GlyphCache::evict_lru_page(int min_dim, bool want_color, uint32_t& out_page) {
    uint64_t oldest_same_frame = std::numeric_limits<uint64_t>::max();
    uint32_t victim_same = 0xFFFFFFFFu;
    uint64_t oldest_any_frame = std::numeric_limits<uint64_t>::max();
    uint32_t victim_any = 0xFFFFFFFFu;

    for (uint32_t i = 0; i < pages_.size(); ++i) {
        const auto& p = pages_[i];
        if (!p.tex.valid()) continue;
        // Never evict an atlas page already referenced in the current frame.
        if (p.last_used_frame >= frame_tick_) continue;
        if (p.is_color == want_color && p.tex.width >= min_dim && p.tex.height >= min_dim) {
            if (p.last_used_frame < oldest_same_frame) {
                oldest_same_frame = p.last_used_frame;
                victim_same = i;
            }
        }
        if (p.last_used_frame < oldest_any_frame) {
            oldest_any_frame = p.last_used_frame;
            victim_any = i;
        }
    }

    const uint32_t victim = (victim_same != 0xFFFFFFFFu) ? victim_same : victim_any;
    if (victim == 0xFFFFFFFFu) return false;

    AtlasPage& vp = pages_[victim];
    if (vp.is_color != want_color || vp.tex.width < min_dim || vp.tex.height < min_dim) {
        int dim = std::max(atlas_size_, vp.tex.width);
        while (dim < min_dim && dim < 4096) dim *= 2;
        TextureHandle replacement = create_atlas_texture(dim, want_color);
        if (!replacement.valid()) return false;
        gpu_.destroy_texture(vp.tex);
        vp.tex = replacement;
        vp.is_color = want_color;
    }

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
    clear_layout_cache_preserving_borrowed();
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

bool GlyphCache::alloc_glyph_rect(int w, int h, bool want_color, uint32_t& out_page, int& out_x, int& out_y) {
    constexpr int kPad = 1;
    if (w <= 0 || h <= 0 || w + kPad * 2 > 4096 || h + kPad * 2 > 4096) return false;
    for (uint32_t i = 0; i < pages_.size(); ++i) {
        if (pages_[i].is_color == want_color && alloc_in_page(pages_[i], w, h, out_x, out_y)) {
            out_page = i;
            return true;
        }
    }

    const int req_dim = std::max(w, h) + kPad * 2;
    if (pages_.size() >= max_pages_) {
        uint32_t evicted_idx = 0;
        if (evict_lru_page(req_dim, want_color, evicted_idx) &&
            alloc_in_page(pages_[evicted_idx], w, h, out_x, out_y)) {
            out_page = evicted_idx;
            return true;
        }
    }

    uint32_t new_idx = add_atlas_page(req_dim, want_color);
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

    CacheKeyView key_view{};
    key_view.family = font.family;
    key_view.size_tenths = static_cast<int>(std::lround(font.size_px * 10.0f));
    key_view.dpi_percent = static_cast<int>(std::lround(clamped_dpi * 100.0f));
    key_view.weight = font.effective_weight();
    key_view.italic = font.italic;
    key_view.is_glyph_index = is_glyph_index;
    key_view.subpixel_phase = eff_phase;
    key_view.glyph_or_cp = glyph_id;

    auto it = entries_.find(key_view);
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

    const int gw = rg.metrics.width_px;
    const int gh = rg.metrics.height_px;
    const size_t px_count = (gw > 0 && gh > 0)
        ? static_cast<size_t>(gw) * static_cast<size_t>(gh)
        : 0;
    const bool has_rgba = rg.is_color && rg.rgba8.size() >= px_count * 4;
    const bool has_alpha = rg.alpha8.size() >= px_count;

    if (px_count > 0 && (has_rgba || has_alpha)) {
        uint32_t page_idx = 0;
        int ax = 0, ay = 0;
        if (alloc_glyph_rect(gw, gh, has_rgba, page_idx, ax, ay)) {
            AtlasPage& page = pages_[page_idx];
            const int pad_w = gw + 2;
            const int pad_h = gh + 2;

            if (!has_rgba && page.tex.format == TextureFormat::R8Unorm) {
                const size_t padded_bytes = static_cast<size_t>(pad_w) * static_cast<size_t>(pad_h);
                upload_scratch_.resize(padded_bytes);
                std::memset(upload_scratch_.data(), 0, padded_bytes);
                for (int r = 0; r < gh; ++r) {
                    std::memcpy(upload_scratch_.data() + static_cast<size_t>(r + 1) * static_cast<size_t>(pad_w) + 1u,
                                rg.alpha8.data() + static_cast<size_t>(r) * static_cast<size_t>(gw),
                                static_cast<size_t>(gw));
                }
                gpu_.update_texture(page.tex, ax - 1, ay - 1, pad_w, pad_h, upload_scratch_.data(), pad_w);
                cg.is_color = false;
            } else if (has_rgba) {
                const size_t row_bytes = static_cast<size_t>(pad_w) * 4u;
                const size_t padded_bytes = row_bytes * static_cast<size_t>(pad_h);
                upload_scratch_.resize(padded_bytes);
                std::memset(upload_scratch_.data(), 0, padded_bytes);
                for (int r = 0; r < gh; ++r) {
                    std::memcpy(upload_scratch_.data() + static_cast<size_t>(r + 1) * row_bytes + 4u,
                                rg.rgba8.data() + static_cast<size_t>(r) * static_cast<size_t>(gw) * 4u,
                                static_cast<size_t>(gw) * 4u);
                }
                gpu_.update_texture(page.tex, ax - 1, ay - 1, pad_w, pad_h,
                                    upload_scratch_.data(), static_cast<int>(row_bytes));
                cg.is_color = true;
            } else {
                const size_t row_bytes = static_cast<size_t>(pad_w) * 4u;
                const size_t padded_bytes = row_bytes * static_cast<size_t>(pad_h);
                upload_scratch_.resize(padded_bytes);
                std::memset(upload_scratch_.data(), 0, padded_bytes);
                for (int r = 0; r < gh; ++r) {
                    uint8_t* dst_row = upload_scratch_.data() + static_cast<size_t>(r + 1) * row_bytes + 4u;
                    const uint8_t* src_row = rg.alpha8.data() + static_cast<size_t>(r) * static_cast<size_t>(gw);
                    for (int c = 0; c < gw; ++c) {
                        dst_row[c * 4 + 0] = 255;
                        dst_row[c * 4 + 1] = 255;
                        dst_row[c * 4 + 2] = 255;
                        dst_row[c * 4 + 3] = src_row[c];
                    }
                }
                gpu_.update_rgba8_texture(page.tex, ax - 1, ay - 1, pad_w, pad_h,
                                          upload_scratch_.data(), static_cast<int>(row_bytes));
                cg.is_color = false;
            }

            const float inv_w = 1.0f / static_cast<float>(page.tex.width);
            const float inv_h = 1.0f / static_cast<float>(page.tex.height);
            cg.page_index = page_idx;
            cg.uv_rect = {
                static_cast<float>(ax) * inv_w,
                static_cast<float>(ay) * inv_h,
                static_cast<float>(gw) * inv_w,
                static_cast<float>(gh) * inv_h
            };
        } else {
            cg.metrics.width_px = 0;
            cg.metrics.height_px = 0;
        }
    }

    CacheKey owned_key{};
    owned_key.family.assign(key_view.family);
    owned_key.size_tenths = key_view.size_tenths;
    owned_key.dpi_percent = key_view.dpi_percent;
    owned_key.weight = key_view.weight;
    owned_key.italic = key_view.italic;
    owned_key.is_glyph_index = key_view.is_glyph_index;
    owned_key.subpixel_phase = key_view.subpixel_phase;
    owned_key.glyph_or_cp = key_view.glyph_or_cp;

    auto [inserted, _] = entries_.emplace(std::move(owned_key), cg);
    return inserted->second;
}

size_t TextLayout::hit_test_x(float x_dip, int line_index) const {
    size_t last_end = 0;
    bool seen_line = false;
    std::vector<size_t> stops;

    for (const auto& c : clusters) {
        if (c.line_index != line_index) continue;
        if (!seen_line && x_dip <= c.x_start) return c.byte_start;
        seen_line = true;

        if (x_dip < c.x_end) {
            const float span_w = c.x_end - c.x_start;
            if (span_w <= 1e-4f) return c.byte_start;
            collect_cluster_grapheme_stops(source_text, c.byte_start, c.byte_end, stops);
            const size_t units = stops.size() > 1 ? (stops.size() - 1) : 1;
            if (units <= 1) {
                const float mid = (c.x_start + c.x_end) * 0.5f;
                return (x_dip < mid) ? c.byte_start : c.byte_end;
            }
            const float rel = std::clamp((x_dip - c.x_start) / span_w, 0.0f, 1.0f);
            const size_t idx = std::min(units, static_cast<size_t>(std::floor(rel * static_cast<float>(units) + 0.5f)));
            return stops[idx];
        }
        last_end = c.byte_end;
    }

    if (!seen_line && line_index >= 0 && static_cast<size_t>(line_index) < lines.size()) {
        return lines[static_cast<size_t>(line_index)].byte_start;
    }
    return last_end;
}

size_t TextLayout::character_index_for_point(Vec2 local_pt) const {
    if (clusters.empty() && lines.empty()) return 0;
    const int target_line = find_line_for_y(*this, local_pt.y);
    return hit_test_x(local_pt.x, target_line);
}

std::optional<size_t> TextLayout::glyph_index_at_point(Vec2 local_pt) const {
    if (local_pt.x < 0.0f || local_pt.y < 0.0f || local_pt.y >= size.height) {
        return std::nullopt;
    }
    if (clusters.empty()) return std::nullopt;

    const int target_line = find_line_for_y(*this, local_pt.y);
    const TextLineMetrics lm = line_metrics_or_fallback(*this, target_line);
    if (local_pt.y < lm.top_y || local_pt.y >= lm.top_y + lm.height) {
        return std::nullopt;
    }

    std::vector<size_t> stops;
    for (const auto& c : clusters) {
        if (c.line_index != target_line) continue;
        if (local_pt.x >= c.x_start && local_pt.x < c.x_end) {
            collect_cluster_grapheme_stops(source_text, c.byte_start, c.byte_end, stops);
            const size_t units = stops.size() > 1 ? (stops.size() - 1) : 1;
            if (units <= 1) return c.byte_start;
            const float span_w = std::max(1e-4f, c.x_end - c.x_start);
            const float rel = std::clamp((local_pt.x - c.x_start) / span_w, 0.0f, 0.99999f);
            const size_t idx = std::min(units - 1, static_cast<size_t>(std::floor(rel * static_cast<float>(units))));
            return stops[idx];
        }
    }
    return std::nullopt;
}

std::vector<Rect> TextLayout::rects_for_range(size_t byte_start, size_t byte_end) const {
    std::vector<Rect> rects;
    if (byte_end < byte_start) std::swap(byte_start, byte_end);
    if (byte_end <= byte_start) return rects;

    if (!source_text.empty()) {
        byte_start = utf8_snap_char_boundary(source_text, byte_start);
        byte_end = utf8_snap_char_boundary(source_text, byte_end);
        if (byte_end <= byte_start) return rects;
    }

    bool active_line_open = false;
    int active_line = -1;
    float cur_x0 = 0.0f;
    float cur_x1 = 0.0f;

    auto flush_active = [&]() {
        if (active_line_open && cur_x1 > cur_x0) {
            const TextLineMetrics lm = line_metrics_or_fallback(*this, active_line);
            rects.push_back({cur_x0, lm.top_y, cur_x1 - cur_x0, lm.height});
        }
        active_line_open = false;
    };

    for (const auto& c : clusters) {
        if (c.byte_end <= byte_start || c.byte_start >= byte_end) continue;
        float x0 = c.x_start;
        float x1 = c.x_end;
        if (byte_start > c.byte_start && byte_start < c.byte_end) {
            const float t = cluster_fraction_for_byte(source_text, c, byte_start);
            x0 = c.x_start + (c.x_end - c.x_start) * t;
        }
        if (byte_end < c.byte_end && byte_end > c.byte_start) {
            const float t = cluster_fraction_for_byte(source_text, c, byte_end);
            x1 = c.x_start + (c.x_end - c.x_start) * t;
        }
        if (x1 <= x0) continue;

        if (!active_line_open || c.line_index != active_line) {
            flush_active();
            active_line_open = true;
            active_line = c.line_index;
            cur_x0 = x0;
            cur_x1 = x1;
        } else {
            cur_x0 = std::min(cur_x0, x0);
            cur_x1 = std::max(cur_x1, x1);
        }
    }
    flush_active();
    return rects;
}

Vec2 TextLayout::cursor_pos_for_byte(size_t byte_offset) const {
    if (!source_text.empty()) {
        byte_offset = utf8_snap_char_boundary(source_text, byte_offset);
    }

    // Check explicit empty lines (such as after a trailing '\n' or inside "\n\n") before falling back to clusters.
    for (const auto& lm : lines) {
        if (lm.byte_start == lm.byte_end && byte_offset == lm.byte_start) {
            return {0.0f, lm.top_y};
        }
    }

    if (clusters.empty()) {
        if (!lines.empty()) return {0.0f, lines.front().top_y};
        return {0.0f, 0.0f};
    }

    for (size_t i = 0; i < clusters.size(); ++i) {
        const auto& c = clusters[i];
        const TextLineMetrics lm = line_metrics_or_fallback(*this, c.line_index);
        if (byte_offset <= c.byte_start) {
            // If `byte_offset` sits right after the previous cluster on an earlier line (before a '\n'),
            // keep the caret at the trailing edge of that previous line rather than jumping across the newline.
            if (i > 0 && byte_offset == clusters[i - 1].byte_end && clusters[i - 1].line_index != c.line_index &&
                byte_offset < c.byte_start) {
                const TextLineMetrics prev_lm = line_metrics_or_fallback(*this, clusters[i - 1].line_index);
                return {clusters[i - 1].x_end, prev_lm.top_y};
            }
            return {c.x_start, lm.top_y};
        }
        if (byte_offset < c.byte_end) {
            const float t = cluster_fraction_for_byte(source_text, c, byte_offset);
            return {c.x_start + (c.x_end - c.x_start) * t, lm.top_y};
        }
    }

    if (!lines.empty() && byte_offset >= lines.back().byte_start && lines.back().width == 0.0f &&
        lines.back().line_index > clusters.back().line_index) {
        return {0.0f, lines.back().top_y};
    }

    const auto& last = clusters.back();
    const TextLineMetrics last_lm = line_metrics_or_fallback(*this, last.line_index);
    return {last.x_end, last_lm.top_y};
}

Rect TextLayout::bounds_for_range(size_t byte_start, size_t byte_end) const {
    if (byte_end < byte_start) std::swap(byte_start, byte_end);
    if (!source_text.empty()) {
        byte_start = utf8_snap_char_boundary(source_text, byte_start);
        byte_end = utf8_snap_char_boundary(source_text, byte_end);
    }

    if (byte_start < byte_end) {
        std::vector<Rect> line_rects = rects_for_range(byte_start, byte_end);
        if (!line_rects.empty()) {
            float min_x = line_rects.front().x;
            float min_y = line_rects.front().y;
            float max_r = line_rects.front().right();
            float max_b = line_rects.front().bottom();
            for (size_t i = 1; i < line_rects.size(); ++i) {
                min_x = std::min(min_x, line_rects[i].x);
                min_y = std::min(min_y, line_rects[i].y);
                max_r = std::max(max_r, line_rects[i].right());
                max_b = std::max(max_b, line_rects[i].bottom());
            }
            return {min_x, min_y, max_r - min_x, max_b - min_y};
        }
    }

    const Vec2 caret = cursor_pos_for_byte(byte_start);
    const int line_idx = find_line_for_y(*this, caret.y + 0.01f);
    const TextLineMetrics lm = line_metrics_or_fallback(*this, line_idx);
    return {caret.x, caret.y, 0.0f, lm.height};
}

Rect TextLayout::caret_rect_for_index(size_t byte_offset, float thickness_dip) const {
    Rect r = bounds_for_range(byte_offset, byte_offset);
    r.w = std::max(1.0f, thickness_dip);
    return r;
}

std::shared_ptr<const TextLayout> GlyphCache::layout_text_impl(std::string_view utf8, const FontKey& font,
                                                               float dpi_scale, bool mark_raw_borrow) {
    LayoutCacheKeyView lkey_view = make_layout_key_view(utf8, font, dpi_scale, 0, 0.0f, {});
    if (auto hit = find_layout_cached(lkey_view, mark_raw_borrow)) {
        return hit;
    }

    TextLayout out{};
    out.source_text.assign(utf8);
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    auto adv_fn = [&](uint32_t cp) { return get_glyph(font, cp, clamped_dpi, 0).metrics.advance_x; };
    const FontMetrics fm = rasterizer_.measure_font(font, clamped_dpi);

    out.line_height = fm.line_height;
    out.ascent = fm.ascent;
    out.descent = fm.descent;

    const float half_leading = std::max(0.0f, (fm.line_height - (fm.ascent + fm.descent)) * 0.5f);
    float max_line_w = 0.0f;
    int line_idx = 0;
    size_t line_start = 0;

    for (;;) {
        const size_t nl_pos = utf8.find('\n', line_start);
        const size_t raw_end = (nl_pos == std::string_view::npos) ? utf8.size() : nl_pos;
        const size_t slice_end = (raw_end > line_start && utf8[raw_end - 1] == '\r') ? (raw_end - 1) : raw_end;
        const std::string_view slice = utf8.substr(line_start, slice_end - line_start);

        ShapedRun shaped = shape_text(rasterizer_, slice, font, clamped_dpi, adv_fn);
        const float top_y = static_cast<float>(line_idx) * fm.line_height;
        const float baseline_y = top_y + half_leading + fm.ascent;
        float pen_x = 0.0f;

        size_t idx = 0;
        while (idx < shaped.glyphs.size()) {
            const uint32_t cluster_b = shaped.glyphs[idx].cluster_byte;
            size_t next_idx = idx + 1;
            while (next_idx < shaped.glyphs.size() && shaped.glyphs[next_idx].cluster_byte == cluster_b) {
                ++next_idx;
            }
            const size_t next_local_byte = (next_idx < shaped.glyphs.size())
                ? static_cast<size_t>(shaped.glyphs[next_idx].cluster_byte)
                : slice.size();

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

            const size_t abs_b0 = line_start + static_cast<size_t>(cluster_b);
            const size_t abs_b1 = line_start + std::max(static_cast<size_t>(cluster_b), next_local_byte);
            out.clusters.push_back({abs_b0, abs_b1, cluster_x0, pen_x, line_idx});
            idx = next_idx;
        }

        append_line_decorations(font, 0.0f, top_y + half_leading, fm.ascent, pen_x,
                                Color{1.0f, 1.0f, 1.0f, 1.0f}, false,
                                out.decoration_rects, out.styled_decorations);
        out.lines.push_back({line_idx, top_y, fm.line_height, fm.ascent, fm.descent,
                             baseline_y, pen_x, line_start, raw_end});
        max_line_w = std::max(max_line_w, pen_x);
        ++line_idx;

        if (nl_pos == std::string_view::npos) break;
        line_start = nl_pos + 1;
    }

    out.line_count = std::max(1, line_idx);
    out.size = {max_line_w, static_cast<float>(out.line_count) * fm.line_height};
    return store_layout_cache(materialize_layout_key(lkey_view),
                              std::make_shared<const TextLayout>(std::move(out)),
                              mark_raw_borrow);
}

std::shared_ptr<const TextLayout> GlyphCache::layout_text_wrapped_impl(std::string_view utf8, const FontKey& font,
                                                                       float dpi_scale, float max_width,
                                                                       bool mark_raw_borrow) {
    if (max_width <= 0.0f) return layout_text_impl(utf8, font, dpi_scale, mark_raw_borrow);

    LayoutCacheKeyView lkey_view = make_layout_key_view(utf8, font, dpi_scale, 1, max_width, {});
    if (auto hit = find_layout_cached(lkey_view, mark_raw_borrow)) {
        return hit;
    }

    TextLayout out{};
    out.source_text.assign(utf8);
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
    size_t line_byte_start = 0;
    size_t line_byte_end = 0;

    auto finish_line = [&](size_t next_line_start) {
        const float top_y = static_cast<float>(line) * fm.line_height;
        append_line_decorations(font, 0.0f, top_y, fm.ascent, pen_x,
                                Color{1.0f, 1.0f, 1.0f, 1.0f}, false,
                                out.decoration_rects, out.styled_decorations);
        out.lines.push_back({line, top_y, fm.line_height, fm.ascent, fm.descent,
                             top_y + fm.ascent, pen_x, line_byte_start, line_byte_end});
        max_line_w = std::max(max_line_w, pen_x);
        pen_x = 0.0f;
        ++line;
        line_byte_start = next_line_start;
        line_byte_end = next_line_start;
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

            const size_t abs_b0 = tok.start + static_cast<size_t>(rel_cluster);
            const size_t abs_b1 = tok.start + std::max(static_cast<size_t>(rel_cluster), rel_next_byte);

            float cluster_adv = 0.0f;
            for (size_t k = idx; k < next_idx; ++k) cluster_adv += tok.run.glyphs[k].x_advance;

            if (pen_x > 0.0f && pen_x + cluster_adv > max_width) {
                finish_line(abs_b0);
            }

            if (pen_x == 0.0f && line_byte_start == line_byte_end) {
                line_byte_start = abs_b0;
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

            out.clusters.push_back({abs_b0, abs_b1, cluster_x0, pen_x, line});
            line_byte_end = abs_b1;
            idx = next_idx;
        }
    };

    for (const auto& tok : tokens) {
        if (tok.is_newline) {
            line_byte_end = std::max(line_byte_end, tok.start);
            finish_line(tok.end);
            continue;
        }
        if (tok.is_space && pen_x == 0.0f) {
            line_byte_start = tok.end;
            line_byte_end = tok.end;
            continue;
        }
        if (!tok.is_space && pen_x > 0.0f && pen_x + tok.run.width_dip > max_width) {
            finish_line(tok.start);
        }
        emit_token(tok);
    }

    const float final_top_y = static_cast<float>(line) * fm.line_height;
    append_line_decorations(font, 0.0f, final_top_y, fm.ascent, pen_x,
                            Color{1.0f, 1.0f, 1.0f, 1.0f}, false,
                            out.decoration_rects, out.styled_decorations);
    out.lines.push_back({line, final_top_y, fm.line_height, fm.ascent, fm.descent,
                         final_top_y + fm.ascent, pen_x, line_byte_start, utf8.size()});
    max_line_w = std::max(max_line_w, pen_x);
    out.line_count = line + 1;
    out.size = {max_line_w, static_cast<float>(out.line_count) * fm.line_height};
    return store_layout_cache(materialize_layout_key(lkey_view),
                              std::make_shared<const TextLayout>(std::move(out)),
                              mark_raw_borrow);
}

std::shared_ptr<const TextLayout> GlyphCache::layout_text_elided_impl(std::string_view utf8, const FontKey& font,
                                                                      float dpi_scale, float max_width,
                                                                      std::string_view ellipsis,
                                                                      bool mark_raw_borrow) {
    if (max_width <= 0.0f) return empty_text_layout_shared();

    LayoutCacheKeyView lkey_view = make_layout_key_view(utf8, font, dpi_scale, 2, max_width, ellipsis);
    if (auto hit = find_layout_cached(lkey_view, mark_raw_borrow)) {
        return hit;
    }

    std::shared_ptr<const TextLayout> full = layout_text_impl(utf8, font, dpi_scale, false);
    if (full->size.width <= max_width) {
        return store_layout_cache(materialize_layout_key(lkey_view), std::move(full), mark_raw_borrow);
    }

    const float ell_w = measure_text(ellipsis, font, dpi_scale).width;
    if (ell_w >= max_width) {
        std::shared_ptr<const TextLayout> res = layout_text_impl(ellipsis, font, dpi_scale, false);
        return store_layout_cache(materialize_layout_key(lkey_view), std::move(res), mark_raw_borrow);
    }

    const float budget = max_width - ell_w;
    size_t cut_byte = 0;
    for (const auto& c : full->clusters) {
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
    std::shared_ptr<const TextLayout> res = layout_text_impl(truncated, font, dpi_scale, false);
    return store_layout_cache(materialize_layout_key(lkey_view), std::move(res), mark_raw_borrow);
}

std::shared_ptr<const TextLayout> GlyphCache::layout_styled_text_impl(
    std::string_view utf8, const FontKey& base_font, Color base_color,
    std::span<const TextHighlight> highlights, float dpi_scale,
    float max_width, bool elide, std::string_view ellipsis, bool mark_raw_borrow) {
    const uint8_t mode = elide ? 5u : (max_width > 0.0f ? 4u : 3u);
    const uint64_t digest = hash_highlights_fnv1a(base_color, highlights);
    LayoutCacheKeyView lkey_view = make_layout_key_view(utf8, base_font, dpi_scale, mode, max_width, ellipsis, digest);
    if (auto hit = find_layout_cached(lkey_view, mark_raw_borrow)) {
        return hit;
    }

    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const bool use_subpx = subpixel_positioning_ && rasterizer_.supports_subpixel_positioning();
    const FontMetrics base_fm = rasterizer_.measure_font(base_font, clamped_dpi);

    // Collect sorted UTF-8 scalar boundary split points across all highlight intervals.
    std::vector<size_t> cuts;
    cuts.reserve(highlights.size() * 2 + 2);
    cuts.push_back(0);
    cuts.push_back(utf8.size());
    for (const auto& hl : highlights) {
        const size_t s = utf8_snap_char_boundary(utf8, hl.range.min());
        const size_t e = utf8_snap_char_boundary(utf8, hl.range.max());
        if (s < e) {
            cuts.push_back(s);
            cuts.push_back(e);
        }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    struct ResolvedRunStyle {
        FontKey font;
        FontMetrics metrics;
        Color fg;
        std::optional<Color> bg;
        Corners bg_corners;
        Color underline_col;
        Color strikethrough_col;
    };

    auto resolve_at = [&](size_t b0, size_t b1) -> ResolvedRunStyle {
        TextSpanStyle merged{};
        for (const auto& hl : highlights) {
            const size_t hs = utf8_snap_char_boundary(utf8, hl.range.min());
            const size_t he = utf8_snap_char_boundary(utf8, hl.range.max());
            if (hs <= b0 && he >= b1) {
                merged.merge_from(hl.style);
            }
        }
        ResolvedRunStyle r{};
        r.font = merged.resolve_font(base_font);
        r.metrics = rasterizer_.measure_font(r.font, clamped_dpi);
        r.fg = merged.color.value_or(base_color);
        r.bg = merged.background;
        r.bg_corners = merged.background_corners;
        r.underline_col = merged.underline_color.value_or(r.fg);
        r.strikethrough_col = merged.strikethrough_color.value_or(r.fg);
        return r;
    };

    struct SubToken {
        size_t start = 0;
        size_t end = 0;
        bool is_newline = false;
        bool is_space = false;
        ResolvedRunStyle style;
        ShapedRun shaped;
    };

    std::vector<SubToken> tokens;
    for (size_t ci = 0; ci + 1 < cuts.size(); ++ci) {
        const size_t r0 = cuts[ci];
        const size_t r1 = cuts[ci + 1];
        if (r1 <= r0) continue;
        ResolvedRunStyle rstyle = resolve_at(r0, r1);
        auto adv_fn = [&](uint32_t cp) { return get_glyph(rstyle.font, cp, clamped_dpi, 0).metrics.advance_x; };

        size_t p = r0;
        while (p < r1) {
            const size_t ts = p;
            if (utf8[p] == '\n') {
                if (!elide) {
                    tokens.push_back({ts, p + 1, true, false, rstyle, {}});
                }
                ++p;
                continue;
            }
            if (utf8[p] == ' ' || utf8[p] == '\t') {
                while (p < r1 && (utf8[p] == ' ' || utf8[p] == '\t')) ++p;
                ShapedRun sr = shape_text(rasterizer_, utf8.substr(ts, p - ts), rstyle.font, clamped_dpi, adv_fn);
                tokens.push_back({ts, p, false, true, rstyle, std::move(sr)});
                continue;
            }
            while (p < r1 && utf8[p] != ' ' && utf8[p] != '\t' && utf8[p] != '\n') ++p;
            ShapedRun sr = shape_text(rasterizer_, utf8.substr(ts, p - ts), rstyle.font, clamped_dpi, adv_fn);
            tokens.push_back({ts, p, false, false, rstyle, std::move(sr)});
        }
    }

    const bool wrap_lines = (max_width > 0.0f && !elide);

    struct PendingGlyph {
        uint32_t glyph_id = 0;
        uint32_t codepoint = 0;
        bool is_glyph_index = false;
        float pen_x = 0.0f;
        float x_offset = 0.0f;
        float y_offset = 0.0f;
        FontKey font;
        Color color;
    };

    struct PendingSpanBox {
        float x0 = 0.0f;
        float x1 = 0.0f;
        ResolvedRunStyle style;
    };

    struct BuiltLine {
        size_t byte_start = 0;
        size_t byte_end = 0;
        float width = 0.0f;
        float max_ascent = 0.0f;
        float max_descent = 0.0f;
        float max_line_h = 0.0f;
        std::vector<PendingGlyph> glyphs;
        std::vector<GlyphCluster> clusters;
        std::vector<PendingSpanBox> span_boxes;
    };

    std::vector<BuiltLine> built_lines;
    auto make_empty_line = [&](size_t b_pos) -> BuiltLine {
        BuiltLine bl{};
        bl.byte_start = b_pos;
        bl.byte_end = b_pos;
        bl.max_ascent = base_fm.ascent;
        bl.max_descent = base_fm.descent;
        bl.max_line_h = base_fm.line_height;
        return bl;
    };
    built_lines.push_back(make_empty_line(0));

    float pen_x = 0.0f;

    auto push_new_line = [&](size_t next_b) {
        built_lines.back().width = pen_x;
        pen_x = 0.0f;
        built_lines.push_back(make_empty_line(next_b));
    };

    auto colors_eq = [](const Color& a, const Color& b) noexcept {
        return std::fabs(a.r - b.r) <= 1e-4f &&
               std::fabs(a.g - b.g) <= 1e-4f &&
               std::fabs(a.b - b.b) <= 1e-4f &&
               std::fabs(a.a - b.a) <= 1e-4f;
    };

    auto append_or_merge_span_box = [&](BuiltLine& line_ref, float x0, float x1, const ResolvedRunStyle& st) {
        if (x1 <= x0) return;
        auto& boxes = line_ref.span_boxes;
        if (!boxes.empty() &&
            std::fabs(boxes.back().x1 - x0) <= 1e-3f &&
            boxes.back().style.bg.has_value() == st.bg.has_value() &&
            (!boxes.back().style.bg.has_value() || colors_eq(*boxes.back().style.bg, *st.bg)) &&
            boxes.back().style.font.underline == st.font.underline &&
            colors_eq(boxes.back().style.underline_col, st.underline_col) &&
            boxes.back().style.font.strikethrough == st.font.strikethrough &&
            colors_eq(boxes.back().style.strikethrough_col, st.strikethrough_col) &&
            std::fabs(boxes.back().style.font.size_px - st.font.size_px) <= 1e-2f) {
            boxes.back().x1 = x1;
        } else {
            boxes.push_back({x0, x1, st});
        }
    };

    auto emit_sub_token = [&](const SubToken& tok) {
        BuiltLine& cur_line = built_lines.back();
        cur_line.max_ascent = std::max(cur_line.max_ascent, tok.style.metrics.ascent);
        cur_line.max_descent = std::max(cur_line.max_descent, tok.style.metrics.descent);
        cur_line.max_line_h = std::max(cur_line.max_line_h, tok.style.metrics.line_height);

        size_t idx = 0;
        float span_seg_x0 = pen_x;
        while (idx < tok.shaped.glyphs.size()) {
            const uint32_t rel_cluster = tok.shaped.glyphs[idx].cluster_byte;
            size_t next_idx = idx + 1;
            while (next_idx < tok.shaped.glyphs.size() && tok.shaped.glyphs[next_idx].cluster_byte == rel_cluster) {
                ++next_idx;
            }
            const size_t rel_next_byte = (next_idx < tok.shaped.glyphs.size())
                ? static_cast<size_t>(tok.shaped.glyphs[next_idx].cluster_byte)
                : (tok.end - tok.start);

            const size_t abs_b0 = tok.start + static_cast<size_t>(rel_cluster);
            const size_t abs_b1 = tok.start + std::max(static_cast<size_t>(rel_cluster), rel_next_byte);

            float cluster_adv = 0.0f;
            for (size_t k = idx; k < next_idx; ++k) cluster_adv += tok.shaped.glyphs[k].x_advance;

            if (wrap_lines && pen_x > 0.0f && pen_x + cluster_adv > max_width) {
                if (pen_x > span_seg_x0) {
                    append_or_merge_span_box(built_lines.back(), span_seg_x0, pen_x, tok.style);
                }
                push_new_line(abs_b0);
                BuiltLine& nl = built_lines.back();
                nl.max_ascent = std::max(nl.max_ascent, tok.style.metrics.ascent);
                nl.max_descent = std::max(nl.max_descent, tok.style.metrics.descent);
                nl.max_line_h = std::max(nl.max_line_h, tok.style.metrics.line_height);
                span_seg_x0 = 0.0f;
            }

            BuiltLine& active = built_lines.back();
            if (active.clusters.empty() && pen_x == 0.0f) {
                active.byte_start = abs_b0;
            }

            const float cluster_x0 = pen_x;
            for (size_t k = idx; k < next_idx; ++k) {
                const ShapedGlyph& sg = tok.shaped.glyphs[k];
                active.glyphs.push_back({
                    sg.glyph_id,
                    sg.codepoint,
                    sg.is_glyph_index,
                    pen_x,
                    sg.x_offset,
                    sg.y_offset,
                    tok.style.font,
                    tok.style.fg
                });
                pen_x += sg.x_advance;
            }
            active.clusters.push_back({abs_b0, abs_b1, cluster_x0, pen_x,
                                       static_cast<int>(built_lines.size() - 1)});
            active.byte_end = abs_b1;
            idx = next_idx;
        }

        if (pen_x > span_seg_x0) {
            append_or_merge_span_box(built_lines.back(), span_seg_x0, pen_x, tok.style);
        }
    };

    // Group contiguous non-space tokens across style boundaries so mid-word highlights
    // (such as `"Prisma"` + `"UI"`) wrap together as one word rather than splitting mid-word.
    size_t ti = 0;
    while (ti < tokens.size()) {
        const SubToken& tok = tokens[ti];
        if (tok.is_newline) {
            built_lines.back().byte_end = std::max(built_lines.back().byte_end, tok.start);
            push_new_line(tok.end);
            ++ti;
            continue;
        }
        if (tok.is_space) {
            if (wrap_lines && pen_x == 0.0f) {
                built_lines.back().byte_start = tok.end;
                built_lines.back().byte_end = tok.end;
            } else {
                emit_sub_token(tok);
            }
            ++ti;
            continue;
        }

        size_t word_end_ti = ti + 1;
        float composite_word_w = tok.shaped.width_dip;
        while (word_end_ti < tokens.size() &&
               !tokens[word_end_ti].is_newline &&
               !tokens[word_end_ti].is_space) {
            composite_word_w += tokens[word_end_ti].shaped.width_dip;
            ++word_end_ti;
        }

        if (wrap_lines && pen_x > 0.0f && pen_x + composite_word_w > max_width) {
            push_new_line(tok.start);
        }
        for (size_t k = ti; k < word_end_ti; ++k) {
            emit_sub_token(tokens[k]);
        }
        ti = word_end_ti;
    }
    built_lines.back().width = pen_x;
    if (!built_lines.empty()) {
        built_lines.back().byte_end = std::max(built_lines.back().byte_end, utf8.size());
    }

    // Handle single-line elision across styled spans when `elide && max_width > 0`.
    if (elide && max_width > 0.0f && !built_lines.empty() && built_lines.front().width > max_width) {
        const float ell_w = measure_text(ellipsis, base_font, clamped_dpi).width;
        const float budget = std::max(0.0f, max_width - ell_w);
        size_t cut_b = 0;
        for (const auto& c : built_lines.front().clusters) {
            if (c.x_end <= budget) cut_b = c.byte_end;
            else break;
        }
        std::string trunc;
        trunc.reserve(cut_b + ellipsis.size());
        trunc.append(utf8.data(), cut_b);
        trunc.append(ellipsis.data(), ellipsis.size());

        std::vector<TextHighlight> clamped_hl;
        clamped_hl.reserve(highlights.size());
        for (const auto& hl : highlights) {
            if (hl.range.min() < cut_b) {
                clamped_hl.push_back({{hl.range.min(), std::min(hl.range.max(), cut_b)}, hl.style});
            }
        }
        std::shared_ptr<const TextLayout> elided_res =
            layout_styled_text_impl(trunc, base_font, base_color, clamped_hl, clamped_dpi, 0.0f, false, ellipsis, false);
        return store_layout_cache(materialize_layout_key(lkey_view), std::move(elided_res), mark_raw_borrow);
    }

    TextLayout out{};
    out.source_text.assign(utf8);
    out.line_height = base_fm.line_height;
    out.ascent = base_fm.ascent;
    out.descent = base_fm.descent;
    out.line_count = static_cast<int>(built_lines.size());

    float y_cursor = 0.0f;
    float max_w = 0.0f;

    for (size_t li = 0; li < built_lines.size(); ++li) {
        BuiltLine& bl = built_lines[li];
        const float natural_h = bl.max_ascent + bl.max_descent;
        const float lh = std::max(bl.max_line_h, natural_h);
        const float half_lead = std::max(0.0f, (lh - natural_h) * 0.5f);
        const float baseline_y = y_cursor + half_lead + bl.max_ascent;

        out.lines.push_back({
            static_cast<int>(li),
            y_cursor,
            lh,
            bl.max_ascent,
            bl.max_descent,
            baseline_y,
            bl.width,
            bl.byte_start,
            bl.byte_end
        });

        for (const auto& sb : bl.span_boxes) {
            if (sb.style.bg.has_value() && !sb.style.bg->is_transparent() && sb.x1 > sb.x0) {
                out.background_quads.push_back({
                    {sb.x0, y_cursor, sb.x1 - sb.x0, lh},
                    *sb.style.bg,
                    sb.style.bg_corners
                });
            }
            if (sb.style.font.underline) {
                FontKey ufont = sb.style.font;
                ufont.strikethrough = false;
                append_line_decorations(ufont, sb.x0, y_cursor + half_lead, bl.max_ascent, sb.x1 - sb.x0,
                                        sb.style.underline_col, true,
                                        out.decoration_rects, out.styled_decorations);
            }
            if (sb.style.font.strikethrough) {
                FontKey sfont = sb.style.font;
                sfont.underline = false;
                append_line_decorations(sfont, sb.x0, y_cursor + half_lead, bl.max_ascent, sb.x1 - sb.x0,
                                        sb.style.strikethrough_col, true,
                                        out.decoration_rects, out.styled_decorations);
            }
        }

        for (const auto& pg_in : bl.glyphs) {
            const float target_phys_x = (pg_in.pen_x + pg_in.x_offset) * clamped_dpi;
            const uint8_t phase = quantize_subpixel_phase(target_phys_x, use_subpx);
            const CachedGlyph& cg = get_shaped_glyph(pg_in.font, pg_in.glyph_id, pg_in.is_glyph_index,
                                                     pg_in.codepoint, clamped_dpi, phase);
            if (cg.metrics.width_px > 0 && cg.metrics.height_px > 0) {
                const float snapped_x = snap_subpixel_origin(target_phys_x, use_subpx);
                const float phys_x = snapped_x + cg.metrics.bearing_x_px;
                const float phys_y = std::round((baseline_y - pg_in.y_offset) * clamped_dpi - cg.metrics.bearing_y_px);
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
                pg.color = pg_in.color;
                pg.has_custom_color = true;
                out.glyphs.push_back(pg);
            }
        }

        for (auto& cl : bl.clusters) {
            cl.line_index = static_cast<int>(li);
            out.clusters.push_back(cl);
        }

        max_w = std::max(max_w, bl.width);
        y_cursor += lh;
    }

    out.size = {max_w, y_cursor};
    return store_layout_cache(materialize_layout_key(lkey_view),
                              std::make_shared<const TextLayout>(std::move(out)),
                              mark_raw_borrow);
}

const TextLayout* GlyphCache::layout_text_ptr(std::string_view utf8, const FontKey& font, float dpi_scale) {
    return layout_text_impl(utf8, font, dpi_scale, /*mark_raw_borrow=*/true).get();
}

const TextLayout* GlyphCache::layout_text_wrapped_ptr(std::string_view utf8, const FontKey& font,
                                                      float dpi_scale, float max_width) {
    return layout_text_wrapped_impl(utf8, font, dpi_scale, max_width, /*mark_raw_borrow=*/true).get();
}

const TextLayout* GlyphCache::layout_text_elided_ptr(std::string_view utf8, const FontKey& font,
                                                     float dpi_scale, float max_width,
                                                     std::string_view ellipsis) {
    return layout_text_elided_impl(utf8, font, dpi_scale, max_width, ellipsis, /*mark_raw_borrow=*/true).get();
}

const TextLayout* GlyphCache::layout_styled_text_ptr(std::string_view utf8, const FontKey& base_font,
                                                     Color base_color, std::span<const TextHighlight> highlights,
                                                     float dpi_scale, float max_width, bool elide,
                                                     std::string_view ellipsis) {
    return layout_styled_text_impl(utf8, base_font, base_color, highlights, dpi_scale,
                                   max_width, elide, ellipsis, /*mark_raw_borrow=*/true).get();
}

std::shared_ptr<const TextLayout> GlyphCache::layout_text_shared(std::string_view utf8, const FontKey& font,
                                                                 float dpi_scale) {
    return layout_text_impl(utf8, font, dpi_scale, /*mark_raw_borrow=*/false);
}

std::shared_ptr<const TextLayout> GlyphCache::layout_text_wrapped_shared(std::string_view utf8, const FontKey& font,
                                                                         float dpi_scale, float max_width) {
    return layout_text_wrapped_impl(utf8, font, dpi_scale, max_width, /*mark_raw_borrow=*/false);
}

std::shared_ptr<const TextLayout> GlyphCache::layout_text_elided_shared(std::string_view utf8, const FontKey& font,
                                                                        float dpi_scale, float max_width,
                                                                        std::string_view ellipsis) {
    return layout_text_elided_impl(utf8, font, dpi_scale, max_width, ellipsis, /*mark_raw_borrow=*/false);
}

std::shared_ptr<const TextLayout> GlyphCache::layout_styled_text_shared(
    std::string_view utf8, const FontKey& base_font, Color base_color,
    std::span<const TextHighlight> highlights, float dpi_scale,
    float max_width, bool elide, std::string_view ellipsis) {
    return layout_styled_text_impl(utf8, base_font, base_color, highlights, dpi_scale,
                                   max_width, elide, ellipsis, /*mark_raw_borrow=*/false);
}

TextLayout GlyphCache::layout_text(std::string_view utf8, const FontKey& font, float dpi_scale) {
    return *layout_text_impl(utf8, font, dpi_scale, /*mark_raw_borrow=*/false);
}

TextLayout GlyphCache::layout_text_wrapped(std::string_view utf8, const FontKey& font, float dpi_scale, float max_width) {
    return *layout_text_wrapped_impl(utf8, font, dpi_scale, max_width, /*mark_raw_borrow=*/false);
}

TextLayout GlyphCache::layout_text_elided(std::string_view utf8, const FontKey& font, float dpi_scale,
                                          float max_width, std::string_view ellipsis) {
    return *layout_text_elided_impl(utf8, font, dpi_scale, max_width, ellipsis, /*mark_raw_borrow=*/false);
}

TextLayout GlyphCache::layout_styled_text(std::string_view utf8, const FontKey& base_font, Color base_color,
                                          std::span<const TextHighlight> highlights, float dpi_scale,
                                          float max_width, bool elide, std::string_view ellipsis) {
    return *layout_styled_text_impl(utf8, base_font, base_color, highlights, dpi_scale,
                                    max_width, elide, ellipsis, /*mark_raw_borrow=*/false);
}

Size GlyphCache::measure_text(std::string_view utf8, const FontKey& font, float dpi_scale) {
    LayoutCacheKeyView lkey_view = make_layout_key_view(utf8, font, dpi_scale, 0, 0.0f, {});
    if (auto hit = find_layout_cached(lkey_view, /*mark_raw_borrow=*/false)) {
        return hit->size;
    }
    const float clamped_dpi = std::max(0.5f, dpi_scale);
    auto adv_fn = [&](uint32_t cp) { return get_glyph(font, cp, clamped_dpi, 0).metrics.advance_x; };
    ShapedRun shaped = shape_text(rasterizer_, utf8, font, clamped_dpi, adv_fn);
    return {shaped.width_dip, shaped.metrics.line_height};
}

} // namespace prismaui
