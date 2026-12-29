#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/input/text_input.h"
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
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    bool has_custom_color = false;
};

struct GlyphCluster {
    size_t byte_start = 0;
    size_t byte_end = 0;
    float x_start = 0.0f;
    float x_end = 0.0f;
    int line_index = 0;
};

struct TextLineMetrics {
    int line_index = 0;
    float top_y = 0.0f;
    float height = 16.0f;
    float ascent = 12.0f;
    float descent = 4.0f;
    float baseline_y = 12.0f;
    float width = 0.0f;
    size_t byte_start = 0;
    size_t byte_end = 0;
};

struct TextBackgroundQuad {
    Rect bounds{};
    Color color{};
    Corners corners{};
};

struct TextDecorationQuad {
    Rect bounds{};
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    bool has_custom_color = false;
};

// Inline style refinement applied to a UTF-8 byte interval inside `StyledText`.
// Unset (`std::nullopt`) fields inherit from the base `FontKey` and base text color.
struct TextSpanStyle {
    std::optional<std::string> family;
    std::optional<float> size_px;
    std::optional<uint16_t> weight;
    std::optional<bool> italic;
    std::optional<float> letter_spacing;
    std::optional<bool> tabular_nums;
    std::optional<Color> color;
    std::optional<Color> background;
    Corners background_corners{};
    std::optional<bool> underline;
    std::optional<Color> underline_color;
    std::optional<bool> strikethrough;
    std::optional<Color> strikethrough_color;

    TextSpanStyle& font_family(std::string f) { family = std::move(f); return *this; }
    TextSpanStyle& font_size(float px_val) { size_px = px_val; return *this; }
    TextSpanStyle& font_weight(uint16_t w) { weight = w; return *this; }
    TextSpanStyle& bold(bool b = true) { weight = static_cast<uint16_t>(b ? 700 : 400); return *this; }
    TextSpanStyle& font_italic(bool it = true) { italic = it; return *this; }
    TextSpanStyle& tracking(float dip) { letter_spacing = dip; return *this; }
    TextSpanStyle& tabular(bool en = true) { tabular_nums = en; return *this; }
    TextSpanStyle& fg(Color c) { color = c; return *this; }
    TextSpanStyle& bg(Color c, float radius = 2.0f) {
        background = c;
        background_corners = Corners::all(radius);
        return *this;
    }
    TextSpanStyle& with_underline(bool en = true, std::optional<Color> col = std::nullopt) {
        underline = en;
        if (col.has_value()) underline_color = col;
        return *this;
    }
    TextSpanStyle& with_strikethrough(bool en = true, std::optional<Color> col = std::nullopt) {
        strikethrough = en;
        if (col.has_value()) strikethrough_color = col;
        return *this;
    }

    FontKey resolve_font(const FontKey& base) const {
        FontKey out = base;
        if (family.has_value()) out.family = *family;
        if (size_px.has_value()) out.size_px = *size_px;
        if (weight.has_value()) {
            out.weight = *weight;
            out.bold = (*weight >= 600u);
        }
        if (italic.has_value()) out.italic = *italic;
        if (letter_spacing.has_value()) out.letter_spacing = *letter_spacing;
        if (tabular_nums.has_value()) out.tabular_nums = *tabular_nums;
        if (underline.has_value()) out.underline = *underline;
        if (strikethrough.has_value()) out.strikethrough = *strikethrough;
        return out;
    }

    void merge_from(const TextSpanStyle& over) {
        if (over.family.has_value()) family = over.family;
        if (over.size_px.has_value()) size_px = over.size_px;
        if (over.weight.has_value()) weight = over.weight;
        if (over.italic.has_value()) italic = over.italic;
        if (over.letter_spacing.has_value()) letter_spacing = over.letter_spacing;
        if (over.tabular_nums.has_value()) tabular_nums = over.tabular_nums;
        if (over.color.has_value()) color = over.color;
        if (over.background.has_value()) {
            background = over.background;
            background_corners = over.background_corners;
        }
        if (over.underline.has_value()) underline = over.underline;
        if (over.underline_color.has_value()) underline_color = over.underline_color;
        if (over.strikethrough.has_value()) strikethrough = over.strikethrough;
        if (over.strikethrough_color.has_value()) strikethrough_color = over.strikethrough_color;
    }
};

