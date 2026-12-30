#include "prismaui/gfx/image.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include "prismaui/core/executor.h"
#include "prismaui/ui/app.h"

#ifdef PRISMAUI_HAS_IMAGE_CODECS
#include "tvgLodePng.h"
#include "tvgJpgd.h"
#include "webp/decode.h"
#endif

namespace prismaui {

namespace {

bool read_file_bytes(std::string_view file_path, std::vector<uint8_t>& out_bytes) {
    std::ifstream ifs(std::string(file_path), std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    const std::streamsize end_pos = ifs.tellg();
    if (end_pos <= 0) return false;
    ifs.seekg(0, std::ios::beg);
    out_bytes.resize(static_cast<size_t>(end_pos));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out_bytes.data()), end_pos));
}

bool validate_dimensions(int w, int h, int max_dim, size_t& out_rgba_bytes) noexcept {
    if (w <= 0 || h <= 0) return false;
    const int cap = (max_dim > 0) ? max_dim : 16384;
    if (w > cap || h > cap) return false;
    const uint64_t total = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ull;
    if (total > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
        total > 1024ull * 1024ull * 1024ull) {
        return false;
    }
    out_rgba_bytes = static_cast<size_t>(total);
    return true;
}

#if defined(PRISMAUI_HAS_IMAGE_CODECS) && !defined(PRISMAUI_USE_EXTERNAL_WEBP)
// ThorVG's static WebP decoder outputs premultiplied `MODE_rgbA`; convert to canonical straight RGBA8.
void unpremultiply_rgba8_in_place(uint8_t* rgba, size_t pixel_count) noexcept {
    for (size_t i = 0; i < pixel_count; ++i) {
        uint8_t* px = rgba + i * 4u;
        const uint8_t a = px[3];
        if (a == 0) {
            px[0] = 0;
            px[1] = 0;
            px[2] = 0;
        } else if (a < 255) {
            const uint32_t half = a / 2u;
            px[0] = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(px[0]) * 255u + half) / a));
            px[1] = static_cast<uint8_t>(std::min<uint32_t>(255u, (static_cast<uint32_t>(px[1]) * 255u + half) / a));
            px[2] = static_cast<uint32_t>(px[2]) * 255u + half >= 255u * a
                        ? uint8_t(255)
                        : static_cast<uint8_t>((static_cast<uint32_t>(px[2]) * 255u + half) / a);
        }
    }
}
#endif

} // namespace

// ---- ObjectFit Geometry Solver ----

FittedImageQuad compute_object_fit(Rect container,
                                   int intrinsic_width,
                                   int intrinsic_height,
                                   ObjectFit fit,
                                   Vec2 object_position) noexcept {
    FittedImageQuad out{};
    if (container.w <= 0.0f || container.h <= 0.0f || intrinsic_width <= 0 || intrinsic_height <= 0) {
        return out;
    }

    const float pos_x = std::clamp(object_position.x, 0.0f, 1.0f);
    const float pos_y = std::clamp(object_position.y, 0.0f, 1.0f);
    const float iw = static_cast<float>(intrinsic_width);
    const float ih = static_cast<float>(intrinsic_height);

    if (fit == ObjectFit::ScaleDown) {
        fit = (iw <= container.w && ih <= container.h) ? ObjectFit::None : ObjectFit::Contain;
    }

    switch (fit) {
        case ObjectFit::Fill: {
            out.dest_bounds = container;
            out.uv_rect = {0.0f, 0.0f, 1.0f, 1.0f};
            out.visible = true;
            return out;
        }
        case ObjectFit::Contain: {
            const float scale = std::min(container.w / iw, container.h / ih);
            const float dw = iw * scale;
            const float dh = ih * scale;
            out.dest_bounds = {
                container.x + (container.w - dw) * pos_x,
                container.y + (container.h - dh) * pos_y,
                dw,
                dh
            };
            out.uv_rect = {0.0f, 0.0f, 1.0f, 1.0f};
            out.visible = !out.dest_bounds.empty();
            return out;
        }
        case ObjectFit::Cover: {
            const float scale = std::max(container.w / iw, container.h / ih);
            const float scaled_w = iw * scale;
            const float scaled_h = ih * scale;
            const float vis_u = std::clamp(container.w / scaled_w, 0.0f, 1.0f);
            const float vis_v = std::clamp(container.h / scaled_h, 0.0f, 1.0f);
            const float u0 = (1.0f - vis_u) * pos_x;
            const float v0 = (1.0f - vis_v) * pos_y;
            out.dest_bounds = container;
            out.uv_rect = {u0, v0, vis_u, vis_v};
            out.visible = true;
            return out;
        }
        case ObjectFit::None:
        case ObjectFit::ScaleDown: {
            float dx = container.x;
            float dw = container.w;
            float u0 = 0.0f;
            float uw = 1.0f;
            if (iw <= container.w) {
                dw = iw;
                dx = container.x + (container.w - iw) * pos_x;
            } else {
                uw = container.w / iw;
                u0 = (1.0f - uw) * pos_x;
            }

            float dy = container.y;
            float dh = container.h;
            float v0 = 0.0f;
            float vh = 1.0f;
            if (ih <= container.h) {
                dh = ih;
                dy = container.y + (container.h - ih) * pos_y;
            } else {
                vh = container.h / ih;
                v0 = (1.0f - vh) * pos_y;
            }

            out.dest_bounds = {dx, dy, dw, dh};
            out.uv_rect = {u0, v0, uw, vh};
            out.visible = !out.dest_bounds.empty();
            return out;
        }
    }
    return out;
}

