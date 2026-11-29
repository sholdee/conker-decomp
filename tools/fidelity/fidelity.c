/* ---- tools/fidelity runtime (added to a copy of the tree for a test build, after tools/dyntrace/runtime.c;
 * never committed into src/) ----
 * The capture mailbox is at 0x80400100, in the upper 4 MB of RDRAM that the game does not use (runtime.c).
 * The emulator front end (fidrun.py) writes the "host" words; this code writes the "game" words.
 *   0x00 game  'FID!' once the code ran
 *   0x04 game  capture request counter
 *   0x08 host  captures served; while it differs from 0x04 the game thread waits (dyn_fidHold)
 *   0x10 game  at a request: the frame buffer of the frame, 0x14 the Z buffer, 0x18 the width, 0x1C the height,
 *              0x20 the frame's display list, 0x24 its end
 *   0x2C host  nonzero: capture the frame that the game builds next (cleared by the game at the request)
 *   0x30 host  focus: 0 none, 0x100 | slot for an actor slot, else character_type + 1 (the first live actor
 *              of that type that is not a player)
 *   0x34 game  the focus actor (0: none this frame), 0x38 its slot
 *   0x3C host  flags: 1 stop the player (task_attrib 0x200), 2 leave the player out of the frame,
 *              4 leave the focus actor out, 8 leave every actor but the focus actor out, 0x10 use the camera
 *              eye and target of 0x44
 *   0x40 host  parts of the frame to drop: 1 the main pass (objects, actors, shadows, effects),
 *              2 everything after it (flares, screen effects, the HUD, text)
 *   0x44 host  the camera eye x, y, z and target x, y, z (f32 bits)
 *   0x60 game  &movement_obj[0], 0x64 sizeof(Actor), 0x68 &camera_global_Cameras[0], 0x70 level,
 *              0x74 gPlayerCount, 0x78 gLevelDisplayLists[0..3], 0x88 the game frames this code counted
 *   0x90 game  offsets in Actor: 0x90 xpos, 0x94 langle, 0x98 hitHeight, 0x9C bodyRadius, 0xA0 bodyHeight,
 *              0xA4 ob_matrix_ptr, 0xA8 character_type, 0xAC type, 0xB0 hiddenParts, 0xB4 current_lod,
 *              0xB8 modelData, 0xBC anim
 * No float constants, tables or switch statements here (see "No tables in the trace code" in
 * tools/dyntrace/README.md): the host does the arithmetic.
 */
#define FID(a) DYN_WORD(0x80400100 + (a))

extern u16 *gFramebuffers[2];
extern u16 *gZBuffer;
extern s32 gScreenWidth;
extern s32 gScreenHeight;
extern Gfx *gDisplayListBuffers[2];
extern Gfx *gDisplayListHead;
extern u8 gDrawBufferIndex;
extern Gfx *gLevelDisplayLists[4];
extern Camera *camera_global_Cameras;

static s32 dyn_fidFroze;
static Gfx *dyn_fidMarked;

/* Once per frame, in actor_updateAll (fidelity.tsv): publishes the addresses and finds the focus actor. */
s32 dyn_fidFrame(void) {
    s32 want;
    s32 i;

    FID(0x00) = 0x46494421;
    FID(0x60) = (u32)&movement_obj[0];
    FID(0x64) = sizeof(Actor);
    FID(0x68) = (u32)&camera_global_Cameras[0];
    FID(0x70) = level;
    FID(0x74) = gPlayerCount;
    FID(0x78) = (u32)gLevelDisplayLists[0];
    FID(0x7C) = (u32)gLevelDisplayLists[1];
    FID(0x80) = (u32)gLevelDisplayLists[2];
    FID(0x84) = (u32)gLevelDisplayLists[3];
    FID(0x88) = FID(0x88) + 1;
    FID(0x90) = (u32)&((Actor *)0)->xpos;
    FID(0x94) = (u32)&((Actor *)0)->langle;
    FID(0x98) = (u32)&((Actor *)0)->hitHeight;
    FID(0x9C) = (u32)&((Actor *)0)->bodyRadius;
    FID(0xA0) = (u32)&((Actor *)0)->bodyHeight;
    FID(0xA4) = (u32)&((Actor *)0)->ob_matrix_ptr;
    FID(0xA8) = (u32)&((Actor *)0)->character_type;
    FID(0xAC) = (u32)&((Actor *)0)->type;
    FID(0xB0) = (u32)&((Actor *)0)->hiddenParts;
    FID(0xB4) = (u32)&((Actor *)0)->current_lod;
    FID(0xB8) = (u32)&((Actor *)0)->modelData;
    FID(0xBC) = (u32)&((Actor *)0)->anim;

    want = FID(0x30);
    FID(0x34) = 0;
    if (want & 0x100) {
        i = want & 0xFF;
        if (i < 26 && movement_obj[i].type != 0) {
            FID(0x34) = (u32)&movement_obj[i];
            FID(0x38) = i;
        }
    } else if (want != 0) {
        for (i = gPlayerCount; i < 26; i++) {
            if (movement_obj[i].type != 0 && movement_obj[i].character_type == want - 1) {
                FID(0x34) = (u32)&movement_obj[i];
                FID(0x38) = i;
                break;
            }
        }
    }
    /* actor_updateAll skips an actor with task_attrib bit 0x200; the bit is cleared only if this code set it */
    if ((FID(0x3C) & 1) && !(movement_obj[0].task_attrib & 0x200)) {
        movement_obj[0].task_attrib |= 0x200;
        dyn_fidFroze = 1;
    } else if (!(FID(0x3C) & 1) && dyn_fidFroze) {
        movement_obj[0].task_attrib &= ~0x200;
        dyn_fidFroze = 0;
    }
    return 0;
}

