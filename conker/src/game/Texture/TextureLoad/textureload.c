#include <ultra64.h>
#include "assetids.h"
#include "version.h"

/* An object's texture and palette addresses, bound to RSP segments when it is drawn. */
typedef struct {
    /* 0x0 */ void *object;
    /* 0x4 */ s32 texture;
    /* 0x8 */ s32 palette; // 0 when there is none
    /* 0xC */ u8 textureSegment;
    /* 0xD */ u8 paletteSegment;
} TextureBinding; // size 0x10

/* This file's .bss, defined before the headers declare it (see init/Sched/SchedInit/schedinit.c). The debug build
 * has the use counts, the load cooldown and the last freed id first. */
#if VERSION == VERSION_DEBUG
// per texture: use count; gTextureLifetimes holds each texture's lifetime (see texture_getAddress below)
u8 gTexUseCounts[ASSET_COUNT];
u8 gTexLoadCooldown;       // set to 5 when texture_getAddress loads a texture; texture_updateAging counts it down
s32 gTexLastFreed;      // last texture id freed by texture_updateAging (-1 while it runs, -2 after)
#endif
u8 gTexBindingCount; // number of bindings in use
TextureBinding gTexBindings[8];
s32 gTexAgeFirst;      // lowest texture id that texture_updateAging must age
s32 gTexAgeLast;      // highest texture id that texture_updateAging must age (-1: none)
u8 gTexAgeThrottle;       // set: texture_updateAging ages textures only while gTexLoadCooldown counts down
#if VERSION != VERSION_DEBUG
// per texture: use count; gTextureLifetimes holds each texture's lifetime (see texture_getAddress below)
u8 gTexUseCounts[ASSET_COUNT];
u8 gTexLoadCooldown;       // set to 5 when texture_getAddress loads a texture; texture_updateAging counts it down
s32 gTexLastFreed;      // last texture id freed by texture_updateAging (-1 while it runs, -2 after)
#endif

#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/rom.h"
#include "conker/texture.h"

#define GFX_OPCODE(gfx) (*(s8 *)(gfx))

/* Bytes of texture_resolveDl's seen-texture bit table: one bit per texture id. */
#define USED_SIZE ((ASSET_COUNT + 7) / 8)

/*
 * Resolves the texture references in a display list: each G_SETTIMG whose image address is a texture
 * index (segment 0) is replaced with the loaded texture's address via texture_getAddress, offset to its
 * palette and given a segment when the flag bits in the address ask for it. With strict set, only
 * commands whose address has no flag bits are touched. When usedOut is non-NULL it receives a newly
 * allocated list (count, then the indices) of the distinct textures referenced.
 * Returns whether every texture loaded.
 */
s32 texture_resolveDl(Gfx *dl, s32 strict, u32 countUse, s32 lifetime, s16 **usedOut) {
    s32 seg;
    s32 i;
    s32 texSize;
    s32 flags;
    s32 dram;
    s32 failed;
    s32 texAddr;
    s32 value; // matching: one local for both the bit mask and the texture index
    s32 count;
    s16 *list;
    s32 bit;
    s32 j;
    Gfx *gfx;
    u8 used[USED_SIZE];

    // matching: these dead statements lower the register priority of dl/usedOut so IDO keeps them on the stack
    if (1) {}
    if (1) {}
    if (&usedOut == NULL) {}
    failed = 0;
    if (usedOut != NULL) {
        for (i = 0; i < USED_SIZE; i++) {
            used[i] = 0;
        }
        count = 0;
    }
    for (i = 0; GFX_OPCODE(&dl[i]) != (s8)G_ENDDL; i++) {
        gfx = &dl[i];
        if (GFX_OPCODE(&dl[i]) == (s8)G_SETTIMG) {
            dram = gfx->words.w1;
            if ((strict == 0 || !(dram & 0xFF000000)) && (dram & 0xFF000000) < 0x06000000) {
                flags = dram >> 22;
                seg = dram & 0x0F000000;
                dram &= 0xF03FFFFF;
                if (seg == 0) {
                    texAddr = texture_getAddress(dram, &texSize, lifetime, countUse);
                    gfx->words.w1 = texAddr;
                    if (usedOut != NULL) {
                        value = 1 << (dram & 7);
                        if (!(used[dram >> 3] & value)) {
                            used[dram >> 3] |= value;
                            count++;
                        }
                    }
                } else {
                    flags = 0;
                }
                if (texAddr == 0x80000000) {
                    failed = TRUE;
                }
                if (flags != 0) {
                    if (flags & 1) {
                        gfx->words.w1 += texSize - 0x200;
                    } else if (flags & 2) {
                        gfx->words.w1 += texSize - 0x20;
                    }
                    gfx->words.w1 |= (flags & 0x3C) << 22;
                }
            }
        }
    }
    if (usedOut != NULL) {
#if VERSION >= VERSION_US
        list = allocate_memory((count + 1) << 1, 1, 0, 2);
#else
        list = allocate_memory((count + 1) << 1, 1, 0, 0);
#endif
        *usedOut = list;
        if (list != NULL) {
            *list++ = count;
            bit = 1;
            i = 0;
            value = 0;
            j = 0;
            while (i != count) {
                if (used[j] & bit) {
                    list[i] = value;
                    i++;
                }
                if (bit != 0x80) {
                    bit <<= 1;
                } else {
                    bit = 1;
                    j++;
                }
                value++;
            }
        }
    }
    return failed == 0;
}

