# PrismaUI — Architecture & Design

## Overview
PrismaUI is a standalone C++20 low-level declarative UI primitives engine and cross-platform OS/GPU abstraction layer with zero third-party runtime bloat in core. Rather than relying on an external markup DSL or shipping opinionated high-level widgets, PrismaUI makes C++20 itself the declarative UI language while retaining view subtrees, layout metrics, hitboxes, and recorded GPU command slices across frames.

## Layer Architecture
```
+-------------------------------------------------------------------------+
|  Application / Creative Studio / Audio Plugin (Multi-Window or Embedded)|
+-------------------------------------------------------------------------+
|  C++20 Declarative Primitives & Retained Views (include/prismaui/ui/)   |
|  div(DivProps) | text() | icon() | canvas() | virtual_list()            |
|  RetainedView / ViewHandle<V> | native_viewport_host() | deferred()     |
|  anchored() | FocusHandle | use_state / use_state_here | Entity<T>      |
+-------------------------------------------------------------------------+
|  OS-Agnostic Core Engine (Zero Global State / Zero Singletons)          |
|  FrameArena (LIFO Destructors) | StateStore (GC) | EntityStore          |
|  ViewRegistry (Subtree & Scene-Slice Memoization: Paint vs Layout Dirty)|
|  2-Pass Flexbox (Wrap/Basis/Aspect) | Scene (Clips/Layers/Affine2D)     |
|  PathBuilder (AA Vector Tessellation) | GlyphCache (LRU Multi-Page)     |
|  Capture/Bubble Dispatch | KeyContext | DragController | A11y Tree      |
+-------------------------------------------------------------------------+
|  Platform & Graphics Abstractions (src/platform/, src/gfx/)             |
|  PlatformWindow (CSD, Floating Owned HWNDs, Child Swapchain Surfaces)   |
|  [Win32 / Cocoa / X11 / Wayland / WebAssembly]                          |
|  Renderer + GpuContext + Optional App-Scoped SharedGpuDevice            |
|  [Vulkan 1.1 / D3D11 FL10+ / Metal / OpenGL 3 / WebGPU / WebGL2 / SIMD] |
|  FontRasterizer + Complex Text Shaping + In-Memory Fonts + IME          |
|  [DirectWrite / CoreText / HarfBuzz + FreeType + Fontconfig / Wasm]     |
+-------------------------------------------------------------------------+
```

## Retained Frame Pipeline
1. **Declarative Build & Subtree Memoization**: Root and child `RetainedView` nodes (`ViewHandle<V>`) cache their built `Element` subtrees and track touched `StateStore` keys. Clean subtrees skip `render()` completely; `invalidate_paint()` marks only a view's visual command slice dirty without rebuilding elements.
2. **2-Pass Flexbox Layout**: Resolves `flex_basis`, percentage sizing, multi-line `flex_wrap`, `align_self`, `align_content`, `aspect_ratio`, absolute `left`/`top`/`right`/`bottom` anchors, 2D scroll `content_size`, and `VirtualList` windowing. Clean `RetainedView` nodes whose allocated bounds and DPI are unchanged skip layout recalculation.
3. **Prepaint & Hitbox Caching**: Walks active subtrees followed by priority-ordered `deferred` / `anchored` portals, synchronizing Flexbox-governed child swapchain viewports (`NativeViewportElement`), CSD `WindowControlArea` regions, hierarchical `key_context` chains, `AccessibilityNode` trees, and Z-ordered `Hitbox` slices.
4. **Pre-Pass & Display-List Recording**: Clean `RetainedView` nodes replay their cached `RecordedSceneSlice` in O(slice_size) with automatic origin translation and vertex-offset remapping; paint-dirty views re-record only their own `SceneCommand` slice (`Quad`, outer & inset `Shadow`, `TextureQuad`, `MsdfIcon`, `Line`, `TriangleMesh`, `CpuFramebuffer`, `PushLayer`/`PopLayer`, `CustomGpuDraw`) and `GpuPrePassCallback` hooks.
5. **Single-Pass Atomic Render & Present**: Executes pre-pass compute/offscreen callbacks (with pipeline barriers before opening the UI render pass), then renders the scene in one atomic pass on Vulkan 1.1, D3D11, Metal, OpenGL 3, WebGPU, WebGL2, or SSE2 Software CPU.
6. **Multiplexed Idle Sleep**: When no exponential-damping transitions or redraws remain active, `App::run()` blocks across all open windows (`MsgWaitForMultipleObjects` / POSIX `poll()`) at 0% CPU/GPU.

