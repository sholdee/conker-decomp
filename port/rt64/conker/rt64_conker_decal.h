// The code byte of each face from the Conker interpreter (rt64_conker_screen.h) to the raster shader: the depth
// delta code in the low half, the decal twin tag in the high half. The framebuffer renderer passes the
// bytes of a draw call to the shader (rasterParams.rawDeltaCode) only when this says so. Otherwise the shader gets
// 0 for every face of the call.
#pragma once

#include "shared/rt64_other_mode.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace RT64::Conker {
    // A face that writes depth from its pixels writes its byte to the stencil. A decal face needs its tag in the
    // shader whatever its depth source: with the primitive depth the shader takes the depth delta from the
    // primitive depth instead of the low half.
    inline bool facesCarryCodes(const interop::OtherMode &mode) {
        const bool testsDecal = mode.zCmp() && mode.zMode() == ZMODE_DEC;
        return (mode.zUpd() && mode.zSource() != G_ZS_PRIM) || testsDecal;
    }

    // The decal faces, since the start, that kept the console's test alone because all 15 twin tags were taken by
    // bases under their own (rt64_conker_screen.h).
    inline std::atomic<unsigned> &twinTagsUsedUp() {
        static std::atomic<unsigned> count{0};
        return count;
    }

    // The code bytes of a draw call's faces, from its first face, or null when the call passes none. A call that ends
    // past the codes passes none: rectangles share the raw position stream, but they get codes only when a later raw
    // triangle pads them. Bytes past the end would give the call a random tag, also at 1x.
    inline const uint8_t *faceCodes(const interop::OtherMode &mode, const std::vector<uint8_t> &codes, size_t firstFace,
                                    size_t faceCount) {
        if (!faceCount || !facesCarryCodes(mode) || firstFace + faceCount > codes.size()) return nullptr;
        return codes.data() + firstFace;
    }
}
