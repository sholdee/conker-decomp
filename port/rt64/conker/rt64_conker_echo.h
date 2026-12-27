// The local GBI for Conker, ADR 0023: the in-between pictures of the frame echo.
#pragma once

#include <array>
#include <atomic>
#include <cstdio>
#include <memory>
#include <unordered_set>

#include "hle/rt64_framebuffer_manager.h"
#include "hle/rt64_workload.h"
#include "render/rt64_shader_library.h"
#include "wide_present.h"
#include "rt64_conker_rescale.h"
#include "rt64_conker_echo_history.h"
#include "rt64_conker_echo_set.h"

namespace RT64::Conker {
    constexpr uint32_t EchoWidth = 292, EchoHeight = 216;

    // A framebuffer manager without the task that wrote the copy: the private one of a walk, or the one of the in-between
    // pictures. Without the entry, the echo reads the empty memory of the walk, and the picture is too dark.
    inline void knowEchoCopy(FramebufferManager &framebuffers) {
        auto &fb = framebuffers.get(FEEDBACK_COPY, G_IM_SIZ_16b, EchoWidth, EchoHeight);
        fb.lastWriteType = Framebuffer::Type::Color;
        fb.lastWriteFmt = G_IM_FMT_RGBA;
        fb.clearChanged();
    }

    // Holds the screen copies of the last two game pictures on the card, and gives an in-between picture the mix of them
    // as its own copy. Only the thread that draws uses it, except refused. The copies are resolved and have the size
    // after supersampling: the picture shrinks by that factor at the end anyway, so the mean of its pixels stays the same.
    class EchoPictures {
    public:
        // What RT64's draw thread keeps beside the targets: the Vulkan framebuffers, and the depth image of pairs without depth.
        struct Draws {
            RenderFramebufferManager &cache;
            RenderTarget *dummyDepth;
        };

    private:
        friend struct EchoProbe; // test/echo_memory.h
        struct Saved {
            std::unique_ptr<RenderTexture> texture;
            std::unique_ptr<BoxFilterDescriptorSet> set;
            uint32_t width = 0, height = 0;
            RenderFormat format = RenderFormat::UNKNOWN;
            float scale[2] = {}; // pixels for one N64 pixel
        };
        std::array<Saved, 2> saved;
        std::unique_ptr<EchoMixSet> mixSet;
        EchoHistory history;
        enum { Nothing, Save, Mix } work = Nothing;
        RenderTarget *target = nullptr; // the source of a save, or the destination of a mix
        float weight = 1;
        bool failed = false; // no memory, or not ready: hold until this effect ends
        int kind = 0; // of the last picture, kindOf
        bool strips = false; // an in-between picture of this effect made strips
        std::atomic<int64_t> needMiB{0}, mayMiB{-1}; // limit

        static RenderTargetKey key(uint32_t address = FEEDBACK_COPY) {
            return RenderTargetKey(address, EchoWidth, G_IM_SIZ_16b, Framebuffer::Type::Color);
        }

        static bool isSlot(uint32_t address) { return address == FEEDBACK_SLOTS || address == 2 * FEEDBACK_SLOTS; }

        // The slot of the next picture, or the same address for any other image: the game draws into both slots in turn.
        static uint32_t nextSlot(uint32_t address) { return isSlot(address) ? 3 * FEEDBACK_SLOTS - address : address; }

        // Calls body(pair, operation) for each read of an image, in the order of threadRenderFrame.
        template<class Body> static void eachTile(const Workload &workload, Body body) {
            for (uint32_t f = 0; f < workload.fbPairCount; f++) {
                const FramebufferPair &pair = workload.fbPairs[f];
                for (const auto *operations : {&pair.startFbOperations, &pair.endFbOperations})
                    for (const auto &op : *operations)
                        if (op.type == FramebufferOperation::Type::CreateTileCopy) body(pair, op);
            }
        }

        // The same for each read of the screen copy, and for each read of a finished screen.
        template<class Body> static void eachRead(const Workload &workload, Body body) {
            eachTile(workload, [&](const FramebufferPair &pair, const FramebufferOperation &op) {
                if (op.createTileCopy.address == FEEDBACK_COPY || isSlot(op.createTileCopy.address)) body(pair, op);
            });
        }