/* actor_drawPass (fidelity.tsv): nonzero for an actor to leave out of the frame. */
s32 dyn_fidHidden(s32 slot) {
    u32 flags;
    s32 target;

    flags = FID(0x3C);
    target = FID(0x34) != 0 && slot == (s32)FID(0x38);
    if ((flags & 2) && slot == 0 && !target) {
        return 1;
    }
    if ((flags & 4) && target) {
        return 1;
    }
    if ((flags & 8) && !target) {
        return 1;
    }
    return 0;
}

/* camera_buildViewMatrix (fidelity.tsv): the eye and target of player 1's view, when the host gave them. */
s32 dyn_fidCamera(Camera *camera, Vec3f *eye, Vec3f *at) {
    if ((FID(0x3C) & 0x10) && camera->CNumber == 0) {
        ((u32 *)eye)[0] = FID(0x44);
        ((u32 *)eye)[1] = FID(0x48);
        ((u32 *)eye)[2] = FID(0x4C);
        ((u32 *)at)[0] = FID(0x50);
        ((u32 *)at)[1] = FID(0x54);
        ((u32 *)at)[2] = FID(0x58);
    }
    return 0;
}

/* game_processMessage (fidelity.tsv): nonzero when the host asked to drop this part of the frame. */
s32 dyn_fidLayer(s32 bit) {
    return (FID(0x40) & bit) != 0;
}

/* game_processMessage (fidelity.tsv): remembers the display list head; dyn_fidRewind goes back to it, which drops
 * the commands written in between (the game drops a player's commands the same way when the list is full). */
s32 dyn_fidMark(void) {
    dyn_fidMarked = gDisplayListHead;
    return 0;
}

s32 dyn_fidRewind(s32 bit) {
    if ((FID(0x40) & bit) && dyn_fidMarked != NULL) {
        gDisplayListHead = dyn_fidMarked;
    }
    return 0;
}

/* game_processMessage, after cutscene_sendGfxTask(0, 1) (fidelity.tsv): when the host asked for a capture, tell it
 * which buffers the frame uses and wait here until it has saved them. The game thread builds nothing in the
 * meantime, so the RDRAM that the host saves is the state this frame was built from. The scheduler thread has a
 * higher priority: it runs the task and swaps the frame buffer while this loop spins. */
s32 dyn_fidHold(void) {
    s32 b;

    if (FID(0x2C) != 0) {
        b = gDrawBufferIndex ^ 1; /* cutscene_sendGfxTask flipped it */
        FID(0x10) = (u32)gFramebuffers[b];
        FID(0x14) = (u32)gZBuffer;
        FID(0x18) = gScreenWidth;
        FID(0x1C) = gScreenHeight;
        FID(0x20) = (u32)gDisplayListBuffers[b];
        FID(0x24) = (u32)gDisplayListHead;
        FID(0x2C) = 0;
        FID(0x04) = FID(0x04) + 1;
        while (FID(0x08) != FID(0x04)) {
        }
    }
    return 0;
}
