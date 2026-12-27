#include <ultra64.h>
#include "libc/stdarg.h"
#include "structs.h"
#include "version.h"

/*
 * Text queue state, this file's .bss. IDO lays out .bss in an order that depends on the declarations
 * before it, so it is defined before the subsystem headers. All of it applies to the next queued
 * nodes; drawing resets it.
 */
static u8 gQueuedTextRed; // red
static u8 gQueuedTextGreen; // green
static u8 gQueuedTextBlue; // blue
static u8 gQueuedTextAlpha; // alpha
static struct TextQueueNode *gTextQueueHead; // head node
static struct TextQueueNode *gTextQueueTail; // tail node
static u8 D_800CBD6C; // node unk12..unk15
static u8 D_800CBD6D;
static u8 D_800CBD6E;
static u8 D_800CBD6F;
static s16 gQueuedTextX; // x
static s16 gQueuedTextY; // y
static u8 gQueuedTextFlags;  // TEXT_FLAG_*
static Actor *gQueuedTextAnchor; // anchor actor
static s16 gQueuedTextAnchorHeight;    // height above the anchor
#if VERSION >= VERSION_US
static f32 gQueuedTextScale;    // scale
#endif

#include "assetids.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/hud.h"
#include "conker/libc.h"
#include "conker/save.h"
#include "conker/sprite.h"
#include "conker/text.h"
#include "conker/view.h"
#include "libc/string.h"

/* One queued line of HUD text (or, when `icon` is nonzero, one icon), freed after drawing. */
typedef struct TextQueueNode {
    Actor *anchor; /* if set, the text is drawn over this actor */
#if VERSION >= VERSION_US
    f32 scale;
#endif
    s16 x;
    s16 y; /* height above the anchor while one is attached */
    u8 flags; /* TEXT_FLAG_* */
    u8 icon; /* 1-based index into gHudIcons; 0 = text */
    u8 red;
    u8 green;
    u8 blue;
    u8 alpha;
    u8 unk12;
    u8 unk13;
    u8 unk14;
    u8 unk15;
    u8 pad16[2];
    struct TextQueueNode *next;
    u8 text[0x40];
} TextQueueNode;

#define TEXT_FLAG_CENTERED 0x01 /* centre horizontally on x */
#define TEXT_FLAG_SCREEN_SPACE 0x40 /* x/y are already in screen pixels: skip the resolution scale */
#define TEXT_FLAG_SHADOW 0x80

/* HUD icon table entry (gHudIcons). */
typedef struct HudIcon {
    u8 width;
    u8 height;
    u8 scale; /* 128 = 1.0 */
    u8 flags; /* 1: draw the previous entry behind it and pulse the alpha; 2: 16x16 sprite (default 32x32) */
    u8 *image; /* texture id (a symbol address), consecutive ids for animation frames */
} HudIcon;

/* This file's .data. */

/* Render setup for 2D text and sprites: primitive colour, alpha from the I texture. */
Gfx gText2DSetupDL[] = {
    gsDPPipeSync(),
    gsDPSetOtherMode(0x002C0F, 0x00504244),
    gsDPSetTile(G_IM_FMT_I, G_IM_SIZ_16b, 0, 0, 1, 0, G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOLOD,
                G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOLOD),
    gsDPSetCombineLERP(0, 0, 0, PRIMITIVE, PRIMITIVE, 0, TEXEL0, 0, 0, 0, 0, PRIMITIVE, PRIMITIVE, 0, TEXEL0, 0),
    gsSPEndDisplayList(),
};
static f32 D_800859C8[4] = { 4096.0f, 4096.0f, 4096.0f, 4096.0f }; /* not referenced */
static s32 D_800859D8[2] = { 0x101F0000, 0 };                     /* not referenced */

