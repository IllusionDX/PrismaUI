#include "prismaui/gfx/vector_asset.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#ifdef PRISMAUI_HAS_THORVG
#include <thorvg.h>
#endif

namespace prismaui {

namespace {

uint64_t hash_key(std::string_view key, int phys_w, int phys_h, int frame_q) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](const void* data, size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; ++i) {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    };
    mix(key.data(), key.size());
    mix(&phys_w, sizeof(phys_w));
    mix(&phys_h, sizeof(phys_h));
    mix(&frame_q, sizeof(frame_q));
    return h == 0 ? 1ull : h;
}

#ifdef PRISMAUI_HAS_THORVG

// Ref-counted ThorVG engine lifetime guard (safe across multiple UiSurface / VST3 instances).
struct TvgEngineRef {
    static std::mutex& mtx() {
        static std::mutex m;
        return m;
    }
    static int& ref_count() {
        static int c = 0;
        return c;
    }

    TvgEngineRef() {
        std::lock_guard<std::mutex> lock(mtx());
        if (ref_count() == 0) {
            tvg::Initializer::init(0);
        }
        ++ref_count();
    }
    ~TvgEngineRef() {
        std::lock_guard<std::mutex> lock(mtx());
        if (ref_count() > 0) {
            --ref_count();
            if (ref_count() == 0) {
                tvg::Initializer::term();
            }
        }
    }
};

VectorFormat detect_format(std::span<const uint8_t> bytes, VectorFormat hint) {
    if (hint != VectorFormat::Auto) return hint;
    for (uint8_t b : bytes) {
        if (b == ' ' || b == '\t' || b == '\r' || b == '\n') continue;
        if (b == '{') return VectorFormat::Lottie;
        if (b == '<') return VectorFormat::Svg;
        break;
    }
    return VectorFormat::Svg;
}

class ThorVGRasterizer final : public VectorRasterizer {
public:
    ThorVGRasterizer() = default;

    ~ThorVGRasterizer() override {
        reset_objects();
    }

    bool load_memory(std::span<const uint8_t> bytes, VectorFormat fmt) override {
        reset_objects();
        if (bytes.empty()) return false;

        VectorFormat resolved = detect_format(bytes, fmt);
        const char* mime = (resolved == VectorFormat::Lottie) ? "lot" : "svg";

        canvas_ = tvg::SwCanvas::gen();
        if (!canvas_) return false;

        if (resolved == VectorFormat::Lottie) {
            animation_ = tvg::Animation::gen();
            if (!animation_) {
                reset_objects();
                return false;
            }
            tvg::Picture* pic = animation_->picture();
            if (!pic || pic->load(reinterpret_cast<const char*>(bytes.data()),
                                  static_cast<uint32_t>(bytes.size()), mime, nullptr, true) != tvg::Result::Success) {
                reset_objects();
                return false;
            }
            picture_ = pic;
            info_.is_animated = true;
            info_.total_frames = animation_->totalFrame();
            info_.duration_sec = animation_->duration();
            pic->size(&info_.width, &info_.height);
            // Canvas takes ownership of `pic` only if not owned by Animation; keep ref so Animation stays valid.
            pic->ref();
            canvas_->add(pic);
        } else {
            picture_ = tvg::Picture::gen();
            if (!picture_ || picture_->load(reinterpret_cast<const char*>(bytes.data()),
                                            static_cast<uint32_t>(bytes.size()), mime, nullptr, true) != tvg::Result::Success) {
                reset_objects();
                return false;
            }
            info_.is_animated = false;
            info_.total_frames = 1.0f;
            info_.duration_sec = 0.0f;
            picture_->size(&info_.width, &info_.height);
            canvas_->add(picture_);
        }
        return true;
    }

    VectorAssetInfo info() const override { return info_; }

    bool set_frame(float frame) override {
        if (!animation_) return false;
        float clamped = std::clamp(frame, 0.0f, std::max(0.0f, info_.total_frames));
        return animation_->frame(clamped) == tvg::Result::Success;
    }

