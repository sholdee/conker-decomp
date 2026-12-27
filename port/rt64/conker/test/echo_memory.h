// CPU cases for the frame echo and the red views when the card has no memory. Each allocation of an in-between picture
// fails once, on the fake Vulkan of error_cases.h. Play must go on without these pictures, and nothing may be left over.
// A picture has the echo, the tint (Red) or both.
#pragma once
#include "conker/rt64_conker_echo.h"
#include "error_cases.h"

namespace RT64::Conker {
    struct EchoProbe {
        // In place of record, which needs shaders: the copy of this game picture is on the card.
        static void saved(EchoPictures &echo) {
            if (echo.work == EchoPictures::Save) echo.history.saved();
            echo.work = EchoPictures::Nothing;
        }
    };

    // The two shaders that the present thread uses before it shows a picture: the resolve and the filter of supersampling.
    struct EchoShaders {
        ShaderLibrary library{false, false}; // RT64's own resolve, which makes more objects than the one of the card.

        explicit EchoShaders(RenderDevice &device) {
            const uint32_t code[1] = {};
            const auto shader = device.createShader(code, sizeof(code), "main", RenderShaderFormat::SPIRV);
            RenderPipelineLayoutBuilder layout;
            BoxFilterDescriptorSet filter;
            layout.begin();
            layout.addPushConstant(0, 0, 6 * sizeof(int32_t), RenderShaderStageFlag::COMPUTE);
            layout.addDescriptorSet(filter);
            layout.end();
            library.boxFilter.pipelineLayout = layout.create(&device);
            library.boxFilter.pipeline = device.createComputePipeline(
                RenderComputePipelineDesc(library.boxFilter.pipelineLayout.get(), shader.get(), 8, 8, 1));
            TextureCopyDescriptorSet copy;
            layout.begin();
            layout.addPushConstant(0, 0, sizeof(interop::TextureCopyCB), RenderShaderStageFlag::PIXEL);
            layout.addDescriptorSet(copy);
            layout.end();
            library.textureResolve.pipelineLayout = layout.create(&device);
            RenderGraphicsPipelineDesc desc;
            desc.pipelineLayout = library.textureResolve.pipelineLayout.get();
            desc.vertexShader = desc.pixelShader = shader.get();
            desc.renderTargetFormat[0] = RenderTarget::colorBufferFormat(false);
            desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
            desc.renderTargetCount = 1;
            library.textureResolve.pipeline = device.createGraphicsPipeline(desc);
        }
    };

    struct EchoMemory {
        enum Kind { World, Echo, Red, Both, Pause };
        static constexpr uint32_t Depth = 0x300000;
        static constexpr float Pixels = 3;

        RenderWorker &worker;
        const ShaderLibrary &shaders;
        const float aspect;
        const uint32_t factor; // supersampling
        const hlslpp::float2 screen;
        FramebufferManager framebuffers, scratchFramebuffers;
        RenderTargetManager targets, scratchTargets;
        RenderFramebufferManager cache;
        std::unique_ptr<RenderTarget> dummyDepth;
        EchoPictures echo;
        uint32_t rows = EchoHeight; // the rows that the draws cover
        bool decals = false; // the scene has draws that copy the depth image first
        bool shadow = false; // the scene reads the shadow map, after the strips of an echo
        bool late = false; // the ordinary pictures are drawn, but too late to be shown
        uint32_t slot = 2 * FEEDBACK_SLOTS; // the screen of the last picture. The game draws into both in turn.

        static void require(bool ok, const std::string &text) {
            if (!ok) throw std::runtime_error("echo memory: " + text);
        }

        static RenderTargetKey key(uint32_t address) {
            return RenderTargetKey(address, EchoWidth, G_IM_SIZ_16b, Framebuffer::Type::Color);
        }

        hlslpp::float2 scale() const { return RenderTarget::computeFixedResolutionScale(EchoWidth, screen); }

        void target(FramebufferManager &fbs, RenderTargetManager &manager, uint32_t address) {
            auto &fb = fbs.get(address, G_IM_SIZ_16b, EchoWidth, EchoHeight);
            fb.lastWriteType = Framebuffer::Type::Color;
            uint32_t width, height, misaligned;
            RenderTarget::computeScaledSize(EchoWidth, EchoHeight, scale(), width, height, misaligned);
            RenderTarget &made = manager.get(key(address));
            made.setupColor(&worker, width, height);
            made.resolutionScale = scale();
        }

