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
    Metal = 5,
    Vulkan = 6
};

enum class AlphaMode : uint8_t {
    Straight = 0,
    Premultiplied = 1
};

/// Opaque handle to a GPU texture owned by either the framework or the user (zero-copy!).
/// Includes `device_epoch` so stale handles from a lost GPU device never collide with a fallback backend.
struct TextureHandle {
    uint64_t id = 0;
    void* native_srv = nullptr;
    int width = 0;
    int height = 0;
    uint32_t device_epoch = 1;

    bool valid() const { return id != 0 && native_srv != nullptr && width > 0 && height > 0; }
};

/// CPU RGBA8 framebuffer view (premultiplied by default, or straight alpha when specified).
struct CpuFramebufferView {
    const uint8_t* rgba8_pixels = nullptr;
    int width = 0;
    int height = 0;
    int stride_bytes = 0;
    AlphaMode alpha_mode = AlphaMode::Premultiplied;

    bool valid() const {
        return rgba8_pixels != nullptr && width > 0 && height > 0 && stride_bytes >= width * 4;
    }
};

/// Shared GPU context created by the framework for the window and lent to the user.
class GpuContext {
public:
    virtual ~GpuContext() = default;

    virtual GpuBackendKind backend_kind() const = 0;
    virtual const char* backend_name() const = 0;
    virtual uint32_t device_epoch() const { return epoch_; }
    void set_device_epoch(uint32_t ep) { epoch_ = ep; }

    bool owns_texture(const TextureHandle& tex) const {
        return tex.valid() && tex.device_epoch == device_epoch();
    }

    virtual void* native_device() const = 0;
    virtual void* native_context() const = 0;

    /// Active render pass encoder during `CustomGpuDraw` (e.g. `id<MTLRenderCommandEncoder>` on Metal,
    /// `WGPUCommandEncoder`/`WGPURenderPassEncoder` on WebGPU, `VkCommandBuffer` on Vulkan).
    virtual void* active_render_encoder() const { return native_context(); }

    virtual TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8 = nullptr) = 0;
    virtual bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                      const uint8_t* rgba8, int stride_bytes) = 0;
    virtual void destroy_texture(TextureHandle& tex) = 0;

private:
    uint32_t epoch_ = 1;
};

using CustomGpuDrawCallback = std::function<void(GpuContext& gpu, Rect bounds_px, Rect clip_px)>;

} // namespace pui
