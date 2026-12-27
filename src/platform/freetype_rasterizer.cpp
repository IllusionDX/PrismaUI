#if defined(__linux__) && defined(PRISMAUI_HAS_FREETYPE)

#include "freetype_rasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unistd.h>

namespace pui {

namespace {

std::string normalize_linux_family(const std::string& family) {
    // Map Windows default UI family cleanly to Linux sans-serif so cross-platform apps look native
    if (family.empty() || family == "Segoe UI" || family == "Segoe UI Variable") {
        return "sans-serif";
    }
    if (family == "Consolas" || family == "Cascadia Mono") {
        return "monospace";
    }
    return family;
}

const char* find_fallback_ttf(bool bold) {
    static const char* kRegularCandidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf"
    };
    static const char* kBoldCandidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
    };
    if (bold) {
        for (const char* p : kBoldCandidates) {
            if (access(p, R_OK) == 0) return p;
        }
    }
    for (const char* p : kRegularCandidates) {
        if (access(p, R_OK) == 0) return p;
    }
    return nullptr;
}

} // namespace

FreeTypeFontRasterizer::FreeTypeFontRasterizer() {
    FT_Init_FreeType(&ft_lib_);
#ifdef PRISMAUI_HAS_FONTCONFIG
    fc_config_ = FcInitLoadConfigAndFonts();
#endif
}

FreeTypeFontRasterizer::~FreeTypeFontRasterizer() {
    for (auto& kv : face_cache_) {
        if (kv.second) FT_Done_Face(kv.second);
    }
    face_cache_.clear();
    if (ft_lib_) {
        FT_Done_FreeType(ft_lib_);
        ft_lib_ = nullptr;
    }
#ifdef PRISMAUI_HAS_FONTCONFIG
    if (fc_config_) {
        FcConfigDestroy(fc_config_);
        fc_config_ = nullptr;
    }
#endif
}

FreeTypeFontRasterizer::FaceSpec FreeTypeFontRasterizer::resolve_face(const FontKey& font, uint32_t required_cp) {
    std::string family = normalize_linux_family(font.family);
    std::string cache_key = family + (font.bold ? "|B|" : "|R|") + (required_cp ? std::to_string(required_cp) : "0");
    auto it = resolved_cache_.find(cache_key);
    if (it != resolved_cache_.end()) return it->second;

    FaceSpec spec{};
#ifdef PRISMAUI_HAS_FONTCONFIG
    if (fc_config_) {
        FcPattern* pat = FcPatternCreate();
        FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
        FcPatternAddInteger(pat, FC_WEIGHT, font.bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
        FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ROMAN);
        if (required_cp != 0) {
            FcCharSet* cs = FcCharSetCreate();
            FcCharSetAddChar(cs, static_cast<FcChar32>(required_cp));
            FcPatternAddCharSet(pat, FC_CHARSET, cs);
            FcCharSetDestroy(cs);
        }
        FcConfigSubstitute(fc_config_, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);

        FcResult res = FcResultNoMatch;
        FcPattern* match = FcFontMatch(fc_config_, pat, &res);
        if (match) {
            FcChar8* file = nullptr;
            int idx = 0;
            if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch && file) {
                spec.path = reinterpret_cast<const char*>(file);
                FcPatternGetInteger(match, FC_INDEX, 0, &idx);
                spec.index = idx;
            }
            FcPatternDestroy(match);
        }
        FcPatternDestroy(pat);
    }
#endif

    if (spec.path.empty()) {
        if (const char* fb = find_fallback_ttf(font.bold)) {
            spec.path = fb;
            spec.index = 0;
        }
    }

    if (required_cp == 0 || resolved_cache_.size() < 256) {
        resolved_cache_[cache_key] = spec;
    }
    return spec;
}

