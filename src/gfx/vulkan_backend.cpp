#if defined(_WIN32) || defined(__linux__)

#include "vulkan_backend.h"
#include "vulkan_shaders_spv.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace prismaui {

namespace {

inline bool rect_close(Rect a, Rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

inline bool corners_close(Corners a, Corners b) {
    return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
}

inline size_t align_up(size_t val, size_t alignment) {
    return (val + alignment - 1) & ~(alignment - 1);
}

} // namespace

struct VulkanBackend::VkDispatch {
    vk::PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
    vk::PFN_vkCreateInstance vkCreateInstance = nullptr;
    vk::PFN_vkDestroyInstance vkDestroyInstance = nullptr;
    vk::PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices = nullptr;
    vk::PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties = nullptr;
    vk::PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties = nullptr;
    vk::PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties = nullptr;
    vk::PFN_vkCreateDevice vkCreateDevice = nullptr;
    vk::PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr = nullptr;

    vk::PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR = nullptr;
    vk::PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR = nullptr;
    vk::PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR = nullptr;
    vk::PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR = nullptr;
    vk::PFN_vkGetPhysicalDeviceSurfacePresentModesKHR vkGetPhysicalDeviceSurfacePresentModesKHR = nullptr;
    vk::PFN_vkCreateWin32SurfaceKHR vkCreateWin32SurfaceKHR = nullptr;
    vk::PFN_vkCreateXlibSurfaceKHR vkCreateXlibSurfaceKHR = nullptr;
    vk::PFN_vkCreateWaylandSurfaceKHR vkCreateWaylandSurfaceKHR = nullptr;

    vk::PFN_vkDestroyDevice vkDestroyDevice = nullptr;
    vk::PFN_vkGetDeviceQueue vkGetDeviceQueue = nullptr;
    vk::PFN_vkDeviceWaitIdle vkDeviceWaitIdle = nullptr;
    vk::PFN_vkQueueSubmit vkQueueSubmit = nullptr;
    vk::PFN_vkQueueWaitIdle vkQueueWaitIdle = nullptr;

    vk::PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR = nullptr;
    vk::PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR = nullptr;
    vk::PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR = nullptr;
    vk::PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR = nullptr;
    vk::PFN_vkQueuePresentKHR vkQueuePresentKHR = nullptr;

    vk::PFN_vkAllocateMemory vkAllocateMemory = nullptr;
    vk::PFN_vkFreeMemory vkFreeMemory = nullptr;
    vk::PFN_vkMapMemory vkMapMemory = nullptr;
    vk::PFN_vkUnmapMemory vkUnmapMemory = nullptr;

    vk::PFN_vkCreateBuffer vkCreateBuffer = nullptr;
    vk::PFN_vkDestroyBuffer vkDestroyBuffer = nullptr;
    vk::PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements = nullptr;
    vk::PFN_vkBindBufferMemory vkBindBufferMemory = nullptr;

    vk::PFN_vkCreateImage vkCreateImage = nullptr;
    vk::PFN_vkDestroyImage vkDestroyImage = nullptr;
    vk::PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements = nullptr;
    vk::PFN_vkBindImageMemory vkBindImageMemory = nullptr;
    vk::PFN_vkCreateImageView vkCreateImageView = nullptr;
    vk::PFN_vkDestroyImageView vkDestroyImageView = nullptr;

    vk::PFN_vkCreateShaderModule vkCreateShaderModule = nullptr;
    vk::PFN_vkDestroyShaderModule vkDestroyShaderModule = nullptr;
    vk::PFN_vkCreateSampler vkCreateSampler = nullptr;
    vk::PFN_vkDestroySampler vkDestroySampler = nullptr;

    vk::PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout = nullptr;
    vk::PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout = nullptr;
    vk::PFN_vkCreateDescriptorPool vkCreateDescriptorPool = nullptr;
    vk::PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool = nullptr;
    vk::PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets = nullptr;
    vk::PFN_vkFreeDescriptorSets vkFreeDescriptorSets = nullptr;
    vk::PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets = nullptr;

    vk::PFN_vkCreatePipelineLayout vkCreatePipelineLayout = nullptr;
    vk::PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout = nullptr;
    vk::PFN_vkCreateRenderPass vkCreateRenderPass = nullptr;
    vk::PFN_vkDestroyRenderPass vkDestroyRenderPass = nullptr;
    vk::PFN_vkCreateFramebuffer vkCreateFramebuffer = nullptr;
    vk::PFN_vkDestroyFramebuffer vkDestroyFramebuffer = nullptr;
    vk::PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines = nullptr;
    vk::PFN_vkDestroyPipeline vkDestroyPipeline = nullptr;

    vk::PFN_vkCreateCommandPool vkCreateCommandPool = nullptr;
    vk::PFN_vkDestroyCommandPool vkDestroyCommandPool = nullptr;
    vk::PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers = nullptr;
    vk::PFN_vkFreeCommandBuffers vkFreeCommandBuffers = nullptr;
    vk::PFN_vkResetCommandBuffer vkResetCommandBuffer = nullptr;
    vk::PFN_vkBeginCommandBuffer vkBeginCommandBuffer = nullptr;
    vk::PFN_vkEndCommandBuffer vkEndCommandBuffer = nullptr;

    vk::PFN_vkCreateFence vkCreateFence = nullptr;
    vk::PFN_vkDestroyFence vkDestroyFence = nullptr;
    vk::PFN_vkWaitForFences vkWaitForFences = nullptr;
    vk::PFN_vkResetFences vkResetFences = nullptr;
    vk::PFN_vkCreateSemaphore vkCreateSemaphore = nullptr;
    vk::PFN_vkDestroySemaphore vkDestroySemaphore = nullptr;

    vk::PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass = nullptr;
    vk::PFN_vkCmdEndRenderPass vkCmdEndRenderPass = nullptr;
    vk::PFN_vkCmdBindPipeline vkCmdBindPipeline = nullptr;
    vk::PFN_vkCmdSetViewport vkCmdSetViewport = nullptr;
    vk::PFN_vkCmdSetScissor vkCmdSetScissor = nullptr;
    vk::PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers = nullptr;
    vk::PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets = nullptr;
    vk::PFN_vkCmdPushConstants vkCmdPushConstants = nullptr;
    vk::PFN_vkCmdDraw vkCmdDraw = nullptr;
    vk::PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier = nullptr;
    vk::PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage = nullptr;
    vk::PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer = nullptr;
};

VulkanBackend::SharedVulkanState::SharedVulkanState()
    : vk(std::make_unique<VkDispatch>()) {}

VulkanBackend::SharedVulkanState::~SharedVulkanState() {
    if (device && vk && vk->vkDeviceWaitIdle) {
        vk->vkDeviceWaitIdle(device);
    }
    for (auto it = teardown_callbacks.rbegin(); it != teardown_callbacks.rend(); ++it) {
        if (*it) (*it)();
    }
    teardown_callbacks.clear();
    if (device && vk) {
        for (auto& kv : textures) {
            auto& e = kv.second;
            if (!e.imported) {
                if (e.view) vk->vkDestroyImageView(device, e.view, nullptr);
                if (e.image) vk->vkDestroyImage(device, e.image, nullptr);
                if (e.memory) vk->vkFreeMemory(device, e.memory, nullptr);
            }
        }
        textures.clear();

        for (auto& pt : desc_pools) {
            if (pt.pool) vk->vkDestroyDescriptorPool(device, pt.pool, nullptr);
        }
        desc_pools.clear();

        if (no_tex_layout) vk->vkDestroyPipelineLayout(device, no_tex_layout, nullptr);
        if (tex_layout) vk->vkDestroyPipelineLayout(device, tex_layout, nullptr);
        if (tex_set_layout) vk->vkDestroyDescriptorSetLayout(device, tex_set_layout, nullptr);
        if (linear_sampler) vk->vkDestroySampler(device, linear_sampler, nullptr);
        if (nearest_sampler) vk->vkDestroySampler(device, nearest_sampler, nullptr);
        vk->vkDestroyDevice(device, nullptr);
        device = nullptr;
    }
    if (instance && vk && vk->vkDestroyInstance) {
        vk->vkDestroyInstance(instance, nullptr);
        instance = nullptr;
    }
    if (loader_lib) {
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(loader_lib));
#else
        dlclose(loader_lib);
#endif
        loader_lib = nullptr;
    }
}

VulkanBackend::VulkanBackend()
    : shared_(std::make_shared<SharedVulkanState>())
    , vk_(shared_->vk.get()) {}

VulkanBackend::~VulkanBackend() {
    if (device_ && vk_ && vk_->vkDeviceWaitIdle) {
        vk_->vkDeviceWaitIdle(device_);
    }

    destroy_texture(cpu_upload_tex_);
    destroy_layer_pool();
    destroy_headless_target();
    destroy_swapchain();

    if (device_ && vk_) {
        for (size_t i = 0; i < kMaxFramesInFlight; ++i) {
            auto& f = frames_[i];
            if (f.vb_mapped && f.vb_mem) vk_->vkUnmapMemory(device_, f.vb_mem);
            if (f.vb) vk_->vkDestroyBuffer(device_, f.vb, nullptr);
            if (f.vb_mem) vk_->vkFreeMemory(device_, f.vb_mem, nullptr);
            if (f.in_flight) vk_->vkDestroyFence(device_, f.in_flight, nullptr);
            if (f.img_avail) vk_->vkDestroySemaphore(device_, f.img_avail, nullptr);
            if (f.render_done) vk_->vkDestroySemaphore(device_, f.render_done, nullptr);
        }
        if (quad_pipe_) vk_->vkDestroyPipeline(device_, quad_pipe_, nullptr);
        if (tex_pipe_) vk_->vkDestroyPipeline(device_, tex_pipe_, nullptr);
        if (msdf_pipe_) vk_->vkDestroyPipeline(device_, msdf_pipe_, nullptr);
        if (line_pipe_) vk_->vkDestroyPipeline(device_, line_pipe_, nullptr);
        if (mesh_pipe_) vk_->vkDestroyPipeline(device_, mesh_pipe_, nullptr);
        if (clear_render_pass_) vk_->vkDestroyRenderPass(device_, clear_render_pass_, nullptr);
        if (load_render_pass_) vk_->vkDestroyRenderPass(device_, load_render_pass_, nullptr);
        if (cmd_pool_) vk_->vkDestroyCommandPool(device_, cmd_pool_, nullptr);
    }

    // Destroy the per-window `VkSurfaceKHR` before releasing `shared_` so `VkInstance` outlives the surface.
    if (instance_ && surface_ && vk_ && vk_->vkDestroySurfaceKHR) {
        vk_->vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = 0;
    }

    device_ = nullptr;
    instance_ = nullptr;
    vk_ = nullptr;
    shared_.reset();
}

void VulkanBackend::sync_shared_aliases() {
    if (!shared_) return;
    vk_ = shared_->vk.get();
    instance_ = shared_->instance;
    phys_dev_ = shared_->phys_dev;
    device_ = shared_->device;
    queue_ = shared_->queue;
    queue_family_ = shared_->queue_family;
    mem_props_ = shared_->mem_props;
}

bool VulkanBackend::attach_shared_device(const std::shared_ptr<SharedGpuDevice>& candidate,
                                         bool require_surface_support) {
    auto sv = std::dynamic_pointer_cast<SharedVulkanState>(candidate);
    if (!sv || !sv->device || !sv->instance || !sv->vk) return false;
    shared_ = std::move(sv);
    sync_shared_aliases();
    if (require_surface_support && surface_) {
        vk::VkBool32 present_ok = vk::kVK_FALSE;
        if (!vk_->vkGetPhysicalDeviceSurfaceSupportKHR ||
            vk_->vkGetPhysicalDeviceSurfaceSupportKHR(phys_dev_, queue_family_, surface_, &present_ok) != vk::VK_SUCCESS ||
            !present_ok) {
            return false;
        }
    }
    return true;
}

bool VulkanBackend::load_loader() {
    if (shared_->loader_lib) return true;
#ifdef _WIN32
    HMODULE mod = LoadLibraryW(L"vulkan-1.dll");
    if (!mod) return false;
    shared_->loader_lib = mod;
    vk_->vkGetInstanceProcAddr = reinterpret_cast<vk::PFN_vkGetInstanceProcAddr>(
        reinterpret_cast<void*>(GetProcAddress(mod, "vkGetInstanceProcAddr")));
#else
    void* mod = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!mod) mod = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!mod) return false;
    shared_->loader_lib = mod;
    vk_->vkGetInstanceProcAddr = reinterpret_cast<vk::PFN_vkGetInstanceProcAddr>(
        dlsym(mod, "vkGetInstanceProcAddr"));
#endif
    if (!vk_->vkGetInstanceProcAddr) return false;
    vk_->vkCreateInstance = reinterpret_cast<vk::PFN_vkCreateInstance>(
        reinterpret_cast<void*>(vk_->vkGetInstanceProcAddr(nullptr, "vkCreateInstance")));
    return vk_->vkCreateInstance != nullptr;
}

