# PrismaUI — Architecture & Design

## Overview
PrismaUI is a standalone C++17 low-level declarative UI primitives engine and cross-platform OS/GPU abstraction layer with zero third-party runtime bloat in core. Rather than shipping opinionated high-level widgets, core `prismaui` provides mechanical primitives, retained state/entity reactivity, multi-script text shaping, vector paths, and hardware-accelerated compositing so applications and audio/creative plugins can build bespoke interfaces with zero global state.

## Layer Architecture
```
+-----------------------------------------------------------------------+
|  User Application / Audio & Creative Plugins (20+ Coexisting Windows) |
+-----------------------------------------------------------------------+
|  Declarative Primitives (include/prismaui/ui/)                        |
|  div() | text() | icon() | canvas() | virtual_list() | deferred()     |
|  anchored() | FocusHandle | use_state<T> | Entity<T> | PathBuilder    |
+-----------------------------------------------------------------------+
|  Core Engine (100% OS-agnostic, Zero Global State / Singletons)       |
|  FrameArena (Destructor-Safe) | StateStore (GC) | EntityStore         |
|  2-Pass Flexbox (Wrap/Basis/Aspect) | Scene (Clips/Layers/Affine2D)   |
|  GlyphCache (LRU Multi-Page Subpixel/Color) | MsdfAtlas | Hitboxes    |
|  Capture/Bubble Dispatch | KeyContext | DragController | A11y Tree    |
+-----------------------------------------------------------------------+
|  Platform & Graphics Abstractions (src/platform/, src/gfx/)           |
|  PlatformWindow              | Renderer + GpuContext                  |
|  [Win32 / Cocoa / X11 /      | [Vulkan 1.1 / D3D11 / Metal / GL3 /    |
|   Wayland / Wasm]            |  WebGPU / WebGL2 / Software SIMD CPU]  |
|  FontRasterizer + Complex Text Shaping + IME (TextInputClient)        |
|  [DirectWrite / CoreText / HarfBuzz + FreeType + Fontconfig / Wasm]   |
+-----------------------------------------------------------------------+
```

## Atomic Frame Pipeline
1. **Build**: `RenderRootFn` / `View::render(Window&)` constructs the declarative element tree (with optional zero-heap allocation in `FrameArena` via `child_in` / `ArenaAllocator<T>`) while sweeping unused ephemeral `StateStore` slots at frame end.
2. **Layout**: 2-pass Flexbox (`measure_pass` + `arrange_pass`) resolves `flex_basis`, percentage sizing inside `Auto` containers, multi-line `flex_wrap`, `align_self`, `align_content`, `aspect_ratio`, `left`/`top`/`right`/`bottom` anchors, 2D `content_size` scroll metrics, and O(visible) `VirtualList`.
3. **Prepaint**: Traverses the in-flow tree followed by Z-ordered deferred `Portal` overlays (`deferred`, `anchored`), tracking nested clips, 2D scroll offsets, hierarchical `key_context` stacks, CSD `WindowControlArea` regions, semantic `AccessibilityNode` roles, and interactive `Hitbox`es.
4. **Paint**: Emits atomic `SceneCommand`s (`Quad`, `Shadow` outer & inset, `TextureQuad`, `MsdfIcon`, `Line`, `TriangleMesh`, `CpuFramebuffer`, `PushLayer`/`PopLayer`, `CustomGpuDraw`) with dual nested rounded SDF clipping, per-side borders, and `Affine2D` transform stacks.
5. **Render & Present**: Executes the display list in a single atomic pass on Vulkan 1.1 (`VkSwapchainKHR` / headless), D3D11 (FL10_0+ instanced VBs), Metal, OpenGL 3.0+ (WGL/GLX/EGL), WebGPU, WebGL2, or SSE2 SIMD Software CPU with dirty-rect partial presentation.
6. **Idle Sleep**: When no exponential-damping transitions or queued redraws are active, `App::run()` multiplexes all open windows via OS wait primitives (`MsgWaitForMultipleObjects` / POSIX `poll()` over X11, Wayland, and wakeup pipes) at 0% CPU/GPU.

## Implemented Architecture Waves

### Wave 1 — Cross-Platform Build Integrity, Dual Rounded SDF Clipping & Safe OS Process Isolation
- [x] Dual nested rounded SDF clipping (`clip_rect`/`clip_radii` + `outer_clip_rect`/`outer_clip_radii`) across all GPU shaders and Software CPU rasterizer.
- [x] Topmost Z-order `:hover` resolution honoring `HitboxBehavior::BlockMouse` overlays, automatic structural sibling IDs, and exact sub-rect partial texture updates (`update_rgba8_texture` stride/offset).
- [x] Safe POSIX `fork()` + `execvp()` native Linux file dialogs (`zenity`/`kdialog` with zero shell interpolation) and multi-window `poll()` event multiplexing across N concurrent X11/Wayland surfaces.

