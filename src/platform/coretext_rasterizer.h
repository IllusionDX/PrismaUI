#pragma once

#if defined(__APPLE__)

#include <CoreText/CoreText.h>
#include <string>
#include <unordered_map>
#include "prismaui/text/font_rasterizer.h"

namespace pui {

/// Native macOS CoreText + CoreGraphics implementation of `FontRasterizer`.
/// Zero singletons / zero global state: owns its `CTFontRef` cache per instance.
/// Rasterizes glyphs at exact physical Retina pixel size (`font.size_px * dpi_scale`)
/// with automatic `CTFontCreateForString` fallback for missing Unicode codepoints.
class CoreTextFontRasterizer final : public FontRasterizer {
public:
    CoreTextFontRasterizer() = default;
    ~CoreTextFontRasterizer() override;

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;

private:
    CTFontRef get_or_create_font(const FontKey& font, float phys_px);

    std::unordered_map<std::string, CTFontRef> font_cache_;
};

} // namespace pui

#endif // __APPLE__