// ---- Format Detection & Codec Decoding ----

ImageFormat detect_image_format(std::span<const uint8_t> bytes) noexcept {
    if (bytes.size() >= 8) {
        static constexpr uint8_t kPngMagic[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        if (std::memcmp(bytes.data(), kPngMagic, 8) == 0) {
            return ImageFormat::Png;
        }
    }
    if (bytes.size() >= 3 &&
        bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
        return ImageFormat::Jpeg;
    }
    if (bytes.size() >= 12 &&
        std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
        std::memcmp(bytes.data() + 8, "WEBP", 4) == 0) {
        return ImageFormat::Webp;
    }
    return ImageFormat::Auto;
}

bool has_image_codecs() noexcept {
#ifdef PRISMAUI_HAS_IMAGE_CODECS
    return true;
#else
    return false;
#endif
}

StatusOr<ImageInfo> probe_image(std::span<const uint8_t> bytes,
                              ImageFormat fmt,
                              int max_dimension) {
    if (bytes.empty()) {
        return Status::error(StatusCode::InvalidArgument, "Empty image byte buffer");
    }
    const ImageFormat resolved = (fmt == ImageFormat::Auto) ? detect_image_format(bytes) : fmt;
    if (resolved == ImageFormat::Auto || resolved == ImageFormat::RawRgba8) {
        return Status::error(StatusCode::InvalidArgument, "Unrecognized encoded image format");
    }

#ifdef PRISMAUI_HAS_IMAGE_CODECS
    ImageInfo info{};
    info.format = resolved;
    size_t rgba_bytes = 0;

    if (resolved == ImageFormat::Png) {
        LodePNGState state{};
        lodepng_state_init(&state);
        unsigned w = 0, h = 0;
        const unsigned err = lodepng_inspect(&w, &h, &state, bytes.data(), bytes.size());
        const LodePNGColorMode cm = state.info_png.color;
        info.has_alpha = (cm.colortype == LCT_RGBA || cm.colortype == LCT_GREY_ALPHA ||
                          state.info_png.color.key_defined != 0);
        if (cm.colortype == LCT_PALETTE) {
            for (size_t i = 0; i < cm.palettesize; ++i) {
                if (cm.palette[i * 4u + 3u] < 255u) {
                    info.has_alpha = true;
                    break;
                }
            }
        }
        lodepng_state_cleanup(&state);
        if (err != 0) {
            return Status::error(StatusCode::InvalidArgument, "Invalid PNG header");
        }
        info.width = static_cast<int>(w);
        info.height = static_cast<int>(h);
    } else if (resolved == ImageFormat::Jpeg) {
        if (bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
            return Status::error(StatusCode::InvalidArgument, "JPEG buffer exceeds maximum size");
        }
        int w = 0, h = 0;
        jpeg_decoder* dec = jpgdHeader(reinterpret_cast<const char*>(bytes.data()),
                                       static_cast<int>(bytes.size()), &w, &h);
        if (!dec) {
            return Status::error(StatusCode::InvalidArgument, "Invalid JPEG header");
        }
        jpgdDelete(dec);
        info.width = w;
        info.height = h;
        info.has_alpha = false;
    } else if (resolved == ImageFormat::Webp) {
        WebPBitstreamFeatures features{};
        if (WebPGetFeatures(bytes.data(), bytes.size(), &features) != VP8_STATUS_OK) {
            return Status::error(StatusCode::InvalidArgument, "Invalid WebP header");
        }
        info.width = features.width;
        info.height = features.height;
        info.has_alpha = (features.has_alpha != 0);
    }

    if (!validate_dimensions(info.width, info.height, max_dimension, rgba_bytes)) {
        return Status::error(StatusCode::InvalidArgument, "Image dimensions out of allowed range");
    }
    return info;
#else
    (void)max_dimension;
    return Status::error(StatusCode::NotSupported, "Image codecs disabled at build time");
#endif
}

StatusOr<ImageInfo> probe_image_file(std::string_view file_path,
                                   ImageFormat fmt,
                                   int max_dimension) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(file_path, bytes)) {
        return Status::error(StatusCode::InvalidArgument, "Failed to read image file");
    }
    return probe_image(bytes, fmt, max_dimension);
}

