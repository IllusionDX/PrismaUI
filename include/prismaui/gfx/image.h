#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "prismaui/core/status.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"

namespace prismaui {

class BackgroundExecutor;
class AsyncWindowContext;

enum class ImageFormat : uint8_t {
    Auto = 0,
    Png = 1,
    Jpeg = 2,
    Webp = 3,
    RawRgba8 = 4
};

enum class ObjectFit : uint8_t {
    Fill = 0,
    Contain = 1,
    Cover = 2,
    ScaleDown = 3,
    None = 4
};

struct FittedImageQuad {
    Rect dest_bounds{};
    Rect uv_rect{0.0f, 0.0f, 1.0f, 1.0f};
    bool visible = false;
};

// Computes destination quad bounds and normalized texture UV sub-rectangle for `fit` and
// normalized `object_position` (`{0.5, 0.5}` centered, `{0, 0}` top-left, `{1, 1}` bottom-right).
FittedImageQuad compute_object_fit(Rect container,
                                   int intrinsic_width,
                                   int intrinsic_height,
                                   ObjectFit fit,
                                   Vec2 object_position = {0.5f, 0.5f}) noexcept;

struct ImageInfo {
    int width = 0;
    int height = 0;
    ImageFormat format = ImageFormat::Auto;
    bool has_alpha = false;

    constexpr bool valid() const noexcept { return width > 0 && height > 0; }
    constexpr size_t decoded_byte_size() const noexcept {
        return valid() ? static_cast<size_t>(width) * static_cast<size_t>(height) * 4u : 0u;
    }
};

struct DecodedImage {
    int width = 0;
    int height = 0;
    ImageFormat format = ImageFormat::Auto;
    bool has_alpha = false;
    std::vector<uint8_t> rgba8; // Canonical straight-alpha RGBA8 (`width * height * 4` bytes)

    bool valid() const noexcept {
        return width > 0 && height > 0 &&
               rgba8.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    }

    size_t byte_size() const noexcept { return rgba8.size(); }
};

// Inspects leading magic bytes to identify PNG, JPEG, or WebP payloads.
ImageFormat detect_image_format(std::span<const uint8_t> bytes) noexcept;

// Returns true when built with static PNG/JPEG/WebP codec support.
bool has_image_codecs() noexcept;

// Reads dimensions, format, and alpha presence without allocating or decompressing full pixel buffers.
StatusOr<ImageInfo> probe_image(std::span<const uint8_t> bytes,
                              ImageFormat fmt = ImageFormat::Auto,
                              int max_dimension = 16384);

StatusOr<ImageInfo> probe_image_file(std::string_view file_path,
                                   ImageFormat fmt = ImageFormat::Auto,
                                   int max_dimension = 16384);

// Thread-safe stateless image decoders producing canonical straight-alpha RGBA8 pixels.
StatusOr<DecodedImage> decode_image(std::span<const uint8_t> bytes,
                                  ImageFormat fmt = ImageFormat::Auto,
                                  int max_dimension = 16384);

StatusOr<DecodedImage> decode_image_file(std::string_view file_path,
                                       ImageFormat fmt = ImageFormat::Auto,
                                       int max_dimension = 16384);

enum class ImageLoadState : uint8_t {
    Empty = 0,
    Loading = 1,
    Ready = 2,
    Failed = 3
};

struct ImageCacheView {
    TextureHandle texture{};
    int width = 0;
    int height = 0;
    ImageLoadState state = ImageLoadState::Empty;

    constexpr bool ready() const noexcept { return state == ImageLoadState::Ready && texture.valid(); }
};

// Per-window / per-device bounded-byte O(1) LRU GPU texture cache for decoded raster images.
// Evicts least-recently-used textures automatically whenever `resident_bytes_` exceeds `max_bytes_`,
// keeping VRAM and software texture residency strictly bounded with zero global state.
class ImageCache {
public:
    static constexpr size_t kDefaultMaxBytes = 64u * 1024u * 1024u; // 64 MiB

    explicit ImageCache(GpuContext& gpu, size_t max_bytes = kDefaultMaxBytes);
    ~ImageCache();

    ImageCache(const ImageCache&) = delete;
    ImageCache& operator=(const ImageCache&) = delete;

    // Advances the frame generation so textures pinned during the previous transient frame become eligible for LRU eviction.
    void begin_frame() noexcept { ++frame_gen_; }

    // Synchronously resolves (or decodes, uploads, and caches) encoded PNG/JPEG/WebP bytes.
    ImageCacheView resolve_bytes(std::string_view key,
                                 std::span<const uint8_t> encoded_bytes,
                                 ImageFormat fmt = ImageFormat::Auto);

