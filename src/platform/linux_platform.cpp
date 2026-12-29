#ifdef __linux__

#include "platform_factory.h"

#include <cstdlib>
#include <cstring>

#include "../gfx/software_backend.h"
#include "../gfx/vulkan_backend.h"
#if defined(PRISMAUI_HAS_GLX) || defined(PRISMAUI_HAS_EGL)
#include "../gfx/gl3_linux_backend.h"
#endif
#ifdef PRISMAUI_HAS_X11
#include "x11_window.h"
#endif
#ifdef PRISMAUI_HAS_WAYLAND
#include "wayland_window.h"
#endif
#ifdef PRISMAUI_HAS_FREETYPE
#include "freetype_rasterizer.h"
#endif

namespace prismaui {

namespace {

class NullFontRasterizer final : public FontRasterizer {
public:
    FontMetrics measure_font(const FontKey& font, float) override {
        return {font.size_px * 0.8f, font.size_px * 0.25f, font.size_px * 1.35f};
    }
    RasterizedGlyph rasterize_glyph(const FontKey& font, uint32_t, float) override {
        RasterizedGlyph g{};
        g.metrics.advance_x = font.size_px * 0.5f;
        return g;
    }
};

} // namespace

std::unique_ptr<PlatformWindow> create_platform_window() {
    const char* force_backend = std::getenv("PRISMAUI_LINUX_BACKEND");
    const char* wl_display = std::getenv("WAYLAND_DISPLAY");
    const bool prefer_wayland =
        (force_backend && std::strcmp(force_backend, "wayland") == 0) ||
        (!force_backend && wl_display && wl_display[0] != '\0');

#if defined(PRISMAUI_HAS_WAYLAND) && defined(PRISMAUI_HAS_WAYLAND_XDG)
    if (prefer_wayland) {
        return std::make_unique<WaylandWindow>();
    }
#else
    (void)prefer_wayland;
#endif

#ifdef PRISMAUI_HAS_X11
    return std::make_unique<X11Window>();
#elif defined(PRISMAUI_HAS_WAYLAND)
    return std::make_unique<WaylandWindow>();
#else
    return nullptr;
#endif
}

std::unique_ptr<Renderer> create_platform_renderer(PlatformWindow& window,
                                                   PreferredBackend preferred,
                                                   std::shared_ptr<SharedGpuDevice> shared_device) {
    if (shared_device && preferred == PreferredBackend::Auto) {
        if (shared_device->backend_kind() == GpuBackendKind::Vulkan) preferred = PreferredBackend::Vulkan;
        else if (shared_device->backend_kind() == GpuBackendKind::Software) preferred = PreferredBackend::Software;
    }
#ifdef PRISMAUI_HAS_WAYLAND
    if (auto* wl = dynamic_cast<WaylandWindow*>(&window)) {
        if (preferred == PreferredBackend::Vulkan || preferred == PreferredBackend::Auto) {
            auto vk = std::make_unique<VulkanBackend>();
            if (vk->initialize_wayland(wl->wl_display_handle(), wl->wl_surface_handle(),
                                       wl->phys_width(), wl->phys_height(), shared_device)) {
                return vk;
            }
        }
#ifdef PRISMAUI_HAS_EGL
        if (preferred != PreferredBackend::Software) {
            if (auto* egl_win = wl->ensure_egl_window()) {
                auto gl3 = std::make_unique<GL3LinuxBackend>();
                if (gl3->initialize_wayland(wl->wl_display_handle(), egl_win,
                                            wl->phys_width(), wl->phys_height())) {
                    return gl3;
                }
                wl->destroy_egl_window();
            }
        }
#endif
        auto soft = std::make_unique<SoftwareBackend>(
            nullptr, nullptr,
            [wl](const uint32_t* pixels, int w, int h, int dx, int dy, int dw, int dh) {
                wl->present_shm_bgra8(pixels, w, h, dx, dy, dw, dh);
            },
            shared_device);
        soft->resize(wl->phys_width(), wl->phys_height());
        return soft;
    }
#endif

#ifdef PRISMAUI_HAS_X11
    if (auto* x11 = dynamic_cast<X11Window*>(&window)) {
        if (preferred == PreferredBackend::Vulkan || preferred == PreferredBackend::Auto) {
            auto vk = std::make_unique<VulkanBackend>();
            if (vk->initialize_x11(x11->x11_display(), x11->x11_window(),
                                   x11->phys_width(), x11->phys_height(), shared_device)) {
                return vk;
            }
        }
#ifdef PRISMAUI_HAS_GLX
        if (preferred != PreferredBackend::Software) {
            auto gl3 = std::make_unique<GL3LinuxBackend>();
            if (gl3->initialize_x11(x11->x11_display(), x11->x11_window(),
                                    x11->phys_width(), x11->phys_height())) {
                return gl3;
            }
        }
#endif
        auto soft = std::make_unique<SoftwareBackend>(
            reinterpret_cast<void*>(static_cast<uintptr_t>(x11->x11_window())),
            x11->x11_display(), nullptr, shared_device);
        soft->resize(x11->phys_width(), x11->phys_height());
        return soft;
    }
#endif

    (void)preferred;
    auto soft = std::make_unique<SoftwareBackend>(window.native_handle(), nullptr, nullptr, std::move(shared_device));
    soft->resize(window.phys_width(), window.phys_height());
    return soft;
}

std::unique_ptr<FontRasterizer> create_platform_font_rasterizer() {
#ifdef PRISMAUI_HAS_FREETYPE
    return std::make_unique<FreeTypeFontRasterizer>();
#else
    return std::make_unique<NullFontRasterizer>();
#endif
}

} // namespace prismaui

#endif // __linux__