bool VulkanBackend::create_instance(const std::vector<const char*>& exts) {
    if (!load_loader()) return false;

    vk::VkApplicationInfo app{};
    app.sType = vk::VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "PrismaUI";
    app.applicationVersion = vk::make_version(1, 0, 0);
    app.pEngineName = "PrismaUI";
    app.engineVersion = vk::make_version(1, 0, 0);
    app.apiVersion = vk::make_version(1, 1, 0);

    vk::VkInstanceCreateInfo ci{};
    ci.sType = vk::VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.empty() ? nullptr : exts.data();

    if (vk_->vkCreateInstance(&ci, nullptr, &instance_) != vk::VK_SUCCESS) {
        app.apiVersion = vk::make_version(1, 0, 0);
        if (vk_->vkCreateInstance(&ci, nullptr, &instance_) != vk::VK_SUCCESS) {
            return false;
        }
    }

    auto load_inst = [&](auto& fn, const char* name) -> bool {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(
            reinterpret_cast<void*>(vk_->vkGetInstanceProcAddr(instance_, name)));
        return fn != nullptr;
    };

    bool ok = true;
    ok &= load_inst(vk_->vkDestroyInstance, "vkDestroyInstance");
    ok &= load_inst(vk_->vkEnumeratePhysicalDevices, "vkEnumeratePhysicalDevices");
    ok &= load_inst(vk_->vkGetPhysicalDeviceProperties, "vkGetPhysicalDeviceProperties");
    ok &= load_inst(vk_->vkGetPhysicalDeviceQueueFamilyProperties, "vkGetPhysicalDeviceQueueFamilyProperties");
    ok &= load_inst(vk_->vkGetPhysicalDeviceMemoryProperties, "vkGetPhysicalDeviceMemoryProperties");
    ok &= load_inst(vk_->vkCreateDevice, "vkCreateDevice");
    ok &= load_inst(vk_->vkGetDeviceProcAddr, "vkGetDeviceProcAddr");

    if (!exts.empty()) {
        load_inst(vk_->vkDestroySurfaceKHR, "vkDestroySurfaceKHR");
        load_inst(vk_->vkGetPhysicalDeviceSurfaceSupportKHR, "vkGetPhysicalDeviceSurfaceSupportKHR");
        load_inst(vk_->vkGetPhysicalDeviceSurfaceCapabilitiesKHR, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        load_inst(vk_->vkGetPhysicalDeviceSurfaceFormatsKHR, "vkGetPhysicalDeviceSurfaceFormatsKHR");
        load_inst(vk_->vkGetPhysicalDeviceSurfacePresentModesKHR, "vkGetPhysicalDeviceSurfacePresentModesKHR");
        load_inst(vk_->vkCreateWin32SurfaceKHR, "vkCreateWin32SurfaceKHR");
        load_inst(vk_->vkCreateXlibSurfaceKHR, "vkCreateXlibSurfaceKHR");
        load_inst(vk_->vkCreateWaylandSurfaceKHR, "vkCreateWaylandSurfaceKHR");
    }
    shared_->instance = instance_;
    return ok;
}

bool VulkanBackend::pick_device_and_create(bool require_swapchain) {
    uint32_t dev_count = 0;
    if (vk_->vkEnumeratePhysicalDevices(instance_, &dev_count, nullptr) != vk::VK_SUCCESS || dev_count == 0) {
        return false;
    }
    std::vector<vk::VkPhysicalDevice> devs(dev_count);
    vk_->vkEnumeratePhysicalDevices(instance_, &dev_count, devs.data());

    int best_score = -1;
    vk::VkPhysicalDevice chosen_pd = nullptr;
    uint32_t chosen_qf = 0;
    std::string chosen_name;

    for (vk::VkPhysicalDevice pd : devs) {
        vk::VkPhysicalDeviceProperties props{};
        vk_->vkGetPhysicalDeviceProperties(pd, &props);

        uint32_t qf_count = 0;
        vk_->vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, nullptr);
        if (qf_count == 0) continue;
        std::vector<vk::VkQueueFamilyProperties> qfs(qf_count);
        vk_->vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, qfs.data());

        for (uint32_t i = 0; i < qf_count; ++i) {
            if (!(qfs[i].queueFlags & vk::kVK_QUEUE_GRAPHICS_BIT)) continue;
            if (require_swapchain) {
                vk::VkBool32 present_ok = vk::kVK_FALSE;
                if (!vk_->vkGetPhysicalDeviceSurfaceSupportKHR ||
                    vk_->vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface_, &present_ok) != vk::VK_SUCCESS ||
                    !present_ok) {
                    continue;
                }
            }
            int score = 10;
            if (props.deviceType == vk::VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 100;
            else if (props.deviceType == vk::VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 80;
            else if (props.deviceType == vk::VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) score = 50;
            else if (props.deviceType == vk::VK_PHYSICAL_DEVICE_TYPE_CPU) score = 20;
            if (qfs[i].queueFlags & vk::kVK_QUEUE_COMPUTE_BIT) score += 10;

            if (score > best_score) {
                best_score = score;
                chosen_pd = pd;
                chosen_qf = i;
                chosen_name = props.deviceName;
            }
        }
    }

    if (!chosen_pd) return false;
    phys_dev_ = chosen_pd;
    queue_family_ = chosen_qf;
    vk_->vkGetPhysicalDeviceMemoryProperties(phys_dev_, &mem_props_);
    shared_->backend_label = std::string("Vulkan 1.1 (") + chosen_name + ")";

    const float prio = 1.0f;
    vk::VkDeviceQueueCreateInfo qci{};
    qci.sType = vk::VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queue_family_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    std::vector<const char*> dev_exts;
    if (require_swapchain) {
        dev_exts.push_back("VK_KHR_swapchain");
    }

    vk::VkDeviceCreateInfo dci{};
    dci.sType = vk::VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<uint32_t>(dev_exts.size());
    dci.ppEnabledExtensionNames = dev_exts.empty() ? nullptr : dev_exts.data();

    if (vk_->vkCreateDevice(phys_dev_, &dci, nullptr, &device_) != vk::VK_SUCCESS) {
        return false;
    }

    auto load_dev = [&](auto& fn, const char* name) -> bool {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(
            reinterpret_cast<void*>(vk_->vkGetDeviceProcAddr(device_, name)));
        return fn != nullptr;
    };

    bool ok = true;
    ok &= load_dev(vk_->vkDestroyDevice, "vkDestroyDevice");
    ok &= load_dev(vk_->vkGetDeviceQueue, "vkGetDeviceQueue");
    ok &= load_dev(vk_->vkDeviceWaitIdle, "vkDeviceWaitIdle");
    ok &= load_dev(vk_->vkQueueSubmit, "vkQueueSubmit");
    ok &= load_dev(vk_->vkQueueWaitIdle, "vkQueueWaitIdle");

    if (require_swapchain) {
        ok &= load_dev(vk_->vkCreateSwapchainKHR, "vkCreateSwapchainKHR");
        ok &= load_dev(vk_->vkDestroySwapchainKHR, "vkDestroySwapchainKHR");
        ok &= load_dev(vk_->vkGetSwapchainImagesKHR, "vkGetSwapchainImagesKHR");
        ok &= load_dev(vk_->vkAcquireNextImageKHR, "vkAcquireNextImageKHR");
        ok &= load_dev(vk_->vkQueuePresentKHR, "vkQueuePresentKHR");
    }

    ok &= load_dev(vk_->vkAllocateMemory, "vkAllocateMemory");
    ok &= load_dev(vk_->vkFreeMemory, "vkFreeMemory");
    ok &= load_dev(vk_->vkMapMemory, "vkMapMemory");
    ok &= load_dev(vk_->vkUnmapMemory, "vkUnmapMemory");

    ok &= load_dev(vk_->vkCreateBuffer, "vkCreateBuffer");
    ok &= load_dev(vk_->vkDestroyBuffer, "vkDestroyBuffer");
    ok &= load_dev(vk_->vkGetBufferMemoryRequirements, "vkGetBufferMemoryRequirements");
    ok &= load_dev(vk_->vkBindBufferMemory, "vkBindBufferMemory");

    ok &= load_dev(vk_->vkCreateImage, "vkCreateImage");
    ok &= load_dev(vk_->vkDestroyImage, "vkDestroyImage");
    ok &= load_dev(vk_->vkGetImageMemoryRequirements, "vkGetImageMemoryRequirements");
    ok &= load_dev(vk_->vkBindImageMemory, "vkBindImageMemory");
    ok &= load_dev(vk_->vkCreateImageView, "vkCreateImageView");
    ok &= load_dev(vk_->vkDestroyImageView, "vkDestroyImageView");

    ok &= load_dev(vk_->vkCreateShaderModule, "vkCreateShaderModule");
    ok &= load_dev(vk_->vkDestroyShaderModule, "vkDestroyShaderModule");
    ok &= load_dev(vk_->vkCreateSampler, "vkCreateSampler");
    ok &= load_dev(vk_->vkDestroySampler, "vkDestroySampler");

    ok &= load_dev(vk_->vkCreateDescriptorSetLayout, "vkCreateDescriptorSetLayout");
    ok &= load_dev(vk_->vkDestroyDescriptorSetLayout, "vkDestroyDescriptorSetLayout");
    ok &= load_dev(vk_->vkCreateDescriptorPool, "vkCreateDescriptorPool");
    ok &= load_dev(vk_->vkDestroyDescriptorPool, "vkDestroyDescriptorPool");
    ok &= load_dev(vk_->vkAllocateDescriptorSets, "vkAllocateDescriptorSets");
    ok &= load_dev(vk_->vkFreeDescriptorSets, "vkFreeDescriptorSets");
    ok &= load_dev(vk_->vkUpdateDescriptorSets, "vkUpdateDescriptorSets");

    ok &= load_dev(vk_->vkCreatePipelineLayout, "vkCreatePipelineLayout");
    ok &= load_dev(vk_->vkDestroyPipelineLayout, "vkDestroyPipelineLayout");
    ok &= load_dev(vk_->vkCreateRenderPass, "vkCreateRenderPass");
    ok &= load_dev(vk_->vkDestroyRenderPass, "vkDestroyRenderPass");
    ok &= load_dev(vk_->vkCreateFramebuffer, "vkCreateFramebuffer");
    ok &= load_dev(vk_->vkDestroyFramebuffer, "vkDestroyFramebuffer");
    ok &= load_dev(vk_->vkCreateGraphicsPipelines, "vkCreateGraphicsPipelines");
    ok &= load_dev(vk_->vkDestroyPipeline, "vkDestroyPipeline");

    ok &= load_dev(vk_->vkCreateCommandPool, "vkCreateCommandPool");
    ok &= load_dev(vk_->vkDestroyCommandPool, "vkDestroyCommandPool");
    ok &= load_dev(vk_->vkAllocateCommandBuffers, "vkAllocateCommandBuffers");
    ok &= load_dev(vk_->vkFreeCommandBuffers, "vkFreeCommandBuffers");
    ok &= load_dev(vk_->vkResetCommandBuffer, "vkResetCommandBuffer");
    ok &= load_dev(vk_->vkBeginCommandBuffer, "vkBeginCommandBuffer");
    ok &= load_dev(vk_->vkEndCommandBuffer, "vkEndCommandBuffer");

    ok &= load_dev(vk_->vkCreateFence, "vkCreateFence");
    ok &= load_dev(vk_->vkDestroyFence, "vkDestroyFence");
    ok &= load_dev(vk_->vkWaitForFences, "vkWaitForFences");
    ok &= load_dev(vk_->vkResetFences, "vkResetFences");
    ok &= load_dev(vk_->vkCreateSemaphore, "vkCreateSemaphore");
    ok &= load_dev(vk_->vkDestroySemaphore, "vkDestroySemaphore");

    ok &= load_dev(vk_->vkCmdBeginRenderPass, "vkCmdBeginRenderPass");
    ok &= load_dev(vk_->vkCmdEndRenderPass, "vkCmdEndRenderPass");
    ok &= load_dev(vk_->vkCmdBindPipeline, "vkCmdBindPipeline");
    ok &= load_dev(vk_->vkCmdSetViewport, "vkCmdSetViewport");
    ok &= load_dev(vk_->vkCmdSetScissor, "vkCmdSetScissor");
    ok &= load_dev(vk_->vkCmdBindVertexBuffers, "vkCmdBindVertexBuffers");
    ok &= load_dev(vk_->vkCmdBindDescriptorSets, "vkCmdBindDescriptorSets");
    ok &= load_dev(vk_->vkCmdPushConstants, "vkCmdPushConstants");
    ok &= load_dev(vk_->vkCmdDraw, "vkCmdDraw");
    ok &= load_dev(vk_->vkCmdPipelineBarrier, "vkCmdPipelineBarrier");
    ok &= load_dev(vk_->vkCmdCopyBufferToImage, "vkCmdCopyBufferToImage");
    ok &= load_dev(vk_->vkCmdCopyImageToBuffer, "vkCmdCopyImageToBuffer");
    if (!ok) return false;

    vk_->vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    shared_->phys_dev = phys_dev_;
    shared_->device = device_;
    shared_->queue = queue_;
    shared_->queue_family = queue_family_;
    shared_->mem_props = mem_props_;
    return queue_ != nullptr;
}

#ifdef _WIN32
bool VulkanBackend::initialize_win32(void* hinstance, void* hwnd, int phys_w, int phys_h,
                                     std::shared_ptr<SharedGpuDevice> shared_dev) {
    if (!hwnd) return false;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    headless_ = false;
    const bool reusing = attach_shared_device(shared_dev, false);
    if (!reusing) {
        if (!create_instance({"VK_KHR_surface", "VK_KHR_win32_surface"})) return false;
    }
    if (!vk_->vkCreateWin32SurfaceKHR) return false;

    vk::VkWin32SurfaceCreateInfoKHR sci{};
    sci.sType = vk::VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = hinstance ? hinstance : GetModuleHandleW(nullptr);
    sci.hwnd = hwnd;
    if (vk_->vkCreateWin32SurfaceKHR(instance_, &sci, nullptr, &surface_) != vk::VK_SUCCESS) {
        return false;
    }
    if (reusing) {
        if (!attach_shared_device(shared_dev, true)) return false;
    } else {
        if (!pick_device_and_create(true)) return false;
    }
    if (!create_frame_slots()) return false;
    if (!recreate_swapchain(true)) return false;
    if (!create_render_passes()) return false;
    if (!create_pipelines()) return false;
    return recreate_swapchain(true);
}
#endif

#ifdef __linux__
bool VulkanBackend::initialize_x11(void* x11_display, unsigned long x11_window, int phys_w, int phys_h,
                                   std::shared_ptr<SharedGpuDevice> shared_dev) {
    if (!x11_display || !x11_window) return false;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    headless_ = false;
    const bool reusing = attach_shared_device(shared_dev, false);
    if (!reusing) {
        if (!create_instance({"VK_KHR_surface", "VK_KHR_xlib_surface"})) return false;
    }
    if (!vk_->vkCreateXlibSurfaceKHR) return false;

    vk::VkXlibSurfaceCreateInfoKHR sci{};
    sci.sType = vk::VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    sci.dpy = x11_display;
    sci.window = x11_window;
    if (vk_->vkCreateXlibSurfaceKHR(instance_, &sci, nullptr, &surface_) != vk::VK_SUCCESS) {
        return false;
    }
    if (reusing) {
        if (!attach_shared_device(shared_dev, true)) return false;
    } else {
        if (!pick_device_and_create(true)) return false;
    }
    if (!create_frame_slots()) return false;
    if (!recreate_swapchain(true)) return false;
    if (!create_render_passes()) return false;
    if (!create_pipelines()) return false;
    return recreate_swapchain(true);
}

bool VulkanBackend::initialize_wayland(void* wl_display, void* wl_surface, int phys_w, int phys_h,
                                       std::shared_ptr<SharedGpuDevice> shared_dev) {
    if (!wl_display || !wl_surface) return false;
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    headless_ = false;
    const bool reusing = attach_shared_device(shared_dev, false);
    if (!reusing) {
        if (!create_instance({"VK_KHR_surface", "VK_KHR_wayland_surface"})) return false;
    }
    if (!vk_->vkCreateWaylandSurfaceKHR) return false;

    vk::VkWaylandSurfaceCreateInfoKHR sci{};
    sci.sType = vk::VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
    sci.display = wl_display;
    sci.surface = wl_surface;
    if (vk_->vkCreateWaylandSurfaceKHR(instance_, &sci, nullptr, &surface_) != vk::VK_SUCCESS) {
        return false;
    }
    if (reusing) {
        if (!attach_shared_device(shared_dev, true)) return false;
    } else {
        if (!pick_device_and_create(true)) return false;
    }
    if (!create_frame_slots()) return false;
    if (!recreate_swapchain(true)) return false;
    if (!create_render_passes()) return false;
    if (!create_pipelines()) return false;
    return recreate_swapchain(true);
}
#endif

bool VulkanBackend::initialize_headless(int phys_w, int phys_h,
                                        std::shared_ptr<SharedGpuDevice> shared_dev) {
    width_ = std::max(1, phys_w);
    height_ = std::max(1, phys_h);
    headless_ = true;
    target_format_ = vk::VK_FORMAT_R8G8B8A8_UNORM;
    if (!attach_shared_device(shared_dev, false)) {
        if (!create_instance({})) return false;
        if (!pick_device_and_create(false)) return false;
    }
    if (!create_frame_slots()) return false;
    if (!create_render_passes()) return false;
    if (!create_pipelines()) return false;
    return create_headless_target();
}

