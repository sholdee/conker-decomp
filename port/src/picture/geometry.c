/* Fixed-point geometry of the Conker F3DEX2 family. DMEM addresses in the
   comments identify the quantities measured by the graphics-task probe. */
#include "geometry.h"
#include <limits.h>
#include <string.h>

static uint16_t half(const uint8_t *p, int be) {
    uint16_t value;
    if (be) return ((uint16_t)p[0] << 8) | p[1];
    memcpy(&value, p, sizeof(value));
    return value;
}

static uint32_t word(const uint8_t *p, int be) {
    uint32_t value;
    if (be) return ((uint32_t)half(p, 1) << 16) | half(p + 2, 1);
    memcpy(&value, p, sizeof(value));
    return value;
}

static int32_t sat32(int64_t a) {
    return a > INT32_MAX ? INT32_MAX : a < INT32_MIN ? INT32_MIN : (int32_t)a;
}

static int16_t sat16(int32_t a) {
    return a > INT16_MAX ? INT16_MAX : a < INT16_MIN ? INT16_MIN : (int16_t)a;
}

/* Signed Q16 multiplication. The low halves multiply and truncate before
   the signed high halves accumulate, as in the matrix/viewport pipelines. */
static int32_t mulAccum(int32_t a, int32_t b, int64_t acc) {
    int64_t full = acc + (((int64_t)a * b) >> 16);
    int64_t partial = full - (int64_t)(a >> 16) * (b >> 16) * 65536;
    return (int32_t)(((uint32_t)sat32(full) & 0xffff0000u) | (uint16_t)sat32(partial));
}

static int32_t mul(int32_t a, int32_t b) {
    return mulAccum(a, b, 0);
}

/* A leading-one exponent and nine mantissa bits address the RSP divider. The ROM mantissa is the rounded integer
   reciprocal of that bin. ares (ISC license) has the same formula: see THIRD_PARTY.md. */
static int32_t reciprocal(int32_t value) {
    if (value == 0) return INT32_MAX;
    if (value == -32768) return -65536;
    uint32_t sign = value < 0 ? UINT32_MAX : 0;
    uint32_t mag = (uint32_t)value ^ sign;
    if (value < 0 && value > -32768) mag++;
    unsigned shift = (unsigned)__builtin_clz(mag);
    unsigned bin = ((mag << shift) >> 22) & 511;
    uint32_t mantissa = bin ? (uint32_t)((((UINT64_C(1) << 34) / (512 + bin)) + 1) >> 8) : 131071;
    return (int32_t)(((mantissa << 14) >> (31 - shift)) ^ sign);
}

static int32_t refined(int32_t x) {
    int32_t r = reciprocal(x);
    return mul(r, sat32(4 * (INT64_C(65536) - mul(x, r))));
}

static void matrixProduct(int32_t out[16], const int32_t a[16], const int32_t b[16]) {
    int32_t result[16];
    for (unsigned r = 0; r < 4; r++) {
        for (unsigned c = 0; c < 4; c++) {
            int64_t sum = 0;
            for (unsigned k = 0; k < 4; k++)
                sum += ((int64_t)a[r * 4 + k] * b[k * 4 + c]) >> 16;
            result[r * 4 + c] = sat32(sum);
        }
    }
    memcpy(out, result, sizeof(result));
}

static void project(const PortGeometry *g, PortGeomVertex *v) {
    int32_t w = v->clip[3];
    v->invW = refined(mul(w, g->persp));
    int32_t inv = w < 0 ? (int32_t)(0x7fff0000u | (uint16_t)v->invW) : v->invW;
    for (unsigned i = 0; i < 3; i++) {
        int scale = i == 1 ? -g->viewport[i] : g->viewport[i];
        int32_t normalized = mul(mul(v->clip[i], inv), g->persp);
        int32_t screen = sat32((int64_t)normalized * scale + g->viewport[4 + i] * INT64_C(65536));
        if (i < 2) v->xy[i] = (int16_t)(screen >> 16);
        else v->z = screen < 0 ? (uint16_t)screen : screen;
    }
}

/* Reciprocal square root used to rotate a light into model space. The mantissa
   covers two exponent parities and eight fractional bits. */
