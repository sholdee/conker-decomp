
/* ---- tools/dyntrace runtime (added to a copy of the tree for a test build; never committed into src/) ----
 * The trace buffer is in the upper 4 MB of RDRAM (0x80400000-0x807FFFFF). The game uses only the lower
 * 4 MB (heap_clearExpansionPak always clears gExpansionPak, and boot clears memory up to 0x80400000),
 * and mupen64plus emulates 8 MB, so nothing else writes there. tools/dyntrace/report.py reads the layout.
 *   0x80400000  'DYNT', layout version, slot count, ring size
 *   0x80400010  the warp mailbox ('DYNW', s16 level, s16 spawn point), written by the emulator front end
 *   0x80400018  set to 1 by dyn_menuPagesHook (warp.c) once the warp ran (a match: | its computer players << 8)
 *   0x8040001C  the multiplayer warp: u16 'MP' (0x4D50), then u16 mode row | bot count << 8 (warp.c)
 *   0x80400020  ring write index, entries dropped (ring full), entries dropped (tag cap)
 *   0x80400030  the stub switch: u16 'ST' (0x5354), then a u16 mask with one bit per --stub function,
 *               written by the emulator front end in the +stub scenarios
 *   0x8040003C  the frame number, written by the emulator front end (m64run.py) every frame
 *   0x80400040-0x804000BF  the shot request, the census, focus, distinct-event and gallery words (their sections)
 *   0x80400400  per-tag entry counts (256 words)
 *   0x80401000  one 128-byte slot per instrumented function (dyn_record)
 *   0x80430000  the event ring, 32-byte entries (dyn_log), up to 0x80700000
 *   0x80700000  the distinct-event table of dyn_logu (16384 32-byte entries), up to 0x80780000
 */
#define DYN_WORD(a) (*(volatile u32 *)(a))
#define DYN_SLOTS 0x80401000
#define DYN_RING 0x80430000
#define DYN_RING_N ((0x80700000 - DYN_RING) / 32)
#define DYN_TAG_CAP 3000
#define DYN_FRAME_NOW DYN_WORD(0x8040003C)
#define DYN_IS_RAM(p) ((u32)(p) >= 0x80000400 && (u32)(p) < 0x80400000)

extern s32 gTotalTicks;
extern s32 level;
extern void *gCurrentActor;
extern Actor movement_obj[];
extern SpawnRecord *gSpawnRecords;
extern u8 gSpawnRecordCount;
extern s8 gPlayerCount;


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

/* The parts below are compiled only for the modes of the run (instrument.py --define): the game code may not grow
 * past 0x1FC000 bytes (the page-fault handler pages in no more), and the original leaves only about 7.9 KB of room. */

#ifdef DYN_MODE_DISTINCT
/* ---- distinct events (probe tags written uNNN, and the hit, action and gallery modes) ----
 *   0x804000A0  entries in the table, events dropped (table full)
 *   0x80700000  the table: one 32-byte entry per distinct (level, tag, a, b, c, d): 0x80000000 | level << 8 | tag,
 *               a, b, c, d, the number of calls, the first frame and the last frame
 * dyn_logu counts the calls of each distinct tuple, and logs only the first one of each in the event ring (dyn_log),
 * so a probe that runs every frame does not fill the ring. tally.py reads the table.
 */
#define DYN_UNIQ 0x80700000
#define DYN_UNIQ_N 16384

