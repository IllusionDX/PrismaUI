# Changelog

All notable changes to PrismaUI are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.2] - 2026-12-28

### Added
- **2D CSS Grid Layout (`LayoutTree`, `Div`, `ImageElement`)**: Added `DisplayMode::Grid`, `GridAutoFlow` (`Row`, `Column`, `RowDense`, `ColumnDense`), `GridTrackSize` (`Auto`, `Px`, `Percent`, `Rem`, `Fr`, `MinContent`, `MaxContent`, `MinMax`), `_fr` literal, `repeat_tracks`, explicit 0-based track placement and multi-track spans (`col_span`, `row_span`), sparse cursor and dense hole-backfilling auto-placement, multi-span intrinsic track distribution, iterative `fr` freeze sizing, wrapped-child re-measurement, and track/cell alignment (`justify_content`, `align_content`, `justify_items`, `justify_self`, `align_items`, `align_self`).
- **Dynamic `rem` Units**: Added `LengthKind::Rem`, `_rem` literal, `WindowOptions::root_font_size`, `Window::set_root_font_size` (with automatic `RetainedView` invalidation), and `*_rem` builders across `Div`, `TextElement`, and `ImageElement`.
- **Instance-Scoped `group` & `group_hover`**: Added structural `parent_id` hover ancestry tracking in `HitboxRegistry` (preserving group hover over interactive child controls while respecting `HitboxBehavior::BlockMouse` modal occlusion), nested and sibling-isolated `group_stack` propagation across `Div`, `Portal`, `VirtualList`, and `RetainedView`, and `group_hover*` builders on `Div` and `TextElement`.
- **Procedural Checkerboard Primitive**: Added allocation-free procedural checkerboard rendering (`GradientDirection::Checkerboard`, `Scene::paint_checkerboard`, `Div::checkerboard`, `ImageElement::checkerboard`) across `SoftwareBackend` (`Scalar`, `AVX2`, `ARM NEON`), Vulkan 1.1 SPIR-V, Direct3D 11, Metal, OpenGL 3.x, WebGL 2.0, and WebGPU.
- **Raster `img()` Element, PNG/JPEG/WebP Codecs & Bounded LRU `ImageCache`**: Added magic-byte format detection, `probe_image_header`, straight-`RGBA8` decoding for PNG, JPEG, and WebP, byte-budgeted `O(1)` LRU `ImageCache` with GPU device-epoch invalidation and non-blocking async decode (`BackgroundExecutor` + `AsyncWindowContext`), and `ImageElement` supporting all five `ObjectFit` modes (`Fill`, `Contain`, `Cover`, `ScaleDown`, `None`), intrinsic aspect-ratio sizing, and rounded SDF clipping.
- **Analytical `SpringAnimation` & `CubicBezier` Easing**: Added closed-form damped harmonic oscillator evaluation (`SpringAnimation` across underdamped, critically damped, and overdamped regimes) and Newton-Raphson / bisection `CubicBezier` / `EasingCurve` timing functions.
- **AVX2 & ARM NEON SIMD `SoftwareBackend`**: Added runtime-dispatched x86_64 AVX2 (8 pixels/iteration with `CPUID` + `XGETBV` OSXSAVE verification) and AArch64 NEON (4 pixels/iteration) rasterization kernels (`fill_span`, `blend_solid_span`, `gradient_span`, `checkerboard_span`, `sdf_quad_span`, nearest/bilinear `blit_rgba_span`, `glyph_a8_span`, `glyph_lcd_span`) verified bit-exact against scalar execution.
- **Async Executors, Cancellable `Task<T>` & Reactive Entity Primitives**: Added exception-free `StatusOr<T>`, `WeakEntity<T>`, RAII `Subscription` / `SubscriptionGroup` (with automatic view-scoped cleanup on `RetainedView`), typed `EventEmitter`, `CancelToken`, RAII `Task<T>` / `FallibleTask<T>` with `.then_on_window(...)`, priority-scheduled `BackgroundExecutor`, FIFO `DedicatedExecutor`, `ForegroundExecutor`, and `AsyncWindowContext`.
- **Multi-Span Typography & Bidirectional IME Protocol**: Added grapheme- and ligature-aware `TextLayout::character_index_for_point` / `bounds_for_range`, multi-span `StyledText` and `InteractiveText` (mixed font metrics, foreground/background highlights, underlines, clickable links, hover tracking), and `TextInputHandler` (`NSTextInputClient` on macOS, Win32 IMM32 `IMR_QUERYCHARPOSITION` / `IMR_RECONVERTSTRING`, X11/Wayland preedit).
- **Multi-Chord Keymaps, Context Predicates, `tab_index` & Outbound OS File Drag**: Added multi-stroke chord bindings and `unbind` in `ActionRegistry`, structured `KeyContext` with compiled RPN boolean `ContextPredicate` expressions, explicit `tab_index` focus ordering, and outbound native OS file drag (`CF_HDROP` on Win32, `NSDraggingSession` on macOS, `XdndSelection` `text/uri-list` on X11).
- **Catch2 v3 Hardened Test Suite & 5-Platform CI Matrix**: Migrated all unit and integration suites to Catch2 v3 (48 suites) and expanded GitHub Actions CI across `Linux x64`, `Linux Headless (ASan + UBSan + LSan)`, `Linux ARM64 (NEON)`, `Windows x64 (MSVC)`, and `macOS (Cocoa / Metal / CoreText)`.
- **Compile-Time Version Macros**: Added `PRISMAUI_VERSION_MAJOR`, `PRISMAUI_VERSION_MINOR`, `PRISMAUI_VERSION_PATCH`, and `PRISMAUI_VERSION_STRING` in `prismaui/prismaui.h`.