uint32_t VulkanBackend::find_memory_type(uint32_t type_filter, vk::VkFlags properties) const {
    for (uint32_t i = 0; i < mem_props_.memoryTypeCount; ++i) {
        if ((type_filter & (1u << i)) &&
            (mem_props_.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return ~0u;
}

bool VulkanBackend::create_buffer(vk::VkDeviceSize size, vk::VkFlags usage, vk::VkFlags mem_props,
                                  vk::VkBuffer& out_buf, vk::VkDeviceMemory& out_mem) const {
    vk::VkBufferCreateInfo bci{};
    bci.sType = vk::VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = vk::VK_SHARING_MODE_EXCLUSIVE;
    if (vk_->vkCreateBuffer(device_, &bci, nullptr, &out_buf) != vk::VK_SUCCESS) return false;

    vk::VkMemoryRequirements req{};
    vk_->vkGetBufferMemoryRequirements(device_, out_buf, &req);
    uint32_t mem_idx = find_memory_type(req.memoryTypeBits, mem_props);
    if (mem_idx == ~0u) {
        vk_->vkDestroyBuffer(device_, out_buf, nullptr);
        out_buf = 0;
        return false;
    }

    vk::VkMemoryAllocateInfo mai{};
    mai.sType = vk::VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mem_idx;
    if (vk_->vkAllocateMemory(device_, &mai, nullptr, &out_mem) != vk::VK_SUCCESS) {
        vk_->vkDestroyBuffer(device_, out_buf, nullptr);
        out_buf = 0;
        return false;
    }
    if (vk_->vkBindBufferMemory(device_, out_buf, out_mem, 0) != vk::VK_SUCCESS) {
        vk_->vkFreeMemory(device_, out_mem, nullptr);
        vk_->vkDestroyBuffer(device_, out_buf, nullptr);
        out_buf = 0;
        out_mem = 0;
        return false;
    }
    return true;
}

bool VulkanBackend::create_frame_slots() {
    vk::VkCommandPoolCreateInfo cpci{};
    cpci.sType = vk::VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = vk::kVK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = queue_family_;
    if (vk_->vkCreateCommandPool(device_, &cpci, nullptr, &cmd_pool_) != vk::VK_SUCCESS) return false;

    vk::VkCommandBuffer cmds[kMaxFramesInFlight]{};
    vk::VkCommandBufferAllocateInfo cbai{};
    cbai.sType = vk::VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmd_pool_;
    cbai.level = vk::VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = static_cast<uint32_t>(kMaxFramesInFlight);
    if (vk_->vkAllocateCommandBuffers(device_, &cbai, cmds) != vk::VK_SUCCESS) return false;

    vk::VkFenceCreateInfo fci{};
    fci.sType = vk::VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = vk::kVK_FENCE_CREATE_SIGNALED_BIT;

    vk::VkSemaphoreCreateInfo sci{};
    sci.sType = vk::VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    for (size_t i = 0; i < kMaxFramesInFlight; ++i) {
        frames_[i].cmd = cmds[i];
        if (vk_->vkCreateFence(device_, &fci, nullptr, &frames_[i].in_flight) != vk::VK_SUCCESS) return false;
        if (!headless_) {
            if (vk_->vkCreateSemaphore(device_, &sci, nullptr, &frames_[i].img_avail) != vk::VK_SUCCESS) return false;
            if (vk_->vkCreateSemaphore(device_, &sci, nullptr, &frames_[i].render_done) != vk::VK_SUCCESS) return false;
        }
        if (!ensure_vb_capacity(frames_[i], 256 * 1024)) return false;
    }
    return true;
}

bool VulkanBackend::ensure_vb_capacity(FrameSlot& slot, size_t needed_bytes) {
    if (needed_bytes <= slot.vb_capacity && slot.vb_mapped) return true;
    size_t new_cap = std::max<size_t>(256 * 1024, slot.vb_capacity * 2);
    while (new_cap < needed_bytes) new_cap *= 2;

    if (slot.vb_mapped && slot.vb_mem) {
        vk_->vkUnmapMemory(device_, slot.vb_mem);
        slot.vb_mapped = nullptr;
    }
    if (slot.vb) { vk_->vkDestroyBuffer(device_, slot.vb, nullptr); slot.vb = 0; }
    if (slot.vb_mem) { vk_->vkFreeMemory(device_, slot.vb_mem, nullptr); slot.vb_mem = 0; }

    if (!create_buffer(new_cap, vk::kVK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                       vk::kVK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk::kVK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       slot.vb, slot.vb_mem)) {
        return false;
    }
    if (vk_->vkMapMemory(device_, slot.vb_mem, 0, new_cap, 0, &slot.vb_mapped) != vk::VK_SUCCESS) {
        return false;
    }
    slot.vb_capacity = new_cap;
    return true;
}

bool VulkanBackend::create_render_passes() {
    auto make_rp = [&](vk::VkAttachmentLoadOp load_op, vk::VkImageLayout init_layout, vk::VkRenderPass& out_rp) -> bool {
        if (out_rp) {
            vk_->vkDestroyRenderPass(device_, out_rp, nullptr);
            out_rp = 0;
        }
        vk::VkAttachmentDescription color_att{};
        color_att.format = target_format_;
        color_att.samples = vk::kVK_SAMPLE_COUNT_1_BIT;
        color_att.loadOp = load_op;
        color_att.storeOp = vk::VK_ATTACHMENT_STORE_OP_STORE;
        color_att.stencilLoadOp = vk::VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color_att.stencilStoreOp = vk::VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color_att.initialLayout = init_layout;
        color_att.finalLayout = vk::VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        vk::VkAttachmentReference color_ref{};
        color_ref.attachment = 0;
        color_ref.layout = vk::VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        vk::VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = vk::VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_ref;

        vk::VkSubpassDependency dep{};
        dep.srcSubpass = vk::kVK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = vk::kVK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | vk::kVK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.dstStageMask = vk::kVK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.srcAccessMask = (load_op == vk::VK_ATTACHMENT_LOAD_OP_LOAD)
                                ? vk::kVK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                                : 0;
        dep.dstAccessMask = vk::kVK_ACCESS_COLOR_ATTACHMENT_READ_BIT | vk::kVK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        vk::VkRenderPassCreateInfo rpci{};
        rpci.sType = vk::VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 1;
        rpci.pAttachments = &color_att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &subpass;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        return vk_->vkCreateRenderPass(device_, &rpci, nullptr, &out_rp) == vk::VK_SUCCESS;
    };

    return make_rp(vk::VK_ATTACHMENT_LOAD_OP_CLEAR, vk::VK_IMAGE_LAYOUT_UNDEFINED, clear_render_pass_) &&
           make_rp(vk::VK_ATTACHMENT_LOAD_OP_LOAD, vk::VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, load_render_pass_);
}

bool VulkanBackend::create_pipelines() {
    auto make_sampler = [&](vk::VkFilter filter, vk::VkSampler& out_samp) -> bool {
        vk::VkSamplerCreateInfo sci{};
        sci.sType = vk::VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = filter;
        sci.minFilter = filter;
        sci.mipmapMode = (filter == vk::VK_FILTER_NEAREST) ? vk::VK_SAMPLER_MIPMAP_MODE_NEAREST : vk::VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sci.addressModeU = vk::VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = vk::VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = vk::VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.maxLod = 1.0f;
        return vk_->vkCreateSampler(device_, &sci, nullptr, &out_samp) == vk::VK_SUCCESS;
    };
    if (!shared_->linear_sampler && !make_sampler(vk::VK_FILTER_LINEAR, shared_->linear_sampler)) return false;
    if (!shared_->nearest_sampler && !make_sampler(vk::VK_FILTER_NEAREST, shared_->nearest_sampler)) return false;

    if (!shared_->tex_set_layout) {
        vk::VkDescriptorSetLayoutBinding b{};
        b.binding = 0;
        b.descriptorType = vk::VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b.descriptorCount = 1;
        b.stageFlags = vk::kVK_SHADER_STAGE_FRAGMENT_BIT;

        vk::VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = vk::VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 1;
        dslci.pBindings = &b;
        if (vk_->vkCreateDescriptorSetLayout(device_, &dslci, nullptr, &shared_->tex_set_layout) != vk::VK_SUCCESS) return false;
    }

    vk::VkPushConstantRange pcr{};
    pcr.stageFlags = vk::kVK_SHADER_STAGE_VERTEX_BIT | vk::kVK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(PushConstants);

    if (!shared_->no_tex_layout) {
        vk::VkPipelineLayoutCreateInfo plci{};
        plci.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (vk_->vkCreatePipelineLayout(device_, &plci, nullptr, &shared_->no_tex_layout) != vk::VK_SUCCESS) return false;
    }
    if (!shared_->tex_layout) {
        vk::VkPipelineLayoutCreateInfo plci{};
        plci.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &shared_->tex_set_layout;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (vk_->vkCreatePipelineLayout(device_, &plci, nullptr, &shared_->tex_layout) != vk::VK_SUCCESS) return false;
    }

    auto make_shader = [&](const uint32_t* spv, size_t bytes) -> vk::VkShaderModule {
        vk::VkShaderModuleCreateInfo smci{};
        smci.sType = vk::VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = bytes;
        smci.pCode = spv;
        vk::VkShaderModule mod = 0;
        if (vk_->vkCreateShaderModule(device_, &smci, nullptr, &mod) != vk::VK_SUCCESS) return 0;
        return mod;
    };

    auto build_pipe = [&](vk::VkShaderModule vs, vk::VkShaderModule fs,
                          vk::VkPipelineLayout layout, uint32_t stride,
                          vk::VkVertexInputRate input_rate,
                          const std::vector<vk::VkVertexInputAttributeDescription>& attrs,
                          vk::VkPipeline& out_pipe) -> bool {
        if (out_pipe) {
            vk_->vkDestroyPipeline(device_, out_pipe, nullptr);
            out_pipe = 0;
        }
        vk::VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = vk::VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = vk::kVK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vs;
        stages[0].pName = "main";
        stages[1].sType = vk::VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = vk::kVK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fs;
        stages[1].pName = "main";

        vk::VkVertexInputBindingDescription bind{};
        bind.binding = 0;
        bind.stride = stride;
        bind.inputRate = input_rate;

        vk::VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrs.size());
        vi.pVertexAttributeDescriptions = attrs.data();

        vk::VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = vk::VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        vk::VkPipelineViewportStateCreateInfo vp{};
        vp.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;

        vk::VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = vk::VK_POLYGON_MODE_FILL;
        rs.cullMode = vk::kVK_CULL_MODE_NONE;
        rs.frontFace = vk::VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;

        vk::VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = vk::kVK_SAMPLE_COUNT_1_BIT;

        vk::VkPipelineColorBlendAttachmentState cba{};
        cba.blendEnable = vk::kVK_TRUE;
        cba.srcColorBlendFactor = vk::VK_BLEND_FACTOR_ONE;
        cba.dstColorBlendFactor = vk::VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.colorBlendOp = vk::VK_BLEND_OP_ADD;
        cba.srcAlphaBlendFactor = vk::VK_BLEND_FACTOR_ONE;
        cba.dstAlphaBlendFactor = vk::VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.alphaBlendOp = vk::VK_BLEND_OP_ADD;
        cba.colorWriteMask = vk::kVK_COLOR_COMPONENT_RGBA;

        vk::VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;

        const vk::VkDynamicState dyn_states[2] = {vk::VK_DYNAMIC_STATE_VIEWPORT, vk::VK_DYNAMIC_STATE_SCISSOR};
        vk::VkPipelineDynamicStateCreateInfo ds{};
        ds.sType = vk::VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dyn_states;

        vk::VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = vk::VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &ds;
        gpci.layout = layout;
        gpci.renderPass = clear_render_pass_;
        gpci.subpass = 0;

        return vk_->vkCreateGraphicsPipelines(device_, 0, 1, &gpci, nullptr, &out_pipe) == vk::VK_SUCCESS;
    };

    vk::VkShaderModule m_qvs = make_shader(vk_spv::kVkQuadVS, vk_spv::kVkQuadVSSizeBytes);
    vk::VkShaderModule m_qfs = make_shader(vk_spv::kVkQuadFS, vk_spv::kVkQuadFSSizeBytes);
    vk::VkShaderModule m_tvs = make_shader(vk_spv::kVkTexVS, vk_spv::kVkTexVSSizeBytes);
    vk::VkShaderModule m_tfs = make_shader(vk_spv::kVkTexFS, vk_spv::kVkTexFSSizeBytes);
    vk::VkShaderModule m_mfs = make_shader(vk_spv::kVkMsdfFS, vk_spv::kVkMsdfFSSizeBytes);
    vk::VkShaderModule m_lvs = make_shader(vk_spv::kVkLineVS, vk_spv::kVkLineVSSizeBytes);
    vk::VkShaderModule m_lfs = make_shader(vk_spv::kVkLineFS, vk_spv::kVkLineFSSizeBytes);
    vk::VkShaderModule m_pvs = make_shader(vk_spv::kVkMeshVS, vk_spv::kVkMeshVSSizeBytes);
    vk::VkShaderModule m_pfs = make_shader(vk_spv::kVkMeshFS, vk_spv::kVkMeshFSSizeBytes);

    bool ok = m_qvs && m_qfs && m_tvs && m_tfs && m_mfs && m_lvs && m_lfs && m_pvs && m_pfs;
    if (ok) {
        ok &= build_pipe(m_qvs, m_qfs, shared_->no_tex_layout, sizeof(QuadInstance),
                         vk::VK_VERTEX_INPUT_RATE_INSTANCE, {
            {0, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, rect)},
            {1, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, inner_rect)},
            {2, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, bg_start)},
            {3, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, bg_end)},
            {4, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, border_color)},
            {5, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, radii)},
            {6, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(QuadInstance, params)}
        }, quad_pipe_);

        const std::vector<vk::VkVertexInputAttributeDescription> tex_attrs = {
            {0, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TexInstance, corners01)},
            {1, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TexInstance, corners23)},
            {2, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TexInstance, uv_rect)},
            {3, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TexInstance, tint)},
            {4, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TexInstance, params)}
        };
        ok &= build_pipe(m_tvs, m_tfs, shared_->tex_layout, sizeof(TexInstance),
                         vk::VK_VERTEX_INPUT_RATE_INSTANCE, tex_attrs, tex_pipe_);
        ok &= build_pipe(m_tvs, m_mfs, shared_->tex_layout, sizeof(TexInstance),
                         vk::VK_VERTEX_INPUT_RATE_INSTANCE, tex_attrs, msdf_pipe_);
        ok &= build_pipe(m_lvs, m_lfs, shared_->no_tex_layout, sizeof(float) * 2,
                         vk::VK_VERTEX_INPUT_RATE_VERTEX, {
            {0, 0, vk::VK_FORMAT_R32G32_SFLOAT, 0}
        }, line_pipe_);
        ok &= build_pipe(m_pvs, m_pfs, shared_->no_tex_layout, sizeof(MeshVertex),
                         vk::VK_VERTEX_INPUT_RATE_VERTEX, {
            {0, 0, vk::VK_FORMAT_R32G32_SFLOAT, offsetof(MeshVertex, pos)},
            {1, 0, vk::VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshVertex, color)}
        }, mesh_pipe_);
    }

    auto destroy_sm = [&](vk::VkShaderModule sm) {
        if (sm) vk_->vkDestroyShaderModule(device_, sm, nullptr);
    };
    destroy_sm(m_qvs); destroy_sm(m_qfs);
    destroy_sm(m_tvs); destroy_sm(m_tfs); destroy_sm(m_mfs);
    destroy_sm(m_lvs); destroy_sm(m_lfs);
    destroy_sm(m_pvs); destroy_sm(m_pfs);
    return ok;
}

