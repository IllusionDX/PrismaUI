#ifdef __EMSCRIPTEN__

#include "platform_factory.h"

#include "../gfx/software_backend.h"
#include "../gfx/webgl2_backend.h"
#ifdef PRISMAUI_HAS_WEBGPU
#include "../gfx/webgpu_backend.h"
#endif
#include "wasm_font_rasterizer.h"
#include "wasm_window.h"

namespace prismaui {

std::unique_ptr<PlatformWindow> create_platform_window() {
    return std::make_unique<WasmWindow>();
}

std::unique_ptr<Renderer> create_platform_renderer(PlatformWindow& window,
                                                   PreferredBackend preferred,
                                                   std::shared_ptr<SharedGpuDevice> shared_device) {
    auto* ww = dynamic_cast<WasmWindow*>(&window);
    std::string selector = ww ? ww->canvas_selector() : "#canvas";

#ifdef PRISMAUI_HAS_WEBGPU
    if (preferred == PreferredBackend::WebGPU || preferred == PreferredBackend::Auto) {
        auto wgpu = std::make_unique<WebGPUBackend>();
        if (wgpu->initialize(selector, window.phys_width(), window.phys_height())) {
            return wgpu;
        }
    }
#endif

    if (preferred == PreferredBackend::WebGL2 || preferred == PreferredBackend::OpenGL3 ||
        preferred == PreferredBackend::Auto || preferred == PreferredBackend::WebGPU) {
        auto gl2 = std::make_unique<WebGL2Backend>();
        if (gl2->initialize(selector, window.phys_width(), window.phys_height())) {
            return gl2;
        }
    }

    auto soft = std::make_unique<SoftwareBackend>(
        nullptr, nullptr,
        [ww](const uint32_t* pixels, int w, int h, int dx, int dy, int dw, int dh) {
            if (ww) ww->present_canvas2d_bgra8(pixels, w, h, dx, dy, dw, dh);
        },
        std::move(shared_device));
    soft->resize(window.phys_width(), window.phys_height());
    return soft;
}

std::unique_ptr<FontRasterizer> create_platform_font_rasterizer() {
    return std::make_unique<WasmFontRasterizer>();
}

} // namespace prismaui

#endif // __EMSCRIPTEN__