static int32_t inverseSqrt(uint32_t length) {
    if (!length) return INT32_MAX;
    unsigned exponent = 31 - (unsigned)__builtin_clz(length);
    unsigned bin = (unsigned)(((uint64_t)length*256)>>exponent) << (exponent & 1);
    uint64_t squared = (UINT64_C(1)<<42) / bin;
    unsigned root = 0;
    for (unsigned bit=65536;bit;bit>>=1) {
        unsigned trial = root | bit;
        if ((uint64_t)trial*trial <= squared) root = trial;
    }
    return (int32_t)((root << 14) >> (exponent/2));
}

static void lightDirection(const PortGeometry *g, unsigned light, int dir[3]) {
    int32_t rotated[3];
    uint32_t length = 0;
    for (unsigned i=0;i<3;i++) {
        int64_t sum=0;
        for (unsigned j=0;j<3;j++)
            sum+=(int64_t)g->model[g->depth][4*i+j] * (int8_t)g->light[light][8+j] * 256;
        rotated[i]=(int32_t)(sum>>16);
        length+=(uint32_t)mul(rotated[i],rotated[i]);
    }
    int32_t inv=inverseSqrt(length);
    for (unsigned i=0;i<3;i++)
        dir[i]=sat16(sat32((int64_t)mul(rotated[i],inv)*256)>>16)>>8;
}

static int normalDot(const int normal[3], const int dir[3]) {
    return normal[0]*dir[0] + normal[1]*dir[1] + normal[2]*dir[2];
}

static int pointStrength(const PortGeometry *g, const PortGeomVertex *v, unsigned index) {
    int64_t distance = 0;
    for (unsigned k=0; k<3; k++) {
        int32_t scale = (int32_t)((uint32_t)g->lightScale[0][k] << 16 | g->lightScale[1][k]);
        int integer = sat16((v->clip[k] >> 16) + (int16_t)g->lightScale[2][k]);
        int32_t clip = (int32_t)((uint32_t)integer << 16 | (uint16_t)v->clip[k]);
        int view = mul(clip, scale) >> 16;
        int delta = sat16(view - (int16_t)half(&g->light[index][32+2*k], 1));
        distance += delta*delta;
    }
    return mul(reciprocal(sat32(distance)),g->light[index][12]*4096);
}

/* Sets (unknown) or clears the marks of bytes [offset, offset + count) of the light records. */
static void markLight(PortGeometry *g, unsigned offset, unsigned count, int unknown) {
    for (unsigned b = offset; b < offset + count && b < sizeof(g->light); b++) {
        uint64_t bit = (uint64_t)1 << (b % 48);
        if (unknown) g->lightUnknown[b / 48] |= bit;
        else g->lightUnknown[b / 48] &= ~bit;
    }
}

/* The bytes [first, first + count) of a record, as a mask of lightUnknown. */
static uint64_t lightBytes(unsigned first, unsigned count) {
    return (((uint64_t)1 << count) - 1) << first;
}

/* A lit vertex load reads these record bytes (vertices, lightDirection, pointStrength), for lights = L:
   - records 0 and 1 (the look-at), bytes 8 to 10, with texture generation (mode 0x40000);
   - the point lights, records 2 to L: bytes 0 to 2, 12 and 32 to 37, and 8 to 10 in an actor build with mode
     0x400000;
   - the directional light, record L + 1, in an actor build: bytes 0 to 2 and 8 to 10;
   - the ambient, record L + 2: bytes 0 to 2.
   The directions of the other records are computed but not used. Returns NULL when none of these bytes is marked
   unknown. */
static const char *litBytesKnown(const PortGeometry *g, int actor) {
    unsigned lights = g->lights;
    for (unsigned r = 0; r <= lights + 2 && r < 16; r++) {
        uint64_t used = 0;
        if (r < 2) {
            if (g->mode & 0x40000) used = lightBytes(8, 3);
        } else if (r <= lights) {
            used = lightBytes(0, 3) | lightBytes(12, 1) | lightBytes(32, 6);
            if (actor && (g->mode & 0x400000)) used |= lightBytes(8, 3);
        } else if (r == lights + 1) {
            if (actor) used = lightBytes(0, 3) | lightBytes(8, 3);
        } else {
            used = lightBytes(0, 3);
        }
        if (g->lightUnknown[r] & used) return "light byte past the source";
    }
    return NULL;
}