void VulkanBackend::destroy_swapchain() {
    if (!device_) return;
    for (vk::VkSemaphore sem : swapchain_render_done_) {
        if (sem) vk_->vkDestroySemaphore(device_, sem, nullptr);
    }
    swapchain_render_done_.clear();
    for (vk::VkFramebuffer fb : swapchain_fbs_) {
        if (fb) vk_->vkDestroyFramebuffer(device_, fb, nullptr);
    }
    swapchain_fbs_.clear();
    for (vk::VkImageView iv : swapchain_views_) {
        if (iv) vk_->vkDestroyImageView(device_, iv, nullptr);
    }
    swapchain_views_.clear();
    swapchain_images_.clear();
    if (swapchain_ && vk_->vkDestroySwapchainKHR) {
        vk_->vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        swapchain_ = 0;
    }
}

bool VulkanBackend::recreate_swapchain(bool vsync) {
    if (headless_ || !device_ || !surface_) return false;
    vk_->vkDeviceWaitIdle(device_);

    vk::VkSurfaceCapabilitiesKHR caps{};
    if (vk_->vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys_dev_, surface_, &caps) != vk::VK_SUCCESS) {
        return false;
    }

    uint32_t fmt_count = 0;
    vk_->vkGetPhysicalDeviceSurfaceFormatsKHR(phys_dev_, surface_, &fmt_count, nullptr);
    if (fmt_count == 0) return false;
    std::vector<vk::VkSurfaceFormatKHR> fmts(fmt_count);
    vk_->vkGetPhysicalDeviceSurfaceFormatsKHR(phys_dev_, surface_, &fmt_count, fmts.data());

    vk::VkSurfaceFormatKHR chosen_fmt = fmts[0];
    for (const auto& f : fmts) {
        if (f.format == vk::VK_FORMAT_B8G8R8A8_UNORM || f.format == vk::VK_FORMAT_R8G8B8A8_UNORM) {
            chosen_fmt = f;
            break;
        }
    }
    const bool fmt_changed = (chosen_fmt.format != target_format_);
    target_format_ = chosen_fmt.format;
    target_colorspace_ = chosen_fmt.colorSpace;

    uint32_t pm_count = 0;
    vk_->vkGetPhysicalDeviceSurfacePresentModesKHR(phys_dev_, surface_, &pm_count, nullptr);
    std::vector<vk::VkPresentModeKHR> pms(std::max(1u, pm_count), vk::VK_PRESENT_MODE_FIFO_KHR);
    if (pm_count > 0) {
        vk_->vkGetPhysicalDeviceSurfacePresentModesKHR(phys_dev_, surface_, &pm_count, pms.data());
    }

    vk::VkPresentModeKHR chosen_pm = vk::VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync) {
        for (auto pm : pms) {
            if (pm == vk::VK_PRESENT_MODE_MAILBOX_KHR) { chosen_pm = pm; break; }
            if (pm == vk::VK_PRESENT_MODE_IMMEDIATE_KHR) chosen_pm = pm;
        }
    }

    vk::VkExtent2D ext{};
    if (caps.currentExtent.width != 0xFFFFFFFFu && caps.currentExtent.height != 0xFFFFFFFFu) {
        ext = caps.currentExtent;
    } else {
        ext.width = std::clamp(static_cast<uint32_t>(width_), caps.minImageExtent.width, caps.maxImageExtent.width);
        ext.height = std::clamp(static_cast<uint32_t>(height_), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (ext.width == 0 || ext.height == 0) return false;
    const bool size_changed = (static_cast<int>(ext.width) != width_ || static_cast<int>(ext.height) != height_);
    width_ = static_cast<int>(ext.width);
    height_ = static_cast<int>(ext.height);

    uint32_t img_count = std::max(2u, caps.minImageCount + 1);
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) {
        img_count = caps.maxImageCount;
    }

    for (vk::VkSemaphore sem : swapchain_render_done_) {
        if (sem) vk_->vkDestroySemaphore(device_, sem, nullptr);
    }
    swapchain_render_done_.clear();
    for (vk::VkFramebuffer fb : swapchain_fbs_) {
        if (fb) vk_->vkDestroyFramebuffer(device_, fb, nullptr);
    }
    swapchain_fbs_.clear();
    for (vk::VkImageView iv : swapchain_views_) {
        if (iv) vk_->vkDestroyImageView(device_, iv, nullptr);
    }
    swapchain_views_.clear();

    vk::VkFlags chosen_alpha = vk::kVK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((caps.supportedCompositeAlpha & vk::kVK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0) {
        constexpr vk::VkFlags kAlphaCandidates[] = {
            0x00000002u, // VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR
            0x00000004u, // VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR
            0x00000008u  // VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
        };
        for (vk::VkFlags cand : kAlphaCandidates) {
            if ((caps.supportedCompositeAlpha & cand) != 0) {
                chosen_alpha = cand;
                break;
            }
        }
    }

    vk::VkSwapchainKHR old_sc = swapchain_;
    vk::VkSwapchainCreateInfoKHR scci{};
    scci.sType = vk::VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    scci.surface = surface_;
    scci.minImageCount = img_count;
    scci.imageFormat = target_format_;
    scci.imageColorSpace = target_colorspace_;
    scci.imageExtent = ext;
    scci.imageArrayLayers = 1;
    scci.imageUsage = vk::kVK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    scci.imageSharingMode = vk::VK_SHARING_MODE_EXCLUSIVE;
    scci.preTransform = (caps.supportedTransforms & vk::kVK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                            ? vk::kVK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                            : caps.currentTransform;
    scci.compositeAlpha = chosen_alpha;
    scci.presentMode = chosen_pm;
    scci.clipped = vk::kVK_TRUE;
    scci.oldSwapchain = old_sc;

    vk::VkSwapchainKHR new_sc = 0;
    vk::VkResult res = vk_->vkCreateSwapchainKHR(device_, &scci, nullptr, &new_sc);
    if (old_sc) vk_->vkDestroySwapchainKHR(device_, old_sc, nullptr);
    if (res != vk::VK_SUCCESS) {
        swapchain_ = 0;
        swapchain_dirty_ = true;
        return false;
    }
    swapchain_ = new_sc;
    current_vsync_ = vsync;
    swapchain_dirty_ = false;

    if (size_changed) {
        destroy_layer_pool();
    }
    if (fmt_changed && clear_render_pass_) {
        destroy_layer_pool();
        create_render_passes();
        create_pipelines();
    }

    uint32_t actual_imgs = 0;
    vk_->vkGetSwapchainImagesKHR(device_, swapchain_, &actual_imgs, nullptr);
    swapchain_images_.resize(actual_imgs);
    vk_->vkGetSwapchainImagesKHR(device_, swapchain_, &actual_imgs, swapchain_images_.data());

    swapchain_views_.resize(actual_imgs, 0);
    for (uint32_t i = 0; i < actual_imgs; ++i) {
        vk::VkImageViewCreateInfo ivci{};
        ivci.sType = vk::VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = swapchain_images_[i];
        ivci.viewType = vk::VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = target_format_;
        ivci.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vk_->vkCreateImageView(device_, &ivci, nullptr, &swapchain_views_[i]) != vk::VK_SUCCESS) {
            destroy_swapchain();
            swapchain_dirty_ = true;
            return false;
        }
    }

    if (clear_render_pass_) {
        swapchain_fbs_.resize(actual_imgs, 0);
        for (uint32_t i = 0; i < actual_imgs; ++i) {
            vk::VkFramebufferCreateInfo fbci{};
            fbci.sType = vk::VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbci.renderPass = clear_render_pass_;
            fbci.attachmentCount = 1;
            fbci.pAttachments = &swapchain_views_[i];
            fbci.width = ext.width;
            fbci.height = ext.height;
            fbci.layers = 1;
            if (vk_->vkCreateFramebuffer(device_, &fbci, nullptr, &swapchain_fbs_[i]) != vk::VK_SUCCESS) {
                destroy_swapchain();
                swapchain_dirty_ = true;
                return false;
            }
        }
    }

    // Allocate one render-done semaphore per swapchain image so present synchronization
    // never re-signals a semaphore still awaited by the presentation engine.
    swapchain_render_done_.resize(actual_imgs, 0);
    vk::VkSemaphoreCreateInfo sci{};
    sci.sType = vk::VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (uint32_t i = 0; i < actual_imgs; ++i) {
        if (vk_->vkCreateSemaphore(device_, &sci, nullptr, &swapchain_render_done_[i]) != vk::VK_SUCCESS) {
            destroy_swapchain();
            swapchain_dirty_ = true;
            return false;
        }
    }
    return true;
}

void VulkanBackend::destroy_headless_target() {
    if (!device_) return;
    if (headless_fb_) { vk_->vkDestroyFramebuffer(device_, headless_fb_, nullptr); headless_fb_ = 0; }
    if (headless_view_) { vk_->vkDestroyImageView(device_, headless_view_, nullptr); headless_view_ = 0; }
    if (headless_image_) { vk_->vkDestroyImage(device_, headless_image_, nullptr); headless_image_ = 0; }
    if (headless_mem_) { vk_->vkFreeMemory(device_, headless_mem_, nullptr); headless_mem_ = 0; }
}

bool VulkanBackend::create_headless_target() {
    destroy_headless_target();

    vk::VkImageCreateInfo ici{};
    ici.sType = vk::VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = vk::VK_IMAGE_TYPE_2D;
    ici.format = target_format_;
    ici.extent = {static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = vk::kVK_SAMPLE_COUNT_1_BIT;
    ici.tiling = vk::VK_IMAGE_TILING_OPTIMAL;
    ici.usage = vk::kVK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | vk::kVK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ici.sharingMode = vk::VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = vk::VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk_->vkCreateImage(device_, &ici, nullptr, &headless_image_) != vk::VK_SUCCESS) return false;

    vk::VkMemoryRequirements req{};
    vk_->vkGetImageMemoryRequirements(device_, headless_image_, &req);
    uint32_t mem_idx = find_memory_type(req.memoryTypeBits, vk::kVK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_idx == ~0u) mem_idx = find_memory_type(req.memoryTypeBits, 0);
    if (mem_idx == ~0u) return false;

    vk::VkMemoryAllocateInfo mai{};
    mai.sType = vk::VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mem_idx;
    if (vk_->vkAllocateMemory(device_, &mai, nullptr, &headless_mem_) != vk::VK_SUCCESS) return false;
    if (vk_->vkBindImageMemory(device_, headless_image_, headless_mem_, 0) != vk::VK_SUCCESS) return false;

    vk::VkImageViewCreateInfo ivci{};
    ivci.sType = vk::VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = headless_image_;
    ivci.viewType = vk::VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = target_format_;
    ivci.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vk_->vkCreateImageView(device_, &ivci, nullptr, &headless_view_) != vk::VK_SUCCESS) return false;

    vk::VkFramebufferCreateInfo fbci{};
    fbci.sType = vk::VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbci.renderPass = clear_render_pass_;
    fbci.attachmentCount = 1;
    fbci.pAttachments = &headless_view_;
    fbci.width = static_cast<uint32_t>(width_);
    fbci.height = static_cast<uint32_t>(height_);
    fbci.layers = 1;
    return vk_->vkCreateFramebuffer(device_, &fbci, nullptr, &headless_fb_) == vk::VK_SUCCESS;
}

vk::VkDescriptorPool VulkanBackend::obtain_descriptor_pool(uint32_t count) {
    constexpr uint32_t kSetsPerPool = 128;
    for (auto& pt : shared_->desc_pools) {
        if (pt.allocated + count <= kSetsPerPool) {
            pt.allocated += count;
            return pt.pool;
        }
    }
    vk::VkDescriptorPoolSize ps{};
    ps.type = vk::VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = kSetsPerPool;

    vk::VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = vk::VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.flags = vk::kVK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpci.maxSets = kSetsPerPool;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &ps;

    vk::VkDescriptorPool pool = 0;
    if (vk_->vkCreateDescriptorPool(device_, &dpci, nullptr, &pool) != vk::VK_SUCCESS) return 0;
    shared_->desc_pools.push_back({pool, count});
    return pool;
}

void VulkanBackend::release_descriptor_pool_slots(vk::VkDescriptorPool pool, uint32_t count) {
    if (!shared_ || !pool || count == 0) return;
    for (auto& pt : shared_->desc_pools) {
        if (pt.pool == pool) {
            pt.allocated = (pt.allocated >= count) ? (pt.allocated - count) : 0u;
            return;
        }
    }
}

void VulkanBackend::destroy_layer_pool() {
    if (!device_) { layer_pool_.clear(); return; }
    for (auto& lt : layer_pool_) {
        if (lt.desc_set && lt.pool) {
            vk_->vkFreeDescriptorSets(device_, lt.pool, 1, &lt.desc_set);
            release_descriptor_pool_slots(lt.pool, 1);
        }
        if (lt.fb) vk_->vkDestroyFramebuffer(device_, lt.fb, nullptr);
        if (lt.view) vk_->vkDestroyImageView(device_, lt.view, nullptr);
        if (lt.image) vk_->vkDestroyImage(device_, lt.image, nullptr);
        if (lt.memory) vk_->vkFreeMemory(device_, lt.memory, nullptr);
    }
    layer_pool_.clear();
}

