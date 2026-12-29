#if defined(__APPLE__)

#include "coretext_rasterizer.h"

#include <CoreGraphics/CoreGraphics.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace prismaui {

CoreTextFontRasterizer::~CoreTextFontRasterizer() {
    for (auto& kv : font_cache_) {
        if (kv.second) CFRelease(kv.second);
    }
    font_cache_.clear();
    for (auto& kv : memory_descriptors_) {
        if (kv.second) CFRelease(kv.second);
    }
    memory_descriptors_.clear();
}

bool CoreTextFontRasterizer::register_font_bytes(const uint8_t* data, size_t size, std::string alias) {
    if (!data || size < 16) return false;
    CFDataRef cf_data = CFDataCreate(kCFAllocatorDefault, data, static_cast<CFIndex>(size));
    if (!cf_data) return false;
    CTFontDescriptorRef desc = CTFontManagerCreateFontDescriptorFromData(cf_data);
    CFRelease(cf_data);
    if (!desc) return false;

    if (!alias.empty()) {
        auto it = memory_descriptors_.find(alias);
        if (it != memory_descriptors_.end() && it->second) CFRelease(it->second);
        CFRetain(desc);
        memory_descriptors_[alias] = desc;
    }
    CFStringRef fam_name = static_cast<CFStringRef>(CTFontDescriptorCopyAttribute(desc, kCTFontFamilyNameAttribute));
    if (fam_name) {
        char buf[256]{};
        if (CFStringGetCString(fam_name, buf, sizeof(buf), kCFStringEncodingUTF8) && buf[0] != '\0') {
            std::string key_str(buf);
            auto it = memory_descriptors_.find(key_str);
            if (it != memory_descriptors_.end() && it->second) CFRelease(it->second);
            CFRetain(desc);
            memory_descriptors_[key_str] = desc;
        }
        CFRelease(fam_name);
    }
    CFRelease(desc);
    // Evict cached CTFontRefs so subsequent lookups pick up the newly registered in-memory font.
    for (auto& kv : font_cache_) {
        if (kv.second) CFRelease(kv.second);
    }
    font_cache_.clear();
    return true;
}