## Core Subsystems

### Custom Accelerated GPU Canvas (Zero Composition Interop Tax)
Applications integrate custom 2D brush engines, 16-bit float linear canvases, 3D viewports, and real-time audio scopes through three low-level mechanisms without intermediate composition brokers or cross-device keyed mutexes:
- **Shared-Device Offscreen Textures & Native Import**: `GpuContext::create_texture` allocates `Rgba8Unorm`, `Bgra8Unorm`, and `Rgba16Float` textures with optional `RenderTarget` and `Storage` usage flags on the window's native device; `GpuContext::import_native_texture` wraps application-owned `VkImageView`, `ID3D11ShaderResourceView*`, or `GLuint` handles directly into a `TextureHandle` with zero pixel copies and non-owning release semantics.
- **Pre-Render-Pass & Inline GPU Hooks**: `CanvasElement::on_pre_pass` (`Scene::enqueue_gpu_pre_pass`) records compute dispatches or offscreen 3D/tile render passes on the active `VkCommandBuffer` / `ID3D11DeviceContext` prior to the UI swapchain pass, while `Scene::paint_custom_gpu` records inline custom pipeline draws inside the active scissor/viewport.
- **Dedicated Child Swapchain Surface (`native_viewport_host`)**: Creates and synchronizes an OS child surface (`HWND` on Win32, child `Window` on X11, `wl_subsurface` on Wayland) clipped and positioned by Flexbox for external engines that run an independent swapchain and presentation loop.

### Multi-Window Desktop & Floating Tool Palettes (`SharedGpuDevice`)
- **App-Scoped Shared GPU Device**: Multiple top-level and floating windows opened through an `App` instance (`App::open_window`, `App::open_floating_window`) share an explicit `SharedGpuDevice` (`VkDevice` in Vulkan 1.1, `ID3D11Device` in D3D11, `SharedState` in Software CPU) while maintaining independent per-window swapchains (`VkSwapchainKHR` / `IDXGISwapChain1`). A floating navigator or secondary-monitor reference window can sample the main painting canvas `TextureHandle` directly with zero copies.
- **Native Owned Floating Windows & Client-Side Decorations**: `WindowOptions` supports `WindowKind::{Normal, FloatingUtility, PopUp}`, `WindowDecorations::ClientSide` (native Win32 `WM_NCCALCSIZE`/`WM_NCHITTEST`, X11 `_MOTIF_WM_HINTS`/`_NET_WM_MOVERESIZE`, Wayland `xdg_toplevel_move`), explicit screen-space `initial_position_px`, transient `owner_native_window` stacking, `set_outer_position_px`, `monitors()`, and unbounded rotary `set_pointer_lock`.

### Vector Paths, Group Compositing, Typography & Input
- **Vector `PathBuilder` & Compositing**: Adaptive quadratic/cubic Bezier and arc flattening with subpixel anti-aliased fringe stroke/fill tessellation (`Miter`/`Bevel`/`Round` joins, `Butt`/`Square`/`Round` caps, `NonZero`/`EvenOdd` winding), `Affine2D` transform stacks, per-side borders, padding-box `ShadowSpec::inset`, dual nested rounded SDF clips, and isolated offscreen `PushLayer`/`PopLayer` group opacity.
- **Multi-Script Shaping & LRU Atlas**: HarfBuzz + FreeType + Fontconfig (Linux), DirectWrite `IDWriteTextAnalyzer` (Windows), and CoreText `CTLine` (macOS) with per-instance `register_font_bytes`, cluster-aware cursor hit-testing, multi-page LRU grayscale/LCD-subpixel/BGRA-color `GlyphCache`, and OS IME candidate window synchronization.
- **Unified Input & Reactivity**: Coalesced high-frequency `PointerEvent` (`WM_POINTER`, dynamic `WinTab`, XInput2, Cocoa tablet), 2-phase `Capture`/`Bubble` dispatch, hierarchical `key_context` action bindings, `FocusHandle`, generational `Entity<T>` observers, and typed internal Drag & Drop.