        static bool readsCopy(const Workload &workload) {
            bool found = false;
            eachRead(workload, [&](const FramebufferPair &, const FramebufferOperation &op) {
                found |= op.createTileCopy.address == FEEDBACK_COPY;
            });
            return found;
        }

        static bool readsScreen(const Workload &workload) {
            bool found = false;
            eachRead(workload, [&](const FramebufferPair &, const FramebufferOperation &) { found = true; });
            return found;
        }

        // The tint reads the image that it draws. The picture of a pause reads the other one, and it always holds.
        static bool readsOwn(const Workload &workload) {
            bool found = false;
            eachRead(workload, [&](const FramebufferPair &pair, const FramebufferOperation &op) {
                found |= op.createTileCopy.address == pair.colorImage.address;
            });
            return found;
        }

        static bool drawsSlot(const Workload &workload) {
            for (uint32_t f = 0; f < workload.fbPairCount; f++) {
                if (isSlot(workload.fbPairs[f].colorImage.address)) return true;
            }
            return false;
        }

        // The kind of effect of a picture: 0 for none, 1 for the echo, 2 for the tint, 3 for both. The save of the screen
        // for the next echo does not count: only a game picture has it, and its in-between pictures are of the same kind.
        static int kindOf(const Workload &workload) {
            int kind = 0;
            eachRead(workload, [&](const FramebufferPair &pair, const FramebufferOperation &op) {
                if (pair.colorImage.address == FEEDBACK_COPY) return;
                kind |= op.createTileCopy.address == FEEDBACK_COPY ? 1 : 2;
            });
            return kind;
        }

        // The end of the effect: give the card memory back. No list that uses it still runs, because each picture waits
        // for its own. The present thread can look the target up, so the target stays, without a texture.
        void release(FramebufferManager &scratchFramebuffers, RenderTargetManager &scratchTargets) {
            history.clear();
            failed = false;
            if (!saved[0].texture && !saved[1].texture && !strips) return;
            drop(scratchFramebuffers, scratchTargets);
        }

        void drop(FramebufferManager &scratchFramebuffers, RenderTargetManager &scratchTargets) {
            dropCopies(scratchTargets);
            for (uint32_t slot : {uint32_t(FEEDBACK_SLOTS), uint32_t(2 * FEEDBACK_SLOTS)}) {
                const auto found = scratchTargets.targetMap.find(key(slot).hash());
                if (found != scratchTargets.targetMap.end() && found->second) found->second->textureCopyDescSet.reset();
            }
            scratchFramebuffers.destroyAllTileCopies();
            strips = false;
        }

        void dropCopies(RenderTargetManager &scratchTargets) {
            saved = {};
            mixSet.reset();
            const auto found = scratchTargets.targetMap.find(key().hash());
            if (found != scratchTargets.targetMap.end() && found->second) empty(*found->second);
        }

        static void empty(RenderTarget &t) {
            t.releaseTextures();
            t.width = t.height = 0;
        }

        // Call in a catch block. Any other error than a failed allocation ends play, as everywhere else.
        void fail(const std::exception &e, FramebufferManager &framebuffers, RenderTargetManager &targets) {
            // plume already wrote the failed call to the log, and one line is enough.
            if (!outOfMemory(e)) throw;
            stop(framebuffers, targets);
        }

        void stop(FramebufferManager &framebuffers, RenderTargetManager &targets) {
            history.clear();
            drop(framebuffers, targets);
            failed = true;
        }

        bool tooLarge() const {
            const int64_t may = mayMiB;
            return may >= 0 && needMiB > may;
        }

        static hlslpp::float2 readScale(const FramebufferPair &pair, const FramebufferOperation &op, hlslpp::float2 screenScale,
                                        hlslpp::float2 wide) {
            if (wide.x > 0.0f)
                return RenderTarget::computeFixedResolutionScale(EchoWidth, targetScale(wide, op.createTileCopy.address, EchoWidth));
            const hlslpp::float2 scale = targetScale(screenScale, pair.colorImage.address, pair.colorImage.width);
            if (pair.colorImage.width == 0) return scale;
            return hlslpp::max(scale, RenderTarget::computeFixedResolutionScale(pair.colorImage.width, scale));
        }

