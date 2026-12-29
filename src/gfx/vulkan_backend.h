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

namespace prismaui {

// Native Khronos Vulkan 1.1 single-pass atomic renderer (`VkSwapchainKHR` and headless offscreen mode).
// Dynamically loads `vulkan-1.dll` (Windows) or `libvulkan.so.1` (Linux) per device state with zero global singletons.
// Multiple `VulkanBackend` surfaces within one `App` can share a single `SharedVulkanState` (`VkDevice`)
// so textures, `RGBA16F` brush render targets, and imported `VkImageView` handles render across floating OS windows zero-copy.
class VulkanBackend final : public Renderer, public GpuContext {
public:
    struct VkDispatch;

    struct GpuTextureEntry {
        vk::VkImage image = 0;
        vk::VkDeviceMemory memory = 0;
        vk::VkImageView view = 0;
        vk::VkDescriptorPool pool = 0;
        vk::VkDescriptorSet desc_linear = 0;
        vk::VkDescriptorSet desc_nearest = 0;
        int width = 0;
        int height = 0;
        TextureFormat format = TextureFormat::Rgba8Unorm;
        bool initialized = false;
        bool imported = false;
    };

    struct PoolTracker {
        vk::VkDescriptorPool pool = 0;
        uint32_t allocated = 0;
    };

    struct SharedVulkanState final : public SharedGpuDevice {
        void* loader_lib = nullptr;
        std::unique_ptr<VkDispatch> vk;
        vk::VkInstance instance = nullptr;
        vk::VkPhysicalDevice phys_dev = nullptr;
        vk::VkDevice device = nullptr;
        vk::VkQueue queue = nullptr;
        uint32_t queue_family = 0;
        vk::VkPhysicalDeviceMemoryProperties mem_props{};
        std::string backend_label = "Vulkan 1.1";

        vk::VkSampler linear_sampler = 0;
        vk::VkSampler nearest_sampler = 0;
        vk::VkDescriptorSetLayout tex_set_layout = 0;
        vk::VkPipelineLayout no_tex_layout = 0;
        vk::VkPipelineLayout tex_layout = 0;

        std::vector<PoolTracker> desc_pools;
        uint64_t next_tex_id = 1;
        std::unordered_map<uint64_t, GpuTextureEntry> textures;
        std::vector<std::function<void()>> teardown_callbacks;

        SharedVulkanState();
        ~SharedVulkanState() override;

        GpuBackendKind backend_kind() const override { return GpuBackendKind::Vulkan; }
        void* native_device() const override { return device; }
    };

    VulkanBackend();
    ~VulkanBackend() override;

#ifdef _WIN32
    bool initialize_win32(void* hinstance, void* hwnd, int phys_w, int phys_h,
                          std::shared_ptr<SharedGpuDevice> shared_dev = nullptr);
#endif
#ifdef __linux__
    bool initialize_x11(void* x11_display, unsigned long x11_window, int phys_w, int phys_h,
                        std::shared_ptr<SharedGpuDevice> shared_dev = nullptr);
    bool initialize_wayland(void* wl_display, void* wl_surface, int phys_w, int phys_h,
                            std::shared_ptr<SharedGpuDevice> shared_dev = nullptr);
#endif
    bool initialize_headless(int phys_w, int phys_h,
                             std::shared_ptr<SharedGpuDevice> shared_dev = nullptr);

    // Copies the most recently rendered headless RGBA8 frame into `out_rgba8` (`width * height * 4` bytes).
    bool readback_rgba8(std::vector<uint8_t>& out_rgba8);

    // Renderer
    GpuContext& gpu() override { return *this; }
    void resize(int phys_w, int phys_h) override;
    void render(const Scene& scene, Color clear_color, float dpi_scale) override;
    Status present(bool vsync) override;

    // GpuContext
    GpuBackendKind backend_kind() const override { return GpuBackendKind::Vulkan; }
    const char* backend_name() const override { return shared_ ? shared_->backend_label.c_str() : "Vulkan 1.1"; }
    void* native_device() const override { return device_; }
    void* native_context() const override { return queue_; }
    void* active_render_encoder() const override { return active_cmd_; }
    bool get_native_vulkan_handles(NativeVulkanHandles& out) const override;
    void add_device_teardown_callback(std::function<void()> cb) override;
    std::shared_ptr<SharedGpuDevice> shared_device() const override { return shared_; }

