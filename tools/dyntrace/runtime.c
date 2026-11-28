
/* ---- tools/dyntrace runtime (added to a copy of the tree for a test build; never committed into src/) ----
 * The trace buffer is in the upper 4 MB of RDRAM (0x80400000-0x807FFFFF). The game uses only the lower
 * 4 MB (heap_clearExpansionPak always clears gExpansionPak, and boot clears memory up to 0x80400000),
 * and mupen64plus emulates 8 MB, so nothing else writes there. tools/dyntrace/report.py reads the layout.
 *   0x80400000  'DYNT', layout version, slot count, ring size
 *   0x80400010  the warp mailbox ('DYNW', s16 level, s16 spawn point), written by the emulator front end
 *   0x80400018  set to 1 by dyn_menuPagesHook (warp.c) once the warp ran
 *   0x80400020  ring write index, entries dropped (ring full), entries dropped (tag cap)
 *   0x80400030  the stub switch: u16 'ST' (0x5354), then a u16 mask with one bit per --stub function,
 *               written by the emulator front end in the +stub scenarios
 *   0x8040003C  the frame number, written by the emulator front end (m64run.py) every frame
 *   0x80400400  per-tag entry counts (256 words)
 *   0x80401000  one 128-byte slot per instrumented function (dyn_record)
 *   0x80430000  the event ring, 32-byte entries (dyn_log)
 */
#define DYN_WORD(a) (*(volatile u32 *)(a))
#define DYN_SLOTS 0x80401000
#define DYN_RING 0x80430000
#define DYN_RING_N ((0x807FF000 - DYN_RING) / 32)
#define DYN_TAG_CAP 3000
#define DYN_IS_RAM(p) ((u32)(p) >= 0x80000400 && (u32)(p) < 0x80400000)

extern s32 gTotalTicks;
extern s32 level;
extern void *gCurrentActor;

static void dyn_addDistinct(volatile u32 *n, volatile u32 *vals, u32 max, u32 v) {
    u32 i;

    for (i = 0; i < *n && i < max; i++) {
        if (vals[i] == v) {
            return;
        }
    }
    if (*n < max) {
        vals[*n] = v;
    }
    *n = *n + 1;
}

/* Called by dyn_hit (tools/dyntrace/runtime.s) at the entry of an instrumented function.
 * flags bit 0: arg is an Actor *, so its character_type (byte 4) is recorded instead of gCurrentActor's. */
void dyn_record(s32 id, s32 arg, s32 flags, u32 caller) {
    volatile u32 *s;
    u32 lv;
    u32 ctx;
    void *actor;

    DYN_WORD(0x80400000) = 0x44594E54;
    DYN_WORD(0x80400004) = 1;
    DYN_WORD(0x8040000C) = DYN_RING_N;
    if (id < 0 || id >= 1024) {
        return;
    }
    if ((u32)(id + 1) > DYN_WORD(0x80400008)) {
        DYN_WORD(0x80400008) = id + 1;
    }
    s = (volatile u32 *)(DYN_SLOTS + id * 128);
    if (s[0] == 0) {
        s[1] = gTotalTicks;
    }
    s[0] = s[0] + 1;
    s[2] = gTotalTicks;
    lv = level;
    if (lv < 96) {
        s[3 + (lv >> 5)] |= 1 << (lv & 31);
    }
    dyn_addDistinct(&s[6], &s[7], 8, caller);
    dyn_addDistinct(&s[15], &s[16], 8, (u32)arg);
    actor = (flags & 1) ? (void *)arg : gCurrentActor;
    ctx = 0xFFFF;
    if (actor != NULL && DYN_IS_RAM(actor)) {
        ctx = ((u8 *)actor)[4];
        if (!(flags & 1)) {
            ctx |= 0x100; /* from gCurrentActor */
        }
    }
    dyn_addDistinct(&s[24], &s[25], 7, ctx);
}