        static RenderTarget *find(RenderTargetManager &targets, const RenderTargetKey &key) {
            const auto found = targets.targetMap.find(key.hash());
            return found != targets.targetMap.end() && found->second && !found->second->isEmpty() ? found->second.get() : nullptr;
        }

        // Where a pair draws, as getTargetsFromPair of threadRenderFrame finds it. A pair without depth uses the dummy image.
        struct Place {
            RenderFramebufferKey key;
            RenderTarget *color = nullptr, *depth = nullptr;
            bool drawsColor = false, hasDepth = false;
        };

        // next: the place of the same pair in the next picture.
        static Place placeOf(const FramebufferPair &pair, RenderTargetManager &targets, RenderTarget *dummy, bool next = false) {
            auto image = pair.colorImage;
            if (next) image.address = nextSlot(image.address);
            Place place;
            place.drawsColor = !pair.fastPaths.clearDepthOnly;
            place.hasDepth = pair.depthRead || pair.depthWrite || !place.drawsColor;
            place.key.modifierKey = UINT32_MAX; // the scratch pictures
            if (place.drawsColor) {
                place.key.colorTargetKey = RenderTargetKey(image.address, image.width, image.siz, Framebuffer::Type::Color);
                place.color = find(targets, place.key.colorTargetKey);
            }
            if (place.hasDepth) {
                place.key.depthTargetKey = RenderTargetKey(place.drawsColor ? pair.depthImage.address : image.address, image.width,
                                                           G_IM_SIZ_16b, Framebuffer::Type::Depth);
                place.depth = find(targets, place.key.depthTargetKey);
            }
            else if (dummy && !dummy->isEmpty()) place.depth = dummy;
            return place;
        }

        // The draws that copy the depth image first (submitRasterScene).
        static bool copiesDepth(const FramebufferPair &pair) {
            for (uint32_t p = 0; p < pair.projectionCount; p++) {
                const Projection &projection = pair.projections[p];
                for (uint32_t c = 0; c < projection.gameCallCount; c++) {
                    const auto &mode = projection.gameCalls[c].shaderDesc.otherMode;
                    if (mode.zMode() == ZMODE_DEC && mode.cycleType() != G_CYC_COPY && mode.zUpd() &&
                        (mode.zCmp() || projection.type == Projection::Type::Rectangle)) return true;
                }
            }
            return false;
        }

        // RT64 draws an image with this many rows at half the scale.
        static uint32_t tallRows(const Workload &workload) { return workload.viFbSize[1] > 0 ? workload.viFbSize[1] * 3 / 2 : 360; }

        // With supersampling, the present thread makes the smaller copy of a screen and the set of its filter, and only for a
        // picture that is not too late.
        static bool shownBefore(const RenderTarget &screen) {
            return screen.downsampleMultiplier <= 1 ||
                (screen.downsampledTexture && screen.downsampledTextureMultiplier == screen.downsampleMultiplier && screen.filterDescSet);
        }

        // True if ordinary in-between pictures already drew on each target of this one, at this size, and were shown. They
        // then made all that RT64 makes for a new target, also during the recording and in the present thread: the target,
        // the objects of its clear, the depth copy and the smaller copy. After a new resolution nothing is there, and an
        // effect must not be the first to make it, because a failure there ends play. Both color slots must be ready.
        // With only one, each second picture of the effect would hold.
        static bool usedBefore(const Workload &workload, hlslpp::float2 screenScale, float aspect, RenderTargetManager &targets,
                               RenderTarget *dummy) {
            return usedBefore(workload, screenScale, aspect, targets, dummy, false) &&
                   usedBefore(workload, screenScale, aspect, targets, dummy, true);
        }

