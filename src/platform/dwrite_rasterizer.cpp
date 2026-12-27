#ifdef _WIN32

#include "dwrite_rasterizer.h"

#include <windows.h>
#include <algorithm>
#include <cmath>

namespace pui {

namespace {

std::wstring utf8_to_wide_dw(const std::string& s) {
    if (s.empty()) return L"Segoe UI";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

} // namespace

DWriteFontRasterizer::DWriteFontRasterizer() {
    // DWRITE_FACTORY_TYPE_ISOLATED avoids cross-instance shared cache coupling in VST3 hosts.
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(factory_.GetAddressOf())))) {
        return;
    }
    factory_->GetSystemFontCollection(&system_fonts_, FALSE);
}

IDWriteFontFace* DWriteFontRasterizer::resolve_face(const std::string& family, bool bold) {
    if (!system_fonts_) return nullptr;
    FaceKey key{family, bold};
    auto it = face_cache_.find(key);
    if (it != face_cache_.end()) return it->second.Get();

    UINT32 index = 0;
    BOOL exists = FALSE;
    std::wstring wfam = utf8_to_wide_dw(family);
    system_fonts_->FindFamilyName(wfam.c_str(), &index, &exists);
    if (!exists) {
        system_fonts_->FindFamilyName(L"Segoe UI", &index, &exists);
        if (!exists) index = 0;
    }

    Microsoft::WRL::ComPtr<IDWriteFontFamily> font_family;
    if (FAILED(system_fonts_->GetFontFamily(index, &font_family))) return nullptr;

    Microsoft::WRL::ComPtr<IDWriteFont> dw_font;
    DWRITE_FONT_WEIGHT weight = bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_REGULAR;
    if (FAILED(font_family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL,
                                                 DWRITE_FONT_STYLE_NORMAL, &dw_font))) {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    if (FAILED(dw_font->CreateFontFace(&face))) return nullptr;

    IDWriteFontFace* raw = face.Get();
    face_cache_.emplace(std::move(key), std::move(face));
    return raw;
}

FontMetrics DWriteFontRasterizer::measure_font(const FontKey& font, float /*dpi_scale*/) {
    FontMetrics out{};
    IDWriteFontFace* face = resolve_face(font.family, font.bold);
    if (!face) {
        out.ascent = font.size_px * 0.8f;
        out.descent = font.size_px * 0.2f;
        out.line_height = font.size_px * 1.25f;
        return out;
    }

    DWRITE_FONT_METRICS dm{};
    face->GetMetrics(&dm);
    const float scale = font.size_px / static_cast<float>(std::max<UINT16>(1, dm.designUnitsPerEm));
    out.ascent = static_cast<float>(dm.ascent) * scale;
    out.descent = static_cast<float>(dm.descent) * scale;
    out.line_height = std::ceil(out.ascent + out.descent + static_cast<float>(dm.lineGap) * scale);
    return out;
}

RasterizedGlyph DWriteFontRasterizer::rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    RasterizedGlyph out{};
    if (!factory_) return out;

    IDWriteFontFace* face = resolve_face(font.family, font.bold);
    if (!face) return out;

    UINT32 cp = codepoint;
    UINT16 glyph_index = 0;
    if (FAILED(face->GetGlyphIndices(&cp, 1, &glyph_index))) return out;

    // Real font fallback chain when the primary font lacks a glyph (symbols, emoji, CJK)
    if (glyph_index == 0 && codepoint > 0x20u) {
        static constexpr const char* kFallbacks[] = {
            "Segoe UI", "Segoe UI Symbol", "Segoe UI Emoji", "Yu Gothic UI", "Consolas"
        };
        for (const char* fb_name : kFallbacks) {
            if (font.family == fb_name) continue;
            if (IDWriteFontFace* fb = resolve_face(fb_name, font.bold)) {
                UINT16 fb_idx = 0;
                if (SUCCEEDED(fb->GetGlyphIndices(&cp, 1, &fb_idx)) && fb_idx != 0) {
                    face = fb;
                    glyph_index = fb_idx;
                    break;
                }
            }
        }
    }

    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const float em_px = font.size_px * clamped_dpi;

    DWRITE_FONT_METRICS dm{};
    face->GetMetrics(&dm);
    const float du_to_dip = font.size_px / static_cast<float>(std::max<UINT16>(1, dm.designUnitsPerEm));

    DWRITE_GLYPH_METRICS gm{};
    if (SUCCEEDED(face->GetDesignGlyphMetrics(&glyph_index, 1, &gm, FALSE))) {
        out.metrics.advance_x = static_cast<float>(gm.advanceWidth) * du_to_dip;
    } else {
        out.metrics.advance_x = font.size_px * 0.5f;
    }

    // Whitespace has advance but no bitmap
    if (codepoint <= 0x20u) return out;

    FLOAT advance_px = out.metrics.advance_x * clamped_dpi;
    DWRITE_GLYPH_OFFSET offset{0.0f, 0.0f};
    DWRITE_GLYPH_RUN run{};
    run.fontFace = face;
    run.fontEmSize = em_px;
    run.glyphCount = 1;
    run.glyphIndices = &glyph_index;
    run.glyphAdvances = &advance_px;
    run.glyphOffsets = &offset;
    run.isSideways = FALSE;
    run.bidiLevel = 0;

    Microsoft::WRL::ComPtr<IDWriteGlyphRunAnalysis> analysis;
    HRESULT hr = factory_->CreateGlyphRunAnalysis(
        &run,
        1.0f, // pixelsPerDip = 1.0 because fontEmSize is already in exact physical pixels!
        nullptr,
        DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
        DWRITE_MEASURING_MODE_NATURAL,
        0.0f, 0.0f,
        &analysis);
    if (FAILED(hr) || !analysis) return out;

    RECT bounds{};
    hr = analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds);
    if (FAILED(hr) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
        return out;
    }

    int w = static_cast<int>(bounds.right - bounds.left);
    int h = static_cast<int>(bounds.bottom - bounds.top);
    std::vector<uint8_t> rgb3(static_cast<size_t>(w) * h * 3, 0);
    hr = analysis->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds,
                                      rgb3.data(), static_cast<UINT32>(rgb3.size()));
    if (FAILED(hr)) return out;

    // Collapse ClearType 3x1 RGB subpixel coverage into crisp grayscale A8 with gentle stem contrast
    out.metrics.width_px = w;
    out.metrics.height_px = h;
    out.metrics.bearing_x_px = static_cast<float>(bounds.left);
    out.metrics.bearing_y_px = static_cast<float>(-bounds.top);
    out.alpha8.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.alpha8.size(); ++i) {
        uint32_t avg = (static_cast<uint32_t>(rgb3[i * 3 + 0]) +
                        static_cast<uint32_t>(rgb3[i * 3 + 1]) +
                        static_cast<uint32_t>(rgb3[i * 3 + 2]) + 1u) / 3u;
        out.alpha8[i] = static_cast<uint8_t>(avg);
    }
    return out;
}

} // namespace pui

#endif // _WIN32
