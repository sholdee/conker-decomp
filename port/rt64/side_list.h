#pragma once
#include <stddef.h>
#include <stdint.h>

/* The RT64 address of the 64 x 64 shadow map (gShadowTex). port_liveSurface gives it to no other image. */
enum { LIVE_SHADOW = 0x400000 };

/* Private in-process task metadata (ADRs 0023 and 0024). Addresses are
   diagnostic 32-bit words. Never convert one back to a pointer in RT64. */
typedef struct {
    uint32_t viewport, shadowViewport, mode, flags;
    int16_t rectangle[4]; /* viewport scale and translation in X and Y */
    uint64_t reset;
    int32_t target; /* actor slot, -1 for no target, -2 if unproved */
    float eye[3], lookAt[3], fovX, fovY;
    uint8_t valid, snap, snapTimer, built, buildSnap;
} ConkerCamera;

typedef struct {
    uint64_t lifetime, teleport;
    float root[3];
    uint32_t parentBone;
    float angle; /* actor_buildRootMatrix yaw in degrees */
    uint8_t parent, model, lod;
    uint8_t skeleton;     /* model of detail level 0, the same for each level of an actor */
    uint32_t bones, pose; /* matrices of the skeleton and the first one in poses */
    const char *event;
} ConkerActor;

/* The late look (conker/rt64_conker_late.h) of player 1, for one player on the screen. */
typedef struct {
    int64_t total[2];     /* all counts of the mouse that the game took until this picture */
    double stick[2];      /* all degrees right and up that the stick turned the view until this picture */
    float degrees[2];     /* one count, with speed and inversion: CameraAngle and the pitch lose this */
    float pivot[3];       /* the camera turns about it: the target, or the eye in first person */
    float eye[3];
    float pitch, low, high; /* a larger pitch looks down. Up to low and high, the eye stands free with the arm that it has */
    uint8_t on;           /* the mouse turns the view of this picture */
} ConkerLook;

typedef struct {
    uint64_t number, levelSerial, cameraSerial;
    uint32_t begin, end, target; /* final half-open list bounds and framebuffer */
    int32_t slot, buffer, level, layout;
    uint32_t overlayViewport; /* full-screen view after the players in split layouts */
    uint8_t swap, paused, scene, track, players[5];
    ConkerCamera cameras[4]; /* indexed by player */
    ConkerActor actors[26];
    int32_t sceneTime, prevTime, ticks, skyMode;
    uint8_t sceneId;
    ConkerLook look;
    float turned[4][2]; /* by player: the degrees right and up that the look input turned the view since the last submission */
    uint8_t cut[4]; /* by player: the free camera changed the side of a wall since the last submission */
} ConkerSubmission;

typedef enum {
    SIDE_UNKNOWN, SIDE_PROJECTION, SIDE_VIEW, SIDE_SKY, SIDE_IDENTITY, SIDE_WORLD,
    SIDE_ACTOR, SIDE_ATTACHMENT, SIDE_EFFECT, SIDE_SHADOW, SIDE_HUD, SIDE_TRAIL,
    SIDE_REFLECTION
} ConkerSource;

typedef struct {
    uint64_t lifetime, matrixLifetime; /* reflection can borrow a sibling's output */
    uint32_t base, count; /* consecutive 64-byte output matrices */
    ConkerSource source;
    int32_t owner, parent, model, lod, piece;
    int32_t effectList, effectType;
    uint32_t vertices; /* expected segment 1 for segmented models */
    int32_t callback, matrixFn, family; /* actor slot + 1, or 0 for independent objects */
    uint64_t chain;
    uint32_t plane[5];
    int16_t floor[9];
    uint16_t floorIndex;
    uint8_t floorKnown;
} ConkerRange;

typedef enum {
    SIDE_RESOLVED, SIDE_FIXED, SIDE_SCREEN, SIDE_SAVED, SIDE_NO_SUBMISSION,
    SIDE_NO_RANGE, SIDE_ALIGNMENT, SIDE_BINDING, SIDE_PART, SIDE_AMBIGUOUS, SIDE_LIFETIME
} ConkerReason;

typedef struct {
    uint32_t index, pc; /* zero-based Gfx index after flattening, original command address */
    int32_t view;       /* viewport owner, -1 if unknown */
} ConkerCommand;

typedef struct {
    ConkerCommand command;
    uint32_t operand, address, segment1, segment3, list;
    /* SIDE_LIFETIME retains the range for diagnostics. Only SIDE_RESOLVED
       proves a moving owner. Absent indices are -1. */
    int32_t range, part, bone;
    uint32_t offset; /* command offset in the called part */
    uint8_t mixedQuad;
    ConkerSource source;
    ConkerReason reason;
} ConkerMatrix;

typedef struct {
    ConkerCommand command;
    uint32_t w0, operand, matrix, ucode, target;
    const char *role, *why; /* static labels, no game pointers */
} ConkerDraw;

/* Logical pixels before resolution scaling. A nonempty clip identifies
   fixed-size art. A zero record keeps the world or offscreen transform. */
