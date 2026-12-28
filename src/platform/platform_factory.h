#pragma once

#include <memory>
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/platform/platform_window.h"
#include "prismaui/text/font_rasterizer.h"
#include "prismaui/ui/app.h"
#include "../gfx/renderer.h"

namespace prismaui {

// Internal cross-platform factory hooks implemented per OS in `src/platform/*_platform.cpp`.
// Keeps `src/ui/app.cpp` free of OS-specific headers and preprocessor conditionals.
std::unique_ptr<PlatformWindow> create_platform_window();
std::unique_ptr<Renderer> create_platform_renderer(PlatformWindow& window,
                                                   PreferredBackend preferred,
                                                   std::shared_ptr<SharedGpuDevice> shared_device = nullptr);
std::unique_ptr<FontRasterizer> create_platform_font_rasterizer();

} // namespace prismaui
