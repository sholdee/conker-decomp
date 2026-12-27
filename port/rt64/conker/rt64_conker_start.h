// The local GBI for Conker, ADR 0023 step 7.
#pragma once

#include "render/rt64_render_target.h"

namespace RT64::Conker {
    // The game does not draw every pixel of a picture. An undrawn pixel keeps the old
    // picture of its color slot. Keep a copy of the slot from before an original
    // picture draws, so that the samples of this picture start from the same pixels.
    class StartPicture {
        std::unique_ptr<RenderTexture> texture;
        uint32_t address = 0, width = 0, height = 0;
        RenderFormat format = RenderFormat::UNKNOWN;
        RenderSampleCounts samples = RenderSampleCount::COUNT_1;
        bool sample = false, pending = false;

    public:
        // Call before each picture. Without interpolation (paced) there is no copy.
        void begin(bool scratch, bool paced) {
            sample = scratch;
            pending = scratch ? address != 0 : paced;
            if (!scratch) address = 0;
        }

        // Call before each draw into a color target. Only the first one of a slot starts the picture.
        void copy(RenderWorker *worker, RenderTarget &target, uint32_t slot) {
            if (!pending || (slot != 0x100000 && slot != 0x200000)) return;
            pending = false;
            const bool same = texture && width == target.width && height == target.height &&
                              format == target.format && samples == target.multisampling.sampleCount;
            if (sample && (!same || address != slot)) return; // The sample keeps its black start.
            if (!same) {
                width = target.width;
                height = target.height;
                format = target.format;
                samples = target.multisampling.sampleCount;
                texture = worker->device->createTexture(
                    RenderTextureDesc::ColorTarget(width, height, format, target.multisampling));
                texture->setName("Conker Start Picture");
            }
            auto *from = sample ? texture.get() : target.texture.get();
            auto *to = sample ? target.texture.get() : texture.get();
            worker->commandList->barriers(RenderBarrierStage::COPY, {
                RenderTextureBarrier(from, RenderTextureLayout::COPY_SOURCE),
                RenderTextureBarrier(to, RenderTextureLayout::COPY_DEST)
            });
            worker->commandList->copyTexture(to, from);
            if (sample) target.markForResolve();
            else address = slot;
        }
    };
}
