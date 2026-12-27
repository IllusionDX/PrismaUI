#pragma once

#ifdef _WIN32

#include <dwrite.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>
#include "prismaui/text/font_rasterizer.h"

namespace pui {

/// Windows DirectWrite implementation of the abstract `FontRasterizer` interface.
/// Isolated to `src/platform/` so PrismaUI core remains completely OS-agnostic.
/// Zero singletons / zero global state: safe to instantiate per-UiSurface / per-VST3 plugin.
class DWriteFontRasterizer final : public FontRasterizer {
public:
    DWriteFontRasterizer();
    ~DWriteFontRasterizer() override = default;

    bool is_valid() const { return factory_ != nullptr && system_fonts_ != nullptr; }

    FontMetrics measure_font(const FontKey& font, float dpi_scale) override;
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) override;

private:
    struct FaceKey {
        std::string family;
        bool bold = false;
        bool operator==(const FaceKey& o) const { return bold == o.bold && family == o.family; }
    };
    struct FaceKeyHash {
        size_t operator()(const FaceKey& k) const noexcept {
            return std::hash<std::string>{}(k.family) ^ (k.bold ? 0x9e3779b9u : 0u);
        }
    };

    IDWriteFontFace* resolve_face(const std::string& family, bool bold);

    Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> system_fonts_;
    std::unordered_map<FaceKey, Microsoft::WRL::ComPtr<IDWriteFontFace>, FaceKeyHash> face_cache_;
};

} // namespace pui

#endif // _WIN32
