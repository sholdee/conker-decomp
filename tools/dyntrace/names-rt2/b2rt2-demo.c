/* names-rt2 (B2-particle): the --append file of b2rt2-demo-probes.tsv. It calls the emitter presets on the player
 * (object 0) or at the player's position while the player stands, so the camera behind the player shows them:
 * level 12: 1400 func_1516F1C0, 1700 func_1516F2F8, 2000 particle_spawnActorSmokeEmitters, 2300 func_1516FA88 (isAlt 0), 2600 func_1516FA88 (isAlt 1);
 * level 10: 1400 func_1516F548 with the arguments of cutscene 8 (command 0x1B), 1700 particle_spawnActorSmokeEmitters;
 * level 7: 1400 func_15170500 (isParticle 0). Tag 80 logs each call: level, which (1-7), frame.
 * # run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --out OUT --probes tools/dyntrace/names-rt2/b2rt2-demo-probes.tsv --append tools/dyntrace/names-rt2/b2rt2-demo.c --shots 1404,1412,1430,1460,1500,1704,1712,1730,1760,1800,2004,2012,2030,2060,2304,2312,2330,2360,2604,2612,2630,2660 --frames 2700 --jobs 1 L12 L10 L7 */
void func_1516F1C0(s32 object, s32 duration, u8 owner, s32 list);
void func_1516F2F8();
void particle_spawnActorSmokeEmitters(s32 object, s32 duration, u8 owner, s32 list);
void func_1516FA88(s16 x, s16 y, s16 z, s32 isAlt, u8 owner, s32 list);
void func_1516F548();
void func_15170500();
static u32 dyn_b2Last;
s32 dyn_b2Demo(void) {
    u32 fr = *(volatile u32 *)0x8040003C;
    s32 x = movement_obj[0].xpos, y = movement_obj[0].ypos, z = movement_obj[0].zpos;
    s32 w = 0;

    if (fr == dyn_b2Last) return 0;
    dyn_b2Last = fr;
    if (level == 12) {
        if (fr == 1400) { w = 1; func_1516F1C0(0, 200, 0xFF, 0); }
        if (fr == 1700) { w = 2; func_1516F2F8(0, 200, 120, 2, 0xFF, 0); }
        if (fr == 2000) { w = 3; particle_spawnActorSmokeEmitters(0, 180, 0xFF, 0); }
        if (fr == 2300) { w = 4; func_1516FA88(x, y + 60, z, 0, 0xFF, 0); }
        if (fr == 2600) { w = 5; func_1516FA88(x, y + 60, z, 1, 0xFF, 0); }
    }
    if (level == 10) {
        if (fr == 1400) {
            w = 6;
            func_1516F548(x + 20, y + 100, z, 200, 0, 0xB00, 0, 0xC8, 0x32, 0xA, 6, 7, 0xBE, 0xBE, 0xBE, 0xFF, 0);
            func_1516F548(x - 24, y + 101, z, 200, 0, 0x800, 0, 0xC8, 0x32, 0xA, 6, 7, 0xBE, 0xBE, 0xBE, 0xFF, 0);
        }
        if (fr == 1700) { w = 3; particle_spawnActorSmokeEmitters(0, 180, 0xFF, 0); }
    }
    if (level == 7 && fr == 1400) { w = 7; func_15170500(x, y + 68, z, 0, 0, 0xFF, 0); }
    if (w) dyn_log(80, level, w, fr, 0);
    return 0;
}
