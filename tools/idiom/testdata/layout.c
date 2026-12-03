#include "common.h"
#include "version.h"

/* The shapes: the outline, then the fill. */
static Gfx sOutlineDl[] = {
    gsSPEndDisplayList(),
};
static Gfx sFillDl[] = {
    gsSPEndDisplayList(),
};
/* Per Shape.kind: the draw handlers, then the free handlers. */
static void (*sDrawProcs[])(Shape *shape) = { shape_drawBox, shape_drawRing };
static void (*sFreeProcs[])(Shape *shape) = { NULL, shape_freeRing };
/* Per Shape.kind: the message handlers. */
static void (*sMsgProcs[])(Shape *shape, s32 msg) = { NULL, shape_ringMessage };

s32 gShapeCount;

/* Makes a shape. */
Shape *shape_new(s32 kind) {
    Shape *shape = heap_alloc(sizeof(Shape));

    shape->kind = kind;
#if VERSION >= VERSION_US
    if (kind > 1) {
#else
    if (kind != 0) {
#endif
        shape->flags = 1;
    }
    gShapeCount++;
    return shape;
}

/* Draws a shape; "{" in a string and { in a comment are not braces. */
Gfx *shape_draw(Gfx *gdl, Shape *shape) {
    sDrawProcs[shape->kind](shape);
    gSPDisplayList(gdl++, sOutlineDl);
    return gdl;
}

s32 shape_count(kind, scale)
    s32 kind;
    f32 scale;
{
    return gShapeCount * kind;
}

/* Frees a shape. */
void shape_free(Shape *shape) {
    sFreeProcs[shape->kind](shape);
    heap_free(shape);
}

void shape_message(Shape *shape, s32 msg) {
    sMsgProcs[shape->kind](shape, msg);
}

#if VERSION == VERSION_DEBUG
static s32 sDebugLimit = 4;

void shape_check(void) {
    if (gShapeCount > sDebugLimit) {
        debug_print("shapes: %d {\n", gShapeCount);
    }
}
#endif

PAD_ASM(
glabel pad_shapes
    nop
)

static STACK(sShapeStack, 64) ALIGNED(8);

void shape_reset(void) {
    gShapeCount = 0;
}
