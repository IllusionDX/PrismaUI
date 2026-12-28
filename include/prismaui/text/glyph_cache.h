#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/text/font_rasterizer.h"
#include "prismaui/text/text_shaper.h"

namespace prismaui {

struct CachedGlyph {
    GlyphMetrics metrics{};
    Rect uv_rect{};
    uint32_t page_index = 0;
    bool is_color = false;
    bool valid = false;
};

struct PositionedGlyph {
    Rect bounds{};
    Rect uv_rect{};
    uint32_t page_index = 0;
    bool is_color = false;
};

struct GlyphCluster {
    size_t byte_start = 0;
    size_t byte_end = 0;
    float x_start = 0.0f;
    float x_end = 0.0f;
    int line_index = 0;
};

struct TextLayout {
    Size size{};
    int line_count = 1;
    float line_height = 16.0f;
    float ascent = 12.0f;
    float descent = 4.0f;
    std::vector<PositionedGlyph> glyphs;
    std::vector<GlyphCluster> clusters;
    std::vector<Rect> decoration_rects; // Underline / strikethrough quads in local DIPs

    size_t hit_test_x(float x_dip, int line_index = 0) const;
    size_t hit_test_point(Vec2 local_pt) const;
    std::vector<Rect> rects_for_range(size_t byte_start, size_t byte_end) const;
    Vec2 cursor_pos_for_byte(size_t byte_offset) const;
};

/// Multi-page DPI-exact CPU->GPU glyph atlas cache with bounded LRU page eviction,
/// 4-phase horizontal subpixel positioning, and RGBA8 color glyph support.
class GlyphCache {
public:
    GlyphCache(FontRasterizer& rasterizer, GpuContext& gpu, int atlas_size = 1024, size_t max_pages = 8);
    ~GlyphCache();

    GlyphCache(const GlyphCache&) = delete;
    GlyphCache& operator=(const GlyphCache&) = delete;

    void begin_frame() noexcept { ++frame_tick_; }
    void set_max_pages(size_t max_pages) noexcept { max_pages_ = max_pages < 2 ? 2 : max_pages; }
    size_t max_pages() const noexcept { return max_pages_; }
    size_t eviction_count() const noexcept { return eviction_count_; }

    void set_subpixel_positioning(bool enabled) noexcept { subpixel_positioning_ = enabled; }
    bool subpixel_positioning() const noexcept { return subpixel_positioning_; }

    FontRasterizer& rasterizer() noexcept { return rasterizer_; }
    const FontRasterizer& rasterizer() const noexcept { return rasterizer_; }

    const CachedGlyph& get_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale,
                                 uint8_t subpixel_phase = 0);

    const CachedGlyph& get_shaped_glyph(const FontKey& font, uint32_t glyph_id, bool is_glyph_index,
                                        uint32_t fallback_codepoint, float dpi_scale,
                                        uint8_t subpixel_phase = 0);

    TextLayout layout_text(std::string_view utf8, const FontKey& font, float dpi_scale);
    TextLayout layout_text_wrapped(std::string_view utf8, const FontKey& font, float dpi_scale, float max_width);
    TextLayout layout_text_elided(std::string_view utf8, const FontKey& font, float dpi_scale,
                                  float max_width, std::string_view ellipsis = "...");
    Size measure_text(std::string_view utf8, const FontKey& font, float dpi_scale);

    void clear();

    TextureHandle atlas_texture(uint32_t page_index = 0) const {
        return page_index < pages_.size() ? pages_[page_index].tex : TextureHandle{};
    }
    size_t page_count() const { return pages_.size(); }
    size_t cached_glyph_count() const { return entries_.size(); }

private:
    struct AtlasPage {
        TextureHandle tex{};
        int cursor_x = 1;
        int cursor_y = 1;
        int shelf_h = 0;
        uint64_t last_used_frame = 0;
    };

    struct CacheKey {
        std::string family;
        int size_tenths = 0;
        int dpi_percent = 100;
        uint16_t weight = 400;
        bool italic = false;
        bool is_glyph_index = false;
        uint8_t subpixel_phase = 0;
        uint32_t glyph_or_cp = 0;

        bool operator==(const CacheKey& o) const {
            return glyph_or_cp == o.glyph_or_cp &&
                   size_tenths == o.size_tenths &&
                   dpi_percent == o.dpi_percent &&
                   weight == o.weight &&
                   italic == o.italic &&
                   is_glyph_index == o.is_glyph_index &&
                   subpixel_phase == o.subpixel_phase &&
                   family == o.family;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const noexcept;
    };

    struct LayoutCacheKey {
        std::string text;
        std::string family;
        std::string ellipsis;
        int size_tenths = 0;
        int dpi_percent = 100;
        int letter_spacing_hundredths = 0;
        int max_width_tenths = 0;
        uint16_t weight = 400;
        uint8_t flags = 0; // bit0=italic, bit1=tabular_nums, bit2=underline, bit3=strikethrough, bit4=subpx
        uint8_t mode = 0;  // 0=single, 1=wrapped, 2=elided

        bool operator==(const LayoutCacheKey& o) const {
            return mode == o.mode &&
                   flags == o.flags &&
                   weight == o.weight &&
                   size_tenths == o.size_tenths &&
                   dpi_percent == o.dpi_percent &&
                   letter_spacing_hundredths == o.letter_spacing_hundredths &&
                   max_width_tenths == o.max_width_tenths &&
                   text == o.text &&
                   family == o.family &&
                   ellipsis == o.ellipsis;
        }
    };

    struct LayoutCacheKeyHash {
        size_t operator()(const LayoutCacheKey& k) const noexcept;
    };

    struct LayoutCacheEntry {
        TextLayout layout;
        uint64_t last_used = 0;
    };

    LayoutCacheKey make_layout_key(std::string_view utf8, const FontKey& font, float dpi_scale,
                                   uint8_t mode, float max_width, std::string_view ellipsis) const;
    void touch_layout_pages(const TextLayout& layout) noexcept;
    void store_layout_cache(LayoutCacheKey key, const TextLayout& layout);

    uint32_t add_atlas_page(int min_dim = 0);
    bool evict_lru_page(int min_dim, uint32_t& out_page);
    bool alloc_in_page(AtlasPage& page, int w, int h, int& out_x, int& out_y);
    bool alloc_glyph_rect(int w, int h, uint32_t& out_page, int& out_x, int& out_y);

    FontRasterizer& rasterizer_;
    GpuContext& gpu_;
    int atlas_size_ = 1024;
    size_t max_pages_ = 8;
    uint64_t frame_tick_ = 1;
    uint64_t layout_tick_ = 0;
    size_t eviction_count_ = 0;
    size_t max_layout_entries_ = 512;
    bool subpixel_positioning_ = true;
    std::vector<AtlasPage> pages_;
    std::vector<uint8_t> upload_scratch_;
    std::unordered_map<CacheKey, CachedGlyph, CacheKeyHash> entries_;
    std::unordered_map<LayoutCacheKey, LayoutCacheEntry, LayoutCacheKeyHash> layout_cache_;
};

} // namespace prismaui