        static bool usedBefore(const Workload &workload, hlslpp::float2 screenScale, float aspect, RenderTargetManager &targets,
                               RenderTarget *dummy, bool next) {
            const uint32_t tall = tallRows(workload);
            uint32_t width, height, misaligned;
            auto holds = [&](const RenderTarget &target) { return target.width >= width && target.height >= height; };
            for (uint32_t f = 0; f < workload.fbPairCount; f++) {
                const FramebufferPair &pair = workload.fbPairs[f];
                if (pair.drawColorRect.isEmpty()) continue;
                const Place place = placeOf(pair, targets, dummy, next);
                if (!place.depth || (place.drawsColor && !place.color)) return false;
                const uint32_t rows = pair.drawColorRect.bottom(true);
                const auto scale = pairScale(screenScale, pair.colorImage.address, pair.colorImage.width, rows, tall, 1).scale;
                RenderTarget::computeScaledSize(pair.colorImage.width, rows, scale, width, height, misaligned);
                // RT64 gives color and depth the same size, but the dummy image can stay larger.
                if (place.color) {
                    if (place.hasDepth) width = std::max(width, place.depth->width), height = std::max(height, place.depth->height);
                    if (!holds(*place.color)) return false;
                    width = place.color->width;
                    height = place.color->height;
                }
                if (!holds(*place.depth)) return false;
                if (place.color && isSlot(pair.colorImage.address) && !shownBefore(*place.color)) return false;
                if (place.color && pair.colorImage.formatChanged && !place.color->textureFramebuffer) return false;
                const bool clearsDepth = place.color ? pair.depthImage.formatChanged : pair.colorImage.formatChanged;
                if (place.hasDepth && clearsDepth && !(place.depth->textureFramebuffer && place.depth->dummyTexture)) return false;
                if (place.hasDepth && !place.depth->decalDepthCopy && copiesDepth(pair)) return false;
            }
            bool ready = true;
            const hlslpp::float2 wide = copyScale(screenScale, aspect);
            eachRead(workload, [&](const FramebufferPair &pair, const FramebufferOperation &op) {
                if (!isSlot(op.createTileCopy.address)) return;
                RenderTarget::computeScaledSize(EchoWidth, EchoHeight, readScale(pair, op, screenScale, wide), width, height, misaligned);
                const RenderTarget *screen = find(targets, key(next ? nextSlot(op.createTileCopy.address) : op.createTileCopy.address));
                ready &= screen && holds(*screen);
            });
            return ready;
        }

        // The Vulkan framebuffers of the pairs. Ordinary pictures made most of them, but the draws after a screen read are a
        // pair of their own, often without depth. A tint and the present thread also resolve the screen.
        static void makeFramebuffers(RenderWorker *worker, const Workload &workload, RenderTargetManager &targets, Draws draws) {
            for (uint32_t f = 0; f < workload.fbPairCount; f++) {
                if (workload.fbPairs[f].drawColorRect.isEmpty()) continue;
                const Place place = placeOf(workload.fbPairs[f], targets, draws.dummyDepth);
                if (place.color && isSlot(workload.fbPairs[f].colorImage.address)) makeResolve(worker, *place.color);
                try { draws.cache.get(place.key, place.color, place.depth); }
                catch (...) { // no half-made entry
                    draws.cache.storageMap.erase(place.key.hash());
                    throw;
                }
            }
        }

