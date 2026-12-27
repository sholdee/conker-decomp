// Stand-ins for the RT64 types that StartPicture uses, so that the test needs no GPU. Not RT64 source.
// A texture holds one number in place of its pixels.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <string>

#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

namespace RT64 {
    enum class RenderFormat { UNKNOWN, A, B };
    enum class RenderTextureLayout { UNKNOWN, COPY_SOURCE, COPY_DEST };
    enum class RenderBarrierStage { COPY };
    namespace RenderSampleCount { enum : unsigned { COUNT_1 = 1, COUNT_4 = 4 }; }
    using RenderSampleCounts = unsigned;
    struct RenderMultisampling { RenderSampleCounts sampleCount; };

    inline int liveTextures = 0, peakTextures = 0;

    struct RenderTextureDesc {
        uint32_t width, height;
        RenderFormat format;
        RenderSampleCounts samples;
        static RenderTextureDesc ColorTarget(uint32_t w, uint32_t h, RenderFormat f, RenderMultisampling m) {
            return {w, h, f, m.sampleCount};
        }
    };

    struct RenderTexture {
        RenderTextureDesc desc;
        int content;
        RenderTextureLayout layout = RenderTextureLayout::UNKNOWN;
        RenderTexture(const RenderTextureDesc &d, int c) : desc(d), content(c) {
            if (++liveTextures > peakTextures) peakTextures = liveTextures;
        }
        ~RenderTexture() { liveTextures--; }
        void setName(const std::string &) {}
    };

    struct RenderTextureBarrier {
        RenderTexture *texture;
        RenderTextureLayout layout;
        RenderTextureBarrier(RenderTexture *t, RenderTextureLayout l) : texture(t), layout(l) {}
    };

    struct CommandList {
        int copies = 0;
        void barriers(RenderBarrierStage, std::initializer_list<RenderTextureBarrier> list) {
            for (const auto &barrier : list) barrier.texture->layout = barrier.layout;
        }
        void copyTexture(RenderTexture *to, RenderTexture *from) {
            CHECK(to != from && to->desc.width == from->desc.width && to->desc.height == from->desc.height);
            CHECK(to->desc.format == from->desc.format && to->desc.samples == from->desc.samples);
            CHECK(to->layout == RenderTextureLayout::COPY_DEST && from->layout == RenderTextureLayout::COPY_SOURCE);
            to->content = from->content;
            copies++;
        }
    };

    struct Device {
        int created = 0;
        std::unique_ptr<RenderTexture> createTexture(const RenderTextureDesc &desc) {
            created++;
            return std::make_unique<RenderTexture>(desc, -1);
        }
    };

    struct RenderWorker {
        Device ownDevice, *device = &ownDevice;
        CommandList ownList, *commandList = &ownList;
    };

    struct RenderTarget {
        uint32_t width, height;
        RenderFormat format;
        RenderMultisampling multisampling;
        std::unique_ptr<RenderTexture> texture;
        bool resolve = false;
        RenderTarget(int content, uint32_t w = 8, uint32_t h = 6, RenderFormat f = RenderFormat::A, unsigned s = 1)
            : width(w), height(h), format(f), multisampling{s},
              texture(std::make_unique<RenderTexture>(RenderTextureDesc{w, h, f, s}, content)) {}
        void markForResolve() { resolve = true; }
    };
}
