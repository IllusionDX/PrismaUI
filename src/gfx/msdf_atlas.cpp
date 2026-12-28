#include "prismaui/gfx/msdf_atlas.h"

#include <algorithm>

namespace prismaui {

MsdfAtlas::~MsdfAtlas() {
    destroy();
}

bool MsdfAtlas::load_from_rgba8(GpuContext& gpu, int width, int height, const uint8_t* rgba8_pixels,
                                float px_range, std::vector<MsdfIconEntry> entries) {
    destroy();
    if (!rgba8_pixels || width <= 0 || height <= 0) return false;

    TextureHandle tex = gpu.create_rgba8_texture(width, height, rgba8_pixels);
    if (!tex.valid()) return false;

    gpu_ = &gpu;
    texture_ = tex;
    px_range_ = std::max(0.5f, px_range);

    for (auto& e : entries) {
        by_id_[e.id] = e.uv_rect;
        if (!e.name.empty()) {
            by_name_[e.name] = e.id;
        }
    }
    return true;
}

void MsdfAtlas::destroy() {
    if (gpu_ && texture_.valid()) {
        gpu_->destroy_texture(texture_);
    }
    gpu_ = nullptr;
    texture_ = {};
    by_id_.clear();
    by_name_.clear();
}

MsdfIconRef MsdfAtlas::icon(uint32_t id) const {
    if (!texture_.valid()) return {};
    auto it = by_id_.find(id);
    if (it == by_id_.end()) return {};
    return MsdfIconRef{texture_, it->second, px_range_};
}

MsdfIconRef MsdfAtlas::icon(std::string_view name) const {
    if (!texture_.valid()) return {};
    auto it = by_name_.find(std::string(name));
    if (it == by_name_.end()) return {};
    return icon(it->second);
}

} // namespace prismaui