StatusOr<DecodedImage> decode_image(std::span<const uint8_t> bytes,
                                  ImageFormat fmt,
                                  int max_dimension) {
    if (bytes.empty()) {
        return Status::error(StatusCode::InvalidArgument, "Empty image byte buffer");
    }
    const ImageFormat resolved = (fmt == ImageFormat::Auto) ? detect_image_format(bytes) : fmt;
    if (resolved == ImageFormat::Auto || resolved == ImageFormat::RawRgba8) {
        return Status::error(StatusCode::InvalidArgument, "Unrecognized encoded image format");
    }

#ifdef PRISMAUI_HAS_IMAGE_CODECS
    auto probed = probe_image(bytes, resolved, max_dimension);
    if (!probed.ok()) {
        return probed.status();
    }

    const ImageInfo info = probed.value();
    size_t rgba_bytes = 0;
    if (!validate_dimensions(info.width, info.height, max_dimension, rgba_bytes)) {
        return Status::error(StatusCode::InvalidArgument, "Image dimensions exceed limit");
    }

    DecodedImage out{};
    out.width = info.width;
    out.height = info.height;
    out.format = resolved;
    out.has_alpha = info.has_alpha;

    if (resolved == ImageFormat::Png) {
        LodePNGState state{};
        lodepng_state_init(&state);
        state.info_raw.colortype = LCT_RGBA;
        state.info_raw.bitdepth = 8;

        unsigned char* raw = nullptr;
        unsigned w = 0, h = 0;
        const unsigned err = lodepng_decode(&raw, &w, &h, &state, bytes.data(), bytes.size());
        if (err == 0 && raw != nullptr && state.info_png.iccp_defined) {
            (void)lodepng_toSrgb(raw, raw, w, h, &state);
        }
        lodepng_state_cleanup(&state);

        if (err != 0 || raw == nullptr || static_cast<int>(w) != info.width || static_cast<int>(h) != info.height) {
            std::free(raw);
            return Status::error(StatusCode::InvalidArgument, "Failed to decode PNG payload");
        }
        out.rgba8.assign(raw, raw + rgba_bytes);
        std::free(raw);
        return out;
    }

    if (resolved == ImageFormat::Jpeg) {
        int w = 0, h = 0;
        jpeg_decoder* dec = jpgdHeader(reinterpret_cast<const char*>(bytes.data()),
                                       static_cast<int>(bytes.size()), &w, &h);
        if (!dec) {
            return Status::error(StatusCode::InvalidArgument, "Failed to parse JPEG stream");
        }
        unsigned char* raw = jpgdDecompress(dec);
        jpgdDelete(dec);
        if (!raw || w != info.width || h != info.height) {
            std::free(raw);
            return Status::error(StatusCode::InvalidArgument, "Failed to decompress JPEG payload");
        }
        out.rgba8.assign(raw, raw + rgba_bytes);
        std::free(raw);
        return out;
    }

    if (resolved == ImageFormat::Webp) {
        int w = 0, h = 0;
        uint8_t* raw = WebPDecodeRGBA(bytes.data(), bytes.size(), &w, &h);
        if (!raw || w != info.width || h != info.height) {
#ifdef PRISMAUI_USE_EXTERNAL_WEBP
            WebPFree(raw);
#else
            std::free(raw);
#endif
            return Status::error(StatusCode::InvalidArgument, "Failed to decode WebP payload");
        }
        out.rgba8.assign(raw, raw + rgba_bytes);
#ifdef PRISMAUI_USE_EXTERNAL_WEBP
        WebPFree(raw);
#else
        std::free(raw);
        if (out.has_alpha) {
            unpremultiply_rgba8_in_place(out.rgba8.data(),
                                         static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
        }
#endif
        return out;
    }

    return Status::error(StatusCode::InvalidArgument, "Unsupported image format");
#else
    (void)max_dimension;
    return Status::error(StatusCode::NotSupported, "Image codecs disabled at build time");
#endif
}

StatusOr<DecodedImage> decode_image_file(std::string_view file_path,
                                       ImageFormat fmt,
                                       int max_dimension) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(file_path, bytes)) {
        return Status::error(StatusCode::InvalidArgument, "Failed to read image file");
    }
    return decode_image(bytes, fmt, max_dimension);
}