    // Synchronously resolves (or decodes from disk, uploads, and caches) an image file.
    ImageCacheView resolve_file(std::string_view file_path,
                                ImageFormat fmt = ImageFormat::Auto);

    // Uploads and caches caller-provided straight-alpha RGBA8 pixels under `key`.
    ImageCacheView resolve_rgba8(std::string_view key,
                                 int width,
                                 int height,
                                 std::span<const uint8_t> rgba8);

    // Non-blocking resolution: returns immediately with `Ready` if cached, or `Loading` while
    // decoding on `executor` and marshaling the GPU upload back onto `ui_context` + `request_redraw()`.
    ImageCacheView resolve_async_bytes(std::string_view key,
                                       std::span<const uint8_t> encoded_bytes,
                                       BackgroundExecutor& executor,
                                       const AsyncWindowContext& ui_context,
                                       ImageFormat fmt = ImageFormat::Auto);

    ImageCacheView resolve_async_file(std::string_view file_path,
                                      BackgroundExecutor& executor,
                                      const AsyncWindowContext& ui_context,
                                      ImageFormat fmt = ImageFormat::Auto);

    // Ingests an already-decoded image onto the UI thread (used by async completion callbacks).
    ImageCacheView ingest_decoded(std::string_view key, const DecodedImage& decoded);
    void mark_failed(std::string_view key);

    // Look up a cached entry without triggering decode (promotes LRU order on hit).
    ImageCacheView find(std::string_view key);

    // Checks whether `key` is currently `Ready` (with optional exact pixel dimensions for `RawRgba8`),
    // promotes its LRU order, and pins it for the active frame so sibling uploads do not evict it before `paint()`.
    ImageCacheView pin_ready(std::string_view key, int expected_width = 0, int expected_height = 0);

    // Probes intrinsic dimensions (returns cached dimensions on hit, else lightweight header probe).
    ImageInfo probe_bytes(std::string_view key,
                          std::span<const uint8_t> encoded_bytes,
                          ImageFormat fmt = ImageFormat::Auto);

    ImageInfo probe_file(std::string_view file_path,
                         ImageFormat fmt = ImageFormat::Auto);

    bool invalidate(std::string_view key);
    void clear();

    void set_max_bytes(size_t max_bytes);
    size_t max_bytes() const noexcept { return max_bytes_; }
    size_t resident_bytes() const noexcept { return resident_bytes_; }
    size_t entry_count() const noexcept { return entries_.size(); }
    uint64_t decode_count() const noexcept { return decode_count_; }
    uint64_t upload_count() const noexcept { return upload_count_; }
    uint64_t eviction_count() const noexcept { return eviction_count_; }

private:
    struct TransparentStringHash {
        using is_transparent = void;
        size_t operator()(std::string_view sv) const noexcept {
            return std::hash<std::string_view>{}(sv);
        }
        size_t operator()(const std::string& s) const noexcept {
            return std::hash<std::string_view>{}(s);
        }
        size_t operator()(const char* s) const noexcept {
            return std::hash<std::string_view>{}(s ? std::string_view(s) : std::string_view{});
        }
    };

    struct CacheEntry {
        TextureHandle texture{};
        int width = 0;
        int height = 0;
        size_t byte_size = 0;
        ImageFormat format = ImageFormat::Auto;
        bool has_alpha = false;
        uint64_t pinned_frame_gen = 0;
        std::list<std::string>::iterator lru_it;
    };

    void check_device_epoch();
    void touch(CacheEntry& entry);
    void evict_to_budget(size_t incoming_bytes);
    ImageCacheView insert_rgba8(std::string key, int width, int height,
                                std::span<const uint8_t> rgba8,
                                ImageFormat fmt, bool has_alpha);

    GpuContext& gpu_;
    size_t max_bytes_ = kDefaultMaxBytes;
    size_t resident_bytes_ = 0;
    uint32_t observed_epoch_ = 0;
    uint64_t frame_gen_ = 1;
    uint64_t decode_count_ = 0;
    uint64_t upload_count_ = 0;
    uint64_t eviction_count_ = 0;

    // Front = most recently used, back = least recently used.
    std::list<std::string> lru_keys_;
    std::unordered_map<std::string, CacheEntry, TransparentStringHash, std::equal_to<>> entries_;
    std::unordered_map<std::string, ImageInfo, TransparentStringHash, std::equal_to<>> probed_infos_;
    std::unordered_set<std::string, TransparentStringHash, std::equal_to<>> in_flight_;
    std::unordered_set<std::string, TransparentStringHash, std::equal_to<>> failed_keys_;
};

} // namespace prismaui
