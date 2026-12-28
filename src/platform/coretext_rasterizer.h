#pragma once

#if defined(__APPLE__)

#include <CoreText/CoreText.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/text/font_rasterizer.h"

namespace prismaui {

/// Native macOS CoreText + CoreGraphics implementation of `FontRasterizer`.
/// Zero singletons / zero global state: owns its `CTFontRef` and `CTFontDescriptorRef` caches per instance.
class CoreTextFontRasterizer final : public FontRasterizer {
public:
    CoreTextFontRasterizer() = default;
    ~CoreTextFontRasterizer() override;

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;
    bool supports_subpixel_positioning() const override { return true; }
    bool register_font_bytes(const uint8_t* data, size_t size, std::string alias = {}) override;
    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t subpixel_phase = 0, uint32_t fallback_codepoint = 0) override;
    bool shape_text_run(std::string_view utf8, const FontKey& font, float dpi_scale,
                        std::vector<ShapedGlyph>& out_glyphs) override;

private:
    CTFontRef get_or_create_font(const FontKey& font, float phys_px);
    RasterizedGlyph rasterize_ct_glyph(CTFontRef active_font, CGGlyph glyph, float scale, uint8_t subpixel_phase);

    std::unordered_map<std::string, CTFontDescriptorRef> memory_descriptors_;
    std::unordered_map<std::string, CTFontRef> font_cache_;
};

} // namespace prismaui

#endif // __APPLE__
