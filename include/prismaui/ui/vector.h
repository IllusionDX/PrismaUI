#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "prismaui/gfx/vector_asset.h"
#include "prismaui/ui/element.h"

namespace prismaui {

/// First-class declarative SVG & Lottie vector element backed by `VectorCache` (ThorVG):
///   svg("logo", svg_bytes).size(24)
///   lottie("spinner", lottie_json_bytes, current_frame).size(48)
class VectorElement : public Element {
public:
    VectorElement(std::string key, std::span<const uint8_t> bytes, VectorFormat fmt, float frame = 0.0f)
        : key_(std::move(key))
        , bytes_(bytes.begin(), bytes.end())
        , fmt_(fmt)
        , frame_(frame) {
        style_.width = Length::px(24.0f);
        style_.height = Length::px(24.0f);
        style_.flex_shrink = 0.0f;
    }

    VectorElement(VectorElement&&) noexcept = default;
    VectorElement& operator=(VectorElement&&) noexcept = default;

#define PUI_VEC_METHOD(name, params, ...) \
    VectorElement&  name params &  { __VA_ARGS__ return *this; } \
    VectorElement&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_VEC_METHOD(size, (float px), { style_.width = Length::px(px); style_.height = Length::px(px); })
    PUI_VEC_METHOD(size, (float w_px, float h_px), { style_.width = Length::px(w_px); style_.height = Length::px(h_px); })
    PUI_VEC_METHOD(w, (float px), { style_.width = Length::px(px); })
    PUI_VEC_METHOD(h, (float px), { style_.height = Length::px(px); })
    PUI_VEC_METHOD(tint, (Color c), { tint_ = c; })
    PUI_VEC_METHOD(frame, (float f), { frame_ = f; })

#undef PUI_VEC_METHOD

    ElementPtr into_any() && {
        return make_heap_element<VectorElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override {
        layout_id_ = cx.tree.add_node(style_, parent);
        return layout_id_;
    }

    void prepaint(Rect /*bounds*/, Window& /*window*/, PrepaintContext& /*cx*/) override {}

    void paint(Rect bounds, Scene& scene, PaintContext& cx) override {
        if (!cx.vectors || bytes_.empty() || tint_.is_transparent()) return;
        int pw = std::max(1, static_cast<int>(std::lround(bounds.w * cx.dpi_scale)));
        int ph = std::max(1, static_cast<int>(std::lround(bounds.h * cx.dpi_scale)));
        TextureHandle tex = cx.vectors->resolve(key_, bytes_, fmt_, pw, ph, frame_);
        if (tex.valid()) {
            scene.paint_texture(bounds, tex, {0.0f, 0.0f, 1.0f, 1.0f}, false, tint_);
        }
    }

private:
    std::string key_;
    std::vector<uint8_t> bytes_;
    VectorFormat fmt_ = VectorFormat::Auto;
    float frame_ = 0.0f;
    FlexStyle style_{};
    Color tint_ = rgb(0xFFFFFF);
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
};

inline VectorElement svg(std::string key, std::span<const uint8_t> bytes) {
    return VectorElement(std::move(key), bytes, VectorFormat::Svg, 0.0f);
}

inline VectorElement svg_string(std::string key, std::string_view markup) {
    std::span<const uint8_t> sp(reinterpret_cast<const uint8_t*>(markup.data()), markup.size());
    return VectorElement(std::move(key), sp, VectorFormat::Svg, 0.0f);
}

inline VectorElement lottie(std::string key, std::span<const uint8_t> json_bytes, float frame = 0.0f) {
    return VectorElement(std::move(key), json_bytes, VectorFormat::Lottie, frame);
}

inline VectorElement lottie_string(std::string key, std::string_view json_text, float frame = 0.0f) {
    std::span<const uint8_t> sp(reinterpret_cast<const uint8_t*>(json_text.data()), json_text.size());
    return VectorElement(std::move(key), sp, VectorFormat::Lottie, frame);
}

} // namespace prismaui
