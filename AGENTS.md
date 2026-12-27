# PrismaUI — Engineering Guidelines

## Mission & Scope
PrismaUI is a **C++17 low-level declarative UI engine and cross-platform abstraction layer** designed for high-refresh-rate desktop applications (e.g., digital painting tools) and embedded plugin UIs (e.g., VST3 audio plugins).

- **Core is primitives only**: `prismaui` provides declarative markup primitives (`div`, `canvas`, `text`, `icon`), Flexbox layout, an atomic single-pass `Scene`, a shared `GpuContext`, `ActionRegistry`, `GlyphCache`, `MsdfAtlas`, and OS abstractions (`PlatformWindow`, `FontRasterizer`).
- **No high-level widgets in core**: Do not add opinionated widgets (text inputs, scrollbars, context menus, sliders, checkboxes) into the core `prismaui` library. Expose the low-level primitives needed to build them cleanly in userland or examples.

## Hard Architectural Rules
1. **Zero global state / zero singletons**: Every surface (`UiSurface`), renderer, glyph cache, transition store, and action registry must be instance-owned so 20+ independent instances (e.g., VST3 plugins in a DAW) can coexist in one process without interfering.
2. **Strict platform isolation**: No `#ifdef _WIN32`, `<windows.h>`, Cocoa, or Wayland/X11 code in `include/prismaui/` or `src/ui/`, `src/layout/`, `src/text/`, `src/input/`. All OS-specific implementations live strictly inside `src/platform/` and `src/gfx/` behind abstract interfaces (`PlatformWindow`, `Renderer`, `FontRasterizer`).
3. **Single-pass atomic rendering (no child HWNDs for canvas/popups)**: Custom canvases embed via `canvas(prepaint, paint)` using the lent `GpuContext` inside the same atomic frame pass. Z-order is strictly determined by the element tree.
4. **D3D11 Feature Level 10_0+ compatibility**: Always use classic per-instance Vertex Buffers (`D3D11_INPUT_PER_INSTANCE_DATA`, `vs_4_0`). Never require `StructuredBuffer` in Vertex Shaders.
5. **Text & Icons**:
   - Small UI text uses `FontRasterizer` (DirectWrite on Windows) + `GlyphCache` rasterized at exact physical DPI pixels (`size_px * dpi_scale`) with physical pixel-snapping.
   - Icons use `MsdfAtlas` consuming **pre-baked** RGBA8 textures + UV tables (median-of-3 fragment shader). Never link `msdfgen` into runtime binaries or VST3 DLLs.
6. **Semantic theming**: Keep `Theme` semantic (`bg_surface`, `bg_panel`, `border`, `accent`, `text`, etc.). Never add fixed color palettes to core headers.
7. **Idle sleep & input coalescing**: Never call `render_frame()` / `Present()` synchronously inside OS message pumping (`WM_MOUSEMOVE`). Coalesce input, render one atomic frame per refresh, and sleep at 0% CPU/GPU (`wait_events()`) when idle.
8. **Clean naming**: Keep comments, identifiers, and tests focused strictly on PrismaUI's own architecture without referencing external UI frameworks by name.

## Build & Test Commands (Windows / MSVC)
```powershell
cmake -S C:\projects\PrismaUI -B C:\projects\PrismaUI\build
cmake --build C:\projects\PrismaUI\build --config Release
C:\projects\PrismaUI\build\Release\prismaui_tests.exe
```
All changes must compile with `/W4` (zero warnings) and pass 100% of `prismaui_tests.exe`.
