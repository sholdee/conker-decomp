/* Decode the RDP othermode, combiner and blender words of a triangle. */
#include "raster_mode.h"
#include <string.h>

/* The combiner multiplexers of gbi.h: G_CCMUX_* for RGB, G_ACMUX_* for alpha. */
static const uint8_t rgbA[16] = {
    OPERAND_COMBINED, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_ONE, OPERAND_NOISE, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
    OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
};
static const uint8_t rgbB[16] = {
    OPERAND_COMBINED, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_CENTER, OPERAND_K4, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
    OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
};
static const uint8_t rgbC[32] = {
    OPERAND_COMBINED, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_SCALE, OPERAND_COMBINED_ALPHA, OPERAND_TEXEL0_ALPHA,
    OPERAND_TEXEL1_ALPHA, OPERAND_PRIMITIVE_ALPHA, OPERAND_SHADE_ALPHA, OPERAND_ENVIRONMENT_ALPHA,
    OPERAND_LOD_FRACTION, OPERAND_PRIM_LOD_FRACTION, OPERAND_K5,
    OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
    OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
    OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO, OPERAND_ZERO,
};
static const uint8_t rgbD[8] = {
    OPERAND_COMBINED, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_ONE, OPERAND_ZERO,
};
/* Alpha A, B and D. In the alpha path each operand names its alpha value. */
static const uint8_t alphaABD[8] = {
    OPERAND_COMBINED, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_ONE, OPERAND_ZERO,
};
static const uint8_t alphaC[8] = {
    OPERAND_LOD_FRACTION, OPERAND_TEXEL0, OPERAND_TEXEL1, OPERAND_PRIMITIVE, OPERAND_SHADE,
    OPERAND_ENVIRONMENT, OPERAND_PRIM_LOD_FRACTION, OPERAND_ZERO,
};

static int readsTexel(const RasterTerm *t, unsigned texel, unsigned texelAlpha, int zeroLod) {
    /* A term whose C is the constant zero does not read A or B. Without LOD,
       the pipeline gives LOD_FRACTION the value 0, as the old code did. */
    int zeroC = t->c == OPERAND_ZERO || (zeroLod && t->c == OPERAND_LOD_FRACTION);
    return (!zeroC && (t->a == texel || t->b == texel)) || t->c == texel || t->c == texelAlpha ||
           t->d == texel;
}

static unsigned blenderForm(const uint8_t s[4]) {
    enum { IN = 0, MEM = 1, FOG = 3 };
    enum { IN_A = 0, FOG_A = 1, ZERO_A = 3 };
    enum { ONE_MINUS_A = 0, MEM_A = 1, ONE = 2 };
    if (s[0] == IN && s[2] == IN && ((s[1] == ZERO_A && s[3] == ONE) || (s[1] == IN_A && s[3] == ONE_MINUS_A)))
        return BLEND_PASS;
    if (s[0] == IN && s[1] == FOG_A && s[2] == FOG && s[3] == ONE_MINUS_A) return BLEND_FOG;
    if (s[0] == IN && s[1] == IN_A && s[2] == MEM && s[3] == ONE_MINUS_A) return BLEND_ALPHA;
    if (s[0] == IN && s[1] == IN_A && s[2] == MEM && s[3] == MEM_A) return BLEND_COVERAGE;
    return BLEND_OTHER;
}

static void decodeCombiner(RasterMode *m, uint32_t high, uint32_t low) {
    RasterCycle *c = m->combine;
    c[0].rgb = (RasterTerm){rgbA[(high >> 20) & 15], rgbB[(low >> 28) & 15], rgbC[(high >> 15) & 31],
                            rgbD[(low >> 15) & 7]};
    c[0].alpha = (RasterTerm){alphaABD[(high >> 12) & 7], alphaABD[(low >> 12) & 7], alphaC[(high >> 9) & 7],
                              alphaABD[(low >> 9) & 7]};
    c[1].rgb = (RasterTerm){rgbA[(high >> 5) & 15], rgbB[(low >> 24) & 15], rgbC[high & 31],
                            rgbD[(low >> 6) & 7]};
    c[1].alpha = (RasterTerm){alphaABD[(low >> 21) & 7], alphaABD[(low >> 3) & 7], alphaC[(low >> 18) & 7],
                              alphaABD[low & 7]};
}

/* Without LOD, the second of two cycles reads the next tile's texel as TEXEL0 (the cases "layout-cog2-*" and
   "carry-*": (TEXEL0 * ENVIRONMENT) in both cycles is exact only with the next tile's texel
   in the second). Its TEXEL1 is not measured: a remaining TEXEL1 there stops by name (port_rasterUnsupported).
   With LOD, the second cycle's TEXEL0 is the first's (the cases "game-192c3f-0c1849d8-121824-ff33ffff-*"). */
static int secondCycleTexel1(const RasterTerm *t) {
    return t->a == OPERAND_TEXEL1 || t->b == OPERAND_TEXEL1 || t->c == OPERAND_TEXEL1 || t->d == OPERAND_TEXEL1 ||
           t->c == OPERAND_TEXEL1_ALPHA;
}

static void secondCycleTexels(RasterMode *m) {
    if (m->cycles != 2 || m->lod) return;
    RasterCycle *c = &m->combine[1];
    m->secondTexel1 = secondCycleTexel1(&c->rgb) || secondCycleTexel1(&c->alpha);
    uint8_t *slots[8] = {&c->rgb.a, &c->rgb.b, &c->rgb.c, &c->rgb.d, &c->alpha.a, &c->alpha.b, &c->alpha.c, &c->alpha.d};
    for (unsigned i = 0; i < 8; i++) {
        if (*slots[i] == OPERAND_TEXEL0) *slots[i] = OPERAND_TEXEL1;
        else if (*slots[i] == OPERAND_TEXEL0_ALPHA) *slots[i] = OPERAND_TEXEL1_ALPHA;
    }
}

static void decodeTexels(RasterMode *m) {
    int zeroLod = !m->lod;
    unsigned used = m->cycles == 2 ? 2 : 1;
    m->usesTexel0 = m->usesTexel1 = 0;
    for (unsigned k = 0; k < used; k++) {
        const RasterCycle *c = &m->combine[k];
        m->usesTexel0 |= readsTexel(&c->rgb, OPERAND_TEXEL0, OPERAND_TEXEL0_ALPHA, zeroLod) ||
                         readsTexel(&c->alpha, OPERAND_TEXEL0, OPERAND_TEXEL0, zeroLod);
        m->usesTexel1 |= readsTexel(&c->rgb, OPERAND_TEXEL1, OPERAND_TEXEL1_ALPHA, zeroLod) ||
                         readsTexel(&c->alpha, OPERAND_TEXEL1, OPERAND_TEXEL1, zeroLod);
    }
}

/* A shade and depth packet (0xcd) has no texture words, but this combiner reads TEXEL0. The reference draws it with
   zero texture words: W = 0 overflows the perspective divider (paraLLEl-RDP, parallel-rdp/shaders/perspective.h
   lines 63 to 66 and 103 to 107), so every pixel reads its tile at S = T = 0x7fff, after the shift, the clamp and
   the mask. Measured for this mode only (the cases "open-seg11-*" of the raster table). */
int port_rasterTexelOverflow(uint32_t modeHigh, uint32_t modeLow, uint32_t combineHigh, uint32_t combineLow,
                             uint32_t word0) {
    return word0>>24==0xcd && (modeHigh&0xffffff)==0x082caf && modeLow==0x00504a50 &&
           (combineHigh&0xffffff)==0xffffff && combineLow==0xfffcf279;
}

void port_rasterDecode(RasterMode *m, const PortRaster *r, uint32_t word0) {
    uint32_t high = r->modeHigh, low = r->modeLow;
    *m = (RasterMode){0};
    m->cycles = ((high >> 20) & 3) + 1;
    decodeCombiner(m, r->combineHigh, r->combineLow);
    for (unsigned k = 0; k < 2; k++) {
        unsigned shift = k ? 16 : 18;
        m->blenderSelectors[k][0] = (uint8_t)((low >> (shift + 12)) & 3);
        m->blenderSelectors[k][1] = (uint8_t)((low >> (shift + 8)) & 3);
        m->blenderSelectors[k][2] = (uint8_t)((low >> (shift + 4)) & 3);
        m->blenderSelectors[k][3] = (uint8_t)((low >> shift) & 3);
        m->blender[k] = (uint8_t)blenderForm(m->blenderSelectors[k]);
    }
    /* One cycle uses the first blender half (bits 18 to 31) and not the
       second: the cases open-aadecal1noise-*, whose halves differ in M (MEMORY
       and IN), are exact with the first and 25 of 40 differ with the second. */
    if (m->cycles == 1) {
        memcpy(m->blenderSelectors[1], m->blenderSelectors[0], 4);
        m->blender[1] = m->blender[0];
    }
    m->rgbDither = (uint8_t)((high >> 6) & 3);
    m->alphaDither = (uint8_t)((high >> 4) & 3);
    m->perspective = (high >> 19) & 1;
    m->detail = ((high >> 17) & 3) == 2;
    m->lod = (high >> 16) & 1;
    m->alphaCompare = (uint8_t)(low & 3);
    m->primitiveDepth = (low >> 2) & 1;
    m->antialias = (low >> 3) & 1;
    m->depthCompare = (low >> 4) & 1;
    m->depthUpdate = (low >> 5) & 1;
    m->imageRead = (low >> 6) & 1;
    m->colorOnCoverage = (low >> 7) & 1;
    m->coverageDestination = (uint8_t)((low >> 8) & 3);
    m->zMode = (uint8_t)((low >> 10) & 3);
    m->coverageTimesAlpha = (low >> 12) & 1;
    m->alphaCoverageSelect = (low >> 13) & 1;
    m->forceBlend = (low >> 14) & 1;
    unsigned opcode = word0 >> 24;
    m->hasDepth = opcode & 1;
    m->hasTexture = (opcode >> 1) & 1;
    m->hasShade = (opcode >> 2) & 1;
    m->target8 = r->color8 != NULL;
    secondCycleTexels(m);
    decodeTexels(m);
    if (!m->hasTexture && !port_rasterTexelOverflow(high, low, r->combineHigh, r->combineLow, word0))
        m->usesTexel0 = m->usesTexel1 = 0;
}