/* The HUD icons, by icon number - 1. */
static HudIcon gHudIcons[] = {
    { 1, 1, 0x80, 0, (u8 *)ASSET_0894 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0895 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0896 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0897 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_087B },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0876 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0877 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_08A7 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_08A3 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_08AC },
    { 1, 1, 0x80, 0, (u8 *)ASSET_089B },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07D3 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07D5 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07FC },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07FE },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07CD },
    { 1, 1, 0x80, 0, (u8 *)ASSET_07C4 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_07C5 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0818 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_081A },
    { 1, 1, 0x80, 0, (u8 *)ASSET_07ED },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07F7 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07F9 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07D7 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07D9 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_07E7 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0812 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_0814 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_07F1 },
    { 1, 1, 0x80, 1, (u8 *)ASSET_07F2 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_082F },
    { 1, 1, 0x80, 1, (u8 *)ASSET_0830 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_080E },
    { 2, 1, 0x80, 1, (u8 *)ASSET_0810 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0800 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_0802 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0804 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_0806 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_081C },
    { 2, 1, 0x80, 1, (u8 *)ASSET_081E },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0825 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_0827 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07C0 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07C2 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07CF },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07D1 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07C6 },
    { 2, 1, 0x80, 1, (u8 *)ASSET_07C8 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_07EE },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0810 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_07FE },
    { 1, 1, 0x80, 0, (u8 *)ASSET_087C },
    { 1, 1, 0x80, 0, (u8 *)ASSET_088B },
    { 1, 1, 0x80, 0, (u8 *)ASSET_088A },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0889 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_08AA },
    { 1, 1, 0x80, 0, (u8 *)ASSET_089A },
    { 1, 1, 0x80, 0, (u8 *)ASSET_08A0 },
    { 1, 1, 0x80, 2, (u8 *)ASSET_08B0 },
    { 1, 1, 0x80, 2, (u8 *)ASSET_08B1 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_08AE },
    { 1, 1, 0x80, 0, (u8 *)ASSET_089D },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0844 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0842 },
    { 1, 1, 0x80, 0, (u8 *)ASSET_0865 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_083C },
    { 3, 1, 0x80, 0, (u8 *)ASSET_084E },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0836 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0833 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0845 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_084B },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0848 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_083F },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0839 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0816 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0863 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0851 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0858 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_086F },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0866 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0869 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0872 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_086B },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0860 },
    { 3, 1, 0x80, 0, (u8 *)ASSET_0855 },
    { 2, 1, 0x80, 0, (u8 *)ASSET_086D },
    { 2, 1, 0x80, 0, (u8 *)ASSET_085B },
    { 2, 1, 0x80, 0, (u8 *)ASSET_0853 },
    { 2, 1, 0x55, 0, (u8 *)ASSET_0863 },
    { 2, 1, 0x55, 0, (u8 *)ASSET_0851 },
    { 3, 1, 0x55, 0, (u8 *)ASSET_0858 },
    { 3, 1, 0x55, 0, (u8 *)ASSET_086F },
#if VERSION == VERSION_EU
    { 1, 1, 0x80, 2, (u8 *)ASSET_EU_08B3 },
    { 1, 1, 0x80, 2, (u8 *)ASSET_EU_08B2 },
#endif
};

static u8 D_80085CC0[4] = "%s%s"; /* deliberately unterminated: runs on into the spec buffer below */
static u8 D_80085CC4[12] = "        "; /* conversion spec being parsed, e.g. "%2d" */

/** Drop the queued text without drawing (or freeing) it and reset the text state. */
void text_clearQueue(void) {
    gTextQueueHead = NULL;
    text_drawQueue(NULL);
}

/** Set the flags used by subsequently queued text. */
void text_setFlags(u8 flags) {
    gQueuedTextFlags = flags;
}

/** Queue formatted text at (x, y) with the given flags; see text_parseFormat for the format. */
void text_printAt(s32 x, s32 y, u8 flags, char *format, ...) {
    va_list args;
    s32 argumentWords[16];
    s32 i;

    gQueuedTextFlags = flags;
    gQueuedTextX = x;
    gQueuedTextY = y;
    va_start(args, format);
    for (i = 0; i < 16; i++) {
        argumentWords[i] = va_arg(args, s32);
    }
    text_parseFormat((u8 *)format, argumentWords);
}

/** Queue formatted text at the current text position. */
void text_print(char *format, ...) {
    va_list args;
    s32 argumentWords[16];
    s32 i;

    va_start(args, format);
    for (i = 0; i < 16; i++) {
        argumentWords[i] = va_arg(args, s32);
    }
    text_parseFormat((u8 *)format, argumentWords);
}