        EchoMemory(RenderWorker &worker, const EchoShaders &shaders, float aspect, uint32_t samples = 1, uint32_t factor = 1)
            : worker(worker), shaders(shaders.library), aspect(aspect), factor(factor), screen(Pixels * aspect, Pixels), cache(worker.device) {
            for (auto *manager : {&targets, &scratchTargets}) {
                manager->setMultisampling(RenderMultisampling(samples));
                manager->setUsesHDR(false);
            }
            target(framebuffers, targets, FEEDBACK_COPY);
            scratchFramebuffers.conkerScale = copyScale(screen, aspect);
        }

        RenderTarget &shown() { return scratchTargets.get(key(slot)); }

        RenderTarget &shadowMap() {
            return scratchTargets.get(RenderTargetKey(LIVE_SHADOW, 64, G_IM_SIZ_8b, Framebuffer::Type::Color));
        }

        // The shadow map of an ordinary picture. From here on, each picture reads it.
        void makeShadow() {
            shadow = true;
            auto &fb = scratchFramebuffers.get(LIVE_SHADOW, G_IM_SIZ_8b, 64, 64);
            fb.lastWriteType = Framebuffer::Type::Color;
            const auto size = targetScale(screen, LIVE_SHADOW, 64);
            shadowMap().setupColor(&worker, uint32_t(64 * float(size.x)), uint32_t(64 * float(size.y)));
        }

        // As WorkloadQueue does it for a new resolution. The dummy depth image stays.
        void newResolution() {
            cache.destroyAll();
            scratchTargets.destroyAll();
            scratchFramebuffers.destroyAllTileCopies();
        }

        // The dummy depth image of RT64, at least this large. The game picture of the same task makes it before.
        void makeDummy(uint32_t width, uint32_t height) {
            if (!dummyDepth) dummyDepth = std::make_unique<RenderTarget>(0, Framebuffer::Type::Depth, scratchTargets.multisampling, false);
            if (dummyDepth->resize(&worker, width, height)) cache.destroyAllWithRenderTarget(dummyDepth.get());
        }

        // After a failure, no target and no framebuffer may be half made: RT64 would use it as it is.
        void whole() {
            for (const auto &[hash, target] : scratchTargets.targetMap)
                require(!target || !target->isEmpty() || !target->width, "a half-made target");
            for (const auto &[hash, storage] : cache.storageMap)
                require(storage.colorDepthWrite && storage.colorWriteDepthRead, "a half-made framebuffer");
        }

        // The objects of now, without the few that belong to the screen and stay: its resolve objects, the dummy depth image
        // and the framebuffers with it. The source for the strips belongs to the effect, so it must be gone.
        std::map<std::string, int> settled() {
            for (const auto &[hash, target] : scratchTargets.targetMap)
                require(!target || target->addressForName == LIVE_SHADOW || !target->textureCopyDescSet, "the effect keeps a source");
            for (uint32_t address : {uint32_t(FEEDBACK_SLOTS), uint32_t(2 * FEEDBACK_SLOTS)}) {
                scratchTargets.get(key(address)).textureResolveDescSet.reset();
                scratchTargets.get(key(address)).resolveFramebuffer.reset();
            }
            if (dummyDepth) cache.destroyAllWithRenderTarget(dummyDepth.get());
            dummyDepth.reset();
            return alive.now();
        }

        static void read(FramebufferPair &pair, uint32_t address, uint32_t first) {
            for (uint32_t row = 0; row < EchoHeight; row += 4) {
                FramebufferOperation op{};
                op.type = FramebufferOperation::Type::CreateTileCopy;
                op.createTileCopy.address = address;
                op.createTileCopy.id = first + row / 4;
                op.createTileCopy.fbTile = {};
                op.createTileCopy.fbTile.top = row;
                op.createTileCopy.fbTile.right = EchoWidth;
                op.createTileCopy.fbTile.bottom = row + 4;
                pair.startFbOperations.push_back(op);
            }
        }