static const char *vertices(PortGeometry *g, uint32_t w0, const uint8_t *p, int be) {
    unsigned end = (w0 >> 1) & 127, count = (w0 >> 12) & 255;
    if (!count || end > 32 || end < count) return "vertex cache range";
    int dir[16][3] = {{0}};
    int lit = (g->mode & 0x20000) != 0;
    int actor = g->ucode < 4;
    /* The BS builds (1 and 5) add the lights to colour times ambient and
       skip the final colour multiply. Build 1 does so only without bit
       0x400000 (docs/formats/gfx-ucode.md, rule 7). */
    int additive = (g->ucode & 1) && !(actor && (g->mode & 0x400000));
    if (lit && (!g->lights || g->lights > 13 || !(g->lights & 1))) return "light count";
    if (lit) {
        const char *err = litBytesKnown(g, actor);
        if (err) return err;
    }
    if (lit && (actor || (g->mode & 0x40000))) {
        unsigned directions = actor ? g->lights+2 : 2;
        for (unsigned i=0; i<directions; i++) lightDirection(g,i,dir[i]);
    }
    matrixProduct(g->combined, g->model[g->depth], g->proj);
    for (unsigned i = end - count; i < end; i++, p += 16) {
        PortGeomVertex *v = &g->vertex[i];
        for (unsigned c = 0; c < 4; c++) {
            int64_t sum = g->combined[12 + c];
            for (unsigned k = 0; k < 3; k++)
                sum += (int64_t)(int16_t)half(p + 2*k, be) * g->combined[4*k + c];
            int64_t partial = sum - (int64_t)(int16_t)half(p + 4, be) * (g->combined[8+c] >> 16) * 65536;
            v->clip[c] = (int32_t)(((uint32_t)sat32(sum) & 0xffff0000u) | (uint16_t)sat32(partial));
        }
        v->rgba = word(p + 12, 1);
        int normal[3] = {g->normals[2*i], g->normals[2*i+1], (int8_t)half(p+6,be)};
        if (lit && !(half(p+6,be) & 0x8000)) {
            unsigned directional = g->lights+1, ambient = g->lights+2;
            int dot = actor ? normalDot(normal,dir[directional]) : 0;
            /* The unsigned dot product saturates to 0xffff on overflow.
               The following signed color multiply reads that lane as -1. */
            int diffuse = dot < 0 ? 0 : dot >= 16384 ? -1 : 2*dot;
            int intensity[3];
            for (unsigned k=0;k<3;k++) {
                int base = g->light[ambient][k]*128;
                /* Rule 7: VMULU of the ambient and the vertex colour, both
                   bytes << 7 (build 1 0x1418, build 5 0x13E8). */
                if (additive) base = (int)(((int64_t)p[12+k]*128*base*2 + 32768) >> 16);
                intensity[k] = actor ? sat16((int)(((int64_t)base*65534 + 32768 +
                                        (int64_t)g->light[directional][k]*256*diffuse)>>16)) : base;
            }
            for (unsigned light=directional; light>2;) {
                int contribution[3] = {0};
                for (unsigned pair=0; pair<2; pair++) {
                    light--;
                    const uint8_t *record = g->light[light];
                    int strength = pointStrength(g,v,light);
                    int nl = 32768;
                    if (actor && (g->mode & 0x400000)) {
                        int dot = normalDot(normal,dir[light])*2;
                        nl = dot < 0 ? 0 : dot > 32767 ? 32767 : dot;
                    }
                    for (unsigned k=0;k<3;k++) {
                        int max = record[k]*128;
                        int amount = (int)(((int64_t)max * strength)>>16);
                        if (amount > max) amount = max;
                        contribution[k] += amount*nl;
                    }
                }
                for (unsigned k=0;k<3;k++) {
                    intensity[k] = actor && (g->mode & 0x400000) ?
                        sat16((int)(((int64_t)intensity[k]*32767 + contribution[k]+16384)>>15)) :
                        sat16(intensity[k]+((contribution[k]+16384)>>15));
                }
            }
            /* SUV stores the low byte of each lane >> 7, also of a negative
               lane (an overflowed directional term). Rule 7 skips the
               colour multiply. */
            v->rgba = p[15];
            for (unsigned k=0;k<3;k++) {
                int lane = additive ? intensity[k]>>7 : (p[12+k]*intensity[k]+128)>>15;
                v->rgba |= (uint32_t)(lane & 255) << (24-8*k);
            }
        }
        if (lit && (g->mode & 0x40000) && !actor) {
            /* The BG lighting overlay loads its texgen normal from Vtx.cn. */
            for (unsigned c=0; c<3; c++) normal[c] = (int8_t)p[12+c];
        }
        for (unsigned k=0; k<2; k++) {
            int raw = (int16_t)half(p+8+2*k,be);
            if (lit && (g->mode & 0x40000)) {
                if (g->mode & 0x80000) return "generated coordinate mode";
                raw = 16384 + (sat16(normalDot(normal,dir[k])*2)>>1);
            }
            v->st[k] = (int16_t)((raw*(int32_t)g->texScale[k])>>16);
        }
        project(g, v);
        g->valid |= 1u << i;
    }
    return NULL;
}

