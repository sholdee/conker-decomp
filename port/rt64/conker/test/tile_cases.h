// CPU cases for the textures that RT64 makes when the game samples an image it drew.
#pragma once
#include "../../wide_present.h"
#include "error_cases.h"
#include "common/rt64_tmem_decoder.h"
#include "hle/rt64_framebuffer_manager.h"
#include "hle/rt64_state.h"
#include "render/rt64_framebuffer_renderer.h"
#include "render/rt64_render_target_manager.h"
#include <set>
#include <stdexcept>

namespace RT64::Conker {
    inline void tileCheck(bool ok, const char *what) { if (!ok) throw std::runtime_error(what); }

    // The interpreter's manager hands out copies but never owns a texture.
    inline void probeTileReuse() {
        FramebufferManager m;
        int tasks = 0;
        auto next = [&] { m.clearUsedTileCopies(); tasks++; };
        auto task = [&] {
            std::set<uint64_t> ids;
            next();
            // One echo frame reads the screen in strips, and one shadow reads its map twice.
            for (int i = 0; i < 72; i++) ids.insert(m.findTileCopyId(292, 3));
            for (int i = 0; i < 2; i++) ids.insert(m.findTileCopyId(64, 64));
            tileCheck(ids.size() == 74, "two reads in one task share a tile copy");
            return ids;
        };
        const auto first = task();
        for (int i = 0; i < 300; i++) tileCheck(task() == first, "a later task does not reuse the tile copies");
        next();
        tileCheck(!first.count(m.findTileCopyId(128, 96)), "a tile copy of another size was reused");
        tileCheck(m.tileCopies.size() == 75, "the tile copies grow");

        // A copy that stays loaded in TMEM is not free in the next task.
        std::vector<FramebufferManager::RegionIterator> regions;
        next();
        const uint64_t loaded = m.findTileCopyId(64, 64);
        m.insertRegionsTMEM(0x400000, 0, 512, 511, false, false, &regions);
        auto load = [](auto &list, uint64_t id) {
            for (auto &r : list) {
                r->tileCopyId = id;
                r->fbTile.left = r->fbTile.top = 0;
                r->fbTile.right = r->fbTile.bottom = 64;
                r->fbTile.lineWidth = 64;
                r->fbTile.siz = G_IM_SIZ_8b;
                r->fbTile.fmt = G_IM_FMT_I;
            }
        };
        load(regions, loaded);
        for (int i = 0; i < 2; i++) {
            next();
            for (int j = 0; j < 2; j++)
                tileCheck(m.findTileCopyId(64, 64) != loaded, "a tile copy was reused while TMEM still holds it");
        }
        m.discardRegionsTMEM(0, 512, 511);
        next();
        bool freed = false;
        for (int j = 0; j < 3; j++) freed |= m.findTileCopyId(64, 64) == loaded;
        tileCheck(freed && m.tileCopies.size() == 76, "a tile copy stays in use after TMEM drops it");
        printf("tile copies: %zu after %d tasks\n", m.tileCopies.size(), tasks);

        // A load past the last word of TMEM leaves a rest that no later load clears. It must not hold its copy.
        FramebufferManager wrapped;
        for (int i = 0; i < 300; i++) {
            wrapped.clearUsedTileCopies();
            const uint64_t id = wrapped.findTileCopyId(64, 64);
            wrapped.discardRegionsTMEM(400, 200, 511);
            wrapped.insertRegionsTMEM(0x400000, 400, 200, 511, false, false, &regions);
            load(regions, id);
        }
        tileCheck(wrapped.tileCopies.size() == 2, "a region without a valid tile holds its copy");
    }

