// Anti-aliasing for Conker in RT64 play (internal to the renderer). MIT license: see port/rt64/LICENSE.rt64.
#pragma once

#include "common/rt64_user_configuration.h"
#include "render/rt64_raster_shader.h"
#include "render/rt64_render_target.h"

namespace RT64::Conker {
    // RT64's choice for a sample count of the setting: 2, 4 or 8. Any other count is off.
    inline UserConfiguration::Antialiasing antialiasing(int samples) {
        switch (samples) {
        case 2: return UserConfiguration::Antialiasing::MSAA2X;
        case 4: return UserConfiguration::Antialiasing::MSAA4X;
        case 8: return UserConfiguration::Antialiasing::MSAA8X;
        default: return UserConfiguration::Antialiasing::None;
        }
    }

    // The sample counts that RT64 can draw on this card, as bits (2 for 2 samples, 4 for 4, 8 for 8). Application::setup
    // turns off a count that the color or the depth format lacks, or for which the card cannot place the samples (plume-stencil.patch,
    // getSampleCountsSupported). generateMultisamplingPattern draws one sample where the card can place none.
    inline unsigned sampleCounts(RenderDevice *device, bool hdr) {
        const unsigned formats = unsigned(device->getSampleCountsSupported(RenderTarget::colorBufferFormat(hdr)) &
                                          device->getSampleCountsSupported(RenderTarget::depthBufferFormat()));
        unsigned counts = 0;
        for (unsigned count : {2u, 4u, 8u}) {
            const auto pattern = RasterShader::generateMultisamplingPattern(count, device->getCapabilities().sampleLocations);
            if ((formats & count) && unsigned(pattern.sampleCount) == count) counts |= count;
        }
        return counts;
    }
}
