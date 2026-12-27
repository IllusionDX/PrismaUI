#pragma once

#include <memory>
#include "prismaui/platform/platform_window.h"
#include "prismaui/text/font_rasterizer.h"
#include "prismaui/ui/app.h"
#include "../gfx/renderer.h"

namespace pui {

/// Internal cross-platform factory hooks (implemented per OS in `src/platform/*_platform.cpp`).
/// Keeps `src/ui/app.cpp` completely free of OS-specific headers and `#ifdef`s.
std::unique_ptr<PlatformWindow> create_platform_window();
std::unique_ptr<Renderer> create_platform_renderer(PlatformWindow& window, PreferredBackend preferred);
std::unique_ptr<FontRasterizer> create_platform_font_rasterizer();

} // namespace pui