    // The setup returns before it needs a device if the textures are large enough.
    inline void probeTileScale() {
        struct Texture final : RenderTexture {
            std::unique_ptr<RenderTextureView> createTextureView(const RenderTextureViewDesc &) const override { return {}; }
            void setName(const std::string &) override {}
        };
        struct Attachment final : RenderFramebuffer {
            uint32_t getWidth() const override { return 0; }
            uint32_t getHeight() const override { return 0; }
        };
        const uint32_t large = RenderTarget::MaxDimension;
        struct Image { uint32_t address, width, height; uint8_t siz; bool wide; };
        for (WideAspect aspect : {WideAspect{292, 216}, wide_target(1920, 1200), wide_target(2560, 1440)}) {
            const float k = wide_scale(aspect);
            for (int m : {1, 3, 7, 10, 14}) {
                const hlslpp::float2 wide(wideScaleX(aspect, m, 1), float(m)), square{float(m), float(m)};
                // The shadow map stops at ShadowMaxScale (wide_present.h).
                const float shadowScale = std::min(float(m), ShadowMaxScale);
                const hlslpp::float2 shadow{shadowScale, shadowScale};
                for (Image image : {Image{0x100000, 292, 216, G_IM_SIZ_16b, true}, {0x200000, 292, 216, G_IM_SIZ_16b, true},
                                    {0x300000, 292, 216, G_IM_SIZ_16b, true}, {0x1000, 292, 216, G_IM_SIZ_16b, false},
                                    {LIVE_SHADOW, 64, 64, G_IM_SIZ_8b, false}, {0x410000, 292, 1, G_IM_SIZ_16b, false}}) {
                    // The result must not depend on the target that the draw goes to.
                    for (auto drawScale : {wide, square}) {
                        FramebufferManager manager;
                        RenderTargetManager targets;
                        auto &fb = manager.get(image.address, image.siz, image.width, image.height);
                        targets.get(RenderTargetKey(fb.addressStart, fb.width, fb.siz, Framebuffer::Type::Color)).width = large;
                        targets.get(RenderTargetKey(fb.addressStart, fb.width, fb.siz, Framebuffer::Type::Color)).height = large;
                        FramebufferTile tile{};
                        tile.address = image.address;
                        tile.left = image.width / 2;
                        tile.right = image.width;
                        tile.top = 0;
                        tile.bottom = image.height;
                        const uint64_t id = manager.findTileCopyId(tile.right - tile.left, image.height);
                        auto &copy = manager.tileCopies[id];
                        copy.texture = std::make_unique<Texture>();
                        copy.framebuffer = std::make_unique<Attachment>();
                        copy.textureWidth = copy.textureHeight = large;
                        // getTargetsFromPair and the copy must agree on the scale of this image.
                        const auto target = targetScale(wide, image.address, image.width);
                        const hlslpp::float2 own = image.address == LIVE_SHADOW ? shadow : image.wide ? wide : square;
                        tileCheck(all(target == own), "a target has the scale of another image");
                        auto expected = RenderTarget::computeFixedResolutionScale(image.width, target);
                        // The original path keeps the caller's scale, but the shadow map keeps its own (it stops at 7x).
                        if (k == 1.0f && image.address != LIVE_SHADOW) expected = drawScale;
                        manager.conkerScale = copyScale(wide, k);
                        manager.setupOperations(reinterpret_cast<RenderWorker *>(&manager), {manager.makeTileCopyTMEM(id, tile)},
                                                drawScale, targets, nullptr);
                        tileCheck(copy.usedWidth == std::lround(float(expected.x) * (tile.right - tile.left)) &&
                                  copy.left == std::lround(float(expected.x) * tile.left) &&
                                  copy.usedHeight == uint32_t(float(own[1])) * image.height, "a tile copy has the scale of another target");
                        // The shadow map is square at the play scale up to 7x, so 64 x 64 at 1x and 448 x 448 above 7x.
                        tileCheck(image.address != LIVE_SHADOW || copy.usedHeight == 64u * uint32_t(std::min(m, 7)),
                                  "the shadow map does not have the play scale up to 7x");
                        // The copy ends at the right edge of its own target.
                        uint32_t width, height, misaligned;
                        RenderTarget::computeScaledSize(image.width, image.height, expected, width, height, misaligned);
                        tileCheck(std::abs(int(copy.left + copy.usedWidth) - int(width)) <= 1, "a tile copy misses the edge of its target");
                    }
                }
            }
        }
        printf("tile copy scales match their targets\n");
    }

