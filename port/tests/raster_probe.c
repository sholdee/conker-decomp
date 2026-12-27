/* Consume test_raster.py's original-mode, TMEM and triangle records. This
   deliberately small test sampler supports the tiles encountered in the cases. */
#include "../src/picture/raster.h"
#include <stdio.h>
#include <stdlib.h>

#define PIXELS (292*216)
static uint16_t color[PIXELS], depth[PIXELS];
static uint8_t coverage[PIXELS], depthDelta[PIXELS], texture[4096], palette[512], shadow[4096];
static uint32_t tiles[8][4], lookup;

static unsigned wrap(int coordinate, unsigned mask, unsigned mirror) {
    if (!mask) return (unsigned)coordinate;
    unsigned size = 1u << mask;
    unsigned value = (unsigned)coordinate;
    if (mirror && (value & size)) value = ~value;
    return value & (size-1);
}

static unsigned texel(unsigned tile, int s, int t) {
    const uint32_t *state = tiles[tile];
    unsigned format = (state[0] >> 21) & 7, size = (state[0] >> 19) & 3;
    unsigned base = (state[0] & 511)*8, stride = ((state[0] >> 9) & 511)*8;
    unsigned maxS = (((state[3]>>12)&4095)-((state[2]>>12)&4095))/4;
    unsigned maxT = ((state[3]&4095)-(state[2]&4095))/4;
    if ((state[1] & (1u<<9)) || !(state[1]&0xf0)) s=s<0 ? 0 : (unsigned)s>maxS ? (int)maxS : s;
    if ((state[1] & (1u<<19)) || !(state[1]&0x3c000)) t=t<0 ? 0 : (unsigned)t>maxT ? (int)maxT : t;
    unsigned x = wrap(s, (state[1] >> 4) & 15, (state[1] >> 8) & 1);
    unsigned y = wrap(t, (state[1] >> 14) & 15, (state[1] >> 18) & 1);
    if (format==4 && size==1) {
        unsigned val=texture[base+y*stride+(x^((y&1)*4))];
        return val*0x01010101u;
    }
    if (format==3 && !lookup) {
        unsigned addr = base+y*stride+(((x<<size)>>1)^((y&1)*4));
        unsigned v=texture[addr], i, a;
        if (size==0) { v=(v>>((x&1) ? 0 : 4))&15; i=((v>>1)*255+3)/7; a=(v&1)*255; }
        else if (size==1) { i=(v>>4)*17; a=(v&15)*17; }
        else if (size==2) { i=v; a=texture[addr+1]; }
        else exit(2);
        return (i*0x01010100u)|a;
    }
    if (format==0 && size==1 && !lookup) {
        unsigned val=texture[base+y*stride+(x^((y&1)*4))];
        return val*0x01010101u;
    }
    unsigned unit = size==3 ? x*2 : (x<<size)>>1;
    unsigned addr = base+y*stride+(unit^((y&1)*4));
    if (format == 0 && size == 3) {
        if (addr+2049 >= sizeof(texture)) exit(2);
        return ((uint32_t)texture[addr]<<24)|((uint32_t)texture[addr+1]<<16)|
               ((uint32_t)texture[addr+2048]<<8)|texture[addr+2049];
    }
    if (addr >= sizeof(texture)-1) exit(2);
    unsigned packed;
    if (format == 0 && size == 2) packed = (texture[addr]<<8) | texture[addr+1];
    else {
        unsigned idx = texture[addr];
        if (size == 0) idx = ((idx >> ((x & 1) ? 0 : 4)) & 15) | ((state[1] >> 16) & 0xf0);
        else if (size != 1) exit(2);
        packed = (palette[2*idx]<<8)|palette[2*idx+1];
    }
    unsigned rgba = (packed&1)*255;
    for (unsigned c=0;c<3;c++) {
        unsigned lane = (packed>>(11-5*c))&31;
        rgba |= ((lane<<3)|(lane>>2))<<(24-8*c);
    }
    return rgba;
}

static int shifted(int coordinate, unsigned shift) {
    return shift <= 10 ? coordinate >> shift : (int16_t)((uint32_t)coordinate << (16-shift));
}