s32 dyn_logu(s32 tag, s32 a, s32 b, s32 c, s32 d) {
    volatile u32 *e;
    u32 key;
    u32 h;
    s32 k;

    key = 0x80000000 | ((level & 0xFF) << 8) | (tag & 0xFF);
    h = key * 0x9E3779B1 ^ (u32)a * 0x85EBCA6B ^ (u32)b * 0xC2B2AE35 ^ (u32)c * 0x27D4EB2F ^ (u32)d * 0x165667B1;
    h ^= h >> 15;
    for (k = 0; k < 64; k++) {
        e = (volatile u32 *)(DYN_UNIQ + ((h + k) & (DYN_UNIQ_N - 1)) * 32);
        if (e[0] == 0) {
            e[1] = a;
            e[2] = b;
            e[3] = c;
            e[4] = d;
            e[5] = 1;
            e[6] = DYN_FRAME_NOW;
            e[7] = DYN_FRAME_NOW;
            e[0] = key;
            DYN_WORD(0x804000A0) = DYN_WORD(0x804000A0) + 1;
            dyn_log(tag, a, b, c, d);
            return 0;
        }
        if (e[0] == key && e[1] == (u32)a && e[2] == (u32)b && e[3] == (u32)c && e[4] == (u32)d) {
            e[5] = e[5] + 1;
            e[7] = DYN_FRAME_NOW;
            return 0;
        }
    }
    DYN_WORD(0x804000A4) = DYN_WORD(0x804000A4) + 1;
    return 0;
}

/* An actor as one number: (Actor.type & 0xFF) << 8 | character_type, 0xFFFF when p is not an actor in RAM. */
s32 dyn_actorKey(Actor *p) {
    if (!DYN_IS_RAM(p)) {
        return 0xFFFF;
    }
    return ((p->type & 0xFF) << 8) | p->character_type;
}

/* The actor that owns `p` (Actor.owner, slot + 1; a shot's or a thrown object's thrower) as dyn_actorKey, or 0xFFFF. */
s32 dyn_ownerKey(Actor *p) {
    if (!DYN_IS_RAM(p) || p->owner == 0 || p->owner > 26) {
        return 0xFFFF;
    }
    return dyn_actorKey(&movement_obj[p->owner - 1]);
}

/* The actor's current anim (Actor.animseq), 0xFFFF when p is not an actor in RAM. */
s32 dyn_anim(Actor *p) {
    if (!DYN_IS_RAM(p)) {
        return 0xFFFF;
    }
    return p->animseq.uh;
}

/* The actor that a hit comes from: the owners of `p` followed up to 3 steps (the scripted-hit dummy, a shot, the
 * shooter), else p itself (as an int: instrument.py declares the dyn_ functions int). */
s32 dyn_source(Actor *p) {
    s32 k;

    for (k = 0; k < 3 && DYN_IS_RAM(p) && p->owner != 0 && p->owner <= 26 && &movement_obj[p->owner - 1] != p; k++) {
        p = &movement_obj[p->owner - 1];
    }
    return (s32)p;
}

/* An actor's ActorCtl state: rt_context_b | weapon_status << 8, 0xFFFF when it has no ActorCtl. */
s32 dyn_ctx(Actor *p) {
    if (!DYN_IS_RAM(p) || !DYN_IS_RAM(p->mv)) {
        return 0xFFFF;
    }
    return p->mv->rt_context_b | (p->mv->weapon_status << 8);
}

extern const HitReaction gDefaultHitReactions[];
extern const HitReaction gKnockbackReactions[];
const HitReaction *actor_getHitReactions(Actor *actor);

/* Which hit-reaction table `table` is: 1 gDefaultHitReactions, 2 gKnockbackReactions, 3 the attacker's model table,
 * 4 the victim's model table (AnimHeader.hits, actor_getHitReactions), 0 another one. */
s32 dyn_hitTable(Actor *attacker, Actor *victim, const HitReaction *table) {
    if (table == gDefaultHitReactions) {
        return 1;
    }
    if (table == gKnockbackReactions) {
        return 2;
    }
    if (DYN_IS_RAM(attacker) && attacker->character_type != 0xFF && actor_getHitReactions(attacker) == table) {
        return 3;
    }
    if (DYN_IS_RAM(victim) && victim->character_type != 0xFF && actor_getHitReactions(victim) == table) {
        return 4;
    }
    return 0;
}

/* The hit census (hits.tsv): one call per probe site keeps the probed functions small. caller is dyn_caller() of
 * the probed function. Tags 240 and 245 (actor_applyHit), 241 (actor_resolveHit), 243 (actor_hitScripted). */
