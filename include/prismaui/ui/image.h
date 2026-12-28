#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "prismaui/gfx/image.h"
#include "prismaui/ui/element.h"

namespace prismaui {

// First-class declarative raster image element backed by `ImageCache` (PNG / JPEG / WebP / RGBA8 / TextureHandle):
//   img("brush-preview", png_bytes).size(120, 90).fit_cover().rounded(8)
//   img_file("assets/lut_preview.webp").w(240).fit_contain().async_decode()
class ImageElement : public Element {
public:
    enum class SourceKind : uint8_t {
        EncodedBytes = 0,
        FilePath = 1,
        RawRgba8 = 2,
        ExternalTexture = 3
    };

    ImageElement(std::string key, std::span<const uint8_t> encoded_bytes, ImageFormat fmt = ImageFormat::Auto)
        : source_kind_(SourceKind::EncodedBytes)
        , key_(std::move(key))
        , bytes_(encoded_bytes.begin(), encoded_bytes.end())
        , fmt_(fmt) {
        style_.flex_shrink = 0.0f;
    }

    struct FileTag {};
    ImageElement(FileTag, std::string file_path, ImageFormat fmt = ImageFormat::Auto)
        : source_kind_(SourceKind::FilePath)
        , key_(std::move(file_path))
        , fmt_(fmt) {
        style_.flex_shrink = 0.0f;
    }

    ImageElement(std::string key, int width, int height, std::span<const uint8_t> rgba8)
        : source_kind_(SourceKind::RawRgba8)
        , key_(std::move(key))
        , bytes_(rgba8.begin(), rgba8.end())
        , fmt_(ImageFormat::RawRgba8)
        , raw_w_(width)
        , raw_h_(height) {
        style_.flex_shrink = 0.0f;
    }

    ImageElement(TextureHandle texture, int intrinsic_w = 0, int intrinsic_h = 0)
        : source_kind_(SourceKind::ExternalTexture)
        , external_tex_(texture)
        , raw_w_(intrinsic_w)
        , raw_h_(intrinsic_h) {
        style_.flex_shrink = 0.0f;
    }

    ImageElement(ImageElement&&) noexcept = default;
    ImageElement& operator=(ImageElement&&) noexcept = default;

#define PUI_IMG_METHOD(name, params, ...) \
    ImageElement&  name params &  { __VA_ARGS__ return *this; } \
    ImageElement&& name params && { __VA_ARGS__ return std::move(*this); }

    // ---- Sizing & Margins ----
    PUI_IMG_METHOD(size, (float px), { style_.width = Length::px(px); style_.height = Length::px(px); })
    PUI_IMG_METHOD(size, (float w_px, float h_px), { style_.width = Length::px(w_px); style_.height = Length::px(h_px); })
    PUI_IMG_METHOD(w, (float px), { style_.width = Length::px(px); })
    PUI_IMG_METHOD(h, (float px), { style_.height = Length::px(px); })
    PUI_IMG_METHOD(size, (Length len), { style_.width = len; style_.height = len; })
    PUI_IMG_METHOD(w, (Length len), { style_.width = len; })
    PUI_IMG_METHOD(h, (Length len), { style_.height = len; })
    PUI_IMG_METHOD(w_rem, (float r), { style_.width = Length::rem(r); })
    PUI_IMG_METHOD(h_rem, (float r), { style_.height = Length::rem(r); })
    PUI_IMG_METHOD(size_rem, (float r), { style_.width = Length::rem(r); style_.height = Length::rem(r); })
    PUI_IMG_METHOD(grid_col, (int32_t start, uint32_t span = 1), { style_.grid_column = GridPlacement::at(start, span); })
    PUI_IMG_METHOD(grid_row, (int32_t start, uint32_t span = 1), { style_.grid_row = GridPlacement::at(start, span); })
    PUI_IMG_METHOD(col_span, (uint32_t span), { style_.grid_column.span = std::max(1u, span); })
    PUI_IMG_METHOD(row_span, (uint32_t span), { style_.grid_row.span = std::max(1u, span); })
    PUI_IMG_METHOD(w_full, (), { style_.width = Length::percent(100.0f); })
    PUI_IMG_METHOD(h_full, (), { style_.height = Length::percent(100.0f); })
    PUI_IMG_METHOD(min_w, (float px), { style_.min_width = px; })
    PUI_IMG_METHOD(max_w, (float px), { style_.max_width = px; })
    PUI_IMG_METHOD(min_h, (float px), { style_.min_height = px; })
    PUI_IMG_METHOD(max_h, (float px), { style_.max_height = px; })
    PUI_IMG_METHOD(flex_1, (), { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; })
    PUI_IMG_METHOD(flex_shrink_0, (), { style_.flex_shrink = 0.0f; })
    PUI_IMG_METHOD(m, (float px), { style_.margin = Edges::all(px); })
    PUI_IMG_METHOD(mx, (float px), { style_.margin.left = px; style_.margin.right = px; })
    PUI_IMG_METHOD(my, (float px), { style_.margin.top = px; style_.margin.bottom = px; })
    PUI_IMG_METHOD(mt, (float px), { style_.margin.top = px; })
    PUI_IMG_METHOD(mr, (float px), { style_.margin.right = px; })
    PUI_IMG_METHOD(mb, (float px), { style_.margin.bottom = px; })
    PUI_IMG_METHOD(ml, (float px), { style_.margin.left = px; })