// ---- Bounded-Byte LRU ImageCache ----

ImageCache::ImageCache(GpuContext& gpu, size_t max_bytes)
    : gpu_(gpu)
    , max_bytes_(std::max<size_t>(4096u, max_bytes))
    , observed_epoch_(gpu.device_epoch()) {}

ImageCache::~ImageCache() {
    clear();
}

void ImageCache::check_device_epoch() {
    const uint32_t cur = gpu_.device_epoch();
    if (cur != observed_epoch_) {
        entries_.clear();
        lru_keys_.clear();
        resident_bytes_ = 0;
        observed_epoch_ = cur;
    }
}

void ImageCache::touch(CacheEntry& entry) {
    lru_keys_.splice(lru_keys_.begin(), lru_keys_, entry.lru_it);
}

void ImageCache::evict_to_budget(size_t incoming_bytes) {
    while (!entries_.empty() &&
           (resident_bytes_ + incoming_bytes > max_bytes_)) {
        auto victim_rit = lru_keys_.rbegin();
        while (victim_rit != lru_keys_.rend()) {
            auto eit = entries_.find(*victim_rit);
            if (eit == entries_.end() || eit->second.pinned_frame_gen != frame_gen_) {
                break;
            }
            ++victim_rit;
        }
        if (victim_rit == lru_keys_.rend()) {
            break;
        }
        auto lru_it = std::prev(victim_rit.base());
        auto it = entries_.find(*lru_it);
        if (it != entries_.end()) {
            if (it->second.texture.valid()) {
                gpu_.destroy_texture(it->second.texture);
            }
            if (resident_bytes_ >= it->second.byte_size) {
                resident_bytes_ -= it->second.byte_size;
            } else {
                resident_bytes_ = 0;
            }
            entries_.erase(it);
            ++eviction_count_;
        }
        lru_keys_.erase(lru_it);
    }
}

void ImageCache::set_max_bytes(size_t max_bytes) {
    max_bytes_ = std::max<size_t>(4096u, max_bytes);
    evict_to_budget(0);
}

void ImageCache::clear() {
    for (auto& kv : entries_) {
        if (kv.second.texture.valid()) {
            gpu_.destroy_texture(kv.second.texture);
        }
    }
    entries_.clear();
    lru_keys_.clear();
    probed_infos_.clear();
    in_flight_.clear();
    failed_keys_.clear();
    resident_bytes_ = 0;
}

bool ImageCache::invalidate(std::string_view key) {
    check_device_epoch();
    if (auto pit = probed_infos_.find(key); pit != probed_infos_.end()) probed_infos_.erase(pit);
    if (auto fit = failed_keys_.find(key); fit != failed_keys_.end()) failed_keys_.erase(fit);
    if (auto iit = in_flight_.find(key); iit != in_flight_.end()) in_flight_.erase(iit);

    auto it = entries_.find(key);
    if (it == entries_.end()) return false;
    if (it->second.texture.valid()) {
        gpu_.destroy_texture(it->second.texture);
    }
    if (resident_bytes_ >= it->second.byte_size) {
        resident_bytes_ -= it->second.byte_size;
    } else {
        resident_bytes_ = 0;
    }
    lru_keys_.erase(it->second.lru_it);
    entries_.erase(it);
    return true;
}