s32 dyn_hitApply(Actor *attacker, Actor *victim, const HitReaction *base, const HitReaction *hit, s32 index,
                 s32 damageMask, s32 caller) {
    s32 handler;
    s32 kind;
    s32 tb;
    Actor *src;

    handler = hit[index].handler ? hit[index].handler : base[index].handler;
    kind = ((hit[index].kind & 0x80) ? hit[index].kind : base[index].kind) & 0x7F;
    tb = dyn_hitTable(attacker, victim, base);
    src = (Actor *)dyn_source(attacker);
    dyn_logu(240, (index & 0xFF) | (handler << 8) | (kind << 16) | ((damageMask & 0xFF) << 24),
             (dyn_actorKey(attacker) << 16) | dyn_actorKey(victim),
             tb | (dyn_hitTable(attacker, victim, hit) << 4) | ((gCurrentActor == victim) << 8) |
                 ((gCurrentActor == attacker) << 9) | (dyn_ownerKey(attacker) << 16),
             caller);
    dyn_logu(245, (index & 0xFF) | (tb << 8), dyn_actorKey(src), dyn_anim(src), dyn_ctx(src));
    return 0;
}

s32 dyn_hitResolve(Actor *attacker, Actor *victim, const HitReaction *table, s32 index, s32 caller) {
    dyn_logu(241, (index & 0xFF) | ((table[index].kind & 0x7F) << 8) | (table[index].handler << 16) |
                      (dyn_hitTable(attacker, victim, table) << 24),
             (dyn_actorKey(attacker) << 16) | dyn_actorKey(victim), dyn_ownerKey(attacker), caller);
    return 0;
}

s32 dyn_hitScripted(Actor *victim, s32 flags, s32 sourceSlot, s32 caller) {
    dyn_logu(243, flags, dyn_actorKey(victim) | (dyn_actorKey(gCurrentActor) << 16),
             (sourceSlot < 0 || sourceSlot > 25) ? 0xFFFF
                 : dyn_actorKey(&movement_obj[sourceSlot]) | (dyn_actorKey((Actor *)dyn_source(&movement_obj[sourceSlot])) << 16),
             caller);
    return 0;
}

extern s32 gEventParam;

/* The action probes (actions.tsv): tags 230 (actor_playAnim), 231 (event_runTimedEvents), 233 (script_runActor). */
s32 dyn_playerAnim(Actor *actor, s32 anim, u16 *entry, s32 caller) {
    if (actor >= movement_obj && actor - movement_obj < gPlayerCount && anim != actor->animseq.uh) {
        dyn_logu(230, anim | (entry[1] << 16), dyn_actorKey(actor) | (actor->animseq.uh << 16), dyn_ctx(actor), caller);
    }
    return 0;
}

s32 dyn_timedEvent(Actor *obj, s32 id) {
    dyn_logu(231, id | (dyn_actorKey(obj) << 8) | ((obj >= movement_obj && obj - movement_obj < gPlayerCount) << 24),
             dyn_anim(obj), gEventParam, 0);
    return 0;
}

s32 dyn_scriptOp(Actor *obj) {
    const u8 *c;

    c = (const u8 *)obj->scriptCmd;
    dyn_logu(233, c[0] | (dyn_actorKey(obj) << 8), (c[1] << 24) | (c[2] << 16) | (c[3] << 8) | c[4], obj->intelwalk, 0);
    return 0;
}

/* Once per frame (actions.tsv): a distinct event (tag 234) when a player's ActorCtl state (rt_context_b,
 * weapon_status), Actor.type or character_type changes: a = the old state, b = the new one (dyn_ctx |
 * (type & 0xFF) << 16 | character_type << 24), c = the anim then, d = the slot. */
static u32 dyn_playerState[16];

s32 dyn_actionsFrame(void) {
    Actor *p;
    u32 key;
    s32 i;

    for (i = 0; i < gPlayerCount && i < 16; i++) {
        p = &movement_obj[i];
        key = dyn_ctx(p) | ((p->type & 0xFF) << 16) | (p->character_type << 24);
        if (key != dyn_playerState[i]) {
            dyn_logu(234, dyn_playerState[i], key, p->animseq.uh, i);
            dyn_playerState[i] = key;
        }
    }
    return 0;
}
#endif /* DYN_MODE_DISTINCT */

