# PrismaUI

[![CI](https://github.com/IllusionDX/PrismaUI/actions/workflows/ci.yml/badge.svg)](https://github.com/IllusionDX/PrismaUI/actions/workflows/ci.yml)

A lightweight, retained declarative **ISO C++20** UI engine designed for high-refresh-rate creative tools, 3D/2D GPU viewports, and embedded audio plugins (VST3 / AU).

## Key Features

- **Retained Declarative C++20 Tree & Async Executors:** Pure C++20 API (`div()`, `canvas()`, `text()`, `styled_text()`, `interactive_text()`, `icon()`, `svg()`, `lottie()`, `virtual_list()`, `deferred()`) with `RetainedView` subtree memoization, `StateStore` with automatic GC, `EntityStore` (`Entity<T>`, `WeakEntity<T>`, RAII `Subscription`, typed `EventEmitter`), priority-scheduled `BackgroundExecutor`, `DedicatedExecutor`, `ForegroundExecutor`, `AsyncWindowContext`, RAII cancellable `Task<T>` / `FallibleTask<T>`, destructor-safe `FrameArena`, and zero global singletons.
- **Rich Typography, Glyph Hit-Testing & Native IME Protocol:** Multi-span `StyledText` and `InteractiveText` (mixed font sizes/weights, per-span foreground/background highlights, underlines, clickable links, and hover tracking), grapheme- and ligature-aware `TextLayout::character_index_for_point` / `bounds_for_range`, and bidirectional `TextInputHandler` (`NSTextInputClient` on macOS, Win32 IMM32 `IMR_QUERYCHARPOSITION` / `IMR_RECONVERTSTRING`, and X11/Wayland preedit).
- **Complete Layout & Input Primitives:** Two-pass Flexbox (`wrap`, `basis`, `%`, `aspect_ratio`, 2D scroll), `VirtualList`, viewport-clamped portals, internal & outbound OS file Drag & Drop (`CF_HDROP`, `NSDraggingSession`, `XdndSelection`), `FocusHandle` with explicit `tab_index` ordering, Capture/Bubble event dispatch, multi-chord `ActionRegistry` with boolean `ContextPredicate` expressions & `unbind`, and unified `PointerEvent` with coalesced high-frequency stylus/tablet samples (`WM_POINTER`, opt-in dynamic WinTab, XInput2, Cocoa tablet events).
- **Zero-Copy GPU Canvas & Shared Multi-Window Device:** Shared `GpuContext` with `RGBA16F` / `RGBA8` / `BGRA8` textures & render targets, `enqueue_gpu_pre_pass` GPU callbacks before the swapchain render pass, `import_native_texture`, `SharedGpuDevice` across floating OS windows, and optional `native_viewport_host`.
- **Multi-Backend Atomic Rendering:**
  | Platform | Windowing | Graphics Backends | Text & Vectors |
  | --- | --- | --- | --- |
  | **Windows** | Win32 (CSD + Aero Snap / Win11 Snap Layouts) | D3D11 (FL 10_0+), Vulkan 1.1, OpenGL 3.0+, Software SSE2 (GDI) | DirectWrite + IMM32, `PathBuilder`, MSDF, ThorVG (SVG/Lottie) |
  | **macOS** | Cocoa (`NSWindow` / `NSView`, `NSMenu`) | Metal, Software (`CGImage`) | CoreText + `NSTextInputClient`, `PathBuilder`, MSDF, ThorVG |
  | **Linux** | X11 (XI2, XDND) & Wayland (`xdg-shell`) | Vulkan 1.1, OpenGL 3.0+ (GLX/EGL), Software (`XPutImage` / `wl_shm`) | FreeType2 + Fontconfig + HarfBuzz, `PathBuilder`, MSDF, ThorVG |
  | **WebAssembly** | Emscripten (`<canvas>`, `requestAnimationFrame`) | WebGPU, WebGL 2.0, Software (Canvas 2D) | Offscreen Canvas 2D, `PathBuilder`, MSDF, ThorVG |
- **Desktop OS Integration:** Custom client-side titlebars, close veto (`on_close_requested`), window focus tracking, event-loop timers (`set_timeout` / `set_interval` at 0% idle CPU), image & text clipboard, native file/folder dialogs, and `DeviceLost` recovery.

## Quick Example

```cpp
#include "prismaui/prismaui.h"

using namespace prismaui;
using namespace prismaui::literals;

int main() {
    WindowOptions opts{};
    opts.title = "PrismaUI App";
    opts.width = 1280;
    opts.height = 760;
    opts.decorations = WindowDecorations::ClientSide;

    return run_app(opts, [](Window& win) -> ElementPtr {
        auto& count = win.use_state_here<int>(0);
        const Theme theme = Theme::dark();

        return div().flex().flex_col().size_full().bg(theme.bg_surface)
            .items_center().justify_center().gap_3()
            .child(text("Count: " + std::to_string(count)).size(18).bold().color(theme.text))
            .child(
                div().id("inc-btn").px_4().py_2().rounded_md().cursor_pointer()
                    .bg(theme.accent).hover_bg(rgb(0x60A5FA)).transition_fast()
                    .on_click([&](ClickEvent&, Window& w) { ++count; w.notify(); })
                    .child(text("Increment").size(13).color(rgb(0xFFFFFF)))
            )
            .into_any();
    });
}
```

## Building

ThorVG v1.1.4 (SVG + Lottie) is fetched automatically via [CPM.cmake](cmake/CPM.cmake) (disable with `-DPRISMAUI_ENABLE_THORVG=OFF`).

```bash
# Configure & build (Windows / Linux / macOS)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release

# Run automated test suite (32 suites)
ctest --test-dir build -C Release --output-on-failure
```

### WebAssembly (Emscripten)

```bash
emcmake cmake -S . -B build-wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm
```

## Architecture

See [docs/DESIGN.md](docs/DESIGN.md) for the full architecture overview and design invariants.

## License

[MIT](LICENSE)
