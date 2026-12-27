# PrismaUI — Architecture & Design

## Overview
PrismaUI is a standalone C++17 declarative UI engine with zero external third-party dependencies. It combines a fluent C++17 element tree, a 2-pass Flexbox engine, a single-pass atomic renderer with a shared `GpuContext`, and clean cross-platform OS abstractions.

## Layer Architecture
```
+-------------------------------------------------------------------+
|  User Application / Plugin (Studio Editor, VST3, Custom Widgets)  |
+-------------------------------------------------------------------+
|  Declarative Primitives (include/prismaui/ui/)                    |
|  div()  |  canvas(prepaint, paint)  |  text()  |  icon()  | View  |
+-------------------------------------------------------------------+
|  Core Engine (100% OS-agnostic)                                   |
|  Flexbox (2-pass) | Scene | GlyphCache | MsdfAtlas | Actions      |
|  HitboxRegistry   | TransitionStore    | Theme     | UiSurface    |
+-------------------------------------------------------------------+
|  Platform & Graphics Abstractions                                 |
|  PlatformWindow              | Renderer + GpuContext               | FontRasterizer                |
|  [Win32 / Cocoa / X11 /      | [D3D11 / Metal / GL3 / WebGPU /     | [DirectWrite / CoreText /     |
|   Wayland / Wasm]            |  WebGL2 / Software CPU]             |  FreeType / Wasm Canvas2D]    |
+-------------------------------------------------------------------+
```

## Atomic Frame Pipeline
1. **Build**: `RenderRootFn` / `View::render(Window&)` builds the declarative element tree.
2. **Layout**: 2-pass Flexbox (`measure_pass` + `arrange_pass`) computes `Rect` bounds, `content_height`, and out-of-flow `absolute` clamped rects.
3. **Prepaint**: Walks tree with nested `clip_rect` and `scroll_offset`, registering Z-ordered `Hitbox`es (cursor, roles, focusable stops, mouse/wheel/key/text/dismiss handlers).
4. **Paint**: Walks tree emitting atomic `SceneCommand`s (`Quad`, `Shadow`, `TextureQuad`, `MsdfIcon`, `Line`, `CpuFramebuffer`, `CustomGpuDraw`) with nested `push_clip`/`pop_clip`.
5. **Render & Present**: Single-pass D3D11 (instanced FL10+ Vertex Buffers, SDF rounded rects with 4 independent radii, analytical drop shadows, IGN micro-dithered gradients, median-of-3 MSDF icons) or Software CPU backend.
6. **Idle Sleep**: When no transitions or pending redraws exist, the loop sleeps via `PlatformWindow::wait_events()` at 0% CPU/GPU.

## Current Roadmap

### Priority 1 — Instanced Batching for Text & MSDF Icons (D3D11)
- [x] Batch contiguous `TextureQuad` commands (same SRV, sampler, scissor) into a single `DrawInstanced` call via classic FL10+ per-instance Vertex Buffer.
- [x] Batch contiguous `MsdfIcon` commands (same SRV, scissor) into a single `DrawInstanced` call.

### Priority 2 — Cross-Platform `PlatformWindow` / `Window` Completions
- [x] Thread-safe `post_to_ui(fn)` + `PlatformWindow::wake_event_loop()` for audio/worker threads.
- [x] OS Drag & Drop (`on_file_drop(std::vector<std::string>)`) behind `PlatformWindow`.
- [x] Native file dialogs (`open_file_dialog`, `save_file_dialog`) behind `PlatformWindow`.

### Priority 3 — Multi-Window `App` & Low-Level Text Primitives
- [x] `App` event loop managing N `UiSurface` instances concurrently with shared idle sleep.
- [x] `TextLayout::hit_test_x(float x)` (byte offset mapping per glyph for userland text editors).
- [x] `GlyphCache::layout_text_wrapped(...)` & `layout_text_elided(...)` + DirectWrite font fallback chain.

