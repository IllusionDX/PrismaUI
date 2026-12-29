#if defined(__linux__) && defined(PRISMAUI_HAS_FREETYPE)

#include "freetype_rasterizer.h"

#ifdef PRISMAUI_HAS_HARFBUZZ
#include <hb.h>
#include <hb-ft.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace prismaui {

namespace {

std::string normalize_linux_family(const std::string& family) {
    if (family.empty() || family == "Segoe UI" || family == "Segoe UI Variable") {
        return "sans-serif";
    }
    if (family == "Consolas" || family == "Cascadia Mono") {
        return "monospace";
    }
    return family;
}

#ifdef PRISMAUI_HAS_FONTCONFIG
int map_fc_weight(uint16_t weight) {
    if (weight <= 150) return FC_WEIGHT_THIN;
    if (weight <= 250) return FC_WEIGHT_EXTRALIGHT;
    if (weight <= 350) return FC_WEIGHT_LIGHT;
    if (weight <= 450) return FC_WEIGHT_REGULAR;
    if (weight <= 550) return FC_WEIGHT_MEDIUM;
    if (weight <= 650) return FC_WEIGHT_SEMIBOLD;
    if (weight <= 750) return FC_WEIGHT_BOLD;
    if (weight <= 850) return FC_WEIGHT_EXTRABOLD;
    return FC_WEIGHT_BLACK;
}
#endif

const char* find_fallback_ttf(bool bold) {
    static const char* kRegularCandidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf"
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
    memory_aliases_.clear();
    for (auto& mf : memory_fonts_) {
        if (mf && mf->face) {
            FT_Done_Face(mf->face);
            mf->face = nullptr;
        }
    }
    memory_fonts_.clear();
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

bool FreeTypeFontRasterizer::register_font_bytes(const uint8_t* data, size_t size, std::string alias) {
    if (!ft_lib_ || !data || size < 16) return false;
    auto entry = std::make_unique<MemoryFont>();
    entry->bytes.assign(data, data + size);

    FT_Face face = nullptr;
    if (FT_New_Memory_Face(ft_lib_, entry->bytes.data(), static_cast<FT_Long>(entry->bytes.size()), 0, &face) != 0 ||
        !face) {
        return false;
    }
    entry->face = face;
    if (!alias.empty()) {
        memory_aliases_[alias] = face;
    }
    if (face->family_name && face->family_name[0] != '\0') {
        memory_aliases_[std::string(face->family_name)] = face;
    }
    resolved_cache_.clear();
    memory_fonts_.push_back(std::move(entry));
    return true;
}

FreeTypeFontRasterizer::FaceSpec FreeTypeFontRasterizer::resolve_face(const FontKey& font, uint32_t required_cp) {
    if (required_cp == 0 && !font.family.empty()) {
        auto mit = memory_aliases_.find(font.family);
        if (mit != memory_aliases_.end()) {
            FaceSpec ms{};
            ms.memory_face = mit->second;
            return ms;
        }
    }

    const uint16_t eff_weight = font.effective_weight();
    std::string family = normalize_linux_family(font.family);
    std::string cache_key = family + "|W" + std::to_string(eff_weight) +
                            (font.italic ? "|I|" : "|N|") +
                            (required_cp ? std::to_string(required_cp) : "0");
    auto it = resolved_cache_.find(cache_key);
    if (it != resolved_cache_.end()) return it->second;

    FaceSpec spec{};
#ifdef PRISMAUI_HAS_FONTCONFIG
    if (fc_config_) {
        FcPattern* pat = FcPatternCreate();
        FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
        FcPatternAddInteger(pat, FC_WEIGHT, map_fc_weight(eff_weight));
        FcPatternAddInteger(pat, FC_SLANT, font.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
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
        if (const char* fb = find_fallback_ttf(eff_weight >= 600)) {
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
    if (spec.memory_face) return spec.memory_face;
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

namespace {

bool select_ft_pixel_size(FT_Face face, unsigned int px_size) {
    if (!face) return false;
    if (FT_IS_SCALABLE(face)) {
        return FT_Set_Pixel_Sizes(face, 0, px_size) == 0;
    }
    if (face->num_fixed_sizes > 0 && face->available_sizes) {
        int best_idx = 0;
        int best_diff = std::abs(static_cast<int>(face->available_sizes[0].height) - static_cast<int>(px_size));
        for (int i = 1; i < face->num_fixed_sizes; ++i) {
            int diff = std::abs(static_cast<int>(face->available_sizes[i].height) - static_cast<int>(px_size));
            if (diff < best_diff) {
                best_diff = diff;
                best_idx = i;
            }
        }
        return FT_Select_Size(face, best_idx) == 0;
    }
    return FT_Set_Pixel_Sizes(face, 0, px_size) == 0;
}

} // namespace

FontMetrics FreeTypeFontRasterizer::measure_font(const FontKey& font, float dpi_scale) {
    FontMetrics out{};
    float scale = std::max(0.5f, dpi_scale);
    unsigned int px_size = static_cast<unsigned int>(std::max(1.0f, std::round(font.size_px * scale)));

    FT_Face face = get_or_load_face(resolve_face(font, 0));
    if (!face || !select_ft_pixel_size(face, px_size)) {
        out.ascent = font.size_px * 0.8f;
        out.descent = font.size_px * 0.25f;
        out.line_height = std::ceil(font.size_px * 1.35f);
        return out;
    }

    float asc_px = static_cast<float>(face->size->metrics.ascender) / 64.0f;
    float desc_px = static_cast<float>(-face->size->metrics.descender) / 64.0f;
    float height_px = static_cast<float>(face->size->metrics.height) / 64.0f;

    out.ascent = asc_px / scale;
    out.descent = std::max(0.0f, desc_px / scale);
    out.line_height = std::max(out.ascent + out.descent, height_px / scale);
    return out;
}

RasterizedGlyph FreeTypeFontRasterizer::rasterize_ft_glyph(FT_Face face, FT_UInt glyph_idx,
                                                           float size_px, float scale,
                                                           uint8_t subpixel_phase) {
    RasterizedGlyph out{};
    if (!face) {
        out.metrics.advance_x = size_px * 0.5f;
        return out;
    }

    unsigned int px_size = static_cast<unsigned int>(std::max(1.0f, std::round(size_px * scale)));
    if (!select_ft_pixel_size(face, px_size)) {
        out.metrics.advance_x = size_px * 0.5f;
        return out;
    }

    FT_Vector delta{};
    delta.x = static_cast<FT_Pos>(subpixel_phase & 3u) * 16; // 16 / 64 = 0.25 px
    delta.y = 0;
    FT_Set_Transform(face, nullptr, &delta);

    FT_Int32 load_flags = FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT;
#ifdef FT_LOAD_COLOR
    load_flags |= FT_LOAD_COLOR;
#endif
    const FT_Error err = FT_Load_Glyph(face, glyph_idx, load_flags);
    FT_Set_Transform(face, nullptr, nullptr);
    if (err != 0) {
        out.metrics.advance_x = size_px * 0.5f;
        return out;
    }

    FT_GlyphSlot slot = face->glyph;
    out.metrics.width_px = static_cast<int>(slot->bitmap.width);
    out.metrics.height_px = static_cast<int>(slot->bitmap.rows);
    out.metrics.bearing_x_px = static_cast<float>(slot->bitmap_left);
    out.metrics.bearing_y_px = static_cast<float>(slot->bitmap_top);
    out.metrics.advance_x = (static_cast<float>(slot->advance.x) / 64.0f) / scale;

    const int w = out.metrics.width_px;
    const int h = out.metrics.height_px;
    if (w > 0 && h > 0 && slot->bitmap.buffer) {
        const int pitch = std::abs(slot->bitmap.pitch);
        const bool bottom_up = (slot->bitmap.pitch < 0);
#ifdef FT_PIXEL_MODE_BGRA
        if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA) {
            out.is_color = true;
            out.rgba8.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
            for (int y = 0; y < h; ++y) {
                const int sy = bottom_up ? (h - 1 - y) : y;
                const uint8_t* src = slot->bitmap.buffer + static_cast<size_t>(sy) * static_cast<size_t>(pitch);
                uint8_t* dst = out.rgba8.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
                for (int x = 0; x < w; ++x) {
                    const uint8_t b = src[x * 4 + 0];
                    const uint8_t g = src[x * 4 + 1];
                    const uint8_t r = src[x * 4 + 2];
                    const uint8_t a = src[x * 4 + 3];
                    if (a > 0 && a < 255) {
                        dst[x * 4 + 0] = static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(r) * 255u + a / 2u) / a));
                        dst[x * 4 + 1] = static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(g) * 255u + a / 2u) / a));
                        dst[x * 4 + 2] = static_cast<uint8_t>(std::min(255u, (static_cast<uint32_t>(b) * 255u + a / 2u) / a));
                        dst[x * 4 + 3] = a;
                    } else {
                        dst[x * 4 + 0] = r;
                        dst[x * 4 + 1] = g;
                        dst[x * 4 + 2] = b;
                        dst[x * 4 + 3] = a;
                    }
                }
            }
            return out;
        }
#endif
        if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
            out.alpha8.resize(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
            for (int y = 0; y < h; ++y) {
                const int sy = bottom_up ? (h - 1 - y) : y;
                const uint8_t* src = slot->bitmap.buffer + static_cast<size_t>(sy) * static_cast<size_t>(pitch);
                uint8_t* dst = out.alpha8.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
                std::memcpy(dst, src, static_cast<size_t>(w));
            }
        } else if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
            out.alpha8.resize(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
            for (int y = 0; y < h; ++y) {
                const int sy = bottom_up ? (h - 1 - y) : y;
                const uint8_t* src = slot->bitmap.buffer + static_cast<size_t>(sy) * static_cast<size_t>(pitch);
                uint8_t* dst = out.alpha8.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
                for (int x = 0; x < w; ++x) {
                    dst[x] = ((src[x >> 3] & (0x80u >> (x & 7))) != 0) ? 255u : 0u;
                }
            }
        }
    }
    return out;
}

