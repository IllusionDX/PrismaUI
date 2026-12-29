#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include "prismaui/core/types.h"

namespace prismaui {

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

enum class TextureFormat : uint8_t {
    Rgba8Unorm = 0,  // 4 bytes/pixel normalized RGBA
    Bgra8Unorm = 1,  // 4 bytes/pixel normalized BGRA (native swapchain byte order on D3D11/Win32/Metal)
    Rgba16Float = 2, // 8 bytes/pixel IEEE-754 half-float linear HDR / high-precision brush accumulation
    R8Unorm = 3      // 1 byte/pixel normalized single-channel coverage mask (monochrome glyph atlases)
};

inline constexpr int bytes_per_pixel(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::Rgba16Float ? 8 : (fmt == TextureFormat::R8Unorm ? 1 : 4);
}

enum class TextureUsage : uint8_t {
    Sampled      = 1 << 0, // Readable in UI fragment shaders
    RenderTarget = 1 << 1, // Bindable as an offscreen color attachment (RTV / FBO / VkImageView)
    Storage      = 1 << 2  // Bindable for compute shader read/write operations (UAV / storage image)
};

struct TextureDesc {
    int width = 0;
    int height = 0;
    TextureFormat format = TextureFormat::Rgba8Unorm;
    uint8_t usage = static_cast<uint8_t>(TextureUsage::Sampled);
    const void* initial_data = nullptr;
    int initial_stride_bytes = 0;
};

// Wraps an application-owned native GPU image/view into a `TextureHandle` without copying pixels
// or transferring resource destruction ownership to PrismaUI.
// - D3D11: `native_view_or_handle` = `ID3D11ShaderResourceView*`, `native_resource` = optional `ID3D11Texture2D*`
// - Vulkan: `native_view_or_handle` = `VkImageView` (in `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL`)
// - OpenGL3 / WebGL2: `native_view_or_handle` = `reinterpret_cast<void*>(static_cast<uintptr_t>(gl_tex_id))`
// - Metal: `native_view_or_handle` = `(__bridge void*)id<MTLTexture>`
struct NativeTextureImportDesc {
    void* native_view_or_handle = nullptr;
    void* native_resource = nullptr;
    int width = 0;
    int height = 0;
    TextureFormat format = TextureFormat::Rgba8Unorm;
};

// Opaque handle to a GPU texture owned either by the framework or imported from application GPU code.
// Includes `device_epoch` so stale handles from a lost GPU device never collide with a fallback backend.
struct TextureHandle {
    uint64_t id = 0;
    void* native_srv = nullptr;
    int width = 0;
    int height = 0;
    uint32_t device_epoch = 1;
    TextureFormat format = TextureFormat::Rgba8Unorm;
    bool imported = false;

    bool valid() const { return id != 0 && native_srv != nullptr && width > 0 && height > 0; }
};

// CPU RGBA8 framebuffer view (premultiplied by default, or straight alpha when specified).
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

// Application-scoped shared GPU device handle allowing multiple OS windows (`UiSurface`) in one `App`
// to sample the same GPU textures, offscreen canvas render targets, and brush/glyph atlases directly
// without inter-device copies or OS composition mutexes, while keeping zero process-wide global state.
class SharedGpuDevice {
public:
    virtual ~SharedGpuDevice() = default;
    virtual GpuBackendKind backend_kind() const = 0;
    virtual void* native_device() const = 0;
};

class GpuContext;

// Executed on the active command buffer / device context before the UI swapchain render pass begins.
// Required on Vulkan and modern APIs where compute dispatches (`vkCmdDispatch`) and offscreen 3D/canvas
// render passes cannot be recorded inside an already-open swapchain render pass.
using GpuPrePassCallback = std::function<void(GpuContext& gpu)>;

using CustomGpuDrawCallback = std::function<void(GpuContext& gpu, Rect bounds_px, Rect clip_px)>;

// Native Vulkan 1.1 handles exposed by `GpuContext::get_native_vulkan_handles()` without leaking
// `<vulkan/vulkan.h>` into public headers, enabling zero-copy compute pipelines on the same VkDevice.
struct NativeVulkanHandles {
    void* instance = nullptr;               // VkInstance
    void* physical_device = nullptr;        // VkPhysicalDevice
    void* device = nullptr;                 // VkDevice
    void* queue = nullptr;                  // VkQueue (GRAPHICS | COMPUTE when available)
    uint32_t queue_family = 0;
    void* get_instance_proc_addr = nullptr; // PFN_vkGetInstanceProcAddr
    void* active_frame_fence = nullptr;     // VkFence submitted with active_render_encoder() during render()
};

// Shared GPU context created by the framework for a surface and lent to application code.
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

