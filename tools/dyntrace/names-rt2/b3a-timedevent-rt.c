/* names-rt2 B3a-timedevent: the --append file of b3a-timedevent-probes2.tsv (and of the proposer's first set, which
 * is not committed: it backs no name).
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/b3a-timedevent-probes2.tsv --append tools/dyntrace/names-rt2/b3a-timedevent-rt.c --input 1450-1453:B,2450-2453:B,2750-2753:B --frames 3300 --shots 1480,1530,1560,2100,2140,2560,2800 --jobs 1 --out OUT L41
 * dyn_b3 logs a distinct event (dyn_logu) whose first value is the current actor and its anim:
 * dyn_actorKey(gCurrentActor) | Actor.animseq << 16. One call per probe keeps the probed functions small. */
s32 dyn_b3(s32 tag, s32 b, s32 c, s32 d) {
    return dyn_logu(tag, dyn_actorKey(gCurrentActor) | (dyn_anim(gCurrentActor) << 16), b, c, d);
}
s32 dyn_b3owned(void) {
    Actor *o = event_getFirstOwnedObject(gCurrentActor);
    return o == NULL ? 0 : dyn_actorKey(o) | (((o - movement_obj) + 1) << 16);
}

/* b3a-timedevent-probes2.tsv: once per frame from frame 1440 to 3200, the player's anim, yspd and ypos, and whether
 * an actor of MODEL_ANVIL exists (actor_findByType): a = frame, b = anim | anvil << 16, c = (s32)yspd, d = (s32)ypos.
 * And the forced contexts of the run: frames 1400-1699 the context state 1 (actor_runPlayerAction's `state`),
 * frame 2000 inst_context 2, frames 2400-2999 the context state 0xF. */
s32 dyn_b3frame(void) {
    u32 dfr = *(volatile u32 *)0x8040003C;
    Actor *p = &movement_obj[0];

    if (dfr >= 1440 && dfr < 3200) {
        dyn_logu(192, dfr, p->animseq.uh | ((actor_findByType(MODEL_ANVIL) != NULL) << 16), (s32)p->yspd, (s32)p->ypos);
    }
    if (dfr == 2000 && p->mv != NULL) {
        p->mv->inst_context = 2;
    }
    return 0;
}
s32 dyn_b3state(Actor *actor, s32 nested, s32 state) {
    u32 dfr = *(volatile u32 *)0x8040003C;

    if (actor == &movement_obj[0] && nested == 0) {
        if (dfr >= 1400 && dfr < 1700) {
            return 1;
        }
        if (dfr >= 2400 && dfr < 3000) {
            return 0xF;
        }
    }
    return state;
}