        // The pairs as RT64 makes them: the clear of the depth image, the scene with the echo in it, then what is drawn after
        // a screen read, without depth. The first pair of an image clears it.
        void fill(Workload &work, Kind kind) const {
            work.fbPairs.resize(3);
            work.fbPairCount = kind == World ? 2 : 3;
            work.conkerPaced = true;
            for (uint32_t f = 0; f < 3; f++) {
                auto &pair = work.fbPairs[f];
                pair.reset();
                pair.colorImage.address = f ? slot : Depth;
                pair.colorImage.width = EchoWidth;
                pair.colorImage.siz = G_IM_SIZ_16b;
                pair.colorImage.formatChanged = f < 2;
                pair.depthImage.address = Depth;
                pair.depthImage.formatChanged = false;
                pair.fastPaths.clearDepthOnly = f == 0;
                pair.depthRead = pair.depthWrite = f == 1;
                pair.drawColorRect = FixedRect(0, 0, EchoWidth << 2, rows << 2);
            }
            if (decals) {
                auto &scene = work.fbPairs[1];
                scene.projectionCount = 1;
                scene.projections.resize(1);
                scene.projections[0].type = Projection::Type::Perspective;
                scene.projections[0].gameCallCount = 1;
                scene.projections[0].gameCalls.resize(1);
                auto &mode = scene.projections[0].gameCalls[0].shaderDesc.otherMode;
                mode.H = 0;
                mode.L = ZMODE_DEC | Z_CMP | Z_UPD;
            }
            if (kind == Echo || kind == Both) read(work.fbPairs[1], FEEDBACK_COPY, 1);
            if (shadow) { // The number of the read follows from the reads before it.
                FramebufferOperation op{};
                op.type = FramebufferOperation::Type::CreateTileCopy;
                op.createTileCopy.address = LIVE_SHADOW;
                op.createTileCopy.id = work.fbPairs[1].startFbOperations.size() + 1;
                op.createTileCopy.fbTile = {};
                op.createTileCopy.fbTile.right = op.createTileCopy.fbTile.bottom = 64;
                work.fbPairs[1].startFbOperations.push_back(op);
            }
            if (kind == Red || kind == Both) read(work.fbPairs[2], slot, 1001);
            if (kind == Pause) read(work.fbPairs[2], 3 * FEEDBACK_SLOTS - slot, 1001);
        }

        // The game picture of an echo also saves the screen for the next one. The in-between picture does not (takeFeedback).
        void save(Workload &work) const {
            const uint32_t f = work.fbPairCount++;
            if (work.fbPairs.size() <= f) work.fbPairs.resize(f + 1);
            auto &pair = work.fbPairs[f];
            pair.reset();
            pair.colorImage.address = FEEDBACK_COPY;
            pair.colorImage.width = EchoWidth;
            pair.colorImage.siz = G_IM_SIZ_16b;
            pair.drawColorRect = FixedRect(0, 0, EchoWidth << 2, EchoHeight << 2);
            read(pair, slot, 2001);
        }

        // What threadRenderFrame makes for a picture: targets, operations and framebuffers. Then the recording, with RT64's
        // own clears and depth copy.
        void draw(const Workload &work) {
            struct Drawn { RenderFramebufferKey key; RenderTarget *color, *depth; };
            std::unordered_set<RenderTarget *> resized;
            std::vector<Drawn> drawn;
            for (uint32_t f = 0; f < work.fbPairCount; f++) {
                const auto &pair = work.fbPairs[f];
                const bool only = pair.fastPaths.clearDepthOnly;
                Drawn d{};
                d.key.modifierKey = UINT32_MAX;
                uint32_t width, height, misaligned;
                RenderTarget::computeScaledSize(EchoWidth, rows, scale(), width, height, misaligned);
                if (only || pair.depthRead) {
                    d.key.depthTargetKey = RenderTargetKey(Depth, EchoWidth, G_IM_SIZ_16b, Framebuffer::Type::Depth);
                    d.depth = &scratchTargets.get(d.key.depthTargetKey);
                    width = std::max(width, d.depth->width);
                    height = std::max(height, d.depth->height);
                }
                if (!only) {
                    auto &fb = scratchFramebuffers.get(pair.colorImage.address, G_IM_SIZ_16b, EchoWidth, rows);
                    fb.lastWriteType = Framebuffer::Type::Color;
                    d.key.colorTargetKey = key(pair.colorImage.address);
                    d.color = &scratchTargets.get(d.key.colorTargetKey);
                    d.color->downsampleMultiplier = factor;
                    width = std::max(width, d.color->width);
                    height = std::max(height, d.color->height);
                    if (d.color->resize(&worker, width, height)) resized.insert(d.color);
                }
                if (!d.depth) {
                    makeDummy(width, height);
                    d.depth = dummyDepth.get();
                }
                else if (d.depth->resize(&worker, width, height)) resized.insert(d.depth);
                scratchFramebuffers.setupOperations(&worker, pair.startFbOperations, scale(), scratchTargets, &resized);
                drawn.push_back(d);
            }
            for (const Drawn &d : drawn)
                if (d.color && d.depth->resize(&worker, d.color->width, d.color->height)) resized.insert(d.depth);
            for (auto *target : resized) cache.destroyAllWithRenderTarget(target);
            for (const Drawn &d : drawn) {
                const auto &storage = cache.get(d.key, d.color, d.depth);
                require((!d.color || storage.colorTargetRevision == d.color->textureRevision) &&
                        storage.depthTargetRevision == d.depth->textureRevision, "a framebuffer of an old target");
            }
            worker.commandList->begin();
            for (uint32_t f = 0; f < work.fbPairCount; f++) {
                const auto &pair = work.fbPairs[f];
                if (pair.colorImage.formatChanged && drawn[f].color) drawn[f].color->clearColorTarget(&worker);
                if (pair.colorImage.formatChanged && !drawn[f].color) drawn[f].depth->clearDepthTarget(&worker);
                if (f == 1 && decals) drawn[f].depth->copyDepthForDecal(&worker);
            }
            worker.commandList->end();
        }

