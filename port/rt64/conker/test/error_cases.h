// CPU cases for the errors that plume reports: which results of Vulkan end the game, and which do not.
// The real classes of plume run on fake Vulkan functions. No Vulkan loader, no device and no window.
#pragma once
#include "shared/rt64_video_interface.h"
#include "session_cases.h"
#include "conker/rt64_conker_antialias.h"
#include "hle/rt64_present_queue.h"
#include "hle/rt64_workload_queue.h"
#include "plume_vulkan.h"
#include "render/rt64_render_worker.h"
#include <cstring>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <tuple>
#ifndef _WIN32
#include <cerrno>
#include <dlfcn.h>
#include <pthread.h>
#endif

namespace RT64::Conker {
    inline std::atomic<int> threadsLeft{-1}; // The system refuses each new thread after this number. Below 0: none.
}
#ifndef _WIN32
// std::thread calls this one in place of the one of the C library.
extern "C" __attribute__((visibility("default"), used)) inline int pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *data) noexcept {
    static const auto real = reinterpret_cast<int (*)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *)>(dlsym(RTLD_NEXT, "pthread_create"));
    if (RT64::Conker::threadsLeft > 0) RT64::Conker::threadsLeft--;
    else if (RT64::Conker::threadsLeft == 0) return EAGAIN;
    return real(thread, attributes, run, data);
}
#endif

namespace RT64::Conker {
    // The one Vulkan function that fails, and its result. All others succeed. The first later calls of it succeed too.
    struct Fault {
        std::string call;
        VkResult result = VK_SUCCESS;
        unsigned hits = 0, later = 0;
    };
    inline Fault fault;

    // The objects that exist now, by the name in vkCreateName and vkDestroyName.
    struct Alive {
        std::mutex mutex;
        std::map<std::string, int> count;
        void add(const std::string &call, const char *verb, int change) {
            if (call.rfind(verb, 0) != 0) return;
            const std::scoped_lock lock(mutex);
            count[call.substr(strlen(verb))] += change;
        }
        std::map<std::string, int> now() {
            const std::scoped_lock lock(mutex);
            auto existing = count;
            for (auto it = existing.begin(); it != existing.end();) it = it->second ? std::next(it) : existing.erase(it);
            return existing;
        }
    };
    inline Alive alive;
    inline std::atomic<uint64_t> creations; // all successful calls that make an object

    inline VkResult fakeResult(const char *call) {
        if (fault.call != call) return VK_SUCCESS;
        if (fault.later) {
            fault.later--;
            return VK_SUCCESS;
        }
        fault.hits++;
        return fault.result;
    }

    // A function that writes a new handle to its last parameter.
    template<class... Args> VkResult fakeCreate(const char *call, Args... args) {
        auto *handle = std::get<sizeof...(Args) - 1>(std::make_tuple(args...));
        static std::atomic<uintptr_t> last;
        const VkResult result = fakeResult(call);
        if (result == VK_SUCCESS) {
            *handle = reinterpret_cast<std::decay_t<decltype(*handle)>>(++last);
            alive.add(call, "vkCreate", 1);
            creations++;
        }
        return result;
    }

    // The object is the parameter before the last one. Vulkan ignores an empty one.
    template<class... Args> void fakeDestroy(const char *call, Args... args) {
        if (std::get<sizeof...(Args) - 2>(std::make_tuple(args...))) alive.add(call, "vkDestroy", -1);
    }

#define FAKE_CREATE(table, name) table name = [](auto... args) { return fakeCreate(#name, args...); }
#define FAKE_RESULT(table, name) table name = [](auto...) { return fakeResult(#name); }
#define FAKE_VOID(table, name) table name = [](auto...) {}
#define FAKE_DESTROY(table, name) table name = [](auto... args) { fakeDestroy(#name, args...); }