CTFontRef CoreTextFontRasterizer::get_or_create_font(const FontKey& font, float phys_px) {
    const uint16_t eff_weight = font.effective_weight();
    int size_key = static_cast<int>(std::lround(phys_px * 10.0f));
    std::string key = font.family + "|W" + std::to_string(eff_weight) +
                      (font.italic ? "|I|" : "|N|") + std::to_string(size_key);
    auto it = font_cache_.find(key);
    if (it != font_cache_.end()) return it->second;

    CTFontRef ct_font = nullptr;
    auto mit = memory_descriptors_.find(font.family);
    if (mit != memory_descriptors_.end() && mit->second) {
        ct_font = CTFontCreateWithFontDescriptor(mit->second, phys_px, nullptr);
    }

    CTFontSymbolicTraits traits = 0;
    if (eff_weight >= 600) traits |= kCTFontBoldTrait;
    if (font.italic) traits |= kCTFontItalicTrait;

    if (!ct_font) {
        const bool use_system_ui =
            font.family.empty() || font.family == "Segoe UI" || font.family == "Segoe UI Variable";
        CTFontRef base = nullptr;
        if (use_system_ui) {
            base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, phys_px, nullptr);
        } else {
            std::string fam = (font.family == "Consolas" || font.family == "Cascadia Mono") ? "Menlo" : font.family;
            CFStringRef cf_fam = CFStringCreateWithCString(kCFAllocatorDefault, fam.c_str(), kCFStringEncodingUTF8);
            if (cf_fam) {
                base = CTFontCreateWithName(cf_fam, phys_px, nullptr);
                CFRelease(cf_fam);
            }
        }
        if (base && traits != 0) {
            CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(base, phys_px, nullptr, traits, traits);
            if (styled) {
                CFRelease(base);
                ct_font = styled;
            } else {
                ct_font = base;
            }
        } else {
            ct_font = base;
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

RasterizedGlyph CoreTextFontRasterizer::rasterize_ct_glyph(CTFontRef active_font, CGGlyph glyph,
                                                           float scale, uint8_t subpixel_phase) {
    RasterizedGlyph out{};
    CGSize adv{};
    CTFontGetAdvancesForGlyphs(active_font, kCTFontOrientationHorizontal, &glyph, &adv, 1);
    out.metrics.advance_x = static_cast<float>(adv.width) / scale;

    const CGFloat phase_dx = static_cast<CGFloat>(subpixel_phase & 3u) * 0.25;
    CGRect bbox = CTFontGetBoundingRectsForGlyphs(active_font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);
    if (CGRectIsNull(bbox) || CGRectIsEmpty(bbox) ||
        !std::isfinite(bbox.origin.x) || !std::isfinite(bbox.origin.y) ||
        !std::isfinite(bbox.size.width) || !std::isfinite(bbox.size.height)) {
        return out;
    }
    int x0 = static_cast<int>(std::floor(bbox.origin.x + phase_dx)) - 1;
    int y0 = static_cast<int>(std::floor(bbox.origin.y)) - 1;
    int x1 = static_cast<int>(std::ceil(bbox.origin.x + phase_dx + bbox.size.width)) + 1;
    int y1 = static_cast<int>(std::ceil(bbox.origin.y + bbox.size.height)) + 1;
    int w = x1 - x0;
    int h = y1 - y0;

    if (w > 0 && h > 0 && w <= 512 && h <= 512 && bbox.size.width > 0.0 && bbox.size.height > 0.0) {
        out.metrics.width_px = w;
        out.metrics.height_px = h;
        out.metrics.bearing_x_px = static_cast<float>(x0);
        out.metrics.bearing_y_px = static_cast<float>(y1);

        const bool is_color_font = (CTFontGetSymbolicTraits(active_font) & kCTFontTraitColorGlyphs) != 0;
        if (is_color_font) {
            out.is_color = true;
            out.rgba8.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
            CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
            CGContextRef ctx = CGBitmapContextCreate(
                out.rgba8.data(), static_cast<size_t>(w), static_cast<size_t>(h),
                8, static_cast<size_t>(w) * 4u, cs,
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Big));
            CGColorSpaceRelease(cs);
            if (ctx) {
                CGContextSetAllowsAntialiasing(ctx, true);
                CGContextSetShouldAntialias(ctx, true);
                CGPoint pos = CGPointMake(-static_cast<CGFloat>(x0) + phase_dx, -static_cast<CGFloat>(y0));
                CTFontDrawGlyphs(active_font, &glyph, &pos, 1, ctx);
                CGContextRelease(ctx);
                // Unpremultiply RGBA8 to match GlyphCache's straight color-glyph contract.
                for (size_t i = 0; i < out.rgba8.size(); i += 4) {
                    const uint8_t a = out.rgba8[i + 3];
                    if (a > 0 && a < 255) {
                        out.rgba8[i + 0] = static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(out.rgba8[i + 0]) * 255u + a / 2u) / a));
                        out.rgba8[i + 1] = static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(out.rgba8[i + 1]) * 255u + a / 2u) / a));
                        out.rgba8[i + 2] = static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(out.rgba8[i + 2]) * 255u + a / 2u) / a));
                    }
                }
            }
            return out;
        }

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
            CGPoint pos = CGPointMake(-static_cast<CGFloat>(x0) + phase_dx, -static_cast<CGFloat>(y0));
            CTFontDrawGlyphs(active_font, &glyph, &pos, 1, ctx);
            CGContextRelease(ctx);
        }
    }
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

    out = rasterize_ct_glyph(active_font, glyphs[0], scale, 0);
    if (fallback_owned) CFRelease(fallback_owned);
    return out;
}

RasterizedGlyph CoreTextFontRasterizer::rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id,
                                                              float dpi_scale, uint8_t subpixel_phase,
                                                              uint32_t fallback_codepoint) {
    float scale = std::max(0.5f, dpi_scale);
    float phys_px = std::max(1.0f, font.size_px * scale);
    CTFontRef primary = get_or_create_font(font, phys_px);
    if (!primary) return {};
    if (glyph_id == 0 && fallback_codepoint != 0) {
        return rasterize_glyph(font, fallback_codepoint, dpi_scale);
    }
    return rasterize_ct_glyph(primary, static_cast<CGGlyph>(glyph_id), scale, subpixel_phase);
}