    bool rasterize_rgba8(int phys_w, int phys_h, std::vector<uint8_t>& out_rgba8) override {
        if (!canvas_ || !picture_ || phys_w <= 0 || phys_h <= 0) return false;

        out_rgba8.assign(static_cast<size_t>(phys_w) * phys_h * 4, 0);
        auto* buf32 = reinterpret_cast<uint32_t*>(out_rgba8.data());

        // ABGR8888S in little-endian memory is [R, G, B, A] straight alpha, matching GpuContext RGBA8 textures.
        if (canvas_->target(buf32, static_cast<uint32_t>(phys_w),
                            static_cast<uint32_t>(phys_w), static_cast<uint32_t>(phys_h),
                            tvg::ColorSpace::ABGR8888S) != tvg::Result::Success) {
            return false;
        }
        picture_->size(static_cast<float>(phys_w), static_cast<float>(phys_h));
        if (canvas_->update() != tvg::Result::Success) return false;
        if (canvas_->draw(true) != tvg::Result::Success) return false;
        if (canvas_->sync() != tvg::Result::Success) return false;
        return true;
    }

private:
    void reset_objects() {
        if (canvas_) {
            canvas_->remove();
            delete canvas_;
            canvas_ = nullptr;
        }
        if (animation_) {
            delete animation_;
            animation_ = nullptr;
        }
        picture_ = nullptr;
        info_ = {};
    }

    TvgEngineRef engine_ref_{};
    tvg::SwCanvas* canvas_ = nullptr;
    tvg::Animation* animation_ = nullptr;
    tvg::Picture* picture_ = nullptr;
    VectorAssetInfo info_{};
};

#endif // PRISMAUI_HAS_THORVG

} // namespace

std::unique_ptr<VectorRasterizer> create_vector_rasterizer() {
#ifdef PRISMAUI_HAS_THORVG
    return std::make_unique<ThorVGRasterizer>();
#else
    return nullptr;
#endif
}

bool has_vector_rasterizer() noexcept {
#ifdef PRISMAUI_HAS_THORVG
    return true;
#else
    return false;
#endif
}

VectorCache::VectorCache(GpuContext& gpu, size_t max_entries)
    : gpu_(gpu), max_entries_(std::max<size_t>(1, max_entries)) {}

VectorCache::~VectorCache() {
    clear();
}

void VectorCache::clear() {
    for (auto& kv : entries_) {
        gpu_.destroy_texture(kv.second.tex);
    }
    entries_.clear();
}

VectorCache::LoadedAsset* VectorCache::get_or_load(std::string_view key,
                                                   std::span<const uint8_t> bytes,
                                                   VectorFormat fmt) {
    std::string k(key);
    auto it = assets_.find(k);
    if (it != assets_.end()) return &it->second;

    auto r = create_vector_rasterizer();
    if (!r || !r->load_memory(bytes, fmt)) return nullptr;
    LoadedAsset la{};
    la.info = r->info();
    la.rasterizer = std::move(r);
    auto [ins, ok] = assets_.emplace(std::move(k), std::move(la));
    return ok ? &ins->second : nullptr;
}

VectorAssetInfo VectorCache::probe(std::string_view key, std::span<const uint8_t> bytes, VectorFormat fmt) {
    if (auto* la = get_or_load(key, bytes, fmt)) return la->info;
    return {};
}

void VectorCache::evict_if_needed() {
    while (entries_.size() >= max_entries_ && !entries_.empty()) {
        auto oldest = entries_.begin();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.last_used < oldest->second.last_used) oldest = it;
        }
        gpu_.destroy_texture(oldest->second.tex);
        entries_.erase(oldest);
    }
}

TextureHandle VectorCache::resolve(std::string_view key,
                                   std::span<const uint8_t> bytes,
                                   VectorFormat fmt,
                                   int phys_w,
                                   int phys_h,
                                   float frame) {
    if (phys_w <= 0 || phys_h <= 0 || bytes.empty()) return {};
    int frame_q = (fmt == VectorFormat::Svg) ? 0 : static_cast<int>(std::lround(frame * 100.0f));
    uint64_t hk = hash_key(key, phys_w, phys_h, frame_q);

    auto it = entries_.find(hk);
    if (it != entries_.end()) {
        it->second.last_used = ++tick_;
        return it->second.tex;
    }

    LoadedAsset* la = get_or_load(key, bytes, fmt);
    if (!la || !la->rasterizer) return {};

    if (la->info.is_animated) {
        la->rasterizer->set_frame(frame);
    }

    std::vector<uint8_t> rgba8;
    if (!la->rasterizer->rasterize_rgba8(phys_w, phys_h, rgba8)) return {};

    evict_if_needed();
    TextureHandle tex = gpu_.create_rgba8_texture(phys_w, phys_h, rgba8.data());
    if (!tex.valid()) return {};

    ++rasterize_count_;
    entries_[hk] = CachedTexture{tex, ++tick_};
    return tex;
}

} // namespace prismaui