    // A combiner can name a tile that the game gave no line. The draw must then sample black,
    // not the texture that happens to have slot 0.
    inline void probeTileWithoutLine(State &state) {
        // The texture cache and the renderer need a device. These calls use only the map, the upload
        // queue and its locks, which are valid when all bytes are zero.
        struct Free { void operator()(void *p) const { free(p); } };
        const std::unique_ptr<void, Free> cacheBytes(calloc(1, sizeof(TextureCache))), rendererBytes(calloc(1, sizeof(FramebufferRenderer)));
        auto *cache = static_cast<TextureCache *>(cacheBytes.get());
        auto *renderer = static_cast<FramebufferRenderer *>(rendererBytes.get());
        auto *map = new (&cache->textureMap) TextureMap;
        auto *const before = state.ext.textureCache;
        state.ext.textureCache = cache;
        auto add = [&](uint64_t hash, uint64_t frame) {
            auto *texture = new Texture();
            texture->width = texture->height = 2;
            map->add(hash, frame, texture);
        };
        add(1, 0); // any texture of the game has slot 0
        auto *const configBefore = state.ext.emulatorConfig;
        EmulatorConfiguration config;
        config.framebuffer.renderToRAM = false; // as in the game: a use then gives the texture a new age stamp
        state.ext.emulatorConfig = &config;

        auto &work = state.ext.workloadQueue->workloads[state.ext.workloadQueue->writeCursor];
        auto &pair = work.fbPairs[work.currentFramebufferPairIndex()];
        const uint64_t frameBefore = work.submissionFrame;
        state.flush();
        auto &rdp = *state.rdp;
        // The mip combiner and the modes of the game's shadow silhouette: texel 1 replaces texel 0.
        rdp.setCombine(0x151492fffc26a080ULL);
        rdp.setOtherMode(0xef182c3f, 0x07c24000);
        rdp.setTile(0, G_IM_FMT_I, G_IM_SIZ_8b, 4, 0, 0, G_TX_CLAMP, G_TX_CLAMP, 5, 5, 0, 0);
        rdp.setTileSize(0, 2, 2, 126, 126);
        rdp.setTile(1, G_IM_FMT_I, G_IM_SIZ_16b, 0, 0, 0, G_TX_CLAMP, G_TX_CLAMP, 0, 0, 0, 0);
        rdp.setTileSize(1, 2, 2, 62, 62);
        for (int picture = 0; picture < 2; picture++) {
            work.submissionFrame = 100 + picture;
            rdp.drawRect(0, 0, 252, 252, 0, 0, 1024, 1024, false, {});
            state.flush();
            const auto &projection = pair.projections[pair.projectionCount - 1];
            const auto &call = projection.gameCalls[projection.gameCallCount - 1].callDesc;
            auto &tiles = work.drawData.callTiles;
            tileCheck(call.tileCount >= 2 && tiles[call.tileIndex].valid && !tiles[call.tileIndex + 1].valid, "tile 1 has a line");
            uint32_t loads = uint32_t(work.drawData.loadOperations.size()), tile = call.tileIndex;
            state.fullSyncFramebufferPairTiles(work, pair, loads, tile);
            for (auto &u : cache->uploadQueue) {
                add(u.hash, u.creationFrame);
                if (u.hash != tiles[call.tileIndex + 1].tmemHashOrID) continue;
                tileCheck(u.decodeTMEM, "the black texture is not decoded");
                std::vector<uint32_t> pixels;
                TMEMDecoder::decodeToRGBA32(u.bytesTMEM.data(), u.loadTile, u.width, u.height, u.tlut, pixels);
                for (uint32_t pixel : pixels) tileCheck(!pixel, "a tile without a line is not black");
                tileCheck(u.loadTile.line && pixels.size() == 4, "the black texture divides by its line");
            }
            const size_t uploads = cache->uploadQueue.size();
            cache->uploadQueue.clear();
            // Without a new stamp at each use, the cache can remove the texture in the picture that needs it.
            const auto black = map->hashMap.find(tiles[call.tileIndex + 1].tmemHashOrID);
            const bool fresh = black != map->hashMap.end() && map->listIterators[black->second]->second == work.submissionFrame;
            std::vector<interop::GPUTile> gpu(call.tileCount);
            renderer->createGPUTiles(&tiles[call.tileIndex], call.tileCount, gpu.data(), &state.framebufferManager, cache, 0);
            tileCheck(gpu[1].textureIndex && map->hashes[gpu[1].textureIndex] == tiles[call.tileIndex + 1].tmemHashOrID,
                      "a tile without a line samples slot 0");
            tileCheck(uploads == (picture ? 0 : 2), "the black texture is loaded for each draw");
            tileCheck(fresh, "the black texture keeps an old age stamp");
        }
        work.submissionFrame = frameBefore;
        state.ext.emulatorConfig = configBefore;
        map->~TextureMap();
        state.ext.textureCache = before;
        puts("a tile without a line samples black");
    }

    // The port leaves the reader of a texture pack that is one file out. RT64 must refuse such a
    // pack, also behind a folder, and keep the replacements that it has. file is any file that exists.
    inline void probeOneFilePack(const char *file) {
        // A real cache on the fake card of error_cases.h. It lives until the process ends, because its upload thread
        // sets uploadThreadRunning late: a destructor right after the constructor can wait for that thread forever.
        struct Card {
            FakeDevice device;
            RenderWorker worker{&device, "test", RenderCommandListType::DIRECT};
            TextureCache cache{&worker, &worker, 0, nullptr};
        };
        TextureCache &cache = (new Card)->cache;
        auto &present = cache.textureMap.replacementMap.replacementDirectories;
        present.emplace_back("present");
        const std::filesystem::path folder = std::filesystem::absolute(file).parent_path();
        const ReplacementDirectory good(folder), bad(file);
        for (const auto &packs : {std::vector<ReplacementDirectory>{bad}, std::vector<ReplacementDirectory>{good, bad}}) {
            tileCheck(!cache.loadReplacementDirectories(packs), "a texture pack that is one file is not refused");
            tileCheck(present.size() == 1 && present[0].dirOrZipPath == "present", "a refused pack clears the replacements");
        }
        puts("a texture pack that is one file is refused");
    }
}