bool VulkanBackend::ensure_layer_target(size_t idx) {
    if (!device_) return false;
    while (layer_pool_.size() <= idx) layer_pool_.push_back({});
    LayerTarget& lt = layer_pool_[idx];
    if (lt.fb && lt.desc_set && lt.width == width_ && lt.height == height_) {
        return true;
    }
    if (lt.desc_set && lt.pool) {
        vk_->vkFreeDescriptorSets(device_, lt.pool, 1, &lt.desc_set);
        release_descriptor_pool_slots(lt.pool, 1);
    }
    if (lt.fb) vk_->vkDestroyFramebuffer(device_, lt.fb, nullptr);
    if (lt.view) vk_->vkDestroyImageView(device_, lt.view, nullptr);
    if (lt.image) vk_->vkDestroyImage(device_, lt.image, nullptr);
    if (lt.memory) vk_->vkFreeMemory(device_, lt.memory, nullptr);
    lt = {};

    vk::VkImageCreateInfo ici{};
    ici.sType = vk::VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = vk::VK_IMAGE_TYPE_2D;
    ici.format = target_format_;
    ici.extent = {static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = vk::kVK_SAMPLE_COUNT_1_BIT;
    ici.tiling = vk::VK_IMAGE_TILING_OPTIMAL;
    ici.usage = vk::kVK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | vk::kVK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = vk::VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = vk::VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk_->vkCreateImage(device_, &ici, nullptr, &lt.image) != vk::VK_SUCCESS) return false;

    vk::VkMemoryRequirements req{};
    vk_->vkGetImageMemoryRequirements(device_, lt.image, &req);
    uint32_t mem_idx = find_memory_type(req.memoryTypeBits, vk::kVK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_idx == ~0u) mem_idx = find_memory_type(req.memoryTypeBits, 0);
    if (mem_idx == ~0u) return false;

    vk::VkMemoryAllocateInfo mai{};
    mai.sType = vk::VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mem_idx;
    if (vk_->vkAllocateMemory(device_, &mai, nullptr, &lt.memory) != vk::VK_SUCCESS ||
        vk_->vkBindImageMemory(device_, lt.image, lt.memory, 0) != vk::VK_SUCCESS) {
        return false;
    }

    vk::VkImageViewCreateInfo ivci{};
    ivci.sType = vk::VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = lt.image;
    ivci.viewType = vk::VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = target_format_;
    ivci.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vk_->vkCreateImageView(device_, &ivci, nullptr, &lt.view) != vk::VK_SUCCESS) return false;

    vk::VkFramebufferCreateInfo fbci{};
    fbci.sType = vk::VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbci.renderPass = clear_render_pass_;
    fbci.attachmentCount = 1;
    fbci.pAttachments = &lt.view;
    fbci.width = static_cast<uint32_t>(width_);
    fbci.height = static_cast<uint32_t>(height_);
    fbci.layers = 1;
    if (vk_->vkCreateFramebuffer(device_, &fbci, nullptr, &lt.fb) != vk::VK_SUCCESS) return false;

    lt.pool = obtain_descriptor_pool(1);
    if (!lt.pool) return false;
    vk::VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = vk::VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = lt.pool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &shared_->tex_set_layout;
    if (vk_->vkAllocateDescriptorSets(device_, &dsai, &lt.desc_set) != vk::VK_SUCCESS) {
        release_descriptor_pool_slots(lt.pool, 1);
        lt.pool = 0;
        return false;
    }

    vk::VkDescriptorImageInfo dii{};
    dii.sampler = shared_->nearest_sampler;
    dii.imageView = lt.view;
    dii.imageLayout = vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    vk::VkWriteDescriptorSet wds{};
    wds.sType = vk::VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds.dstSet = lt.desc_set;
    wds.dstBinding = 0;
    wds.descriptorCount = 1;
    wds.descriptorType = vk::VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wds.pImageInfo = &dii;
    vk_->vkUpdateDescriptorSets(device_, 1, &wds, 0, nullptr);

    lt.width = width_;
    lt.height = height_;
    return true;
}

bool VulkanBackend::exec_one_shot(const std::function<void(vk::VkCommandBuffer)>& record_fn) {
    if (!device_ || !cmd_pool_ || !queue_) return false;
    vk::VkCommandBuffer cmd = nullptr;
    vk::VkCommandBufferAllocateInfo cbai{};
    cbai.sType = vk::VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmd_pool_;
    cbai.level = vk::VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if (vk_->vkAllocateCommandBuffers(device_, &cbai, &cmd) != vk::VK_SUCCESS) return false;

    vk::VkCommandBufferBeginInfo bi{};
    bi.sType = vk::VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = vk::kVK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk_->vkBeginCommandBuffer(cmd, &bi);
    record_fn(cmd);
    vk_->vkEndCommandBuffer(cmd);

    vk::VkSubmitInfo si{};
    si.sType = vk::VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    vk::VkResult res = vk_->vkQueueSubmit(queue_, 1, &si, 0);
    if (res == vk::VK_SUCCESS) {
        res = vk_->vkQueueWaitIdle(queue_);
    }
    vk_->vkFreeCommandBuffers(device_, cmd_pool_, 1, &cmd);
    if (res == vk::VK_ERROR_DEVICE_LOST) device_lost_ = true;
    return res == vk::VK_SUCCESS;
}

void VulkanBackend::resize(int phys_w, int phys_h) {
    int nw = std::max(1, phys_w);
    int nh = std::max(1, phys_h);
    if (nw == width_ && nh == height_) return;
    width_ = nw;
    height_ = nh;
    if (headless_) {
        if (device_) {
            vk_->vkDeviceWaitIdle(device_);
            destroy_layer_pool();
            create_headless_target();
        }
    } else {
        swapchain_dirty_ = true;
    }
}

