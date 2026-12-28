#if defined(__APPLE__)

#include "platform_factory.h"

#include "../gfx/metal_backend.h"
#include "../gfx/software_backend.h"
#include "cocoa_window.h"
#include "coretext_rasterizer.h"

namespace prismaui {

std::unique_ptr<PlatformWindow> create_platform_window() {
    return std::make_unique<CocoaWindow>();
}

std::unique_ptr<Renderer> create_platform_renderer(PlatformWindow& window,
                                                   PreferredBackend preferred,
                                                   std::shared_ptr<SharedGpuDevice> shared_device) {
    auto* cw = dynamic_cast<CocoaWindow*>(&window);
    if (cw && (preferred == PreferredBackend::Auto || preferred == PreferredBackend::Metal)) {
        auto mtl = std::make_unique<MetalBackend>();
        if (mtl->initialize(cw->metal_layer(), cw->phys_width(), cw->phys_height())) {
            return mtl;
        }
    }

    auto soft = std::make_unique<SoftwareBackend>(
        nullptr, nullptr,
        [cw](const uint32_t* pixels, int w, int h, int, int, int, int) {
            if (cw) cw->present_cgimage_bgra8(pixels, w, h);
        },
        std::move(shared_device));
    soft->resize(window.phys_width(), window.phys_height());
    return soft;
}

std::unique_ptr<FontRasterizer> create_platform_font_rasterizer() {
    return std::make_unique<CoreTextFontRasterizer>();
}

} // namespace prismaui

#endif // __APPLE__