typedef struct {
    float origin, offset;
    int16_t left, top, right, bottom;
    int16_t cut, cutRight; /* negative X endpoints before clamping, in quarter pixels */
    int8_t edge; /* extend the outer scope texel, -1 left or +1 right */
    /* A rectangle that reads the software's copy of a screen surface: RT64 stretches it to the whole width
       (G_EX_ASPECT_STRETCH), as it does for its own copy (port_liveRect). */
    int8_t stretch;
} ConkerPlacement;
/* The port writes the side list in C and RT64 reads it in C++: both must see one layout. stretch took a padding
   byte, so the size did not change. No reader compares the padding bytes, which hold no defined value. */
#ifdef __cplusplus
static_assert(sizeof(ConkerPlacement) == 24 && offsetof(ConkerPlacement, edge) == 20 &&
              offsetof(ConkerPlacement, stretch) == 21, "ConkerPlacement layout");
#else
_Static_assert(sizeof(ConkerPlacement) == 24 && offsetof(ConkerPlacement, edge) == 20 &&
               offsetof(ConkerPlacement, stretch) == 21, "ConkerPlacement layout");
#endif

typedef struct {
    uint32_t index;
    ConkerPlacement place;
} ConkerAnchor;

typedef struct {
    uint32_t id, previous; /* flat command in the previous picture, or UINT32_MAX */
    const char *reason;
    float rotation[9]; /* validated sky rotation, independent of lens */
    uint8_t posed;     /* pose replaces the previous command after a change of the detail level */
    uint8_t pose[64];  /* previous matrix of the same bone, in console order */
} ConkerGroup;

/* World sprites (ADR 0023). sprite_rule.h has the rules that read these. */
enum { SPRITE_WORLD, SPRITE_PARTICLE }; /* the two emitters */
enum { SPRITE_FLIP_S = 1, SPRITE_FLIP_T = 2, SPRITE_MIN = 4, SPRITE_MAX = 8 };
#define SPRITE_CLIPPED UINT32_MAX

/* The numbers of one player's view that the rules read. */
typedef struct {
    float left, top, right, bottom, center[2];
    float half[2];    /* half of the viewport: the view and five pixels */
    float project[2]; /* RenderView.projScaleX and Y */
    float depthScale, depthOffset, nearest;
    int32_t ticks;    /* fields since the previous picture, 0 for a view without sprites */
} ConkerSpriteView;

typedef struct {
    uint64_t lifetime, moved; /* the identity. Lifetime 0: the object is not proved */
    float position[3], size[2];
    float smallest, largest;  /* limits of the radius with SPRITE_MIN and SPRITE_MAX */
    uint16_t texture[2];
    uint8_t rule, flags, view;
    uint8_t exact;            /* the rule gave the commands of the game */
    uint8_t list, type;       /* object list and type, for diagnostics. Type 0: an actor */
    uint32_t index;           /* flat command of the rectangle, or SPRITE_CLIPPED */
    uint32_t depthIndex;      /* flat G_SETPRIMDEPTH */
} ConkerSprite;

/* The corner points of one G_VTX that the CPU placed in world space (a rope, a trail or a quad of an effect), and their place
   in the previous picture. An in-between picture draws them between the two places. */
enum { POINT_CORNERS = 6 };
#define POINTS_FREE UINT32_MAX /* no strip: the corners move on lines */
typedef struct {
    uint32_t index, strip, count; /* flat command, entry of pointStrips, corners of the load */
    float from[POINT_CORNERS][3];
    float along[POINT_CORNERS]; /* 0 at the first end of the strip, 1 at the last */
} ConkerPoints;

/* An end of a strip that hangs on a bone. The bone turns, so its path is an arc and not the line between two pictures. */
typedef struct {
    uint32_t id;     /* the group of the bone's matrix, or 0 */
    uint8_t held;    /* the bone has no previous matrix and stands still */
    float offset[3]; /* in the space of the bone */
    float step[3];   /* the movement of the end since the previous picture */
} ConkerPointTie;

typedef struct {
    ConkerPointTie ties[2];
} ConkerPointStrip;

/* The step of a sliding texture since the previous picture, in quarter texels. The tile of this G_SETTILESIZE has
   its new place in this picture. An in-between picture draws the texture between the two places. */
typedef struct {
    uint32_t index; /* flat command */
    int16_t step[2];
} ConkerSlide;

/* The game thread freezes these arrays until conker_gpu_task returns.
   A later asynchronous consumer must copy them before it returns.
   A rectangle and its continuations use the first command index.
   Multiple roles can refer to one command without inserting GBI words. */
typedef struct {
    ConkerSubmission submission;
    uint32_t rangeCount, matrixCount, drawCount;
    const ConkerRange *ranges;
    const ConkerMatrix *matrices;
    const ConkerDraw *draws;
    const ConkerGroup *groups; /* parallel to matrices, absent when disabled */
    uint8_t restartIds;
    const uint8_t *poses; /* 64-byte matrices of each skeleton, in console order, for the matcher only */
    uint32_t anchorCount;
    const ConkerAnchor *anchors; /* sorted by flat command index */
    uint32_t spriteCount;
    const ConkerSprite *sprites; /* in draw order, only with interpolation */
    ConkerSpriteView spriteViews[4]; /* indexed by player */
    uint32_t pointCount, pointStripCount;
    const ConkerPoints *points; /* sorted by flat command index */
    const ConkerPointStrip *pointStrips;
    uint32_t slideCount;
    const ConkerSlide *slides; /* sorted by flat command index */
} ConkerSideList;