typedef struct {
    u8 *data;
    s32 size;
} Entry1510D404;

/*
 * Returns the address of texture `index`, loading it on first use: its compressed bytes (size from
 * gTextureRomSizes, located by texture_getRomAddress) are read from ROM and decompressed into a new buffer of the
 * size given by gTextureSizes. Returns 0x80000000 for an invalid index or a failed load. Also widens the
 * gTexAgeFirst..gTexAgeLast range of indices to scan, raises the texture's lifetime (see texture_updateAging)
 * to at least `lifetime` and, when countUse is set, bumps its use count. sizeOut (optional) receives
 * the decompressed size.
 */
s32 texture_getAddress(s32 index, s32 *sizeOut, s32 lifetime, s32 countUse) {
    s32 packedSize;
    s32 romAddr;
    s32 texture;
    s32 odd;
    u8 *packed;
    s32 len;

    if (index < gTexAgeFirst) {
        gTexAgeFirst = index;
    }
    if (gTexAgeLast < index) {
        gTexAgeLast = index;
    }
    if (index >= ASSET_COUNT || index < 0) {
        return 0x80000000;
    }
    packedSize = gTextureRomSizes[index];
    if (packedSize == 0) {
        gTextureAddrs[index] = 0x80000000;
    } else if (gTextureAddrs[index] == -1) {
        gTexLoadCooldown = 5;
        if (lifetime == 0x3F) {
            lifetime = 0x3E;
        }
        romAddr = texture_getRomAddress(index);
        len = packedSize;
        if (romAddr & 1) {
            romAddr--;
            odd = 1;
        } else {
            odd = 0;
        }
        packedSize = len + odd;
        if (packedSize & 1) {
            len++;
        }
        packed = heap_alloc((len + odd + 0xF) & ~0xF, 1, 2, 1, 2);
        if (packed == NULL) {
            return 0x80000000;
        }
        rom_read(romAddr, packed, (len + odd + 0xF) & ~0xF, 1);
        len = gTextureSizes[index];
        texture = (s32)heap_alloc(len, 1, 1, 0, 2); // the texture cache gTextureAddrs holds addresses as s32
        if (texture == 0) {
            heap_free(packed);
            return 0x80000000;
        }
        boot_decompress(packed + odd, texture, gDecompressWork);
        heap_free(packed);
        gTextureAddrs[index] = texture;
        gTexUseCounts[index] = 0;
    }
    if (sizeOut != NULL) {
        len = gTextureSizes[index];
        *sizeOut = len;
    }
    len = gTextureAddrs[index];
    if (gTextureLifetimes[index] < lifetime) {
        gTextureLifetimes[index] = lifetime;
    }
    if (countUse != 0) {
        if (gTexUseCounts[index] < 255) {
            gTexUseCounts[index]++;
        }
    }
    // matching: taking texture's address keeps it in memory, as in the original
    if (0) { heap_free(&texture); }
    return len;
}

/* Returns the ROM address of texture `index`'s compressed data: the textures are packed back to back. */
s32 texture_getRomAddress(s32 index) {
    s32 romAddr;
    s32 i;

    romAddr = (s32)compressed_ROM_START;
    for (i = 0; i < index; i++) {
        romAddr += gTextureRomSizes[i];
    }

    return romAddr;
}

/*
 * Ages the textures in the gTexAgeFirst..gTexAgeLast range, freeing those whose lifetime
 * runs out and re-decompressing those flagged 0x40, and narrows the range to the ones still pending.
 */
