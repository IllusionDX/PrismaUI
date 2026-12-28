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
    Rect uv_rect{};
    uint32_t page_index = 0;
    bool valid = false;
};

struct PositionedGlyph {
    Rect bounds{};
    Rect uv_rect{};
    uint32_t page_index = 0;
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
    std::vector<PositionedGlyph> glyphs;
    std::vector<GlyphCluster> clusters;

    size_t hit_test_x(float x_dip, int line_index = 0) const;
};

/// Multi-page DPI-exact CPU->GPU glyph atlas cache.
/// Never wipes active atlas pages mid-frame when a page fills up — allocates additional pages seamlessly.
class GlyphCache {
public:
    GlyphCache(FontRasterizer& rasterizer, GpuContext& gpu, int atlas_size = 1024);
    ~GlyphCache();

    GlyphCache(const GlyphCache&) = delete;
    GlyphCache& operator=(const GlyphCache&) = delete;

    const CachedGlyph& get_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale);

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
    };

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

    uint32_t add_atlas_page(int min_dim = 0);
    bool alloc_in_page(AtlasPage& page, int w, int h, int& out_x, int& out_y);
    bool alloc_glyph_rect(int w, int h, uint32_t& out_page, int& out_x, int& out_y);

    FontRasterizer& rasterizer_;
    GpuContext& gpu_;
    int atlas_size_ = 1024;
    std::vector<AtlasPage> pages_;
    std::vector<uint8_t> upload_scratch_;
    std::unordered_map<CacheKey, CachedGlyph, CacheKeyHash> entries_;
};

} // namespace pui
