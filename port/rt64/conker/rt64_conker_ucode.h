//
// RT64: local changes for Conker. MIT license: see port/rt64/LICENSE.rt64.
//

// The vertex rules of Conker's Rare builds of F3DEX2 (docs/formats/gfx-ucode.md, rules 1 to 8), for
// the Conker GBI. The unit computes the screen position, shade colour and generated texture
// coordinates in fixed point. It has no RT64 dependency, so a test can
// build it alone (port/rt64/conker/test).
//
// The reference is the game's own microcode. port/rt64/conker/test/test_ucode.ts runs builds 0, 1, 4 and
// 5 in an RSP interpreter (viewer/wasm/rsp) and compares every slot. Most fixed-point steps come from the software core
// (port/src/picture/geometry.c). Rule 7 (the BS builds 1 and 5) is not in the software core: its steps here were
// matched to the microcode.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace RT64::Conker {
    // How a record is stored in the memory that the GBI reads.
    // Port: the native port's typed data. Halfwords and words are in host order at their N64 offsets.
    //   Bytes are at their N64 offsets.
    // Console: the N64's big-endian bytes, as a captured RDRAM holds them.
    enum class Layout : uint8_t {
        Port,
        Console
    };

    // gUcodeRomTable indices (docs/formats/gfx-ucode.md, "The eight microcodes"). The builds with near
    // clipping (2, 3, 6 and 7) light as the build two below them.
    enum : uint32_t {
        BuildActor = 0,
        BuildActorBS = 1,
        BuildBackground = 4,
        BuildBackgroundBS = 5
    };

    struct Vtx {
        int16_t ob[3];
        uint16_t flag;
        int16_t tc[2];
        uint8_t cn[4];
    };

    struct Vp {
        int16_t scale[4];
        int16_t translate[4];
    };

    // The output of the vertex rules for one vertex cache slot.
    struct Shade {
        // The shade colour: the vertex colour when the vertex is not lit.
        uint8_t rgba[4];
        // s and t in S10.5 after the G_TEXTURE scale, generated or from the vertex.
        int16_t st[2];
    };

    struct Position {
        int32_t clip[4];
        int16_t xy[2];  // Quarter pixels.
        int32_t z;      // Screen depth, 16.16.
        // The projection's part of a quarter pixel that xy drops, in 1/65536. Zero after a G_MODIFYVTX of XY.
        uint16_t fraction[2];
    };

    // Optional 16.16 replacements for one G_VTX. A held component
    // retains the unit's exact matrix, including earlier multiplies.
    struct VertexPose {
        const int32_t *world = nullptr;
        const int32_t *projection = nullptr;
        const int32_t *points = nullptr; // corners in place of the packet's, 3 values a vertex (rt64_conker_points.h)
        // The shades of this load: keep takes them from a walk of the task's own pose, and known gives them back to a
        // later walk of the same task. The light uses the real pose on a moving sample too, so they are the same.
        Shade *keep = nullptr;
        const Shade *known = nullptr;
    };

    // Copies console bytes into RAM in RT64's byte order (each word reversed). out is on a word.
    inline void copyReversed(uint8_t *out, const uint8_t *in, size_t size) {
        size_t i = 0;
        for (; i + 4 <= size; i += 4) {
            const uint32_t word = uint32_t(in[i]) << 24 | uint32_t(in[i + 1]) << 16 | uint32_t(in[i + 2]) << 8 | in[i + 3];
            memcpy(out + i, &word, 4);
        }
        for (; i < size; i++) out[i ^ 3] = in[i];
    }

    int32_t distance(const Position &v, int plane, int ratio);
    struct TriangleDepth {
        int32_t z[3]; // Screen depths at the input corners after RDP triangle setup.
        uint8_t deltaCode;
    };
    // With fine, each depth is the plane's value at the corner's fraction of a quarter pixel (see subPixel), so the
    // face keeps the console's depth plane. drawTriangle limits that value (limitDepth in rt64_conker_screen.h).
    TriangleDepth triangleDepth(const Position &a, const Position &b, const Position &c, bool fine = false);
    void cut(Position &v, Shade &shade, const Position &a, const Shade &sa, const Position &b, const Shade &sb,
             int32_t inside, int32_t outside);

    Vtx readVertex(const uint8_t *p, Layout layout);
    Vp readViewport(const uint8_t *p, Layout layout);
    // A 16.16 matrix from an Mtx: integer halves in the first 32 bytes, fractions in the next 32.
    void readMatrix(const uint8_t *p, Layout layout, int32_t m[16]);
    // Commands 0x10 to 0x1F: four triangles from twelve 5-bit vertex indices, in drawing order.
    void tri4(uint32_t w0, uint32_t w1, uint8_t index[4][3]);

    // The microcode state that the vertex rules read, in the terms of the DMEM table of gfx-ucode.md.
    // Each command method takes the command words as the display list holds them and returns nullptr, or
    // the reason why the command is outside the forms that the game uses.
    class VertexUnit {
    public:
        // The most lights that G_MW_NUMLIGHT may give: light_pickLights sends at most 11. With more, the
        // records of the directional and ambient lights would overlap the normals at DMEM 0x510.
        static constexpr unsigned MaxLights = 11;

        // A task starts on a build. image is the build's data: the bytes that the boot copies to DMEM from
        // address 0, size of them, in the ROM's byte order (the console and the port both copy them from
        // the ROM as they are).
        void reset(uint32_t build, const uint8_t *image, size_t size);
        // G_LOAD_UCODE, with the new build's data and the size that the command loads. Measured with the
        // game's microcode on the viewer's RSP machine (test/test_ucode.ts): the load writes the data
        // over the state that this unit keeps, so the geometry mode, the G_TEXTURE selection and scales,
        // G_MW_NUMLIGHT, the light table, the normals and the light-space scale take the image's values.
        // The model and projection matrices survive. (The game's load of 0x800 bytes also overwrites
        // DMEM 0x6B8-0x7FF: vertex cache slots 0 to 7 and the first 8 bytes of slot 8, at 0x28 bytes a
        // slot. This unit keeps no vertex cache. The GBI must mark slots 0 to 8 invalid after a load.)
        void loadUcode(uint32_t build, const uint8_t *image, size_t size);
        uint32_t build() const { return ucode; }

        // G_MTX (0xDA) with its 64-byte payload already read by readMatrix.
        const char *matrix(uint32_t w0, const int32_t m[16]);
        // G_POPMTX (0xD8).
        const char *popMatrix(uint32_t w1);
        // G_MOVEMEM (0xDC) index 10: look-at vectors and lights. index 14: the normals block (rule 2).
        // Other indices are not this unit's: it returns nullptr for them.
        const char *moveMem(uint32_t w0, const uint8_t *p, Layout layout);
        // G_MOVEWORD (0xDB) index 2 (G_MW_NUMLIGHT) and index 0x10 (the light-space scale, rule 5).
        // Other indices are not this unit's: it returns nullptr for them.
        const char *moveWord(uint32_t w0, uint32_t w1);
        // G_GEOMETRYMODE (0xD9).
        void geometryMode(uint32_t w0, uint32_t w1);
        // G_TEXTURE (0xD7).
        void texture(uint32_t w0, uint32_t w1);
        // G_VTX (0x01): out[0] is the first slot that the command loads.
        const char *vertices(uint32_t w0, const uint8_t *p, Layout layout, Shade *out, VertexPose pose = {});

        uint32_t geometryMode() const { return mode; }
        uint16_t textureSelection() const { return texSelection; }
        uint16_t textureScale(unsigned axis) const { return texScale[axis]; }
        Position position[32] = {};
        void project(Position &v) const;

    private:
        void lightDirection(unsigned record, int dir[3]) const;
        void lightView(const int32_t clip[4], int view[3]) const;
        int pointStrength(const int view[3], unsigned record) const;

        uint32_t ucode = 0;
        uint32_t mode = 0;
        uint16_t texSelection = 0;
        uint16_t texScale[2] = {};
        uint16_t persp = 0;
        Vp viewport = {};
        int32_t model[11][16] = {};
        int32_t proj[16] = {};
        int32_t combined[16] = {};
        unsigned depth = 0;
        // G_MW_NUMLIGHT / 48.
        unsigned lights = 0;
        // DMEM 0x260: look-at x, look-at y, then the lights; 0x30 bytes each, in console byte order.
        // MaxLights lights use records 0 to MaxLights + 2.
        uint8_t light[MaxLights + 3][48] = {};
        // DMEM 0x510: x and y of the normal of each vertex cache slot.
        int8_t normals[64] = {};
        // DMEM 0x1D0, 0x1E0 and 0x1F0: integer halves, fraction halves, view-space translation.
        uint16_t lightScale[3][8] = {};
    };
}