unsigned port_rasterTextureLevels(uint32_t modeHigh, uint32_t combineHigh, uint32_t combineLow, uint32_t word0) {
    PortRaster r = {.modeHigh = modeHigh, .combineHigh = combineHigh, .combineLow = combineLow};
    RasterMode m;
    port_rasterDecode(&m, &r, word0 | 0x02000000);
    /* With LOD, one tile for each mip level after the base. Detail texturing
       puts one more tile before the mip chain. Without LOD, TEXEL1 is the
       next tile. */
    if (m.lod) return ((word0 >> 19) & 7) + m.detail;
    return m.usesTexel1;
}

int port_rasterReadsTexels(uint32_t modeHigh, uint32_t combineHigh, uint32_t combineLow, uint32_t word0) {
    PortRaster r = {.modeHigh = modeHigh, .combineHigh = combineHigh, .combineLow = combineLow};
    RasterMode m;
    port_rasterDecode(&m, &r, word0 | 0x02000000);
    return m.usesTexel0 || m.usesTexel1;
}

static const char *unsupportedTerm(const RasterTerm *t) {
    const uint8_t slots[4] = {t->a, t->b, t->c, t->d};
    for (unsigned i = 0; i < 4; i++) {
        switch (slots[i]) {
        case OPERAND_NOISE: return "combiner input noise";
        case OPERAND_CENTER: return "combiner input key center";
        case OPERAND_SCALE: return "combiner input key scale";
        case OPERAND_K4: return "combiner input K4";
        case OPERAND_PRIM_LOD_FRACTION: return "combiner input primitive LOD fraction";
        default: break;
        }
    }
    return NULL;
}

const char *port_rasterUnsupported(const RasterMode *m) {
    if (m->cycles > 2) return "triangle copy or fill cycle";
    if (!m->hasShade) return "triangle without shade coefficients";
    /* The structural stops come before every reason that development mode draws past, so that no such
       reason hides them. */
    if (m->target8 && m->hasDepth) return "8-bit target with depth";
    /* A packet without depth words (0xce, 0xcc) has no depth to store: a depth update there is not
       measured, and must not write depth 0. The gate opens no such mode. */
    if (m->depthUpdate && !m->hasDepth) return "depth update without depth words";
    if (m->cycles == 1 && memcmp(&m->combine[0], &m->combine[1], sizeof m->combine[0]))
        return "one-cycle combiner halves differ";
    for (unsigned k = 0; k < m->cycles; k++) {
        const char *error = unsupportedTerm(&m->combine[k].rgb);
        if (!error) error = unsupportedTerm(&m->combine[k].alpha);
        if (error) return error;
        if (m->blender[k] == BLEND_OTHER) return "blender selectors";
    }
    unsigned last = m->blender[m->cycles - 1];
    if (last == BLEND_FOG && m->cycles == 2) return "blender fog in the second cycle";
    if (last == BLEND_ALPHA && !m->forceBlend) return "blender alpha form without FORCE_BL";
    if (last == BLEND_COVERAGE && m->forceBlend) return "blender coverage form with FORCE_BL";
    /* The first of two cycles reads the carried memory colour (raster.h). Measured only for the alpha form with
       FORCE_BL. */
    if (m->cycles == 2 && (m->blender[0] == BLEND_COVERAGE || (m->blender[0] == BLEND_ALPHA && !m->forceBlend)))
        return "blender memory form in the first cycle";
    if (m->secondTexel1) return "combiner input TEXEL1 in the second cycle";
    if (m->rgbDither == DITHER_BAYER) return "RGB dither Bayer";
    if (m->rgbDither == DITHER_OFF) return "RGB dither off";
    if (m->alphaDither == ALPHA_DITHER_NOT_PATTERN) return "alpha dither not pattern";
    /* Noise RGB dither with alpha dither off: each pixel takes one draw of the generator, for RGB only (raster.c;
       in one cycle the cases layout-rgbnoise-* of raster_table.tsv, sixteen seeds, with the noise state after the
       draw). In two cycles the trailing pixel of each span takes one RGB draw too (the cases noise2rgb-*: three
       othermodes, the 28 geometries, sixteen seeds, a prior noisy triangle before and after; with two draws there,
       or none, or two draws for each pixel, every case differs).
       Noise alpha dither with magic-square RGB dither, in two cycles: each pixel takes one draw, for alpha only,
       and RGB takes the magic square (raster.c; the cases open-xlu2shadeadnz-* of raster_table.tsv). One cycle is
       not measured. */
    int rgbNoiseOnly = m->rgbDither == DITHER_NOISE && m->alphaDither == ALPHA_DITHER_OFF;
    int alphaNoiseMagic = m->rgbDither == DITHER_MAGIC && m->alphaDither == ALPHA_DITHER_NOISE && m->cycles == 2;
    if ((m->rgbDither == DITHER_NOISE) != (m->alphaDither == ALPHA_DITHER_NOISE) && !rgbNoiseOnly && !alphaNoiseMagic)
        return "dither noise in one path";
    if (m->alphaDither == ALPHA_DITHER_PATTERN && m->rgbDither != DITHER_MAGIC) return "alpha dither pattern";
    /* The pipeline does not implement these modes. */
    if (m->alphaCompare) return "alpha compare";
    if (m->primitiveDepth && (m->depthCompare || m->depthUpdate)) return "primitive depth";
    if (m->depthCompare && m->zMode == Z_INTERPENETRATING) return "interpenetrating depth mode";
    if (m->alphaCoverageSelect && last == BLEND_ALPHA) return "alpha from coverage";
    return NULL;
}

/* The old acceptance checks, unchanged. They decide only whether a triangle
   is drawn, never how. */