    inline void fakeVulkan() {
        FAKE_CREATE(, vkCreateBufferView);
        FAKE_CREATE(, vkCreateCommandPool);
        FAKE_CREATE(, vkCreateComputePipelines);
        FAKE_CREATE(, vkCreateDescriptorPool);
        FAKE_CREATE(, vkCreateDescriptorSetLayout);
        FAKE_CREATE(, vkCreateFence);
        FAKE_CREATE(, vkCreateFramebuffer);
        FAKE_CREATE(, vkCreateGraphicsPipelines);
        FAKE_CREATE(, vkCreateImageView);
        FAKE_CREATE(, vkCreatePipelineLayout);
        FAKE_CREATE(, vkCreateQueryPool);
        FAKE_CREATE(, vkCreateRenderPass);
        FAKE_CREATE(, vkCreateSampler);
        FAKE_CREATE(, vkCreateSemaphore);
        FAKE_CREATE(, vkCreateShaderModule);
        FAKE_CREATE(, vkCreateSwapchainKHR);
        FAKE_CREATE(, vkAllocateCommandBuffers);
        FAKE_CREATE(, vkAllocateDescriptorSets);
        FAKE_RESULT(, vkAcquireNextImageKHR);
        FAKE_RESULT(, vkBeginCommandBuffer);
        FAKE_RESULT(, vkEndCommandBuffer);
        FAKE_RESULT(, vkGetQueryPoolResults);
        FAKE_RESULT(, vkGetRefreshCycleDurationGOOGLE);
        FAKE_RESULT(, vkQueuePresentKHR);
        FAKE_RESULT(, vkQueueSubmit);
        FAKE_RESULT(, vkResetCommandBuffer);
        FAKE_RESULT(, vkResetFences);
        FAKE_RESULT(, vkWaitForFences);
        FAKE_VOID(, vkCmdBeginRenderPass);
        FAKE_VOID(, vkCmdBindDescriptorSets);
        FAKE_VOID(, vkCmdBindPipeline);
        FAKE_VOID(, vkCmdBindVertexBuffers);
        FAKE_VOID(, vkCmdClearAttachments);
        FAKE_VOID(, vkCmdCopyImage);
        FAKE_VOID(, vkCmdDispatch);
        FAKE_VOID(, vkCmdDraw);
        FAKE_VOID(, vkCmdEndRenderPass);
        FAKE_VOID(, vkCmdPipelineBarrier);
        FAKE_VOID(, vkCmdPushConstants);
        FAKE_VOID(, vkCmdSetScissor);
        FAKE_VOID(, vkCmdSetViewport);
        FAKE_DESTROY(, vkDestroyBufferView);
        FAKE_DESTROY(, vkDestroyCommandPool);
        FAKE_DESTROY(, vkDestroyDescriptorPool);
        FAKE_DESTROY(, vkDestroyDescriptorSetLayout);
        FAKE_DESTROY(, vkDestroyFence);
        FAKE_DESTROY(, vkDestroyFramebuffer);
        FAKE_DESTROY(, vkDestroyImageView);
        FAKE_DESTROY(, vkDestroyPipeline);
        FAKE_DESTROY(, vkDestroyPipelineLayout);
        FAKE_DESTROY(, vkDestroyQueryPool);
        FAKE_DESTROY(, vkDestroyRenderPass);
        FAKE_DESTROY(, vkDestroySampler);
        FAKE_DESTROY(, vkDestroySemaphore);
        FAKE_DESTROY(, vkDestroyShaderModule);
        FAKE_DESTROY(, vkDestroySwapchainKHR);
        FAKE_VOID(, vkFreeCommandBuffers);
        FAKE_VOID(, vkUpdateDescriptorSets);
        // No physical device: plume's constructor stops before it makes a device.
        vkEnumeratePhysicalDevices = [](VkInstance, uint32_t *count, VkPhysicalDevice *) {
            *count = 0;
            return VK_SUCCESS;
        };
#ifdef _WIN32
        // plume then goes on without a surface, as on Linux, where SDL makes none for a null window.
        vkCreateWin32SurfaceKHR = [](auto...) { return VK_ERROR_INITIALIZATION_FAILED; };
#endif
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR = [](VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *caps) {
            caps->minImageExtent = {1, 1};
            caps->maxImageExtent = {4096, 4096};
            return VK_SUCCESS;
        };
        // plume asks for the count first and ignores the result of that call.
        vkGetSwapchainImagesKHR = [](VkDevice, VkSwapchainKHR, uint32_t *count, VkImage *images) {
            if (!images) {
                *count = 2;
                return VK_SUCCESS;
            }
            return fakeResult("vkGetSwapchainImagesKHR");
        };
    }

