#pragma once

#ifdef _WIN32

#include <dwrite.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/text/font_rasterizer.h"

namespace prismaui {

/// Windows DirectWrite implementation of `FontRasterizer` (with `IDWriteTextAnalyzer` shaping
/// and custom per-instance `IDWriteFontFileLoader` in-memory `.ttf`/`.otf` loading).
/// Zero singletons / zero global state: uses `DWRITE_FACTORY_TYPE_ISOLATED` per instance.
class DWriteFontRasterizer final : public FontRasterizer {
public:
    DWriteFontRasterizer();
    ~DWriteFontRasterizer() override;

    bool is_valid() const { return factory_ != nullptr && system_fonts_ != nullptr; }

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;
    bool supports_subpixel_positioning() const override { return true; }
    bool register_font_bytes(const uint8_t* data, size_t size, std::string alias = {}) override;
    RasterizedGlyph rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id, float dpi_scale,
                                          uint8_t subpixel_phase = 0, uint32_t fallback_codepoint = 0) override;
    bool shape_text_run(std::string_view utf8, const FontKey& font, float dpi_scale,
                        std::vector<ShapedGlyph>& out_glyphs) override;

private:
    class MemoryFontLoader;

    struct FaceKey {
        std::string family;
        uint16_t weight = 400;
        bool italic = false;
        bool operator==(const FaceKey& o) const {
            return weight == o.weight && italic == o.italic && family == o.family;
        }
    };
    struct FaceKeyHash {
        size_t operator()(const FaceKey& k) const noexcept {
            return std::hash<std::string>{}(k.family) ^
                   (static_cast<size_t>(k.weight) * 0x9e3779b9u) ^
                   (k.italic ? 0x85ebca6bu : 0u);
        }
    };

    IDWriteFontFace* resolve_face(const std::string& family, uint16_t weight, bool italic);
    RasterizedGlyph rasterize_dw_face_glyph(IDWriteFontFace* face, UINT16 glyph_index,
                                            float size_px, float dpi_scale, uint8_t subpixel_phase);

    Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> system_fonts_;
    Microsoft::WRL::ComPtr<IDWriteTextAnalyzer> analyzer_;
    Microsoft::WRL::ComPtr<IDWriteFontFileLoader> mem_loader_;
    MemoryFontLoader* mem_loader_impl_ = nullptr;
    std::unordered_map<std::string, Microsoft::WRL::ComPtr<IDWriteFontFace>> memory_faces_;
    std::unordered_map<std::string, uint64_t> memory_face_keys_;
    std::unordered_map<FaceKey, Microsoft::WRL::ComPtr<IDWriteFontFace>, FaceKeyHash> face_cache_;
};

} // namespace prismaui

#endif // _WIN32
