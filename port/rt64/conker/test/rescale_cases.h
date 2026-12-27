// CPU cases for the color targets at a change of the window or of the picture scale. The real
// WorkloadQueue::threadConfigurationUpdate runs on the fake Vulkan functions of error_cases.h.
#pragma once
#include "error_cases.h"
#include "render/rt64_descriptor_sets.h"
#include "conker/rt64_conker_rescale.h"

namespace RT64::Conker {
    // What the fake card got: which image each draw reads and writes, and where.
    struct Recorder {
        struct Draw {
            VkImage from, to;
            VkViewport viewport;
            VkRect2D scissor;
            interop::TextureCopyCB copy;
            unsigned order; // The place of the draw among the commands that card.order counts.
            VkSampleCountFlagBits samples; // Of the bound pipeline.
        };
        std::map<VkImageView, VkImage> views;
        std::map<VkFramebuffer, VkImage> framebuffers;
        std::map<VkDescriptorSet, VkImage> sets;
        std::map<VkImage, VkImageLayout> layouts;
        std::map<VkPipeline, VkSampleCountFlagBits> pipelines; // The samples that each pipeline writes.
        Draw next{};
        std::vector<Draw> draws;
        std::vector<std::pair<VkImage, VkImage>> resolves; // From a multisampled image into its resolved one.
        std::vector<unsigned> resolveOrder; // The place of each resolve, as Draw::order.
        unsigned order = 0; // Resolves and draws until now.
        unsigned lists = 0;
        bool busy = false; // From the first command until the fence.
        size_t throwAt = 0; // The number of the copy that throws. Zero: none.
        std::string fault;
        void require(bool ok, const char *what) { if (!ok && fault.empty()) fault = what; }
    };
    inline Recorder card;

    inline void recordVulkan() {
        fakeVulkan();
        card = {};
        vkCreateImageView = [](VkDevice, const VkImageViewCreateInfo *info, const VkAllocationCallbacks *, VkImageView *view) {
            const VkResult result = fakeCreate("vkCreateImageView", view);
            card.views[*view] = info->image;
            return result;
        };
        vkCreateFramebuffer = [](VkDevice, const VkFramebufferCreateInfo *info, const VkAllocationCallbacks *, VkFramebuffer *made) {
            const VkResult result = fakeCreate("vkCreateFramebuffer", made);
            card.framebuffers[*made] = card.views.at(info->pAttachments[0]);
            return result;
        };
        vkUpdateDescriptorSets = [](VkDevice, uint32_t count, const VkWriteDescriptorSet *writes, uint32_t, const VkCopyDescriptorSet *) {
            for (uint32_t i = 0; i < count; i++)
                if (writes[i].pImageInfo) card.sets[writes[i].dstSet] = card.views.at(writes[i].pImageInfo->imageView);
        };
        vkBeginCommandBuffer = [](VkCommandBuffer, const VkCommandBufferBeginInfo *) {
            card.busy = true;
            card.lists++;
            return VK_SUCCESS;
        };
        vkWaitForFences = [](VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t) {
            card.busy = false;
            return VK_SUCCESS;
        };
        vkDestroyImageView = [](VkDevice, VkImageView, const VkAllocationCallbacks *) {
            card.require(!card.busy, "a target goes away before the copies end");
        };
        vkDestroyFramebuffer = [](VkDevice, VkFramebuffer, const VkAllocationCallbacks *) {
            card.require(!card.busy, "a framebuffer goes away before the copies end");
        };
        vkCmdPipelineBarrier = [](VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t,
                                  const VkMemoryBarrier *, uint32_t, const VkBufferMemoryBarrier *, uint32_t count, const VkImageMemoryBarrier *images) {
            for (uint32_t i = 0; i < count; i++) card.layouts[images[i].image] = images[i].newLayout;
        };
        vkCmdBeginRenderPass = [](VkCommandBuffer, const VkRenderPassBeginInfo *info, VkSubpassContents) {
            card.next.to = card.framebuffers.at(info->framebuffer);
        };
        vkCreateGraphicsPipelines = [](VkDevice, VkPipelineCache, uint32_t count, const VkGraphicsPipelineCreateInfo *infos,
                                       const VkAllocationCallbacks *, VkPipeline *made) {
            card.require(count == 1, "more than one pipeline at a time");
            const VkResult result = fakeCreate("vkCreateGraphicsPipelines", made);
            card.pipelines[*made] = infos->pMultisampleState ? infos->pMultisampleState->rasterizationSamples : VK_SAMPLE_COUNT_1_BIT;
            return result;
        };
        vkCmdBindPipeline = [](VkCommandBuffer, VkPipelineBindPoint, VkPipeline pipeline) {
            card.next.samples = card.pipelines.at(pipeline);
        };
        vkCmdBindVertexBuffers = [](auto...) {};
        vkCmdBindDescriptorSets = [](VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet *sets,
                                     uint32_t, const uint32_t *) { card.next.from = card.sets.at(sets[0]); };
        vkCmdPushConstants = [](VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, uint32_t, uint32_t size, const void *data) {
            card.require(size == sizeof(card.next.copy), "wrong constants");
            memcpy(&card.next.copy, data, sizeof(card.next.copy));
        };
        vkCmdSetViewport = [](VkCommandBuffer, uint32_t, uint32_t, const VkViewport *viewport) { card.next.viewport = *viewport; };
        vkCmdSetScissor = [](VkCommandBuffer, uint32_t, uint32_t, const VkRect2D *scissor) { card.next.scissor = *scissor; };
        vkCmdResolveImage = [](VkCommandBuffer, VkImage from, VkImageLayout, VkImage to, VkImageLayout, uint32_t, const VkImageResolve *) {
            card.require(card.busy, "a resolve outside of the list");
            card.resolves.emplace_back(from, to);
            card.resolveOrder.push_back(card.order++);
        };
        vkCmdDraw = [](VkCommandBuffer, uint32_t vertices, uint32_t instances, uint32_t, uint32_t) {
            if (card.throwAt && card.draws.size() + 1 == card.throwAt) throw std::runtime_error("planted: a copy throws");
            card.require(vertices == 3 && instances == 1, "wrong draw");
            card.require(card.layouts[card.next.from] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
                         card.layouts[card.next.to] == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, "a copy without its barriers");
            card.next.order = card.order++;
            card.draws.push_back(card.next);
        };
    }

