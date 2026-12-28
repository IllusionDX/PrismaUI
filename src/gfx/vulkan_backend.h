#pragma once

#if defined(_WIN32) || defined(__linux__)

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "renderer.h"
#include "vulkan_abi.h"

namespace pui {

/// Native Khronos Vulkan 1.1 single-pass atomic renderer (`VkSwapchainKHR` + headless offscreen mode).
/// - Dynamically loads `vulkan-1.dll` (Windows) or `libvulkan.so.1` (Linux) per instance (zero singletons,
///   zero build-time dependency on external Vulkan SDK libraries).
/// - Supports Win32 (`VK_KHR_win32_surface`), X11 (`VK_KHR_xlib_surface`), Wayland (`VK_KHR_wayland_surface`),
///   and headless offscreen rendering (`initialize_headless` + `readback_rgba8`) for CI/unit testing.
/// - Implements full feature parity: 4-corner SDF quads, gradients + IGN dither, outer & inset analytical shadows,
///   dual nested rounded SDF clips, straight & premultiplied RGBA8 textures, MSDF icons, anti-aliased lines,
///   vector `PathBuilder` `TriangleMesh`, true offscreen `PushLayer`/`PopLayer` group opacity compositing,
///   and `CustomGpuDraw` (`active_render_encoder()` returns `VkCommandBuffer`).
class VulkanBackend final : public Renderer, public GpuContext {
public:
    VulkanBackend();
    ~VulkanBackend() override;

#ifdef _WIN32
    bool initialize_win32(void* hinstance, void* hwnd, int phys_w, int phys_h);
#endif
#ifdef __linux__
    bool initialize_x11(void* x11_display, unsigned long x11_window, int phys_w, int phys_h);
    bool initialize_wayland(void* wl_display, void* wl_surface, int phys_w, int phys_h);
#endif
    bool initialize_headless(int phys_w, int phys_h);

    /// Copies the most recently rendered headless RGBA8 frame into `out_rgba8` (`width * height * 4` bytes).
    bool readback_rgba8(std::vector<uint8_t>& out_rgba8);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::Vulkan; }
    const char* backend_name() const override { return backend_label_.c_str(); }
    void* native_device() const override { return device_; }
    void* native_context() const override { return queue_; }
    void* active_render_encoder() const override { return active_cmd_; }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

