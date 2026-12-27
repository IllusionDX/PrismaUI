#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pui {

struct FontKey {
    std::string family = "Segoe UI";
    float size_px = 13.0f;
    bool bold = false;

    bool operator==(const FontKey& o) const {
        return bold == o.bold &&
               static_cast<int>(size_px * 10.0f + 0.5f) == static_cast<int>(o.size_px * 10.0f + 0.5f) &&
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
};

/// Platform-agnostic abstract font rasterizer interface.
/// Implementations (DirectWrite on Windows, CoreText on macOS, FreeType on Linux, or mock in tests)
/// live outside the core so PrismaUI never couples to OS font APIs.
/// Zero global state: safe to instantiate per-UiSurface / per-VST3 plugin instance.
class FontRasterizer {
public:
    virtual ~FontRasterizer() = default;

    /// Returns font metrics in logical DIPs for the requested font at the given DPI scale.
    virtual FontMetrics measure_font(const FontKey& font, float dpi_scale) = 0;

    /// Rasterizes a single Unicode codepoint at the exact physical pixel size (`font.size_px * dpi_scale`).
    virtual RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) = 0;
};

} // namespace pui
