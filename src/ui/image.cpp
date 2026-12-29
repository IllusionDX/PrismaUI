#include "prismaui/ui/image.h"

#include "prismaui/ui/app.h"

namespace prismaui {

ImageElement::ImageElement(std::string key, std::span<const uint8_t> encoded_bytes, ImageFormat fmt)
    : source_kind_(SourceKind::EncodedBytes)
    , key_(std::move(key))
    , fmt_(fmt) {
    style_.flex_shrink = 0.0f;
    const auto& bctx = detail::current_build_context();
    if (bctx.transient_frame && bctx.images != nullptr && !key_.empty()) {
        if (ImageCacheView hit = bctx.images->pin_ready(key_); hit.ready()) {
            raw_w_ = hit.width;
            raw_h_ = hit.height;
            payload_elided_ = true;
            pinned_cache_ = bctx.images;
        }
    }
    if (!payload_elided_) {
        bytes_.assign(encoded_bytes.begin(), encoded_bytes.end());
    }
}

ImageElement::ImageElement(std::string key, int width, int height, std::span<const uint8_t> rgba8)
    : source_kind_(SourceKind::RawRgba8)
    , key_(std::move(key))
    , fmt_(ImageFormat::RawRgba8)
    , raw_w_(width)
    , raw_h_(height) {
    style_.flex_shrink = 0.0f;
    const auto& bctx = detail::current_build_context();
    if (bctx.transient_frame && bctx.images != nullptr && !key_.empty() && width > 0 && height > 0) {
        if (ImageCacheView hit = bctx.images->pin_ready(key_, width, height); hit.ready()) {
            payload_elided_ = true;
            pinned_cache_ = bctx.images;
        }
    }
    if (!payload_elided_) {
        bytes_.assign(rgba8.begin(), rgba8.end());
    }
}

ImageInfo ImageElement::resolve_intrinsic_info(ImageCache* cache) const {
    if (source_kind_ == SourceKind::RawRgba8 || source_kind_ == SourceKind::ExternalTexture) {
        return {raw_w_, raw_h_, fmt_, true};
    }
    if (source_kind_ == SourceKind::EncodedBytes) {
        if (payload_elided_ && raw_w_ > 0 && raw_h_ > 0) {
            return {raw_w_, raw_h_, fmt_, true};
        }
        if (bytes_.empty()) return {};
        if (cache) return cache->probe_bytes(key_, bytes_, fmt_);
        auto res = probe_image(bytes_, fmt_);
        return res.ok() ? res.value() : ImageInfo{};
    }
    if (source_kind_ == SourceKind::FilePath) {
        if (key_.empty()) return {};
        if (cache) return cache->probe_file(key_, fmt_);
        auto res = probe_image_file(key_, fmt_);
        return res.ok() ? res.value() : ImageInfo{};
    }
    return {};
}

LayoutNodeId ImageElement::request_layout(LayoutNodeId parent, LayoutContext& cx) {
    FlexStyle eff = style_;
    const bool auto_w = (eff.width.kind == LengthKind::Auto);
    const bool auto_h = (eff.height.kind == LengthKind::Auto);

    if (auto_w || auto_h) {
        const ImageInfo info = resolve_intrinsic_info(cx.images);
        if (info.valid()) {
            const float iw = static_cast<float>(info.width);
            const float ih = static_cast<float>(info.height);
            if (eff.aspect_ratio <= 0.0f && ih > 0.0f) eff.aspect_ratio = iw / ih;
            if (auto_w && auto_h) {
                eff.intrinsic_width = iw;
                eff.intrinsic_height = ih;
            } else if (auto_h && eff.width.kind == LengthKind::Px && eff.width.value > 0.0f) {
                eff.intrinsic_height = eff.width.value * (ih / iw);
            } else if (auto_w && eff.height.kind == LengthKind::Px && eff.height.value > 0.0f) {
                eff.intrinsic_width = eff.height.value * (iw / ih);
            } else {
                if (auto_w) eff.intrinsic_width = iw;
                if (auto_h) eff.intrinsic_height = ih;
            }
        }
    }

    layout_id_ = cx.tree.add_node(eff, parent);
    return layout_id_;
}

void ImageElement::prepaint(Rect /*bounds*/, Window& window, PrepaintContext& /*cx*/) {
    if (!async_decode_) return;
    ImageCache* cache = window.image_cache();
    if (!cache) return;

    if (source_kind_ == SourceKind::EncodedBytes) {
        if (payload_elided_ && cache == pinned_cache_) {
            async_resolved_ = cache->find(key_);
            return;
        }
        async_resolved_ = cache->resolve_async_bytes(
            key_, bytes_, window.background_executor(), window.async_context(), fmt_);
    } else if (source_kind_ == SourceKind::FilePath) {
        async_resolved_ = cache->resolve_async_file(
            key_, window.background_executor(), window.async_context(), fmt_);
    }
}

void ImageElement::paint(Rect bounds, Scene& scene, PaintContext& cx) {
    if (bounds.empty() || opacity_ <= 0.0f) return;

    const Color eff_tint = tint_.mul_alpha(opacity_);
    const bool has_radii = (corners_.tl > 0.0f || corners_.tr > 0.0f ||
                            corners_.br > 0.0f || corners_.bl > 0.0f);

    if (use_checkerboard_) {
        QuadPrimitive bg_q{};
        bg_q.bounds = bounds;
        bg_q.background = bg_.mul_alpha(opacity_);
        bg_q.background_end = bg_end_.mul_alpha(opacity_);
        bg_q.gradient = GradientDirection::Checkerboard;
        bg_q.pattern_size = checker_cell_size_;
        bg_q.corner_radii = corners_;
        bg_q.snap_to_pixel = true;
        scene.paint_quad(bg_q);
    } else if (!bg_.is_transparent()) {
        QuadPrimitive bg_q{};
        bg_q.bounds = bounds;
        bg_q.background = bg_.mul_alpha(opacity_);
        bg_q.background_end = bg_q.background;
        bg_q.corner_radii = corners_;
        scene.paint_quad(bg_q);
    }

    TextureHandle tex{};
    int tex_w = raw_w_;
    int tex_h = raw_h_;
    ImageLoadState load_state = ImageLoadState::Empty;

    if (source_kind_ == SourceKind::ExternalTexture) {
        tex = external_tex_;
        load_state = tex.valid() ? ImageLoadState::Ready : ImageLoadState::Empty;
        if (tex_w <= 0) tex_w = std::max(1, static_cast<int>(std::lround(bounds.w)));
        if (tex_h <= 0) tex_h = std::max(1, static_cast<int>(std::lround(bounds.h)));
    } else if (cx.images) {
        ImageCacheView view{};
        if (source_kind_ == SourceKind::RawRgba8) {
            view = (payload_elided_ && cx.images == pinned_cache_)
                       ? cx.images->find(key_)
                       : cx.images->resolve_rgba8(key_, raw_w_, raw_h_, bytes_);
        } else if (async_decode_) {
            view = async_resolved_.ready() ? async_resolved_ : cx.images->find(key_);
            if (view.state == ImageLoadState::Empty) {
                view.state = ImageLoadState::Loading;
            }
        } else if (source_kind_ == SourceKind::EncodedBytes) {
            view = (payload_elided_ && cx.images == pinned_cache_)
                       ? cx.images->find(key_)
                       : cx.images->resolve_bytes(key_, bytes_, fmt_);
        } else if (source_kind_ == SourceKind::FilePath) {
            view = cx.images->resolve_file(key_, fmt_);
        }
        tex = view.texture;
        tex_w = view.width;
        tex_h = view.height;
        load_state = view.state;
    }

    if (load_state != ImageLoadState::Ready || !tex.valid() || tex_w <= 0 || tex_h <= 0) {
        if (!placeholder_bg_.is_transparent()) {
            QuadPrimitive ph{};
            ph.bounds = bounds;
            ph.background = placeholder_bg_.mul_alpha(opacity_);
            ph.background_end = ph.background;
            ph.corner_radii = corners_;
            scene.paint_quad(ph);
        }
    } else if (!eff_tint.is_transparent()) {
        const FittedImageQuad fitted = compute_object_fit(bounds, tex_w, tex_h, fit_, object_pos_);
        if (fitted.visible) {
            const bool need_clip = has_radii ||
                                   fitted.dest_bounds.x < bounds.x - 0.01f ||
                                   fitted.dest_bounds.y < bounds.y - 0.01f ||
                                   fitted.dest_bounds.right() > bounds.right() + 0.01f ||
                                   fitted.dest_bounds.bottom() > bounds.bottom() + 0.01f;
            if (need_clip) {
                scene.push_clip(bounds, corners_);
            }
            scene.paint_texture(fitted.dest_bounds, tex, fitted.uv_rect, nearest_, eff_tint);
            if (need_clip) {
                scene.pop_clip();
            }
        }
    }

    if (border_width_ > 0.0f && !border_color_.is_transparent()) {
        QuadPrimitive bq{};
        bq.bounds = bounds;
        bq.background = Color::transparent();
        bq.background_end = Color::transparent();
        bq.border_color = border_color_.mul_alpha(opacity_);
        bq.border_width = border_width_;
        bq.corner_radii = corners_;
        scene.paint_quad(bq);
    }
}

} // namespace prismaui
