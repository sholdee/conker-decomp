// The inputs of ConkerEchoPS.hlsl. MIT license, see port/rt64/LICENSE.rt64.
#pragma once

#include "render/rt64_descriptor_sets.h"

namespace RT64::Conker {
    struct EchoMixCB {
        float olderScale[2], newerScale[2]; // pixels of the saved copy for each pixel of the target
        float weight;                       // 0 is the older copy, 1 the newer one
    };

    struct EchoMixSet : RenderDescriptorSetBase {
        uint32_t gOlder, gNewer;

        EchoMixSet(RenderDevice *device = nullptr) {
            builder.begin();
            gOlder = builder.addTexture(1);
            gNewer = builder.addTexture(2);
            builder.end();
            if (device != nullptr) create(device);
        }
    };
}
