#pragma once

#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>
#include "prismaui/input/events.h"
#include "prismaui/ui/element.h"

namespace prismaui {

using NativeViewportCallback = std::function<void(void* native_surface_handle, Rect bounds_dip, float dpi_scale)>;

// Escape-hatch element hosting an OS child surface (`HWND` on Win32, child `Window` on X11,
// `wl_subsurface` on Wayland) positioned and sized automatically by Flexbox.
// Intended exclusively for external engines or video/3D presenters that manage their own dedicated
// swapchain and present cadence independently from PrismaUI's single-pass atomic renderer.
class NativeViewportElement : public Element {
public:
    explicit NativeViewportElement(uint64_t stable_id) : id_(stable_id) {
        style_.width = Length::percent(100.0f);
        style_.height = Length::percent(100.0f);
    }
    explicit NativeViewportElement(std::string_view stable_name) : NativeViewportElement(element_id(stable_name)) {}

    NativeViewportElement(NativeViewportElement&&) noexcept = default;
    NativeViewportElement& operator=(NativeViewportElement&&) noexcept = default;

#define PUI_NVPORT_METHOD(name, params, ...) \
    NativeViewportElement&  name params &  { __VA_ARGS__ return *this; } \
    NativeViewportElement&& name params && { __VA_ARGS__ return std::move(*this); }

    PUI_NVPORT_METHOD(flex_1, (), { style_.flex_grow = 1.0f; style_.flex_shrink = 1.0f; })
    PUI_NVPORT_METHOD(flex_grow, (float v = 1.0f), { style_.flex_grow = v; })
    PUI_NVPORT_METHOD(flex_shrink, (float v = 1.0f), { style_.flex_shrink = v; })
    PUI_NVPORT_METHOD(w, (float px_val), { style_.width = Length::px(px_val); })
    PUI_NVPORT_METHOD(h, (float px_val), { style_.height = Length::px(px_val); })
    PUI_NVPORT_METHOD(w_full, (), { style_.width = Length::percent(100.0f); })
    PUI_NVPORT_METHOD(h_full, (), { style_.height = Length::percent(100.0f); })
    PUI_NVPORT_METHOD(size_full, (), { style_.width = Length::percent(100.0f); style_.height = Length::percent(100.0f); })
    PUI_NVPORT_METHOD(min_w, (float px_val), { style_.min_width = px_val; })
    PUI_NVPORT_METHOD(min_h, (float px_val), { style_.min_height = px_val; })
    PUI_NVPORT_METHOD(on_surface_sync, (NativeViewportCallback cb), { on_sync_ = std::move(cb); })

#undef PUI_NVPORT_METHOD

    ElementPtr into_any() && {
        return make_heap_element<NativeViewportElement>(std::move(*this));
    }

    LayoutNodeId request_layout(LayoutNodeId parent, LayoutContext& cx) override {
        layout_id_ = cx.tree.add_node(style_, parent);
        return layout_id_;
    }

    void prepaint(Rect bounds, Window& window, PrepaintContext& cx) override;

    void paint(Rect /*bounds*/, Scene& /*scene*/, PaintContext& /*cx*/) override {
        // Presentation is owned by the external swapchain bound to the child surface handle.
    }

private:
    uint64_t id_ = 0;
    FlexStyle style_{};
    LayoutNodeId layout_id_ = kInvalidLayoutNode;
    NativeViewportCallback on_sync_;
};

inline NativeViewportElement native_viewport_host(uint64_t stable_id, NativeViewportCallback on_sync = {}) {
    return NativeViewportElement(stable_id).on_surface_sync(std::move(on_sync));
}

inline NativeViewportElement native_viewport_host(std::string_view stable_name, NativeViewportCallback on_sync = {}) {
    return NativeViewportElement(stable_name).on_surface_sync(std::move(on_sync));
}

} // namespace prismaui