    // One game image. other: the rows of another image with the same depth target.
    struct Drawn { uint32_t address, width, rows; uint8_t siz; uint32_t other; };
    constexpr uint32_t Echo = 0x1000, Short = 0x200000, Empty = 0x600000;
    constexpr uint32_t TallRows = 216 * 3 / 2; // From this height on, a target has half of the scale.
    inline const Drawn drawnImages[] = {
        {0x100000, 292, 216, G_IM_SIZ_16b, 0}, {Short, 292, 200, G_IM_SIZ_16b, 216}, {0x300000, 292, 216, G_IM_SIZ_16b, 0},
        {Echo, 292, 216, G_IM_SIZ_16b, 0}, {0x410000, 292, 1, G_IM_SIZ_16b, 0}, {0x500000, 320, 400, G_IM_SIZ_16b, 0},
        {0x520000, 320, TallRows, G_IM_SIZ_16b, 0}, {0x540000, 320, TallRows - 1, G_IM_SIZ_16b, 0}, {LIVE_SHADOW, 64, 64, G_IM_SIZ_8b, 0}};

    struct RescaleCase {
        FakeDevice device;
        // FakeDevice sets the plain fake functions again, so the recording ones come after it.
        const bool recorded = (recordVulkan(), true);
        RenderWorker worker{&device, "test", RenderCommandListType::DIRECT};
        ShaderLibrary shaders{false, true}; // As on Vulkan: a multisampled target resolves with the card's own resolve.
        WorkloadQueue queue;
        SharedQueueResources shared;
        WorkloadQueue::WorkloadConfiguration config;

        // source: the image that a copy reads, the resolved one of a multisampled target.
        struct Before { RenderTarget *target; VkImage image; uint32_t width, height; hlslpp::float2 scale; VkImage source; };
        std::map<uint32_t, Before> before;

        RenderPipelineLayoutBuilder layout;
        std::unique_ptr<RenderShader> shader;
        bool failCopies = false; // The next live change of the sample count gets no copy pipeline.

        // As ShaderLibrary::setupMultisamplingShaders makes it (patches/09-multisampling.patch): a copy pipeline for each count above 1.
        void copyPipelines(int samples) {
            shaders.textureCopyMS = {};
            if (samples <= 1) return;
            RenderGraphicsPipelineDesc desc;
            shaders.textureCopyMS.pipelineLayout = layout.create(&device);
            desc.pipelineLayout = shaders.textureCopyMS.pipelineLayout.get();
            desc.vertexShader = desc.pixelShader = shader.get();
            desc.renderTargetFormat[0] = RenderTarget::colorBufferFormat(false);
            desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
            desc.renderTargetCount = 1;
            desc.multisampling.sampleCount = samples;
            shaders.textureCopyMS.pipeline = device.createGraphicsPipeline(desc);
        }