#if defined(DYN_MODE_FOCUS) || defined(DYN_MODE_GALLERY)
static s32 dyn_focusOn;     /* the camera follows the target */
static Vec3f dyn_focusEye;
static Vec3f dyn_focusAt;
static s32 dyn_galOn;      /* the camera shows the gallery views */
#endif

#ifdef DYN_MODE_CENSUS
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
static u32 dyn_slotKey[26];
#ifdef DYN_MODE_FOCUS
static s32 dyn_focusPhase;  /* 0 seek, 1 view, 2 done */
static s32 dyn_focusIndex;  /* index into the mailbox types */
static s32 dyn_focusSlot;   /* target slot + 1 */
static s32 dyn_focusHide;   /* slot + 1 that actor_drawPass skips */
static s32 dyn_focusStart;  /* frame the current phase began */
static s32 dyn_focusView;   /* view 0..3: front, left, back, right */
static s32 dyn_focusMoved;  /* the player was moved to a spawn record of the type */
static s32 dyn_focusStage;  /* the step of the current view: 0 shot shown, 1 hide, 2 shot hidden, 3 next view */
static s32 dyn_focusFroze;  /* the focus code set the player's task_attrib bit 0x200 (it was clear) */
#endif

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

#ifdef DYN_MODE_FOCUS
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
#endif /* DYN_MODE_FOCUS */

/* Once per frame, in actor_updateAll after collision_trySpawnRecords and the parity flip (census.tsv): the
 * census of the live actors, a transition event (tag 252) when a slot's type or character_type changes, and
 * the focus sequence. */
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
#ifdef DYN_MODE_FOCUS
    dyn_focusStep();
#endif
    return 0;
}

#ifdef DYN_MODE_FOCUS
/* actor_drawPass (focus.tsv): nonzero for the actor to leave out of the frame (the target in a hidden shot,
 * and the player while the camera follows a target). */
s32 dyn_hidden(s32 slot) {
    return (dyn_focusHide != 0 && slot == dyn_focusHide - 1) || (dyn_focusOn && slot == 0);
}
#endif
#endif /* DYN_MODE_CENSUS */

#ifdef DYN_MODE_GALLERY
/* ---- the part-set gallery (dyntrace.sh --gallery) ----
 *   0x804000B0  the gallery mailbox, written by the emulator front end: u16 'GA' (0x4741), u16 first frame,
 *               u16 first part set, u16 last part set (1-based gPartSets ids, collision_createPartSet)
 * From the first frame, for each set: put it on the player (collision_createPartSet(&movement_obj[0], set, 1.0f, 0)),
 * point the camera at the player from three sides (view 0, 1, 2: the player's facing angle + 0, 90 and 180 degrees)
 * with a screenshot at each (label 0x47000000 | set << 8 | view), then take it off again
 * (collision_removePartSet). 45 frames per set. A first round with no set (set 0) gives the shots to compare with.
 * Tag 250: a = set, b = 1 put on (c = nonzero if it made a part) / 2 shot (c = view, d = shot counter) / 3 taken off.
 */
void *collision_createPartSet(Actor *parent, s32 setId, f32 speed, s32 lifetime);
void collision_removePartSet(Actor *parent, s32 setId);

static s32 dyn_galSet;    /* the set on the player now; 0: none (the first round of shots, for comparison) */
static s32 dyn_galStarted;
static s32 dyn_galStart;  /* the frame it was put on */
static s32 dyn_galStage;

static void dyn_galleryView(s32 view) {
    Actor *t;
    f32 size;
    f32 dist;
    f32 a;

    t = &movement_obj[0];
    size = t->bodyHeight;
    if (size < t->hitHeight) {
        size = t->hitHeight;
    }
    if (size < 50.0f) {
        size = 50.0f;
    }
    dist = size * 1.5f + 40.0f;
    a = (u16)(t->langle + view * 0x4000) * (6.2831853f / 65536.0f);
    dyn_focusAt.x = t->xpos;
    dyn_focusAt.y = t->ypos + size * 0.55f;
    dyn_focusAt.z = t->zpos;
    dyn_focusEye.x = t->xpos + sinf(a) * dist;
    dyn_focusEye.y = t->ypos + size * 0.7f + dist * 0.15f;
    dyn_focusEye.z = t->zpos + cosf(a) * dist;
    dyn_galOn = 1;
}