void texture_updateAging(void) {
    s32 start;
    s32 end;
    s32 i;
    u8 *data;
    s32 size;

    if (gTexAgeLast == -1) {
        return;
    }
    if (gTexLoadCooldown == 0 && gTexAgeThrottle != 0) {
        return;
    }
    if (gTexLoadCooldown != 0) {
        gTexLoadCooldown -= 1;
    }
    start = gTexAgeFirst;
    end = gTexAgeLast;
    gTexAgeFirst = 0xFFFF;
    gTexAgeLast = -1;
    if (start < 0 || end > ASSET_COUNT) {
        gDebugStatusCode = 0x0C000046;
        debug_fatalTrap();
    }
    gTexLastFreed = -1;
    for (i = start; i <= end; i++) {
        if (gTextureLifetimes[i] != 0) {
            if (gTextureLifetimes[i] < 4) {
                gTextureLifetimes[i]--;
                if (gTextureLifetimes[i] == 0) {
                    gTexLastFreed = i;
                    // matching: the empty compare counts as a loop use of -1, so IDO keeps -1 in a register
                    heap_free((s16 *)gTextureAddrs[i]);
                    if (i == -1) {
                    }
                    gTextureAddrs[i] = -1;
                    continue; // matching: the extra loop block lowers the loop-limit temp's register priority
                } else {
                    if (i < gTexAgeFirst) {
                        gTexAgeFirst = i;
                    }
                    if (gTexAgeLast < i) {
                        gTexAgeLast = i;
                    }
                }
            } else if (gTextureLifetimes[i] & 0x40) {
                data = ((Entry1510D404 *)gTextureAddrs[i])->data;
                size = ((Entry1510D404 *)gTextureAddrs[i])->size;
                boot_decompress(data + size, (Entry1510D404 *)gTextureAddrs[i], gDecompressWork);
                heap_free(data);
                gTextureLifetimes[i] &= ~0x40;
                if (i < gTexAgeFirst) {
                    gTexAgeFirst = i;
                }
                if (gTexAgeLast < i) {
                    gTexAgeLast = i;
                }
            }
        }
    }
    gTexLastFreed = -2;
}

/* Sets a loaded texture's lifetime, keeping its 0x40 flag; unloaded textures (lifetime 0) are left alone. */
void texture_setLifetime(s32 index, s32 lifetime) {
    s8 *state = &gTextureLifetimes[index];
    s8 prev = *state;

    if (prev != 0) {
        *state = (prev & 0x40) | lifetime;
    }
}

/* Releases every id in the count-prefixed list (list[0] ids follow), then frees the list. */
void texture_releaseList(s16 *list) {
    s16 *id = &list[1];
    s16 *end;
    s16 count = list[0];

    if (count > 0) {
        end = count + &list[1]; // matching: operand order sets IDO's addu register order
        do {
            texture_releaseId(*id);
            id++;
        } while (end != id);
    }
    heap_free(list);
}

/* Drops one reference to id; when the last one goes, records id in the [gTexAgeFirst, gTexAgeLast] range and calls texture_setLifetime(id, 3). */
void texture_releaseId(s32 id) {
    if (gTextureLifetimes[id] != 0 && gTexUseCounts[id] != 0 && --gTexUseCounts[id] == 0) {
        if (id < gTexAgeFirst) {
            gTexAgeFirst = id;
        }
        if (id > gTexAgeLast) {
            gTexAgeLast = id;
        }
        texture_setLifetime(id, 3);
    }
}

/*
 * Drops one use of texture `index`. When the last use goes, the texture is queued for
 * aging (the gTexAgeFirst..gTexAgeLast range) with lifetime 2.
 */
void texture_dropUse(s32 index) {
    if (gTextureLifetimes[index] != 0) {
        if (gTexUseCounts[index] != 0) {
            if (--gTexUseCounts[index] == 0) {
                if (index < gTexAgeFirst) {
                    gTexAgeFirst = index;
                }
                if (gTexAgeLast < index) {
                    gTexAgeLast = index;
                }
                texture_setLifetime(index, 2);
            }
        }
    }
}

#if VERSION >= VERSION_US
/*
 * Drops one use of texture `index` and frees it right away when the last use goes
 * (including its packed buffer when flagged 0x40).
 */
void texture_dropUseAndFree(u32 index) {
    s8 *lifetime;

    lifetime = &gTextureLifetimes[index];
    if (*lifetime != 0) {
        if (gTexUseCounts[index] != 0) {
            if (--gTexUseCounts[index] == 0) {
                if (*lifetime & 0x40) {
                    heap_free(*(s16 **)gTextureAddrs[index]);
                }
                heap_free((s16 *)gTextureAddrs[index]);
                gTextureAddrs[index] = -1;
                *lifetime = 0;
            }
        }
    }
}
#endif

/* Clears all texture bindings. */
void texture_clearBindings(void) {
    gTexBindingCount = 0;
}

/* Adds a texture binding for `object`, if there is room. */
void texture_addBinding(void *object, s32 texture, s32 palette, s32 textureSegment, s32 paletteSegment) {
    TextureBinding *binding;
    u8 count = gTexBindingCount;

    if (gTexBindingCount < 8) {
        binding = &gTexBindings[count];
        binding->object = object;
        binding->texture = texture;
        binding->palette = palette;
        binding->textureSegment = textureSegment;
        binding->paletteSegment = paletteSegment;
        gTexBindingCount = count + 1;
    }
}

/* Emits the segment commands for every texture binding of `object`. */
Gfx *texture_emitBindings(Gfx *gfx, void *object) {
    s32 i;

    for (i = 0; i < gTexBindingCount; i++) {
        if (object == gTexBindings[i].object) {
            TextureBinding *binding = &gTexBindings[i];

            gSPSegment(gfx++, binding->textureSegment, binding->texture);
            if (binding->palette != 0) {
                gSPSegment(gfx++, binding->paletteSegment, binding->palette);
            }
        }
    }
    return gfx;
}