RasterizedGlyph FreeTypeFontRasterizer::rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    const float scale = std::max(0.5f, dpi_scale);
    FT_Face face = get_or_load_face(resolve_face(font, 0));
    if (!face) {
        RasterizedGlyph out{};
        out.metrics.advance_x = font.size_px * 0.5f;
        return out;
    }

    FT_UInt glyph_idx = FT_Get_Char_Index(face, static_cast<FT_ULong>(codepoint));
    if (glyph_idx == 0 && codepoint > 0x20u) {
        FT_Face fallback = get_or_load_face(resolve_face(font, codepoint));
        if (fallback) {
            FT_UInt fb_idx = FT_Get_Char_Index(fallback, static_cast<FT_ULong>(codepoint));
            if (fb_idx != 0) {
                face = fallback;
                glyph_idx = fb_idx;
            }
        }
    }
    return rasterize_ft_glyph(face, glyph_idx, font.size_px, scale, 0);
}

RasterizedGlyph FreeTypeFontRasterizer::rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id,
                                                              float dpi_scale, uint8_t subpixel_phase,
                                                              uint32_t fallback_codepoint) {
    const float scale = std::max(0.5f, dpi_scale);
    FT_Face face = get_or_load_face(resolve_face(font, 0));
    if (!face) {
        RasterizedGlyph out{};
        out.metrics.advance_x = font.size_px * 0.5f;
        return out;
    }

    FT_UInt idx = static_cast<FT_UInt>(glyph_id);
    if (idx == 0 && fallback_codepoint > 0x20u) {
        FT_Face fallback = get_or_load_face(resolve_face(font, fallback_codepoint));
        if (fallback) {
            FT_UInt fb_idx = FT_Get_Char_Index(fallback, static_cast<FT_ULong>(fallback_codepoint));
            if (fb_idx != 0) {
                face = fallback;
                idx = fb_idx;
            }
        }
    }
    return rasterize_ft_glyph(face, idx, font.size_px, scale, subpixel_phase);
}

