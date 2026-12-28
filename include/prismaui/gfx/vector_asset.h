#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"

namespace prismaui {

enum class VectorFormat : uint8_t {
    Auto = 0,
    Svg = 1,
    Lottie = 2
};

struct VectorAssetInfo {
    float width = 0.0f;
    float height = 0.0f;
    float total_frames = 0.0f;
    float duration_sec = 0.0f;
    bool is_animated = false;
};

/// Abstract vector asset rasterizer (implemented by ThorVG when `PRISMAUI_ENABLE_THORVG=ON`).
/// Zero third-party headers leak into PrismaUI's public API.
class VectorRasterizer {
public:
    virtual ~VectorRasterizer() = default;

    virtual bool load_memory(std::span<const uint8_t> bytes, VectorFormat fmt = VectorFormat::Auto) = 0;
    virtual VectorAssetInfo info() const = 0;
    virtual bool set_frame(float frame) = 0;
    virtual bool rasterize_rgba8(int phys_w, int phys_h, std::vector<uint8_t>& out_rgba8) = 0;
};

/// Creates the active platform/compiled vector rasterizer (`ThorVGRasterizer` when enabled, or nullptr).
std::unique_ptr<VectorRasterizer> create_vector_rasterizer();

/// Returns true if PrismaUI was built with ThorVG SVG/Lottie support enabled.
bool has_vector_rasterizer() noexcept;

/// Per-window DPI-exact LRU GPU texture cache for SVG and Lottie assets.
/// Static SVGs are rasterized once at their physical pixel size (`dip * dpi_scale`) and reused
/// across frames as a single GPU quad draw (zero per-frame CPU rasterization).
class VectorCache {
public:
    explicit VectorCache(GpuContext& gpu, size_t max_entries = 128);
    ~VectorCache();

    VectorCache(const VectorCache&) = delete;
    VectorCache& operator=(const VectorCache&) = delete;

    /// Resolves (or rasterizes and caches) a GPU texture for the given SVG/Lottie payload at `phys_w x phys_h`.
    TextureHandle resolve(std::string_view key,
                          std::span<const uint8_t> bytes,
                          VectorFormat fmt,
                          int phys_w,
                          int phys_h,
                          float frame = 0.0f);

    /// Queries metadata (intrinsic size, Lottie total frames / duration) without allocating a GPU texture.
    VectorAssetInfo probe(std::string_view key, std::span<const uint8_t> bytes, VectorFormat fmt);

    void clear();
    size_t entry_count() const noexcept { return entries_.size(); }
    uint64_t rasterize_count() const noexcept { return rasterize_count_; }

private:
    struct CachedTexture {
        TextureHandle tex{};
        uint64_t last_used = 0;
    };

    struct LoadedAsset {
        std::unique_ptr<VectorRasterizer> rasterizer;
        VectorAssetInfo info{};
    };

    LoadedAsset* get_or_load(std::string_view key, std::span<const uint8_t> bytes, VectorFormat fmt);
    void evict_if_needed();

    GpuContext& gpu_;
    size_t max_entries_ = 128;
    uint64_t tick_ = 0;
    uint64_t rasterize_count_ = 0;
    std::unordered_map<std::string, LoadedAsset> assets_;
    std::unordered_map<uint64_t, CachedTexture> entries_;
};

} // namespace prismaui
