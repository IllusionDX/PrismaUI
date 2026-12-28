#include "prismaui/text/text_shaper.h"

#include <algorithm>
#include <cmath>

namespace prismaui {

namespace {

uint32_t decode_utf8_shaper(std::string_view s, size_t& i) {
    uint8_t c0 = static_cast<uint8_t>(s[i++]);
    if (c0 < 0x80u) return c0;
    if ((c0 & 0xE0u) == 0xC0u && i < s.size()) {
        uint8_t c1 = static_cast<uint8_t>(s[i++]);
        if ((c1 & 0xC0u) == 0x80u) return ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
    }
    if ((c0 & 0xF0u) == 0xE0u && i + 1 < s.size()) {
        uint8_t c1 = static_cast<uint8_t>(s[i++]);
        uint8_t c2 = static_cast<uint8_t>(s[i++]);
        if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u) {
            return ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
        }
    }
    if ((c0 & 0xF8u) == 0xF0u && i + 2 < s.size()) {
        uint8_t c1 = static_cast<uint8_t>(s[i++]);
        uint8_t c2 = static_cast<uint8_t>(s[i++]);
        uint8_t c3 = static_cast<uint8_t>(s[i++]);
        if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u && (c3 & 0xC0u) == 0x80u) {
            return ((c0 & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
        }
    }
    return 0xFFFDu;
}

bool is_combining_mark(uint32_t cp) noexcept {
    return (cp >= 0x0300u && cp <= 0x036Fu) || // Combining Diacritical Marks
           (cp >= 0x1AB0u && cp <= 0x1AFFu) ||
           (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
           (cp >= 0x20D0u && cp <= 0x20FFu) ||
           (cp >= 0xFE00u && cp <= 0xFE0Fu) || // Variation Selectors
           (cp >= 0xFE20u && cp <= 0xFE2Fu) ||
           cp == 0x200Du;                      // ZWJ
}

} // namespace

ShapedRun shape_text(FontRasterizer& rasterizer, std::string_view utf8, const FontKey& font, float dpi_scale,
                     const CodepointAdvanceFn& cached_advance_fn) {
    auto query_advance = [&](uint32_t cp) -> float {
        if (cached_advance_fn) return cached_advance_fn(cp);
        return rasterizer.rasterize_glyph(font, cp, std::max(0.5f, dpi_scale)).metrics.advance_x;
    };
    ShapedRun out{};
    const float safe_dpi = std::max(0.5f, dpi_scale);
    out.metrics = rasterizer.measure_font(font, safe_dpi);
    if (utf8.empty()) return out;

    if (rasterizer.shape_text_run(utf8, font, safe_dpi, out.glyphs)) {
        if (std::abs(font.letter_spacing) > 1e-5f) {
            for (size_t i = 0; i < out.glyphs.size(); ++i) {
                const bool cluster_end =
                    (i + 1 == out.glyphs.size()) || (out.glyphs[i + 1].cluster_byte != out.glyphs[i].cluster_byte);
                if (cluster_end && out.glyphs[i].x_advance > 0.0f) {
                    out.glyphs[i].x_advance = std::max(0.0f, out.glyphs[i].x_advance + font.letter_spacing);
                }
            }
        }
        float total = 0.0f;
        for (const auto& g : out.glyphs) total += g.x_advance;
        out.width_dip = total;
        return out;
    }

    // Deterministic fallback shaper (UTF-8 + combining mark cluster grouping, tabular numerals, letter spacing)
    float tabular_digit_adv = 0.0f;
    if (font.tabular_nums) {
        for (uint32_t d = '0'; d <= '9'; ++d) {
            tabular_digit_adv = std::max(tabular_digit_adv, query_advance(d));
        }
    }

    size_t i = 0;
    uint32_t active_cluster_byte = 0;
    bool has_base = false;
    while (i < utf8.size()) {
        const size_t cp_start = i;
        const uint32_t cp = decode_utf8_shaper(utf8, i);
        if (cp == '\n' || cp == '\r') continue;

        const bool combining = has_base && is_combining_mark(cp);
        if (!combining) {
            active_cluster_byte = static_cast<uint32_t>(cp_start);
            has_base = true;
        }

        const float cp_adv = query_advance(cp);
        ShapedGlyph sg{};
        sg.glyph_id = cp;
        sg.codepoint = cp;
        sg.cluster_byte = active_cluster_byte;
        sg.is_glyph_index = false;
        if (combining) {
            sg.x_advance = 0.0f;
        } else if (font.tabular_nums && cp >= '0' && cp <= '9' && tabular_digit_adv > 0.0f) {
            sg.x_advance = tabular_digit_adv;
        } else {
            sg.x_advance = cp_adv;
        }
        out.glyphs.push_back(sg);
    }

    if (std::abs(font.letter_spacing) > 1e-5f) {
        for (size_t k = 0; k < out.glyphs.size(); ++k) {
            const bool cluster_end =
                (k + 1 == out.glyphs.size()) || (out.glyphs[k + 1].cluster_byte != out.glyphs[k].cluster_byte);
            if (cluster_end && out.glyphs[k].x_advance > 0.0f) {
                out.glyphs[k].x_advance = std::max(0.0f, out.glyphs[k].x_advance + font.letter_spacing);
            }
        }
    }

    float total = 0.0f;
    for (const auto& g : out.glyphs) total += g.x_advance;
    out.width_dip = total;
    return out;
}

} // namespace prismaui