struct TextHighlight {
    TextRange range{};
    TextSpanStyle style{};
};

struct TextLayout {
    Size size{};
    int line_count = 1;
    float line_height = 16.0f;
    float ascent = 12.0f;
    float descent = 4.0f;
    std::string source_text;
    std::vector<TextLineMetrics> lines;
    std::vector<PositionedGlyph> glyphs;
    std::vector<GlyphCluster> clusters;
    std::vector<Rect> decoration_rects; // Underline / strikethrough quads in local DIPs
    std::vector<TextBackgroundQuad> background_quads;
    std::vector<TextDecorationQuad> styled_decorations;

    // Maps a horizontal offset on `line_index` to the nearest grapheme-aligned UTF-8 byte boundary.
    size_t hit_test_x(float x_dip, int line_index = 0) const;

    // Maps any 2D local DIP coordinate to the nearest grapheme-aligned UTF-8 byte boundary (caret placement).
    size_t character_index_for_point(Vec2 local_pt) const;
    size_t hit_test_point(Vec2 local_pt) const { return character_index_for_point(local_pt); }

    // Strict hit-test returning the UTF-8 byte index of the character cell directly under `local_pt`,
    // or `std::nullopt` if `local_pt` falls outside the shaped ink width of that line.
    std::optional<size_t> glyph_index_at_point(Vec2 local_pt) const;

    // Per-line tight selection highlight rectangles covering `[byte_start, byte_end)`.
    std::vector<Rect> rects_for_range(size_t byte_start, size_t byte_end) const;

    // Bounding rectangle in local DIPs for `[byte_start, byte_end)` (returns a zero-width caret rect
    // `{x, line_top, 0, line_height}` when `byte_start == byte_end`, and normalizes reversed endpoints).
    Rect bounds_for_range(size_t byte_start, size_t byte_end) const;
    Rect bounds_for_range(TextRange range) const { return bounds_for_range(range.start, range.end); }

    // Top-left caret coordinate `(x, line_top_y)` and full caret rectangle at `byte_offset`.
    Vec2 cursor_pos_for_byte(size_t byte_offset) const;
    Rect caret_rect_for_index(size_t byte_offset, float thickness_dip = 1.5f) const;
};

// Multi-page DPI-exact CPU->GPU glyph atlas cache with bounded LRU page eviction,
// 4-phase horizontal subpixel positioning, RGBA8 color glyph support, and multi-span styled layout.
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
    TextLayout layout_styled_text(std::string_view utf8, const FontKey& base_font, Color base_color,
                                  std::span<const TextHighlight> highlights, float dpi_scale,
                                  float max_width = 0.0f, bool elide = false,
                                  std::string_view ellipsis = "...");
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
        uint64_t style_digest = 0;
        int size_tenths = 0;
        int dpi_percent = 100;
        int letter_spacing_hundredths = 0;
        int max_width_tenths = 0;
        uint16_t weight = 400;
        uint8_t flags = 0; // bit0=italic, bit1=tabular_nums, bit2=underline, bit3=strikethrough, bit4=subpx
        uint8_t mode = 0;  // 0=single, 1=wrapped, 2=elided, 3..5=styled variants

        bool operator==(const LayoutCacheKey& o) const {
            return mode == o.mode &&
                   flags == o.flags &&
                   weight == o.weight &&
                   style_digest == o.style_digest &&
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
                                   uint8_t mode, float max_width, std::string_view ellipsis,
                                   uint64_t style_digest = 0) const;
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