static int32_t slope(int32_t dx, int32_t dy) {
    int32_t result = mul(dx * 4096, mul(reciprocal(dy), 32));
    int32_t integer = result >> 16;
    if (integer < -257) {
        /* The microcode adds the negative excess beyond -257 once more
           before packing the slope. This also applies to steep sloping edges. */
        integer = sat16(2*integer+257);
    }
    if (integer > 256) integer = 256;
    return integer * 65536 + (uint16_t)result;
}

static int32_t edgeStart(int16_t x, int16_t y, int32_t dxdy) {
    int32_t limited = dxdy & ~7;
    return x * 16384 - (limited / 4) * (y & 3);
}

static void packLane(uint32_t *out, unsigned lane, int32_t value) {
    unsigned shift = lane % 2 ? 0 : 16;
    out[lane / 2] |= ((uint32_t)value >> 16) << shift;
    out[4 + lane / 2] |= (uint32_t)(uint16_t)value << shift;
}

static int32_t winding(const PortGeomVertex *a, const PortGeomVertex *b, const PortGeomVertex *c) {
    return sat32((int64_t)sat16(b->xy[0]-a->xy[0])*sat16(c->xy[1]-a->xy[1]) -
                 (int64_t)sat16(c->xy[0]-a->xy[0])*sat16(b->xy[1]-a->xy[1]));
}