### Fixed
- **Async Window Teardown Safety**: Eliminated a concurrent `Window::~Window()` / `AsyncWindowContext::dispatch_to_window` teardown race (`SIGSEGV`) by routing cross-thread UI callbacks through a mutex-guarded `std::shared_ptr<detail::WindowLiveness>` mailbox drained on the UI thread.
- **Cross-Platform Stylus & Tablet Input**: Hardened Win32 24-bit `MI_WP_SIGNATURE` synthetic-mouse filtering, per-window `WinTab` `HCTX` isolation, inverted Y extent and min/max pressure normalization, `WTOverlap` reactivation on `WM_ACTIVATE`, spherical altitude/azimuth to `tilt_x`/`tilt_y` conversion, multi-monitor virtual-screen coordinate mapping, `TabletPacketCoalescer` contact-transition splitting, asymmetric X11 XInput2 tilt clamping, Wayland `zwp_tablet_v2` tablet support, and WebAssembly PointerEvent tilt/twist mapping.
- **Layout, Text & Platform Guards**: Enforced CSS `min` over `max` constraint precedence in layout, explicit newline line-breaking in text measurement, headless WGL context state guards on Windows, and mouse-button state guards before Win32 `DoDragDrop`.

## [0.1.1] - 2026-12-28

### Changed
- **Typography Performance**: Added an LRU `TextLayout` shaping and line-breaking cache to eliminate redundant per-frame text shaping on static runs.
- **Low-Latency D3D11 Presentation**: Upgraded `D3D11Backend` to a 1-frame waitable DXGI flip-model swapchain (`DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`).

## [0.1.0] - 2026-12-28

### Added
- **Core Retained Declarative Engine**: Initial ISO C++20 UI primitives engine under root namespace `prismaui` (`div`, `canvas`, `text`, `icon`, `svg`, `lottie`, `virtual_list`, `deferred`, `native_viewport_host`) with `RetainedView` subtree memoization (`invalidate_paint()` vs `invalidate_subtree()`), destructor-safe `FrameArena`, `StateStore` with grace-frame garbage collection, `EntityStore`, and zero global singletons.
- **Two-Pass Flexbox & Interaction Primitives**: Flexbox layout (`wrap`, `basis`, `%`, `aspect_ratio`, 2D scroll), `VirtualList`, viewport-clamped `Portal` overlays, `FocusHandle`, Capture/Bubble event routing, `ActionRegistry`, and typed internal Drag & Drop.
- **Multi-Backend GPU & CPU Rendering**: Direct3D 11 (`vs_4_0` / `ps_4_0`), dynamic Vulkan 1.1, Metal, OpenGL 3.0+, WebGPU, WebGL 2.0, and dirty-rect CPU `SoftwareBackend`, with `PathBuilder`, `PushLayer` / `Affine2D`, dual rounded SDF clipping, inset/outset shadows, MSDF icons, and ThorVG v1.1.4 SVG/Lottie vector caching via `CPM.cmake`.
- **Zero-Copy GPU Interop**: Shared `GpuContext` supporting `RGBA16F`, `RGBA8`, and `BGRA8` textures and render targets, `enqueue_gpu_pre_pass` hooks, `import_native_texture`, and multi-window `SharedGpuDevice`.
- **Typography & Desktop OS Integration**: Native font shaping and rasterization via DirectWrite (Windows), CoreText (macOS), FreeType2 + Fontconfig + HarfBuzz (Linux), and Canvas 2D (WebAssembly), LRU subpixel/color glyph atlas, custom client-side titlebars with Win32 Aero Snap / Windows 11 Snap Layouts, window close veto, event-loop timers at 0% idle CPU, text/image clipboard, native file dialogs, and macOS `NSMenu`.

[0.1.2]: https://github.com/IllusionDX/PrismaUI/compare/v0.1.1...v0.1.2
[0.1.1]: https://github.com/IllusionDX/PrismaUI/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/IllusionDX/PrismaUI/releases/tag/v0.1.0
