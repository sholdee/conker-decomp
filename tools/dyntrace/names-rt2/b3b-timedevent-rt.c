/* Round 2 (names: runtime evidence), B3b-timedevent: the --append file of b3b-timedevent-probes2.tsv (and of the
 * proposer's first set, which is not committed: it backs no name).
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/b3b-timedevent-probes2.tsv --append tools/dyntrace/names-rt2/b3b-timedevent-rt.c --actions --frames 9000 --jobs 2 --out OUT L4 L39 L46 L60 L7 M3b7
 * One helper per probe kind keeps the probed functions small (the game code has little room). */
extern u8 dc_glbl_CharNum;
ModelAttachment *attach_find(Actor *owner, s32 setId, s32 index);

/* A handler that runs on gCurrentActor: a = gCurrentActor (dyn_actorKey) | its anim << 16, b, c as given, d = the caller. */
s32 dyn_b3bCur(s32 tag, s32 b, s32 c, s32 caller) {
    Actor *cur = gCurrentActor;

    dyn_logu(tag, dyn_actorKey(cur) | (dyn_anim(cur) << 16), b, c, caller);
    return 0;
}

/* A gHitReactionProcs handler: a = self << 16 | other; b = gCurrentActor; c = gCurrentActor is self | is other << 1 |
 * gCurrentActor->targetIndex << 8 | other's slot << 16 | dc_glbl_CharNum << 24; d = the caller. */
s32 dyn_b3bHit(s32 tag, Actor *self, Actor *other, s32 caller) {
    Actor *cur = gCurrentActor;

    dyn_logu(tag, (dyn_actorKey(self) << 16) | dyn_actorKey(other), dyn_actorKey(cur),
             (cur == self) | ((cur == other) << 1) | ((cur->targetIndex & 0xFF) << 8) |
                 (((other - movement_obj) & 0xFF) << 16) | (dc_glbl_CharNum << 24),
             caller);
    return 0;
}

/* The current actor's attachment of set 60: model | handler << 8 | (hookState & 0xFFFF) << 16; 0xFFFF for none. */
s32 dyn_b3bAtt60(void) {
    ModelAttachment *att = attach_find((Actor *)gCurrentActor, 60, 0);

    if (att == NULL) {
        return 0xFFFF;
    }
    return att->model | (att->handler << 8) | ((att->hookState & 0xFFFF) << 16);
}

/* Timed event 136: owner | movement_obj[owner].attach_char << 8 | gCurrentActor's slot << 16, and the two candidates
 * for the actor it names: movement_obj[owner] << 16 | movement_obj[owner - 1] (0xFFFF when owner is 0). */
s32 dyn_b3bOwner(void) {
    Actor *cur = gCurrentActor;

    return cur->owner | (movement_obj[cur->owner].attach_char << 8) | ((cur - movement_obj) << 16);
}
s32 dyn_b3bOwnerKeys(void) {
    Actor *cur = gCurrentActor;

    return (dyn_actorKey(&movement_obj[cur->owner]) << 16) |
           (cur->owner != 0 ? dyn_actorKey(&movement_obj[cur->owner - 1]) : 0xFFFF);
}