static const char *setup(const PortGeometry *g, const PortGeomVertex *a, const PortGeomVertex *b,
                         const PortGeomVertex *c, PortTriangleEmit emit, void *ctx) {
    int32_t cross = winding(a,b,c);
    if (!cross || (cross < 0 && (g->mode & 0x200)) || (cross > 0 && (g->mode & 0x400))) return NULL;
    const PortGeomVertex *lo = a->xy[1] < b->xy[1] ? a : b;
    const PortGeomVertex *hi = lo == a ? b : a;
    const PortGeomVertex *v[3];
    v[0] = lo->xy[1] >= c->xy[1] ? c : lo;
    lo = v[0] == c ? lo : c;
    v[1] = lo->xy[1] < hi->xy[1] ? lo : hi;
    v[2] = v[1] == lo ? hi : lo;
    int dxm=sat16(v[1]->xy[0]-v[0]->xy[0]), dym=sat16(v[1]->xy[1]-v[0]->xy[1]);
    int dxb=sat16(v[2]->xy[0]-v[0]->xy[0]), dyb=sat16(v[2]->xy[1]-v[0]->xy[1]);
    int32_t area = sat32((int64_t)dym*dxb - (int64_t)dyb*dxm);
    int32_t r = reciprocal(area);
    int32_t invArea = mul(r, sat32(16 * (INT64_C(65536) - mul(area,r))));
    int32_t major = slope(dxb,dyb), upper = slope(dxm,dym);
    uint32_t out[44] = {0};
    unsigned shade = (g->mode & 4) != 0, texture=(g->texture & 2) != 0, zbuffer=g->mode & 1;
    unsigned op = 0xc8 | (shade * 4) | (texture * 2) | zbuffer;
    out[0] = (op << 24) | ((uint32_t)(area < 0) << 23) | ((g->texture & 0x3f00) << 8) | (uint16_t)v[2]->xy[1];
    out[1] = ((uint32_t)(uint16_t)v[1]->xy[1] << 16) | (uint16_t)v[0]->xy[1];
    out[2] = (uint32_t)(v[1]->xy[0]*16384);
    out[3] = (uint32_t)slope(sat16(v[2]->xy[0]-v[1]->xy[0]),sat16(v[2]->xy[1]-v[1]->xy[1]));
    out[4] = (uint32_t)edgeStart(v[0]->xy[0],v[0]->xy[1],major);
    out[5] = (uint32_t)major;
    out[6] = (uint32_t)edgeStart(v[0]->xy[0],v[0]->xy[1],upper);
    out[7] = (uint32_t)upper;
    int32_t maxInv = v[0]->invW;
    for (unsigned i=1;i<3;i++) if (v[i]->invW>maxInv) maxInv=v[i]->invW;
    int32_t norm[3];
    for (unsigned i=0;i<3;i++) norm[i]=mul(v[i]->invW,reciprocal(maxInv));
    for (unsigned lane=0;lane<8;lane++) {
        if ((lane<4 && !shade) || (lane>=4 && !texture && !(lane==7 && zbuffer))) continue;
        int32_t attr[3];
        for (unsigned i=0;i<3;i++) {
            if (lane < 4) {
                uint32_t color = ((g->mode & 0x200000) || lane==3) ? v[i]->rgba : a->rgba;
                attr[i] = ((color >> (24-8*lane)) & 255)*65536+32768;
            } else if (lane == 7) attr[i]=v[i]->z;
            else attr[i] = sat32((int64_t)(lane==6 ? 32767 : v[i]->st[lane-4])*norm[i]);
        }
        int32_t am=sat32((int64_t)attr[1]-attr[0]), ab=sat32((int64_t)attr[2]-attr[0]);
        int32_t dx=mul((int32_t)(((int64_t)ab*dym-(int64_t)am*dyb)>>16),invArea);
        int32_t yNumerator=(int32_t)(((int64_t)am*dxb-(int64_t)ab*dxm)>>16);
        int32_t dy=mul(yNumerator,invArea);
        /* The edge derivative accumulates dx * dx/dy onto the wide y
           derivative still in the RSP accumulator. Its stored halves may have
           saturated independently when the triangle is narrow. */
        int64_t accumulatedY=((int64_t)yNumerator*invArea)>>16;
        int32_t de=mulAccum(dx,major,accumulatedY);
        int32_t fraction = -(v[0]->xy[1]&3) * 16384;
        int32_t start=mulAccum(de,fraction,attr[0]);
        if (lane<4 || texture) {
            uint32_t *dst=out+8+(lane>=4 && shade ? 16 : 0);
            packLane(dst,lane&3,start);
            packLane(dst+2,lane&3,dx);
            packLane(dst+8,lane&3,de);
            packLane(dst+10,lane&3,dy);
        }
        if (lane==7 && zbuffer) {
            uint32_t *dst=out+8+16*(shade+texture);
            /* Z keeps five more fractional bits than the other attributes.
               The low half is stored before the high half can saturate. */
            const int32_t scale = 32 * 65536;
            uint32_t extra = ((uint32_t)de * (uint16_t)fraction >> 11) & 31;
            dst[0]=(uint32_t)mulAccum(start,scale,extra);
            dst[1]=(uint32_t)mul(dx,scale);
            dst[2]=(uint32_t)mul(de,scale);
            dst[3]=(uint32_t)mul(dy,scale);
        }
    }
    return emit ? emit(ctx,out,8+16*(shade+texture)+4*zbuffer) : "triangle sink";
}

/* The last two planes cut W (near Z in the non-NoN builds) and far Z.
   The other four use the guard-band ratio written by G_MW_CLIP. */
static int32_t distance(const PortGeometry *g, const PortGeomVertex *v, unsigned plane, int guard) {
    int32_t w=v->clip[3];
    if (plane==5) return (g->ucode & 2) ? sat32((int64_t)v->clip[2]+w) : w;
    if (plane==4) return sat32((int64_t)v->clip[2]-w);
    int ratio=guard ? g->ratio[plane] : (plane<2 ? 1 : -1);
    return sat32((int64_t)v->clip[plane&1] + (int64_t)w*ratio);
}

static int outside(const PortGeometry *g, const PortGeomVertex *v, unsigned plane, int guard) {
    int32_t d=distance(g,v,plane,guard);
    return plane>=2 && plane<=4 ? d>=0 : d<=0;
}