### Priority 4 — Visual & Native Behavior Polish
- [x] Premultiplied alpha pipeline in D3D11, OpenGL 3.0+, and Software backends (eliminates dark edge halos).
- [x] Rounded SDF clipping (`Scene::push_clip(Rect, Corners)`) across D3D11, OpenGL 3.0+, and Software backends.
- [x] Dynamic per-monitor DPI cache invalidation (`WM_DPICHANGED`), keyboard-only `:focus-visible`, and capture-locked native cursors.
- [x] SSE2 SIMD span rasterizer + automatic dirty-rect partial present (Win32 GDI `BitBlt`, X11 `XPutImage`, Wayland `wl_shm`).

### Priority 5 — Cross-Platform Linux & OpenGL 3.0/3.1 Backends
- [x] Windows WGL OpenGL 3.0/3.1 backend (`GL3Backend`) + shared GLSL 1.30 shaders (`src/gfx/gl3_shaders.h`).
- [x] Linux X11 windowing (`X11Window`) with standalone + embedded VST3 child window support, wakeup `pipe()` idle sleep, DPI, cursors, clipboard, and dialogs.
- [x] Linux Wayland windowing (`WaylandWindow`) with `xdg_wm_base`, `wl_seat` pointer/keyboard, `wl_subsurface`, `wl_shm` partial damage blit, and `wl_egl_window`.
- [x] Linux FreeType2 + Fontconfig rasterizer (`FreeTypeFontRasterizer`) with per-instance `FT_Library`/`FcConfig` and missing-glyph fallback chain.
- [x] Linux OpenGL 3.0/3.1 backend (`GL3LinuxBackend`) supporting GLX on X11 and EGL on Wayland, plus runtime `WAYLAND_DISPLAY` -> X11 selection in `linux_platform.cpp`.

### Priority 6 — Unified Stylus/Pointer Input & Recoverable Error Handling
- [x] Unified `PointerEvent` (`Mouse`/`Pen`/`Eraser`/`Touch`, `pressure`, `tilt_x`, `tilt_y`, `twist`, `timestamp_us`, and chronological `coalesced` high-frequency sample batches) exposed via `div().on_pointer(...)`.
- [x] Native Windows Ink (`WM_POINTER` + `GetPointerPenInfoHistory`) + dynamic opt-in WinTab (`LoadLibraryW("wintab32.dll")` when `WindowOptions::enable_wintab = true`) with automatic synthetic mouse suppression.
- [x] Linux X11 XInput2 (`libXi`) stylus/eraser/touch support (`pressure`, `tilt_x`, `tilt_y`, `twist`, hot-plug via `XI_HierarchyChanged`, zero duplicate core mouse events).
- [x] Recoverable `Status` + per-instance `LogCallback` (no C++ exceptions, no global crash handlers in core) with automatic `DeviceLost` fallback from D3D11 to Software GDI.

### Priority 7 — WebAssembly (Emscripten) with WebGPU & WebGL2
- [x] `WasmWindow` (`<canvas>` mount, `requestAnimationFrame` via `PlatformWindow::run_custom_loop`, DPR scaling, mouse/wheel/touch/keyboard, Canvas2D dirty-rect fallback).
- [x] `WasmFontRasterizer` (offscreen Canvas2D native browser font rasterizer with zero bundled font binaries).
- [x] `WebGL2Backend` (GLSL ES 3.00) and `WebGPUBackend` (WGSL) with full SDF/MSDF/premultiplied-alpha parity and `WebGPU -> WebGL2 -> Software` automatic fallback in `wasm_platform.cpp`.

### Priority 8 — Native macOS (Cocoa + CoreText + Metal)
- [x] `CocoaWindow` (`NSWindow` + `PrismaNSView` standalone & embedded DAW `NSView*` for VST3/AU, Retina `backingScaleFactor`, `NSEventSubtypeTabletPoint` pressure/tilt/eraser, Drag & Drop, `NSPasteboard`, `NSOpenPanel`/`NSSavePanel`, `CGImage` software present).
- [x] `CoreTextFontRasterizer` (per-instance `CTFontRef` cache, native SF Pro system UI mapping, `CTFontCreateForString` fallback chain, exact physical Retina glyph rasterization).
- [x] `MetalBackend` (MSL shaders compiled at runtime, 4-corner SDF quads/shadows, IGN micro-dither, MSDF median-of-3, premultiplied alpha, rounded SDF clipping, `Metal -> Software` fallback in `macos_platform.mm`).