        RescaleCase(WideAspect aspect, int multiplier, int samples = 1) {
            TextureCopyDescriptorSet set;
            layout.begin();
            layout.addPushConstant(0, 0, sizeof(interop::TextureCopyCB), RenderShaderStageFlag::PIXEL);
            layout.addDescriptorSet(set);
            layout.end();
            shaders.textureCopy.pipelineLayout = layout.create(&device);
            const uint32_t code[1] = {};
            shader = device.createShader(code, sizeof(code), "main", RenderShaderFormat::SPIRV);
            RenderGraphicsPipelineDesc desc;
            desc.pipelineLayout = shaders.textureCopy.pipelineLayout.get();
            desc.vertexShader = desc.pixelShader = shader.get();
            desc.renderTargetFormat[0] = RenderTarget::colorBufferFormat(false);
            desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
            desc.renderTargetCount = 1;
            shaders.textureCopy.pipeline = device.createGraphicsPipeline(desc);
            RenderMultisampling multisampling;
            multisampling.sampleCount = samples;
            copyPipelines(samples);
            queue.ext.device = &device;
            queue.ext.workloadGraphicsWorker = &worker;
            queue.ext.shaderLibrary = &shaders;
            queue.ext.sharedResources = &shared;
            queue.renderFramebufferManager = std::make_unique<RenderFramebufferManager>(&device);
            shared.userConfig.aspectRatio = aspect.width == 292 ? UserConfiguration::AspectRatio::Original : UserConfiguration::AspectRatio::Expand;
            if (aspect.width != 292) shared.userConfig.conkerTarget = aspect;
            shared.userConfig.resolution = UserConfiguration::Resolution::Manual;
            shared.userConfig.resolutionMultiplier = multiplier;
            update();
            shared.renderTargetManager.setMultisampling(multisampling);
            for (int i = 0; i < 2; i++) draw(false);
            for (const Drawn &image : drawnImages) {
                // The next picture must not load old game memory over the kept one.
                Framebuffer &fb = shared.framebufferManager.framebuffers.at(image.address);
                fb.readHeight = fb.height;
                RenderTarget &t = color(image);
                t.markForResolve(); // The game drew into it.
                before[image.address] = {&t, vk(t), t.width, t.height, t.resolutionScale, resolved(t)};
            }
            auto &depth = shared.renderTargetManager.get(depthKey(drawnImages[0]));
            before[0] = {&depth, vk(depth), depth.width, depth.height, depth.resolutionScale, resolved(depth)};
            // A game image whose color target has no texture yet, as get(key, true) makes it.
            shared.framebufferManager.get(Empty, G_IM_SIZ_16b, 292, 216);
            shared.renderTargetManager.get(emptyKey(), true);
            // Tile copies have the old scale.
            shared.framebufferManager.tileCopies[1].id = 1;
            shared.conkerFramebuffers.tileCopies[2].id = 2;
            card.draws.clear();
            card.resolves.clear();
            card.resolveOrder.clear();
            card.lists = 0;
        }

        static VkImage resolved(const RenderTarget &t) {
            return t.texture ? static_cast<plume::VulkanTexture *>(t.getResolvedTexture())->vk : VK_NULL_HANDLE;
        }

        static VkImage vk(const RenderTarget &t) {
            return t.texture ? static_cast<plume::VulkanTexture *>(t.texture.get())->vk : VK_NULL_HANDLE;
        }
        static RenderTargetKey key(const Drawn &d) { return {d.address, d.width, d.siz, Framebuffer::Type::Color}; }
        static RenderTargetKey depthKey(const Drawn &d) { return {0x300000, d.width, G_IM_SIZ_16b, Framebuffer::Type::Depth}; }
        RenderTarget &color(const Drawn &d) { return shared.renderTargetManager.get(key(d)); }
        void update() { queue.threadConfigurationUpdate({292u, 216u}, config); }
        // The scale of a wide target has whole columns (wideScaleX), so it can depend on the supersampling factor.
        hlslpp::float2 scaleAt(int multiplier, uint32_t factor) const {
            return {shared.userConfig.conkerTarget.height ? wideScaleX(shared.userConfig.conkerTarget, multiplier, int(factor)) : float(multiplier),
                    float(multiplier)};
        }

        // The sizes that getTargetsFromPair gives the targets of a picture, from the same function. kept: no target may lose its picture.
        void draw(bool kept) {
            for (const Drawn &image : drawnImages) {
                const auto scale = pairScale(config.resolutionScale, image.address, image.width, image.rows, TallRows,
                                             config.downsampleMultiplier).scale;
                Framebuffer &fb = shared.framebufferManager.get(image.address, image.siz, image.width, image.rows);
                RenderTarget &target = color(image);
                uint32_t width, height, misaligned;
                RenderTarget::computeScaledSize(image.width, std::max(image.rows, image.other), scale, width, height, misaligned);
                target.resolutionScale = scale;
                if (target.resize(&worker, width, height)) {
                    fb.readHeight = 0;
                    if (kept) throw std::runtime_error("the next picture clears a kept target");
                }
                if (kept && fb.readHeight != fb.height) throw std::runtime_error("the next picture loads a kept target again");
            }
            RenderTarget &depth = shared.renderTargetManager.get(depthKey(drawnImages[0]));
            depth.resize(&worker, color(drawnImages[0]).width, color(drawnImages[0]).height);
        }

