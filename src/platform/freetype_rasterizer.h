#pragma once

#if defined(__linux__) && defined(PRISMAUI_HAS_FREETYPE)

#include <ft2build.h>
#include FT_FREETYPE_H

#ifdef PRISMAUI_HAS_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

#include <string>
#include <unordered_map>
#include "prismaui/text/font_rasterizer.h"

namespace pui {

/// Linux FreeType2 + Fontconfig implementation of `FontRasterizer`.
/// Zero singletons / zero global state: owns its `FT_Library` and `FcConfig` per instance.
/// Rasterizes glyphs at exact physical pixel size (`font.size_px * dpi_scale`) with automatic
/// Fontconfig fallback when a requested glyph is missing from the primary font face.
class FreeTypeFontRasterizer final : public FontRasterizer {
public:
    FreeTypeFontRasterizer();
    ~FreeTypeFontRasterizer() override;

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;

private:
    struct FaceSpec {
        std::string path;
        int index = 0;
    };

    FaceSpec resolve_face(const FontKey& font, uint32_t required_cp);
    FT_Face get_or_load_face(const FaceSpec& spec);

    FT_Library ft_lib_ = nullptr;
#ifdef PRISMAUI_HAS_FONTCONFIG
    FcConfig* fc_config_ = nullptr;
#endif
    std::unordered_map<std::string, FT_Face> face_cache_;
    std::unordered_map<std::string, FaceSpec> resolved_cache_;
};

} // namespace pui

#endif // __linux__ && PRISMAUI_HAS_FREETYPE