bool FreeTypeFontRasterizer::shape_text_run(std::string_view utf8, const FontKey& font, float dpi_scale,
                                            std::vector<ShapedGlyph>& out_glyphs) {
#ifdef PRISMAUI_HAS_HARFBUZZ
    out_glyphs.clear();
    if (utf8.empty()) return true;

    const float scale = std::max(0.5f, dpi_scale);
    FT_Face primary = get_or_load_face(resolve_face(font, 0));
    if (!primary) return false;

    const unsigned int px_size = static_cast<unsigned int>(std::max(1.0f, std::round(font.size_px * scale)));
    if (!select_ft_pixel_size(primary, px_size)) return false;

    hb_font_t* hb_font = hb_ft_font_create(primary, nullptr);
    if (!hb_font) return false;

    hb_buffer_t* hb_buf = hb_buffer_create();
    hb_buffer_add_utf8(hb_buf, utf8.data(), static_cast<int>(utf8.size()), 0, static_cast<int>(utf8.size()));
    hb_buffer_guess_segment_properties(hb_buf);

    hb_feature_t features[1]{};
    unsigned int num_features = 0;
    if (font.tabular_nums) {
        features[0].tag = HB_TAG('t', 'n', 'u', 'm');
        features[0].value = 1;
        features[0].start = HB_FEATURE_GLOBAL_START;
        features[0].end = HB_FEATURE_GLOBAL_END;
        num_features = 1;
    }

    hb_shape(hb_font, hb_buf, num_features > 0 ? features : nullptr, num_features);

    unsigned int glyph_count = 0;
    const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(hb_buf, &glyph_count);
    const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(hb_buf, &glyph_count);

    out_glyphs.reserve(glyph_count);
    for (unsigned int i = 0; i < glyph_count; ++i) {
        ShapedGlyph sg{};
        sg.glyph_id = infos[i].codepoint;
        sg.cluster_byte = infos[i].cluster;
        sg.is_glyph_index = true;
        sg.x_advance = (static_cast<float>(pos[i].x_advance) / 64.0f) / scale;
        sg.y_advance = (static_cast<float>(pos[i].y_advance) / 64.0f) / scale;
        sg.x_offset  = (static_cast<float>(pos[i].x_offset) / 64.0f) / scale;
        sg.y_offset  = (static_cast<float>(pos[i].y_offset) / 64.0f) / scale;

        if (sg.cluster_byte < utf8.size()) {
            const uint8_t b0 = static_cast<uint8_t>(utf8[sg.cluster_byte]);
            if (b0 < 0x80u) {
                sg.codepoint = b0;
            } else if ((b0 & 0xE0u) == 0xC0u && sg.cluster_byte + 1 < utf8.size()) {
                sg.codepoint = ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(utf8[sg.cluster_byte + 1]) & 0x3Fu);
            } else if ((b0 & 0xF0u) == 0xE0u && sg.cluster_byte + 2 < utf8.size()) {
                sg.codepoint = ((b0 & 0x0Fu) << 12) |
                               ((static_cast<uint8_t>(utf8[sg.cluster_byte + 1]) & 0x3Fu) << 6) |
                               (static_cast<uint8_t>(utf8[sg.cluster_byte + 2]) & 0x3Fu);
            } else if ((b0 & 0xF8u) == 0xF0u && sg.cluster_byte + 3 < utf8.size()) {
                sg.codepoint = ((b0 & 0x07u) << 18) |
                               ((static_cast<uint8_t>(utf8[sg.cluster_byte + 1]) & 0x3Fu) << 12) |
                               ((static_cast<uint8_t>(utf8[sg.cluster_byte + 2]) & 0x3Fu) << 6) |
                               (static_cast<uint8_t>(utf8[sg.cluster_byte + 3]) & 0x3Fu);
            }
        }
        out_glyphs.push_back(sg);
    }

    hb_buffer_destroy(hb_buf);
    hb_font_destroy(hb_font);
    return true;
#else
    (void)utf8;
    (void)font;
    (void)dpi_scale;
    (void)out_glyphs;
    return false;
#endif
}

} // namespace prismaui

#endif // __linux__ && PRISMAUI_HAS_FREETYPE