    // ---- ObjectFit & ObjectPosition ----
    PUI_IMG_METHOD(fit, (ObjectFit mode), { fit_ = mode; })
    PUI_IMG_METHOD(object_fit, (ObjectFit mode), { fit_ = mode; })
    PUI_IMG_METHOD(fit_fill, (), { fit_ = ObjectFit::Fill; })
    PUI_IMG_METHOD(fit_contain, (), { fit_ = ObjectFit::Contain; })
    PUI_IMG_METHOD(fit_cover, (), { fit_ = ObjectFit::Cover; })
    PUI_IMG_METHOD(fit_scale_down, (), { fit_ = ObjectFit::ScaleDown; })
    PUI_IMG_METHOD(fit_none, (), { fit_ = ObjectFit::None; })
    PUI_IMG_METHOD(object_position, (Vec2 pos), { object_pos_ = pos; })
    PUI_IMG_METHOD(object_position, (float x, float y), { object_pos_ = {x, y}; })

    // ---- Rounded Clipping, Tinting, Filtering & Async Loading ----
    PUI_IMG_METHOD(rounded, (float radius), { corners_ = Corners::all(radius); })
    PUI_IMG_METHOD(rounded_sm, (), { corners_ = Corners::all(3.0f); })
    PUI_IMG_METHOD(rounded_md, (), { corners_ = Corners::all(6.0f); })
    PUI_IMG_METHOD(rounded_lg, (), { corners_ = Corners::all(8.0f); })
    PUI_IMG_METHOD(rounded_xl, (), { corners_ = Corners::all(12.0f); })
    PUI_IMG_METHOD(rounded_full, (), { corners_ = Corners::all(9999.0f); })
    PUI_IMG_METHOD(rounded_corners, (float tl, float tr, float br, float bl), { corners_ = {tl, tr, br, bl}; })
    PUI_IMG_METHOD(border, (float width, Color c), { border_width_ = width; border_color_ = c; })
    PUI_IMG_METHOD(bg, (Color c), { bg_ = c; use_checkerboard_ = false; })
    PUI_IMG_METHOD(checkerboard, (float cell_size_dip = 8.0f, Color color_a = rgb(0x2A2A2E), Color color_b = rgb(0x1E1E22)), {
        use_checkerboard_ = true;
        checker_cell_size_ = std::max(1.0f, cell_size_dip);
        bg_ = color_a;
        bg_end_ = color_b;
    })
    PUI_IMG_METHOD(checkerboard_light, (float cell_size_dip = 8.0f), {
        use_checkerboard_ = true;
        checker_cell_size_ = std::max(1.0f, cell_size_dip);
        bg_ = rgb(0xFFFFFF);
        bg_end_ = rgb(0xCCCCCC);
    })
    PUI_IMG_METHOD(placeholder_bg, (Color c), { placeholder_bg_ = c; })
    PUI_IMG_METHOD(tint, (Color c), { tint_ = c; })
    PUI_IMG_METHOD(opacity, (float a), { opacity_ = std::clamp(a, 0.0f, 1.0f); })
    PUI_IMG_METHOD(nearest, (bool enabled = true), { nearest_ = enabled; })
    PUI_IMG_METHOD(async_decode, (bool enabled = true), { async_decode_ = enabled; })

#undef PUI_IMG_METHOD

    ElementPtr into_any() && {
        return make_heap_element<ImageElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override;
    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;
    void paint(Rect bounds, Scene& scene, PaintContext& cx) override;

private:
    ImageInfo resolve_intrinsic_info(ImageCache* cache) const;

    SourceKind source_kind_ = SourceKind::EncodedBytes;
    std::string key_;
    std::vector<uint8_t> bytes_;
    ImageFormat fmt_ = ImageFormat::Auto;
    TextureHandle external_tex_{};
    int raw_w_ = 0;
    int raw_h_ = 0;

    FlexStyle style_{};
    ObjectFit fit_ = ObjectFit::Cover;
    Vec2 object_pos_{0.5f, 0.5f};
    Corners corners_{};
    Color bg_ = Color::transparent();
    Color bg_end_ = Color::transparent();
    bool use_checkerboard_ = false;
    float checker_cell_size_ = 8.0f;
    Color placeholder_bg_ = Color::transparent();
    Color border_color_ = Color::transparent();
    float border_width_ = 0.0f;
    Color tint_{1.0f, 1.0f, 1.0f, 1.0f};
    float opacity_ = 1.0f;
    bool nearest_ = false;
    bool async_decode_ = false;
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    ImageCacheView async_resolved_{};
};

inline ImageElement img(std::string key, std::span<const uint8_t> encoded_bytes, ImageFormat fmt = ImageFormat::Auto) {
    return ImageElement(std::move(key), encoded_bytes, fmt);
}

inline ImageElement img_file(std::string file_path, ImageFormat fmt = ImageFormat::Auto) {
    return ImageElement(ImageElement::FileTag{}, std::move(file_path), fmt);
}

inline ImageElement img_rgba8(std::string key, int width, int height, std::span<const uint8_t> rgba8) {
    return ImageElement(std::move(key), width, height, rgba8);
}

inline ImageElement img_texture(TextureHandle texture, int intrinsic_w = 0, int intrinsic_h = 0) {
    return ImageElement(texture, intrinsic_w, intrinsic_h);
}

} // namespace prismaui
