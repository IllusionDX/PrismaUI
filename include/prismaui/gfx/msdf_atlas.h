#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"

namespace prismaui {

/// UV entry for one icon inside a pre-baked MSDF atlas (generated offline by msdfgen / msdf-atlas-gen).
struct MsdfIconEntry {
    uint32_t id = 0;
    std::string name;
    Rect uv_rect{}; // normalized [0..1] (u0, v0, du, dv)
};

struct MsdfIconRef {
    TextureHandle texture{};
    Rect uv_rect{};
    float px_range = 4.0f;

    bool valid() const { return texture.valid() && !uv_rect.empty(); }
};

/// Pre-baked MSDF icon atlas (zero runtime dependency on msdfgen).
/// Consumes an offline-baked RGBA8 MSDF texture + UV lookup table.
/// Intended strictly for sharp, arbitrary-scale, tintable UI icons (small UI text uses GlyphCache).
class MsdfAtlas {
public:
    MsdfAtlas() = default;
    ~MsdfAtlas();

    MsdfAtlas(const MsdfAtlas&) = delete;
    MsdfAtlas& operator=(const MsdfAtlas&) = delete;

    /// Uploads a pre-baked RGBA8 MSDF atlas image and registers its UV table.
    /// `px_range` is the distance field pixel range used when baking the atlas offline (typically 4.0).
    bool load_from_rgba8(GpuContext& gpu, int width, int height, const uint8_t* rgba8_pixels,
                         float px_range, std::vector<MsdfIconEntry> entries);

    void destroy();

    MsdfIconRef icon(uint32_t id) const;
    MsdfIconRef icon(std::string_view name) const;

    TextureHandle texture() const { return texture_; }
    float px_range() const { return px_range_; }
    int width() const { return texture_.width; }
    int height() const { return texture_.height; }
    size_t icon_count() const { return by_id_.size(); }

private:
    GpuContext* gpu_ = nullptr;
    TextureHandle texture_{};
    float px_range_ = 4.0f;
    std::unordered_map<uint32_t, Rect> by_id_;
    std::unordered_map<std::string, uint32_t> by_name_;
};

} // namespace prismaui