ImageCacheView ImageCache::find(std::string_view key) {
    check_device_epoch();
    auto it = entries_.find(key);
    if (it != entries_.end()) {
        touch(it->second);
        return {it->second.texture, it->second.width, it->second.height, ImageLoadState::Ready};
    }
    if (in_flight_.contains(key)) {
        return {{}, 0, 0, ImageLoadState::Loading};
    }
    if (failed_keys_.contains(key)) {
        return {{}, 0, 0, ImageLoadState::Failed};
    }
    return {};
}

ImageCacheView ImageCache::pin_ready(std::string_view key, int expected_width, int expected_height) {
    check_device_epoch();
    auto it = entries_.find(key);
    if (it == entries_.end() || !it->second.texture.valid()) {
        return {};
    }
    if (expected_width > 0 && it->second.width != expected_width) {
        return {};
    }
    if (expected_height > 0 && it->second.height != expected_height) {
        return {};
    }
    touch(it->second);
    it->second.pinned_frame_gen = frame_gen_;
    return {it->second.texture, it->second.width, it->second.height, ImageLoadState::Ready};
}

ImageCacheView ImageCache::insert_rgba8(std::string key,
                                        int width,
                                        int height,
                                        std::span<const uint8_t> rgba8,
                                        ImageFormat fmt,
                                        bool has_alpha) {
    check_device_epoch();
    size_t byte_len = 0;
    if (!validate_dimensions(width, height, 16384, byte_len) || rgba8.size() < byte_len) {
        failed_keys_.insert(key);
        return {{}, 0, 0, ImageLoadState::Failed};
    }

    // Replace existing key if already present.
    if (auto existing = entries_.find(key); existing != entries_.end()) {
        if (existing->second.texture.valid()) {
            gpu_.destroy_texture(existing->second.texture);
        }
        resident_bytes_ = (resident_bytes_ >= existing->second.byte_size)
                              ? (resident_bytes_ - existing->second.byte_size)
                              : 0u;
        lru_keys_.erase(existing->second.lru_it);
        entries_.erase(existing);
    }

    evict_to_budget(byte_len);

    TextureHandle tex = gpu_.create_rgba8_texture(width, height, rgba8.data());
    if (!tex.valid()) {
        failed_keys_.insert(key);
        return {{}, 0, 0, ImageLoadState::Failed};
    }
    ++upload_count_;

    failed_keys_.erase(key);
    in_flight_.erase(key);
    probed_infos_[key] = ImageInfo{width, height, fmt, has_alpha};

    // If a single oversized image exceeds `max_bytes_`, keep it alive for the current frame if cache was emptied,
    // and let the next insertion evict it cleanly.
    lru_keys_.push_front(key);
    CacheEntry entry{};
    entry.texture = tex;
    entry.width = width;
    entry.height = height;
    entry.byte_size = byte_len;
    entry.format = fmt;
    entry.has_alpha = has_alpha;
    entry.lru_it = lru_keys_.begin();

    auto [ins_it, _] = entries_.emplace(std::move(key), std::move(entry));
    resident_bytes_ += byte_len;
    return {ins_it->second.texture, width, height, ImageLoadState::Ready};
}

ImageCacheView ImageCache::ingest_decoded(std::string_view key, const DecodedImage& decoded) {
    if (!decoded.valid()) {
        mark_failed(key);
        return {{}, 0, 0, ImageLoadState::Failed};
    }
    return insert_rgba8(std::string(key), decoded.width, decoded.height,
                        decoded.rgba8, decoded.format, decoded.has_alpha);
}

void ImageCache::mark_failed(std::string_view key) {
    const std::string k(key);
    in_flight_.erase(k);
    failed_keys_.insert(k);
}

ImageCacheView ImageCache::resolve_rgba8(std::string_view key,
                                         int width,
                                         int height,
                                         std::span<const uint8_t> rgba8) {
    if (auto hit = find(key); hit.ready() && hit.width == width && hit.height == height) return hit;
    return insert_rgba8(std::string(key), width, height, rgba8, ImageFormat::RawRgba8, true);
}

ImageCacheView ImageCache::resolve_bytes(std::string_view key,
                                         std::span<const uint8_t> encoded_bytes,
                                         ImageFormat fmt) {
    if (auto hit = find(key); hit.ready() || hit.state == ImageLoadState::Failed) {
        return hit;
    }
    auto res = decode_image(encoded_bytes, fmt);
    if (!res.ok()) {
        mark_failed(key);
        return {{}, 0, 0, ImageLoadState::Failed};
    }
    ++decode_count_;
    return ingest_decoded(key, res.value());
}