bool CoreTextFontRasterizer::shape_text_run(std::string_view utf8, const FontKey& font, float dpi_scale,
                                            std::vector<ShapedGlyph>& out_glyphs) {
    out_glyphs.clear();
    if (utf8.empty()) return true;

    const float scale = std::max(0.5f, dpi_scale);
    const float phys_px = std::max(1.0f, font.size_px * scale);
    CTFontRef ct_font = get_or_create_font(font, phys_px);
    if (!ct_font) return false;

    std::vector<UniChar> u16;
    std::vector<uint32_t> u16_to_byte;
    std::vector<uint32_t> u16_to_cp;
    size_t bi = 0;
    while (bi < utf8.size()) {
        uint32_t sb = static_cast<uint32_t>(bi);
        uint8_t c0 = static_cast<uint8_t>(utf8[bi++]);
        uint32_t cp = 0xFFFDu;
        if (c0 < 0x80u) {
            cp = c0;
        } else if ((c0 & 0xE0u) == 0xC0u && bi < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[bi]);
            if ((c1 & 0xC0u) == 0x80u) {
                uint32_t cand = ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
                if (cand >= 0x80u) { cp = cand; ++bi; }
            }
        } else if ((c0 & 0xF0u) == 0xE0u && bi + 1 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[bi]);
            uint8_t c2 = static_cast<uint8_t>(utf8[bi + 1]);
            if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u) {
                uint32_t cand = ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
                if (cand >= 0x800u && (cand < 0xD800u || cand > 0xDFFFu)) { cp = cand; bi += 2; }
            }
        } else if ((c0 & 0xF8u) == 0xF0u && bi + 2 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[bi]);
            uint8_t c2 = static_cast<uint8_t>(utf8[bi + 1]);
            uint8_t c3 = static_cast<uint8_t>(utf8[bi + 2]);
            if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u && (c3 & 0xC0u) == 0x80u) {
                uint32_t cand = ((c0 & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
                if (cand >= 0x10000u && cand <= 0x10FFFFu) { cp = cand; bi += 3; }
            }
        }
        if (cp <= 0xFFFFu) {
            u16.push_back(static_cast<UniChar>(cp));
            u16_to_byte.push_back(sb);
            u16_to_cp.push_back(cp);
        } else {
            uint32_t v = cp - 0x10000u;
            u16.push_back(static_cast<UniChar>(0xD800u | (v >> 10)));
            u16.push_back(static_cast<UniChar>(0xDC00u | (v & 0x3FFu)));
            u16_to_byte.push_back(sb);
            u16_to_byte.push_back(sb);
            u16_to_cp.push_back(cp);
            u16_to_cp.push_back(cp);
        }
    }
    if (u16.empty()) return true;

    CFStringRef cf_str = CFStringCreateWithCharacters(kCFAllocatorDefault, u16.data(), static_cast<CFIndex>(u16.size()));
    if (!cf_str) return false;
    const void* keys[] = {kCTFontAttributeName};
    const void* vals[] = {ct_font};
    CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 1,
                                               &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!attrs) {
        CFRelease(cf_str);
        return false;
    }
    CFAttributedStringRef attr_str = CFAttributedStringCreate(kCFAllocatorDefault, cf_str, attrs);
    CFRelease(attrs);
    CFRelease(cf_str);
    if (!attr_str) return false;

    CTLineRef line = CTLineCreateWithAttributedString(attr_str);
    CFRelease(attr_str);
    if (!line) return false;

    CFArrayRef runs = CTLineGetGlyphRuns(line);
    const CFIndex run_count = runs ? CFArrayGetCount(runs) : 0;
    for (CFIndex ri = 0; ri < run_count; ++ri) {
        CTRunRef run = static_cast<CTRunRef>(CFArrayGetValueAtIndex(runs, ri));
        const CFIndex gcount = CTRunGetGlyphCount(run);
        if (gcount <= 0) continue;
        CFDictionaryRef run_attrs = CTRunGetAttributes(run);
        CTFontRef run_font = run_attrs
            ? static_cast<CTFontRef>(CFDictionaryGetValue(run_attrs, kCTFontAttributeName))
            : nullptr;
        const bool matches_primary = (run_font != nullptr && CFEqual(run_font, ct_font));

        std::vector<CGGlyph> glyphs(static_cast<size_t>(gcount));
        std::vector<CFIndex> indices(static_cast<size_t>(gcount));
        std::vector<CGSize> advances(static_cast<size_t>(gcount));
        CTRunGetGlyphs(run, CFRangeMake(0, 0), glyphs.data());
        CTRunGetStringIndices(run, CFRangeMake(0, 0), indices.data());
        CTRunGetAdvances(run, CFRangeMake(0, 0), advances.data());
        for (CFIndex gi = 0; gi < gcount; ++gi) {
            size_t ui = static_cast<size_t>(std::clamp<CFIndex>(indices[static_cast<size_t>(gi)], 0,
                                                                static_cast<CFIndex>(u16_to_byte.size() - 1)));
            ShapedGlyph sg{};
            sg.codepoint = u16_to_cp[ui];
            sg.cluster_byte = u16_to_byte[ui];
            if (matches_primary) {
                sg.glyph_id = glyphs[static_cast<size_t>(gi)];
                sg.is_glyph_index = true;
            } else {
                // Fallback CTFont glyphs cannot be rasterized against `ct_font` by glyph ID;
                // route by codepoint so `rasterize_glyph()` resolves the cascaded font cleanly.
                sg.glyph_id = sg.codepoint;
                sg.is_glyph_index = false;
            }
            sg.x_advance = static_cast<float>(advances[static_cast<size_t>(gi)].width) / scale;
            out_glyphs.push_back(sg);
        }
    }
    CFRelease(line);
    return true;
}

} // namespace prismaui

#endif // __APPLE__