        // A new window size and perhaps a new picture scale, as the present thread and the presenter report them.
        void change(bool window, bool targets, int multiplier) {
            // The empty target has the scale that it gets after the change. Without the test of isEmpty, the
            // repair keeps it and does not use its texture, which does not exist.
            if (emptyKept()) {
                const hlslpp::float2 next = scaleAt(multiplier, shared.userConfig.downsampleMultiplier);
                shared.renderTargetManager.get(emptyKey(), true).resolutionScale =
                    RenderTarget::computeFixedResolutionScale(292, targetScale(next, Empty, 292));
            }
            shared.userConfig.resolutionMultiplier = multiplier;
            shared.swapChainSizeChanged = window;
            shared.fbConfigChanged = targets;
            update();
            if (!card.fault.empty()) throw std::runtime_error(card.fault);
            if (card.busy) throw std::runtime_error("the copies did not end");
            if (shared.swapChainSizeChanged || shared.fbConfigChanged) throw std::runtime_error("a change is still pending");
        }

        // A live change of the sample count, as Renderer::live makes it: update stands for
        // Application::updateMultisampling, which empties the target map and makes the copy pipelines again.
        // multiplier: a smaller picture multiplier for the new count, with factor, as Renderer::live gives
        // it. After a change, the renderer sets the new scale, as applySupersample does.
        bool resample(int to, int multiplier = 0, uint32_t factor = 1) {
            const int from = int(shared.renderTargetManager.multisampling.sampleCount);
            std::mutex mutex;
            const ScaleTo scaleTo{scaleAt(multiplier, factor), config.resolutionScale, factor};
            const bool changed = resampleTargets(&worker, &shaders, shared.framebufferManager, shared.renderTargetManager,
                                                 mutex, [&](bool next) {
                RenderMultisampling multisampling;
                multisampling.sampleCount = next ? to : from;
                shared.updateMultisampling(multisampling);
                copyPipelines(next && failCopies ? 0 : int(multisampling.sampleCount));
            }, multiplier ? &scaleTo : nullptr);
            if (!card.fault.empty()) throw std::runtime_error(card.fault);
            if (card.busy) throw std::runtime_error("the copies did not end");
            if (changed && multiplier) {
                shared.userConfig.resolutionMultiplier = multiplier;
                shared.userConfig.downsampleMultiplier = factor;
            }
            return changed;
        }

        // After a live change of the sample count: each picture is in a target with the new count, the same size and
        // scale, at once. So the next picture can read the frame echo (gScreenCopy), and a CPU field finds the shown
        // picture (FramebufferManager::writeChanges skips a framebuffer whose target has no texture).
        void checkResampled(int to) {
            std::map<VkImage, const Recorder::Draw *> into;
            for (const auto &draw : card.draws)
                if (!into.emplace(draw.to, &draw).second) throw std::runtime_error("two copies into one target");
            size_t copied = 0;
            for (const Drawn &image : drawnImages) {
                const Before &old = before[image.address];
                if (!shared.renderTargetManager.targetMap.count(key(image).hash())) throw std::runtime_error("a target lost its picture");
                RenderTarget &t = color(image);
                if (!t.texture || t.isEmpty()) throw std::runtime_error("a target has no texture");
                if (int(t.multisampling.sampleCount) != to) throw std::runtime_error("a target has the old sample count");
                if (t.width != old.width || t.height != old.height || !hlslpp::all(t.resolutionScale == old.scale))
                    throw std::runtime_error("a target changed its size");
                const auto found = into.find(vk(t));
                if (found == into.end()) throw std::runtime_error("a target lost its picture");
                const auto &d = *found->second;
                copied++;
                if (d.from != old.source) throw std::runtime_error("a target got the picture of another one");
                if (int(d.samples) != to) throw std::runtime_error("a copy with the pipeline of another sample count");
                if (old.source != old.image) {
                    const std::pair<VkImage, VkImage> resolve{old.image, old.source};
                    const auto at = std::find(card.resolves.begin(), card.resolves.end(), resolve);
                    if (at == card.resolves.end()) throw std::runtime_error("a multisampled target is copied without its resolve");
                    if (card.resolveOrder[at - card.resolves.begin()] > d.order)
                        throw std::runtime_error("a multisampled target is copied before its resolve");
                }
                if (to > 1 && (!t.resolvedTextureDirty || resolved(t) == vk(t)))
                    throw std::runtime_error("a new multisampled target is not resolved before a read");
                if (d.scissor.offset.x || d.scissor.offset.y || d.scissor.extent.width != t.width || d.scissor.extent.height != t.height)
                    throw std::runtime_error("a copy does not fill its target");
                if (card.layouts[d.to] != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) throw std::runtime_error("a new target cannot be read");
            }
            if (into.size() != copied) throw std::runtime_error("a copy that no target needs");
            if (emptyKept()) throw std::runtime_error("a target without a picture stays");
        }

