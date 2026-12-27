#ifdef __EMSCRIPTEN__

#include "wasm_font_rasterizer.h"

#include <emscripten.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace pui {

namespace {

std::string build_css_font(const FontKey& font, float dpi_scale) {
    float px = std::max(1.0f, std::round(font.size_px * std::max(0.5f, dpi_scale)));
    std::string fam = font.family.empty()
                          ? "system-ui, -apple-system, 'Segoe UI', sans-serif"
                          : ("'" + font.family + "', system-ui, sans-serif");
    return std::string(font.bold ? "700 " : "400 ") +
           std::to_string(static_cast<int>(px)) + "px " + fam;
}

std::string encode_utf8(uint32_t cp) {
    std::string s;
    if (cp < 0x80u) {
        s.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        s.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        s.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        s.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        s.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        s.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        s.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        s.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        s.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        s.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    return s;
}

} // namespace

FontMetrics WasmFontRasterizer::measure_font(const FontKey& font, float dpi_scale) {
    float scale = std::max(0.5f, dpi_scale);
    std::string css_font = build_css_font(font, scale);
    float out_metrics[3] = {font.size_px * 0.8f * scale, font.size_px * 0.25f * scale, font.size_px * 1.35f * scale};

    EM_ASM({
        var c = document.createElement('canvas');
        var ctx = c.getContext('2d');
        if (!ctx) return;
        ctx.font = UTF8ToString($0);
        var m = ctx.measureText('Mg');
        var asc = m.fontBoundingBoxAscent || m.actualBoundingBoxAscent || ($2 * 0.8);
        var desc = m.fontBoundingBoxDescent || m.actualBoundingBoxDescent || ($2 * 0.25);
        HEAPF32[$1 >> 2] = asc;
        HEAPF32[($1 + 4) >> 2] = desc;
        HEAPF32[($1 + 8) >> 2] = Math.max(asc + desc, $2 * 1.25);
    }, css_font.c_str(), out_metrics, font.size_px * scale);

    FontMetrics fm{};
    fm.ascent = out_metrics[0] / scale;
    fm.descent = out_metrics[1] / scale;
    fm.line_height = out_metrics[2] / scale;
    return fm;
}

RasterizedGlyph WasmFontRasterizer::rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    RasterizedGlyph out{};
    float scale = std::max(0.5f, dpi_scale);
    std::string css_font = build_css_font(font, scale);
    std::string ch = encode_utf8(codepoint);

    int box_dim = std::clamp(static_cast<int>(std::ceil(font.size_px * scale * 2.0f)) + 8, 16, 256);
    std::vector<uint8_t> tmp(static_cast<size_t>(box_dim) * box_dim, 0);
    float meta[5] = {}; // w, h, bx, by, adv_px

    EM_ASM({
        var c = document.createElement('canvas');
        var dim = $2;
        c.width = dim;
        c.height = dim;
        var ctx = c.getContext('2d', { willReadFrequently: true });
        if (!ctx) return;
        ctx.clearRect(0, 0, dim, dim);
        ctx.font = UTF8ToString($0);
        ctx.fillStyle = '#ffffff';
        ctx.textBaseline = 'alphabetic';
        var str = UTF8ToString($1);
        var m = ctx.measureText(str);
        var adv = m.width;
        var ox = Math.floor(dim * 0.25);
        var oy = Math.floor(dim * 0.72);
        ctx.fillText(str, ox, oy);

        var data = ctx.getImageData(0, 0, dim, dim).data;
        var minX = dim, minY = dim, maxX = -1, maxY = -1;
        for (var y = 0; y < dim; ++y) {
            for (var x = 0; x < dim; ++x) {
                if (data[(y * dim + x) * 4 + 3] > 0) {
                    if (x < minX) minX = x;
                    if (y < minY) minY = y;
                    if (x > maxX) maxX = x;
                    if (y > maxY) maxY = y;
                }
            }
        }
        HEAPF32[($4 + 16) >> 2] = adv;
        if (maxX >= minX && maxY >= minY) {
            var gw = maxX - minX + 1;
            var gh = maxY - minY + 1;
            HEAPF32[$4 >> 2] = gw;
            HEAPF32[($4 + 4) >> 2] = gh;
            HEAPF32[($4 + 8) >> 2] = minX - ox;
            HEAPF32[($4 + 12) >> 2] = oy - minY;
            for (var yy = 0; yy < gh; ++yy) {
                for (var xx = 0; xx < gw; ++xx) {
                    HEAPU8[$3 + yy * gw + xx] = data[((minY + yy) * dim + (minX + xx)) * 4 + 3];
                }
            }
        }
    }, css_font.c_str(), ch.c_str(), box_dim, tmp.data(), meta);

    int gw = static_cast<int>(meta[0]);
    int gh = static_cast<int>(meta[1]);
    out.metrics.width_px = gw;
    out.metrics.height_px = gh;
    out.metrics.bearing_x_px = meta[2];
    out.metrics.bearing_y_px = meta[3];
    out.metrics.advance_x = meta[4] / scale;
    if (gw > 0 && gh > 0) {
        out.alpha8.assign(tmp.begin(), tmp.begin() + static_cast<size_t>(gw) * gh);
    }
    return out;
}

} // namespace pui

#endif // __EMSCRIPTEN__