ImageCacheView ImageCache::resolve_file(std::string_view file_path, ImageFormat fmt) {
    if (auto hit = find(file_path); hit.ready() || hit.state == ImageLoadState::Failed) {
        return hit;
    }
    auto res = decode_image_file(file_path, fmt);
    if (!res.ok()) {
        mark_failed(file_path);
        return {{}, 0, 0, ImageLoadState::Failed};
    }
    ++decode_count_;
    return ingest_decoded(file_path, res.value());
}

ImageCacheView ImageCache::resolve_async_bytes(std::string_view key,
                                               std::span<const uint8_t> encoded_bytes,
                                               BackgroundExecutor& executor,
                                               const AsyncWindowContext& ui_context,
                                               ImageFormat fmt) {
    if (auto hit = find(key); hit.ready() || hit.state == ImageLoadState::Loading || hit.state == ImageLoadState::Failed) {
        return hit;
    }
    if (encoded_bytes.empty()) {
        mark_failed(key);
        return {{}, 0, 0, ImageLoadState::Failed};
    }

    const std::string key_str(key);
    in_flight_.insert(key_str);
    ++decode_count_;

    std::vector<uint8_t> copy(encoded_bytes.begin(), encoded_bytes.end());
    auto task = executor.spawn([payload = std::move(copy), fmt]() {
        return decode_image(payload, fmt);
    });
    std::move(task).then_on_window(ui_context, [key_str](StatusOr<DecodedImage>&& res, Window& win) {
        ImageCache* cache = win.image_cache();
        if (!cache) return;
        if (res.ok()) {
            cache->ingest_decoded(key_str, res.value());
        } else {
            cache->mark_failed(key_str);
        }
        win.request_redraw();
    }).detach();

    return {{}, 0, 0, ImageLoadState::Loading};
}

ImageCacheView ImageCache::resolve_async_file(std::string_view file_path,
                                              BackgroundExecutor& executor,
                                              const AsyncWindowContext& ui_context,
                                              ImageFormat fmt) {
    if (auto hit = find(file_path); hit.ready() || hit.state == ImageLoadState::Loading || hit.state == ImageLoadState::Failed) {
        return hit;
    }
    if (file_path.empty()) {
        mark_failed(file_path);
        return {{}, 0, 0, ImageLoadState::Failed};
    }

    const std::string path_str(file_path);
    in_flight_.insert(path_str);
    ++decode_count_;

    auto task = executor.spawn([path_str, fmt]() {
        return decode_image_file(path_str, fmt);
    });
    std::move(task).then_on_window(ui_context, [path_str](StatusOr<DecodedImage>&& res, Window& win) {
        ImageCache* cache = win.image_cache();
        if (!cache) return;
        if (res.ok()) {
            cache->ingest_decoded(path_str, res.value());
        } else {
            cache->mark_failed(path_str);
        }
        win.request_redraw();
    }).detach();

    return {{}, 0, 0, ImageLoadState::Loading};
}

ImageInfo ImageCache::probe_bytes(std::string_view key,
                                  std::span<const uint8_t> encoded_bytes,
                                  ImageFormat fmt) {
    check_device_epoch();
    if (auto it = entries_.find(key); it != entries_.end()) {
        return {it->second.width, it->second.height, it->second.format, it->second.has_alpha};
    }
    if (auto pit = probed_infos_.find(key); pit != probed_infos_.end()) {
        return pit->second;
    }
    auto res = probe_image(encoded_bytes, fmt);
    if (res.ok()) {
        probed_infos_.emplace(std::string(key), res.value());
        return res.value();
    }
    return {};
}

ImageInfo ImageCache::probe_file(std::string_view file_path, ImageFormat fmt) {
    check_device_epoch();
    if (auto it = entries_.find(file_path); it != entries_.end()) {
        return {it->second.width, it->second.height, it->second.format, it->second.has_alpha};
    }
    if (auto pit = probed_infos_.find(file_path); pit != probed_infos_.end()) {
        return pit->second;
    }
    auto res = probe_image_file(file_path, fmt);
    if (res.ok()) {
        probed_infos_.emplace(std::string(file_path), res.value());
        return res.value();
    }
    return {};
}

} // namespace prismaui