static void dyn_galleryShot(s32 view) {
    DYN_WORD(0x80400044) = 0x47000000 | (dyn_galSet << 8) | view;
    DYN_WORD(0x80400040) = DYN_WORD(0x80400040) + 1;
    dyn_log(250, dyn_galSet, 2, view, DYN_WORD(0x80400040));
}

/* Once per frame (gallery.tsv, in actor_updateAll like the census hook). */
s32 dyn_galleryFrame(void) {
    s32 frame;
    s32 i;

    frame = DYN_FRAME_NOW;
    if (*(volatile u16 *)0x804000B0 != 0x4741 || frame < *(volatile u16 *)0x804000B2) {
        return 0;
    }
    if (!dyn_galStarted) {
        dyn_galStarted = 1;
        dyn_galSet = 0;
        dyn_galStart = frame;
        dyn_galStage = 0;
    }
    if (dyn_galSet > *(volatile u16 *)0x804000B6 || dyn_galSet > 175) {
        dyn_galOn = 0;
        return 0;
    }
    i = frame - dyn_galStart;
    if (DYN_IS_RAM(movement_obj[0].mv)) { /* no idle sequences (sitting down, looking around) during the gallery */
        movement_obj[0].mv->idle.timer = 0;
    }
    if (dyn_galOn) {
        dyn_galleryView(dyn_galStage >= 6 ? 2 : dyn_galStage >= 4 ? 1 : 0);
    }
    /* stage k starts at frame 0 (put on), then 18, 24 (view 0, shot), 26, 32 (view 1, shot), 34, 40 (view 2, the back,
     * shot) and 42 (take off). No switch and no table: rodata_extern.py points this file's .rodata references at
     * equal bytes in the ROM, which is right for a float but not for a jump table or an array. */
    while (dyn_galStage < 8 && i >= (dyn_galStage == 0 ? 0 : 18 + ((dyn_galStage - 1) >> 1) * 8 + ((dyn_galStage - 1) & 1) * 6)) {
        if (dyn_galStage == 0) {
            dyn_log(250, dyn_galSet, 1,
                    dyn_galSet != 0 && collision_createPartSet(&movement_obj[0], dyn_galSet, 1.0f, 0) != NULL, 0);
        } else if (dyn_galStage == 7) {
            if (dyn_galSet != 0) {
                collision_removePartSet(&movement_obj[0], dyn_galSet);
            }
            dyn_log(250, dyn_galSet, 3, 0, 0);
            dyn_galOn = 0;
        } else if (dyn_galStage & 1) {
            dyn_galleryView(dyn_galStage >> 1); /* stages 1, 3, 5: views 0, 1, 2 */
        } else {
            dyn_galleryShot((dyn_galStage >> 1) - 1); /* stages 2, 4, 6 */
        }
        dyn_galStage++;
    }
    if (dyn_galStage == 8 && i >= 45) {
        dyn_galSet = dyn_galSet == 0 ? *(volatile u16 *)0x804000B4 : dyn_galSet + 1;
        dyn_galStart = frame;
        dyn_galStage = 0;
    }
    return 0;
}
#endif /* DYN_MODE_GALLERY */

#if defined(DYN_MODE_FOCUS) || defined(DYN_MODE_GALLERY)
/* camera_buildViewMatrix (focus.tsv): the eye and target of player 1's view while the camera follows a target
 * (--focus) or shows the gallery (--gallery). */
s32 dyn_focusCamera(Camera *camera, Vec3f *eye, Vec3f *at) {
    if ((dyn_focusOn || dyn_galOn) && camera->CNumber == 0) {
        *eye = dyn_focusEye;
        *at = dyn_focusAt;
    }
    return 0;
}
#endif
