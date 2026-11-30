/* Round 2 (names: runtime evidence), B3b-timedevent: the --append file of b3b-timedevent-level.tsv. What the level
 * channel (Actor.level, bone_addLevelCommands; event_moveMouthForTicks sets levelMode 3 for gEventParam ticks) moves on the
 * player. From frame 1350 the player's anim is frozen (Actor.animsp and its AnimInstance speed 0), and its level is
 * held at 0 in the gallery's first round (no part set) and at 255 in the next round (part set 60, on bone 12), so the
 * two rounds of OUT/tally/gallery/ differ only by the level and the part.
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/b3b-timedevent-level.tsv --append tools/dyntrace/names-rt2/b3b-timedevent-level.c --gallery 60-60 --frames 1520 --jobs 2 --out OUT L4 L0 */
s32 dyn_b3bLevel(Actor *actor, s32 channel, s32 channel2) {
    if (actor == &movement_obj[0] && DYN_FRAME_NOW >= 1350) {
        actor->animsp = 0.0f;
        if (actor->anim != NULL) {
            actor->anim->speed[0] = 0.0f;
        }
        actor->level = (dyn_galSet != 0) ? 255 : 0;
        actor->levelJitter = 0;
        actor->levelStep = 0;
        actor->levelMode = 1;
        if (DYN_FRAME_NOW == 1400 || DYN_FRAME_NOW == 1460) {
            dyn_log(170, (actor->type << 8) | actor->character_type, channel | (channel2 << 8), actor->level, dyn_galSet);
        }
    }
    return 0;
}
