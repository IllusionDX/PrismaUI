#pragma once

#include <cstdint>
#include <functional>
#include <vector>
#include "prismaui/core/types.h"

namespace pui {

enum class GpuBackendKind : uint8_t {
    Software = 0,
    D3D11 = 1,
    OpenGL3 = 2,
    WebGL2 = 3,
    WebGPU = 4,
    Metal = 5
};

/// Opaque handle to a GPU texture owned by either the framework or the user (zero-copy!).
/// Under D3D11, `native_srv` is an `ID3D11ShaderResourceView*` created on the shared `ID3D11Device*`.
struct TextureHandle {
    uint64_t id = 0;
    void* native_srv = nullptr;   // e.g. ID3D11ShaderResourceView*
    int width = 0;
    int height = 0;
    bool valid() const { return native_srv != nullptr && width > 0 && height > 0; }
};

/// CPU RGBA8 premultiplied framebuffer with optional dirty rect for software mode or CPU producers.
struct CpuFramebufferView {
    const uint8_t* rgba8_pixels = nullptr;
    int width = 0;
    int height = 0;
    int stride_bytes = 0;
    bool valid() const { return rgba8_pixels != nullptr && width > 0 && height > 0 && stride_bytes >= width * 4; }
};

/// Shared GPU context created by the framework for the window and lent to the user.
/// Any texture, render target, or custom shader created on this device draws zero-copy inside
/// the exact same atomic frame pass — zero child HWNDs, zero interop hacks, zero airspace!
class GpuContext {
public:
    virtual ~GpuContext() = default;

    virtual GpuBackendKind backend_kind() const = 0;
    virtual const char* backend_name() const = 0;

    /// Native graphics device pointer (`ID3D11Device*` for D3D11, `nullptr` for Software).
    virtual void* native_device() const = 0;
    /// Native immediate context pointer (`ID3D11DeviceContext*` for D3D11, `nullptr` for Software).
    virtual void* native_context() const = 0;

    /// Convenience helper: create/update a dynamic RGBA8 texture on the shared GPU device.
    virtual TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8 = nullptr) = 0;
    virtual bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                      const uint8_t* rgba8, int stride_bytes) = 0;
    virtual void destroy_texture(TextureHandle& tex) = 0;
};

/// Callback invoked inside the framework's active render pass (with viewport & scissor already set
/// to the clipped element bounds) for custom shaders / 3D viewports / direct GPU drawing.
using CustomGpuDrawCallback = std::function<void(GpuContext& gpu, Rect bounds_px, Rect clip_px)>;

} // namespace pui