        // The targets of now are the old ones of the next change.
        void remember() {
            for (const Drawn &image : drawnImages) {
                RenderTarget &t = color(image);
                before[image.address] = {&t, vk(t), t.width, t.height, t.resolutionScale, resolved(t)};
            }
            card.draws.clear();
            card.resolves.clear();
            card.resolveOrder.clear();
        }

        bool sameTargets() {
            for (const Drawn &image : drawnImages)
                if (&color(image) != before[image.address].target || vk(color(image)) != before[image.address].image) return false;
            return true;
        }
        static RenderTargetKey emptyKey() { return {Empty, 292, G_IM_SIZ_16b, Framebuffer::Type::Color}; }
        bool emptyKept() { return shared.renderTargetManager.targetMap.count(emptyKey().hash()); }
        bool tileCopiesKept() { return !shared.framebufferManager.tileCopies.empty() || !shared.conkerFramebuffers.tileCopies.empty(); }
        bool depthKept() { return vk(shared.renderTargetManager.get(depthKey(drawnImages[0]))) == before[0].image; }

        // Each new pixel reads the nearest old pixel of the same place in the game's picture.
        static void nearest(uint32_t size, float offset, float extent, float scroll, float uv, uint32_t oldSize, float oldScale, float newScale) {
            for (uint32_t i = 0; i < size; i++) {
                const float at = scroll + (i + 0.5f - offset) / extent * uv;
                if (at < 0 || uint32_t(at) >= oldSize) throw std::runtime_error("a copy reads outside of its target");
                const float distance = (uint32_t(at) + 0.5f) / oldScale - (i + 0.5f) / newScale;
                if (std::abs(distance) > 0.51f / oldScale) throw std::runtime_error("a copy is shifted or has another size");
            }
        }

        void checkCopies() {
            std::map<VkImage, const Recorder::Draw *> into;
            for (const auto &draw : card.draws)
                if (!into.emplace(draw.to, &draw).second) throw std::runtime_error("two copies into one target");
            size_t copied = 0;
            for (const Drawn &image : drawnImages) {
                const Before &old = before[image.address];
                RenderTarget &t = color(image);
                // The present thread shrinks a supersampled target by this factor, also before the next draw into it.
                // A tall target has half of it, as getTargetsFromPair gives it.
                const bool tall = image.rows >= TallRows && targetScale(config.resolutionScale, image.address, image.width).y >= 2;
                const uint32_t downsample = tall ? std::max(config.downsampleMultiplier / 2, 1u) : config.downsampleMultiplier;
                if (t.downsampleMultiplier != downsample) throw std::runtime_error("a target lost the supersampling factor");
                // Also from 1 to 2, the tall target has half of the scale, so it keeps 1.
                if (hlslpp::all(t.resolutionScale == old.scale)) {
                    if (vk(t) != old.image) throw std::runtime_error("a target of the same scale changed");
                    continue;
                }
                copied++;
                const auto found = into.find(vk(t));
                if (found == into.end()) throw std::runtime_error("a target lost its picture");
                const auto &d = *found->second;
                if (d.from != old.source) throw std::runtime_error("a target got the picture of another one");
                if (uint32_t(d.samples) != uint32_t(t.multisampling.sampleCount))
                    throw std::runtime_error("a copy with the pipeline of another sample count");
                if (t.multisampling.sampleCount > 1) {
                    // The copy reads the old picture after its resolve, and the new target resolves again before a read.
                    const std::pair<VkImage, VkImage> resolve{old.image, old.source};
                    const auto at = std::find(card.resolves.begin(), card.resolves.end(), resolve);
                    if (at == card.resolves.end()) throw std::runtime_error("a multisampled target is copied without its resolve");
                    if (card.resolveOrder[at - card.resolves.begin()] > d.order)
                        throw std::runtime_error("a multisampled target is copied before its resolve");
                    if (!t.resolvedTextureDirty || resolved(t) == vk(t))
                        throw std::runtime_error("a new multisampled target is not resolved before a read");
                }
                if (d.scissor.offset.x || d.scissor.offset.y || d.scissor.extent.width != t.width || d.scissor.extent.height != t.height)
                    throw std::runtime_error("a copy does not fill its target");
                if (card.layouts[d.to] != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) throw std::runtime_error("a new target cannot be read");
                const VkViewport &v = d.viewport;
                if (v.height < 0) throw std::runtime_error("a copy is upside down");
                nearest(t.width, v.x, v.width, d.copy.uvScroll.x, d.copy.uvScale.x, old.width, old.scale.x, t.resolutionScale.x);
                nearest(t.height, v.y, v.height, d.copy.uvScroll.y, d.copy.uvScale.y, old.height, old.scale.y, t.resolutionScale.y);
            }
            if (into.size() != copied) throw std::runtime_error("a copy that no target needs");
            if (card.lists != 1) throw std::runtime_error("the copies need more than one list");
        }
    };

