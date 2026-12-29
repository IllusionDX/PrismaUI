# PrismaUI — Engineering Guidelines

## Mission & Scope
PrismaUI is a **C++20 low-level declarative UI primitives engine and cross-platform OS/GPU abstraction layer** built for high-refresh-rate desktop creative software (such as digital painting studios, 3D editors, and real-time scopes) and multi-instance embedded plugin UIs (such as VST3/AU audio processors).

- **Code is the declarative language**: UI hierarchies, styling, retained views, and reactive bindings are expressed directly in standard C++20 (fluent builders, designated initializers, concepts, `std::span`, `std::source_location`) with zero external DSLs, code generators, or preprocessors.
- **Core is primitives only**: `prismaui` provides low-level layout, retained subtree memoization (`RetainedView`), atomic `Scene` recording, zero-copy `GpuContext` interop, `PathBuilder`, `ActionRegistry`, `GlyphCache`, `MsdfAtlas`, and OS windowing/input abstractions (`PlatformWindow`, `FontRasterizer`). Do not add opinionated high-level widgets (`TextBox`, `Slider`, `Checkbox`, `Scrollbar`) to core `prismaui`.

## Hard Architectural Rules
1. **Zero global state / zero singletons**: Every `UiSurface`, `ViewRegistry`, `StateStore`, `EntityStore`, `GlyphCache`, and backend instance owns its state explicitly. Multi-window desktop applications share GPU resources through an explicit `App`-scoped `SharedGpuDevice`, while 20+ embedded plugin instances can coexist in a single host process with isolated devices.
2. **Strict platform isolation**: No `#ifdef _WIN32`, `<windows.h>`, Cocoa, X11, Wayland, D3D11, or Vulkan headers in `include/prismaui/` or `src/{ui,layout,text,input}/`. All OS and graphics API headers stay confined to `src/platform/` and `src/gfx/`.
3. **Retained subtree invalidation**: Keep `invalidate_paint()` (display-list slice re-record only) separate from `invalidate_subtree()` (element rebuild and local Flexbox layout) so high-frequency 240-1000 Hz canvas updates never rebuild or re-measure static surrounding panels.
4. **Zero-tax custom GPU canvases**: Support direct composition of application-owned `RGBA8`, `BGRA8`, and `RGBA16F` textures/render targets (`create_texture`, `import_native_texture`), pre-render-pass compute/3D command hooks (`enqueue_gpu_pre_pass`), inline `paint_custom_gpu`, and optional child OS surfaces (`native_viewport_host`) for external swapchains.
5. **D3D11 Feature Level 10_0+ & Vulkan 1.1 compatibility**: Use classic per-instance Vertex Buffers (`vs_4_0`/`ps_4_0`) in D3D11 without `StructuredBuffer` in vertex shaders, and dynamic per-instance loader dispatch (`vulkan-1.dll` / `libvulkan.so.1`) in Vulkan 1.1.
6. **Idle sleep & input coalescing**: Never render synchronously inside raw OS input messages. Coalesce high-frequency tablet/mouse packets, render at most one atomic frame per refresh cycle, and block at 0% CPU/GPU (`wait_events()` / `poll()`) when idle.
7. **Memory & lifetime discipline**: Never retain dangling views (`std::span`, `std::string_view`, or raw pointers) across declarative builder expressions into deferred layout or paint passes, and never allow cached `RetainedView` subtrees to reference transient per-frame arena storage. Verify every non-trivial allocation or ownership change under AddressSanitizer, UndefinedBehaviorSanitizer, and LeakSanitizer before opening a pull request.
8. **Comment & identifier hygiene**: Write all code comments in concise technical English describing behavior, invariants, or the exact edge case requiring a fallback or workaround. Never include meta-comments, roadmap phase/wave labels, or references to external UI frameworks.

## Pull Requests, Changelog & Release Hygiene
1. **Mandatory `CHANGELOG.md` `## [Unreleased]` updates**: Every pull request must document its notable changes under `## [Unreleased]` in [`CHANGELOG.md`](CHANGELOG.md) using the appropriate [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) category (`### Added`, `### Changed`, `### Fixed`, `### Removed`). GitHub Actions CI enforces this requirement on every pull request.
2. **No version bumps outside release PRs**: Feature, bug-fix, performance, refactor, test, and documentation pull requests accumulate under `## [Unreleased]` without modifying `project(prismaui VERSION ...)` in `CMakeLists.txt` or `PRISMAUI_VERSION_*` in `include/prismaui/prismaui.h`. Promoting `[Unreleased]` to a numbered release (`## [X.Y.Z] - YYYY-MM-DD`) and bumping version constants happens exclusively in a dedicated `chore(release): vX.Y.Z` pull request.
3. **Atomic Squash-Merged PRs**: Keep one logical change per pull request, format PR titles as Conventional Commits (`feat(...): ...`, `fix(...): ...`, `perf(...): ...`, `docs(...): ...`, `chore(...): ...`), wait for 100% of CI jobs across Linux, Windows, macOS, ARM64, sanitizers, and changelog checks to pass, and merge via Squash Merge (`gh pr merge <N> --squash`). See [`CONTRIBUTING.md`](CONTRIBUTING.md) for the full contribution workflow.

## Build & Verification
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```
All changes must compile cleanly with zero warnings (`-Wall -Wextra -Wpedantic` on GCC/Clang/MinGW and `/W4 /permissive-` on MSVC) and pass 100% of `prismaui_tests` including AddressSanitizer, UndefinedBehaviorSanitizer, and LeakSanitizer.
