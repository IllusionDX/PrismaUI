#ifdef _WIN32

#include "platform_factory.h"

#include <windows.h>
#include "../gfx/d3d11_backend.h"
#include "../gfx/gl3_backend.h"
#include "../gfx/software_backend.h"
#include "../gfx/vulkan_backend.h"
#include "dwrite_rasterizer.h"
#include "win32_window.h"

namespace prismaui {

std::unique_ptr<PlatformWindow> create_platform_window() {
    return std::make_unique<Win32Window>();
}

std::unique_ptr<Renderer> create_platform_renderer(PlatformWindow& window,
                                                   PreferredBackend preferred,
                                                   std::shared_ptr<SharedGpuDevice> shared_device) {
    HWND hwnd = static_cast<HWND>(window.native_handle());
    HINSTANCE hwnd_hinst = hwnd
        ? reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE))
        : nullptr;
    if (!hwnd_hinst) hwnd_hinst = GetModuleHandleW(nullptr);
    if (shared_device && preferred == PreferredBackend::Auto) {
        if (shared_device->backend_kind() == GpuBackendKind::Vulkan) preferred = PreferredBackend::Vulkan;
        else if (shared_device->backend_kind() == GpuBackendKind::D3D11) preferred = PreferredBackend::D3D11;
        else if (shared_device->backend_kind() == GpuBackendKind::Software) preferred = PreferredBackend::Software;
    }

    if (preferred == PreferredBackend::Vulkan) {
        auto vk = std::make_unique<VulkanBackend>();
        if (vk->initialize_win32(hwnd_hinst, hwnd,
                                 window.phys_width(), window.phys_height(), shared_device)) {
            return vk;
        }
    }
    if (preferred == PreferredBackend::OpenGL3) {
        auto gl3 = std::make_unique<GL3Backend>();
        if (gl3->initialize(hwnd, window.phys_width(), window.phys_height())) {
            return gl3;
        }
    }
    if (preferred == PreferredBackend::Auto || preferred == PreferredBackend::D3D11 || preferred == PreferredBackend::Vulkan) {
        auto d3d = std::make_unique<D3D11Backend>();
        if (d3d->initialize(hwnd, window.phys_width(), window.phys_height(), shared_device)) {
            return d3d;
        }
        if (preferred == PreferredBackend::Auto) {
            auto vk = std::make_unique<VulkanBackend>();
            if (vk->initialize_win32(hwnd_hinst, hwnd,
                                     window.phys_width(), window.phys_height(), shared_device)) {
                return vk;
            }
            auto gl3 = std::make_unique<GL3Backend>();
            if (gl3->initialize(hwnd, window.phys_width(), window.phys_height())) {
                return gl3;
            }
        }
    }
    auto soft = std::make_unique<SoftwareBackend>(hwnd, nullptr, nullptr, std::move(shared_device));
    soft->resize(window.phys_width(), window.phys_height());
    return soft;
}

std::unique_ptr<FontRasterizer> create_platform_font_rasterizer() {
    return std::make_unique<DWriteFontRasterizer>();
}

} // namespace prismaui

#endif // _WIN32
