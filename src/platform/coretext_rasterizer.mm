#if defined(__APPLE__)

#include "coretext_rasterizer.h"

#include <CoreGraphics/CoreGraphics.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pui {

CoreTextFontRasterizer::~CoreTextFontRasterizer() {
    for (auto& kv : font_cache_) {
        if (kv.second) CFRelease(kv.second);
    }
    font_cache_.clear();
}

CTFontRef CoreTextFontRasterizer::get_or_create_font(const FontKey& font, float phys_px) {
    int size_key = static_cast<int>(std::lround(phys_px * 10.0f));
    std::string key = font.family + (font.bold ? "|B|" : "|R|") + std::to_string(size_key);
    auto it = font_cache_.find(key);
    if (it != font_cache_.end()) return it->second;

    CTFontRef ct_font = nullptr;
    const bool use_system_ui =
        font.family.empty() || font.family == "Segoe UI" || font.family == "Segoe UI Variable";

    if (use_system_ui) {
        CTFontRef base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, phys_px, nullptr);
        if (font.bold && base) {
            CTFontRef bold_f = CTFontCreateCopyWithSymbolicTraits(
                base, phys_px, nullptr, kCTFontBoldTrait, kCTFontBoldTrait);
            if (bold_f) {
                CFRelease(base);
                ct_font = bold_f;
            } else {
                ct_font = base;
            }
        } else {
            ct_font = base;
        }
    } else {
        std::string fam = (font.family == "Consolas" || font.family == "Cascadia Mono")
                              ? "Menlo"
                              : font.family;
        CFStringRef cf_fam = CFStringCreateWithCString(kCFAllocatorDefault, fam.c_str(), kCFStringEncodingUTF8);
        if (cf_fam) {
            CTFontRef base = CTFontCreateWithName(cf_fam, phys_px, nullptr);
            CFRelease(cf_fam);
            if (font.bold && base) {
                CTFontRef bold_f = CTFontCreateCopyWithSymbolicTraits(
                    base, phys_px, nullptr, kCTFontBoldTrait, kCTFontBoldTrait);
                if (bold_f) {
                    CFRelease(base);
                    ct_font = bold_f;
                } else {
                    ct_font = base;
                }
            } else {
                ct_font = base;
            }
        }
    }

    if (!ct_font) {
        ct_font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, phys_px, nullptr);
    }
    if (ct_font) font_cache_[key] = ct_font;
    return ct_font;
}

FontMetrics CoreTextFontRasterizer::measure_font(const FontKey& font, float dpi_scale) {
    FontMetrics out{};
    float scale = std::max(0.5f, dpi_scale);
    float phys_px = std::max(1.0f, font.size_px * scale);
    CTFontRef f = get_or_create_font(font, phys_px);
    if (!f) {
        out.ascent = font.size_px * 0.8f;
        out.descent = font.size_px * 0.25f;
        out.line_height = std::ceil(font.size_px * 1.35f);
        return out;
    }

    float asc = static_cast<float>(CTFontGetAscent(f)) / scale;
    float desc = static_cast<float>(CTFontGetDescent(f)) / scale;
    float lead = static_cast<float>(CTFontGetLeading(f)) / scale;
    out.ascent = asc;
    out.descent = std::max(0.0f, desc);
    out.line_height = std::max(out.ascent + out.descent + std::max(0.0f, lead), font.size_px * 1.25f);
    return out;
}

RasterizedGlyph CoreTextFontRasterizer::rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    RasterizedGlyph out{};
    float scale = std::max(0.5f, dpi_scale);
    float phys_px = std::max(1.0f, font.size_px * scale);
    CTFontRef primary = get_or_create_font(font, phys_px);
    if (!primary) {
        out.metrics.advance_x = font.size_px * 0.5f;
        return out;
    }

    // Encode Unicode scalar into UTF-16 (1 or 2 code units)
    UniChar chars[2]{};
    CFIndex count = 1;
    if (codepoint <= 0xFFFFu) {
        chars[0] = static_cast<UniChar>(codepoint);
    } else {
        uint32_t v = codepoint - 0x10000u;
        chars[0] = static_cast<UniChar>(0xD800u | (v >> 10));
        chars[1] = static_cast<UniChar>(0xDC00u | (v & 0x3FFu));
        count = 2;
    }

    CTFontRef active_font = primary;
    CTFontRef fallback_owned = nullptr;
    CGGlyph glyphs[2]{};

    if (!CTFontGetGlyphsForCharacters(primary, chars, glyphs, count) || glyphs[0] == 0) {
        CFStringRef str = CFStringCreateWithCharacters(kCFAllocatorDefault, chars, count);
        if (str) {
            fallback_owned = CTFontCreateForString(primary, str, CFRangeMake(0, count));
            CFRelease(str);
            if (fallback_owned && CTFontGetGlyphsForCharacters(fallback_owned, chars, glyphs, count) && glyphs[0] != 0) {
                active_font = fallback_owned;
            }
        }
    }

    CGGlyph glyph = glyphs[0];
    CGSize adv{};
    CTFontGetAdvancesForGlyphs(active_font, kCTFontOrientationHorizontal, &glyph, &adv, 1);
    out.metrics.advance_x = static_cast<float>(adv.width) / scale;

    CGRect bbox = CTFontGetBoundingRectsForGlyphs(active_font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);
    int x0 = static_cast<int>(std::floor(bbox.origin.x)) - 1;
    int y0 = static_cast<int>(std::floor(bbox.origin.y)) - 1;
    int x1 = static_cast<int>(std::ceil(bbox.origin.x + bbox.size.width)) + 1;
    int y1 = static_cast<int>(std::ceil(bbox.origin.y + bbox.size.height)) + 1;
    int w = x1 - x0;
    int h = y1 - y0;

    if (w > 0 && h > 0 && w <= 512 && h <= 512 && bbox.size.width > 0.0 && bbox.size.height > 0.0) {
        out.metrics.width_px = w;
        out.metrics.height_px = h;
        out.metrics.bearing_x_px = static_cast<float>(x0);
        out.metrics.bearing_y_px = static_cast<float>(y1);
        out.alpha8.assign(static_cast<size_t>(w) * h, 0);

        CGContextRef ctx = CGBitmapContextCreate(
            out.alpha8.data(), static_cast<size_t>(w), static_cast<size_t>(h),
            8, static_cast<size_t>(w), nullptr, kCGImageAlphaOnly);
        if (ctx) {
            CGContextSetAllowsAntialiasing(ctx, true);
            CGContextSetShouldAntialias(ctx, true);
            CGContextSetAllowsFontSmoothing(ctx, true);
            CGContextSetShouldSmoothFonts(ctx, true);
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGPoint pos = CGPointMake(-static_cast<CGFloat>(x0), -static_cast<CGFloat>(y0));
            CTFontDrawGlyphs(active_font, &glyph, &pos, 1, ctx);
            CGContextRelease(ctx);
        }
    }

    if (fallback_owned) CFRelease(fallback_owned);
    return out;
}

} // namespace pui

#endif // __APPLE__