/* An event for a targeted observation: tick, frame and level, tag, caller-supplied values. */
s32 dyn_log(s32 tag, s32 a, s32 b, s32 c, s32 d) {
    volatile u32 *e;
    u32 i;

    tag &= 0xFF;
    if (DYN_WORD(0x80400400 + tag * 4) >= DYN_TAG_CAP) {
        DYN_WORD(0x80400028) = DYN_WORD(0x80400028) + 1;
        return 0;
    }
    i = DYN_WORD(0x80400020);
    if (i >= DYN_RING_N) {
        DYN_WORD(0x80400024) = DYN_WORD(0x80400024) + 1;
        return 0;
    }
    DYN_WORD(0x80400020) = i + 1;
    DYN_WORD(0x80400400 + tag * 4) = DYN_WORD(0x80400400 + tag * 4) + 1;
    e = (volatile u32 *)(DYN_RING + i * 32);
    e[0] = gTotalTicks;
    e[1] = (DYN_WORD(0x8040003C) << 8) | (level & 0xFF);
    e[2] = tag;
    e[3] = a;
    e[4] = b;
    e[5] = c;
    e[6] = d;
    e[7] = (u32)gCurrentActor;
    return 0;
}

/* The byte at p, or 0xFFFF when p is not a RAM address (for probes that follow pointers). */
s32 dyn_peek8(void *p, s32 off) {
    if (!DYN_IS_RAM(p)) {
        return 0xFFFF;
    }
    return ((u8 *)p)[off];
}

/* The word at p + off, or 0xDEAD0000 when p is not a RAM address. */
s32 dyn_peek32(void *p, s32 off) {
    if (!DYN_IS_RAM(p) || (off & 3)) {
        return 0xDEAD0000;
    }
    return *(s32 *)((u8 *)p + off);
}

/* ---- census and focus (dyntrace.sh --census, --focus; the hooks are in census.tsv and focus.tsv) ----
 *   0x80400040  shot request counter, written here; m64run.py takes a screenshot and a raw frame when it changes
 *   0x80400044  the label of the requested shot: character_type << 16 | view << 8 | hidden
 *   0x80400050  the focus mailbox, written by the emulator front end: u16 'FC' (0x4643), u16 type count,
 *               u16 first frame, u16 frames to wait for an actor, then up to 16 u16 character_types (0x80400058);
 *               0x8040007C: u16 flags, bit 0: borrow a spawn record for a type that has none (--focus-borrow)
 *   0x80400080  focus state: type index, phase, target slot, hidden slot
 *   0x80400090  census entry count, entries dropped (table full)
 *   0x80422000  the census table: one 32-byte entry per distinct (level, Actor.type, character_type)
 * The census entry: key (level << 24 | type << 8 | character_type), frames seen (each frame counts once, however
 * many slots hold the key), first frame, last frame,
 * unique_id | slot << 8 | baseCharacterType << 16 | drawtype << 24, and x, y, z (f32) when first seen.
 */
#define DYN_CENSUS 0x80422000
#define DYN_CENSUS_N 1024
#define DYN_FRAME_NOW DYN_WORD(0x8040003C)

extern Actor movement_obj[];
extern SpawnRecord *gSpawnRecords;
extern u8 gSpawnRecordCount;
extern s8 gPlayerCount;

static u32 dyn_slotKey[26];
static s32 dyn_focusPhase;  /* 0 seek, 1 view, 2 done */
static s32 dyn_focusIndex;  /* index into the mailbox types */
static s32 dyn_focusSlot;   /* target slot + 1 */
static s32 dyn_focusHide;   /* slot + 1 that actor_drawPass skips */
static s32 dyn_focusStart;  /* frame the current phase began */
static s32 dyn_focusView;   /* view 0..3: front, left, back, right */
static s32 dyn_focusMoved;  /* the player was moved to a spawn record of the type */
static s32 dyn_focusOn;     /* the camera follows the target */
static s32 dyn_focusStage;  /* the step of the current view: 0 shot shown, 1 hide, 2 shot hidden, 3 next view */
static s32 dyn_focusFroze;  /* the focus code set the player's task_attrib bit 0x200 (it was clear) */
static Vec3f dyn_focusEye;
static Vec3f dyn_focusAt;

