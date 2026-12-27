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

    // The depth delta code of a primitive depth (SetPrimDepth, as RDP::setPrimDepth stores it: dz / 65535). The RDP's
    // encoder ORs the indices of all set bits, also for a dz that is no power of two.
    inline uint32_t primitiveDeltaCode(float normalizedDelta) {
        const uint32_t dz = uint32_t(normalizedDelta * 65535.0f + 0.5f);
        return (uint32_t((dz & 0xff00) != 0) << 3) | (uint32_t((dz & 0xf0f0) != 0) << 2) |
               (uint32_t((dz & 0xcccc) != 0) << 1) | uint32_t((dz & 0xaaaa) != 0);
    }

    // The byte that a draw writes to the stencil with its depth. The renderer sets it for each draw and no shader
    // writes it: NVIDIA's drivers do not have VK_EXT_shader_stencil_export. A decal with the primitive depth keeps its
    // twin tag (the high half) too.
    inline uint32_t stencilByte(const interop::OtherMode &mode, uint32_t primitiveCode, uint32_t faceByte) {
        return mode.zSource() == G_ZS_PRIM ? (primitiveCode | (faceByte & 0xf0u)) : faceByte;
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