    uint32_t last_draw_call_count() const { return last_draw_calls_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    static constexpr size_t kMaxFramesInFlight = 2;

    struct VkDispatch;

    struct ClipStatePx {
        Rect scissor{};
        Rect r0_rect{};
        Corners r0_radii{};
        Rect r1_rect{};
        Corners r1_radii{};
    };

    struct alignas(16) PushConstants {
        float viewport[4];         // x=w, y=h, z=line_thickness, w=0
        float clip_rect[4];
        float clip_radii[4];
        float outer_clip_rect[4];
        float outer_clip_radii[4];
        float extra0[4];           // line segment (ax, ay, bx, by)
        float extra1[4];           // line color (r, g, b, a)
    };

    struct QuadVertex {
        float pos[2];
        float uv[2];
        float rect[4];
        float inner_rect[4];
        float bg_start[4];
        float bg_end[4];
        float border_color[4];
        float radii[4];
        float params[4];
    };

    struct TexVertex {
        float pos[2];
        float uv[2];
        float tint[4];
        float params[4];
    };

    struct MeshVertex {
        float pos[2];
        float color[4];
    };

    struct GpuTextureEntry {
        vk::VkImage image = 0;
        vk::VkDeviceMemory memory = 0;
        vk::VkImageView view = 0;
        vk::VkDescriptorPool pool = 0;
        vk::VkDescriptorSet desc_linear = 0;
        vk::VkDescriptorSet desc_nearest = 0;
        int width = 0;
        int height = 0;
        bool initialized = false;
    };

    struct LayerTarget {
        vk::VkImage image = 0;
        vk::VkDeviceMemory memory = 0;
        vk::VkImageView view = 0;
        vk::VkFramebuffer fb = 0;
        vk::VkDescriptorPool pool = 0;
        vk::VkDescriptorSet desc_set = 0;
        int width = 0;
        int height = 0;
    };

    struct FrameSlot {
        vk::VkCommandBuffer cmd = nullptr;
        vk::VkFence in_flight = 0;
        vk::VkSemaphore img_avail = 0;
        vk::VkSemaphore render_done = 0;
        vk::VkBuffer vb = 0;
        vk::VkDeviceMemory vb_mem = 0;
        void* vb_mapped = nullptr;
        size_t vb_capacity = 0;
    };

    bool load_loader();
    bool create_instance(const std::vector<const char*>& exts);
    bool pick_device_and_create(bool require_swapchain);
    bool create_render_passes();
    bool create_pipelines();
    bool create_frame_slots();
    bool recreate_swapchain(bool vsync);
    void destroy_swapchain();
    bool create_headless_target();
    void destroy_headless_target();
    void destroy_layer_pool();
    bool ensure_layer_target(size_t idx);
    bool ensure_vb_capacity(FrameSlot& slot, size_t needed_bytes);
    uint32_t find_memory_type(uint32_t type_filter, vk::VkFlags properties) const;
    bool create_buffer(vk::VkDeviceSize size, vk::VkFlags usage, vk::VkFlags mem_props,
                       vk::VkBuffer& out_buf, vk::VkDeviceMemory& out_mem) const;
    vk::VkDescriptorPool obtain_descriptor_pool();
    bool exec_one_shot(const std::function<void(vk::VkCommandBuffer)>& record_fn);

    void* loader_lib_ = nullptr;
    std::unique_ptr<VkDispatch> vk_;

    vk::VkInstance instance_ = nullptr;
    vk::VkSurfaceKHR surface_ = 0;
    vk::VkPhysicalDevice phys_dev_ = nullptr;
    vk::VkDevice device_ = nullptr;
    vk::VkQueue queue_ = nullptr;
    uint32_t queue_family_ = 0;
    vk::VkPhysicalDeviceMemoryProperties mem_props_{};

    bool headless_ = false;
    bool swapchain_dirty_ = false;
    bool current_vsync_ = true;
    bool frame_ready_to_present_ = false;
    bool device_lost_ = false;
    uint32_t acquired_image_idx_ = 0;
    size_t current_frame_ = 0;

    int width_ = 1;
    int height_ = 1;
    uint32_t last_draw_calls_ = 0;
    std::string backend_label_ = "Vulkan 1.1";

    vk::VkFormat target_format_ = vk::VK_FORMAT_B8G8R8A8_UNORM;
    vk::VkColorSpaceKHR target_colorspace_ = vk::VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    vk::VkSwapchainKHR swapchain_ = 0;
    std::vector<vk::VkImage> swapchain_images_;
    std::vector<vk::VkImageView> swapchain_views_;
    std::vector<vk::VkFramebuffer> swapchain_fbs_;

    // Headless target
    vk::VkImage headless_image_ = 0;
    vk::VkDeviceMemory headless_mem_ = 0;
    vk::VkImageView headless_view_ = 0;
    vk::VkFramebuffer headless_fb_ = 0;

    vk::VkCommandPool cmd_pool_ = 0;
    FrameSlot frames_[kMaxFramesInFlight]{};
    vk::VkCommandBuffer active_cmd_ = nullptr;

    vk::VkRenderPass clear_render_pass_ = 0;
    vk::VkRenderPass load_render_pass_ = 0;
    vk::VkSampler linear_sampler_ = 0;
    vk::VkSampler nearest_sampler_ = 0;
    vk::VkDescriptorSetLayout tex_set_layout_ = 0;
    vk::VkPipelineLayout no_tex_layout_ = 0;
    vk::VkPipelineLayout tex_layout_ = 0;

    vk::VkPipeline quad_pipe_ = 0;
    vk::VkPipeline tex_pipe_ = 0;
    vk::VkPipeline msdf_pipe_ = 0;
    vk::VkPipeline line_pipe_ = 0;
    vk::VkPipeline mesh_pipe_ = 0;

    struct PoolTracker {
        vk::VkDescriptorPool pool = 0;
        uint32_t allocated = 0;
    };
    std::vector<PoolTracker> desc_pools_;
    std::vector<LayerTarget> layer_pool_;

    uint64_t next_tex_id_ = 1;
    std::unordered_map<uint64_t, GpuTextureEntry> textures_;
    TextureHandle cpu_upload_tex_{};
};

} // namespace pui

#endif // _WIN32 || __linux__