FT_Face FreeTypeFontRasterizer::get_or_load_face(const FaceSpec& spec) {
    if (!ft_lib_ || spec.path.empty()) return nullptr;
    std::string key = spec.path + "#" + std::to_string(spec.index);
    auto it = face_cache_.find(key);
    if (it != face_cache_.end()) return it->second;

    FT_Face face = nullptr;
    if (FT_New_Face(ft_lib_, spec.path.c_str(), spec.index, &face) != 0) {
        return nullptr;
    }
    face_cache_[key] = face;
    return face;
}

FontMetrics FreeTypeFontRasterizer::measure_font(const FontKey& font, float dpi_scale) {
    FontMetrics out{};
    float scale = std::max(0.5f, dpi_scale);
    unsigned int px_size = static_cast<unsigned int>(std::max(1.0f, std::round(font.size_px * scale)));

    FT_Face face = get_or_load_face(resolve_face(font, 0));
    if (!face) {
        out.ascent = font.size_px * 0.8f;
        out.descent = font.size_px * 0.25f;
        out.line_height = std::ceil(font.size_px * 1.35f);
        return out;
    }

    FT_Set_Pixel_Sizes(face, 0, px_size);
    float asc_px = static_cast<float>(face->size->metrics.ascender) / 64.0f;
    float desc_px = static_cast<float>(-face->size->metrics.descender) / 64.0f;
    float height_px = static_cast<float>(face->size->metrics.height) / 64.0f;

    out.ascent = asc_px / scale;
    out.descent = std::max(0.0f, desc_px / scale);
    out.line_height = std::max(out.ascent + out.descent, height_px / scale);
    return out;
}

RasterizedGlyph FreeTypeFontRasterizer::rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    RasterizedGlyph out{};
    float scale = std::max(0.5f, dpi_scale);
    unsigned int px_size = static_cast<unsigned int>(std::max(1.0f, std::round(font.size_px * scale)));

    FT_Face face = get_or_load_face(resolve_face(font, 0));
    if (!face) {
        out.metrics.advance_x = font.size_px * 0.5f;
        return out;
    }

    FT_UInt glyph_idx = FT_Get_Char_Index(face, static_cast<FT_ULong>(codepoint));
    if (glyph_idx == 0 && codepoint > 0x20) {
        // Fallback chain via Fontconfig for missing glyph (CJK, symbols, emoji, etc.)
        FT_Face fallback = get_or_load_face(resolve_face(font, codepoint));
        if (fallback) {
            FT_UInt fb_idx = FT_Get_Char_Index(fallback, static_cast<FT_ULong>(codepoint));
            if (fb_idx != 0) {
                face = fallback;
                glyph_idx = fb_idx;
            }
        }
    }

    FT_Set_Pixel_Sizes(face, 0, px_size);
    if (FT_Load_Glyph(face, glyph_idx, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT) != 0) {
        out.metrics.advance_x = font.size_px * 0.5f;
        return out;
    }

    FT_GlyphSlot slot = face->glyph;
    out.metrics.width_px = static_cast<int>(slot->bitmap.width);
    out.metrics.height_px = static_cast<int>(slot->bitmap.rows);
    out.metrics.bearing_x_px = static_cast<float>(slot->bitmap_left);
    out.metrics.bearing_y_px = static_cast<float>(slot->bitmap_top);
    out.metrics.advance_x = (static_cast<float>(slot->advance.x) / 64.0f) / scale;

    int w = out.metrics.width_px;
    int h = out.metrics.height_px;
    if (w > 0 && h > 0 && slot->bitmap.buffer) {
        out.alpha8.resize(static_cast<size_t>(w) * h, 0);
        int pitch = std::abs(slot->bitmap.pitch);
        for (int y = 0; y < h; ++y) {
            const uint8_t* src = slot->bitmap.buffer + static_cast<size_t>(y) * pitch;
            uint8_t* dst = out.alpha8.data() + static_cast<size_t>(y) * w;
            std::memcpy(dst, src, static_cast<size_t>(w));
        }
    }
    return out;
}

} // namespace pui

#endif // __linux__ && PRISMAUI_HAS_FREETYPE