    // The window of a swap chain, 320 x 240. On Linux it is null: SDL writes no size for it, so the chain keeps the size
    // that the test sets. Windows always gives the size of a window, so this one exists, but no screen shows it.
    inline plume::RenderWindow fakeWindow() {
#ifdef _WIN32
        static const HWND window = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 320, 240, HWND_MESSAGE, nullptr,
                                                   nullptr, nullptr);
        if (!window) throw std::runtime_error("errors: no window");
        return window;
#else
        return {};
#endif
    }

    inline void fakeSize(plume::VulkanSwapChain &chain, uint32_t width, uint32_t height) {
#ifdef _WIN32
        SetWindowPos(fakeWindow(), nullptr, 0, 0, int(width), int(height), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
#endif
        chain.width = width;
        chain.height = height;
    }

    // The memory allocator of plume, with one memory type of 1 GiB that exists only as numbers.
    inline VmaVulkanFunctions fakeMemory() {
        VmaVulkanFunctions f{};
        f.vkGetPhysicalDeviceProperties = [](VkPhysicalDevice, VkPhysicalDeviceProperties *properties) {
            *properties = {};
            properties->limits.bufferImageGranularity = properties->limits.nonCoherentAtomSize = 1;
            properties->limits.maxMemoryAllocationCount = 4096;
        };
        f.vkGetPhysicalDeviceMemoryProperties = [](VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *properties) {
            *properties = {};
            properties->memoryTypeCount = properties->memoryHeapCount = 1;
            properties->memoryHeaps[0] = {VkDeviceSize(1) << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
            properties->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        };
        f.vkGetBufferMemoryRequirements = [](VkDevice, VkBuffer, VkMemoryRequirements *r) { *r = {4096, 256, 1}; };
        f.vkGetImageMemoryRequirements = [](VkDevice, VkImage, VkMemoryRequirements *r) { *r = {4096, 256, 1}; };
        FAKE_CREATE(f., vkAllocateMemory);
        FAKE_CREATE(f., vkCreateBuffer);
        FAKE_CREATE(f., vkCreateImage);
        FAKE_CREATE(f., vkMapMemory);
        FAKE_RESULT(f., vkBindBufferMemory);
        FAKE_RESULT(f., vkBindImageMemory);
        FAKE_RESULT(f., vkFlushMappedMemoryRanges);
        FAKE_RESULT(f., vkInvalidateMappedMemoryRanges);
        FAKE_VOID(f., vkCmdCopyBuffer);
        FAKE_DESTROY(f., vkDestroyBuffer);
        FAKE_DESTROY(f., vkDestroyImage);
        FAKE_VOID(f., vkFreeMemory);
        FAKE_VOID(f., vkUnmapMemory);
        return f;
    }

    inline VmaAllocator fakeAllocator(const VmaVulkanFunctions &f = fakeMemory()) {
        VmaAllocatorCreateInfo info{};
        info.instance = reinterpret_cast<VkInstance>(uintptr_t(1));
        info.physicalDevice = reinterpret_cast<VkPhysicalDevice>(uintptr_t(1));
        info.device = reinterpret_cast<VkDevice>(uintptr_t(1));
        info.pVulkanFunctions = &f;
        info.vulkanApiVersion = VK_API_VERSION_1_0;
        VmaAllocator allocator = VK_NULL_HANDLE;
        if (vmaCreateAllocator(&info, &allocator) != VK_SUCCESS) throw std::runtime_error("errors: no fake allocator");
        return allocator;
    }

    // plume prints each of the many planted errors.
    struct Quiet {
        int saved = dup(STDERR_FILENO);
        Quiet() {
#ifdef _WIN32
            const int null = open("NUL", O_WRONLY);
#else
            const int null = open("/dev/null", O_WRONLY);
#endif
            fflush(stderr);
            dup2(null, STDERR_FILENO);
            close(null);
        }
        ~Quiet() {
            fflush(stderr);
            dup2(saved, STDERR_FILENO);
            close(saved);
        }
    };

    // RT64's own present thread after a swap chain that fails in play. plume then has no image views.
    inline void probePresent(plume::VulkanDevice &device, plume::VulkanCommandQueue &queue) {
        using namespace plume;
        static std::atomic<unsigned> pictures, framebuffers, withoutView;
        pictures = framebuffers = withoutView = 0;
        vkCreateFramebuffer = [](VkDevice, const VkFramebufferCreateInfo *info, const VkAllocationCallbacks *, VkFramebuffer *handle) {
            framebuffers++;
            for (uint32_t i = 0; i < info->attachmentCount; i++) withoutView += info->pAttachments[i] == VK_NULL_HANDLE;
            *handle = reinterpret_cast<VkFramebuffer>(uintptr_t(1));
            return VK_SUCCESS;
        };
        vkQueuePresentKHR = [](VkQueue, const VkPresentInfoKHR *) {
            const VkResult result = fakeResult("vkQueuePresentKHR");
            pictures += result == VK_SUCCESS;
            return result;
        };
        // There is no window, so only a missing or a failed swap chain asks for a new one.
        struct Chain : VulkanSwapChain {
            using VulkanSwapChain::VulkanSwapChain;
            bool needsResize() const override { return vk == VK_NULL_HANDLE; }
        } chain(&queue, RenderSwapChainDesc(fakeWindow(), RenderFormat::R8G8B8A8_UNORM, 2));
        fakeSize(chain, 320, 240);
        ApplicationWindow window;
        RenderWorker worker(&device, "present", RenderCommandListType::DIRECT);
        WorkloadQueue workloads;
        SharedQueueResources shared;
        // The pipeline that shows a picture. The filter is RT64's default one, as in play.
        ShaderLibrary shaders{false, true};
        shaders.samplerLibrary.linear.borderBorder = device.createSampler({});
        {
            VideoInterfaceDescriptorSet set(shaders.samplerLibrary.linear.borderBorder.get());
            RenderPipelineLayoutBuilder layout;
            layout.begin();
            layout.addPushConstant(0, 0, sizeof(interop::VideoInterfaceCB), RenderShaderStageFlag::PIXEL);
            layout.addDescriptorSet(set);
            layout.end();
            shaders.videoInterfacePixel.pipelineLayout = layout.create(&device);
            const uint32_t code[1] = {};
            const auto shader = device.createShader(code, sizeof(code), "main", RenderShaderFormat::SPIRV);
            RenderGraphicsPipelineDesc desc;
            desc.pipelineLayout = shaders.videoInterfacePixel.pipelineLayout.get();
            desc.vertexShader = desc.pixelShader = shader.get();
            desc.renderTargetFormat[0] = RenderFormat::R8G8B8A8_UNORM;
            desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
            desc.renderTargetCount = 1;
            shaders.videoInterfacePixel.pipeline = device.createGraphicsPipeline(desc);
            BoxFilterDescriptorSet box;
            layout.begin();
            layout.addPushConstant(0, 0, 6 * sizeof(int32_t), RenderShaderStageFlag::COMPUTE);
            layout.addDescriptorSet(box);
            layout.end();
            shaders.boxFilter.pipelineLayout = layout.create(&device);
            shaders.boxFilter.pipeline = device.createComputePipeline(RenderComputePipelineDesc(shaders.boxFilter.pipelineLayout.get(), shader.get(), 8, 8, 1));
        }
        PresentQueue presents;
        PresentQueue::External ext;
        ext.shaderLibrary = &shaders;
        ext.appWindow = &window;
        ext.device = &device;
        ext.swapChain = &chain;
        ext.presentGraphicsWorker = &worker;
        ext.workloadQueue = &workloads;
        ext.sharedResources = &shared;
        presents.setup(ext);
        auto picture = [&](const char *name, const Fault &planted, unsigned shown, unsigned made) {
            fault = planted;
            pictures = framebuffers = 0;
            presents.advanceToNextPresent();
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            for (bool busy = true; busy;) {
                if (std::chrono::steady_clock::now() > end) throw std::runtime_error("errors: the present thread hangs");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                const std::scoped_lock lock(presents.cursorMutex);
                busy = presents.barrierCursor != presents.writeCursor;
            }
            if (withoutView) throw std::runtime_error(std::string("errors, ") + name + ": a framebuffer without an image view");
            if (!planted.call.empty() && !fault.hits) throw std::runtime_error(std::string("errors, ") + name + ": no fault");
            if (pictures != shown || framebuffers != made) {
                throw std::runtime_error(std::string("errors, ") + name + ": " + std::to_string(pictures) + " pictures, " +
                    std::to_string(framebuffers) + " framebuffers");
            }
        };
        picture("first picture", {}, 1, 2);
        picture("same swap chain", {}, 1, 0);
        for (VkResult result : {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_SURFACE_LOST_KHR}) {
            picture("old swap chain", {"vkQueuePresentKHR", VK_ERROR_OUT_OF_DATE_KHR}, 0, 0);
            picture("no new swap chain", {"vkCreateSwapchainKHR", result}, 0, 0);
            picture("again no new swap chain", {"vkCreateSwapchainKHR", result}, 0, 0);
            picture("new swap chain", {}, 1, 2);
        }
        // The shape of the picture goes from the player's settings (conkerWindowShape) to the present thread, and the
        // game's 288 columns fill the window. The numbers are the ones of the window, so this does not call presentArea. A float for the
        // width gave -12 at 1530x1080, and -28 at 3840x2160 with 3x.
        static VkViewport shownAt;
        static VkRect2D clippedTo;
        static unsigned drawn;
        vkCmdSetViewport = [](VkCommandBuffer, uint32_t, uint32_t, const VkViewport *viewport) { shownAt = *viewport; };
        vkCmdSetScissor = [](VkCommandBuffer, uint32_t, uint32_t, const VkRect2D *scissor) { clippedTo = *scissor; };
        vkCmdDraw = [](auto...) { drawn++; };
        VI vi{};
        vi.width = 292;
        vi.status.type = VI_STATUS_TYPE_16_BIT;
        vi.origin = 0x100000 + 2 * 292;
        vi.hRegion.hStart = 128, vi.hRegion.hEnd = 712;
        vi.vRegion.vStart = 40, vi.vRegion.vEnd = 40 + 2 * 214;
        vi.xTransform.xScale = 512, vi.yTransform.yScale = 1024;
        if (vi.fbAddress() != 0x100000 || vi.fbSize().x != 292 || vi.fbSize().y != 216) throw std::runtime_error("errors: the VI of the present test");
        shared.framebufferManager.get(0x100000, G_IM_SIZ_16b, 292, 216);
        RenderTarget &target = shared.renderTargetManager.get({0x100000, 292, G_IM_SIZ_16b, Framebuffer::Type::Color});
        struct Shown { int width, height, m, factor; WideAspect shape; float x, y, columns, rows; int left, right; };
        for (const Shown &shown : {Shown{1920, 1080, 5, 1, wide_target(1920, 1080), -14, 0, 1948, 1080, 0, 1920},
                                   Shown{1920, 1080, 20, 4, wide_target(1920, 1080), -14, 0, 1948, 1080, 0, 1920},
                                   Shown{3840, 2160, 30, 3, wide_target(3840, 2160), -27, 0, 3894, 2160, 0, 3840},
                                   Shown{1530, 1080, 5, 1, wide_target(1530, 1080), -11, 0, 1552, 1080, 0, 1530},
                                   Shown{1824, 1080, 1, 1, wide_target(1824, 1080), -18, 0, 1860, 1080, 0, 1824},
                                   Shown{1440, 1080, 5, 1, {292, 216}, -10, 0, 1460, 1080, 0, 1440},
                                   Shown{1920, 1080, 5, 1, {292, 216}, 230, 0, 1460, 1080, 230, 1690},
                                   Shown{1920, 1080, 5, 1, {16, 9}, 0, 0, 1920, 1080, 0, 1920},
                                   Shown{1920, 1080, 1, 1, {16, 9}, 0, 0, 1920, 1080, 0, 1920},
                                   Shown{1920, 1080, 20, 4, {16, 9}, 0, 0, 1920, 1080, 0, 1920},
                                   Shown{1920, 1200, 6, 1, {8, 5}, -0.185185f, 0, 1920.37037f, 1200, 0, 1920},
                                   Shown{1440, 1080, 5, 1, {16, 9}, -10.6667f, 129, 1461.3333f, 822, 0, 1440}}) {
            fakeSize(chain, uint32_t(shown.width), uint32_t(shown.height));
            shared.userConfig.conkerWindowShape = shown.shape;
            const WideAspect wide = shown.shape.width == 292 ? WideAspect{} : shown.shape;
            // The scale comes from RT64's workload queue, as in play.
            auto &config = shared.userConfig;
            config.conkerTarget = wide;
            config.aspectRatio = wide.height ? UserConfiguration::AspectRatio::Expand : UserConfiguration::AspectRatio::Original;
            config.resolution = UserConfiguration::Resolution::Manual;
            config.resolutionMultiplier = shown.m;
            config.downsampleMultiplier = shown.factor;
            shared.swapChainSizeChanged = shared.fbConfigChanged = shared.userConfigChanged = false;
            workloads.ext.sharedResources = &shared;
            WorkloadQueue::WorkloadConfiguration drawing;
            workloads.threadConfigurationUpdate({292, 216}, drawing);
            workloads.ext.sharedResources = nullptr;
            const auto scale = RenderTarget::computeFixedResolutionScale(292, drawing.resolutionScale);
            uint32_t width, height, misaligned;
            RenderTarget::computeScaledSize(292, 216, scale, width, height, misaligned);
            target.resize(&worker, width, height);
            target.resolutionScale = scale;
            target.downsampleMultiplier = uint32_t(shown.factor);
            presents.presents[presents.writeCursor].screenVI = vi;
            drawn = 0;
            const std::string name = "the picture in " + std::to_string(shown.width) + "x" + std::to_string(shown.height) + " with factor " + std::to_string(shown.factor);
            picture(name.c_str(), {}, 1, 0);
            // plume turns the viewport of Vulkan upside down.
            const float top = shownAt.height < 0 ? shownAt.y + shownAt.height : shownAt.y;
            const auto other = [](float a, float b) { return std::abs(a - b) > 0.001f; };
            if (drawn != 1 || other(shownAt.x, shown.x) || top != shown.y || other(shownAt.width, shown.columns) || std::abs(shownAt.height) != shown.rows ||
                clippedTo.offset.x != shown.left || clippedTo.offset.x + int(clippedTo.extent.width) != shown.right ||
                clippedTo.offset.y != int(shown.y) || float(clippedTo.extent.height) != shown.rows)
                throw std::runtime_error("errors, " + name + ": " + std::to_string(drawn) + " draws, at " + std::to_string(shownAt.x) + "," +
                    std::to_string(top) + " " + std::to_string(shownAt.width) + "x" + std::to_string(shownAt.height) + ", clip " +
                    std::to_string(clippedTo.offset.x) + " to " + std::to_string(clippedTo.offset.x + int(clippedTo.extent.width)));
        }
        {
            const std::scoped_lock lock(presents.cursorMutex);
            presents.presentThreadRunning = false;
        }
    }

    // A device on the fake functions.
    struct FakeDevice : plume::VulkanDevice {
        FakeDevice() : VulkanDevice(noInterface(), "") {
            queueFamilies.resize(1);
            queueFamilies[0].queues.resize(1);
            allocator = fakeAllocator();
        }
        static plume::VulkanInterface *noInterface() {
            fakeVulkan();
            // plume reads only the null instance of this object. Its constructor would load the real Vulkan.
            alignas(plume::VulkanInterface) static unsigned char none[sizeof(plume::VulkanInterface)] = {};
            return reinterpret_cast<plume::VulkanInterface *>(none);
        }
    };

    // The driver refuses one of the shaders or pipelines that the main shader makes besides those of its threads. The reason must
    // come out of the constructor. If the threads run by then, the process ends, or they use a freed shader.
    inline void probeMainShader(FakeDevice &device) {
        using namespace plume;
        ShaderLibrary shaders{false, true};
        for (auto *set : {&shaders.samplerLibrary.linear, &shaders.samplerLibrary.nearest})
            for (auto *sampler : {&set->wrapWrap, &set->wrapMirror, &set->wrapClamp, &set->mirrorWrap, &set->mirrorMirror, &set->mirrorClamp,
                     &set->clampWrap, &set->clampMirror, &set->clampClamp, &set->borderBorder})
                *sampler = device.createSampler({});
        auto make = [&] {
            auto shader = std::make_unique<RasterShaderUber>(&device, RenderShaderFormat::SPIRV, RenderMultisampling(), &shaders, 4);
            shader->waitForPipelineCreation();
            return shader;
        };
        const auto before = alive.now();
        if (auto shader = make(); alive.now()["GraphicsPipelines"] != (before.count("GraphicsPipelines") ? before.at("GraphicsPipelines") : 0) + 11)
            throw std::runtime_error("the main shader: not 11 pipelines");
        for (const auto &[call, count] : {std::make_pair("vkCreateShaderModule", 5u), std::make_pair("vkCreateGraphicsPipelines", 3u)}) {
            for (unsigned later = 0; later < count; later++) {
                std::string actual;
                fault = {call, VK_ERROR_INITIALIZATION_FAILED, 0, later};
                try {
                    make();
                } catch (const std::runtime_error &e) {
                    actual = e.what();
                }
                fault = {};
                if (actual.rfind("the driver refuses the shader ", 0) != 0 || actual.find(call) == std::string::npos)
                    throw std::runtime_error("the main shader without its " + std::to_string(later + 1) + ". " + call + ": " + actual);
            }
        }
    }

#ifndef _WIN32
    // The system refuses one of the four threads of the main shader, while the first one still makes a pipeline. That thread must end
    // before its shaders go away, and the reason must come out of the constructor.
    inline void probeRefusedThread(FakeDevice &device) {
        using namespace plume;
        ShaderLibrary shaders{false, true};
        for (auto *set : {&shaders.samplerLibrary.linear, &shaders.samplerLibrary.nearest})
            for (auto *sampler : {&set->wrapWrap, &set->wrapMirror, &set->wrapClamp, &set->mirrorWrap, &set->mirrorMirror, &set->mirrorClamp,
                     &set->clampWrap, &set->clampMirror, &set->clampClamp, &set->borderBorder})
                *sampler = device.createSampler({});
        static std::thread::id caller;
        static std::atomic<int> held, withoutShader;
        caller = std::this_thread::get_id();
        vkCreateGraphicsPipelines = [](auto... args) {
            if (std::this_thread::get_id() != caller) {
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (threadsLeft && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                std::this_thread::sleep_for(std::chrono::milliseconds(5)); // The constructor now handles the refusal.
                held++;
                withoutShader += alive.now()["ShaderModule"] < 2;
            }
            return fakeCreate("vkCreateGraphicsPipelines", args...);
        };
        // Vulkan makes pipelines with one name and destroys them with another one.
        const auto existing = [] {
            auto now = alive.now();
            now["Pipeline"] += now["GraphicsPipelines"];
            now.erase("GraphicsPipelines");
            return now;
        };
        const auto before = existing();
        for (int started = 0; started < 4; started++) {
            held = withoutShader = 0;
            bool refused = false;
            threadsLeft = started;
            try {
                RasterShaderUber(&device, RenderShaderFormat::SPIRV, RenderMultisampling(), &shaders, 4);
            } catch (const std::system_error &) {
                refused = true;
            }
            threadsLeft = -1;
            if (!refused || held != 2 * started || withoutShader || existing() != before)
                throw std::runtime_error("the main shader with " + std::to_string(started) + " threads: refused " + std::to_string(refused) + ", " +
                    std::to_string(held) + " pipelines held, " + std::to_string(withoutShader) + " without a shader, objects left " +
                    std::to_string(existing() != before));
        }
        fakeVulkan();
    }
#endif

    // RT64 places the samples itself. A pipeline, each pass that it draws in and each barrier of the depth must give the same places, and
    // a sample count needs a card that can place that many.
    inline void probeSamplePlaces(FakeDevice &device) {
        using namespace plume;
        const auto fail = [](const std::string &what) { throw std::runtime_error("the places of the samples: " + what); };
        const auto properties = device.sampleLocationProperties;
        const auto limits = device.physicalDeviceProperties.limits;
        const auto capabilities = device.capabilities;
        device.sampleLocationProperties.sampleLocationCoordinateRange[1] = 0.9375f;
        struct Case { unsigned color, depth, places, counts; };
        for (const Case &c : {Case{15, 15, 15, 14}, Case{15, 15, 4, 4}, Case{15, 15, 5, 4}, Case{7, 15, 15, 6}, Case{15, 5, 10, 0}, Case{15, 15, 0, 0}}) {
            device.physicalDeviceProperties.limits.framebufferColorSampleCounts = c.color;
            device.physicalDeviceProperties.limits.framebufferDepthSampleCounts = c.depth;
            device.sampleLocationProperties.sampleLocationSampleCounts = c.places;
            device.capabilities.sampleLocations = c.places != 0;
            if (const unsigned counts = sampleCounts(&device, true); counts != c.counts) fail("counts " + std::to_string(counts) + " for " + std::to_string(c.places));
            if (!(device.getSampleCountsSupported(RenderFormat::D32_FLOAT) & 1)) fail("one sample");
        }
        device.sampleLocationProperties.sampleLocationSampleCounts = 15;
        using Places = std::vector<std::pair<float, float>>;
        static const auto read = [](const VkSampleLocationsInfoEXT &info) {
            Places places;
            for (uint32_t i = 0; i < info.sampleLocationsCount; i++) places.emplace_back(info.pSampleLocations[i].x, info.pSampleLocations[i].y);
            if (info.sType != VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT || unsigned(info.sampleLocationsPerPixel) != places.size()) places.clear();
            return places;
        };
        static Places pipeline, pass, barrier;
        static unsigned passes, barriers;
        vkCreateGraphicsPipelines = [](auto... args) {
            const VkGraphicsPipelineCreateInfo *info = std::get<3>(std::make_tuple(args...));
            const auto *state = static_cast<const VkPipelineSampleLocationsStateCreateInfoEXT *>(info->pMultisampleState->pNext);
            pipeline = state ? read(state->sampleLocationsInfo) : Places();
            return fakeCreate("vkCreateGraphicsPipelines", args...);
        };
        vkCmdBeginRenderPass = [](VkCommandBuffer, const VkRenderPassBeginInfo *info, VkSubpassContents) {
            const auto *state = static_cast<const VkRenderPassSampleLocationsBeginInfoEXT *>(info->pNext);
            pass = state && state->postSubpassSampleLocationsCount == 1 && !state->pPostSubpassSampleLocations->subpassIndex
                ? read(state->pPostSubpassSampleLocations->sampleLocationsInfo) : Places();
            passes++;
        };
        vkCmdPipelineBarrier = [](VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t, const VkMemoryBarrier *,
                                  uint32_t, const VkBufferMemoryBarrier *, uint32_t count, const VkImageMemoryBarrier *images) {
            for (uint32_t i = 0; i < count; i++) {
                const auto *state = static_cast<const VkSampleLocationsInfoEXT *>(images[i].pNext);
                const bool depth = images[i].subresourceRange.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT;
                if (depth) barrier = state ? read(*state) : Places(), barriers++;
                else if (state) throw std::runtime_error("the places of the samples: a color barrier has them");
            }
        };
        {
            RenderWorker worker(&device, "places", RenderCommandListType::DIRECT);
            const uint32_t code[1] = {};
            const auto shader = device.createShader(code, sizeof(code), "main", RenderShaderFormat::SPIRV);
            RenderPipelineLayoutBuilder builder;
            builder.begin();
            builder.end();
            const auto layout = builder.create(&device);
            for (unsigned count : {1u, 2u, 4u, 8u}) {
                const auto samples = RasterShader::generateMultisamplingPattern(count, true);
                const auto color = device.createTexture(RenderTextureDesc::ColorTarget(64, 64, RenderFormat::R8G8B8A8_UNORM, samples));
                const auto depth = device.createTexture(RenderTextureDesc::DepthTarget(64, 64, RenderFormat::D32_FLOAT, samples));
                const RenderTexture *colors[] = {color.get()};
                RenderGraphicsPipelineDesc desc;
                desc.pipelineLayout = layout.get();
                desc.vertexShader = desc.pixelShader = shader.get();
                desc.renderTargetFormat[0] = RenderFormat::R8G8B8A8_UNORM;
                desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
                desc.renderTargetCount = 1;
                desc.multisampling = samples;
                const auto drawing = device.createGraphicsPipeline(desc);
                if (pipeline.size() != (count > 1 ? count : 0)) fail("a pipeline of " + std::to_string(count));
                for (const auto &target : {RenderFramebufferDesc(colors, 1), RenderFramebufferDesc(colors, 1, depth.get()),
                                           RenderFramebufferDesc(colors, 1, depth.get(), true), RenderFramebufferDesc(nullptr, 0, depth.get())}) {
                    const auto framebuffer = device.createFramebuffer(target);
                    passes = barriers = 0;
                    worker.commandList->begin();
                    worker.commandList->barriers(RenderBarrierStage::GRAPHICS, {RenderTextureBarrier(depth.get(), RenderTextureLayout::DEPTH_WRITE),
                        RenderTextureBarrier(color.get(), RenderTextureLayout::COLOR_WRITE)});
                    worker.commandList->setFramebuffer(framebuffer.get());
                    worker.commandList->setPipeline(drawing.get());
                    worker.commandList->drawInstanced(3, 1, 0, 0);
                    worker.commandList->end();
                    if (passes != 1 || barriers != 1 || pass != pipeline || barrier != pipeline)
                        fail(std::to_string(count) + " samples: " + std::to_string(pass.size()) + " in the pass, " + std::to_string(barrier.size()) + " in the barrier");
                }
            }
        }
        device.sampleLocationProperties = properties;
        device.physicalDeviceProperties.limits = limits;
        device.capabilities = capabilities;
        fakeVulkan();
    }

    inline void probeErrors() {
        using namespace plume;
        const Quiet quiet;
        FakeDevice device;

        unsigned cases = 0;
        // Body runs with one failing function. An empty reason means that plume must go on.
        auto check = [&](const std::string &name, const std::string &call, VkResult result, const std::string &reason,
                         const std::function<void()> &body) {
            std::string actual;
            fault = {call, result};
            try {
                body();
            } catch (const std::runtime_error &e) {
                actual = e.what();
            }
            const unsigned hits = fault.hits;
            fault = {};
            const std::string title = "errors, " + name + " with " + call + " " + std::to_string(result);
            if (!hits) throw std::runtime_error(title + ": the call did not run");
            if (actual != reason) throw std::runtime_error(title + ": " + (actual.empty() ? "goes on" : actual));
            cases++;
        };
        const std::string lost = "the graphics device was lost (";
        const std::string card = "the graphics card has no free memory (";
        const std::string computer = "the computer has no free memory (";
        // The call of plume that the reason names is not always the function of Vulkan that failed.
        auto fatal = [&](const std::string &name, const std::string &call, const std::function<void()> &body,
                         const std::string &named = "", const std::string &refused = "") {
            const std::string end = (named.empty() ? call : named) + ")";
            check(name, call, VK_ERROR_DEVICE_LOST, lost + end, body);
            check(name, call, VK_ERROR_OUT_OF_DEVICE_MEMORY, card + end, body);
            check(name, call, VK_ERROR_OUT_OF_HOST_MEMORY, computer + end, body);
            check(name, call, VK_ERROR_INITIALIZATION_FAILED, refused, body);
        };

        VulkanCommandQueue queue(&device, RenderCommandListType::DIRECT);
        auto list = queue.createCommandList();
        auto fence = device.createCommandFence();
        auto semaphore = device.createCommandSemaphore();

        // Work for the card
        fatal("begin", "vkBeginCommandBuffer", [&] { list->begin(); });
        fatal("end", "vkEndCommandBuffer", [&] { list->end(); });
        const RenderCommandList *lists[] = {list.get()};
        fatal("submit", "vkQueueSubmit", [&] {
            queue.executeCommandLists(lists, 1, nullptr, 0, nullptr, 0, fence.get());
        });
        fatal("wait", "vkWaitForFences", [&] { queue.waitForCommandFence(fence.get()); });

        // Memory
        const auto upload = RenderBufferDesc::UploadBuffer(4096);
        const auto picture = RenderTextureDesc::Texture2D(16, 16, 1, RenderFormat::R8G8B8A8_UNORM,
                                                          RenderTextureFlag::RENDER_TARGET);
        auto makeBuffer = [&] { device.createBuffer(upload); };
        auto makeImage = [&] { device.createTexture(picture); };
        fatal("buffer", "vkCreateBuffer", makeBuffer, "vmaCreateBuffer");
        fatal("image", "vkCreateImage", makeImage, "vmaCreateImage");
        // The allocator reports each failed allocation as exhausted memory of the card.
        for (VkResult result : {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY}) {
            check("buffer", "vkAllocateMemory", result, card + "vmaCreateBuffer)", makeBuffer);
            check("one image", "vkAllocateMemory", result, card + "vmaCreateImage)", makeImage);
        }
        auto buffer = device.createBuffer(upload);
        fatal("map", "vkMapMemory", [&] { if (buffer->map()) buffer->unmap(); }, "vmaMapMemory");
        auto formatted = device.createBuffer(RenderBufferDesc::DefaultBuffer(4096, RenderBufferFlag::FORMATTED));
        fatal("buffer view", "vkCreateBufferView", [&] {
            formatted->createBufferFormattedView(RenderFormat::R8_UINT);
        });
        fatal("image and its view", "vkCreateImageView", makeImage);
        auto texture = device.createTexture(picture);
        fatal("second view", "vkCreateImageView", [&] {
            texture->createTextureView(RenderTextureViewDesc::Texture2D(RenderFormat::R8G8B8A8_UNORM));
        });
        RenderPoolDesc blocks;
        blocks.heapType = RenderHeapType::UPLOAD;
        blocks.minBlockCount = blocks.maxBlockCount = 1;
        fatal("pool", "vkAllocateMemory", [&] { device.createPool(blocks); }, "vmaCreatePool");

        // Other objects
        const RenderDescriptorRange range(RenderDescriptorRangeType::TEXTURE, 0, 1);
        const RenderDescriptorSetDesc setDesc(&range, 1);
        const RenderPipelineLayoutDesc layoutDesc(nullptr, 0, &setDesc, 1);
        const uint32_t code[1] = {};
        auto makeShader = [&] { return device.createShader(code, sizeof(code), "main", RenderShaderFormat::SPIRV); };
        auto layout = device.createPipelineLayout(layoutDesc);
        auto shader = makeShader();
        const RenderComputePipelineDesc computeDesc(layout.get(), shader.get(), 1, 1, 1);
        RenderGraphicsPipelineDesc drawDesc;
        drawDesc.pipelineLayout = layout.get();
        drawDesc.vertexShader = drawDesc.pixelShader = shader.get();
        drawDesc.renderTargetFormat[0] = RenderFormat::R8G8B8A8_UNORM;
        drawDesc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        drawDesc.renderTargetCount = 1;
        const RenderTexture *targets[] = {texture.get()};
        const RenderFramebufferDesc targetDesc(targets, 1);
        fatal("set layout", "vkCreateDescriptorSetLayout", [&] { device.createPipelineLayout(layoutDesc); });
        fatal("pipeline layout", "vkCreatePipelineLayout", [&] { device.createPipelineLayout(layoutDesc); });
        // Without a shader or its pipeline play cannot go on, so each error ends it.
        auto needed = [&](const std::string &name, const std::string &call, const std::function<void()> &body) {
            fatal(name, call, body, "", "the driver refuses the shader 4b95f515 of 4 bytes (" + call + " gives -3)");
        };
        needed("shader", "vkCreateShaderModule", [&] { makeShader(); });
        fatal("sampler", "vkCreateSampler", [&] { device.createSampler(RenderSamplerDesc()); });
        needed("compute pipeline", "vkCreateComputePipelines", [&] { device.createComputePipeline(computeDesc); });
        needed("draw pipeline", "vkCreateGraphicsPipelines", [&] { device.createGraphicsPipeline(drawDesc); });
        probeMainShader(device);
#ifndef _WIN32
        probeRefusedThread(device);
#endif
        probeSamplePlaces(device);
        fatal("draw pipeline", "vkCreateRenderPass", [&] { device.createGraphicsPipeline(drawDesc); });
        fatal("descriptor set", "vkAllocateDescriptorSets", [&] { device.createDescriptorSet(setDesc); });
        fatal("descriptor set", "vkCreateDescriptorPool", [&] { device.createDescriptorSet(setDesc); });
        fatal("framebuffer", "vkCreateRenderPass", [&] { device.createFramebuffer(targetDesc); });
        fatal("framebuffer", "vkCreateFramebuffer", [&] { device.createFramebuffer(targetDesc); });
        fatal("query pool", "vkCreateQueryPool", [&] { device.createQueryPool(2); });
        fatal("command list", "vkCreateCommandPool", [&] { queue.createCommandList(); });
        fatal("command list", "vkAllocateCommandBuffers", [&] { queue.createCommandList(); });
        fatal("fence", "vkCreateFence", [&] { device.createCommandFence(); });
        fatal("semaphore", "vkCreateSemaphore", [&] { device.createCommandSemaphore(); });

        // The swap chain
        VulkanSwapChain chain(&queue, RenderSwapChainDesc(fakeWindow(), RenderFormat::R8G8B8A8_UNORM, 2));
        fakeSize(chain, 320, 240);
        bool worked = false;
        uint32_t index = 0;
        const std::function<void()> resize = [&] { worked = chain.resize(); };
        const std::function<void()> acquire = [&] { worked = chain.acquireTexture(semaphore.get(), &index); };
        const std::function<void()> present = [&] { worked = chain.present(0, nullptr, 0); };
        auto harmless = [&](const std::string &name, const std::string &call, VkResult result, bool expected,
                            const std::function<void()> &body) {
            worked = !expected;
            check(name, call, result, "", body);
            if (worked == expected) return;
            throw std::runtime_error("errors, " + name + ": wrong result after " + std::to_string(result));
        };
        for (const auto &[name, call, body] : {std::make_tuple("new size", "vkCreateSwapchainKHR", resize),
                 std::make_tuple("new size", "vkGetSwapchainImagesKHR", resize)}) {
            check(name, call, VK_ERROR_DEVICE_LOST, lost + call + ")", body);
            // RT64 tries again at the next picture.
            for (VkResult result : {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY,
                     VK_ERROR_SURFACE_LOST_KHR, VK_ERROR_NATIVE_WINDOW_IN_USE_KHR, VK_ERROR_INITIALIZATION_FAILED}) {
                harmless(name, call, result, false, body);
            }
        }
        for (const auto &[name, call, body] : {std::make_tuple("acquire", "vkAcquireNextImageKHR", acquire),
                 std::make_tuple("present", "vkQueuePresentKHR", present)}) {
            check(name, call, VK_ERROR_DEVICE_LOST, lost + call + ")", body);
            harmless(name, call, VK_SUBOPTIMAL_KHR, true, body);
            for (VkResult result : {VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_SURFACE_LOST_KHR, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                     VK_ERROR_OUT_OF_HOST_MEMORY}) {
                harmless(name, call, result, false, body);
            }
        }
        // After the failed tries a new size works again. A minimized window makes no swap chain.
        harmless("new size", "vkCreateSwapchainKHR", VK_SUCCESS, true, resize);
        fakeSize(chain, 0, 0);
        fault = {"vkCreateSwapchainKHR", VK_ERROR_DEVICE_LOST};
        if (chain.resize() || fault.hits) throw std::runtime_error("errors: a minimized window made a swap chain");
        fault = {};

        // Statistics, which the port does not need
        auto queries = device.createQueryPool(2);
        for (VkResult result : {VK_NOT_READY, VK_ERROR_DEVICE_LOST}) {
            check("timestamps", "vkGetQueryPoolResults", result, "", [&] { queries->queryResults(); });
            check("refresh rate", "vkGetRefreshCycleDurationGOOGLE", result, "", [&] {
                if (chain.getRefreshRate()) throw std::runtime_error("a rate after an error");
            });
        }

#ifndef _WIN32 // end_cases.h has these cases there.
        // RT64 submits and waits in a destructor, often on a thread of its own. The player must see that reason too.
        for (const char *call : {"vkEndCommandBuffer", "vkQueueSubmit", "vkWaitForFences"}) {
            const std::string actual = endOf([&] {
                reportThreadErrors();
                RenderWorker worker(&device, "test", RenderCommandListType::DIRECT);
                fault = {call, VK_ERROR_DEVICE_LOST};
                const RenderWorkerExecution execution(&worker);
            });
            const std::string expected = std::string(call) + " failed with error code 0xFFFFFFFC.\nRT64 preview: " +
                lost + call + ")\n2";
            if (actual != expected) throw std::runtime_error("errors, destructor: " + actual);
            cases++;
        }
#endif
        probePresent(device, queue);
        printf("errors passed (%u)\n", cases);
    }

#undef FAKE_CREATE
#undef FAKE_RESULT
#undef FAKE_VOID
#undef FAKE_DESTROY
}