        // What the present thread does with the screen before the draw into the window.
        void show() {
            shown().markForResolve();
            worker.commandList->begin();
            if (factor > 1) shown().downsampleTarget(&worker, &shaders);
            else shown().resolveTarget(&worker, &shaders);
            worker.commandList->end();
        }

        // What the recording makes at its first screen read: createTileCopyRecord and resolveTarget.
        void requireSource(uint32_t address) {
            const RenderTarget &source = scratchTargets.get(key(address));
            require(source.textureCopyDescSet != nullptr, "RT64 makes the source later");
            require(!source.usesResolve() || (source.textureResolveDescSet && source.resolveFramebuffer), "RT64 makes the resolve later");
        }

        bool begin(const Workload &work, bool scratch) {
            return echo.begin(&worker, work, scratch, screen, aspect, framebuffers, targets, scratchFramebuffers, scratchTargets,
                              {cache, dummyDepth.get()});
        }

        bool held = false; // the last picture was not drawn, and nothing was made for it

        // One game picture and one in-between picture. True if the in-between picture can be drawn.
        bool picture(Kind kind) {
            Workload game, between;
            slot = 3 * FEEDBACK_SLOTS - slot;
            fill(game, kind);
            if (kind == Echo || kind == Both) save(game);
            fill(between, kind);
            require(begin(game, false), "a game picture is refused");
            EchoProbe::saved(echo);
            if (kind != World) {
                const Fault later = fault;
                fault = {};
                makeDummy(shown().width, shown().height);
                fault = later;
            }
            const uint64_t start = creations;
            const bool drawn = begin(between, true);
            require(drawn != echo.refused, "a picture that is not drawn is shown");
            held = !drawn && creations == start;
            if (!drawn) return false;
            // RT64's own work for the picture is after the fallback. It must find all that a picture with an effect needs.
            const Fault planted = fault;
            if (kind != World) fault = {};
            const auto before = alive.now();
            const uint64_t made = creations;
            draw(between);
            if (kind != World || !late) show();
            require(kind == World || (creations == made && alive.now() == before), "RT64 allocates after the fallback");
            if (kind == Echo || kind == Both) requireSource(FEEDBACK_COPY);
            if (kind == Red || kind == Both) requireSource(slot);
            fault = planted;
            return true;
        }

        // Ordinary pictures on both screens.
        bool ordinary() {
            const bool first = picture(World);
            return picture(World) && first;
        }
    };