    inline void probeRescale() {
        const Quiet quiet;
        unsigned cases = 0;
        const WideAspect original{292, 216}, wide = wide_target(1920, 1080);
        auto run = [&](const std::string &name, WideAspect aspect, int multiplier, const std::function<void(RescaleCase &)> &body, int samples = 1) {
            try {
                RescaleCase test(aspect, multiplier, samples);
                body(test);
                if (!card.fault.empty()) throw std::runtime_error(card.fault);
            } catch (const std::exception &e) {
                throw std::runtime_error("rescale, " + name + (aspect.width == 292 ? ", 4:3: " : ", wide: ") + e.what());
            }
            cases++;
        };
        auto require = [](bool ok, const char *what) { if (!ok) throw std::runtime_error(what); };
        for (WideAspect aspect : {original, wide}) {
            run("no change", aspect, 3, [&](RescaleCase &t) {
                t.change(false, false, 3);
                require(t.sameTargets() && t.depthKept() && card.draws.empty(), "a target changed");
                require(t.emptyKept() && t.tileCopiesKept(), "a change without a cause");
            });
            // threadRenderFrame reads the target without configurationMutex, so the locked update copies it. A
            // change of userConfig, such as a new window, reaches the picture only through the next update.
            run("the target in the configuration", aspect, 3, [&](RescaleCase &t) {
                auto same = [](WideAspect a, WideAspect b) { return a.width == b.width && a.height == b.height; };
                require(same(t.config.conkerTarget, t.shared.userConfig.conkerTarget), "the update does not copy the target");
                const WideAspect old = t.config.conkerTarget, next = wide_target(1600, 1000);
                t.shared.userConfig.conkerTarget = next;
                require(same(t.config.conkerTarget, old), "the picture reads the target of the window");
                t.change(true, false, 3);
                require(same(t.config.conkerTarget, next), "the update does not copy the new target");
            });
            run("new window, same scale", aspect, 3, [&](RescaleCase &t) {
                t.change(true, false, 3);
                require(t.sameTargets() && t.depthKept() && card.draws.empty(), "a target changed");
                t.draw(true);
            });
            // Such as CONKER_SAMPLE_RESIZE: the targets of the in-between pictures start again.
            run("new targets, same scale", aspect, 3, [&](RescaleCase &t) {
                t.shared.conkerTargets.get(RescaleCase::key(drawnImages[0]));
                t.shared.interpolatedColorTargets.emplace_back();
                t.change(true, true, 3);
                require(t.shared.conkerTargets.targetMap.empty() && t.shared.interpolatedColorTargets.empty(), "an in-between target stays");
                require(t.sameTargets() && card.draws.empty(), "a color target changed");
                require(!t.depthKept(), "the old depth stays");
                t.draw(true);
            });
            for (auto [from, to] : {std::pair{3, 5}, {5, 3}, {3, 1}, {1, 2}, {3, 10}}) {
                for (bool window : {true, false}) {
                    run("scale " + std::to_string(from) + " to " + std::to_string(to), aspect, from, [&, to = to](RescaleCase &t) {
                        t.change(window, true, to);
                        require(!t.depthKept(), "the old depth stays");
                        require(!t.emptyKept(), "a target without a picture stays");
                        require(!t.tileCopiesKept(), "a tile copy of the old scale stays");
                        t.checkCopies();
                        const auto &echo = t.color(drawnImages[3]);
                        require(echo.width == 292u * to, "the echo target is not 4:3");
                        // The shadow map is square at the play scale up to 7x: 64 x 64 at 1x, 448 x 448 at 10x.
                        const auto &shadow = t.color(drawnImages[8]);
                        const uint32_t side = 64u * uint32_t(std::min(to, 7));
                        require(drawnImages[8].address == LIVE_SHADOW && shadow.width == side && shadow.height == side,
                                "the shadow map does not have the play scale up to 7x");
                        t.draw(true);
                        // The next picture keeps that size: 448 x 448 at 10x. draw and getTargetsFromPair take the
                        // scale from pairScale. getTargetsFromPair itself runs only in threadRenderFrame, which no
                        // case runs.
                        const auto &drawn = t.color(drawnImages[8]);
                        require(drawn.width == side && drawn.height == side,
                                "the next picture changes the size of the shadow map");
                    });
                }
            }
            // With supersampling, the play scale is the factor times the window's scale. A new target
            // keeps the factor, because the present thread can show it before the next draw.
            for (int samples : {1, 4}) {
                for (auto [from, to] : {std::pair{4, 6}, {6, 4}, {2, 4}}) {
                    run("supersampling 2x, " + std::to_string(samples) + " samples, scale " + std::to_string(from) + " to " +
                        std::to_string(to), aspect, from, [&, to = to](RescaleCase &t) {
                        t.shared.userConfig.downsampleMultiplier = 2;
                        t.change(true, true, to);
                        require(t.config.downsampleMultiplier == 2, "the update does not take the factor");
                        t.checkCopies();
                        t.draw(true);
                    }, samples);
                }
            }
            // With multisampling, the copies read the resolved old pictures and fill every sample.
            for (int samples : {2, 4, 8}) {
                for (auto [from, to] : {std::pair{3, 5}, {5, 3}, {1, 2}}) {
                    run(std::to_string(samples) + " samples, scale " + std::to_string(from) + " to " + std::to_string(to),
                        aspect, from, [&, to = to](RescaleCase &t) {
                        t.change(true, true, to);
                        require(!t.depthKept(), "the old depth stays");
                        t.checkCopies();
                        require(!card.draws.empty() && card.resolves.size() == card.draws.size(), "a copy without a resolve");
                        for (const Drawn &image : drawnImages)
                            require(uint32_t(t.color(image).multisampling.sampleCount) == uint32_t(samples),
                                    "a new target has another sample count");
                        t.draw(true);
                    }, samples);
                }
            }
        }
        // A copy to a new scale that throws, the first one and the last one: play ends, and no target, old or new, goes
        // away before its list ends.
        for (WideAspect aspect : {original, wide}) {
            for (int samples : {1, 4}) {
                for (size_t copy : {size_t(1), std::size(drawnImages)}) {
                    run("scale 3 to 5, " + std::to_string(samples) + " samples, copy " + std::to_string(copy) + " throws",
                        aspect, 3, [&](RescaleCase &t) {
                        bool thrown = false;
                        card.throwAt = copy;
                        try {
                            t.change(true, true, 5);
                        } catch (const std::exception &e) {
                            thrown = std::string(e.what()) == "planted: a copy throws";
                        }
                        card.throwAt = 0;
                        require(card.fault.empty(), card.fault.c_str());
                        require(thrown && card.draws.size() == copy - 1, "the copy did not throw");
                        require(!card.busy && card.lists == 1, "the copies did not end");
                    }, samples);
                }
            }
        }
        for (WideAspect aspect : {original, wide}) {
            // Only the supersampling factor changes, 2x to 4x, at an equal scale (Renderer::live at the limit): every
            // target stays with its picture and takes the new factor, a tall target half of it. A wide target that needs
            // other columns for the new factor gets its picture as at a new scale.
            for (int samples : {1, 4}) {
                run("supersampling 2x to 4x at an equal scale, " + std::to_string(samples) + " samples", aspect, 8,
                    [&](RescaleCase &t) {
                    t.shared.userConfig.downsampleMultiplier = 2;
                    t.change(true, true, 8);
                    card.draws.clear();
                    t.remember();
                    const bool same = hlslpp::all(t.scaleAt(8, 2) == t.scaleAt(8, 4));
                    t.shared.userConfig.downsampleMultiplier = 4;
                    t.change(true, true, 8);
                    require(t.config.downsampleMultiplier == 4, "the update does not take the factor");
                    require(same == (aspect.width == 292), "the columns do not depend on the factor");
                    if (same) require(t.sameTargets() && card.draws.empty(), "a target of the same scale changed");
                    else t.checkCopies();
                    for (const Drawn &image : drawnImages) {
                        const bool tall = image.rows >= TallRows &&
                                          targetScale(t.config.resolutionScale, image.address, image.width).y >= 2;
                        require(t.color(image).downsampleMultiplier == (tall ? 2u : 4u), "a target lost the supersampling factor");
                    }
                    t.draw(true);
                }, samples);
            }
            // A live change of the sample count: every color picture goes into a target
            // with the new count at once, also at an equal scale. Depth starts again, as at a new scale.
            for (auto [from, to] : {std::pair{1, 4}, {4, 1}, {2, 8}}) {
                run("live samples " + std::to_string(from) + " to " + std::to_string(to), aspect, 3, [&, to = to](RescaleCase &t) {
                    require(t.resample(to), "the change did not happen");
                    require(int(t.shared.renderTargetManager.multisampling.sampleCount) == to, "the old sample count stays");
                    t.checkResampled(to);
                    require(!t.depthKept(), "the old depth stays");
                    t.draw(true);
                }, from);
            }
            // Two changes in a row, with no picture between them: the second one copies the copies of the first.
            for (auto [from, first, second] : {std::array{1, 4, 8}, {4, 1, 4}, {2, 8, 1}}) {
                run("live samples " + std::to_string(from) + " to " + std::to_string(first) + " to " + std::to_string(second),
                    aspect, 3, [&, first = first, second = second](RescaleCase &t) {
                    require(t.resample(first), "the first change did not happen");
                    t.checkResampled(first);
                    t.remember();
                    require(t.resample(second), "the second change did not happen");
                    t.checkResampled(second);
                    t.draw(true);
                }, from);
            }
            // A copy that throws, the first one and the last one (such as no memory): the old count and the old
            // targets stay, and no new target goes away before its list ends.
            for (auto [from, to] : {std::pair{1, 4}, {4, 1}, {2, 8}}) {
                for (size_t copy : {size_t(1), std::size(drawnImages)}) {
                    run("live samples " + std::to_string(from) + " to " + std::to_string(to) + ", copy " +
                        std::to_string(copy) + " throws", aspect, 3, [&, from = from, to = to](RescaleCase &t) {
                        card.throwAt = copy;
                        const bool changed = t.resample(to);
                        card.throwAt = 0;
                        require(card.draws.size() == copy - 1, "the copy did not throw");
                        require(!changed, "a failed change reports success");
                        require(int(t.shared.renderTargetManager.multisampling.sampleCount) == from,
                                "a failed change keeps the new count");
                        require(t.sameTargets(), "a failed change loses the old targets");
                        t.draw(true);
                    }, from);
                }
            }
            // Multisampling and supersampling in one close of the menu: the sample change copies at once, and the
            // next picture's update copies again at the new scale.
            run("live samples 1 to 4, then supersampling 2x", aspect, 3, [&](RescaleCase &t) {
                require(t.resample(4), "the change did not happen");
                t.checkResampled(4);
                t.shared.userConfig.downsampleMultiplier = 2;
                card.draws.clear();
                t.change(true, true, 6);
                for (const Drawn &image : drawnImages) {
                    const RenderTarget &c = t.color(image);
                    require(c.texture && !c.isEmpty() && c.multisampling.sampleCount == 4, "a target lost its picture");
                }
                t.draw(true);
            });
            // More samples at a smaller scale in one step. Each picture goes into a target with
            // the new count at the new scale, and the next picture's update keeps them. Out of card memory, and without
            // a copy pipeline, nothing changes: the count, the scale and the targets stay, and the next picture draws
            // into the kept targets.
            run("live samples 1 to 8 at a smaller scale", aspect, 6, [&](RescaleCase &t) {
                require(t.resample(8, 3, 1), "the change did not happen");
                require(t.shared.renderTargetManager.multisampling.sampleCount == 8, "the old sample count stays");
                std::map<uint32_t, const RenderTarget *> made;
                for (const Drawn &image : drawnImages) {
                    const RenderTarget &c = t.color(image);
                    require(c.texture && !c.isEmpty() && c.multisampling.sampleCount == 8, "a target lost its picture");
                    made[image.address] = &c;
                }
                card.draws.clear();
                t.change(false, true, 3);
                for (const Drawn &image : drawnImages)
                    require(&t.color(image) == made[image.address], "the next picture makes a target of the new scale again");
                require(card.draws.empty(), "the next picture copies a target of the new scale again");
                t.draw(true);
            });
            run("live samples 1 to 8 at a smaller scale, out of card memory", aspect, 6, [&](RescaleCase &t) {
                fault = {"vkAllocateMemory", VK_ERROR_OUT_OF_DEVICE_MEMORY};
                bool changed = true;
                try {
                    changed = t.resample(8, 3, 1);
                } catch (...) {
                    fault = {};
                    throw;
                }
                fault = {};
                require(!changed, "a failed change reports success");
                require(t.shared.renderTargetManager.multisampling.sampleCount == 1, "a failed change keeps the new count");
                require(t.sameTargets(), "a failed change loses the old targets");
                t.draw(true);
            });
            run("live samples 1 to 8 at a smaller scale without a copy pipeline", aspect, 6, [&](RescaleCase &t) {
                t.failCopies = true;
                require(!t.resample(8, 3, 1), "a failed change reports success");
                require(t.shared.renderTargetManager.multisampling.sampleCount == 1, "a failed change keeps the new count");
                require(t.sameTargets(), "a failed change loses the old targets");
                t.draw(true);
            });
            // Without a copy pipeline for the new count, the old count and the old targets stay.
            run("live samples 1 to 4 without a copy pipeline", aspect, 3, [&](RescaleCase &t) {
                t.failCopies = true;
                require(!t.resample(4), "a failed change reports success");
                require(t.shared.renderTargetManager.multisampling.sampleCount == 1, "a failed change keeps the new count");
                require(t.sameTargets(), "a failed change loses the old targets");
                t.draw(true);
            });
        }
        printf("rescale passed (%u)\n", cases);
    }
}