void VulkanBackend::render(const Scene& scene, Color clear_color, float dpi_scale) {
    if (!device_ || device_lost_) return;
    last_draw_calls_ = 0;
    frame_ready_to_present_ = false;

    if (!headless_ && (swapchain_dirty_ || !swapchain_)) {
        if (!recreate_swapchain(current_vsync_)) return;
    }

    FrameSlot& slot = frames_[current_frame_];
    if (vk_->vkWaitForFences(device_, 1, &slot.in_flight, vk::kVK_TRUE, ~0ull) == vk::VK_ERROR_DEVICE_LOST) {
        device_lost_ = true;
        return;
    }

    const auto& raw_cmds = scene.commands();
    size_t max_layer_depth = 0;
    size_t cur_layer_depth = 0;
    for (const auto& cmd : raw_cmds) {
        if (cmd.kind == PrimitiveKind::PushLayer) {
            ++cur_layer_depth;
            max_layer_depth = std::max(max_layer_depth, cur_layer_depth);
        } else if (cmd.kind == PrimitiveKind::PopLayer) {
            if (cur_layer_depth > 0) --cur_layer_depth;
        } else if (cmd.kind == PrimitiveKind::CpuFramebuffer) {
            const auto& v = scene.cpu_fb(cmd).view;
            if (v.valid()) {
                if (!cpu_upload_tex_.valid() || cpu_upload_tex_.width != v.width || cpu_upload_tex_.height != v.height) {
                    vk_->vkDeviceWaitIdle(device_);
                    destroy_texture(cpu_upload_tex_);
                    cpu_upload_tex_ = create_rgba8_texture(v.width, v.height, nullptr);
                }
                if (cpu_upload_tex_.valid()) {
                    update_rgba8_texture(cpu_upload_tex_, 0, 0, v.width, v.height, v.rgba8_pixels, v.stride_bytes);
                }
            }
        }
    }
    bool need_layer_sync = (max_layer_depth > layer_pool_.size());
    for (size_t i = 0; !need_layer_sync && i < max_layer_depth; ++i) {
        if (layer_pool_[i].width != width_ || layer_pool_[i].height != height_) {
            need_layer_sync = true;
        }
    }
    if (need_layer_sync) {
        vk_->vkDeviceWaitIdle(device_);
        for (size_t i = 0; i < max_layer_depth; ++i) {
            if (!ensure_layer_target(i)) return;
        }
    }

    struct ClearDrawOpsGuard {
        std::vector<DrawOp>& ops;
        ~ClearDrawOpsGuard() { ops.clear(); }
    } clear_ops_guard{draw_ops_};

    vb_staging_.clear();
    if (vb_staging_.capacity() < 64 * 1024) vb_staging_.reserve(64 * 1024);
    draw_ops_.clear();
    if (draw_ops_.capacity() < raw_cmds.size()) draw_ops_.reserve(raw_cmds.size());
    active_layers_scratch_.clear();

    const auto& scene_clips = scene.clips();
    scaled_clips_.resize(scene_clips.size());
    for (size_t i = 0; i < scene_clips.size(); ++i) {
        const SceneClip& sc = scene_clips[i];
        ClipStatePx& cs = scaled_clips_[i];
        cs.scissor = {sc.scissor.x * dpi_scale, sc.scissor.y * dpi_scale,
                      sc.scissor.w * dpi_scale, sc.scissor.h * dpi_scale};
        cs.r0_rect = {sc.clip_rect.x * dpi_scale, sc.clip_rect.y * dpi_scale,
                      sc.clip_rect.w * dpi_scale, sc.clip_rect.h * dpi_scale};
        cs.r0_radii = {sc.clip_radii.tl * dpi_scale, sc.clip_radii.tr * dpi_scale,
                       sc.clip_radii.br * dpi_scale, sc.clip_radii.bl * dpi_scale};
        cs.r1_rect = {sc.outer_clip_rect.x * dpi_scale, sc.outer_clip_rect.y * dpi_scale,
                      sc.outer_clip_rect.w * dpi_scale, sc.outer_clip_rect.h * dpi_scale};
        cs.r1_radii = {sc.outer_clip_radii.tl * dpi_scale, sc.outer_clip_radii.tr * dpi_scale,
                       sc.outer_clip_radii.br * dpi_scale, sc.outer_clip_radii.bl * dpi_scale};
    }

    auto clip_equal = [&](uint32_t a_id, uint32_t b_id) noexcept -> bool {
        if (a_id == b_id) return true;
        const ClipStatePx& a = scaled_clips_[a_id];
        const ClipStatePx& b = scaled_clips_[b_id];
        return rect_close(a.scissor, b.scissor) &&
               rect_close(a.r0_rect, b.r0_rect) && corners_close(a.r0_radii, b.r0_radii) &&
               rect_close(a.r1_rect, b.r1_rect) && corners_close(a.r1_radii, b.r1_radii);
    };

    auto alloc_verts = [&](const void* data, size_t bytes, size_t align) -> size_t {
        size_t off = align_up(vb_staging_.size(), align);
        vb_staging_.resize(off + bytes);
        std::memcpy(vb_staging_.data() + off, data, bytes);
        return off;
    };

    uint64_t cached_tex_id = 0;
    const GpuTextureEntry* cached_tex_entry = nullptr;
    auto lookup_texture = [&](uint64_t id) -> const GpuTextureEntry* {
        if (id == cached_tex_id && cached_tex_entry) return cached_tex_entry;
        auto it = shared_->textures.find(id);
        if (it == shared_->textures.end()) return nullptr;
        cached_tex_id = id;
        cached_tex_entry = &it->second;
        return cached_tex_entry;
    };

    const auto& scene_mesh = scene.mesh_vertices();
    scene.build_coalesced_indices(cmd_order_, coalesce_scratch_);

    auto append_tex_quad_pts = [&](uint32_t clip_id, vk::VkDescriptorSet ds, bool is_msdf,
                                   const float xy[4][2],
                                   float u0, float v0, float u1, float v1,
                                   const float tint[4], const float params[4]) {
        TexInstance ti{};
        ti.corners01[0] = xy[0][0]; ti.corners01[1] = xy[0][1];
        ti.corners01[2] = xy[1][0]; ti.corners01[3] = xy[1][1];
        ti.corners23[0] = xy[2][0]; ti.corners23[1] = xy[2][1];
        ti.corners23[2] = xy[3][0]; ti.corners23[3] = xy[3][1];
        ti.uv_rect[0] = u0; ti.uv_rect[1] = v0; ti.uv_rect[2] = u1; ti.uv_rect[3] = v1;
        std::memcpy(ti.tint, tint, sizeof(ti.tint));
        std::memcpy(ti.params, params, sizeof(ti.params));

        DrawOp::Kind k = is_msdf ? DrawOp::Msdf : DrawOp::Tex;
        if (!draw_ops_.empty() && draw_ops_.back().kind == k && draw_ops_.back().desc_set == ds &&
            clip_equal(draw_ops_.back().clip_id, clip_id) &&
            draw_ops_.back().vb_byte_offset +
                static_cast<size_t>(draw_ops_.back().instance_count) * sizeof(TexInstance) == vb_staging_.size()) {
            vb_staging_.resize(vb_staging_.size() + sizeof(ti));
            std::memcpy(vb_staging_.data() + vb_staging_.size() - sizeof(ti), &ti, sizeof(ti));
            draw_ops_.back().instance_count += 1;
        } else {
            size_t off = alloc_verts(&ti, sizeof(ti), 16);
            DrawOp op{};
            op.kind = k;
            op.clip_id = clip_id;
            op.vb_byte_offset = off;
            op.vertex_count = 6;
            op.instance_count = 1;
            op.desc_set = ds;
            draw_ops_.push_back(std::move(op));
        }
    };

    auto append_tex_quad = [&](uint32_t clip_id, vk::VkDescriptorSet ds, bool is_msdf,
                               float x, float y, float w, float h,
                               float u0, float v0, float u1, float v1,
                               const float tint[4], const float params[4]) {
        const float x1 = x + w, y1 = y + h;
        const float xy[4][2] = {{x, y}, {x1, y}, {x1, y1}, {x, y1}};
        append_tex_quad_pts(clip_id, ds, is_msdf, xy, u0, v0, u1, v1, tint, params);
    };

    for (uint32_t cmd_idx : cmd_order_) {
        const SceneCommand& cmd = raw_cmds[cmd_idx];
        const ClipStatePx& cs = scaled_clips_[cmd.clip_id];

        if (cmd.kind == PrimitiveKind::PushLayer) {
            size_t lslot = active_layers_scratch_.size();
            if (lslot < layer_pool_.size()) {
                DrawOp op{};
                op.kind = DrawOp::PushL;
                op.layer_slot = lslot;
                draw_ops_.push_back(std::move(op));
                active_layers_scratch_.push_back({lslot, std::clamp(cmd.layer_opacity, 0.0f, 1.0f), cmd.clip_id});
            }
            continue;
        }
        if (cmd.kind == PrimitiveKind::PopLayer) {
            if (!active_layers_scratch_.empty()) {
                ActiveLayerState popped = active_layers_scratch_.back();
                active_layers_scratch_.pop_back();
                DrawOp op{};
                op.kind = DrawOp::PopL;
                op.layer_slot = popped.slot;
                op.layer_opacity = popped.opacity;
                draw_ops_.push_back(std::move(op));

                if (popped.opacity > 0.0f && !scaled_clips_[popped.parent_clip_id].scissor.empty()) {
                    float tint[4] = {1.0f, 1.0f, 1.0f, popped.opacity};
                    float params[4] = {0.0f, 0.0f, 0.0f, 2.0f};
                    append_tex_quad(popped.parent_clip_id, layer_pool_[popped.slot].desc_set, false,
                                    0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_),
                                    0.0f, 0.0f, 1.0f, 1.0f, tint, params);
                }
            }
            continue;
        }

        if (cs.scissor.empty()) continue;

        if (cmd.kind == PrimitiveKind::Quad || cmd.kind == PrimitiveKind::Shadow) {
            QuadInstance qi{};
            if (cmd.kind == PrimitiveKind::Quad) {
                const auto& q = scene.quad(cmd);
                float x = q.bounds.x * dpi_scale, y = q.bounds.y * dpi_scale;
                float w = q.bounds.w * dpi_scale, h = q.bounds.h * dpi_scale;
                if (q.snap_to_pixel) {
                    float rx = std::round(x), ry = std::round(y);
                    w = std::max(0.0f, std::round(x + w) - rx);
                    h = std::max(0.0f, std::round(y + h) - ry);
                    x = rx; y = ry;
                }
                if (w <= 0.0f || h <= 0.0f) continue;
                qi.rect[0] = x; qi.rect[1] = y; qi.rect[2] = w; qi.rect[3] = h;
                qi.bg_start[0] = q.background.r; qi.bg_start[1] = q.background.g;
                qi.bg_start[2] = q.background.b; qi.bg_start[3] = q.background.a;
                qi.bg_end[0] = q.background_end.r; qi.bg_end[1] = q.background_end.g;
                qi.bg_end[2] = q.background_end.b; qi.bg_end[3] = q.background_end.a;
                qi.border_color[0] = q.border_color.r; qi.border_color[1] = q.border_color.g;
                qi.border_color[2] = q.border_color.b; qi.border_color[3] = q.border_color.a;
                qi.radii[0] = q.corner_radii.tr * dpi_scale; qi.radii[1] = q.corner_radii.br * dpi_scale;
                qi.radii[2] = q.corner_radii.tl * dpi_scale; qi.radii[3] = q.corner_radii.bl * dpi_scale;
                qi.params[0] = q.border_width > 0.0f
                                   ? (q.snap_to_pixel ? std::max(1.0f, std::round(q.border_width * dpi_scale))
                                                      : q.border_width * dpi_scale)
                                   : 0.0f;
                if (q.gradient == GradientDirection::Checkerboard) {
                    qi.inner_rect[0] = q.pattern_offset.x * dpi_scale;
                    qi.inner_rect[1] = q.pattern_offset.y * dpi_scale;
                    qi.params[1] = std::max(1.0f, q.pattern_size * dpi_scale);
                }
                qi.params[3] = static_cast<float>(q.gradient);
            } else {
                const auto& s = scene.shadow(cmd);
                float blur = std::max(0.0f, s.shadow.blur * dpi_scale);
                float spread = s.shadow.spread * dpi_scale;
                qi.bg_start[0] = s.shadow.color.r; qi.bg_start[1] = s.shadow.color.g;
                qi.bg_start[2] = s.shadow.color.b; qi.bg_start[3] = s.shadow.color.a;
                if (s.shadow.inset) {
                    qi.rect[0] = s.bounds.x * dpi_scale; qi.rect[1] = s.bounds.y * dpi_scale;
                    qi.rect[2] = s.bounds.w * dpi_scale; qi.rect[3] = s.bounds.h * dpi_scale;
                    qi.inner_rect[0] = (s.bounds.x + s.shadow.offset.x) * dpi_scale + spread;
                    qi.inner_rect[1] = (s.bounds.y + s.shadow.offset.y) * dpi_scale + spread;
                    qi.inner_rect[2] = std::max(0.0f, s.bounds.w * dpi_scale - spread * 2.0f);
                    qi.inner_rect[3] = std::max(0.0f, s.bounds.h * dpi_scale - spread * 2.0f);
                    qi.radii[0] = std::max(0.0f, s.corner_radii.tr * dpi_scale);
                    qi.radii[1] = std::max(0.0f, s.corner_radii.br * dpi_scale);
                    qi.radii[2] = std::max(0.0f, s.corner_radii.tl * dpi_scale);
                    qi.radii[3] = std::max(0.0f, s.corner_radii.bl * dpi_scale);
                    qi.params[0] = spread; qi.params[1] = blur; qi.params[2] = 2.0f;
                } else {
                    float pad = blur * 2.0f + 2.0f;
                    qi.inner_rect[0] = (s.bounds.x + s.shadow.offset.x) * dpi_scale - spread;
                    qi.inner_rect[1] = (s.bounds.y + s.shadow.offset.y) * dpi_scale - spread;
                    qi.inner_rect[2] = std::max(1.0f, s.bounds.w * dpi_scale + spread * 2.0f);
                    qi.inner_rect[3] = std::max(1.0f, s.bounds.h * dpi_scale + spread * 2.0f);
                    qi.rect[0] = qi.inner_rect[0] - pad; qi.rect[1] = qi.inner_rect[1] - pad;
                    qi.rect[2] = qi.inner_rect[2] + pad * 2.0f; qi.rect[3] = qi.inner_rect[3] + pad * 2.0f;
                    qi.radii[0] = std::max(0.0f, s.corner_radii.tr * dpi_scale + spread);
                    qi.radii[1] = std::max(0.0f, s.corner_radii.br * dpi_scale + spread);
                    qi.radii[2] = std::max(0.0f, s.corner_radii.tl * dpi_scale + spread);
                    qi.radii[3] = std::max(0.0f, s.corner_radii.bl * dpi_scale + spread);
                    qi.params[1] = blur; qi.params[2] = 1.0f;
                }
            }

            if (!draw_ops_.empty() && draw_ops_.back().kind == DrawOp::Quad &&
                clip_equal(draw_ops_.back().clip_id, cmd.clip_id) &&
                draw_ops_.back().vb_byte_offset +
                    static_cast<size_t>(draw_ops_.back().instance_count) * sizeof(QuadInstance) == vb_staging_.size()) {
                vb_staging_.resize(vb_staging_.size() + sizeof(qi));
                std::memcpy(vb_staging_.data() + vb_staging_.size() - sizeof(qi), &qi, sizeof(qi));
                draw_ops_.back().instance_count += 1;
            } else {
                size_t off = alloc_verts(&qi, sizeof(qi), 16);
                DrawOp op{};
                op.kind = DrawOp::Quad;
                op.clip_id = cmd.clip_id;
                op.vb_byte_offset = off;
                op.vertex_count = 6;
                op.instance_count = 1;
                draw_ops_.push_back(std::move(op));
            }
        } else if (cmd.kind == PrimitiveKind::TextureQuad || cmd.kind == PrimitiveKind::MsdfIcon) {
            const bool is_msdf = (cmd.kind == PrimitiveKind::MsdfIcon);
            if (is_msdf) {
                const auto& ic = scene.msdf_icon(cmd);
                if (!owns_texture(ic.texture)) continue;
                const GpuTextureEntry* te = lookup_texture(ic.texture.id);
                if (!te || !te->desc_linear) continue;
                float tint[4] = {ic.tint.r, ic.tint.g, ic.tint.b, ic.tint.a};
                float params[4] = {ic.px_range, static_cast<float>(te->width), static_cast<float>(te->height), 1.0f};
                append_tex_quad(cmd.clip_id, te->desc_linear, true,
                                ic.bounds.x * dpi_scale, ic.bounds.y * dpi_scale,
                                ic.bounds.w * dpi_scale, ic.bounds.h * dpi_scale,
                                ic.uv_rect.x, ic.uv_rect.y, ic.uv_rect.right(), ic.uv_rect.bottom(),
                                tint, params);
            } else {
                const auto& tq = scene.tex_quad(cmd);
                if (!owns_texture(tq.texture)) continue;
                const GpuTextureEntry* te = lookup_texture(tq.texture.id);
                if (!te) continue;
                vk::VkDescriptorSet ds = tq.nearest_filter ? te->desc_nearest : te->desc_linear;
                if (!ds) continue;
                float tint[4] = {tq.tint.r, tq.tint.g, tq.tint.b, tq.tint.a};
                float mode = (te->format == TextureFormat::R8Unorm) ? 3.0f : ((tq.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f);
                float params[4] = {0, 0, 0, mode};
                if (tq.has_quad_pts) {
                    const float xy[4][2] = {
                        {tq.quad_pts[0].x * dpi_scale, tq.quad_pts[0].y * dpi_scale},
                        {tq.quad_pts[1].x * dpi_scale, tq.quad_pts[1].y * dpi_scale},
                        {tq.quad_pts[2].x * dpi_scale, tq.quad_pts[2].y * dpi_scale},
                        {tq.quad_pts[3].x * dpi_scale, tq.quad_pts[3].y * dpi_scale}
                    };
                    append_tex_quad_pts(cmd.clip_id, ds, false, xy,
                                        tq.uv_rect.x, tq.uv_rect.y, tq.uv_rect.right(), tq.uv_rect.bottom(),
                                        tint, params);
                } else {
                    append_tex_quad(cmd.clip_id, ds, false,
                                    tq.bounds.x * dpi_scale, tq.bounds.y * dpi_scale,
                                    tq.bounds.w * dpi_scale, tq.bounds.h * dpi_scale,
                                    tq.uv_rect.x, tq.uv_rect.y, tq.uv_rect.right(), tq.uv_rect.bottom(),
                                    tint, params);
                }
            }
        } else if (cmd.kind == PrimitiveKind::CpuFramebuffer) {
            if (!cpu_upload_tex_.valid()) continue;
            const GpuTextureEntry* te = lookup_texture(cpu_upload_tex_.id);
            if (!te || !te->desc_linear) continue;
            const auto& fb = scene.cpu_fb(cmd);
            float tint[4] = {1, 1, 1, 1};
            float mode = (fb.view.alpha_mode == AlphaMode::Premultiplied) ? 2.0f : 0.0f;
            float params[4] = {0, 0, 0, mode};
            append_tex_quad(cmd.clip_id, te->desc_linear, false,
                            fb.bounds.x * dpi_scale, fb.bounds.y * dpi_scale,
                            fb.bounds.w * dpi_scale, fb.bounds.h * dpi_scale,
                            0.0f, 0.0f, 1.0f, 1.0f, tint, params);
        } else if (cmd.kind == PrimitiveKind::TriangleMesh) {
            const uint32_t first = cmd.payload_index;
            const uint32_t cnt = cmd.vertex_count;
            if (cnt < 3 || static_cast<size_t>(first) + static_cast<size_t>(cnt) > scene_mesh.size()) continue;
            mesh_scratch_.resize(cnt);
            for (uint32_t i = 0; i < cnt; ++i) {
                const PathVertex& pv = scene_mesh[first + i];
                mesh_scratch_[i] = {{pv.pos.x * dpi_scale, pv.pos.y * dpi_scale},
                                    {pv.color.r, pv.color.g, pv.color.b, pv.color.a}};
            }
            const size_t bytes = static_cast<size_t>(cnt) * sizeof(MeshVertex);
            if (!draw_ops_.empty() && draw_ops_.back().kind == DrawOp::Mesh &&
                clip_equal(draw_ops_.back().clip_id, cmd.clip_id) &&
                draw_ops_.back().vb_byte_offset +
                    static_cast<size_t>(draw_ops_.back().vertex_count) * sizeof(MeshVertex) == vb_staging_.size()) {
                vb_staging_.resize(vb_staging_.size() + bytes);
                std::memcpy(vb_staging_.data() + vb_staging_.size() - bytes, mesh_scratch_.data(), bytes);
                draw_ops_.back().vertex_count += cnt;
            } else {
                size_t off = alloc_verts(mesh_scratch_.data(), bytes, 16);
                DrawOp op{};
                op.kind = DrawOp::Mesh;
                op.clip_id = cmd.clip_id;
                op.vb_byte_offset = off;
                op.vertex_count = cnt;
                op.instance_count = 1;
                draw_ops_.push_back(std::move(op));
            }
        } else if (cmd.kind == PrimitiveKind::Line) {
            const auto& ln = scene.line(cmd);
            float ax = ln.p0.x * dpi_scale, ay = ln.p0.y * dpi_scale;
            float bx = ln.p1.x * dpi_scale, by = ln.p1.y * dpi_scale;
            float thick = std::max(1.0f, ln.thickness * dpi_scale);
            float pad = thick + 2.0f;
            float x0 = std::min(ax, bx) - pad, y0 = std::min(ay, by) - pad;
            float x1 = std::max(ax, bx) + pad, y1 = std::max(ay, by) + pad;
            const float verts[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
            size_t off = alloc_verts(verts, sizeof(verts), 16);

            DrawOp op{};
            op.kind = DrawOp::Line;
            op.clip_id = cmd.clip_id;
            op.vb_byte_offset = off;
            op.vertex_count = 6;
            op.instance_count = 1;
            op.line_seg[0] = ax; op.line_seg[1] = ay; op.line_seg[2] = bx; op.line_seg[3] = by;
            op.line_col[0] = ln.color.r; op.line_col[1] = ln.color.g;
            op.line_col[2] = ln.color.b; op.line_col[3] = ln.color.a;
            op.line_thick = thick;
            draw_ops_.push_back(std::move(op));
        } else if (cmd.kind == PrimitiveKind::CustomGpuDraw) {
            const auto& cd = scene.custom_draw(cmd);
            if (cd.callback) {
                DrawOp op{};
                op.kind = DrawOp::Custom;
                op.clip_id = cmd.clip_id;
                op.custom_cb = cd.callback;
                op.custom_bounds_px = {cd.bounds.x * dpi_scale, cd.bounds.y * dpi_scale,
                                       cd.bounds.w * dpi_scale, cd.bounds.h * dpi_scale};
                draw_ops_.push_back(std::move(op));
            }
        }
    }

    while (!active_layers_scratch_.empty()) {
        ActiveLayerState popped = active_layers_scratch_.back();
        active_layers_scratch_.pop_back();
        DrawOp op{};
        op.kind = DrawOp::PopL;
        op.layer_slot = popped.slot;
        op.layer_opacity = popped.opacity;
        draw_ops_.push_back(std::move(op));
        if (popped.opacity > 0.0f && !scaled_clips_[popped.parent_clip_id].scissor.empty()) {
            float tint[4] = {1.0f, 1.0f, 1.0f, popped.opacity};
            float params[4] = {0.0f, 0.0f, 0.0f, 2.0f};
            append_tex_quad(popped.parent_clip_id, layer_pool_[popped.slot].desc_set, false,
                            0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_),
                            0.0f, 0.0f, 1.0f, 1.0f, tint, params);
        }
    }

    if (!vb_staging_.empty()) {
        if (!ensure_vb_capacity(slot, vb_staging_.size())) return;
        std::memcpy(slot.vb_mapped, vb_staging_.data(), vb_staging_.size());
    }

    vk::VkFramebuffer root_fb = headless_fb_;
    vk::VkImage root_img = headless_image_;
    if (!headless_) {
        vk::VkResult acq = vk_->vkAcquireNextImageKHR(
            device_, swapchain_, ~0ull, slot.img_avail, 0, &acquired_image_idx_);
        if (acq == vk::VK_ERROR_OUT_OF_DATE_KHR) {
            if (!recreate_swapchain(current_vsync_)) return;
            acq = vk_->vkAcquireNextImageKHR(
                device_, swapchain_, ~0ull, slot.img_avail, 0, &acquired_image_idx_);
        }
        if (acq == vk::VK_SUBOPTIMAL_KHR) {
            swapchain_dirty_ = true;
        } else if (acq == vk::VK_ERROR_DEVICE_LOST) {
            device_lost_ = true;
            return;
        } else if (acq != vk::VK_SUCCESS) {
            swapchain_dirty_ = true;
            return;
        }
        if (acquired_image_idx_ >= swapchain_fbs_.size() ||
            acquired_image_idx_ >= swapchain_images_.size() ||
            acquired_image_idx_ >= swapchain_render_done_.size()) {
            swapchain_dirty_ = true;
            return;
        }
        root_fb = swapchain_fbs_[acquired_image_idx_];
        root_img = swapchain_images_[acquired_image_idx_];
    }
    if (!root_fb || !root_img) return;

    vk_->vkResetCommandBuffer(slot.cmd, 0);

    vk::VkCommandBufferBeginInfo cbbi{};
    cbbi.sType = vk::VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    cbbi.flags = vk::kVK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk_->vkBeginCommandBuffer(slot.cmd, &cbbi);
    active_cmd_ = slot.cmd;
    active_fence_ = slot.in_flight;

    if (!scene.pre_pass_callbacks().empty()) {
        // Execute application compute dispatches and offscreen render passes before opening the UI render pass,
        // because Vulkan forbids `vkCmdDispatch` and nested `vkCmdBeginRenderPass` inside an active render pass.
        for (const auto& pre_cb : scene.pre_pass_callbacks()) {
            if (pre_cb) pre_cb(*this);
        }
        vk::VkMemoryBarrier mb{};
        mb.sType = vk::VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = vk::kVK_ACCESS_MEMORY_WRITE_BIT;
        mb.dstAccessMask = vk::kVK_ACCESS_SHADER_READ_BIT | vk::kVK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
        vk_->vkCmdPipelineBarrier(
            slot.cmd,
            vk::kVK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            vk::kVK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | vk::kVK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            0, 1, &mb, 0, nullptr, 0, nullptr);
    }

    const vk::VkViewport vp{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
    const vk::VkRect2D full_area{{0, 0}, {static_cast<uint32_t>(width_), static_cast<uint32_t>(height_)}};

    auto begin_pass = [&](vk::VkFramebuffer fb, bool clear, Color c) {
        vk::VkClearValue cv{};
        float ca = clear ? c.a : 0.0f;
        cv.color.float32[0] = c.r * ca;
        cv.color.float32[1] = c.g * ca;
        cv.color.float32[2] = c.b * ca;
        cv.color.float32[3] = ca;

        vk::VkRenderPassBeginInfo rpbi{};
        rpbi.sType = vk::VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = clear ? clear_render_pass_ : load_render_pass_;
        rpbi.framebuffer = fb;
        rpbi.renderArea = full_area;
        rpbi.clearValueCount = clear ? 1 : 0;
        rpbi.pClearValues = clear ? &cv : nullptr;
        vk_->vkCmdBeginRenderPass(slot.cmd, &rpbi, vk::VK_SUBPASS_CONTENTS_INLINE);
        vk_->vkCmdSetViewport(slot.cmd, 0, 1, &vp);
    };

    float root_ca = clear_color.a > 0.0f ? clear_color.a : 1.0f;
    begin_pass(root_fb, true, {clear_color.r, clear_color.g, clear_color.b, root_ca});
    fb_stack_scratch_.clear();
    vk::VkPipeline bound_pipe = 0;

    for (const auto& op : draw_ops_) {
        if (op.kind == DrawOp::PushL) {
            vk_->vkCmdEndRenderPass(slot.cmd);
            fb_stack_scratch_.push_back(op.layer_slot);
            begin_pass(layer_pool_[op.layer_slot].fb, true, {0, 0, 0, 0});
            bound_pipe = 0;
            continue;
        }
        if (op.kind == DrawOp::PopL) {
            vk_->vkCmdEndRenderPass(slot.cmd);
            if (!fb_stack_scratch_.empty()) fb_stack_scratch_.pop_back();

            vk::VkImageMemoryBarrier bar{};
            bar.sType = vk::VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            bar.srcAccessMask = vk::kVK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            bar.dstAccessMask = vk::kVK_ACCESS_SHADER_READ_BIT;
            bar.oldLayout = vk::VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            bar.newLayout = vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            bar.srcQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
            bar.dstQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
            bar.image = layer_pool_[op.layer_slot].image;
            bar.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vk_->vkCmdPipelineBarrier(
                slot.cmd,
                vk::kVK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                vk::kVK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                0, 0, nullptr, 0, nullptr, 1, &bar);

            vk::VkFramebuffer parent_fb = fb_stack_scratch_.empty() ? root_fb : layer_pool_[fb_stack_scratch_.back()].fb;
            begin_pass(parent_fb, false, {});
            bound_pipe = 0;
            continue;
        }

        const ClipStatePx& op_clip = scaled_clips_[op.clip_id];
        auto clamp_floor_vk = [](float v, int max_v) noexcept -> int {
            if (!std::isfinite(v)) return 0;
            const double d = std::floor(static_cast<double>(v));
            if (d <= 0.0) return 0;
            if (d >= static_cast<double>(max_v)) return max_v;
            return static_cast<int>(d);
        };
        auto clamp_ceil_vk = [](float v, int max_v) noexcept -> int {
            if (!std::isfinite(v)) return 0;
            const double d = std::ceil(static_cast<double>(v));
            if (d <= 0.0) return 0;
            if (d >= static_cast<double>(max_v)) return max_v;
            return static_cast<int>(d);
        };
        int sx0 = clamp_floor_vk(op_clip.scissor.x, width_);
        int sy0 = clamp_floor_vk(op_clip.scissor.y, height_);
        int sx1 = clamp_ceil_vk(op_clip.scissor.right(), width_);
        int sy1 = clamp_ceil_vk(op_clip.scissor.bottom(), height_);
        if (sx1 <= sx0 || sy1 <= sy0) continue;

        vk::VkRect2D sc{{sx0, sy0}, {static_cast<uint32_t>(sx1 - sx0), static_cast<uint32_t>(sy1 - sy0)}};
        vk_->vkCmdSetScissor(slot.cmd, 0, 1, &sc);

        if (op.kind == DrawOp::Custom) {
            op.custom_cb(*this, op.custom_bounds_px, op_clip.scissor);
            vk_->vkCmdSetViewport(slot.cmd, 0, 1, &vp);
            bound_pipe = 0;
            continue;
        }

        PushConstants pc{};
        pc.viewport[0] = static_cast<float>(width_);
        pc.viewport[1] = static_cast<float>(height_);
        pc.viewport[2] = op.line_thick;
        pc.clip_rect[0] = op_clip.r0_rect.x; pc.clip_rect[1] = op_clip.r0_rect.y;
        pc.clip_rect[2] = op_clip.r0_rect.w; pc.clip_rect[3] = op_clip.r0_rect.h;
        pc.clip_radii[0] = op_clip.r0_radii.tr; pc.clip_radii[1] = op_clip.r0_radii.br;
        pc.clip_radii[2] = op_clip.r0_radii.tl; pc.clip_radii[3] = op_clip.r0_radii.bl;
        pc.outer_clip_rect[0] = op_clip.r1_rect.x; pc.outer_clip_rect[1] = op_clip.r1_rect.y;
        pc.outer_clip_rect[2] = op_clip.r1_rect.w; pc.outer_clip_rect[3] = op_clip.r1_rect.h;
        pc.outer_clip_radii[0] = op_clip.r1_radii.tr; pc.outer_clip_radii[1] = op_clip.r1_radii.br;
        pc.outer_clip_radii[2] = op_clip.r1_radii.tl; pc.outer_clip_radii[3] = op_clip.r1_radii.bl;
        std::memcpy(pc.extra0, op.line_seg, sizeof(pc.extra0));
        std::memcpy(pc.extra1, op.line_col, sizeof(pc.extra1));

        const vk::VkDeviceSize vb_off = static_cast<vk::VkDeviceSize>(op.vb_byte_offset);
        vk_->vkCmdBindVertexBuffers(slot.cmd, 0, 1, &slot.vb, &vb_off);

        auto bind_pipe_if_needed = [&](vk::VkPipeline pipe) {
            if (bound_pipe != pipe) {
                vk_->vkCmdBindPipeline(slot.cmd, vk::VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
                bound_pipe = pipe;
            }
        };

        if (op.kind == DrawOp::Quad) {
            bind_pipe_if_needed(quad_pipe_);
            vk_->vkCmdPushConstants(slot.cmd, shared_->no_tex_layout,
                                    vk::kVK_SHADER_STAGE_VERTEX_BIT | vk::kVK_SHADER_STAGE_FRAGMENT_BIT,
                                    0, sizeof(pc), &pc);
        } else if (op.kind == DrawOp::Tex || op.kind == DrawOp::Msdf) {
            bind_pipe_if_needed(op.kind == DrawOp::Msdf ? msdf_pipe_ : tex_pipe_);
            vk_->vkCmdBindDescriptorSets(slot.cmd, vk::VK_PIPELINE_BIND_POINT_GRAPHICS,
                                         shared_->tex_layout, 0, 1, &op.desc_set, 0, nullptr);
            vk_->vkCmdPushConstants(slot.cmd, shared_->tex_layout,
                                    vk::kVK_SHADER_STAGE_VERTEX_BIT | vk::kVK_SHADER_STAGE_FRAGMENT_BIT,
                                    0, sizeof(pc), &pc);
        } else if (op.kind == DrawOp::Line) {
            bind_pipe_if_needed(line_pipe_);
            vk_->vkCmdPushConstants(slot.cmd, shared_->no_tex_layout,
                                    vk::kVK_SHADER_STAGE_VERTEX_BIT | vk::kVK_SHADER_STAGE_FRAGMENT_BIT,
                                    0, sizeof(pc), &pc);
        } else if (op.kind == DrawOp::Mesh) {
            bind_pipe_if_needed(mesh_pipe_);
            vk_->vkCmdPushConstants(slot.cmd, shared_->no_tex_layout,
                                    vk::kVK_SHADER_STAGE_VERTEX_BIT | vk::kVK_SHADER_STAGE_FRAGMENT_BIT,
                                    0, sizeof(pc), &pc);
        }
        vk_->vkCmdDraw(slot.cmd, op.vertex_count, op.instance_count, 0, 0);
        ++last_draw_calls_;
    }

    vk_->vkCmdEndRenderPass(slot.cmd);

    vk::VkImageMemoryBarrier final_bar{};
    final_bar.sType = vk::VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    final_bar.srcAccessMask = vk::kVK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    final_bar.dstAccessMask = headless_ ? vk::kVK_ACCESS_TRANSFER_READ_BIT : 0;
    final_bar.oldLayout = vk::VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    final_bar.newLayout = headless_ ? vk::VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : vk::VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    final_bar.srcQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
    final_bar.dstQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
    final_bar.image = root_img;
    final_bar.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vk_->vkCmdPipelineBarrier(
        slot.cmd,
        vk::kVK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        headless_ ? vk::kVK_PIPELINE_STAGE_TRANSFER_BIT : vk::kVK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0, 0, nullptr, 0, nullptr, 1, &final_bar);

    active_cmd_ = nullptr;
    active_fence_ = 0;
    vk_->vkEndCommandBuffer(slot.cmd);

    vk::VkFlags wait_stage = vk::kVK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    vk::VkSubmitInfo si{};
    si.sType = vk::VK_STRUCTURE_TYPE_SUBMIT_INFO;
    if (!headless_) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &slot.img_avail;
        si.pWaitDstStageMask = &wait_stage;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &swapchain_render_done_[acquired_image_idx_];
    }
    si.commandBufferCount = 1;
    si.pCommandBuffers = &slot.cmd;

    vk_->vkResetFences(device_, 1, &slot.in_flight);
    vk::VkResult sub_res = vk_->vkQueueSubmit(queue_, 1, &si, slot.in_flight);
    if (sub_res != vk::VK_SUCCESS) {
        // Avoid leaving `slot.in_flight` permanently unsignaled on submit failure.
        device_lost_ = true;
        return;
    }
    frame_ready_to_present_ = !headless_;
}

Status VulkanBackend::present(bool vsync) {
    if (device_lost_) {
        return Status::error(StatusCode::DeviceLost, "Vulkan device lost");
    }
    if (headless_) {
        FrameSlot& slot = frames_[current_frame_];
        vk_->vkWaitForFences(device_, 1, &slot.in_flight, vk::kVK_TRUE, ~0ull);
        current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;
        return Status::Ok();
    }
    if (vsync != current_vsync_) {
        swapchain_dirty_ = true;
        current_vsync_ = vsync;
    }
    if (!frame_ready_to_present_ || !swapchain_ || acquired_image_idx_ >= swapchain_render_done_.size()) {
        return Status::Ok();
    }
    frame_ready_to_present_ = false;

    vk::VkPresentInfoKHR pi{};
    pi.sType = vk::VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &swapchain_render_done_[acquired_image_idx_];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &acquired_image_idx_;

    vk::VkResult res = vk_->vkQueuePresentKHR(queue_, &pi);
    current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;

    if (res == vk::VK_ERROR_OUT_OF_DATE_KHR || res == vk::VK_SUBOPTIMAL_KHR) {
        swapchain_dirty_ = true;
        return Status::Ok();
    }
    if (res == vk::VK_ERROR_DEVICE_LOST) {
        device_lost_ = true;
        return Status::error(StatusCode::DeviceLost, "Vulkan device lost during present");
    }
    if (res != vk::VK_SUCCESS) {
        return Status::error(StatusCode::GraphicsError, "vkQueuePresentKHR failed");
    }
    return Status::Ok();
}

bool VulkanBackend::readback_rgba8(std::vector<uint8_t>& out_rgba8) {
    if (!headless_ || !device_ || !headless_image_ || width_ <= 0 || height_ <= 0) return false;
    vk_->vkDeviceWaitIdle(device_);

    const size_t total_bytes = static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4;
    vk::VkBuffer staging = 0;
    vk::VkDeviceMemory staging_mem = 0;
    if (!create_buffer(total_bytes, vk::kVK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       vk::kVK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk::kVK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       staging, staging_mem)) {
        return false;
    }

    bool ok = exec_one_shot([&](vk::VkCommandBuffer cmd) {
        vk::VkBufferImageCopy bic{};
        bic.imageSubresource = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bic.imageExtent = {static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), 1};
        vk_->vkCmdCopyImageToBuffer(cmd, headless_image_, vk::VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    staging, 1, &bic);
    });

    if (ok) {
        void* mapped = nullptr;
        if (vk_->vkMapMemory(device_, staging_mem, 0, total_bytes, 0, &mapped) == vk::VK_SUCCESS && mapped) {
            out_rgba8.resize(total_bytes);
            std::memcpy(out_rgba8.data(), mapped, total_bytes);
            vk_->vkUnmapMemory(device_, staging_mem);
        } else {
            ok = false;
        }
    }

    vk_->vkDestroyBuffer(device_, staging, nullptr);
    vk_->vkFreeMemory(device_, staging_mem, nullptr);
    return ok;
}