static PortGeomVertex cut(const PortGeometry *g, const PortGeomVertex *in,
                          const PortGeomVertex *out, unsigned plane) {
    PortGeomVertex v={0};
    int32_t d=distance(g,in,plane,1);
    int32_t den=sat32((int64_t)d-distance(g,out,plane,1));
    int32_t scale=sat32((int64_t)reciprocal(den)*(den<0 ? -2 : 2));
    if ((uint32_t)scale>65535) scale=65535;
    int32_t t=mul(mul(d,refined(mul(den,scale))),scale);
    if(t<1) t=1;
    if(t>65535) t=65535;
    int32_t keep=65536-t;
    for(unsigned i=0;i<4;i++) {
        v.clip[i]=sat32(((int64_t)out->clip[i]*t>>16) + ((int64_t)in->clip[i]*keep>>16));
        unsigned shift=8*i;
        int64_t color=((out->rgba>>shift)&255)*t+((in->rgba>>shift)&255)*keep;
        v.rgba|=(uint32_t)(color>>16)<<shift;
    }
    for(unsigned i=0;i<2;i++)
        v.st[i]=(int16_t)(((int64_t)out->st[i]*t+(int64_t)in->st[i]*keep)>>16);
    project(g,&v);
    return v;
}

static const char *triangle(const PortGeometry *g, unsigned i, unsigned j, unsigned k,
                            PortTriangleEmit emit, void *ctx) {
    if (i>=32 || j>=32 || k>=32 || !(g->valid & (1u<<i)) ||
        !(g->valid & (1u<<j)) || !(g->valid & (1u<<k))) return "triangle vertex cache";
    PortGeomVertex poly[2][12];
    poly[0][0]=g->vertex[i]; poly[0][1]=g->vertex[j]; poly[0][2]=g->vertex[k];
    for(unsigned p=0;p<6;p++) {
        if(outside(g,&poly[0][0],p,0) && outside(g,&poly[0][1],p,0) &&
           outside(g,&poly[0][2],p,0)) return NULL;
    }
    unsigned side=0,n=3;
    for(int p=5;p>=0;p--) {
        PortGeomVertex *src=poly[side], *dst=poly[1-side];
        const PortGeomVertex *prev=&src[n-1];
        int prevOut=outside(g,prev,p,1);
        unsigned next=0;
        for(unsigned idx=0;idx<n;idx++) {
            const PortGeomVertex *cur=&src[idx];
            int curOut=outside(g,cur,p,1);
            if(curOut!=prevOut) {
                if(next>=12) return "clip polygon extent";
                dst[next++]=curOut ? cut(g,prev,cur,p) : cut(g,cur,prev,p);
            }
            if(!curOut) {
                if(next>=12) return "clip polygon extent";
                dst[next++]=*cur;
            }
            prev=cur;
            prevOut=curOut;
        }
        if(next<3) return NULL;
        n=next;
        side=1-side;
    }
    for(unsigned idx=0;idx+2<n;idx++) {
        int rejected=0;
        for(unsigned p=0;p<6;p++)
            if(outside(g,&poly[side][idx],p,0) && outside(g,&poly[side][idx+1],p,0) &&
               outside(g,&poly[side][n-1],p,0)) rejected=1;
        if(rejected) continue;
        const char *err=setup(g,&poly[side][idx],&poly[side][idx+1],&poly[side][n-1],emit,ctx);
        if(err) return err;
    }
    return NULL;
}

/* A load that ends inside a big-endian halfword replaces its high byte. */
static uint16_t loadHalf(const uint8_t *data, unsigned size, unsigned at, uint16_t old) {
    if (size <= at) return old;
    if (size == at + 1) return (uint16_t)(data[at] << 8 | (old & 0xff));
    return half(data + at, 1);
}

static void loadBytes(const uint8_t *data, unsigned size, unsigned at, void *dst, unsigned bytes) {
    if (size > at) memcpy(dst, data + at, size - at < bytes ? size - at : bytes);
}

