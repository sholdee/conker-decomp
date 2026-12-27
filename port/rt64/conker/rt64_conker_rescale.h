// The local GBI for Conker, ADR 0024.
#pragma once

#include <cstdio>
#include <functional>
#include <mutex>

#include "hle/rt64_framebuffer_manager.h"
#include "wide_present.h"

namespace RT64::Conker {
    // Draw the resolved picture of from into all of to, through pipeline (textureCopy, or textureCopyMS with the sample
    // count of to). The texture of the copy set is the resolved one, as FramebufferManager's tile copies use it. Without
    // multisampling it is the target's own texture. from is resolved first if it is multisampled.
    inline void copyPicture(RenderWorker *worker, const ShaderLibrary *shaders, const ShaderRecord &pipeline,
                            RenderTarget &from, RenderTarget &to) {
        if (!from.textureCopyDescSet) {
            from.textureCopyDescSet = std::make_unique<TextureCopyDescriptorSet>(worker->device);
            from.textureCopyDescSet->setTexture(from.textureCopyDescSet->gInput, from.getResolvedTexture(),
                                                RenderTextureLayout::SHADER_READ, from.getResolvedTextureView());
        }
        if (from.multisampling.sampleCount > 1) from.resolveTarget(worker, shaders);
        auto &list = *worker->commandList;
        list.barriers(RenderBarrierStage::GRAPHICS, {
            RenderTextureBarrier(from.getResolvedTexture(), RenderTextureLayout::SHADER_READ),
            RenderTextureBarrier(to.texture.get(), RenderTextureLayout::COLOR_WRITE)
        });
        interop::TextureCopyCB copy;
        copy.uvScroll = { 0.0f, 0.0f };
        copy.uvScale = { float(from.width), float(from.height) };
        list.setFramebuffer(to.textureFramebuffer.get());
        list.setPipeline(pipeline.pipeline.get());
        list.setGraphicsPipelineLayout(pipeline.pipelineLayout.get());
        list.setVertexBuffers(0, nullptr, 0, nullptr);
        list.setViewports(RenderViewport(0.0f, 0.0f, float(to.width), float(to.height)));
        list.setScissors(RenderRect(0, 0, to.width, to.height));
        list.setGraphicsDescriptorSet(from.textureCopyDescSet->get(), 0);
        list.setGraphicsPushConstants(0, &copy);
        list.drawInstanced(3, 1, 0, 0);
        list.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(to.texture.get(), RenderTextureLayout::SHADER_READ));
        if (to.multisampling.sampleCount > 1) to.markForResolve();
    }

    // The scale and the supersampling factor of the targets of one image. height: the image's rows. tall: from this
    // height on, RT64 halves both. getTargetsFromPair (a draw), rescaleTargets and the probe use this one function, so
    // that a repaired target has the scale of the next draw.
    struct PairScale { hlslpp::float2 scale; uint32_t downsample; };
    inline PairScale pairScale(hlslpp::float2 screenScale, uint32_t address, uint32_t width, uint32_t height,
                               uint32_t tall, uint32_t downsample) {
        auto scale = targetScale(screenScale, address, width);
        if (height >= tall && scale[1] >= 2.0f) {
            scale = hlslpp::max(scale / 2.0f, hlslpp::float2(1.0f, 1.0f));
            downsample = std::max(downsample / 2U, 1U);
        }
        return {RenderTarget::computeFixedResolutionScale(width, scale), downsample};
    }

    // The game reads its last picture again, for example for motion blur. At a new picture
    // scale, draw each old color target into a new one, so that this picture is not black.
    // Depth starts again, because the game clears it in each picture.
    inline void rescaleTargets(RenderWorker *worker, const ShaderLibrary *shaders, const FramebufferManager &framebuffers,
                               RenderTargetManager &targets, hlslpp::float2 screenScale, uint32_t tall, uint32_t downsample) {
        // The copies end when execution goes away. Only then can the old targets go.
        auto old = std::move(targets.targetMap);
        // made owns the new target during its copy: if the copy throws, the list that holds a part of it still runs when
        // execution goes away, and only then can the target go (as in resampleTargets).
        std::unique_ptr<RenderTarget> made;
        std::unique_ptr<RenderWorkerExecution> execution;
        targets.targetMap.clear();
        // With multisampling, the copy reads the resolved old picture and writes every sample of the new target.
        const ShaderRecord &pipeline = targets.multisampling.sampleCount > 1 ? shaders->textureCopyMS : shaders->textureCopy;
        if (!pipeline.pipeline) return;
        for (const auto &[address, fb] : framebuffers.framebuffers) {
            const uint64_t key = RenderTargetKey(fb.addressStart, fb.width, fb.siz, Framebuffer::Type::Color).hash();
            const auto found = old.find(key);
            if (found == old.end() || !found->second || found->second->isEmpty()) continue;
            RenderTarget &from = *found->second;
            // The scale steps of getTargetsFromPair. It halves the scale by the bottom of the rectangle that the
            // next picture draws, but that is not known yet, so this uses the height of the game image. The game
            // draws its 216-row pictures to the bottom, and both are under the limit. If they disagree, the next
            // picture finds another scale and makes the target again, without the old picture, as without this repair.
            // The present thread can shrink the target with the supersampling factor before the next picture draws there.
            const auto [scale, factor] = pairScale(screenScale, fb.addressStart, fb.width, fb.height, tall, downsample);
            // A target with another sample count is copied too (resampleTargets normally did that already).
            if (hlslpp::all(scale == from.resolutionScale) && from.multisampling.sampleCount == targets.multisampling.sampleCount) {
                from.downsampleMultiplier = factor;
                targets.targetMap[key] = std::move(found->second);
                continue;
            }
            // A shared depth target can give a color target more rows than the game drew. Without
            // them, the next picture makes the target larger, and that clears it.
            const uint32_t rows = std::lround(from.height / float(from.resolutionScale.y));
            uint32_t width, height, misaligned;
            RenderTarget::computeScaledSize(fb.width, rows, scale, width, height, misaligned);
            made = std::make_unique<RenderTarget>(fb.addressStart, Framebuffer::Type::Color, targets.multisampling, targets.usesHDR);
            made->setupColor(worker, width, height);
            made->setupColorFramebuffer(worker);
            made->resolutionScale = scale;
            made->downsampleMultiplier = factor;
            if (!execution) execution = std::make_unique<RenderWorkerExecution>(worker);
            copyPicture(worker, shaders, pipeline, from, *made);
            targets.targetMap[key] = std::move(made);
        }
    }

    // A live change of the sample count. update(true) makes RT64's shaders and targets for the new count
    // (Application::updateMultisampling), update(false) for the old one. False if the old count stays.
    // The next picture can read the last one again (the frame echo reads gScreenCopy), and a CPU field can write into
    // the shown picture before the next task (FramebufferManager::writeChanges skips a target without a texture). So
    // each color picture goes into a target of the same size and scale with the new count at once. Depth starts again,
    // as at a new scale. RT64 is idle (the menu holds the game at a controller read). mutex (workloadMutex) is held
    // around the work on the targets, but not around update, which waits for the present queue.
    // A smaller scale for the targets with the new count. screenScale is the new scale of the picture,
    // current the one that the targets have, and factor the supersampling factor of the new scale. The new targets get
    // the new count and the new scale in one step. The old ones stay until all new ones exist, so when there is no
    // copy pipeline, or a target or a copy cannot be made, the count, the scale and the targets stay as they were.
    // Three calls are outside that, and a failure in one still ends play, as before: the first resolveTarget of the old
    // pictures, update(true) (RT64's shaders for the new count), and update(false) on the way back to the old count.
    struct ScaleTo {
        hlslpp::float2 screenScale, current;
        uint32_t factor;
    };

    inline bool resampleTargets(RenderWorker *worker, const ShaderLibrary *shaders, const FramebufferManager &framebuffers,
                                RenderTargetManager &targets, std::mutex &mutex, const std::function<void(bool)> &update,
                                const ScaleTo *scaleTo = nullptr) {
        using Map = decltype(targets.targetMap);
        Map old;
        {
            // Resolve the old pictures while the shaders of the old count exist, then take the targets out, so that
            // update does not destroy them.
            std::lock_guard hold(mutex);
            {
                RenderWorkerExecution execution(worker);
                for (auto &[key, target] : targets.targetMap)
                    if (target && !target->isEmpty() && target->multisampling.sampleCount > 1)
                        target->resolveTarget(worker, shaders);
            }
            old = std::move(targets.targetMap);
            targets.targetMap.clear();
        }
        update(true); // A failure here is not a refusal: it ends play, as before.
        Map made;
        bool copied = false;
        {
            std::lock_guard hold(mutex);
            const ShaderRecord &pipeline = targets.multisampling.sampleCount > 1 ? shaders->textureCopyMS : shaders->textureCopy;
            if (pipeline.pipeline) {
                try {
                    // The copies end when execution goes away. Only then can the old targets go.
                    RenderWorkerExecution execution(worker);
                    for (const auto &[address, fb] : framebuffers.framebuffers) {
                        const uint64_t key = RenderTargetKey(fb.addressStart, fb.width, fb.siz, Framebuffer::Type::Color).hash();
                        const auto found = old.find(key);
                        if (found == old.end() || !found->second || found->second->isEmpty()) continue;
                        RenderTarget &from = *found->second;
                        uint32_t width = from.width, height = from.height, factor = from.downsampleMultiplier;
                        auto scale = from.resolutionScale;
                        if (scaleTo) {
                            // The smaller scale, with the scale steps of rescaleTargets. A target with less
                            // than the full scale of the current picture got half of it there (a tall one), and gets
                            // half of the new scale too, so the next picture's update keeps it.
                            const auto full = RenderTarget::computeFixedResolutionScale(
                                fb.width, targetScale(scaleTo->current, fb.addressStart, fb.width));
                            const bool tall = from.resolutionScale[1] < full[1];
                            const PairScale smaller = pairScale(scaleTo->screenScale, fb.addressStart, fb.width,
                                                                tall ? 1 : 0, 1, scaleTo->factor);
                            scale = smaller.scale;
                            factor = smaller.downsample;
                            const uint32_t rows = std::lround(from.height / float(from.resolutionScale.y));
                            uint32_t misaligned;
                            RenderTarget::computeScaledSize(fb.width, rows, scale, width, height, misaligned);
                        }
                        // made owns the target before the copy: if the copy throws, the list that holds a part of it
                        // still runs when execution goes away, and only then can the target go.
                        auto &to = made[key];
                        to = std::make_unique<RenderTarget>(fb.addressStart, Framebuffer::Type::Color, targets.multisampling, targets.usesHDR);
                        to->setupColor(worker, width, height);
                        to->setupColorFramebuffer(worker);
                        to->resolutionScale = scale;
                        to->downsampleMultiplier = factor;
                        copyPicture(worker, shaders, pipeline, from, *to);
                    }
                    copied = true;
                }
                catch (const std::exception &e) {
                    fprintf(stderr, "RT64 multisampling: a picture could not move to the new count: %s\n", e.what());
                }
            }
            if (copied) {
                targets.targetMap = std::move(made);
                return true;
            }
            made.clear();
        }
        // No copy pipeline, or a target or a copy could not be made: the old count and its targets stay.
        update(false);
        std::lock_guard hold(mutex);
        targets.targetMap = std::move(old);
        return false;
    }
}
