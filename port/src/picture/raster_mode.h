/* The decoded RDP modes of one triangle.

   port_rasterDecode reads the othermode and combiner words once per triangle.
   The pixel pipeline in raster.c reads only this structure. The encodings
   come from the SDK header gbi.h (G_CCMUX_*, G_ACMUX_*, G_BL_*, G_RM_*). */
#ifndef PORT_RASTER_MODE_H
#define PORT_RASTER_MODE_H
#include "raster.h"

/* The operands of the colour combiner. A slot that the hardware reads as 0
   decodes to OPERAND_ZERO. */
enum {
    OPERAND_COMBINED, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_ONE, OPERAND_NOISE, OPERAND_ZERO, OPERAND_CENTER, OPERAND_K4,
    OPERAND_SCALE, OPERAND_COMBINED_ALPHA, OPERAND_TEXEL0_ALPHA, OPERAND_TEXEL1_ALPHA,
    OPERAND_PRIMITIVE_ALPHA, OPERAND_SHADE_ALPHA, OPERAND_ENVIRONMENT_ALPHA, OPERAND_LOD_FRACTION,
    OPERAND_PRIM_LOD_FRACTION, OPERAND_K5, OPERAND_COUNT
};

/* One combiner cycle: ((a - b) * c + 128) >> 8, plus d. */
typedef struct {
    uint8_t a, b, c, d;
} RasterTerm;

typedef struct {
    RasterTerm rgb, alpha;
} RasterCycle;

/* The blender forms that the pipeline implements. P * A + M * B with:
   PASS      IN * 0 + IN * 1, or IN * IN_A + IN * (1 - IN_A)
   FOG       IN * FOG_A + FOG * (1 - FOG_A)
   ALPHA     IN * IN_A + MEM * (1 - IN_A)
   COVERAGE  IN * IN_A + MEM * MEM_A
   Any other selector set decodes to BLEND_OTHER. */
enum { BLEND_PASS, BLEND_FOG, BLEND_ALPHA, BLEND_COVERAGE, BLEND_OTHER };

enum { DITHER_MAGIC, DITHER_BAYER, DITHER_NOISE, DITHER_OFF };
enum { ALPHA_DITHER_PATTERN, ALPHA_DITHER_NOT_PATTERN, ALPHA_DITHER_NOISE, ALPHA_DITHER_OFF };
enum { COVERAGE_CLAMP, COVERAGE_WRAP, COVERAGE_FULL, COVERAGE_SAVE };
enum { Z_OPAQUE, Z_INTERPENETRATING, Z_TRANSLUCENT, Z_DECAL };

typedef struct {
    unsigned cycles; /* 1 or 2; copy and fill decode as 3 and 4 */
    RasterCycle combine[2];
    uint8_t blender[2]; /* BLEND_* for each blender cycle */
    uint8_t blenderSelectors[2][4]; /* P, A, M, B */
    uint8_t rgbDither, alphaDither;
    uint8_t coverageDestination, zMode;
    uint8_t antialias, depthCompare, depthUpdate, imageRead, colorOnCoverage;
    uint8_t coverageTimesAlpha, alphaCoverageSelect, forceBlend, primitiveDepth, alphaCompare;
    uint8_t lod, detail, perspective;
    /* The packet carries shade, texture and depth coefficients. */
    uint8_t hasShade, hasTexture, hasDepth;
    /* The combiner reads TEXEL0 or TEXEL1 (in RGB or alpha). A term whose
       C operand is the constant zero reads neither A nor B. */
    uint8_t usesTexel0, usesTexel1;
    /* Two cycles without LOD: the second cycle read TEXEL1 (not measured; TEXEL0 there decodes as TEXEL1). */
    uint8_t secondTexel1;
    uint8_t target8; /* The pixels go to the 8-bit target. */
} RasterMode;

/* Decode the modes of r for a triangle with this first packet word. */
void port_rasterDecode(RasterMode *m, const PortRaster *r, uint32_t word0);

/* The temporary gate: the set of mode words that the rasterizer accepted
   before the general pipeline, with the same errors in the same order. The
   general pipeline can draw more. This gate opens only the measured modes. */
const char *port_rasterGate(const PortRaster *r, const uint32_t *words, unsigned count);

/* The features that the pipeline cannot draw, by name. NULL if it can draw
   the decoded modes. */
const char *port_rasterUnsupported(const RasterMode *m);

/* Development replay. The gate errors that mean "this
   mode is not yet measured": "triangle cycle or combiner" and "triangle K5
   othermode". Packet format, noise state and surface errors are not among
   them. */
int port_rasterDevelopmentGate(const char *error);
/* The feature errors of port_rasterUnsupported that the pipeline can draw
   past without leaving its arrays: every one except a copy or fill cycle, a
   packet without shade and an 8-bit target with depth. */
int port_rasterDevelopmentFeature(const char *error);
/* The surface check of a mode that the gate did not accept: the buffers that
   the decoded mode reads or writes must exist. NULL or "triangle surface". */
const char *port_rasterDevelopmentSurface(const PortRaster *r, const RasterMode *m);

#endif
