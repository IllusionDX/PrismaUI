#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prismaui {

struct FontKey {
    std::string family = "Segoe UI";
    float size_px = 13.0f;
    bool bold = false;
    uint16_t weight = 0;         // 0 = infer from `bold` (700 if bold else 400); explicit 100..900 supported
    bool italic = false;
    float letter_spacing = 0.0f; // additional horizontal tracking in logical DIPs
    bool tabular_nums = false;   // OpenType `tnum` tabular figures
    bool underline = false;
    bool strikethrough = false;

    constexpr uint16_t effective_weight() const noexcept {
        return weight != 0 ? weight : (bold ? 700u : 400u);
    }

    bool operator==(const FontKey& o) const {
        return effective_weight() == o.effective_weight() &&
               italic == o.italic &&
               tabular_nums == o.tabular_nums &&
               underline == o.underline &&
               strikethrough == o.strikethrough &&
               static_cast<int>(std::lround(size_px * 10.0f)) == static_cast<int>(std::lround(o.size_px * 10.0f)) &&
               static_cast<int>(std::lround(letter_spacing * 100.0f)) == static_cast<int>(std::lround(o.letter_spacing * 100.0f)) &&
               family == o.family;
    }
};

struct FontMetrics {
    float ascent = 10.0f;      // logical DIPs above baseline
    float descent = 3.0f;      // logical DIPs below baseline (positive)
    float line_height = 16.0f; // logical DIPs
};

struct GlyphMetrics {
    int width_px = 0;          // physical pixel width of rasterized bitmap
    int height_px = 0;         // physical pixel height of rasterized bitmap
    float bearing_x_px = 0.0f; // physical pixels from pen origin to left edge
    float bearing_y_px = 0.0f; // physical pixels from baseline up to top edge
    float advance_x = 0.0f;    // logical DIPs horizontal advance
};

struct RasterizedGlyph {
    GlyphMetrics metrics{};
    std::vector<uint8_t> alpha8; // width_px * height_px grayscale coverage (0..255)
    std::vector<uint8_t> rgba8;  // width_px * height_px * 4 straight RGBA8 bitmap when `is_color == true`
    bool is_color = false;
};

struct ShapedGlyph {
    uint32_t glyph_id = 0;       // Font glyph index (or Unicode codepoint when `is_glyph_index == false`)
    uint32_t codepoint = 0;      // Representative Unicode scalar for fallback rasterizers
    uint32_t cluster_byte = 0;   // UTF-8 byte index in the shaped input run
    float x_advance = 0.0f;      // Logical DIPs horizontal advance
    float y_advance = 0.0f;      // Logical DIPs vertical advance
    float x_offset = 0.0f;       // Logical DIPs horizontal placement offset
    float y_offset = 0.0f;       // Logical DIPs vertical placement offset (positive = up)
    bool is_glyph_index = false; // True when `glyph_id` is a native font glyph index
};

/// Platform-agnostic abstract font rasterizer & native text shaping interface.
/// Implementations (DirectWrite on Windows, CoreText on macOS, FreeType+HarfBuzz on Linux, or mock in tests)
/// live outside the core so PrismaUI never couples to OS font APIs.
/// Zero global state: safe to instantiate per-UiSurface / per-VST3 plugin instance.
class FontRasterizer {
public:
    virtual ~FontRasterizer() = default;

    /// Returns font metrics in logical DIPs for the requested font at the given DPI scale.
    virtual FontMetrics measure_font(const FontKey& font, float dpi_scale) = 0;

    /// Rasterizes a single Unicode codepoint at the exact physical pixel size (`font.size_px * dpi_scale`).
    virtual RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) = 0;

    /// Registers an in-memory `.ttf` / `.otf` font buffer scoped strictly to this instance (zero global state).
    /// If `alias` is non-empty, `FontKey::family = alias` resolves directly to this registered font.
    /// True when `rasterize_glyph_by_id` produces distinct 4-phase horizontal subpixel bitmaps.
    virtual bool supports_subpixel_positioning() const { return false; }

    virtual bool register_font_bytes(const uint8_t* /*data*/, size_t /*size*/, std::string /*alias*/ = {}) {
        return false;
    }

    /// Rasterizes a shaped glyph index (or codepoint fallback) with 4-phase horizontal subpixel offset (`0..3` -> `0.00..0.75` px).
    virtual RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                                  uint8_t /*subpixel_phase*/ = 0,
                                                  uint32_t fallback_codepoint = 0) {
        return rasterize_glyph(font, fallback_codepoint != 0 ? fallback_codepoint : glyph_id, dpi_scale);
    }

    /// Optional native text shaper (HarfBuzz+FreeType, DirectWrite IDWriteTextAnalyzer, CoreText CTLine).
    /// Returns false when unavailable so `TextShaper` uses the deterministic UTF-8 cluster fallback.
    virtual bool shape_text_run(std::string_view /*utf8*/, const FontKey& /*font*/, float /*dpi_scale*/,
                                std::vector<ShapedGlyph>& /*out_glyphs*/) {
        return false;
    }
};

} // namespace prismaui