    // Active command buffer or render encoder during `GpuPrePassCallback` and `CustomGpuDraw`
    // (`VkCommandBuffer` on Vulkan, `ID3D11DeviceContext*` on D3D11, `id<MTLRenderCommandEncoder>` on Metal).
    virtual void* active_render_encoder() const { return native_context(); }

    virtual bool get_native_vulkan_handles(NativeVulkanHandles& out) const {
        (void)out;
        return false;
    }

    // Registers a callback invoked immediately before the underlying GPU device is destroyed
    // (after waiting for GPU idle), so external compute engines sharing this device can tear down safely.
    virtual void add_device_teardown_callback(std::function<void()> cb) {
        (void)cb;
    }

    virtual std::shared_ptr<SharedGpuDevice> shared_device() const { return nullptr; }

    virtual TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8 = nullptr) = 0;
    virtual bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                      const uint8_t* rgba8, int stride_bytes) = 0;
    virtual void destroy_texture(TextureHandle& tex) = 0;

    // Multi-format & offscreen render-target creation (`Rgba8Unorm`, `Bgra8Unorm`, `Rgba16Float`, `R8Unorm`).
    virtual TextureHandle create_texture(const TextureDesc& desc) {
        if (desc.format == TextureFormat::Rgba8Unorm &&
            (desc.initial_stride_bytes == 0 || desc.initial_stride_bytes == desc.width * 4)) {
            return create_rgba8_texture(desc.width, desc.height,
                                        static_cast<const uint8_t*>(desc.initial_data));
        }
        if (desc.format == TextureFormat::Rgba8Unorm && desc.initial_data != nullptr) {
            TextureHandle h = create_rgba8_texture(desc.width, desc.height, nullptr);
            if (h.valid()) {
                update_rgba8_texture(h, 0, 0, desc.width, desc.height,
                                     static_cast<const uint8_t*>(desc.initial_data),
                                     desc.initial_stride_bytes);
            }
            return h;
        }
        return {};
    }

    virtual bool update_texture(TextureHandle tex, int x, int y, int w, int h,
                                const void* data, int stride_bytes) {
        if (tex.format == TextureFormat::Rgba8Unorm) {
            return update_rgba8_texture(tex, x, y, w, h,
                                        static_cast<const uint8_t*>(data), stride_bytes);
        }
        return false;
    }

    // Wraps an external native GPU texture/view for zero-copy composition in `Scene::paint_texture`.
    virtual TextureHandle import_native_texture(const NativeTextureImportDesc& /*desc*/) {
        return {};
    }

    virtual void release_imported_texture(TextureHandle& tex) {
        if (tex.imported) {
            destroy_texture(tex);
        }
    }

    // Returns the underlying native texture object (`VkImage`, `ID3D11Texture2D*`, or `GLuint` cast to `void*`).
    virtual void* native_texture_resource(TextureHandle /*tex*/) const { return nullptr; }

    // Returns the offscreen render target handle (`ID3D11RenderTargetView*`, `VkImageView`, or `GLuint` FBO)
    // when the texture was created with `TextureUsage::RenderTarget`.
    virtual void* native_texture_render_target(TextureHandle /*tex*/) const { return nullptr; }

private:
    uint32_t epoch_ = 1;
};

} // namespace prismaui