    inline void probeEchoMemory() {
        using namespace plume;
        FakeDevice device;
        RenderWorker worker(&device, "echo", RenderCommandListType::DIRECT);
        const EchoShaders shaders(device);
        unsigned cases = 0;
        const Quiet quiet;
        for (auto [aspect, samples, factor] : {std::tuple{1.0f, 1u, 1u}, {1.3333334f, 1u, 1u}, {1.3333334f, 4u, 1u}, {1.3333334f, 1u, 4u}}) {
            for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
                for (const char *call : {"vkCreateImage", "vkCreateImageView", "vkCreateRenderPass", "vkCreateFramebuffer",
                         "vkCreateDescriptorSetLayout", "vkCreateDescriptorPool", "vkAllocateDescriptorSets"}) {
                    for (VkResult result : {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_DEVICE_LOST}) {
                        for (unsigned later = 0;; later++) {
                            const std::string title = std::string(call) + " " + std::to_string(result) + ", call " +
                                std::to_string(later + 1) + ", samples " + std::to_string(samples) + ", factor " + std::to_string(factor) + ", kind " + std::to_string(kind) + ": ";
                            const auto nothing = alive.now();
                            bool hit = false;
                            {
                                EchoMemory play(worker, shaders, aspect, samples, factor);
                                EchoMemory::require(play.ordinary(), title + "no picture before the effect");
                                const auto before = play.settled();
                                fault = {call, result, 0, later};
                                std::string reason;
                                bool drawn = false;
                                try { drawn = play.picture(kind); }
                                catch (const std::runtime_error &e) { reason = e.what(); }
                                hit = fault.hits;
                                fault = {};
                                const bool lost = hit && result == VK_ERROR_DEVICE_LOST;
                                EchoMemory::require(lost ? reason.find("device was lost (") != std::string::npos : reason.empty(),
                                                    title + (reason.empty() ? "play goes on" : reason));
                                EchoMemory::require(drawn != hit, title + "wrong picture");
                                if (hit && !lost) {
                                    play.whole();
                                    EchoMemory::require(play.settled() == before, title + "a failed picture leaves an object");
                                    // The memory is free again, but only the next effect tries it.
                                    EchoMemory::require(!play.picture(kind), title + "the effect goes on");
                                    EchoMemory::require(play.settled() == before, title + "a held effect takes memory");
                                    EchoMemory::require(play.ordinary(), title + "the end of the effect holds");
                                    EchoMemory::require(play.picture(kind), title + "the next effect holds");
                                }
                                cases++;
                            }
                            EchoMemory::require(alive.now() == nothing, title + "an object is left at the end");
                            if (!hit) break;
                        }
                    }
                }
            }
        }
        // The strips of an echo move the number of the later read of the shadow map, so its copy is new too.
        for (uint32_t samples : {1u, 4u}) {
            for (float aspect : {1.0f, 1.3333334f}) {
                for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
                    for (const char *call : {"vkCreateImage", "vkCreateImageView", "vkCreateFramebuffer", "vkCreateDescriptorPool"}) {
                        for (unsigned later = 0;; later++) {
                            EchoMemory play(worker, shaders, aspect, samples);
                            play.makeShadow();
                            EchoMemory::require(play.ordinary(), "shadow: no picture before the effect");
                            fault = {call, VK_ERROR_OUT_OF_DEVICE_MEMORY, 0, later};
                            const bool drawn = play.picture(kind), hit = fault.hits;
                            fault = {};
                            EchoMemory::require(drawn != hit, "shadow: wrong picture");
                            EchoMemory::require(play.ordinary() && play.picture(kind), "shadow: the next effect holds");
                            cases++;
                            if (!hit) break;
                        }
                    }
                }
            }
        }
        // The shadow map has no target, for example after a new resolution. Only RT64 can load it, so the effect holds, and
        // the target stays empty for that.
        for (float aspect : {1.0f, 1.3333334f}) {
            for (auto kind : {EchoMemory::Echo, EchoMemory::Red}) {
                EchoMemory play(worker, shaders, aspect, 1);
                play.makeShadow();
                EchoMemory::require(play.ordinary(), "no shadow map: no picture before the effect");
                RenderTarget &map = play.shadowMap();
                map.releaseTextures();
                map.width = map.height = 0;
                EchoMemory::require(!play.picture(kind) && map.isEmpty() && !map.width, "no shadow map: the effect draws");
                cases++;
            }
        }
        // Without an error: the end of an effect gives all memory back, also when a pause comes next. The strips stay
        // during the effect, so its second in-between picture makes nothing.
        for (uint32_t samples : {1u, 4u}) {
            for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
                for (auto next : {EchoMemory::World, EchoMemory::Pause}) {
                    EchoMemory play(worker, shaders, 1.3333334f, samples);
                    EchoMemory::require(play.ordinary(), "end: no picture before the effect");
                    const auto before = play.settled();
                    EchoMemory::require(play.picture(kind) && play.picture(kind), "end: no picture in the effect");
                    fault = {"vkCreateImage", VK_ERROR_OUT_OF_DEVICE_MEMORY, 0, 0};
                    const bool drawn = play.picture(kind);
                    const unsigned made = fault.hits;
                    fault = {};
                    EchoMemory::require(drawn && !made, "end: each picture makes its strips again");
                    Workload after;
                    play.fill(after, next);
                    EchoMemory::require(play.begin(after, false), "end: the next picture is refused");
                    EchoMemory::require(play.settled() == before, "end: the effect keeps memory");
                }
            }
        }
        // An effect draws only on targets that ordinary in-between pictures used at this size, on both screens. Else all of its
        // pictures hold and make nothing. It goes on after ordinary pictures.
        for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
            EchoMemory play(worker, shaders, 1.3333334f);
            auto holds = [&](const std::string &text) {
                for (int n = 0; n < 4; n++) EchoMemory::require(!play.picture(kind) && play.held, "new target: " + text);
                EchoMemory::require(play.ordinary(), "new target: no ordinary picture, " + text);
                for (int n = 0; n < 4; n++)
                    EchoMemory::require(play.picture(kind), "new target: the effect holds after an ordinary picture, " + text);
            };
            holds("the first picture of all");
            play.newResolution();
            holds("a new resolution");
            RenderTarget &shown = play.shown(), &depth = play.scratchTargets.get(
                RenderTargetKey(EchoMemory::Depth, EchoWidth, G_IM_SIZ_16b, Framebuffer::Type::Depth));
            const uint32_t width = shown.width, height = shown.height;
            // Only the size is wrong: the objects for the clears are there.
            for (const auto &small : std::vector<std::vector<RenderTarget *>>{{&shown}, {&depth}, {&shown, &depth}}) {
                for (RenderTarget *target : small) {
                    target->releaseTextures();
                    target->width = target->height = 0;
                    target->resize(&worker, width, height - 1);
                    if (target == &shown) target->setupColorFramebuffer(&worker);
                    else target->setupDepthFramebuffer(&worker);
                }
                holds("a small target");
                EchoMemory::require(shown.height == height && depth.height == height, "new target: it stays small");
            }
            // RT64 makes the screen as large as its depth image.
            depth.resize(&worker, width, height + 1);
            play.cache.destroyAllWithRenderTarget(&depth);
            depth.setupDepthFramebuffer(&worker);
            holds("a larger depth image");
            EchoMemory::require(shown.height == height + 1, "new target: the screen stays smaller than its depth image");
            for (RenderTarget *undrawn : {&shown, &depth}) {
                undrawn->textureFramebuffer.reset();
                holds("nothing cleared it yet");
            }
            depth.dummyTexture.reset();
            holds("no second image for the clear of the depth");
            play.decals = true;
            holds("no depth copy yet");
            // The next picture of the effect needs less, but the effect does not start in the middle.
            depth.decalDepthCopy.reset();
            EchoMemory::require(!play.picture(kind) && play.held, "new target: no depth copy");
            play.decals = false;
            holds("a later picture without the depth copy");
            // Another effect that follows at once can be ready.
            depth.decalDepthCopy.reset();
            play.decals = true;
            EchoMemory::require(!play.picture(kind) && play.held, "new target: no depth copy before another effect");
            play.decals = false;
            const auto other = kind == EchoMemory::Red ? EchoMemory::Echo : EchoMemory::Red;
            for (int n = 0; n < 4; n++) EchoMemory::require(play.picture(other), "new target: another effect holds");
            for (int n = 0; n < 4; n++) EchoMemory::require(play.picture(kind), "new target: the first effect holds later");
            // Only one screen is ready: the in-between picture on the other one was too late. Without the check of both, the
            // effect draws on each second picture.
            play.newResolution();
            EchoMemory::require(play.picture(EchoMemory::World), "new target: no ordinary picture on one screen");
            play.slot = 3 * FEEDBACK_SLOTS - play.slot;
            holds("only one screen is ready");
            // The reads cover the whole screen, also when the draws of the pictures cover less.
            play.newResolution();
            play.rows = 180;
            EchoMemory::require(play.ordinary(), "new target: no ordinary picture with fewer rows");
            EchoMemory::require(kind == EchoMemory::Echo || (!play.picture(kind) && play.held), "new target: the reads need more rows");
        }
        // Supersampling: an ordinary picture was drawn, but too late to be shown. The smaller copy of its screen is not there.
        for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
            for (int shown : {0, 1}) {
                EchoMemory play(worker, shaders, 1.3333334f, 1, 4);
                play.late = true;
                EchoMemory::require(play.picture(EchoMemory::World), "late: no picture before the effect");
                play.late = !shown;
                EchoMemory::require(play.picture(EchoMemory::World), "late: no picture before the effect");
                play.late = false;
                for (int n = 0; n < 4; n++) EchoMemory::require(!play.picture(kind) && play.held, "late: the effect draws");
                EchoMemory::require(play.ordinary(), "late: the end of the effect holds");
                for (int n = 0; n < 4; n++) EchoMemory::require(play.picture(kind), "late: the effect holds");
                // A smaller copy without its filter, or of another factor, is not ready.
                play.shown().filterDescSet.reset();
                EchoMemory::require(!play.picture(kind) && play.held && play.ordinary(), "late: no filter");
                play.shown().downsampledTextureMultiplier = 2;
                EchoMemory::require(!play.picture(kind) && play.held && play.ordinary(), "late: another factor");
                EchoMemory::require(play.picture(kind), "late: the effect holds at the end");
            }
        }
        // From 4x to 1x supersampling: RT64 keeps its large dummy depth image, but the screen gets the small size.
        for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
            EchoMemory play(worker, shaders, 1.3333334f);
            EchoMemory::require(play.ordinary(), "smaller: no picture before the effect");
            const uint32_t width = play.shown().width, height = play.shown().height;
            play.makeDummy(4 * width, 4 * height);
            play.newResolution();
            EchoMemory::require(!play.picture(kind) && play.held, "smaller: a picture on a new target");
            EchoMemory::require(play.ordinary() && play.picture(kind), "smaller: no picture in the effect");
            EchoMemory::require(play.shown().width == width && play.shown().height == height && play.dummyDepth->width == 4 * width,
                                "smaller: the screen gets the old size again");
        }
        // A texture pack in a red view: the limit counts at the next game picture, before the pack takes the memory.
        {
            EchoMemory play(worker, shaders, 1.3333334f);
            EchoMemory::require(play.ordinary(), "pack: no picture before the effect");
            const auto before = play.settled();
            EchoMemory::require(play.picture(EchoMemory::Red), "pack: no picture in the effect");
            play.echo.limit(101, 100);
            Workload game;
            play.fill(game, EchoMemory::Red);
            EchoMemory::require(play.begin(game, false) && play.settled() == before, "pack: the strips stay");
        }
        // The limit: above it, the effect takes no memory and holds. It counts for the next effect, and a new limit in the
        // middle of an effect stops it. The exact need, and no limit, let it go on.
        for (auto kind : {EchoMemory::Echo, EchoMemory::Red, EchoMemory::Both}) {
            EchoMemory play(worker, shaders, 1.3333334f);
            auto picture = [&](EchoMemory::Kind next, bool drawn, const char *text) {
                EchoMemory::require((next == EchoMemory::World ? play.ordinary() : play.picture(next)) == drawn, std::string("limit: ") + text);
            };
            picture(EchoMemory::World, true, "no picture before the effect");
            const auto before = play.settled();
            auto same = [&](const char *text) { EchoMemory::require(play.settled() == before, std::string("limit: ") + text); };
            play.echo.limit(101, 100);
            Workload game;
            play.fill(game, kind);
            EchoMemory::require(play.begin(game, false), "limit: a game picture is refused");
            same("a game picture makes a copy");
            picture(kind, false, "the effect goes on");
            same("the first held picture takes memory");
            play.echo.limit(100, 100);
            picture(kind, false, "the same effect goes on");
            same("a held effect takes memory");
            picture(EchoMemory::World, true, "the end of the effect holds");
            picture(kind, true, "the exact need holds");
            play.echo.limit(101, 100);
            picture(kind, false, "a new limit in an effect does nothing");
            same("a stopped effect keeps memory");
            picture(EchoMemory::World, true, "the end of the stopped effect holds");
            play.echo.limit(101, -1);
            picture(kind, true, "no limit holds");
        }
        printf("echo memory passed (%u)\n", cases);
    }
}