        // The strips of the screen that an in-between picture reads, and their sources. RT64 makes them after the start of
        // the picture, and a failure there ends play. So let it make them here. An effect also moves the numbers of the
        // later reads, for example of the shadow map, so this is for each read of an image. False: the target of a source is
        // missing or too small. RT64 must make it itself, because it then also loads the image.
        bool makeStrips(RenderWorker *worker, const Workload &workload, FramebufferManager &framebuffers, RenderTargetManager &targets,
                        hlslpp::float2 screenScale, float aspect) {
            const uint32_t tall = tallRows(workload);
            strips = true;
            const hlslpp::float2 wide = framebuffers.conkerScale = copyScale(screenScale, aspect);
            std::unordered_set<RenderTarget *> resized; // stays empty
            bool ready = true;
            eachTile(workload, [&](const FramebufferPair &pair, const FramebufferOperation &op) {
                const auto &image = pair.colorImage;
                const hlslpp::float2 scale = pair.drawColorRect.isEmpty() ? targetScale(screenScale, image.address, image.width) :
                    pairScale(screenScale, image.address, image.width, pair.drawColorRect.bottom(true), tall, 1).scale;
                const Framebuffer *source = framebuffers.find(op.createTileCopy.address);
                if (!source) return; // RT64 leaves this read out
                hlslpp::float2 own = scale; // as in createTileCopySetup
                if (wide.x > 0.0f)
                    own = RenderTarget::computeFixedResolutionScale(source->width, targetScale(wide, source->addressStart, source->width));
                else if (source->addressStart == LIVE_SHADOW) own = targetScale(scale, source->addressStart, source->width);
                uint32_t width, height, misaligned;
                RenderTarget::computeScaledSize(source->width, source->height, own, width, height, misaligned);
                auto holds = [&](Framebuffer::Type type) {
                    RenderTarget *target = find(targets, RenderTargetKey(source->addressStart, source->width, source->siz, type));
                    return target && target->width >= width && target->height >= height ? target : nullptr;
                };
                RenderTarget *target = holds(Framebuffer::Type::Color);
                if (!target || (source->everUsedAsDepth && !holds(Framebuffer::Type::Depth))) {
                    ready = false;
                    return;
                }
                framebuffers.createTileCopySetup(worker, op, scale, targets, &resized);
                makeResolve(worker, *target);
                makeSource(worker, *target);
            });
            return ready;
        }

        // The source of the copy into the strips. RT64 makes it while it records the picture.
        static void makeSource(RenderWorker *worker, RenderTarget &target) {
            if (target.textureCopyDescSet) return;
            auto set = std::make_unique<TextureCopyDescriptorSet>(worker->device);
            set->setTexture(set->gInput, target.getResolvedTexture(), RenderTextureLayout::SHADER_READ, target.getResolvedTextureView());
            target.textureCopyDescSet = std::move(set);
        }

        // With multisampling, RT64 resolves the screen before the copy into the strips, or before it is shown. It makes these
        // two at the first time.
        static void makeResolve(RenderWorker *worker, RenderTarget &target) {
            if (!target.usesResolve() || (target.textureResolveDescSet && target.resolveFramebuffer)) return;
            auto set = std::make_unique<TextureCopyDescriptorSet>(worker->device);
            set->setTexture(set->gInput, target.texture.get(), RenderTextureLayout::SHADER_READ, target.textureView.get());
            target.setupResolveFramebuffer(worker);
            if (!target.textureResolveDescSet) target.textureResolveDescSet = std::move(set);
        }

    public:
        // The in-between picture that was drawn last has no source for the echo and must not be shown. The present
        // thread reads it after that picture's workload ends.
        std::atomic<bool> refused{false};

        // What play needs with the in-between pictures of these effects, and what it may use (-1: no limit), in MiB. If
        // that is not enough, the effects hold. Any thread can call it: a change counts from the next picture.
        void limit(int64_t need, int64_t may) {
            needMiB = need;
            mayMiB = may;
        }