    TextureHandle create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) override;
    bool update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                              const uint8_t* rgba8, int stride_bytes) override;
    void destroy_texture(TextureHandle& tex) override;

    TextureHandle create_texture(const TextureDesc& desc) override;
    bool update_texture(TextureHandle tex, int x, int y, int w, int h,
                        const void* data, int stride_bytes) override;
    TextureHandle import_native_texture(const NativeTextureImportDesc& desc) override;
    void release_imported_texture(TextureHandle& tex) override;
    void* native_texture_resource(TextureHandle tex) const override;
    void* native_texture_render_target(TextureHandle tex) const override;

    uint32_t last_draw_call_count() const { return last_draw_calls_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    static constexpr size_t kMaxFramesInFlight = 2;

    struct ClipStatePx {
        Rect scissor{};
        Rect r0_rect{};
        Corners r0_radii{};
        Rect r1_rect{};
        Corners r1_radii{};
    };

    struct alignas(16) PushConstants {
        float viewport[4];
        float clip_rect[4];
        float clip_radii[4];
        float outer_clip_rect[4];
        float outer_clip_radii[4];
        float extra0[4];
        float extra1[4];
    };

    struct QuadInstance {
        float rect[4];
        float inner_rect[4];
        float bg_start[4];
        float bg_end[4];
        float border_color[4];
        float radii[4];
        float params[4];
    };
    static_assert(sizeof(QuadInstance) == 112);

    struct TexInstance {
        float corners01[4];
        float corners23[4];
        float uv_rect[4];
        float tint[4];
        float params[4];
    };
    static_assert(sizeof(TexInstance) == 80);

    struct MeshVertex {
        float pos[2];
        float color[4];
    };

    struct DrawOp {
        enum Kind : uint8_t { Quad, Tex, Msdf, Line, Mesh, PushL, PopL, Custom } kind = Quad;
        uint32_t clip_id = 0;
        size_t vb_byte_offset = 0;
        uint32_t vertex_count = 0;
        uint32_t instance_count = 1;
        vk::VkDescriptorSet desc_set = 0;
        float line_seg[4]{};
        float line_col[4]{};
        float line_thick = 1.0f;
        float layer_opacity = 1.0f;
        size_t layer_slot = 0;
        CustomGpuDrawHandle custom_cb;
        Rect custom_bounds_px{};
    };

    struct ActiveLayerState {
        size_t slot = 0;
        float opacity = 1.0f;
        uint32_t parent_clip_id = 0;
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

    bool attach_shared_device(const std::shared_ptr<SharedGpuDevice>& candidate, bool require_surface_support);
    void sync_shared_aliases();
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
    vk::VkDescriptorPool obtain_descriptor_pool(uint32_t count = 2);
    void release_descriptor_pool_slots(vk::VkDescriptorPool pool, uint32_t count);
    bool exec_one_shot(const std::function<void(vk::VkCommandBuffer)>& record_fn);

    std::shared_ptr<SharedVulkanState> shared_;
    VkDispatch* vk_ = nullptr;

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

    vk::VkFormat target_format_ = vk::VK_FORMAT_B8G8R8A8_UNORM;
    vk::VkColorSpaceKHR target_colorspace_ = vk::VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    vk::VkSwapchainKHR swapchain_ = 0;
    std::vector<vk::VkImage> swapchain_images_;
    std::vector<vk::VkImageView> swapchain_views_;
    std::vector<vk::VkFramebuffer> swapchain_fbs_;
    std::vector<vk::VkSemaphore> swapchain_render_done_;

    vk::VkImage headless_image_ = 0;
    vk::VkDeviceMemory headless_mem_ = 0;
    vk::VkImageView headless_view_ = 0;
    vk::VkFramebuffer headless_fb_ = 0;

    vk::VkCommandPool cmd_pool_ = 0;
    FrameSlot frames_[kMaxFramesInFlight]{};
    vk::VkCommandBuffer active_cmd_ = nullptr;
    vk::VkFence active_fence_ = 0;

    vk::VkRenderPass clear_render_pass_ = 0;
    vk::VkRenderPass load_render_pass_ = 0;

    vk::VkPipeline quad_pipe_ = 0;
    vk::VkPipeline tex_pipe_ = 0;
    vk::VkPipeline msdf_pipe_ = 0;
    vk::VkPipeline line_pipe_ = 0;
    vk::VkPipeline mesh_pipe_ = 0;

    std::vector<LayerTarget> layer_pool_;
    TextureHandle cpu_upload_tex_{};

    std::vector<uint8_t> vb_staging_;
    std::vector<DrawOp> draw_ops_;
    std::vector<MeshVertex> mesh_scratch_;
    std::vector<ClipStatePx> scaled_clips_;
    std::vector<uint32_t> cmd_order_;
    SceneCoalesceScratch coalesce_scratch_;
    std::vector<ActiveLayerState> active_layers_scratch_;
    std::vector<size_t> fb_stack_scratch_;
};

} // namespace prismaui

#endif // _WIN32 || __linux__
