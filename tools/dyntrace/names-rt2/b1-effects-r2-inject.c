/* Round 2 (names: runtime evidence), B1-effects: the --append file of b1-effects-r2-probes.tsv.
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt2/b1-effects-r2-probes.tsv --append tools/dyntrace/names-rt2/b1-effects-r2-inject.c --frames 3900 --shots 1420,1450,1480,1640,1700,1800,2020,2060,2150,2360,2380,2420,2660,2680,2960,2980,3280,3350,3560,3580,3620 --jobs 1 --out OUT L4
 * dyn_inject runs once per frame (the actor_updateAll probe). At fixed frames it calls one candidate on the player
 * (movement_obj[0]), so the probes and the screenshots show what that candidate spawns. It calls each one once. */
void *blood_attachSprayDrip(Actor *actor, f32 rate, s16 lifetime, u8 owner, s32 list);
void *blood_attachImpactDrip(Actor *actor, u8 owner, s32 list);
void *blood_attachPreyDrip(Actor *actor, u8 owner, s32 list);
void effect_spawnBloodTrailRibbonAndLight(Actor *obj, u8 fxOwner, s32 fxList);
void effect_spawnBodyPartsBurst(Actor *obj, u8 owner, s32 list);
void func_15146BB8(s32 actor, s32 side, s32 strength);
void func_15146BD8(s32 actor, s32 side, s32 strength);
void *effect_spawnStatPickup(Vec3f *pos, f32 angle, u8 count, u8 altObjectType, u8 variant, u8 owner, s32 list);
void math_dirFromAngles(f32 yaw, f32 pitch, f32 length, Vec3f *out);

static s32 dyn_injectStep;

/* The position `dist` units from the player along its facing (theta, degrees), turned by `turn` degrees.
 * Integer arguments: the trace code may use only float literals that the ROM's rodata already has. */
static void dyn_aheadOfPlayer(s32 turn, s32 dist, Vec3f *out) {
    Actor *p = &movement_obj[0];
    Vec3f off;

    math_dirFromAngles((p->theta + turn) * 0.01745329238f, 0.0f, dist, &off);
    out->x = p->xpos + off.x;
    out->y = p->ypos;
    out->z = p->zpos + off.z;
}

s32 dyn_inject(void) {
    u32 fr = *(volatile u32 *)0x8040003C;
    Actor *p = &movement_obj[0];
    Vec3f pos;
    s32 i;

    if (dyn_injectStep == 0 && fr >= 1400) {
        dyn_injectStep = 1;
        dyn_log(150, 1, fr, 0, 0);
        blood_attachSprayDrip(p, 0.6f, 90, 0xFF, 1); /* the arguments of effect_spawnSprayAndDrip: 90 frames */
    } else if (dyn_injectStep == 1 && fr >= 1600) {
        dyn_injectStep = 2;
        dyn_log(150, 2, fr, 0, 0);
        blood_attachImpactDrip(p, 0xFF, 1); /* 320 frames */
    } else if (dyn_injectStep == 2 && fr >= 2000) {
        dyn_injectStep = 3;
        dyn_log(150, 3, fr, 0, 0);
        effect_spawnBloodTrailRibbonAndLight(p, 0xFF, 1); /* 300 frames */
    } else if (dyn_injectStep == 3 && fr >= 2350) {
        dyn_injectStep = 4;
        dyn_log(150, 4, fr, 0, 0);
        /* Variants 0, 1 and 2, side by side: with gTaskDoneBits[0x19] bit 2 clear (as here), variants 0 and 1 go to
         * func_151BEEE0 and variant 2 to the model effect (u159 and u160 show which). */
        for (i = 0; i < 3; i++) {
            dyn_aheadOfPlayer(270 + (i - 1) * 25, 200, &pos);
            effect_spawnStatPickup(&pos, p->theta, 1, 0, i, 0xFF, 1);
        }
    } else if (dyn_injectStep == 4 && fr >= 2650) {
        dyn_injectStep = 5;
        dyn_log(150, 5, fr, 0, 0);
        func_15146BB8((s32)p, 1, 130); /* strength 130: the footprint and the kind-2 spray (>= 115) */
        func_15146BB8((s32)p, 2, 130);
    } else if (dyn_injectStep == 5 && fr >= 2950) {
        dyn_injectStep = 6;
        dyn_log(150, 6, fr, 0, 0);
        func_15146BD8((s32)p, 1, 130);
        func_15146BD8((s32)p, 2, 130);
    } else if (dyn_injectStep == 6 && fr >= 3250) {
        dyn_injectStep = 7;
        dyn_log(150, 7, fr, 0, 0);
        blood_attachPreyDrip(p, 0xFF, 1); /* no lifetime flag: it lasts to the end of the run */
    } else if (dyn_injectStep == 7 && fr >= 3550) {
        dyn_injectStep = 8;
        dyn_log(150, 8, fr, 0, 0);
        effect_spawnBodyPartsBurst(p, 0xFF, 1);
    }
    return 0;
}