/**
 * Parse `format` into queued text nodes, one per line. Supports %d/%x/%X/%s, %f/%F (the argument
 * word is a pointer to an f32), %%, "#?" (the next argument becomes an icon node; the character
 * after '#' is skipped) and '\n' (starts a new node 11 pixels lower).
 */
void text_parseFormat(u8 *format, s32 *argumentWords) {
    s32 pad; // matching: pads place `finished` at sp+0x50 and `newNode` at sp+0x48
    s32 finished;
    s32 pad2;
    TextQueueNode *newNode;
    TextQueueNode *node;
    u8 *out;
    s32 argumentIndex;
    s32 conversionIndex;
    u8 *spec;
    u8 ch;

    argumentIndex = 0;
    spec = D_80085CC4;
    while (*format != 0) {
        newNode = allocate_memory(sizeof(TextQueueNode), 1, 0, 1);
        if (newNode == NULL) {
            return;
        }
        newNode->next = NULL;
        finished = 0;
        if (gTextQueueTail == NULL) {
            gTextQueueHead = newNode;
        } else {
            gTextQueueTail->next = newNode;
        }
        out = newNode->text;
        newNode->icon = 0;
        do {
            ch = *format;
            if (ch == '%') {
                format++;
                spec[0] = '%';
                for (conversionIndex = 1; conversionIndex != 0; conversionIndex++, format++) {
                    spec[conversionIndex] = *format;
                    spec[conversionIndex + 1] = 0;
                    switch (spec[conversionIndex]) {
                    case 'X':
                    case 'd':
                    case 'x':
                        func_151EFF94(out, spec, argumentWords[argumentIndex++]);
                        while (*out != 0) {
                            out++;
                        }
                        conversionIndex = -1;
                        break;
                    case 'F':
                    case 'f': {
                        f32 *number = (f32 *)argumentWords[argumentIndex++];
                        f32 value = *number;

                        func_151EFF94(out, D_80085CC0, "", "", value);
                        while (*out != 0) {
                            out++;
                        }
                        conversionIndex = -1;
                        break;
                    }
                    case 's':
                        func_151EFF94(out, spec, argumentWords[argumentIndex++]);
                        while (*out != 0) {
                            out++;
                        }
                        conversionIndex = -1;
                        break;
                    case '%':
                        *out++ = *format;
                        *out = 0;
                        conversionIndex = -1;
                        break;
                    default: /* flags/width/precision: keep copying into the spec */
                        break;
                    }
                }
            } else if (ch == '#') {
                newNode->icon = argumentWords[argumentIndex++];
                /* port: an icon format is "#", 2 bytes. The skip passes its end, and the N64 reads IDO's zero padding. */
#ifdef NATIVE_PORT
                format += format[1] == 0 ? 1 : 2;
#else
                format += 2;
#endif
            } else if (ch == '\n') {
                format++;
                finished = 1;
            } else if (ch == 0) {
                finished = 1;
            } else {
                *out = ch;
                format++;
                out++;
                *out = 0;
            }
        } while (finished == 0);

        node = newNode;
        node->flags = gQueuedTextFlags;
        node->anchor = gQueuedTextAnchor;
        if (node->anchor != NULL) {
            node->y = gQueuedTextAnchorHeight;
            node->flags |= TEXT_FLAG_CENTERED;
            node->flags = node->flags; // matching: IDO re-stores the flags byte after the OR
#if VERSION >= VERSION_US
            if (gHumanCount >= 2) {
                node->scale = gQueuedTextScale + gQueuedTextScale;
            } else {
                node->scale = gQueuedTextScale;
            }
#endif
        } else {
            node->x = gQueuedTextX;
            node->y = gQueuedTextY;
#if VERSION >= VERSION_US
            node->scale = gQueuedTextScale;
#endif
        }
        node->red = gQueuedTextRed;
        node->green = gQueuedTextGreen;
        node->blue = gQueuedTextBlue;
        node->alpha = gQueuedTextAlpha;
        node->unk12 = D_800CBD6C;
        node->unk13 = D_800CBD6D;
        node->unk14 = D_800CBD6E;
        node->unk15 = D_800CBD6F;
        gTextQueueTail = node;
        if (node->icon != 0) {
            node->red = 0xFF;
            node->green = 0xFF;
            node->blue = 0xFF;
        } else {
            gQueuedTextY += 11; /* line height */
        }
    }
    gQueuedTextAnchor = NULL;
}