        // Call before each picture, before its targets are set up. False: this in-between picture cannot be drawn.
        // Without interpolation (conkerPaced) this changes nothing. screenScale and aspect are those of the workload.
        bool begin(RenderWorker *worker, const Workload &workload, bool scratch, hlslpp::float2 screenScale, float aspect,
                   const FramebufferManager &framebuffers, RenderTargetManager &targets,
                   FramebufferManager &scratchFramebuffers, RenderTargetManager &scratchTargets, Draws draws) {
            work = Nothing;
            // Another effect that follows at once tries again.
            if (const int now = kindOf(workload); now != kind) {
                kind = now;
                failed = false;
            }
            if (scratch) return beginMix(worker, workload, screenScale, aspect, targets, scratchFramebuffers, scratchTargets, draws);
            if (!workload.conkerPaced) {
                release(scratchFramebuffers, scratchTargets);
                return true;
            }
            if (!drawsSlot(workload) || (failed && readsScreen(workload))) return true;
            const auto found = targets.targetMap.find(key().hash());
            // A red view needs no copy. Its strips stay for its next in-between picture.
            if (!readsCopy(workload) && readsOwn(workload) && !tooLarge()) {
                history.clear();
                dropCopies(scratchTargets);
                return true;
            }
            if (!readsCopy(workload) || !framebuffers.find(FEEDBACK_COPY) || found == targets.targetMap.end() ||
                !found->second || found->second->isEmpty() || tooLarge()) {
                release(scratchFramebuffers, scratchTargets);
                return true;
            }
            target = found->second.get();
            Saved &to = saved[history.next()];
            const uint32_t factor = std::max(target->downsampleMultiplier, 1u);
            const uint32_t width = (target->width + factor - 1) / factor, height = (target->height + factor - 1) / factor;
            try {
                if (!to.texture || to.width != width || to.height != height || to.format != target->format) {
                    to = {};
                    to.texture = worker->device->createTexture(RenderTextureDesc::Texture2D(width, height, 1, target->format,
                        RenderTextureFlag::STORAGE | RenderTextureFlag::UNORDERED_ACCESS));
                    to.texture->setName("Conker Echo Copy");
                    to.set = std::make_unique<BoxFilterDescriptorSet>(worker->device);
                    to.width = width;
                    to.height = height;
                    to.format = target->format;
                }
            }
            catch (const std::exception &e) {
                fail(e, scratchFramebuffers, scratchTargets);
                return true;
            }
            to.scale[0] = float(target->resolutionScale.x) / factor;
            to.scale[1] = float(target->resolutionScale.y) / factor;
            work = Save;
            return true;
        }

        // Call at the start of the picture's command list, before each other read of the copy.
        void record(RenderWorker *worker, const ShaderLibrary *shaders) {
            if (work == Save) recordSave(worker, shaders);
            else if (work == Mix) recordMix(worker, shaders);
            work = Nothing;
        }

    private:
        bool beginMix(RenderWorker *worker, const Workload &workload, hlslpp::float2 screenScale, float aspect,
                      RenderTargetManager &targets, FramebufferManager &scratchFramebuffers, RenderTargetManager &scratchTargets,
                      Draws draws) {
            refused = false;
            if (!readsScreen(workload)) return true;
            if (!failed && tooLarge()) {
                fprintf(stderr, "RT64 frame echo: no in-between pictures until the effect ends: with them, play needs about %lld MiB, "
                        "but it may use %lld MiB\n", (long long)needMiB, (long long)mayMiB);
                stop(scratchFramebuffers, scratchTargets);
            }
            if (failed) {
                refused = true;
                return false;
            }
            // A picture can have the echo, the tint or both (a hit in a match with several players). One preparation for all.
            const bool mixes = readsCopy(workload);
            const auto found = targets.targetMap.find(key().hash());
            // Not ready: hold until this effect ends, so that the motion is even. The next picture can need less.
            const bool ready = usedBefore(workload, screenScale, aspect, scratchTargets, draws.dummyDepth);
            if (!ready) stop(scratchFramebuffers, scratchTargets);
            if (!ready || (mixes && (!history.count || found == targets.targetMap.end() || !found->second || found->second->isEmpty()))) {
                refused = true;
                return false;
            }
            try {
                if (mixes) {
                    makeCopy(worker, *found->second, scratchTargets);
                    knowEchoCopy(scratchFramebuffers);
                }
                if (!makeStrips(worker, workload, scratchFramebuffers, scratchTargets, screenScale, aspect)) {
                    stop(scratchFramebuffers, scratchTargets);
                    refused = true;
                    return false;
                }
                makeFramebuffers(worker, workload, scratchTargets, draws);
            }
            catch (const std::exception &e) {
                fail(e, scratchFramebuffers, scratchTargets);
                refused = true;
                return false;
            }
            if (!mixes) return true;
            weight = workload.conkerTick.weight;
            work = Mix;
            return true;
        }