namespace {

vk::VkFormat to_vk_texture_format(TextureFormat fmt) noexcept {
    switch (fmt) {
        case TextureFormat::R8Unorm:     return vk::VK_FORMAT_R8_UNORM;
        case TextureFormat::Bgra8Unorm:  return vk::VK_FORMAT_B8G8R8A8_UNORM;
        case TextureFormat::Rgba16Float: return vk::VK_FORMAT_R16G16B16A16_SFLOAT;
        case TextureFormat::Rgba8Unorm:
        default:                         return vk::VK_FORMAT_R8G8B8A8_UNORM;
    }
}

} // namespace

TextureHandle VulkanBackend::create_rgba8_texture(int width, int height, const uint8_t* initial_rgba8) {
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = TextureFormat::Rgba8Unorm;
    desc.usage = static_cast<uint8_t>(TextureUsage::Sampled);
    desc.initial_data = initial_rgba8;
    desc.initial_stride_bytes = width * 4;
    return create_texture(desc);
}

bool VulkanBackend::update_rgba8_texture(TextureHandle tex, int x, int y, int w, int h,
                                         const uint8_t* rgba8, int stride_bytes) {
    return update_texture(tex, x, y, w, h, rgba8, stride_bytes);
}

TextureHandle VulkanBackend::create_texture(const TextureDesc& desc) {
    if (!device_ || !shared_ || desc.width <= 0 || desc.height <= 0) return {};

    const vk::VkFormat vk_fmt = to_vk_texture_format(desc.format);
    const int bpp = bytes_per_pixel(desc.format);

    GpuTextureEntry entry{};
    entry.width = desc.width;
    entry.height = desc.height;
    entry.format = desc.format;

    vk::VkFlags vk_usage = vk::kVK_IMAGE_USAGE_TRANSFER_DST_BIT | vk::kVK_IMAGE_USAGE_SAMPLED_BIT;
    if ((desc.usage & static_cast<uint8_t>(TextureUsage::RenderTarget)) != 0) {
        vk_usage |= vk::kVK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | vk::kVK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((desc.usage & static_cast<uint8_t>(TextureUsage::Storage)) != 0) {
        vk_usage |= vk::kVK_IMAGE_USAGE_STORAGE_BIT;
    }

    vk::VkImageCreateInfo ici{};
    ici.sType = vk::VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = vk::VK_IMAGE_TYPE_2D;
    ici.format = vk_fmt;
    ici.extent = {static_cast<uint32_t>(desc.width), static_cast<uint32_t>(desc.height), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = vk::kVK_SAMPLE_COUNT_1_BIT;
    ici.tiling = vk::VK_IMAGE_TILING_OPTIMAL;
    ici.usage = vk_usage;
    ici.sharingMode = vk::VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = vk::VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk_->vkCreateImage(device_, &ici, nullptr, &entry.image) != vk::VK_SUCCESS) {
        // Retry without STORAGE_BIT if the driver does not expose storage image support for this format.
        ici.usage &= ~vk::kVK_IMAGE_USAGE_STORAGE_BIT;
        if (vk_->vkCreateImage(device_, &ici, nullptr, &entry.image) != vk::VK_SUCCESS) {
            return {};
        }
    }

    vk::VkMemoryRequirements req{};
    vk_->vkGetImageMemoryRequirements(device_, entry.image, &req);
    uint32_t mem_idx = find_memory_type(req.memoryTypeBits, vk::kVK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_idx == ~0u) mem_idx = find_memory_type(req.memoryTypeBits, 0);
    if (mem_idx == ~0u) {
        vk_->vkDestroyImage(device_, entry.image, nullptr);
        return {};
    }

    vk::VkMemoryAllocateInfo mai{};
    mai.sType = vk::VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mem_idx;
    if (vk_->vkAllocateMemory(device_, &mai, nullptr, &entry.memory) != vk::VK_SUCCESS ||
        vk_->vkBindImageMemory(device_, entry.image, entry.memory, 0) != vk::VK_SUCCESS) {
        if (entry.memory) vk_->vkFreeMemory(device_, entry.memory, nullptr);
        vk_->vkDestroyImage(device_, entry.image, nullptr);
        return {};
    }

    vk::VkImageViewCreateInfo ivci{};
    ivci.sType = vk::VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = entry.image;
    ivci.viewType = vk::VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = vk_fmt;
    ivci.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vk_->vkCreateImageView(device_, &ivci, nullptr, &entry.view) != vk::VK_SUCCESS) {
        vk_->vkFreeMemory(device_, entry.memory, nullptr);
        vk_->vkDestroyImage(device_, entry.image, nullptr);
        return {};
    }

    entry.pool = obtain_descriptor_pool(2);
    vk::VkDescriptorSetLayout layouts[2] = {shared_->tex_set_layout, shared_->tex_set_layout};
    vk::VkDescriptorSet sets[2]{};
    vk::VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = vk::VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = entry.pool;
    dsai.descriptorSetCount = 2;
    dsai.pSetLayouts = layouts;
    if (!entry.pool || vk_->vkAllocateDescriptorSets(device_, &dsai, sets) != vk::VK_SUCCESS) {
        if (entry.pool) release_descriptor_pool_slots(entry.pool, 2);
        vk_->vkDestroyImageView(device_, entry.view, nullptr);
        vk_->vkFreeMemory(device_, entry.memory, nullptr);
        vk_->vkDestroyImage(device_, entry.image, nullptr);
        return {};
    }
    entry.desc_linear = sets[0];
    entry.desc_nearest = sets[1];

    vk::VkDescriptorImageInfo dii[2]{};
    dii[0] = {shared_->linear_sampler, entry.view, vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    dii[1] = {shared_->nearest_sampler, entry.view, vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};

    vk::VkWriteDescriptorSet wds[2]{};
    for (int i = 0; i < 2; ++i) {
        wds[i].sType = vk::VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wds[i].dstSet = sets[i];
        wds[i].dstBinding = 0;
        wds[i].descriptorCount = 1;
        wds[i].descriptorType = vk::VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wds[i].pImageInfo = &dii[i];
    }
    vk_->vkUpdateDescriptorSets(device_, 2, wds, 0, nullptr);

    const uint64_t id = shared_->next_tex_id++;
    void* srv_ptr = reinterpret_cast<void*>(static_cast<uintptr_t>(entry.view));
    shared_->textures[id] = entry;
    TextureHandle th{id, srv_ptr, desc.width, desc.height, device_epoch(), desc.format, false};

    if (desc.initial_data) {
        update_texture(th, 0, 0, desc.width, desc.height, desc.initial_data,
                       desc.initial_stride_bytes > 0 ? desc.initial_stride_bytes : (desc.width * bpp));
    } else {
        exec_one_shot([&](vk::VkCommandBuffer cmd) {
            vk::VkImageMemoryBarrier bar{};
            bar.sType = vk::VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            bar.srcAccessMask = 0;
            bar.dstAccessMask = vk::kVK_ACCESS_SHADER_READ_BIT;
            bar.oldLayout = vk::VK_IMAGE_LAYOUT_UNDEFINED;
            bar.newLayout = vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            bar.srcQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
            bar.dstQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
            bar.image = entry.image;
            bar.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vk_->vkCmdPipelineBarrier(cmd, vk::kVK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                      vk::kVK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                      0, 0, nullptr, 0, nullptr, 1, &bar);
        });
        shared_->textures[id].initialized = true;
    }
    return th;
}

bool VulkanBackend::update_texture(TextureHandle tex, int x, int y, int w, int h,
                                   const void* data, int stride_bytes) {
    if (!owns_texture(tex) || !device_ || !shared_ || !data || w <= 0 || h <= 0) return false;
    auto it = shared_->textures.find(tex.id);
    if (it == shared_->textures.end() || !it->second.image) return false;

    const int bpp = bytes_per_pixel(it->second.format);
    const int eff_stride = stride_bytes > 0 ? stride_bytes : (w * bpp);
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(it->second.width, x + w);
    const int y1 = std::min(it->second.height, y + h);
    if (x1 <= x0 || y1 <= y0) return false;
    const int rw = x1 - x0;
    const int rh = y1 - y0;

    const auto* src_bytes = static_cast<const uint8_t*>(data);
    const uint8_t* src_base = src_bytes
                            + static_cast<size_t>(y0 - y) * static_cast<size_t>(eff_stride)
                            + static_cast<size_t>(x0 - x) * static_cast<size_t>(bpp);

    const size_t byte_len = static_cast<size_t>(rw) * static_cast<size_t>(rh) * static_cast<size_t>(bpp);
    vk::VkBuffer staging = 0;
    vk::VkDeviceMemory staging_mem = 0;
    if (!create_buffer(byte_len, vk::kVK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       vk::kVK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk::kVK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       staging, staging_mem)) {
        return false;
    }

    void* mapped = nullptr;
    if (vk_->vkMapMemory(device_, staging_mem, 0, byte_len, 0, &mapped) != vk::VK_SUCCESS || !mapped) {
        vk_->vkDestroyBuffer(device_, staging, nullptr);
        vk_->vkFreeMemory(device_, staging_mem, nullptr);
        return false;
    }
    if (eff_stride == rw * bpp) {
        std::memcpy(mapped, src_base, byte_len);
    } else {
        auto* dst = static_cast<uint8_t*>(mapped);
        for (int row = 0; row < rh; ++row) {
            std::memcpy(dst + static_cast<size_t>(row) * static_cast<size_t>(rw * bpp),
                        src_base + static_cast<size_t>(row) * static_cast<size_t>(eff_stride),
                        static_cast<size_t>(rw * bpp));
        }
    }
    vk_->vkUnmapMemory(device_, staging_mem);

    const bool was_init = it->second.initialized;
    bool ok = exec_one_shot([&](vk::VkCommandBuffer cmd) {
        vk::VkImageMemoryBarrier to_dst{};
        to_dst.sType = vk::VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        to_dst.srcAccessMask = was_init ? vk::kVK_ACCESS_SHADER_READ_BIT : 0;
        to_dst.dstAccessMask = vk::kVK_ACCESS_TRANSFER_WRITE_BIT;
        to_dst.oldLayout = was_init ? vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : vk::VK_IMAGE_LAYOUT_UNDEFINED;
        to_dst.newLayout = vk::VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_dst.srcQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
        to_dst.dstQueueFamilyIndex = vk::kVK_QUEUE_FAMILY_IGNORED;
        to_dst.image = it->second.image;
        to_dst.subresourceRange = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk_->vkCmdPipelineBarrier(
            cmd,
            was_init ? vk::kVK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : vk::kVK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            vk::kVK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &to_dst);

        vk::VkBufferImageCopy bic{};
        bic.imageSubresource = {vk::kVK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bic.imageOffset = {x0, y0, 0};
        bic.imageExtent = {static_cast<uint32_t>(rw), static_cast<uint32_t>(rh), 1};
        vk_->vkCmdCopyBufferToImage(cmd, staging, it->second.image,
                                    vk::VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);

        vk::VkImageMemoryBarrier to_read = to_dst;
        to_read.srcAccessMask = vk::kVK_ACCESS_TRANSFER_WRITE_BIT;
        to_read.dstAccessMask = vk::kVK_ACCESS_SHADER_READ_BIT;
        to_read.oldLayout = vk::VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_read.newLayout = vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vk_->vkCmdPipelineBarrier(
            cmd,
            vk::kVK_PIPELINE_STAGE_TRANSFER_BIT,
            vk::kVK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &to_read);
    });
    if (ok) it->second.initialized = true;

    vk_->vkDestroyBuffer(device_, staging, nullptr);
    vk_->vkFreeMemory(device_, staging_mem, nullptr);
    return ok;
}

TextureHandle VulkanBackend::import_native_texture(const NativeTextureImportDesc& desc) {
    if (!device_ || !shared_ || !desc.native_view_or_handle || desc.width <= 0 || desc.height <= 0) {
        return {};
    }
    const auto ext_view = static_cast<vk::VkImageView>(reinterpret_cast<uintptr_t>(desc.native_view_or_handle));
    const auto ext_img = static_cast<vk::VkImage>(reinterpret_cast<uintptr_t>(desc.native_resource));

    GpuTextureEntry entry{};
    entry.image = ext_img;
    entry.view = ext_view;
    entry.width = desc.width;
    entry.height = desc.height;
    entry.format = desc.format;
    entry.initialized = true;
    entry.imported = true;
    entry.pool = obtain_descriptor_pool(2);

    vk::VkDescriptorSetLayout layouts[2] = {shared_->tex_set_layout, shared_->tex_set_layout};
    vk::VkDescriptorSet sets[2]{};
    vk::VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = vk::VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = entry.pool;
    dsai.descriptorSetCount = 2;
    dsai.pSetLayouts = layouts;
    if (!entry.pool || vk_->vkAllocateDescriptorSets(device_, &dsai, sets) != vk::VK_SUCCESS) {
        if (entry.pool) release_descriptor_pool_slots(entry.pool, 2);
        return {};
    }
    entry.desc_linear = sets[0];
    entry.desc_nearest = sets[1];

    vk::VkDescriptorImageInfo dii[2]{};
    dii[0] = {shared_->linear_sampler, entry.view, vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    dii[1] = {shared_->nearest_sampler, entry.view, vk::VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};

    vk::VkWriteDescriptorSet wds[2]{};
    for (int i = 0; i < 2; ++i) {
        wds[i].sType = vk::VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wds[i].dstSet = sets[i];
        wds[i].dstBinding = 0;
        wds[i].descriptorCount = 1;
        wds[i].descriptorType = vk::VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wds[i].pImageInfo = &dii[i];
    }
    vk_->vkUpdateDescriptorSets(device_, 2, wds, 0, nullptr);

    const uint64_t id = shared_->next_tex_id++;
    shared_->textures[id] = entry;
    return TextureHandle{id, desc.native_view_or_handle, desc.width, desc.height, device_epoch(), desc.format, true};
}

void VulkanBackend::release_imported_texture(TextureHandle& tex) {
    destroy_texture(tex);
}

bool VulkanBackend::get_native_vulkan_handles(NativeVulkanHandles& out) const {
    if (!instance_ || !phys_dev_ || !device_ || !queue_ || !vk_) return false;
    out.instance = instance_;
    out.physical_device = phys_dev_;
    out.device = device_;
    out.queue = queue_;
    out.queue_family = queue_family_;
    out.get_instance_proc_addr = reinterpret_cast<void*>(vk_->vkGetInstanceProcAddr);
    out.active_frame_fence = reinterpret_cast<void*>(static_cast<uintptr_t>(active_fence_));
    return true;
}

void VulkanBackend::add_device_teardown_callback(std::function<void()> cb) {
    if (shared_ && cb) {
        shared_->teardown_callbacks.push_back(std::move(cb));
    }
}

void* VulkanBackend::native_texture_resource(TextureHandle tex) const {
    if (!owns_texture(tex) || !shared_) return nullptr;
    auto it = shared_->textures.find(tex.id);
    if (it == shared_->textures.end()) return nullptr;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(it->second.image));
}

void* VulkanBackend::native_texture_render_target(TextureHandle tex) const {
    if (!owns_texture(tex) || !shared_) return nullptr;
    auto it = shared_->textures.find(tex.id);
    if (it == shared_->textures.end()) return nullptr;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(it->second.view));
}

void VulkanBackend::destroy_texture(TextureHandle& tex) {
    if (owns_texture(tex) && device_ && shared_) {
        auto it = shared_->textures.find(tex.id);
        if (it != shared_->textures.end()) {
            vk_->vkDeviceWaitIdle(device_);
            auto& e = it->second;
            if (e.pool) {
                vk::VkDescriptorSet sets[2] = {e.desc_linear, e.desc_nearest};
                vk_->vkFreeDescriptorSets(device_, e.pool, 2, sets);
                for (auto& pt : shared_->desc_pools) {
                    if (pt.pool == e.pool && pt.allocated >= 2) {
                        pt.allocated -= 2;
                        break;
                    }
                }
            }
            if (!e.imported) {
                if (e.view) vk_->vkDestroyImageView(device_, e.view, nullptr);
                if (e.image) vk_->vkDestroyImage(device_, e.image, nullptr);
                if (e.memory) vk_->vkFreeMemory(device_, e.memory, nullptr);
            }
            shared_->textures.erase(it);
        }
    }
    tex = {};
}

} // namespace prismaui

#endif // _WIN32 || __linux__
