#pragma once

#include <functional>
#include <string_view>
#include <vector>
#include "prismaui/text/font_rasterizer.h"

namespace prismaui {

struct ShapedRun {
    FontMetrics metrics{};
    float width_dip = 0.0f;
    std::vector<ShapedGlyph> glyphs;
};

using CodepointAdvanceFn = std::function<float(uint32_t codepoint)>;

/// Cross-platform text shaping entry point.
ShapedRun shape_text(FontRasterizer& rasterizer, std::string_view utf8, const FontKey& font, float dpi_scale,
                     const CodepointAdvanceFn& cached_advance_fn = {});

} // namespace prismaui
