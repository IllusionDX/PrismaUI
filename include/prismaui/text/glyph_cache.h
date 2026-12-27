#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/text/font_rasterizer.h"

namespace pui {

struct CachedGlyph {
    GlyphMetrics metrics{};
    Rect uv_rect{}; // normalized [0..1] inside the glyph atlas texture
    bool valid = false;
};

struct PositionedGlyph {
    Rect bounds{};  // logical DIPs (snapped to physical pixel grid)
    Rect uv_rect{}; // normalized [0..1]
};

struct GlyphCluster {
    size_t byte_start = 0;
    size_t byte_end = 0;
    float x_start = 0.0f;
    float x_end = 0.0f;
    int line_index = 0;
};

struct TextLayout {
    Size size{}; // total logical DIPs bounding box
    int line_count = 1;
    std::vector<PositionedGlyph> glyphs;
    std::vector<GlyphCluster> clusters;

    /// Maps a horizontal coordinate in logical DIPs (relative to text origin) to the nearest
    /// valid UTF-8 byte boundary in O(N) without re-measuring prefix widths.
    size_t hit_test_x(float x_dip, int line_index = 0) const;
};

/// DPI-exact CPU->GPU glyph atlas cache.
/// Rasterizes glyphs at exact physical pixel size (`size_px * dpi_scale`) via any `FontRasterizer`
/// and shelf-packs them into a single RGBA8 atlas texture (RGB=255, A=coverage) for crisp, tintable UI text.
/// Zero global state: owned per-UiSurface.
class GlyphCache {
public:
    GlyphCache(FontRasterizer& rasterizer, GpuContext& gpu, int atlas_size = 1024);
    ~GlyphCache();

    GlyphCache(const GlyphCache&) = delete;
    GlyphCache& operator=(const GlyphCache&) = delete;

    /// Fetches (or rasterizes and caches) a glyph at the exact physical DPI scale.
    const CachedGlyph& get_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale);

    /// Measures and lays out single-line UTF-8 text in logical DIPs at exact physical DPI snapping.
    TextLayout layout_text(std::string_view utf8, const FontKey& font, float dpi_scale);

    /// Lays out multi-line UTF-8 text wrapped to `max_width` logical DIPs (word-wrapping on spaces/newlines).
    TextLayout layout_text_wrapped(std::string_view utf8, const FontKey& font, float dpi_scale, float max_width);

    /// Lays out single-line UTF-8 text truncated with `ellipsis` (default "...") if it exceeds `max_width`.
    TextLayout layout_text_elided(std::string_view utf8, const FontKey& font, float dpi_scale,
                                  float max_width, std::string_view ellipsis = "...");

    /// Measures logical DIPs size without building positioned glyph quads.
    Size measure_text(std::string_view utf8, const FontKey& font, float dpi_scale);

    /// Clears all cached glyphs and resets shelf packing (e.g. when atlas fills up).
    void clear();

    TextureHandle atlas_texture() const { return atlas_tex_; }
    size_t cached_glyph_count() const { return entries_.size(); }

private:
    struct CacheKey {
        std::string family;
        int size_tenths = 0;
        int dpi_percent = 100;
        bool bold = false;
        uint32_t codepoint = 0;

        bool operator==(const CacheKey& o) const {
            return codepoint == o.codepoint && size_tenths == o.size_tenths &&
                   dpi_percent == o.dpi_percent && bold == o.bold && family == o.family;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const noexcept;
    };

    void ensure_atlas_texture();
    bool alloc_shelf(int w, int h, int& out_x, int& out_y);

    FontRasterizer& rasterizer_;
    GpuContext& gpu_;
    int atlas_size_ = 1024;
    TextureHandle atlas_tex_{};
    std::vector<uint8_t> upload_scratch_;

    int cursor_x_ = 1;
    int cursor_y_ = 1;
    int shelf_h_ = 0;

    std::unordered_map<CacheKey, CachedGlyph, CacheKeyHash> entries_;
};

} // namespace pui
