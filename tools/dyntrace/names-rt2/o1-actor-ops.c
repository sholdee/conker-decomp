/* names-rt2, O1-actor-opcodes: the --append file of o1-actor-probes.tsv (script opcodes of class 2).
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/o1-actor-probes.tsv --append tools/dyntrace/names-rt2/o1-actor-ops.c --input walk --frames 4600 --jobs 1 --out OUT L12 L12s5 L4s1 L47 L20 L10 L39 L2s7
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/o1-actor-probes.tsv --append tools/dyntrace/names-rt2/o1-actor-ops.c --input mpfight --frames 6000 --jobs 1 --out OUT M1b3 M9b7
 * The script_actorCommand / script_actorQuery calls of the opcodes that open-questions.md S1 lists, as distinct
 * events, with the field that each case writes or reads. No tables, no switch, no float literals (README). */
extern PathNode *gPathNodes;
extern s32 gScriptCmdWordCount;

/* The object slot of an actor, 0xFF when it is not one. */
static s32 dyn_o1Slot(Actor *p) {
    if (!DYN_IS_RAM(p) || p < movement_obj || p >= movement_obj + 26) {
        return 0xFF;
    }
    return p - movement_obj;
}

/* u150: an actor command of the list: opcode | words << 8 | slot << 16, the actor, a[0], a[1].
 * u151: command 0x22 only: a[2], and the three words at 0x2D8 after the call would be written (logged at the call). */
s32 dyn_o1Cmd(Actor *obj, s32 objId, s32 opcode, s32 a0, s32 a1, s32 a2) {
    if (opcode == 0x1A || opcode == 0x22 || opcode == 0x29 || opcode == 0x58 || opcode == 0x6A || opcode == 0x6B ||
        opcode == 0x6C || opcode == 0x6D || opcode == 0x70 || opcode == 0x75 || opcode == 0x78 || opcode == 0x7B) {
        dyn_logu(150, (opcode & 0xFF) | ((gScriptCmdWordCount & 0xFF) << 8) | (dyn_o1Slot(obj) << 16), dyn_actorKey(obj),
                 a0, a1);
        if (opcode == 0x22) {
            dyn_logu(151, dyn_o1Slot(obj), dyn_actorKey(obj), a2, gScriptCmdWordCount);
        }
    }
    return 0;
}

/* u152: an actor query of the list: opcode | slot << 16, the actor, the field that the case reads, a[0]. */
s32 dyn_o1Query(Actor *obj, s32 objId, s32 opcode, s32 a0) {
    s32 v;

    if (!DYN_IS_RAM(obj)) {
        return 0;
    }
    v = -1;
    if (opcode == 0xA2 && DYN_IS_RAM(obj->mv)) {
        v = obj->mv->unk57;
    } else if (opcode == 0xAD) {
        v = obj->scriptVar;
    } else if (opcode == 0xD1 || opcode == 0xD2) {
        v = obj->unk22C;
    } else if (opcode == 0xD3 && DYN_IS_RAM(obj->mv)) {
        v = obj->mv->context_b;
    } else if (opcode == 0xD9 || opcode == 0xF3) {
        v = obj->unkA9;
    } else if (opcode == 0xF2) {
        v = obj->lifting;
    } else if (opcode != 0xCF) {
        return 0;
    }
    dyn_logu(152, (opcode & 0xFF) | (dyn_o1Slot(obj) << 16), dyn_actorKey(obj), v, a0);
    return 0;
}

/* The path node ids of the first four entries of nodes[] (query 0xCF), one byte each. */
s32 dyn_o1Ids(u8 *nodes, s32 count) {
    s32 out;
    s32 i;

    out = 0;
    for (i = 0; i < 4 && i < count; i++) {
        out |= (gPathNodes[nodes[i]].id & 0xFF) << (i * 8);
    }
    return out;
}

/* u160: the tank's driver: playernumber, its ActorCtl tankFlags, itemRemaining != 0, the tank. */
s32 dyn_o1Tank(Actor *tank) {
    Actor *driver;

    if (!DYN_IS_RAM(tank) || tank->playernumber == 0xFF || tank->playernumber >= 26) {
        return 0;
    }
    driver = &movement_obj[tank->playernumber];
    if (!DYN_IS_RAM(driver->mv)) {
        return 0;
    }
    dyn_logu(160, tank->playernumber, driver->mv->tankFlags, driver->mv->itemRemaining != 0, dyn_actorKey(tank));
    return 0;
}
