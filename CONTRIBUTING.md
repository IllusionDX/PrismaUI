# Contributing to PrismaUI

Thanks for contributing to PrismaUI. This document covers the architectural invariants, verification requirements, pull request workflow, and mandatory `CHANGELOG.md` policy enforced across the repository.

Start by reading [`AGENTS.md`](AGENTS.md). PrismaUI is a low-level C++20 declarative primitives engine and OS/GPU abstraction layer designed for 240+ Hz desktop creative applications and multi-instance embedded plugin UIs.

## Architectural Rules You Must Not Break

- **Primitives only in core**: Do not add opinionated high-level widgets (`TextBox`, `Slider`, `Checkbox`, `Scrollbar`) to `prismaui`. Core provides layout, `RetainedView` memoization, atomic `Scene` recording, zero-copy `GpuContext` interop, typography, vector rasterization, input routing, and native OS windowing.
- **Zero global state / zero singletons**: Every `UiSurface`, `ViewRegistry`, `StateStore`, `EntityStore`, `GlyphCache`, and rendering backend owns its state explicitly so multiple top-level windows and dozens of isolated plugin instances can coexist safely in one host process.
- **Strict OS and graphics header isolation**: Never include `<windows.h>`, Cocoa, X11, Wayland, Direct3D, Metal, OpenGL, or Vulkan headers in `include/prismaui/` or `src/{ui,layout,text,input}/`. Keep platform and GPU API headers strictly inside `src/platform/` and `src/gfx/`.
- **Separate paint vs. subtree invalidation**: Preserve the split between `invalidate_paint()` (re-recording a `RetainedView` display-list slice without rebuilding elements or running layout) and `invalidate_subtree()` (rebuilding the subtree and recomputing local layout).
- **Memory and lifetime safety**: Never store borrowed non-owning views (`std::span`, `std::string_view`, raw pointers) across declarative builder calls into deferred `request_layout()`, `prepaint()`, or `paint()` passes when callers may pass temporary rvalues, and never allow persistent `RetainedView` subtrees to point into transient per-frame arena memory.
- **Idle efficiency**: Never render synchronously inside raw OS input messages, coalesce high-frequency pointer/tablet bursts, and block at 0% CPU/GPU when idle.
- **Code comment hygiene**: Write all code comments, identifiers, commits, and documentation in concise technical English explaining behavior, invariants, or edge-case workarounds. Never add meta-comments (such as phase/wave labels) or references to external UI frameworks.

## Building & Local Verification

Every change must compile with **zero compiler warnings** (`-Wall -Wextra -Wpedantic` on GCC/Clang/MinGW and `/W4 /permissive-` on MSVC) and pass the full Catch2 v3 test suite in both Release and sanitized builds before opening a pull request.

### Release Build
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure --timeout 60
```

### Sanitized Build (ASan + UBSan + LSan)
```bash
cmake -S . -B build-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DPRISMAUI_HEADLESS_ONLY=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-asan -j
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
ctest --test-dir build-asan --output-on-failure --timeout 60
```

When changing behavior, fixing a bug, or optimizing memory or layout paths, add targeted Catch2 regression tests under `tests/`.

## Mandatory `CHANGELOG.md` Policy (`## [Unreleased]`)

Every pull request must record what changed under the **`## [Unreleased]`** section at the top of [`CHANGELOG.md`](CHANGELOG.md). GitHub Actions CI fails any pull request that does not update `CHANGELOG.md`.

1. **Always write under `## [Unreleased]`**: Group entries under standard [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) headings in this order as needed:
   - `### Added` — new primitives, APIs, platform capabilities, or CI checks.
   - `### Changed` — performance optimizations, memory layout reductions, behavioral refinements, or public API adjustments.
   - `### Fixed` — bug fixes, platform regressions, memory/lifetime fixes, or build failures.
   - `### Removed` — removed APIs or deprecated internals.
2. **Replace `_No unreleased changes yet._`** when adding the first entry after a release, and write concise, scannable bullet points naming the affected subsystem or type:
   ```markdown
   ## [Unreleased]

   ### Changed
   - **Per-Frame Element Allocation (`FrameArena`, `Div`)**: Routed transient frame elements through the active `FrameArena` while isolating cached `RetainedView` subtrees.

   ### Fixed
   - **macOS Modifier Key Dispatch (`key::Super`, `CocoaWindow`)**: Added `prismaui::key::Super` (`0x5B`) for Command/Super modifier transitions across Cocoa, X11, Wayland, and WebAssembly.
   ```
3. **Do not bump version numbers in normal PRs**: Leave `project(prismaui VERSION ...)` in `CMakeLists.txt` and `PRISMAUI_VERSION_*` in `include/prismaui/prismaui.h` untouched while changes accumulate under `## [Unreleased]`.
4. **Cutting a release (`chore(release): vX.Y.Z`)**: Only a dedicated release pull request moves the accumulated entries from `## [Unreleased]` into a dated `## [X.Y.Z] - YYYY-MM-DD` section, resets `## [Unreleased]` to `_No unreleased changes yet._`, updates the comparison links at the bottom of `CHANGELOG.md`, and bumps `CMakeLists.txt` and `include/prismaui/prismaui.h` in lockstep.

## Pull Request & Merge Workflow

- **Branch naming**: Branch from `main` using descriptive prefixes (`feat/...`, `fix/...`, `perf/...`, `docs/...`, `chore/...`).
- **One logical change per pull request**: Keep pull requests focused so regressions are easy to review, bisect, and verify.
- **Squash Merge & Conventional Commit titles**: Pull requests are squash-merged onto `main`, so the pull request title becomes the permanent commit subject on `main`. Format PR titles using Conventional Commits:
  - `feat(layout): ...`
  - `fix(macos): ...`
  - `perf(ui): ...`
  - `docs(contributing): ...`
  - `chore(release): vX.Y.Z`
- **100% Green CI Gate**: Every pull request must pass all GitHub Actions jobs before merging:
  - `Changelog ([Unreleased] Check)`
  - `Linux (X11/Wayland/Vulkan/HarfBuzz)`
  - `Linux Headless (ASan + UBSan)`
  - `Linux ARM64 (NEON / Headless)`
  - `Windows x64 (MSVC / D3D11 / Vulkan)`
  - `macOS (Cocoa / Metal / CoreText)`

## License

PrismaUI is distributed under the [MIT License](LICENSE). By submitting a pull request, you agree that your contribution is licensed under the MIT License.