static void dyn_censusAdd(Actor *obj, s32 slot) {
    volatile u32 *e;
    u32 key;
    u32 n;
    u32 i;

    key = ((level & 0xFF) << 24) | ((obj->type & 0xFFFF) << 8) | obj->character_type;
    n = DYN_WORD(0x80400090);
    for (i = 0; i < n; i++) {
        e = (volatile u32 *)(DYN_CENSUS + i * 32);
        if (e[0] == key) {
            if (e[3] != DYN_FRAME_NOW) { /* frames, not actor-frames: two slots of one key count once */
                e[1] = e[1] + 1;
            }
            e[3] = DYN_FRAME_NOW;
            return;
        }
    }
    if (n >= DYN_CENSUS_N) {
        DYN_WORD(0x80400094) = DYN_WORD(0x80400094) + 1;
        return;
    }
    e = (volatile u32 *)(DYN_CENSUS + n * 32);
    e[0] = key;
    e[1] = 1;
    e[2] = DYN_FRAME_NOW;
    e[3] = DYN_FRAME_NOW;
    e[4] = obj->unique_id | (slot << 8) | (obj->baseCharacterType << 16) | (obj->drawtype << 24);
    e[5] = *(u32 *)&obj->xpos;
    e[6] = *(u32 *)&obj->ypos;
    e[7] = *(u32 *)&obj->zpos;
    DYN_WORD(0x80400090) = n + 1;
}

/* Stops (on) or releases the player: actor_updateAll skips an actor with task_attrib bit 0x200. The bit is
 * cleared only if this code set it. */
static void dyn_freezePlayer(s32 on) {
    if (on && !(movement_obj[0].task_attrib & 0x200)) {
        movement_obj[0].task_attrib |= 0x200;
        dyn_focusFroze = 1;
    } else if (!on && dyn_focusFroze) {
        movement_obj[0].task_attrib &= ~0x200;
        dyn_focusFroze = 0;
    }
}

static void dyn_shot(s32 type, s32 hidden) {
    DYN_WORD(0x80400044) = (type << 16) | (dyn_focusView << 8) | hidden;
    DYN_WORD(0x80400040) = DYN_WORD(0x80400040) + 1;
    dyn_log(251, type, 4 + hidden, dyn_focusView | ((dyn_focusSlot - 1) << 8), DYN_WORD(0x80400040));
}

/* The focus sequence: for each type of the mailbox, find the first actor of that type (slot >= gPlayerCount),
 * or move the player to the first spawn record of the type and wait for it, then point the camera at it from
 * four sides; at each side one screenshot with the actor and one without (actor_drawPass skips it).
 * A spawn record that is marked removed is put back first, so a type that only a script spawns shows too;
 * such an actor stands where its record puts it, without its script. With --focus-borrow, a type that has
 * no record in the level gets a removed record of Actor.type 2: the record's model id becomes the type. */