        // The place of the mix: the copy of the in-between pictures, as large as the one of the game pictures.
        void makeCopy(RenderWorker *worker, const RenderTarget &live, RenderTargetManager &scratchTargets) {
            auto &place = scratchTargets.targetMap[key().hash()];
            // One sample is enough: no triangle is drawn into it.
            if (!place || place->multisampling.sampleCount != 1 || place->usesHDR != live.usesHDR)
                place = std::make_unique<RenderTarget>(FEEDBACK_COPY, Framebuffer::Type::Color, RenderMultisampling(), live.usesHDR);
            if (place->width != live.width || place->height != live.height || place->isEmpty()) {
                empty(*place);
                place->setupColor(worker, live.width, live.height);
            }
            place->setupColorFramebuffer(worker);
            if (!mixSet) mixSet = std::make_unique<EchoMixSet>(worker->device);
            place->resolutionScale = live.resolutionScale;
            place->downsampleMultiplier = live.downsampleMultiplier;
            target = place.get();
        }

        void recordSave(RenderWorker *worker, const ShaderLibrary *shaders) {
            struct { int32_t resolution[2], scale[2], misalignment[2]; } box{};
            Saved &to = saved[history.next()];
            const int32_t factor = int32_t(std::max(target->downsampleMultiplier, 1u));
            box.resolution[0] = int32_t(target->width);
            box.resolution[1] = int32_t(target->height);
            box.scale[0] = box.scale[1] = factor;
            target->resolveTarget(worker, shaders);
            to.set->setTexture(to.set->gInput, target->getResolvedTexture(), RenderTextureLayout::SHADER_READ);
            to.set->setTexture(to.set->gOutput, to.texture.get(), RenderTextureLayout::GENERAL);
            auto &list = *worker->commandList;
            list.barriers(RenderBarrierStage::COMPUTE, {
                RenderTextureBarrier(target->getResolvedTexture(), RenderTextureLayout::SHADER_READ),
                RenderTextureBarrier(to.texture.get(), RenderTextureLayout::GENERAL)
            });
            list.setPipeline(shaders->boxFilter.pipeline.get());
            list.setComputePipelineLayout(shaders->boxFilter.pipelineLayout.get());
            list.setComputePushConstants(0, &box);
            list.setComputeDescriptorSet(to.set->get(), 0);
            list.dispatch((to.width + 7) / 8, (to.height + 7) / 8, 1);
            history.saved();
        }

        void recordMix(RenderWorker *worker, const ShaderLibrary *shaders) {
            const auto mix = history.mix(weight);
            const Saved &older = saved[mix.older], &newer = saved[mix.newer];
            EchoMixCB push{};
            for (int k = 0; k < 2; k++) {
                const float scale = float(target->resolutionScale[k]);
                push.olderScale[k] = older.scale[k] / scale;
                push.newerScale[k] = newer.scale[k] / scale;
            }
            push.weight = mix.weight;
            mixSet->setTexture(mixSet->gOlder, older.texture.get(), RenderTextureLayout::SHADER_READ);
            mixSet->setTexture(mixSet->gNewer, newer.texture.get(), RenderTextureLayout::SHADER_READ);
            auto &list = *worker->commandList;
            list.barriers(RenderBarrierStage::GRAPHICS, {
                RenderTextureBarrier(newer.texture.get(), RenderTextureLayout::SHADER_READ),
                RenderTextureBarrier(target->texture.get(), RenderTextureLayout::COLOR_WRITE)
            });
            if (&older != &newer)
                list.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(older.texture.get(), RenderTextureLayout::SHADER_READ));
            list.setFramebuffer(target->textureFramebuffer.get());
            list.setPipeline(shaders->conkerEcho.pipeline.get());
            list.setGraphicsPipelineLayout(shaders->conkerEcho.pipelineLayout.get());
            list.setVertexBuffers(0, nullptr, 0, nullptr);
            list.setViewports(RenderViewport(0.0f, 0.0f, float(target->width), float(target->height)));
            list.setScissors(RenderRect(0, 0, target->width, target->height));
            list.setGraphicsDescriptorSet(mixSet->get(), 0);
            list.setGraphicsPushConstants(0, &push);
            list.drawInstanced(3, 1, 0, 0);
            list.barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(target->texture.get(), RenderTextureLayout::SHADER_READ));
        }
    };
}