### Wave 2 — Arena Destructors, Retained State, Reactive Entities, FocusHandles & Capture/Bubble
- [x] Destructor-safe `FrameArena` (`std::pmr`-style LIFO destructor chain for non-trivially-destructible objects, `ArenaAllocator<T>`, `make_arena_element<T>`, `div().child_in(arena, ...)`).
- [x] Per-window `StateStore` (`window.use_state<T>`, `use_persisted_state<T>`) with automatic end-of-frame mark-and-sweep garbage collection of unmounted element states.
- [x] Generational `EntityStore` (`Entity<T>`, `create_entity`, `read_entity`, `update_entity`, `notify_entity`, `observe`/`unobserve`) for decoupled model-to-view reactivity.
- [x] Explicit `FocusHandle`, `track_focus`, `on_focus`/`on_blur`, hierarchical `key_context` matching on `KeyBinding`, and 2-phase `Capture` -> `Bubble` mouse/wheel/key propagation with `stop_propagation()`.

### Wave 3 — Full Flexbox Engine, Virtualization, Deferred Portals & Typed Drag-and-Drop
- [x] Complete Flexbox layout: `flex_basis` (`px`, `%`, `auto`, `content`), percentage resolution, `FlexWrap::Wrap`, `AlignSelf`, `AlignContent`, `aspect_ratio`, `right`/`bottom` offsets, horizontal + 2D scrolling (`overflow_x_scroll`, `overflow_scroll`, `content_size`).
- [x] `virtual_list(id, count, item_extent, builder)` with uniform and variable item heights, overscan windowing, and `ScrollHandle::scroll_to_item`.
- [x] `deferred(child, priority)` and `anchored(child)` out-of-tree portal layers escaping ancestor `overflow_hidden` clips while hit-testing above underlying content and Auto-clamping to the viewport.
- [x] Per-window typed internal Drag & Drop (`DragPayload`, `div().draggable<T>(...)`, `on_drag`, `on_drag_over`, `on_drop`, `drag_over_bg`, `drag_over_border`, and automatic cursor ghost overlay).

### Wave 4 — Complex Text Shaping, In-Memory Fonts, Multi-Page Subpixel/Color Atlas & IME
- [x] Multi-script text shaping (`HarfBuzz + FreeType` on Linux, `IDWriteTextAnalyzer` on Windows, `CTLine` on macOS) supporting kerning, ligatures, combining marks, RTL/BiDi runs, cluster-aware `hit_test_x` / `x_for_byte_offset`, and `letter_spacing` / `tabular_nums` (`tnum`).
- [x] Per-instance in-memory `.ttf`/`.otf` registration (`register_font_bytes`, zero temporary files or global font mutation).
- [x] Multi-page LRU `GlyphCache` supporting grayscale (`A8`), LCD subpixel (`LCD_RGB`), and BGRA color emoji (`ColorBGRA8`) glyphs without mid-frame atlas texture thrashing.
- [x] Cross-platform IME composition (`ImeCompositionEvent` preedit + selection + commit, `window.set_text_input_rect` routed to Win32 `ImmSetCandidateWindow`, X11 `XIC`, Wayland, and Cocoa `NSTextInputClient`).

### Wave 5 — Group Compositing, 2D Transforms, Vector Paths, Vulkan 1.1 & Desktop/Plugin APIs
- [x] True offscreen group-opacity layers (`Scene::push_layer`/`pop_layer`, `div().layer_opacity(a)`) eliminating alpha double-bleed across Vulkan 1.1, D3D11, OpenGL 3, Metal, WebGPU, WebGL2, and Software CPU.
- [x] 2D affine transforms (`Affine2D`, `Scene::push_transform`, `div().transform(...)`, `div().rotate(...)`), per-side border widths (`border_widths`, `border_t/r/b/l`), and analytical SDF inner shadows (`ShadowSpec::inset`, `div().shadow_inset(...)`).
- [x] Hardware-ready vector `PathBuilder` (`move_to`, `line_to`, `quad_to`, `cubic_to`, `arc`, `arc_to`, `rect`, `rounded_rect`, `circle`, `close`) with subpixel anti-aliased fringe stroke/fill tessellation (`Miter`/`Bevel`/`Round` joins, `Butt`/`Square`/`Round` caps, `NonZero`/`EvenOdd` winding).
- [x] Native Khronos Vulkan 1.1 backend (`VulkanBackend`, per-instance dynamic loader, precompiled SPIR-V 1.0 shaders, Win32/X11/Wayland `VkSwapchainKHR` + headless offscreen rendering & RGBA8 readback).
- [x] Desktop & plugin windowing primitives: client-side decorations (`WindowDecorations::ClientSide`, `WindowControlArea` native resize/snap/drag on Win32/X11/Wayland), `WindowKind`, multi-monitor DPI enumeration (`monitors()`), infinite rotary knob pointer lock (`set_pointer_lock`), and semantic accessibility tree (`AccessibilityNode`, `build_accessibility_tree`).