static void dyn_focusStep(void) {
    Actor *t;
    s32 type;
    s32 frame;
    s32 i;
    f32 size;
    f32 dist;
    f32 a;

    frame = DYN_FRAME_NOW;
    if (*(volatile u16 *)0x80400050 != 0x4643 || dyn_focusPhase == 2 || frame < *(volatile u16 *)0x80400054) {
        return;
    }
    if (dyn_focusIndex >= *(volatile u16 *)0x80400052 || dyn_focusIndex >= 16) {
        dyn_focusPhase = 2;
        dyn_focusOn = 0;
        dyn_focusHide = 0;
        dyn_freezePlayer(0);
        return;
    }
    type = *(volatile u16 *)(0x80400058 + dyn_focusIndex * 2);
    if (dyn_focusStart == 0) {
        dyn_focusStart = frame;
    }
    dyn_freezePlayer(dyn_focusOn || dyn_focusMoved); /* the player stands still while it is moved or hidden */
    DYN_WORD(0x80400080) = dyn_focusIndex;
    DYN_WORD(0x80400084) = dyn_focusPhase;
    DYN_WORD(0x80400088) = dyn_focusSlot;
    DYN_WORD(0x8040008C) = dyn_focusHide;
    if (dyn_focusPhase == 0) {
        for (i = gPlayerCount; i < 25; i++) {
            if (movement_obj[i].type != 0 && movement_obj[i].character_type == type) {
                dyn_focusSlot = i + 1;
                dyn_focusPhase = 1;
                dyn_focusOn = 0;
                dyn_focusStart = frame;
                dyn_focusView = 0;
                dyn_focusStage = 0;
                dyn_log(251, type, 1, i | (movement_obj[i].unique_id << 8), movement_obj[i].type);
                return;
            }
        }
        if (!dyn_focusMoved) {
            dyn_focusMoved = 1;
            /* no record of the type: borrow the first other record with Actor.type 2 (common) that is not in use */
            for (i = 0; i < gSpawnRecordCount; i++) {
                if (gSpawnRecords[i].type == type && gSpawnRecords[i].x != 0x7FFF) {
                    break;
                }
            }
            if (i == gSpawnRecordCount && (*(volatile u16 *)0x8040007C & 1)) {
                /* from record 5 on: the first records are the players' (a record below gPlayerCount spawns into a
                   player slot, collision_spawnObject), and collision_trySpawnRecord applies its distance rules
                   only from record 5 on */
                for (i = 5; i < gSpawnRecordCount; i++) {
                    if (gSpawnRecords[i].interaction_state == 2 && gSpawnRecords[i].removed == 1 &&
                        gSpawnRecords[i].x != 0x7FFF) {
                        gSpawnRecords[i].type = type;
                        gSpawnRecords[i].partSet = 0; /* not the parts of the record's own model */
                        dyn_focusMoved = 3;
                        break;
                    }
                }
            }
            for (; i < gSpawnRecordCount; i++) {
                if (gSpawnRecords[i].type == type && gSpawnRecords[i].x != 0x7FFF) {
                    /* a removed record (spawned only by a script, or done) is put back, so that
                       collision_trySpawnRecords spawns it */
                    if (gSpawnRecords[i].removed == 1) {
                        gSpawnRecords[i].removed = 0;
                        if (dyn_focusMoved == 1) {
                            dyn_focusMoved = 2;
                        }
                    }
                    movement_obj[0].xpos = movement_obj[0].old_xpos = gSpawnRecords[i].x + 150;
                    movement_obj[0].ypos = movement_obj[0].old_ypos = gSpawnRecords[i].y + 20;
                    movement_obj[0].zpos = movement_obj[0].old_zpos = gSpawnRecords[i].z + 150;
                    dyn_log(251, type, 2, i, gSpawnRecords[i].unique_id | (dyn_focusMoved << 8));
                    /* look up into the sky from above the record: a record with flags & 8 spawns only out of view */
                    dyn_focusEye.x = gSpawnRecords[i].x;
                    dyn_focusEye.y = gSpawnRecords[i].y + 3000.0f;
                    dyn_focusEye.z = gSpawnRecords[i].z;
                    dyn_focusAt.x = dyn_focusEye.x + 100.0f;
                    dyn_focusAt.y = dyn_focusEye.y + 1000.0f;
                    dyn_focusAt.z = dyn_focusEye.z;
                    dyn_focusOn = 1;
                    break;
                }
            }
        }
        if (frame - dyn_focusStart > *(volatile u16 *)0x80400056) {
            dyn_log(251, type, 3, dyn_focusMoved, 0);
            dyn_focusIndex++;
            dyn_focusStart = 0;
            dyn_focusMoved = 0;
            dyn_focusOn = 0;
        }
        return;
    }
    t = &movement_obj[dyn_focusSlot - 1];
    if (t->type == 0 || t->character_type != type) {
        dyn_log(251, type, 6, dyn_focusSlot - 1, dyn_focusView);
        dyn_focusPhase = 0;
        dyn_focusHide = 0;
        dyn_focusOn = 0;
        dyn_focusStart = frame;
        dyn_focusStage = 0;
        return;
    }
    size = t->bodyHeight;
    if (size < t->bodyRadius * 2) {
        size = t->bodyRadius * 2;
    }
    if (size < t->hitHeight) {
        size = t->hitHeight;
    }
    if (size < 50.0f) {
        size = 50.0f;
    }
    dist = size * 2.5f + 100.0f;
    a = (u16)(t->langle + dyn_focusView * 0x4000) * (6.2831853f / 65536.0f);
    dyn_focusAt.x = t->xpos;
    dyn_focusAt.y = t->ypos + size * 0.5f;
    dyn_focusAt.z = t->zpos;
    dyn_focusEye.x = t->xpos + sinf(a) * dist;
    dyn_focusEye.y = t->ypos + size * 0.8f + dist * 0.3f;
    dyn_focusEye.z = t->zpos + cosf(a) * dist;
    dyn_focusOn = 1;
    /* the steps of one view; >= so that a frame the game skips cannot lose a step */
    i = frame - dyn_focusStart;
    if (dyn_focusStage == 0 && i >= 25) {
        dyn_shot(type, 0);
        dyn_focusStage = 1;
    } else if (dyn_focusStage == 1 && i >= 30) {
        dyn_focusHide = dyn_focusSlot;
        dyn_focusStage = 2;
    } else if (dyn_focusStage == 2 && i >= 36) {
        dyn_shot(type, 1);
        dyn_focusStage = 3;
    } else if (dyn_focusStage == 3 && i >= 42) {
        dyn_focusHide = 0;
        dyn_focusStart = frame;
        dyn_focusStage = 0;
        if (++dyn_focusView == 4) {
            dyn_focusIndex++;
            dyn_focusPhase = 0;
            dyn_focusStart = 0;
            dyn_focusMoved = 0;
            dyn_focusOn = 0;
        }
    }
}

