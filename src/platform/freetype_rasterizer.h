#pragma once

#if defined(__linux__) && defined(PRISMAUI_HAS_FREETYPE)

#include <ft2build.h>
#include FT_FREETYPE_H

#ifdef PRISMAUI_HAS_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/text/font_rasterizer.h"

namespace prismaui {

/// Linux FreeType2 + Fontconfig (+ HarfBuzz when available) implementation of `FontRasterizer`.
/// Zero singletons / zero global state: owns its `FT_Library`, `FcConfig`, and in-memory font buffers per instance.
class FreeTypeFontRasterizer final : public FontRasterizer {
public:
    FreeTypeFontRasterizer();
    ~FreeTypeFontRasterizer() override;

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;
    bool supports_subpixel_positioning() const override { return true; }
    bool register_font_bytes(const uint8_t* data, size_t size, std::string alias = {}) override;
    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t subpixel_phase = 0, uint32_t fallback_codepoint = 0) override;
    bool shape_text_run(std::string_view utf8, const FontKey& font, float dpi_scale,
                        std::vector<ShapedGlyph>& out_glyphs) override;

private:
    struct FaceSpec {
        std::string path;
        int index = 0;
        FT_Face memory_face = nullptr;
    };

    struct MemoryFont {
        std::vector<uint8_t> bytes;
        FT_Face face = nullptr;
    };

    FaceSpec resolve_face(const FontKey& font, uint32_t required_cp);
    FT_Face get_or_load_face(const FaceSpec& spec);
    RasterizedGlyph rasterize_ft_glyph(FT_Face face, FT_UInt glyph_idx, float size_px, float scale,
                                       uint8_t subpixel_phase);

    FT_Library ft_lib_ = nullptr;
#ifdef PRISMAUI_HAS_FONTCONFIG
    FcConfig* fc_config_ = nullptr;
#endif
    std::vector<std::unique_ptr<MemoryFont>> memory_fonts_;
    std::unordered_map<std::string, FT_Face> memory_aliases_;
    std::unordered_map<std::string, FT_Face> face_cache_;
    std::unordered_map<std::string, FaceSpec> resolved_cache_;
};

} // namespace prismaui

#endif // __linux__ && PRISMAUI_HAS_FREETYPE