#if VERSION >= VERSION_US
/** Set the scale of subsequently queued text. */
void text_setScale(f32 scale) {
    gQueuedTextScale = scale;
}
#endif

/** Attach the next queued text to an object, `yOffset` above its position. */
void text_setAnchor(Actor *object, s32 yOffset) {
    gQueuedTextFlags |= TEXT_FLAG_CENTERED;
    gQueuedTextFlags = gQueuedTextFlags; // matching: IDO re-stores the flags byte after the OR
    gQueuedTextAnchorHeight = yOffset;
    gQueuedTextAnchor = object;
}

/** Set the screen position of subsequently queued text. */
void text_setPosition(s16 x, s16 y) {
    gQueuedTextX = x;
    gQueuedTextY = y;
}

/** Set the colour of subsequently queued text. */
void text_setColor(u8 red, u8 green, u8 blue, u8 alpha) {
    gQueuedTextRed = red;
    gQueuedTextGreen = green;
    gQueuedTextBlue = blue;
    gQueuedTextAlpha = alpha;
}

/**
 * Draw every queued text/icon node (projecting anchored ones to the screen), free the queue and
 * reset the text state to its defaults. text_clearQueue calls it with NULL on an emptied queue.
 */
Gfx *text_drawQueue(Gfx *gfx) {
    static s32 D_80085CD0 = 0; /* frame counter */
    s32 width;
    s32 height;
    s32 lines;
    s32 icon;
    TextQueueNode *node;
    TextQueueNode *next;
    Actor *anchor;
    u32 visible;
    s32 shadow;
    f32 scale;
    f32 screenX;
    f32 screenY;
    f32 screenZ;
    f32 screenW;
    s32 pulse;
#if VERSION >= VERSION_US
    s32 frame;
#endif

    node = gTextQueueHead;
    D_80085CD0++;
    if (node != NULL) {
        gSPDisplayList(gfx++, gText2DSetupDL);
        gDPSetOtherMode(gfx++, 0x002C3F, 0x00504240);
        while (node != NULL) {
            if (node->icon == 0) {
                visible = 1;
                if (node->flags & TEXT_FLAG_SCREEN_SPACE) {
                    node->flags &= ~TEXT_FLAG_SCREEN_SPACE;
                } else {
                    node->x = node->x * gHudScaleX;
                    node->y = node->y * gHudScaleY;
                }
                if (node->flags & TEXT_FLAG_SHADOW) {
                    shadow = 1;
                    node->flags &= ~TEXT_FLAG_SHADOW;
                } else {
                    shadow = 0;
                }
                if (node->anchor != NULL) {
                    anchor = node->anchor;
                    gCurrentView = 0;
                    visible = sprite_project(anchor->xpos, anchor->ypos + node->y, anchor->zpos,
                                            &screenX, &screenY, &screenZ, &screenW, 30000.0f);
                    if (visible) {
                        node->x = screenX;
                        node->y = screenY;
                    }
                }
                if (node->flags == TEXT_FLAG_CENTERED || node->unk15 != 0) {
                    text_measureString(node->text, &width, &height, &lines);
#if VERSION >= VERSION_US
                    width *= node->scale;
#endif
                }
                if (node->flags == TEXT_FLAG_CENTERED) {
                    node->x -= width >> 1;
                }
                if (visible) {
#if VERSION >= VERSION_US
                    scale = node->scale * 4096.0f;
#else
                    scale = 4096.0f;
#endif
                    if (shadow) {
                        gfx = text_drawString(gfx, node->x + 1, node->y + 1, node->text, 0, 0, 0,
                                            node->alpha, scale, scale, strlen((char *)node->text));
                    }
                    gfx = text_drawString(gfx, node->x, node->y, node->text, node->red,
                                        node->green, node->blue, node->alpha, scale,
                                        scale, strlen((char *)node->text));
                }
                gDPPipeSync(gfx++);
            } else {
                icon = node->icon - 1;
                scale = gHudIcons[icon].scale * 0.0078125f;
                gDPSetCombineLERP(gfx++, TEXEL0, 0, ENVIRONMENT, 0, ENVIRONMENT, 0, TEXEL0, 0, TEXEL0, 0, ENVIRONMENT, 0,
                                  ENVIRONMENT, 0, TEXEL0, 0);
                if (gHudIcons[icon].flags & 2) {
                    gHudSprite.width = 16;
                    gHudSprite.height = 16;
                }
                if (gHudIcons[icon].flags & 1) {
                    gDPPipeSync(gfx++);
                    gDPSetEnvColor(gfx++, node->red, node->green, node->blue,
                                   node->alpha);
#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): store the icon address in HudSprite's four-byte texture ID */
                    gHudSprite.texId = (HudTextureId)(size_t)gHudIcons[icon - 1].image;
#else
                    gHudSprite.texId = gHudIcons[icon - 1].image;
#endif
                    gfx = hud_drawSprite(gfx, &gHudSprite, node->x, node->y, gHudIcons[icon - 1].width,
                                        gHudIcons[icon - 1].height, scale, 0);
                    /* pulse the alpha: scale by (63 + 3 * a 0..63..0 triangle wave) / 256 */
                    pulse = (gTotalTicks * 2) & 0x7F;
                    if (pulse >= 64) {
                        pulse = 127 - pulse;
                    }
                    pulse = (node->alpha * (pulse + pulse + pulse + 63)) >> 8; // matching: `pulse * 3` schedules differently
                    if (pulse >= 256) {
                        pulse = 255;
                    }
                    node->alpha = pulse;
                }
                gDPPipeSync(gfx++);
                gDPSetEnvColor(gfx++, node->red, node->green, node->blue,
                               node->alpha);
#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): store the icon address in HudSprite's four-byte texture ID */
                gHudSprite.texId = (HudTextureId)(size_t)gHudIcons[icon].image;
#else
                gHudSprite.texId = gHudIcons[icon].image;
#endif
                if (icon == 25) {
#if VERSION >= VERSION_US
                    frame = (D_80085CD0 >> 1) % 10;
                    pulse = frame;
                    if (frame >= 6) {
                        pulse = 10 - frame;
                    }
#else
                    pulse = (D_80085CD0 >> 1) % 10;
                    if (pulse >= 6) {
                        pulse = 10 - pulse;
                    }
#endif
#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): store the icon address in HudSprite's four-byte texture ID */
                    gHudSprite.texId = (HudTextureId)(size_t)(gHudIcons[icon].image + pulse);
#else
                    gHudSprite.texId = gHudIcons[icon].image + pulse;
#endif
                }
                gfx = hud_drawSprite(gfx, &gHudSprite, node->x, node->y, gHudIcons[icon].width,
                                    gHudIcons[icon].height, scale, 0);
                gSPDisplayList(gfx++, gText2DSetupDL);
                gDPSetOtherMode(gfx++, 0x002C3F, 0x00504240);
                if (gHudIcons[icon].flags & 2) {
                    gHudSprite.width = 32;
                    gHudSprite.height = 32;
                }
            }
            next = node->next;
            heap_free(node);
            node = next;
        }
        gDPPipeSync(gfx++);
    }
    gQueuedTextRed = 255;
    gQueuedTextGreen = 255;
    gQueuedTextBlue = 255;
    gQueuedTextAlpha = 255;
    D_800CBD6C = 0;
    D_800CBD6D = 0;
    D_800CBD6E = 0;
    D_800CBD6F = 0x80;
    gQueuedTextX = 10;
    gQueuedTextY = 10;
#if VERSION >= VERSION_US
    gQueuedTextScale = 1.0f;
#endif
    gQueuedTextFlags = 0;
    gTextQueueHead = NULL;
    gTextQueueTail = 0;
    gQueuedTextAnchor = NULL;
    return gfx;
}
