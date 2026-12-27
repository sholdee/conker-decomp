// The RT64/Vulkan preview presenter. Its pixel transfer works on Xvfb as well
// as window systems that expose Vulkan swapchains.
#pragma once

#include "hle/rt64_application.h"
#include "plume_vulkan.h"
#include "wide_present.h"
#include <iostream>

namespace {
    void checkSDL(int result) {
        if (result < 0) throw std::runtime_error(SDL_GetError());
    }

    // App is RT64's Application. conker/test/live_probe.cpp gives a stand-in.
    template <class App>
    class ViewportOf {
        App &app;
        std::unique_ptr<plume::RenderBuffer> staging;
        size_t capacity = 0;
        std::vector<uint16_t> native;
        uint32_t sourceWidth = 292, sourceHeight = 216;
        uint32_t imageWidth = 0, imageHeight = 0;
        uint32_t scaledWidth = 0, scaledHeight = 0;
        bool blank = true;

        void copyTarget(RT64::RenderTarget &target) {
            using namespace RT64;
            scaledWidth = std::lround(sourceWidth * float(target.resolutionScale.x));
            scaledHeight = std::lround(sourceHeight * float(target.resolutionScale.y));
            imageWidth = std::min(target.width, scaledWidth);
            imageHeight = std::min(target.height, scaledHeight);
            const size_t bytes = size_t(imageWidth) * imageHeight * 4;
            if (bytes > capacity) {
                staging = app.device->createBuffer(RenderBufferDesc::ReadbackBuffer(bytes));
                capacity = bytes;
            }

            // The upstream Plume copyTextureRegion implementation supports uploads and
            // image-to-image copies only. Record its Vulkan image-to-buffer counterpart.
            auto *buffer = static_cast<plume::VulkanBuffer *>(staging.get());
            RenderWorker *worker = app.workloadGraphicsWorker.get();
            RenderWorkerExecution execution(worker);
            target.resolveTarget(worker, app.shaderLibrary.get());
            auto *texture = static_cast<plume::VulkanTexture *>(target.getResolvedTexture());
            worker->commandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture, RenderTextureLayout::COPY_SOURCE));
            VkBufferImageCopy region{};
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.layerCount = 1;
            region.imageExtent = {imageWidth, imageHeight, 1};
            auto *list = static_cast<plume::VulkanCommandList *>(worker->commandList.get());
            vkCmdCopyImageToBuffer(list->vk, texture->vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer->vk, 1, &region);
            VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(list->vk, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                1, &barrier, 0, nullptr, 0, nullptr);
        }

        void blit(SDL_Surface *dst, SDL_Rect fit, void *pixels, int depth, Uint32 format) {
            auto *src = SDL_CreateRGBSurfaceWithFormatFrom(pixels, imageWidth, imageHeight, depth, imageWidth * depth / 8, format);
            if (!src) throw std::runtime_error(SDL_GetError());
            std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> owner(src, SDL_FreeSurface);
            // An attachment can cover only part of the VI. Leave the uncovered area black.
            fit.w = std::lround(double(fit.w) * imageWidth / scaledWidth);
            fit.h = std::lround(double(fit.h) * imageHeight / scaledHeight);
            checkSDL(SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE));
            checkSDL(SDL_BlitScaled(src, nullptr, dst, &fit));
        }

    public:
        SDL_Window *const window;
        int supersample = 1; // RT64 draws at this many times the window's scale.

        ViewportOf(App &app, SDL_Window *window) : app(app), window(window) {}

        // The scale of the window at 4:3, before supersampling.
        int windowScale() const {
            int w, h;
            SDL_GetWindowSizeInPixels(window, &w, &h);
            const double fit = std::min(double(w) / sourceWidth, double(h) / sourceHeight);
            return std::clamp(int(std::ceil(fit)), 1, int(RT64::UserConfiguration::ResolutionMultiplierLimit));
        }

        void updateScale() {
            const int limit = RT64::UserConfiguration::ResolutionMultiplierLimit;
            const int scale = RT64::Conker::superScale(windowScale(), supersample, limit);
            if (scale != app.userConfig.resolutionMultiplier) {
                app.userConfig.resolutionMultiplier = scale;
                app.updateUserConfig(true);
            }
        }

        void draw(bool trace = false) {
            SDL_Surface *dst = SDL_GetWindowSurface(window);
            if (!dst) throw std::runtime_error(SDL_GetError());
            const double scale = std::min(double(dst->w) / sourceWidth, double(dst->h) / sourceHeight);
            SDL_Rect fit{0, 0, int(std::lround(sourceWidth * scale)), int(std::lround(sourceHeight * scale))};
            fit.x = (dst->w - fit.w) / 2;
            fit.y = (dst->h - fit.h) / 2;
            checkSDL(SDL_FillRect(dst, nullptr, SDL_MapRGB(dst->format, 0, 0, 0)));
            if (!blank && !native.empty()) {
                blit(dst, fit, native.data(), 16, SDL_PIXELFORMAT_RGBA5551);
            } else if (!blank) {
                auto *buffer = static_cast<plume::VulkanBuffer *>(staging.get());
                const size_t bytes = size_t(imageWidth) * imageHeight * 4;
                plume::RenderRange range(0, bytes);
                void *pixels = staging->map(0, &range);
                if (!pixels) throw std::runtime_error("mapping Vulkan color target failed");
                if (vmaInvalidateAllocation(buffer->device->allocator, buffer->allocation, 0, bytes) != VK_SUCCESS)
                    throw std::runtime_error("invalidating Vulkan color target failed");
                blit(dst, fit, pixels, 32, SDL_PIXELFORMAT_RGBA32);
                staging->unmap();
            }
            checkSDL(SDL_UpdateWindowSurface(window));
            if (trace) std::cerr << "viewport=" << dst->w << "x" << dst->h << " fit=" << fit.x << "," << fit.y
                << "," << fit.w << "," << fit.h << " blank=" << blank << " ";
        }

        // Play probe only. Read the target selected by the present thread
        // before the next submission can overwrite it. Ignore alpha.
        void readPresented(RT64::RenderTarget &target, std::vector<uint8_t> &rgb) {
            app.workloadQueue->waitForIdle();
            copyTarget(target);
            auto *buffer = static_cast<plume::VulkanBuffer *>(staging.get());
            const size_t pixels = size_t(imageWidth) * imageHeight;
            plume::RenderRange range(0, pixels * 4);
            auto *data = static_cast<const uint8_t *>(staging->map(0, &range));
            if (!data || vmaInvalidateAllocation(buffer->device->allocator, buffer->allocation, 0, pixels * 4) != VK_SUCCESS)
                throw std::runtime_error("reading presented RT64 target failed");
            rgb.resize(3 * pixels);
            for (size_t i = 0; i < pixels; i++) memcpy(&rgb[3*i], data + 4*i, 3);
            staging->unmap();
        }

        // Frame comparison: RT64's colour target at address as RGBA8 rows of width pixels, read at the current
        // scale. Where the target is smaller than the VI, the pixels stay black. Returns false if no target exists.
        bool capture(uint32_t address, uint32_t width, uint32_t height, uint32_t scale, std::vector<uint8_t> &rgba) {
            using namespace RT64;
            sourceWidth = width;
            sourceHeight = height;
            rgba.assign(size_t(width) * height * 4, 0);
            app.workloadQueue->waitForWorkloadId(app.state->workloadId);
            app.workloadQueue->waitForIdle();
            auto &targets = app.sharedQueueResources->renderTargetManager.targetMap;
            RenderTargetKey key(address, width, G_IM_SIZ_16b, Framebuffer::Type::Color);
            auto found = targets.find(key.hash());
            if (found == targets.end() || found->second->isEmpty()) return false;
            copyTarget(*found->second);
            if (scaledWidth != width * scale || scaledHeight != height * scale)
                throw std::runtime_error("unexpected RT64 comparison scale");
            auto *buffer = static_cast<plume::VulkanBuffer *>(staging.get());
            const size_t bytes = size_t(imageWidth) * imageHeight * 4;
            plume::RenderRange range(0, bytes);
            auto *pixels = static_cast<const uint8_t *>(staging->map(0, &range));
            if (!pixels) throw std::runtime_error("mapping Vulkan color target failed");
            if (vmaInvalidateAllocation(buffer->device->allocator, buffer->allocation, 0, bytes) != VK_SUCCESS)
                throw std::runtime_error("invalidating Vulkan color target failed");
            RT64::Conker::averageBlocks(pixels, imageWidth, imageHeight, scale, rgba.data(), width, height);
            staging->unmap();
            return true;
        }

        void present(uint32_t address, uint32_t width, uint32_t height, bool isBlank, bool trace) {
            using namespace RT64;
            sourceWidth = width;
            sourceHeight = height;
            blank = isBlank;
            native.clear();
            if (!blank) {
                app.workloadQueue->waitForWorkloadId(app.state->workloadId);
                app.workloadQueue->waitForIdle();
                auto &targets = app.sharedQueueResources->renderTargetManager.targetMap;
                RenderTargetKey key(address, width, G_IM_SIZ_16b, Framebuffer::Type::Color);
                auto found = targets.find(key.hash());
                if (found != targets.end() && !found->second->isEmpty()) {
                    copyTarget(*found->second);
                    if (trace) std::cerr << "target=" << imageWidth << "x" << imageHeight
                        << " scale=" << float(found->second->resolutionScale.y) << " ";
                } else {
                    // Before the first draw or immediately after a scale change, the
                    // other VI buffer can still exist only in the native framebuffer.
                    scaledWidth = imageWidth = width;
                    scaledHeight = imageHeight = height;
                    native.resize(width * height);
                    for (size_t i = 0; i < native.size(); ++i)
                        memcpy(&native[i], &app.core.RDRAM[(address + 2 * i) ^ 2], 2);
                    if (trace) std::cerr << "source=ram ";
                }
            }
            draw(trace);
        }
    };

    using Viewport = ViewportOf<RT64::Application>;
}