void port_geometryLoadUcode(PortGeometry *g, unsigned ucode, const uint8_t *data, unsigned size) {
    g->ucode = ucode;
    /* The load (ucode 0x1028-0x105C, the same in builds 0, 1, 4 and 5) copies
       the text to IMEM 0x1080 and the data from offset 0x180 to DMEM 0x180, up
       to the command's length. The new build starts at 0x1084 and changes no
       field of this state. DMEM below 0x180 survives: the matrices, the
       perspective normalisation (0x0DC), the viewport (0x0E0) and the matrix
       stack pointer (0x0F4). The game's load of 0x800 bytes also writes
       vertex slots 0 to 8 (DMEM 0x6B8-0x7FF) with the RDRAM bytes after the
       0x6C0 bytes of data. This state keeps those slots. */
    if (!data || size <= 0x180) return;
    if (size > PORT_GEOMETRY_UCODE_DATA) size = PORT_GEOMETRY_UCODE_DATA;
    /* The ratio is the w factor of each eight-byte clip plane. */
    for (unsigned i = 0; i < 4; i++)
        g->ratio[i] = (int16_t)loadHalf(data, size, 0x186 + 8*i, (uint16_t)g->ratio[i]);
    for (unsigned i = 0; i < 3; i++)
        for (unsigned k = 0; k < 8; k++)
            g->lightScale[i][k] = loadHalf(data, size, 0x1d0 + 16*i + 2*k, g->lightScale[i][k]);
    /* NUMLIGHT stores the light count in bytes. */
    if (size > 0x23e) g->lights = loadHalf(data, size, 0x23e, (uint16_t)(g->lights * 48)) / 48;
    if (size > 0x24e) g->texture = loadHalf(data, size, 0x24e, (uint16_t)g->texture);
    for (unsigned i = 0; i < 2; i++)
        g->texScale[i] = loadHalf(data, size, 0x250 + 2*i, g->texScale[i]);
    g->mode = (uint32_t)loadHalf(data, size, 0x254, (uint16_t)(g->mode >> 16)) << 16 |
              loadHalf(data, size, 0x256, (uint16_t)g->mode);
    /* Light records 0 to 13. Records 14 and 15 would be DMEM 0x500-0x55F:
       the overlay table, the normals and the G_MOVEMEM table, which this
       state does not share. No light count of the game reaches them. */
    loadBytes(data, size, 0x260, g->light, 14*48);
    if (size > 0x260) markLight(g, 0, size - 0x260 < 14*48 ? size - 0x260 : 14*48, 0);
    loadBytes(data, size, 0x510, g->normals, sizeof(g->normals));
}

void port_geometryInit(PortGeometry *g, unsigned ucode) {
    memset(g, 0, sizeof(*g));
    g->mode = 0x800000;
    g->ucode = ucode;
    g->ratio[0] = g->ratio[1] = 2;
    g->ratio[2] = g->ratio[3] = -2;
}

unsigned port_geometryPayloadSize(uint32_t w0) {
    switch (w0 >> 24) {
    case 1: return ((w0 >> 12) & 255) * 16;
    case 0xda: return 64;
    case 0xdc: return (((w0 >> 19) & 31) + 1) * 8;
    default: return 0;
    }
}

/* G_MOVEMEM of light records: the first `readable` of the `bytes` bytes at p load at offset (the positions,
   bytes 32 to 47 of a record, as big-endian halves), and the rest are marked unknown. */
static const char *moveLight(PortGeometry *g, unsigned offset, const uint8_t *p, unsigned bytes, int be,
                             unsigned readable) {
    if (offset+bytes > sizeof(g->light)) return "light extent";
    uint8_t *dest=(uint8_t *)g->light+offset;
    memcpy(dest,p,readable);
    if (!be) for (unsigned off=0;off+1<readable;off+=2) {
        if ((offset+off)%48 < 32) continue;
        uint16_t value=half(p+off,0);
        dest[off]=(uint8_t)(value>>8);
        dest[off+1]=(uint8_t)value;
    }
    markLight(g, offset, readable, 0);
    markLight(g, offset + readable, bytes - readable, 1);
    return NULL;
}

const char *port_geometryLightPart(PortGeometry *g, uint32_t w0, const void *payload, int be, unsigned readable) {
    unsigned bytes = port_geometryPayloadSize(w0);
    if (w0 >> 24 != 0xdc || (w0 & 255) != 10 || !payload || !readable || readable >= bytes || (readable & 1))
        return "light move part";
    return moveLight(g, ((w0 >> 8) & 255) * 8, payload, bytes, be, readable);
}