/* Once per frame, in actor_updateAll after collision_trySpawnRecords and the parity flip (census.tsv): the census of the live actors, a
 * transition event (tag 252) when a slot's type or character_type changes, and the focus sequence. */
s32 dyn_frame(void) {
    Actor *obj;
    u32 key;
    s32 i;

    for (i = 0; i < 26; i++) {
        obj = &movement_obj[i];
        key = 0;
        if (obj->type != 0) {
            key = ((obj->type & 0xFFFF) << 8) | obj->character_type;
            dyn_censusAdd(obj, i);
        }
        if (key != dyn_slotKey[i]) {
            dyn_log(252, i, dyn_slotKey[i], key, obj->unique_id);
            dyn_slotKey[i] = key;
        }
    }
    dyn_focusStep();
    return 0;
}

/* actor_drawPass (focus.tsv): nonzero for the actor to leave out of the frame (the target in a hidden shot,
 * and the player while the camera follows a target). */
s32 dyn_hidden(s32 slot) {
    return (dyn_focusHide != 0 && slot == dyn_focusHide - 1) || (dyn_focusOn && slot == 0);
}

/* camera_buildViewMatrix (focus.tsv): the eye and target of player 1's view while the camera follows a target. */
s32 dyn_focusCamera(Camera *camera, Vec3f *eye, Vec3f *at) {
    if (dyn_focusOn && camera->CNumber == 0) {
        *eye = dyn_focusEye;
        *at = dyn_focusAt;
    }
    return 0;
}