static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    (void)context;
    const uint32_t *state = tiles[tile];
    s = shifted(s, state[1] & 15) - (int)((state[2] >> 12) & 4095)*8;
    t = shifted(t, (state[1] >> 10) & 15) - (int)(state[2] & 4095)*8;
    int u=s>>5, v=t>>5, sf=s&31, tf=t&31;
    unsigned four[4] = {texel(tile,u,v),texel(tile,u+1,v),texel(tile,u,v+1),texel(tile,u+1,v+1)};
    uint32_t result=0;
    for (unsigned i=0;i<4;i++) {
        unsigned shift=24-i*8;
        int ch[4];
        for (unsigned k=0;k<4;k++) {
            ch[k]=(four[k]>>shift)&255;
        }
        int a=ch[0], b=ch[1], c=ch[2], d=ch[3];
        int value=sf+tf<32 ? a+((sf*(b-a)+tf*(c-a)+16)>>5) : d+(((32-sf)*(c-d)+(32-tf)*(b-d)+16)>>5);
        result|=(uint32_t)value<<(24-8*i);
    }
    return result;
}

static int readHidden(void) {
    if (fread(coverage, sizeof(coverage), 1, stdin)!=1 ||
        fread(depthDelta, sizeof(depthDelta), 1, stdin)!=1) return 0;
    for (unsigned i=0;i<PIXELS;i++) {
        if (coverage[i]&4) coverage[i]=(color[i]&1) ? 3 : 0;
        if (depthDelta[i]&4) depthDelta[i]=(depth[i]&1) ? 3 : 0;
    }
    return 1;
}

int main(void) {
    PortRasterNoise noise={0};
    PortRaster r = {.color=color, .depth=depth, .coverage=coverage, .depthDelta=depthDelta, .noise=&noise, .stride=292, .capacity=PIXELS,
        .left=2, .top=0, .right=290, .bottom=216, .sample=sample};
    unsigned hidden;
    if (fread(&noise.seed,4,1,stdin)!=1 || fread(&hidden,4,1,stdin)!=1) return 2;
    noise.initialized=1;
    if (fread(color,sizeof(color),1,stdin)!=1 || fread(depth,sizeof(depth),1,stdin)!=1) return 2;
    if (hidden) { if (!readHidden()) return 2; }
    else for (unsigned i=0;i<PIXELS;i++) coverage[i]=(color[i]&1) ? 3 : 0;
    uint32_t words[44], state[12];
    unsigned ordinal=0;
    while(fread(state,sizeof(state),1,stdin)==1) {
        lookup=(state[0]>>14)&3; r.modeHigh=state[0]; r.modeLow=state[1]; r.combineHigh=state[2]; r.combineLow=state[3];
        r.primitive=state[5]; r.environment=state[6]; r.blend=state[7]; r.fog=state[8];
        unsigned count=state[10];
        r.convertK5=(int)(state[9]^256)-256;
        ordinal++;
        int mask=count==40 || count==24;
        if (count>44) return 2;
        r.color8=mask ? shadow : NULL;
        r.stride=mask ? 64 : 292;
        r.capacity=mask ? sizeof(shadow) : PIXELS;
        r.left=mask ? 1 : 2; r.top=mask ? 1 : 0;
        r.right=mask ? 63 : 290; r.bottom=mask ? 63 : 216;
        if (fread(tiles,sizeof(tiles),1,stdin)!=1 || fread(texture,sizeof(texture),1,stdin)!=1 ||
            fread(palette,sizeof(palette),1,stdin)!=1 || fread(words,4,count,stdin)!=count) return 2;
        if ((state[11]&1) && fread(shadow,sizeof(shadow),1,stdin)!=1) return 2;
        if (state[11]&2) {
            if (fread(color,sizeof(color),1,stdin)!=1 || fread(depth,sizeof(depth),1,stdin)!=1 ||
                fread(&noise.seed,4,1,stdin)!=1) return 2;
        }
        if ((state[11]&4) && !readHidden()) return 2;
        const char *err=port_rasterTriangle(&r,words,count);
        if (err) {
            fprintf(stderr,"triangle %u mode %08x %08x combine %08x %08x: %s\n",
                    ordinal,r.modeHigh,r.modeLow,r.combineHigh,r.combineLow,err);
            return 1;
        }
        if (mask) {
            if (fwrite(shadow,sizeof(shadow),1,stdout)!=1) return 2;
        } else if(fwrite(color,sizeof(color),1,stdout)!=1 || fwrite(depth,sizeof(depth),1,stdout)!=1) return 2;
        if (fwrite(&noise.seed,4,1,stdout)!=1) return 2;
    }
    return 0;
}