const char *port_geometryCommand(PortGeometry *g, uint32_t w0, uint32_t w1, const void *payload,
                                 int be, PortTriangleEmit emit, void *ctx) {
    const uint8_t *p = payload;
    unsigned bytes = port_geometryPayloadSize(w0);
    if (bytes && !p) return "geometry payload";
    if ((w0>>24)>=16 && (w0>>24)<32) {
        unsigned packed[] = {w1>>15, w1, w0, ((w0>>15)<<2) | (w1>>30)};
        for (unsigned i=0;i<4;i++) {
            unsigned t=packed[i];
            const char *err=triangle(g,(t>>10)&31,(t>>5)&31,t&31,emit,ctx);
            if (err) return err;
        }
        return NULL;
    }
    switch (w0 >> 24) {
    case 5:
    case 6:
    case 7: {
        if (w0 >> 24 != 5) {
            const char *err=triangle(g,(w1>>17)&127,(w1>>9)&127,(w1>>1)&127,emit,ctx);
            if (err) return err;
        }
        return triangle(g,(w0>>17)&127,(w0>>9)&127,(w0>>1)&127,emit,ctx);
    }
    case 1: return vertices(g, w0, p, be);
    case 2: {
        /* G_MODIFYVTX stores w1 at the attribute's offset in the cache entry:
           shade 0x10, s and t 0x14, screen x and y 0x18, screen z 0x1c. The
           microcode changes nothing else, not even the clip flags. */
        unsigned index = w0 & 65535;
        if ((index & 1) || index >= 64) return "modified vertex index";
        PortGeomVertex *v = &g->vertex[index / 2];
        switch ((w0 >> 16) & 255) {
        case 0x10: v->rgba = w1; return NULL;
        case 0x14: v->st[0] = (int16_t)(w1 >> 16); v->st[1] = (int16_t)w1; return NULL;
        case 0x18: v->xy[0] = (int16_t)(w1 >> 16); v->xy[1] = (int16_t)w1; return NULL;
        case 0x1c: v->z = (int32_t)w1; return NULL;
        default: return "modified vertex attribute";
        }
    }
    case 0xda: {
        int32_t m[16];
        for (unsigned i = 0; i < 16; i++) {
            unsigned off = (i / 2)*4, shift = i % 2 ? 0 : 16;
            m[i] = (int32_t)(((word(p+off, be) >> shift) << 16) |
                             ((word(p+32+off, be) >> shift) & 65535));
        }
        if (!(w0 & 5)) {
            if (g->depth >= 10) return "model matrix stack overflow";
            memcpy(g->model[g->depth+1], g->model[g->depth], sizeof(m));
            g->depth++;
        }
        int32_t *dst = w0 & 4 ? g->proj : g->model[g->depth];
        if (w0 & 2) memcpy(dst, m, sizeof(m));
        else matrixProduct(dst, m, dst);
        return NULL;
    }
    case 0xd8:
        if ((w1 & 63) || w1 / 64 > g->depth) return "model matrix stack underflow";
        g->depth -= w1 / 64;
        return NULL;
    case 0xdc: {
        unsigned offset = ((w0 >> 8) & 255) * 8;
        switch (w0 & 255) {
        case 8:
            if (bytes != 16 || offset) return "viewport extent";
            for (unsigned i=0;i<8;i++) g->viewport[i]=(int16_t)half(p+2*i,be);
            return NULL;
        case 10: return moveLight(g, offset, p, bytes, be, bytes);
        case 14:
            if (offset+bytes > sizeof(g->normals)) return "normal extent";
            memcpy(g->normals+offset,p,bytes);
            return NULL;
        default: return "move memory";
        }
    }
    case 0xdb:
        switch ((w0 >> 16) & 255) {
        case 2: g->lights = w1/48; return NULL;
        case 4:
            if ((w0 & 65535) >= 32 || (w0 & 7) != 4) return "clip plane offset";
            g->ratio[(w0 & 31)/8] = (int16_t)w1;
            return NULL;
        case 6: return NULL; /* The list walker resolves segments before DMA. */
        case 14: g->persp = (uint16_t)w1; return NULL;
        case 16: {
            unsigned off=w0 & 65535;
            if (off>=48 || (off & 3)) return "light scale offset";
            g->lightScale[off/16][(off%16)/2]=w1>>16;
            g->lightScale[off/16][(off%16)/2+1]=(uint16_t)w1;
            return NULL;
        }
        default: return "move word";
        }
    case 0xd9: g->mode=(g->mode & (w0 & 0xffffff)) | w1; return NULL;
    case 0xd7: g->texture = w0 & 0xffff; g->texScale[0]=w1>>16; g->texScale[1]=(uint16_t)w1; return NULL;
    default: return "geometry command";
    }
}