const char *port_rasterGate(const PortRaster *r, const uint32_t *w, unsigned count) {
    if (!r || !w || count<8) return "triangle packet format";
    unsigned opcode=w[0]>>24;
    int silhouette = opcode==0xce && count==40 && r->color8 &&
                     (r->modeHigh&0xffffff)==0x182c3f && r->modeLow==0x07c24000 &&
                     (r->combineHigh&0xffffff)==0xff9880 && r->combineLow==0xf514feff;
    int untexturedShadow = opcode==0xcc && count==24 && r->color8 &&
                           (r->modeHigh&0xffffff)==0x082c3f && r->modeLow==0 &&
                           (r->combineHigh&0xffffff)==0xffe9ff && r->combineLow==0xffd21f0f;
    int mipShadow = opcode==0xce && count==40 && r->color8 &&
                    (r->modeHigh&0xffffff)==0x182c3f && r->modeLow==0x07c24000 &&
                    (r->combineHigh&0xffffff)==0x26a080 && r->combineLow==0x151492ff;
    /* The K5 combiner of fogOpaque in the silhouette's othermode (Windy to
       Barn Boys task 2,882), measured by the cases "shadow8-k5-*". Only
       fog weight 0 (fog alpha below 8, the game's 0x00000001) is exact: the
       first blender cycle then gives the fog colour. With a larger weight,
       combiner results beyond 0 to 255 differ, so the draw stops. */
    if (opcode==0xce && count==40 && r->color8 && (r->modeHigh&0xffffff)==0x182c3f && r->modeLow==0x07c24000 &&
        (r->combineHigh&0xffffff)==0xfffe8f && r->combineLow==0xf517f8ff && (r->fog&255)>=8)
        return "8-bit K5 fog weight";
    /* The mip shadow, measured by the cases "shadow8-mip-*". As for K5, only
       fog weight 0 is exact: with fog alpha 8 or more, 12 of 12 cases give
       other bytes. The game's fog is 0 here (shadow_renderSilhouette). */
    if (mipShadow && (r->fog&255)>=8) return "8-bit mip fog weight";
    int k5Shadow = opcode==0xce && count==40 && r->color8 &&
                   (r->modeHigh&0xffffff)==0x182c3f && r->modeLow==0x07c24000 &&
                   (r->combineHigh&0xffffff)==0xfffe8f && r->combineLow==0xf517f8ff;
    silhouette |= untexturedShadow || mipShadow || k5Shadow;
    int shadePrim = opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082c3f &&
                    (r->modeLow==0x00552078 || r->modeLow==0x00552230 || r->modeLow==0x00552278) && (r->combineHigh&0xffffff)==0x457e8a &&
                    r->combineLow==0x55fdf8fc;
    /* Step (c): the same packet with translucent depth and the RGBA16 TLUT
       bit (Cog Land), measured by the cases "open-xlu1shade-*". */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x08ac3f && r->modeLow==0x00504a50 &&
                 (r->combineHigh&0xffffff)==0x457e8a && r->combineLow==0x55fdf8fc;
    /* And its antialiased form, wrap coverage and colour on coverage (Windy
       task 5,739), measured by the cases "open-aaxlu1shadecd-*". */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x08ac3f && r->modeLow==0x005049d8 &&
                 (r->combineHigh&0xffffff)==0x457e8a && r->combineLow==0x55fdf8fc;
    /* PRIMITIVE * SHADE for colour and alpha with noise dither, translucent depth, full coverage and the
       FORCE_BL alpha blend (Barn to Cog Land task 1,121), measured by the cases "open-xlu1primshade-*". */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082caf && r->modeLow==0x00504a50 &&
                 (r->combineHigh&0xffffff)==0x323864 && r->combineLow==0xff73ffff;
    /* The same othermode with TEXEL0 for colour and alpha, read at the divider's overflow. */
    shadePrim |= count==28 && port_rasterTexelOverflow(r->modeHigh, r->modeLow, r->combineHigh, r->combineLow, w[0]);
    /* SHADE, alpha SHADE, opaque depth, full coverage, alpha from coverage (Windy task
       11,569), measured by the cases "open-opa1shadecd-*"; and the shade combiner of xlu1shade without the
       TLUT bit (Barn to Cog Land task 26,080), measured by the cases "open-xlu1shadecd-*". */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082c3f && r->modeLow==0x00552230 &&
                 (r->combineHigh&0xffffff)==0xffffff && r->combineLow==0xfffe793c;
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082c3f && r->modeLow==0x00504a50 &&
                 (r->combineHigh&0xffffff)==0x457e8a && r->combineLow==0x55fdf8fc;
    /* Barn to Cog Land (776 tasks from 106,553): xlu1shade with othermode high bit 16,
       the texture LOD enable, which this packet and this combiner ((SHADE -
       ENVIRONMENT) * PRIMITIVE_ALPHA + PRIMITIVE, alpha SHADE) do not read (the cases
       "open-xlu1shadelcd-*"; with the bit off the reference draws the same pixels). */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x09ac3f && r->modeLow==0x00504a50 &&
                 (r->combineHigh&0xffffff)==0x457e8a && r->combineLow==0x55fdf8fc;
    /* The full-length Windy to Barn Boys replay (task 49,398 and on, task 51,424): the othermode of aaxlu1noise
       with SHADE, alpha SHADE * ENVIRONMENT, in this packet (the cases "open-aaxlu1cbcd-*"). The row of
       opened[] for the same four words holds the texture packet (the cases "open-aaxlu1cb-*"). */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082caf && r->modeLow==0x005049d8 &&
                 (r->combineHigh&0xffffff)==0xffcbff && r->combineLow==0xff967f3f;
    /* The full-length Cog Land to Bronto replay (1,030 tasks from task 52,656): the othermode of
       xlu1shadecd with the combiner of opa1shadecd, SHADE and alpha SHADE (the cases "open-xlu1shadeacd-*"). */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082c3f && r->modeLow==0x00504a50 &&
                 (r->combineHigh&0xffffff)==0xffffff && r->combineLow==0xfffe793c;
    /* The Bronto segment 8 replay (3,037 tasks from task 1,609): the same with the TLUT bit,
       which this packet does not read (the cases "open-xlu1shadetcd-*"). */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x08ac3f && r->modeLow==0x00504a50 &&
                 (r->combineHigh&0xffffff)==0xffffff && r->combineLow==0xfffe793c;
    /* Segment 14's end arena (594 tasks from 71,720 to 72,555): aaxlu1shadecd without the TLUT bit,
       which this packet does not read (the cases "open-aaxlu1shade14-*"). */
    shadePrim |= opcode==0xcd && count==28 && (r->modeHigh&0xffffff)==0x082c3f && r->modeLow==0x005049d8 &&
                 (r->combineHigh&0xffffff)==0x457e8a && r->combineLow==0x55fdf8fc;
    int shadeTextureEnv = opcode==0xce && count==40 && !r->color8 &&
                          (r->modeHigh&0xffffff)==0x18ac3f && r->modeLow==0x0f0a4000 &&
                          (r->combineHigh&0xffffff)==0x127e05 && r->combineLow==0xfffff3f8;
    /* The shade and texture packet without depth words (0xce, 40 words) in
       the measured modes (the cases "open-aaopa1nz-*", "open-aaxlu1nz-*",
       "open-pass1nz-*", "open-xlu1fullnz-*" and "open-aaopa2tlutnz-*":
       Barn checkpoint task 1,772, Windy task 1,556 and Cog Land tasks 9,126
       and 5,292). These modes do not use depth, except
       192c3f 04d049d8, which compares it (raster.c). */
    static const uint32_t noDepthModes[][4] = {
        {0x08ac3f, 0x00552048, 0x121824, 0xff33ffff}, /* antialiased opaque surface, TEXEL0 * SHADE */
        {0x08ac3f, 0x005041c8, 0x12d225, 0xffa7ffff}, /* antialiased translucent surface */
        {0x082c3f, 0x0f0a4000, 0x121824, 0xff33ffff}, /* the IN blend, clamp coverage, TEXEL0 * SHADE */
        {0x082c3f, 0x00504240, 0x121824, 0xff33ffff}, /* the alpha blend, full coverage, TEXEL0 * SHADE */
        {0x18acaf, 0x0c192048, 0xff9880, 0xf514feff}, /* two cycles, TLUT, noise, antialiased opaque surface */
        /* The cases "open-aaxlu2fognz-*", "open-k5opanz-*" and "open-fogmipnz-*": the fog mip
           mode of aaxlu2fog, which compares depth (Cog Land task 5,292, Barn to Cog Land), and two fog modes
           with clamp coverage and image read, without depth (Cog Land tasks 1,166 and 1,151). */
        {0x192c3f, 0x04d049d8, 0x26a080, 0x151492ff},
        {0x182c3f, 0x04d12048, 0xfffe8f, 0xf517f8ff},
        {0x19ac3f, 0x04d12048, 0x26a080, 0x151492ff},
        /* The cases "layout-cogci4-*": the antialiased translucent surface with TEXEL0 *
           ENVIRONMENT, alpha ENVIRONMENT, from the CI4 tile of Cog Land task 12,966 (and Barn to Cog Land). */
        {0x08ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd},
        /* The cases "open-fogzapnz-*": the fog combiner of fogOpaque with the fog blend, zap
           coverage and image read, no depth (Cog Land task 1,166). */
        {0x18ac3f, 0x04d12248, 0xff9880, 0xf514feff},
        /* The same with clamp coverage, coverage times alpha and alpha from coverage (the cases
           "open-fogcvganz-*": the later triangles of Cog Land task 1,166). */
        {0x18ac3f, 0x04d13048, 0xff9880, 0xf514feff},
        /* The carried memory colour (the cases "layout-cog2-*" and "carry-*"): the
           two-cycle form of layout-cogci4, the alpha blend in both cycles, whose first cycle reads the memory
           colour of the pixel clocked before (Barn checkpoint task 2,260, Barn to Cog Land task 16,576 and Cog
           Land task 12,966). */
        {0x18ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd},
        /* Target 2 without the TLUT (notlut-* of raster_table.tsv): it reads the carried memory colour too. */
        {0x182c3f, 0x005041c8, 0x12fe25, 0xfffffbfd},
    };
    int noDepth = 0;
    for (unsigned i = 0; opcode == 0xce && count == 40 && !r->color8 && i < sizeof noDepthModes / sizeof noDepthModes[0]; i++)
        noDepth |= (r->modeHigh & 0xffffff) == noDepthModes[i][0] && r->modeLow == noDepthModes[i][1] &&
                   (r->combineHigh & 0xffffff) == noDepthModes[i][2] && r->combineLow == noDepthModes[i][3];
    /* Segment 13 (20,653 tasks from 44,650; the trap-on stop of task 56,687): two modes without depth in
       the full packet (0xcf, 44 words), whose depth words they do not read (no compare, no update, the pixel depth
       source). The first is pass1nz with the TLUT bit (the cases "open-pass1tlut13-*"), the second xlu1fullnz (the
       cases "open-xlu1full13-*"). Each row opens this packet only. */
    static const uint32_t depthWordModes[][4] = {
        {0x08ac3f, 0x0f0a4000, 0x121824, 0xff33ffff}, /* the IN blend, clamp coverage, TEXEL0 * SHADE, the TLUT; 0xcf */
        {0x082c3f, 0x00504240, 0x121824, 0xff33ffff}, /* the alpha blend, full coverage, TEXEL0 * SHADE; 0xcf */
        /* Segment 14's end arena: aaopa2tlutnz (the cases "open-aaopa2tlut14-*", 140 tasks from 23,625
           to 23,764), and aaxlu2tlut without the depth compare, in the opaque depth mode (the cases
           "open-aaxlu2tlut14-*", 4 tasks from 23,624 to 23,767). */
        {0x18acaf, 0x0c192048, 0xff9880, 0xf514feff}, /* clamp coverage, alpha from coverage, the coverage blend */
        {0x18acaf, 0x0c1841c8, 0xff9880, 0xf514feff}, /* wrap coverage, colour on coverage, the alpha blend */
        /* Three more modes that stopped a replay in the end arena: mip rows without a depth read.
           The first two are opa2miptlut and cvga2miptlut without the depth compare and update
           (the cases "open-aaopa2mip14-*" and "open-cvga2mip14-*"), the third is aaxlu2miptlut
           without the compare, in the opaque depth mode (the cases "open-aaxlu2mip14-*"). */
        {0x19acaf, 0x0c192048, 0x26a080, 0x151492ff}, /* the coverage blend, alpha from coverage */
        {0x19acaf, 0x0c193048, 0x26a080, 0x151492ff}, /* the same with coverage times alpha */
        {0x19acaf, 0x0c1841c8, 0x26a080, 0x151492ff}, /* wrap coverage, colour on coverage, the alpha blend */
    };
    int depthWords = 0;
    for (unsigned i = 0; opcode == 0xcf && count == 44 && !r->color8 && i < sizeof depthWordModes / sizeof depthWordModes[0]; i++)
        depthWords |= (r->modeHigh & 0xffffff) == depthWordModes[i][0] && r->modeLow == depthWordModes[i][1] &&
                      (r->combineHigh & 0xffffff) == depthWordModes[i][2] && r->combineLow == depthWordModes[i][3];
    /* The shade and depth packet (0xcd, 28 words) in two cycles with noise
       dither, SHADE and alpha SHADE * ENVIRONMENT, translucent depth (the
       cases "open-xlu2shadenz-*": Barn checkpoint task 1,570 and Cog Land
       task 12,740). */
    int shadeTwoCycle = opcode == 0xcd && count == 28 && (r->modeHigh & 0xffffff) == 0x182caf &&
                        r->modeLow == 0x0c184a50 && (r->combineHigh & 0xffffff) == 0xffffff &&
                        r->combineLow == 0xff96793f;
    /* The same packet and combiner in the antialiased opaque depth othermode
       (the cases "open-opa2shadenz-*": Windy to Barn Boys task 8,058). Only
       this packet: the texture packets of the mode are not measured. */
    shadeTwoCycle |= opcode == 0xcd && count == 28 && (r->modeHigh & 0xffffff) == 0x182caf &&
                     r->modeLow == 0x0c192078 && (r->combineHigh & 0xffffff) == 0xffffff &&
                     r->combineLow == 0xff96793f;
    /* And in the antialiased translucent depth othermode of set r (the cases "open-aaxlu2shadenz-*": Windy to
       Barn Boys task 8,066). */
    shadeTwoCycle |= opcode == 0xcd && count == 28 && (r->modeHigh & 0xffffff) == 0x182caf &&
                     r->modeLow == 0x0c1849d8 && (r->combineHigh & 0xffffff) == 0xffffff &&
                     r->combineLow == 0xff96793f;
    /* The full-length Cog Land to Bronto replay (568 tasks from task 30,879): xlu2shadenz with
       magic-square RGB dither and noise alpha dither (182c2f, the cases "open-xlu2shadeadnz-*"). */
    shadeTwoCycle |= opcode == 0xcd && count == 28 && (r->modeHigh & 0xffffff) == 0x182c2f &&
                     r->modeLow == 0x0c184a50 && (r->combineHigh & 0xffffff) == 0xffffff &&
                     r->combineLow == 0xff96793f;
    /* The shade packet (0xcc, 24 words) with SHADE, alpha SHADE and the
       alpha blend, full coverage, no depth (the cases "open-xlu1shadecc-*":
       Cog Land task 9,126). */
    int shadeOnly = opcode == 0xcc && count == 24 && !r->color8 && (r->modeHigh & 0xffffff) == 0x082c3f &&
                    r->modeLow == 0x00504240 && (r->combineHigh & 0xffffff) == 0xffffff &&
                    r->combineLow == 0xfffe793c;
    if (!shadeOnly && !noDepth && !shadeTwoCycle && !shadeTextureEnv && !shadePrim && !silhouette && (count!=44 || opcode!=0xcf)) return "triangle packet format";
    int masked = (r->modeHigh&0xffffff)==0x08ac3f && r->modeLow==0x00553078 &&
                 (r->combineHigh&0xffffff)==0x127e24 && r->combineLow==0x55fdf2f9;
    int mipCutout=(r->modeHigh&0xffffff)==0x19ac3f && r->modeLow==0x0f0a3238 &&
                  (r->combineHigh&0xffffff)==0x26a004 && r->combineLow==0x15fc92f8;
    int cutout=(r->modeHigh&0xffffff)==0x08ac3f && r->modeLow==0x0f0a3238 &&
               (r->combineHigh&0xffffff)==0x127e24 &&
               (r->combineLow==0xfffff3f9 || r->combineLow==0x55fdf2f9);
    unsigned high=r->modeHigh&0xffffff;
    int twoCycle=((high==0x19ac3f && (r->modeLow==0x0c192230 || r->modeLow==0x0c1849d8 ||
                                       r->modeLow==0x0c184e50 || r->modeLow==0x0c192078)) ||
                  (high==0x1dac3f && r->modeLow==0x0c192230)) &&
                 (r->combineHigh&0xffffff)==0x26a004 && r->combineLow==0x151092ff;
    twoCycle |= mipCutout;
    int alphaMips = (r->modeHigh&0xffffff)==0x19acaf &&
                    (r->modeLow==0x0c193078 || r->modeLow==0x0c1849d8) &&
                    (r->combineHigh&0xffffff)==0x26a004 && r->combineLow==0x1f1493ff;
    int singleOpaque = (r->modeHigh & 0xff7fff) == 0x082c3f &&
                       (r->modeLow == 0x00552230 || r->modeLow == 0x00552078) &&
                       (r->combineHigh & 0xffffff) == 0x121824 &&
                       (r->combineLow == 0x5531feff || r->combineLow == 0xff33ffff);
    singleOpaque |= (r->modeHigh&0xffffff)==0x08ac3f && r->modeLow==0x00552e10 &&
                    (r->combineHigh&0xffffff)==0x121824 && r->combineLow==0x5531feff;
    int k5 = (high&0xfe7fff)==0x182c3f && (r->combineHigh&0xffffff)==0xfffe8f && r->combineLow==0xf517f8ff;
    int fogOpaque = (high&0xff7fff)==0x182c3f &&
                    (r->modeLow==0x04d12078 || r->modeLow==0x04d12278 || r->modeLow==0x04d049d8 ||
                     r->modeLow==0x04d13078) &&
                    (r->combineHigh & 0xffffff) == 0xff9880 && r->combineLow == 0xf514feff;
    int fogMips = (high & 0xff7fff) == 0x192c3f && (r->modeLow == 0x04d12078 || r->modeLow == 0x04d13078) &&
                  (r->combineHigh & 0xffffff) == 0x26a080 && r->combineLow == 0x151492ff;
    int decal = ((r->modeHigh & 0xffffff) == 0x182c3f || (r->modeHigh & 0xffffff) == 0x18ac3f) &&
                r->modeLow == 0x04d04dd8 && (r->combineHigh & 0xffffff) == 0xff9880 &&
                r->combineLow == 0xf514feff;
    int receiver = high==0x082c3f && r->modeLow==0x005049d8 &&
                   (r->combineHigh&0xffffff)==0xffe9ff && r->combineLow==0xffd21f0f;
    int tintedBlend = (high&0xff7fff)==0x082c3f &&
                      (r->modeLow==0x005049d8 || r->modeLow==0x00504dd8 || r->modeLow==0x00504e50 ||
                       (high==0x08ac3f && r->modeLow==0x00504a50)) &&
                      (r->combineHigh&0xffffff)==0x121824 && r->combineLow==0x5531feff;
    int transparent = (high==0x082caf || high==0x082c3f) && r->modeLow==0x00504b50 &&
                      (r->combineHigh & 0xffffff)==0x121824 && r->combineLow==0xff33ffff;
    transparent |= high==0x08ac3f && r->modeLow==0x00504a50 &&
                   (r->combineHigh&0xffffff)==0x121824 && r->combineLow==0xff33ffff;
    int particle = high==0x082caf && r->modeLow==0x00504350 &&
                   (r->combineHigh&0xffffff)==0xff99ff && r->combineLow==0xff31feff;
    int envBlend = high==0x082caf && r->modeLow==0x005049d8 &&
                   (r->combineHigh&0xffffff)==0x129a25 && (r->combineLow==0xff37ffff || r->combineLow==0xff35feff);
    int alphaPrim = high==0x082c0f && r->modeLow==0x00504b50 &&
                    (((r->combineHigh&0xffffff)==0x123224 && r->combineLow==0xff67ffff) ||
                     ((r->combineHigh&0xffffff)==0xffb3ff && r->combineLow==0xff667f3f));
    int shadeBlend = high==0x082c0f && r->modeLow==0x00504b50 &&
                     (r->combineHigh&0xffffff)==0xff99ff && r->combineLow==0xff327f3f;
    int textureOnly = opcode==0xcf && !r->color8 && (high==0x082c0f || high==0x08ac0f) && r->modeLow==0x0f0a4004 &&
                      (r->combineHigh&0xffffff)==0xffffff && r->combineLow==0xfffcf279;
    int billboardMask = high==0x182c3f && r->modeLow==0x0c184b50 &&
                      (r->combineHigh&0xffffff)==0x127e04 && r->combineLow==0xf513f4ff;
    /* Noise in either dither path draws from the generator (noise RGB dither with alpha dither off too). */
    int noisy = ((high >> 6) & 3) == 2 || ((high >> 4) & 3) == 2;
    if (noisy && !r->noise) return "triangle noise state";
    /* The old code drew K5 with fog and the memory blend for any low word.
       Only the recorded low words are measured. */
    /* The packet without depth words opens 04d12048 by its exact row of noDepthModes. */
    /* Segment 11 (the cases "open-k5zap11-*"): the K5 combiner in the othermode of 04d12078 with full coverage,
       with the LOD and TLUT bits, which this combiner does not read (11,325 tasks from 23,420). */
    /* Segment 14 (the cases "open-k5zap14-*"): the same othermode without the LOD and TLUT bits
       (182c3f), in the bank and the end arena (9,948 tasks from 11,718). */
    int k5Full = (high == 0x19ac3f || high == 0x182c3f) && r->modeLow == 0x04d12278 && k5;
    if (k5 && !k5Shadow && !noDepth && !k5Full && r->modeLow!=0x04d12078 && r->modeLow!=0x04d049d8) return "triangle K5 othermode";
    /* Step (c) opens modes one at a time. The general pipeline draws them, and
       the cases "open-*" of the synthetic table pin each one. */
    static const uint32_t opened[][4] = {
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x151092ff}, /* translucent depth, two-cycle mip */
        {0x19ac3f, 0x0c192e10, 0x26a004, 0x151092ff}, /* decal depth, two-cycle mip */
        {0x19ac3f, 0x0f0a3238, 0x26a004, 0x1ffc93f8}, /* mip cutout, COMBINED * SHADE in cycle 1 */
        {0x19ac3f, 0x0c184dd8, 0x26a004, 0x151092ff}, /* antialiased decal depth, two-cycle mip */
        {0x18ac3f, 0x0c192078, 0x1219ff, 0x5f15fe3f}, /* first cycle beyond 0 to 255, opaque depth */
        {0x18ac3f, 0x0c1849d8, 0x1219ff, 0x5f15fe3f}, /* first cycle beyond 0 to 255, translucent depth */
        {0x082c3f, 0x00504dd8, 0xff97ff, 0xff2dfeff}, /* antialiased decal depth, alpha TEXEL0 * PRIMITIVE */
        {0x1dac3f, 0x0c184dd8, 0x26a004, 0x151092ff}, /* antialiased decal depth, two-cycle mip with detail */
        {0x1dac3f, 0x0c184e50, 0x26a004, 0x151092ff}, /* decal depth, full coverage, two-cycle mip with detail */
        {0x19ac3f, 0x0c192230, 0x26a004, 0x1f1093ff}, /* opaque depth, two-cycle mip, COMBINED * SHADE in cycle 1 */
        {0x082c3f, 0x00504a50, 0x121824, 0x5531feff}, /* translucent depth, TEXEL0 * SHADE without the TLUT */
        {0x082caf, 0x00504a50, 0x121a24, 0x5537ffff}, /* translucent depth, (TEXEL0 - ENVIRONMENT) * SHADE, noise */
        {0x082caf, 0x00504350, 0x129a25, 0xff37ffff}, /* depth compare, coverage save, environment blend, noise */
        /* Segment 14 (the cases "open-aasave14-*"): the same with antialiasing (low bit 3), over the
           game's I8 tile. Noise in both paths, as the row above. */
        {0x082caf, 0x00504358, 0x129a25, 0xff37ffff}, /* 2,497 bank tasks from 14,222 to 20,379 (development survey) */
        {0x18acaf, 0x0c193078, 0x127fff, 0xff17f23f}, /* two cycles, coverage times alpha, alpha * ENVIRONMENT */
        {0x182c3f, 0x0c184a50, 0x1219ff, 0xff17fe3f}, /* first cycle beyond 0 to 255, alpha * ENVIRONMENT */
        {0x08ac3f, 0x00504e50, 0x121824, 0xff33ffff}, /* decal depth, full coverage, TEXEL0 * SHADE alpha */
        {0x082c3f, 0x00504a50, 0x121824, 0xff33ffff}, /* translucent depth, TEXEL0 * SHADE alpha, no TLUT */
        {0x08ac0f, 0x00552078, 0x121824, 0xff33ffff}, /* antialiased opaque depth, pattern alpha dither */
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x1f1093ff}, /* translucent depth, two-cycle mip, COMBINED * SHADE */
        {0x082caf, 0x00504350, 0xff9bff, 0xff34fe7f}, /* coverage save, noise, TEXEL0, alpha * ENVIRONMENT */
        {0x082caf, 0x00504350, 0xff9bff, 0xff36ff7f}, /* coverage save, noise, ENVIRONMENT, alpha * ENVIRONMENT */
        {0x082caf, 0x005049d8, 0xff99ff, 0xff30fe7f}, /* antialiased translucent depth, noise, TEXEL0 */
        {0x192c3f, 0x04d049d8, 0x26a080, 0x151492ff}, /* antialiased translucent depth, fog, two-cycle mip */
        {0x19ac3f, 0x04d049d8, 0x26a080, 0x151492ff}, /* the same with the TLUT bit */
        {0x082caf, 0x005049d8, 0xffffff, 0xfffcf279}, /* antialiased translucent depth, noise, TEXEL0, alpha TEXEL0 */
        {0x182c3f, 0x04d12078, 0xfffe80, 0xf514f8ff}, /* fog of k5, (SHADE - ENVIRONMENT) * COMBINED + PRIMITIVE */
        {0x08acaf, 0x005049d8, 0x121624, 0xff2fffff}, /* the same with the TLUT bit, TEXEL0 * SHADE, alpha * PRIMITIVE */
        {0x082caf, 0x00404dd8, 0x121a24, 0xff37ffff}, /* antialiased decal depth, noise, TEXEL0 * SHADE, alpha * ENVIRONMENT */
        {0x082caf, 0x005049d8, 0x129825, 0xff33ffff}, /* antialiased translucent depth, noise, TEXEL0 * ENVIRONMENT, alpha * SHADE */
        {0x1dac3f, 0x0c192078, 0x26a004, 0x151092ff}, /* antialiased opaque depth, two-cycle mip with detail */
        {0x082caf, 0x005049d8, 0x129a25, 0xff35f6fb}, /* antialiased translucent depth, noise, TEXEL0 * ENVIRONMENT + PRIMITIVE */
        {0x082caf, 0x005049d8, 0xff99ff, 0xff31feff}, /* antialiased translucent depth, noise, PRIMITIVE, alpha TEXEL0 * SHADE */
        {0x082caf, 0x00504350, 0xff99ff, 0xff30fe7f}, /* coverage save, noise, TEXEL0, alpha TEXEL0 * SHADE */
        {0x19ac3f, 0x04d04dd8, 0x269880, 0x1514feff}, /* antialiased decal depth, fog then alpha blend, two-cycle mip */
        {0x082c3f, 0x005049d8, 0x121824, 0xff33ffff}, /* antialiased translucent depth, magic square, TEXEL0 * SHADE alpha */
        {0x192c3f, 0x0c1849d8, 0x121824, 0xff33ffff}, /* the same in two cycles with LOD */
        {0x18acaf, 0x0c1849d8, 0xff9880, 0xf514feff}, /* the same othermode, TLUT, noise, no LOD; the combiner of aadecal2fog */
        {0x18acaf, 0x0c193078, 0xff9880, 0xf514feff}, /* the othermode of cvga2noise with that combiner */
        {0x19ac3f, 0x0c184e50, 0x26a004, 0x1f1093ff}, /* decal depth, full coverage, two-cycle mip, COMBINED * SHADE */
        {0x082caf, 0x00504350, 0x121a24, 0xff37ffff}, /* coverage save, noise, TEXEL0 * SHADE, alpha TEXEL0 * ENVIRONMENT */
        {0x18ac3f, 0x0c192078, 0x1219ff, 0xff17fe3f}, /* ovf2 with alpha COMBINED * ENVIRONMENT */
        {0x18acaf, 0x0c192078, 0x1219ff, 0xff17fe3f}, /* the same with noise dither */
        {0x18acaf, 0x0c1849d8, 0x1219ff, 0xff17fe3f}, /* ovfxlu2 with noise dither and alpha COMBINED * ENVIRONMENT */
        {0x082caf, 0x005049d8, 0xffcbff, 0xff967f3f}, /* the othermode of aaxlu1noise, combiner ffcbff ff967f3f */
        {0x082c3f, 0x00552230, 0x127e24, 0x55fdf8fc}, /* opaque depth, alpha from coverage, (TEXEL0 - ENV) * SHADE + PRIM */
        {0x082c0f, 0x00552078, 0x121824, 0xff33ffff}, /* antialiased opaque depth, pattern alpha dither, no TLUT bit */
        {0x082caf, 0x005049d8, 0x17b22f, 0x5565feff}, /* antialiased translucent depth, noise, (TEXEL0 - ENV) * K5 + PRIM */
        {0x082cbf, 0x00504dd8, 0xffb3ff, 0xff64fe7f}, /* antialiased decal depth, noise RGB dither, alpha dither off */
        {0x082caf, 0x00504350, 0x121824, 0xff33ffff}, /* coverage save, noise, TEXEL0 * SHADE alpha (layout-rgba16w-*) */
        {0x19ac3f, 0x0c192e10, 0x26a004, 0x1f1093ff}, /* decal depth, two-cycle mip, COMBINED * SHADE (layout-ci4mip-*) */
        {0x082c3f, 0x00552230, 0x127e24, 0xfffff9fc}, /* opaque depth, alpha from coverage, MODULATEI (layout-quad-*) */
        /* ovf2envnoise and ovfxlu2envnoise without the TLUT bit (layout-rgba32n-*: Windy tasks
           23,668 and 23,717, the RGBA32 wrapped tile, two-cycle noise with its trailing pixel per span). */
        {0x182caf, 0x0c192078, 0x1219ff, 0xff17fe3f},
        {0x182caf, 0x0c1849d8, 0x1219ff, 0xff17fe3f},
        /* Translucent depth, (TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE, no TLUT (layout-i8lerp-*:
           Windy task 24,852, the I8 clamped tile). */
        {0x082c3f, 0x00504a50, 0x127e24, 0x55fdf8fc},
        /* The cases "open-*" of elevenCases: the fog combiner of fogOpaque with the fog blend
           and antialiased translucent depth with depth update (Windy to Barn Boys task 25,513 and on). */
        {0x18ac3f, 0x04d049f8, 0xff9880, 0xf514feff},
        /* TEXEL0, alpha TEXEL0, noise, translucent depth (Windy to Barn Boys) */
        {0x082caf, 0x00504a50, 0xffffff, 0xfffcf279},
        {0x082c0f, 0x00504b50, 0x121824, 0xff33ffff}, /* TEXEL0 * SHADE, pattern dither, coverage save */
        {0x082caf, 0x005049d8, 0x121a24, 0xff37ffff}, /* aaxlu1noise with (TEXEL0 - ENV) * SHADE, alpha TEXEL0 * ENV */
        {0x18acaf, 0x0c1849d8, 0x127fff, 0xff17f23f}, /* cvga2noise's combiner, antialiased translucent depth */
        {0x082c0f, 0x0f0a3238, 0xffffff, 0xfffcf279}, /* TEXEL0, alpha TEXEL0, the IN blend, coverage times alpha */
        {0x19acaf, 0x0c192078, 0x26a004, 0x1f9493ff}, /* two-cycle mip, alpha SHADE * ENVIRONMENT, noise (Barn to Cog) */
        {0x082caf, 0x00404dd8, 0x129a25, 0xff35feff}, /* aadecal1noise's othermode, TEXEL0 * ENV + PRIM (Barn to Cog) */
        /* mipCutout and the opaque two-cycle mip mode without the TLUT bit (the cases "open-ia4mipcut-*" and
           "open-ia4mipopa-*": the IA4 mip chain of the full-length Windy to Barn Boys task 63,391). */
        {0x192c3f, 0x0f0a3238, 0x26a004, 0x15fc92f8},
        {0x192c3f, 0x0c192230, 0x26a004, 0x151092ff},
        /* The full-length Cog Land to Bronto replay: the seven modes of the "triangle cycle or combiner"
           stops (the cases "open-xlu2envtlut-*", "open-opa2shadeenv-*", "open-aadecal1envshade-*",
           "open-aaxlu1primtexenv-*", "open-opa2mipshade-*", "open-aaxlu2envtlut-*" and "open-cvga2mipenv-*"). */
        {0x18ac3f, 0x0c184a50, 0x1219ff, 0xff17fe3f}, /* ovfxlu2env with the TLUT bit (2,909 tasks) */
        {0x182c3f, 0x0c192078, 0x127fff, 0xff17f83f}, /* two cycles, TEXEL0 * SHADE, alpha SHADE, then * ENV (2,769) */
        {0x082caf, 0x00404dd8, 0x521aa4, 0xff37ffff}, /* aadecal1noise, ENV * SHADE, alpha TEXEL0 * ENV (825) */
        {0x082caf, 0x005049d8, 0xf29be5, 0xff35feff}, /* aaxlu1noise, PRIMITIVE, alpha TEXEL0 * ENV (124) */
        {0x19ac3f, 0x0c192078, 0x26a004, 0x1f9493ff}, /* opa2mipshadenoise with magic-square dither (97) */
        {0x18ac3f, 0x0c1849d8, 0x1219ff, 0xff17fe3f}, /* ovfxlu2envnoise with magic-square dither (2) */
        {0x19ac3f, 0x0c193078, 0x26a004, 0x1f1493ff}, /* two-cycle mip, alpha COMBINED * ENV, coverage blend (1) */
        /* With those open, the same tasks draw on to three more modes (the cases "open-decal2envtlut-*",
           "open-aaxlu2mipshade-*" and "open-aaxlu2mipenv-*"). */
        {0x18ac3f, 0x0c184e50, 0x1219ff, 0xff17fe3f}, /* the first row with decal depth, full coverage (893 tasks) */
        {0x19ac3f, 0x0c1849d8, 0x26a004, 0x1f9493ff}, /* opa2mipshade, antialiased translucent depth (9) */
        {0x19ac3f, 0x0c1849d8, 0x26a004, 0x1f1493ff}, /* two-cycle mip, alpha COMBINED * ENV, the same othermode (1) */
        /* The full-length Barn to Cog Land replay: the two modes of the "triangle cycle or combiner"
           stops (the cases "open-save1envprim-*" and "open-xlu1texnoise-*"). */
        {0x082caf, 0x00504350, 0x129a25, 0xff35f6fb}, /* save1noise's othermode, aaxlu1envprim's combiner (295 tasks) */
        {0x082caf, 0x00504a50, 0x121824, 0xff33ffff}, /* xlu1noise's othermode, TEXEL0 * SHADE (17) */
        /* The full-length Windy to Barn Boys replay: the mode of the first loss of the noise
           word (the cases "open-xlu1saveshadenoise-*"). */
        {0x082caf, 0x00504b50, 0xffffff, 0xfffcf279}, /* xlu1shadenoise (TEXEL0) with the coverage save (28 tasks) */
        /* The other three modes of the Windy to Barn Boys replay at the same stop (the cases
           "open-aadecal1envtex-*", "open-save1texprim-*" and "open-aaxlu2mipshadenoise-*"). */
        {0x082caf, 0x00404dd8, 0x12fe25, 0xfffff3f9}, /* aadecal1noise othermode, TEXEL0 * ENV, alpha TEXEL0 (2,671) */
        {0x082caf, 0x00504350, 0x119623, 0xff2fffff}, /* save1noise's othermode, TEXEL0 * PRIMITIVE (89) */
        {0x19acaf, 0x0c1849d8, 0x26a004, 0x1f9493ff}, /* aaxlu2mipshade with noise dither (1) */
        /* Barn to Cog Land past its sound stop (the cases "open-opa2tex1env-*" and "open-decal2tex1env-*"): TEXEL0 *
           TEXEL1, then (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE, alpha COMBINED * SHADE. */
        {0x18ac3f, 0x0c192230, 0x111404, 0xf513feff}, /* the othermode of opa2shade with the TLUT bit (5,090 tasks) */
        {0x18ac3f, 0x0c184e50, 0x111404, 0xf513feff}, /* decal depth, full coverage (323 tasks) */
        /* Barn to Cog Land past its MP3 stop (the cases "open-aaxlu1env-*"): ENVIRONMENT for colour and alpha. */
        {0x082caf, 0x005049d8, 0xffffff, 0xfffefb7d}, /* the othermode of aaxlu1noise (492 tasks from 84,248) */
        /* Barn to Cog Land past prop_waveVertices (the cases "open-xlu2texshade-*"): TEXEL0 * TEXEL1, then COMBINED *
           SHADE, for colour and alpha. */
        {0x18ac3f, 0x0c184a50, 0x111404, 0xff13ffff}, /* xlu2envtlut's othermode (1,861 tasks from 96,179) */
        /* Bronto segment 8, effect_drawModelFx (the cases "open-mfxopa-*" and "open-mfxxlu-*"): TEXEL0 * SHADE,
           alpha PRIMITIVE * SHADE, with the TLUT bit and antialiasing off. */
        {0x08acaf, 0x00552230, 0x123824, 0xff73ffff}, /* opaque depth, alpha from coverage (943 tasks from 2,371) */
        {0x08acaf, 0x00504a50, 0x123824, 0xff73ffff}, /* translucent depth, full coverage (547 tasks from 2,404) */
        /* Bronto segment 8 (the cases "open-aaxlu2fogk5-*"): the combiner of fog2tex, TEXEL0 then (SHADE - ENVIRONMENT)
           * COMBINED + PRIMITIVE, alpha SHADE then COMBINED * ENVIRONMENT, in the fog othermode of aaxlu2fog. */
        {0x182c3f, 0x04d049d8, 0xfffe80, 0xf514f8ff}, /* antialiased translucent depth, fog (34 tasks from 3,344) */
        /* Segment 9 (the cases "open-clubdecal-*"): the combiner of the translucent row, (TEXEL0 -
           ENVIRONMENT) * SHADE + PRIMITIVE, alpha SHADE, with decal depth. */
        {0x082c3f, 0x00504e50, 0x127e24, 0x55fdf8fc}, /* decal depth, alpha blend (every task from 1,122 to 1,270) */
        /* Segment 9 (the cases "open-clubxlu-*"): TEXEL0 * SHADE, alpha SHADE, in the othermode of the
           translucent row. */
        {0x082c3f, 0x00504a50, 0x127e24, 0xfffff9fc}, /* translucent depth, alpha blend (622 tasks from 3,408) */
        /* Segment 9 (the cases "open-clubwhite-*"): colour 1, alpha TEXEL0 * ENVIRONMENT, in the othermode of the
           ff9bff rows. */
        {0x082caf, 0x00504350, 0xff9bff, 0xff377fbf}, /* coverage save, noise, white, alpha * ENVIRONMENT (3,019 tasks) */
        /* Segment 9 (the cases "open-clubenvdecal-*"): TEXEL0 * ENVIRONMENT, alpha TEXEL0 * ENVIRONMENT, in the
           othermode of the 121a24 ff37ffff decal row. */
        {0x082caf, 0x00404dd8, 0x129a25, 0xff37ffff}, /* antialiased decal depth, noise, TEXEL0 * ENVIRONMENT (78 tasks) */
        /* Hoverboard segment 10 (the cases "open-opa2tlutnoise-*", "open-opa2miptlut-*", "open-cvga2miptlut-*"
           and "open-aaxlu2miptlut-*"): the second cycle of aaxlu2tlut, (SHADE - ENVIRONMENT) * COMBINED +
           PRIMITIVE and alpha COMBINED * ENVIRONMENT, with noise and the TLUT bit. The first cycle is TEXEL0
           and alpha TEXEL0 * SHADE, or the two-cycle mip with LOD. The same 772 tasks draw the first three. */
        {0x18acaf, 0x0c192078, 0xff9880, 0xf514feff}, /* the othermode of ovf2envnoise (772 tasks, 5,025 to 18,054) */
        {0x19acaf, 0x0c192078, 0x26a080, 0x151492ff}, /* the same othermode with LOD, the mip combiner (772) */
        {0x19acaf, 0x0c193078, 0x26a080, 0x151492ff}, /* coverage times alpha, the coverage blend (772) */
        {0x19acaf, 0x0c1849d8, 0x26a080, 0x151492ff}, /* antialiased translucent depth (46 tasks, 5,085 to 17,550) */
        /* Hoverboard segment 10 from task 18,056 (the cases "open-aaopa1full-*"): the antialiased
           opaque surface of singleOpaque with full coverage in place of the clamp, (TEXEL0 -
           ENVIRONMENT) * SHADE + PRIMITIVE and alpha TEXEL0 * SHADE, with the TLUT bit. */
        {0x08ac3f, 0x00552278, 0x121824, 0x5531feff}, /* 28,213 tasks from 18,056; the stop of task 38,826 */
        /* The same segment (the cases "open-aaxlu1shadezu-*" and "decalzu-*"): TEXEL0 and alpha TEXEL0 in the othermode
           of aaxlu1noise with depth update. */
        {0x082caf, 0x005049f8, 0xffffff, 0xfffcf279}, /* 19,218 tasks from 21,670, among them task 38,826 */
        /* The same segment (the cases "open-opa1cut-*"): the masked row without the TLUT bit, over an RGBA16 tile. */
        {0x082c3f, 0x00553078, 0x127e24, 0x55fdf2f9}, /* 16,593 tasks from 18,056 */
        /* The cases "open-aaxlu2texenv-*": TEXEL0 * ENVIRONMENT, then (1 - ENVIRONMENT) * PRIMITIVE + COMBINED, with
           noise dither and the alpha blend in both cycles, so its first cycle reads the carried memory colour. */
        {0x182caf, 0x005049f8, 0x12fec3, 0xf5fff238}, /* 234 tasks from 22,776 */
        /* The cases "open-opa2mipcut-*": a two-cycle mip blend, then (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE, in
           the antialiased opaque surface with coverage times alpha, over a CI8 mip chain. */
        {0x19ac3f, 0x0c193078, 0x26a004, 0x15fc92f8}, /* 3,821 tasks from 18,056 */
        /* The cases "open-aaxlu2det-*": the two-cycle mip with detail and the TLUT, then SHADE * COMBINED, with
           noise dither and the antialiased translucent surface with depth update. */
        {0x1dacaf, 0x0c1849f8, 0x26a080, 0x1f1093ff}, /* 1,484 tasks from 36,815 */
        /* Hoverboard segment 10 (the cases "open-hbwhite-*"): colour 1 and alpha TEXEL0 *
           SHADE, in the othermode of the clubwhite and particle rows, over the game's I8 strip. */
        {0x082caf, 0x00504350, 0xff99ff, 0xff337fbf}, /* 182 tasks from 74,691 to 74,874 */
        /* Cog (the cases "open-cogdecal-*"): decal1alpha without the TLUT, TEXEL0 * SHADE in
           the othermode of clubdecal, over the game's RGBA32 32 x 32 and 16 x 16 clamped tiles. */
        {0x082c3f, 0x00504e50, 0x121824, 0xff33ffff}, /* 289 tasks from 99,831 to 100,390 */
        /* Segment 12 (the cases "open-texonlyenv-*"): TEXEL0 * ENVIRONMENT for colour and alpha, in the
           othermode of textureOnly with the TLUT on, over the game's CI4 and CI8 62 x 32 clamped tiles. */
        {0x08ac0f, 0x0f0a4004, 0x129a25, 0xff37ffff}, /* tasks from 1,149; the stop of task 1,309 */
        /* Segment 12 (the cases "open-fogxlu2zu-*"): aaxlu2fogzu (the 18ac3f 04d049f8)
           without the TLUT, over the game's IA8 32 x 32 and RGBA32 16 x 16 clamped tiles. */
        {0x182c3f, 0x04d049f8, 0xff9880, 0xf514feff}, /* tasks from 20,583; the stop of task 20,584 */
        /* Segment 11 (the cases "open-envxlu1-*"): ENVIRONMENT for colour, alpha TEXEL0 *
           ENVIRONMENT, in the othermode of aaxlu1noise, over the game's I8 64 x 64 clamped tile. */
        {0x082caf, 0x005049d8, 0xff9bff, 0xff36ff7f}, /* 5,252 tasks from 4,151 to 117,314 */
        /* Segment 12 (the cases "open-mipia8-*"): xlu2shade (19ac3f 0c184a50 / 26a004 1f1093ff)
           without the TLUT, over the game's IA8 mip chain of five wrapped tiles, 32 x 32 to 2 x 2. */
        {0x192c3f, 0x0c184a50, 0x26a004, 0x1f1093ff}, /* tasks from 20,583; the stop of task 20,621 */
        /* Segment 12 (the cases "open-decalenv12-*"): ovfxlu2env (182c3f 0c184a50 / 1219ff ff17fe3f)
           with decal depth, which is decal2envtlut (18ac3f 0c184e50) without the TLUT, over the game's IA8 64 x 64 and
           RGBA32 32 x 32 wrapped tiles. */
        {0x182c3f, 0x0c184e50, 0x1219ff, 0xff17fe3f}, /* 1,575 tasks from 20,795; the stop of task 21,763 */
        /* Segment 11 (the cases "open-envz11-*"): envBlend (082caf 005049d8 / 129a25
           ff37ffff, TEXEL0 * ENVIRONMENT for colour and alpha) with the depth update, which is the othermode of
           aaxlu1shadezu. */
        {0x082caf, 0x005049f8, 0x129a25, 0xff37ffff}, /* tasks from 25,157 */
        /* Segment 11 (the cases "open-fogmip11-*"): fogMips (19ac3f 04d12078 / 26a080 151492ff) with full
           coverage in place of the clamp (bit 0x200), the low word of the segment 11 K5 mode, over the game's RGBA8 mip
           chain of four wrapped tiles read through the TLUT. */
        {0x19ac3f, 0x04d12278, 0x26a080, 0x151492ff}, /* tasks from 23,426 */
        /* Segment 13 (the cases "open-decalmip13-*"): the accepted 19ac3f 0c184e50 / 26a004 151092ff
           without the TLUT, over the game's RGBA16 mip chain of five clamped tiles, 32 x 32 to 2 x 2. */
        {0x192c3f, 0x0c184e50, 0x26a004, 0x151092ff}, /* the stops of tasks 25,041 to 25,044 before camera_copyZRow */
        /* Segment 13 (the cases "open-lens13-*"): ENVIRONMENT for colour, alpha ENVIRONMENT * SHADE,
           in the othermode of aaxlu1noise. */
        {0x082caf, 0x005049d8, 0xffd9ff, 0xffb2ff7f}, /* the stop of task 1,650 */
        /* Segment 13 (the cases "open-opamip13-*"): opa2shade (19ac3f 0c192230 / 26a004 1f1093ff)
           without the TLUT, over the RGBA16 mip chain of decalmip13. */
        {0x192c3f, 0x0c192230, 0x26a004, 0x1f1093ff}, /* 3,043 tasks from 18,915; the trap-on stop of task 18,915 */
        /* Segment 13 (the cases "open-decalci13-*"): opa2mipshade (19ac3f 0c192078 / 26a004 1f9493ff)
           with decal depth and full coverage, over a CI8 mip chain of five wrapped tiles read through the TLUT. */
        {0x19ac3f, 0x0c184e50, 0x26a004, 0x1f9493ff}, /* 13,758 tasks from 18,915; the trap-on stop of task 18,915 */
        /* Segment 12 (the cases "open-seg12tri-*"): PRIMITIVE * TEXEL0, alpha PRIMITIVE * TEXEL1 (the next
           tile), then COMBINED, with two cycles, noise RGB dither and alpha dither off (the cases noise2rgb-*), in the
           othermode of the aadecal2 rows (19ac3f 0c184dd8), over the game's RGBA16 and I4 tile pairs, 32 x 32 and 16 x 16. */
        {0x182cbf, 0x0c184dd8, 0x30b5ff, 0xfffffe38}, /* 387 tasks from 23,195 */
        /* Segment 12 (the cases "open-seg12m3-*"): TEXEL0 * SHADE, alpha PRIMITIVE * TEXEL1 (the next
           tile), then COMBINED, with two cycles, magic-square RGB dither and pattern alpha dither, in the othermode of
           billboardMask (182c3f 0c184b50: translucent depth, coverage save, no antialiasing, image read, FORCE_BL), over
           the game's RGBA16 and I4 16 x 32 tile pair. */
        {0x182c0f, 0x0c184b50, 0x1235ff, 0xfffffe38}, /* 102 tasks from 23,199 */
        /* Segment 12 (the cases "open-xluci12-*"): decalci13 (19ac3f 0c184e50 / 26a004 1f9493ff) with
           translucent depth, which is xlu2shade (19ac3f 0c184a50 / 26a004 1f1093ff) with alpha SHADE * ENVIRONMENT,
           over the CI8 mip chain of decalci13. Segment 11 draws it too (543 tasks from 132,254). */
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x1f9493ff}, /* 10,928 tasks from 1,419; the trap-on stop of task 1,419 */
        /* Segment 13 (the cases "open-fogxlu13-*"): fogxlu2zu (182c3f 04d049f8 / ff9880 f514feff) without
           antialiasing, colour on coverage and the depth update, with full coverage, over the game's IA8 64 x 64 clamped
           tile. */
        {0x182c3f, 0x04d04a50, 0xff9880, 0xf514feff}, /* 448 tasks from 39,505 to 44,939 */
        /* Segment 14 (the cases "open-det14-*"): 19ac3f 0c184a50 / 26a004 151092ff with detail
           texturing, over the game's IA4 detail tile and CI4 mip chain. */
        {0x1dac3f, 0x0c184a50, 0x26a004, 0x151092ff}, /* 138 tasks from 7,084 to 9,372 (development survey) */
        /* Segment 14 (the cases "open-opaenv14-*"): the twoCycle row 19ac3f 0c192078 / 26a004 151092ff
           with alpha COMBINED * ENVIRONMENT in the second cycle. The blender takes alpha from coverage, so that alpha
           reaches no pixel. Over the game's CI4 mip chain (the tile words of ci4mip). */
        {0x19ac3f, 0x0c192078, 0x26a004, 0x151492ff}, /* 7,415 tasks from 12,276 to 21,243 (development survey) */
        /* Segment 14 (the cases "open-fogcvga14-*"): fog of k5 (182c3f 04d12078 / fffe80 f514f8ff) with
           coverage times alpha, over the game's I8 tile. */
        {0x182c3f, 0x04d13078, 0xfffe80, 0xf514f8ff}, /* 487 tasks from 29,335 to 31,312 (development survey) */
        /* Segment 14 (the cases "open-opa2envnz14-*"): opa2shadeenv (182c3f 0c192078 / 127fff
           ff17f83f) with noise dither in both paths, over the game's four I8 clamped tiles. */
        {0x182caf, 0x0c192078, 0x127fff, 0xff17f83f}, /* 103 tasks from 20,693 to 31,551 (bank and end arena) */
        /* The first multiplayer recording (the cases "open-cvga2mp-*" and "open-aaxlu2cvgamp-*"): cvga2noise and
           aaxlu2cvganoise with magic-square RGB dither and no alpha dither, over the game's CI4 and CI8 tiles (TLUT). */
        {0x18ac3f, 0x0c193078, 0x127fff, 0xff17f23f}, /* 1,335 tasks from 1,483 (trap-off survey) */
        {0x18ac3f, 0x0c1849d8, 0x127fff, 0xff17f23f}, /* 25 tasks from 1,476 (trap-off survey) */
        /* The second multiplayer recording (the cases "open-mipenv7-*"): mipia8's othermode (192c3f 0c184a50) with the
           two-cycle mip blend, then COMBINED and alpha COMBINED * ENVIRONMENT, over the game's RGBA32 mip chain of four
           clamped tiles, 32 x 16 to 4 x 2. */
        {0x192c3f, 0x0c184a50, 0x26a1ff, 0x1f14923f}, /* 559 tasks from 4,523 to 11,240 */
        /* The second multiplayer recording, match 4 (the cases "open-heistcut-*"): cutout without the TLUT bit,
           (TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE and alpha TEXEL0, over the game's RGBA16 32 x 64 clamped tile. */
        {0x082c3f, 0x0f0a3238, 0x127e24, 0x55fdf2f9}, /* 277 tasks from 21,152 to 22,146 */
        /* The second multiplayer recording, the beam (the cases "open-beam46-*"): ovfxlu2envnoise's two-cycle noise
           othermode with the coverage save, a depth compare without update and no antialiasing; ENVIRONMENT and alpha
           TEXEL0 * ENVIRONMENT, then COMBINED and alpha COMBINED * SHADE, over the game's I8 128 x 32 wrapped tile. */
        {0x182caf, 0x0c184350, 0xff9bff, 0xff12fe3f}, /* 28 tasks from 37,810 to 37,837 (334 triangles) */
        /* The player menu of the multiplayer start screen (the cases "open-menuprim-*"): the othermode of alphaPrim and
           shadeBlend with aadecal1's combiner, PRIMITIVE and alpha TEXEL0 * PRIMITIVE, over the game's RGBA32 16 x 64
           clamped tile. */
        {0x082c0f, 0x00504b50, 0xff97ff, 0xff2dfeff}, /* two triangles of task 1,570 (a scripted four-player start) */
    };
    int open = noDepth || depthWords || shadeTwoCycle || shadeOnly;
    for (unsigned i = 0; i < sizeof opened / sizeof opened[0]; i++)
        open |= high == opened[i][0] && r->modeLow == opened[i][1] &&
                (r->combineHigh&0xffffff) == opened[i][2] && r->combineLow == opened[i][3];
    if (!open && !billboardMask && !cutout && !textureOnly && !shadeTextureEnv && !alphaMips && !envBlend && !alphaPrim && !shadeBlend && !particle && !k5 && !masked && !shadePrim && !silhouette && !receiver && !tintedBlend && !transparent && !decal && !twoCycle && !fogMips && !fogOpaque && !singleOpaque && ((r->modeHigh&0xffffff)!=0x082c3f || r->modeLow!=0x00552078 ||
        (r->combineHigh&0xffffff)!=0x121824 || r->combineLow!=0xff33ffff))
        return "triangle cycle or combiner";
    if ((!silhouette && (!r->color || (!textureOnly && !shadeTextureEnv && !r->depth) || !r->coverage || !r->sample)) ||
        !r->stride ||
        r->right>r->stride || r->bottom>r->capacity/r->stride) return "triangle surface";
    return NULL;
}

int port_rasterDevelopmentGate(const char *error) {
    return !strcmp(error, "triangle cycle or combiner") || !strcmp(error, "triangle K5 othermode");
}

int port_rasterDevelopmentFeature(const char *error) {
    static const char *const structural[] = {
        "triangle copy or fill cycle", "triangle without shade coefficients", "8-bit target with depth",
        "depth update without depth words",
    };
    for (unsigned i = 0; i < sizeof structural / sizeof structural[0]; i++)
        if (!strcmp(error, structural[i])) return 0;
    return 1;
}

const char *port_rasterDevelopmentSurface(const PortRaster *r, const RasterMode *m) {
    int noisy = m->rgbDither == DITHER_NOISE || m->alphaDither == ALPHA_DITHER_NOISE;
    int texels = m->usesTexel0 || m->usesTexel1;
    if (!r->stride || r->right > r->stride || r->bottom > r->capacity / r->stride) return "triangle surface";
    if (noisy && !r->noise) return "triangle surface";
    if (texels && !r->sample) return "triangle surface";
    if (m->target8) return NULL;
    if (!r->color || !r->coverage) return "triangle surface";
    if ((m->depthCompare || m->depthUpdate) && !r->depth) return "triangle surface";
    return NULL;
}
