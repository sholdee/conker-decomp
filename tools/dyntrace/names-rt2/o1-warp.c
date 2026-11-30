/* names-rt2, O1-actor-opcodes: the --append file of o1-warp-probes.tsv. From frame 1400 to 1410 it puts the player
 * (movement_obj[0]) 150 above world object 0xF8 of LEVEL_W1_BARN_OUTSIDE (u172: its x, y, z), under zone 0x1F (the zone that task 50 enables; task 50 asks
 * actor query 0xA2), so that the B presses of --input run there. u169: the zone's kind, data1 and data2, once.
 * u171 (frame 1420): the zone's y, ySize, the player's y, xSize | flags << 16.
 * u170 (each frame from 1400): the player's context_b | rt_context_b << 8, unkA9, shad != 0 (in the air), the zone's subTypeData.
 * u152: actor query 0xA2 (as in o1-actor-ops.c): 0xA2 | slot << 16, the actor, ActorCtl.unk57, 0.
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/o1-warp-probes.tsv --append tools/dyntrace/names-rt2/o1-warp.c --input 1450-1456:B*20/70 --shot-on-tag 168 --frames 3000 --jobs 1 --out OUT L12 */
extern TriggerZone *zones;
WorldObject *gfx_findObjectById(u8 id);

s32 dyn_o1Warp(void) {
    TriggerZone *z;
    WorldObject *wo;

    if (level != 12 || DYN_FRAME_NOW < 1400 || !DYN_IS_RAM(zones)) {
        return 0;
    }
    z = &zones[0x1F];
    if (DYN_IS_RAM(movement_obj[0].mv)) {
        dyn_logu(170, movement_obj[0].mv->context_b | (movement_obj[0].mv->rt_context_b << 8), movement_obj[0].unkA9,
                 movement_obj[0].shad != 0.0f, z->subTypeData);
    }
    if (DYN_FRAME_NOW > 1410) {
        if (DYN_FRAME_NOW == 1420) {
            dyn_logu(171, z->y, z->ySize, (s32)movement_obj[0].ypos, z->xSize | (z->flags << 16));
        }
        return 0;
    }
    wo = gfx_findObjectById(0xF8);
    if (!DYN_IS_RAM(wo)) {
        return 0;
    }
    dyn_logu(172, wo->x, wo->y, wo->z, 0);
    movement_obj[0].xpos = wo->x;
    movement_obj[0].ypos = wo->y + 150;
    movement_obj[0].zpos = wo->z;
    movement_obj[0].old_xpos = movement_obj[0].xpos;
    movement_obj[0].old_ypos = movement_obj[0].ypos;
    movement_obj[0].old_zpos = movement_obj[0].zpos;
    dyn_logu(169, z->kind | (z->inactive << 8), z->data1, z->data2, (z->x << 16) | (z->z & 0xFFFF));
    return 0;
}

/* u152: actor query 0xA2 only. */
s32 dyn_o1QueryA2(Actor *obj, s32 opcode) {
    if (opcode != 0xA2 || !DYN_IS_RAM(obj) || !DYN_IS_RAM(obj->mv)) {
        return 0;
    }
    dyn_logu(152, 0xA2 | ((obj - movement_obj) << 16), dyn_actorKey(obj), obj->mv->unk57, 0);
    return 0;
}
