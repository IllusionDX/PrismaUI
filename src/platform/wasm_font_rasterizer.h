#pragma once

#ifdef __EMSCRIPTEN__

#include "prismaui/text/font_rasterizer.h"

namespace prismaui {

/// WebAssembly `FontRasterizer` backed by an offscreen HTML5 2D Canvas.
/// Rasterizes Unicode glyphs at exact physical DPI size using the browser's native font stack
/// with zero bundled font/FreeType binary bloat in the `.wasm` payload.
class WasmFontRasterizer final : public FontRasterizer {
public:
    WasmFontRasterizer() = default;
    ~WasmFontRasterizer() override = default;

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;
};

} // namespace prismaui

#endif // __EMSCRIPTEN__
