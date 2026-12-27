/* The stale-value observer (port/oracle/README.md, "Stale stack values"). Included by
   x86_64/dynarec.c of the pinned 2.6.0 core. It is a measuring tool only: it reads the emulated RAM and
   registers and changes nothing, so the test ROM, its trace code and its stack run as in any other capture.

   Each site is a PC in the US build where a routine is about to use bytes that no host code can give: a local that
   its code never writes, or a value computed from the bits of a heap address. At that
   PC the observer writes one row: the site, the oracle ring's committed write offset (0x80400204, the byte
   position in stream.bin where the record goes), the write cursor (0x8040021C, equal when no record is open), the
   STATE records so far (0x80400210), the running thread's id, $sp, the saved $ra and the bytes, in N64 memory
   order. port/oracle/stale.py turns the rows into STALE records.

   The bytes are either parts of the frame ($sp + offset), parts of a heap block (base register + offset), or the
   low byte of a register. A site with a gate
   register writes a row only when that register is not 0, and then also a comment line "# G site sp gate" with
   the register's value. A site with a gate function writes a row only when the function returns not 0, and then
   also the "# G" line with the word that the function gives. A check PC, where the routine reads the bytes, compares them with the row of the same
   $sp. A difference counts as a mismatch: then the site's PC is too early. A site with check PC 0 has no check.
   A heap site with a check register reads the block at that register at its check PC, which may be in another
   routine. It compares the bytes with the newest row of the same block, once per row: the first read after the
   row. */

struct stale_part { uint16_t offset, size; };
struct stale_site {
    uint32_t pc, site, check_pc, parts;
    struct stale_part part[4];
    uint32_t ra_offset; /* the saved $ra at $sp + ra_offset */
    uint32_t value_reg; /* not 0: the bytes are the low byte of this register (parts is 0) */
    uint32_t gate_reg;  /* not 0: a row only when this register is not 0 */
    /* not NULL: a row only when it returns not 0; it puts the word of the "# G" line in *gate */
    int (*gate_fn)(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
    uint32_t base_reg;  /* not 0: the parts are at this register + offset, not at $sp + offset */
    uint32_t check_reg; /* not 0: at the check PC the block is at this register; the check is the block's (above) */
};

static int stale_gate_ease(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_pan(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_ring(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_spawn_call(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_spawn_store(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_spawn(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_path_after(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_seq34_pan(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_fall(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_palette(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_floor(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_quad_arm(const uint32_t *ram, const int64_t *regs, uint32_t *gate);
static int stale_gate_quad(const uint32_t *ram, const int64_t *regs, uint32_t *gate);

static const struct stale_site stale_sites[] = {
    /* 1: swarm_createSwarm (0x15177F90), after the store of template.swarm (sw v0,188(sp)); the code then writes
       the other fields and runs the member loop. template is at 184($sp): steer at 192, subX subZ subY at 212.
       The check PC is the member copy, jal bcopy (template to the new member). */
    { 0x151780b0, 1, 0x1517820c, 2, { { 192, 4 }, { 212, 3 } }, 116, 0, 0 },
    /* 2: camera_updateFocus (0x151247C0), at andi t9,v1,0xff (slow = (s32)ext->ropePtr | ext->ladder, kept as a u8).
       The path is the one where ext (camera->mv) is not NULL. $t7 is ext->ropePtr (lw t7,156(v0)), $t8 is
       ext->ladder and $v1 is their or. The row is the byte slow, the low byte of $v1, and only when $t7 is not 0:
       the port's hook runs only while the player rides a rope. The code uses $v1 in the next instructions, so there
       is no check PC. */
    { 0x151247fc, 2, 0, 0, { { 0, 0 } }, 36, 3, 15 },
    /* 3: camera_easeHeight (0x1512E140), at beqz t1 (+0x280): the test of cappedByCeiling, the word at 68($sp) that
       lw t1,68(sp) loaded in the delay slot before. The routine reaches this PC only when camera->Mode bit 0x100 is
       clear, and then only on the paths that use the local. The row is the word, and only when the routine did not
       write it in this call (stale_gate_ease). $ra is at 36($sp). The next instruction uses $t1, so there is no
       check PC. */
    { 0x1512e3c0, 3, 0, 1, { { 68, 4 } }, 36, 0, 0, stale_gate_ease },
    /* 4: mp3_startTrackAt (0x10012718), at lhu a0,66(sp) (+0x94): the return from sound_getPanVolumeAt on the path
       where obj->CameraPtr is NULL. pan is the word at 60($sp) and attenuatedVolume the word at 56($sp). The row is
       the word pan, and only when the volume is 0: then sound_computePanVolume did not write the pan
       (stale_gate_pan). lw a2,60(sp) reads it two instructions later, in the delay slot of jal mp3_startTrack, and
       nothing writes it between, so there is no check PC. $ra is at 44($sp). */
    { 0x100127ac, 4, 0, 1, { { 60, 4 } }, 44, 0, 0, stale_gate_pan },
    /* 5: func_150B19E0 (hoverupdates.c, 0x150B19E0), at jal math_random (+0x1D4): the first instruction of the
       block that spawns a drop, after the tests actor->carried != 0 (beqzl t3) and (u8)math_random() < 40 (beqzl
       at). The block has no other exit, so the PC is the gate, as the port edit's place in the same block. The
       local BillboardTemplate particle is at 60($sp), and the routine never writes subX, subZ and subY (+0x1C to
       +0x1E, 88($sp)). The check PC is jal effect_spawnBillboard (+0x3AC), which copies the template into the
       drop. $ra is at 44($sp). */
    { 0x150b1bb4, 5, 0x150b1d8c, 1, { { 88, 3 } }, 44, 0, 0 },
    /* 6: camera_collide (cameraocclusion.c, 0x1512BB10), at jal collision_resolveActorWalls (+0x3AC). The stack
       Actor probe is at 116($sp) (addiu a3,sp,116), and the routine never writes character_type and drawtype (+0x04,
       +0x05: 120($sp)), inwater (+0xAD: 289($sp)) and noshove (+0xF8: 364($sp), a word). The wall code reads them.
       The call is the only path to them, so the PC is the gate, as the port edit's place just before the call. The
       delay slot writes only the argument slot 16($sp). The check PC is the return (+0x3B4): the callees have read
       the bytes, and none of them writes them. $ra is at 76($sp). */
    { 0x1512bebc, 6, 0x1512bec4, 3, { { 120, 2 }, { 289, 1 }, { 364, 4 } }, 76, 0, 0 },
    /* 8: the unset sound handle of a swarm actor (swarmactor.c), a heap field. effect_newObject takes
       the actor from heap_alloc, which does not clear it, and swarm_updateFlight reads actor->sound (+0xEE, a u16)
       and calls sound_isPlaying when it is not 0. Two places leave the field unset. They are the two rows of the
       site, and each is one port edit at the same place:
       - swarm_spawnRing (0x15175390), at bne t0,at (+0x4C0): the test baseType != 10 on the path of the first actor
         (bnez s6, i != 0, comes before it). The actor is $s0. A row only when baseType, the word at 224($sp), is not
         10 (stale_gate_ring). $ra is at 100($sp).
       - swarm_spawnScattered (0x15174FA4), at +0xA8: the first instruction after effect_newObject returned an actor
         (beqz v0, and move s1,v0 in its delay slot). The routine never writes the field. The actor is $s1. $ra is at
         92($sp).
       Nothing writes the field between these PCs and the read, so there is no check PC. */
    { 0x15175850, 8, 0, 1, { { 238, 2 } }, 100, 0, 0, stale_gate_ring, 16 },
    { 0x1517504c, 8, 0, 1, { { 238, 2 } }, 92, 0, 0, NULL, 17 },
    /* 9: the unset sound handle of a rope (swingrope.c), a heap field. rope_create takes the rope from
       effect_newObject (an uncleared heap block), copies the 0x24 bytes of spawn data to +0x10 to +0x33, and never
       writes soundHandle (+0x54, a u16). rope_update (0x151AD174) creaks when the rope swings hard: it reads the
       field (lhu a0,84(s0) at +0x6F4) and calls sound_isPlaying when it is not 0. The row PC is in rope_create
       (0x151ACBD4) at +0x74, the first instruction after effect_newObject returned a rope (bnez v0, and move v1,v0
       in its delay slot), where the port edit is. The rope is $v1. $ra is at 52($sp). The check PC is the read in
       rope_update, with the rope in $s0: the first read of each rope must give the row's bytes. */
    { 0x151acc48, 9, 0x151ad868, 1, { { 84, 2 } }, 52, 0, 0, NULL, 3, 16 },
    /* 10: the unset sound of a blood strip template. blood_spawnStrip copies the whole BloodStripDesc
       into the strip, and blood_destroyStrip and blood_freeStrip call sound_stop(strip->sound) when it is not 0. Four
       routines never write desc.sound (+0x2C, a u16). They are the four rows of the site, and each is one port edit
       just before the call:
       - effect_spawnTaskPulse (actortasks.c, 0x151AA48C), at jal blood_spawnStrip (+0xDC). desc is at 52($sp), so
         the field is at 96($sp). The delay slot writes only 44($sp) (the payload). $ra is at 20($sp).
       - particle_attachBloodStrip (segmentburst.c, 0x151937F4), at jal blood_spawnStrip (+0xD8), reached only when
         owner is not NULL and its type is not 0. desc is at 28($sp), the field at 72($sp). The delay slot writes
         80($sp) (desc.rate). $ra is at 20($sp).
       - effect_attachBone8SegmentStrip (oscillator.c, 0x150E9FE0), at jal blood_spawnStrip (+0xF0). desc is at
         44($sp), the field at 88($sp). The delay slot writes only 36($sp) (the oscillator's amplitude). $ra is at
         20($sp). Segment 12 reaches it first, at STATE 21,922.
       - blood_attachMirroredStrips (bloodstrips.c, 0x150C7020), at its first jal blood_spawnStrip (+0x110). desc is
         at 28($sp), the field at 72($sp). The delay slot writes only an argument register. $ra is at 20($sp). The
         routine spawns two strips from one desc, and no store reaches the field between the calls, so one row serves
         both. The early exit (owner == NULL) reaches neither PC.
       The check PC is the return of each call: blood_spawnStrip reads the field (memcpy) and writes no byte of
       desc. In particle_attachBloodStrip, 0x151938D4 is also the target of the branch of the type == 0 path
       (beq t6,zero at +0x2C), which makes no row (owner == NULL branches to +0xE4). There the check would compare
       the newest row of the same $sp, or count as unmatched. In the seven recordings of that time the
       checks rose by exactly the number of site-10 rows, so that path did not reach the check. */
    { 0x151aa568, 10, 0x151aa570, 1, { { 96, 2 } }, 20, 0, 0 },
    { 0x151938cc, 10, 0x151938d4, 1, { { 72, 2 } }, 20, 0, 0 },
    { 0x150ea0d0, 10, 0x150ea0d8, 1, { { 88, 2 } }, 20, 0, 0 },
    { 0x150c7130, 10, 0x150c7138, 1, { { 72, 2 } }, 20, 0, 0 },
    /* 11: the unset soundTimer of a falling stream. effect_createFallingStream (0x150DBD70) fills a
       stack StreamState at 72($sp) and never writes soundTimer (+0x114, a u8, so 348($sp); the US build has no store
       to 348 or 349). It copies the whole state into the effect, and effect_updateFallingStream plays the stream's
       first sound when the timer runs out. The PC is jal memcpy (+0x7C8), reached only when effect_newEffectObj gave
       an actor, where the port edit is. The delay slot writes only $a2. $ra is at 52($sp). The check PC is the return
       (+0x7D0): memcpy reads the byte and writes no byte of the frame. */
    { 0x150dc538, 11, 0x150dc540, 1, { { 348, 1 } }, 52, 0, 0 },
    /* 12: the unset type of actor_startSpawnCutscene (0x1507DFE4), a word at 56($sp).
       player_getSpawnPoint (0x15084D70) writes *outLinkFlag (0 or 1) only at three stores, sw zero,0(a0) (+0x42C and
       +0x440) and sw t9,0(a0) (+0x44C), for a spawn point with a link. The entry at the jal player_getSpawnPoint
       (+0x64) and the three entries at the stores write no row: they note which address the call wrote
       (stale_gate_spawn_call, stale_gate_spawn_store). The row is at lw v0,56(sp) (+0x80), the read, and only when the
       call did not write 56($sp) (stale_gate_spawn): the port edit marks the same case with a value that the call
       never writes. $ra is at 52($sp). There is no check PC: the row is taken at the load, and no instruction between
       the load and the first use of $v0, bnez v0 (+0x9C), writes 56($sp). */
    { 0x1507e048, 12, 0, 0, { { 0, 0 } }, 52, 0, 0, stale_gate_spawn_call },
    { 0x1508519c, 12, 0, 0, { { 0, 0 } }, 0, 0, 0, stale_gate_spawn_store },
    { 0x150851b0, 12, 0, 0, { { 0, 0 } }, 0, 0, 0, stale_gate_spawn_store },
    { 0x150851bc, 12, 0, 0, { { 0, 0 } }, 0, 0, 0, stale_gate_spawn_store },
    { 0x1507e064, 12, 0, 1, { { 56, 4 } }, 52, 0, 0, stale_gate_spawn },
    /* 13: the unset afterBestDist of sound_computePathPanVolume (soundpan.c, 0x1000A750). The local is $s4
       in the loop, with its home word at 168($sp): the code loads $s4 from 168($sp) before the loop (+0x90, or +0x194
       when count % 4 == 0), stores it back after the loop (+0x4CC) and loads it again (+0x504). So when the loop never
       sets it, $s4 is the word that was at 168($sp) on entry. The PC is slt at,s3,s4 (+0x688), the compare of the
       "outside" branch, just after the return of jal math_dot3; $s4 is callee-saved, so it still equals 168($sp). The
       row is that word, and only when the loop ended with best at the last point and never set afterBestDist
       (stale_gate_path_after). The other compare (+0x524) decides only when best < count - 1, and then the loop always
       set the local. $ra is at 76($sp). The row is taken at the read, so there is no check PC. */
    { 0x1000add8, 13, 0, 1, { { 168, 4 } }, 76, 0, 0, stale_gate_path_after },
    /* 14: the unset pan of music_updateSeq34 (tune.c, 0x1000BF60). The frame is 96 bytes: pan is the word
       at 72($sp) (addiu t7,sp,72 at +0xA4), volume the word at 76($sp) (addiu t8,sp,76 at +0xA8). The PC is lw
       v0,76(sp) (+0xD4), the return of the first jal sound_getPanVolumeAt (+0xCC); its delay slot writes only the
       argument slot 32($sp). The row is the word pan, and only when the volume is 0: then sound_computePanVolume did
       not write the pan (stale_gate_seq34_pan). lw v1,72(sp) (+0x124) reads it, and nothing writes 72($sp) between:
       the stores there are to 64($sp) and 76($sp), and the call between (audio_setChannelsFade) writes no word of
       this frame above its argument slots. So there is no check PC. The later calls write pan or keep this word.
       $ra is at 44($sp). Segment 11 reaches it at STATE 135,314. */
    { 0x1000c034, 14, 0, 1, { { 72, 4 } }, 44, 0, 0, stale_gate_seq34_pan },
    /* 15: the unset fractions of two billboard templates. Each routine fills a stack
       BillboardTemplate and never writes subX, subZ and subY (+0x1C to +0x1E, the 1/256 parts of x, z and y).
       effect_spawnBillboard copies all 0x38 bytes into the particle, and effect_updateBillboard moves it in 24.8 fixed
       point from them. Two routines are the two rows of the site, as site 5 (func_150B19E0) is for its drop, and each
       is one port edit just before the call:
       - particle_spawnFallingParticle (fallingparticle.c, 0x151B9690), at jal effect_spawnBillboard (+0x2BC). The
         frame is 144 bytes; the template is at 88($sp) (addiu a0,sp,88), so the fractions are at 116($sp). The
         routine stores to 114($sp) and 119($sp) and no byte between. The delay slot writes only 20($sp). $ra is at
         28($sp). The check PC is the return (+0x2C4). The "# G" word is kind << 16 | velY: kind (the word at
         148($sp)) 0 calls math_randomU8 when the particle lands (stale_gate_fall writes a row at every call).
       - particle_spawnWakePuff (wakepuff.c, 0x15174690), at jal effect_spawnBillboard (+0x274), reached only when the
         object is not in water. The template is at 64($sp), the fractions at 92($sp); velX and velZ are 0, so only
         subY moves the puff. The delay slot writes only 20($sp). $ra is at 44($sp). The check PC is the return
         (+0x27C); the two exits of the routine branch to +0x280.
       particle_updatePuffQuad (puffquad.c, 0x15166B50) also leaves the fractions of its template unset (112($sp), the
       fractions at 140($sp), set up at +0x58 for the three jal effect_spawnBillboard of the loop at +0x1B0). It has
       no row and no port edit: all its velocities and accelY are 0, so the fractions never move
       the quad, and no code reads them. The measuring pass had a third row
       { 0x15166ba8, 15, 0x15166d00, 1, { { 140, 3 } }, 100, 0, 0 }: 5 reads in the recordings. */
    { 0x151b994c, 15, 0x151b9954, 1, { { 116, 3 } }, 28, 0, 0, stale_gate_fall },
    { 0x15174904, 15, 0x1517490c, 1, { { 92, 3 } }, 44, 0, 0 },
    /* 16: particle_updateActorEmitter (actoremitter.c, 0x1518D6E0), its local spawnFlag, the byte at 174($sp) (frame
       416). The routine passes its address to the spawn callback (addiu a1,sp,174
       at +0x818) and never stores to it; lbu t5,174(sp) at +0x848 reads it as the flip argument of
       particle_newQuadParticleWhite. particle_pickBlackTexture writes it first (*flip = 2), but
       particle_pickPaletteTexture (0x1518E5D8) only ORs bit 0 into it, when math_random() & 1. The row is at the
       jalr t9 of the callback (+0x834), only when $t9 is particle_pickPaletteTexture (stale_gate_palette), once for
       each call of the callback: the port edit is just before the same call, when tmpl->spawnCb is 1. The "# G"
       word is $s2, the emitter (or s2,a0,zero at +0x8). The delay slot is a nop. The callee may OR 1 into the byte,
       so a check at the return would differ from the row: no check PC, as sites 3, 4 and 14. Rows after the first
       in one routine call carry the earlier callbacks' ORs of that call. $ra is at 92($sp). */
    { 0x1518df14, 16, 0, 1, { { 174, 1 } }, 92, 0, 0, stale_gate_palette },
    /* 17: the unset flags of the SteamWobble extra of the two area sprite spawners (areaparticles.c). Each fills a
       stack SteamWobble and never writes kind, flags and pad1A (+0x18 to +0x1B); memcpy(obj + 1, &extra, 28) copies
       them into the particle, and particle_wobbleSteamSize (steam.c) reads bit 0 of flags (WOBBLE_FLAG_FIXED_SIZE) at
       each update. Update function 23 reads nothing else of the tail, so the row is the flags byte only, at the jal
       memcpy (reached only when obj is not NULL), once for each particle: the port edit is just before the same memcpy.
       - particle_spawnAreaSprites (0x1500C8D0), frame 288, extra at 140($sp) (addiu a1,sp,140), so flags is at
         165($sp); the routine stores 140..163 and nothing in 164..167. jal memcpy at +0x538.
       - particle_spawnAreaLargeSprites (0x1500DE88), frame 280, extra at 132($sp), flags at 157($sp); stores
         132..155 and none in 156..159. jal memcpy at +0x598.
       The delay slots write only $a2. No check PC: memcpy only reads the bytes, and the return is also reached when
       obj is NULL, with no row. $ra is at 84($sp) in both. The measuring pass had these rows
       with the 4 bytes of the tail ({ 164, 4 } and { 156, 4 }). */
    { 0x1500ce08, 17, 0, 1, { { 165, 1 } }, 84, 0, 0 },
    { 0x1500e420, 17, 0, 1, { { 157, 1 } }, 84, 0, 0 },
    /* 19: the unset othermodeH and othermodeL of particle_drawFloorSprite (floorsprite.c, 0x151720C4). Frame 208:
       othermodeH is the word at 132($sp) and othermodeL the word at 128($sp). The routine writes them only in the
       switch under cycle != newCycle; beq t0,v1 (+0x124) skips it, and lw t5,132(sp) (+0x1F8) and lw a2,128(sp)
       (+0x218) load them for math_gfxSetOtherMode. The row is at that beq, and only when $t0 (the cached cycle) equals
       $v1 (the new one) (stale_gate_floor): the port edit is the else of the same test. The bytes are the word at
       132($sp), then the word at 128($sp). The delay slot loads only 140($sp). The "# G" word is $v1, the cycle.
       Nothing writes 128 or 132 between the beq and the loads, so there is no check PC. $ra is at 52($sp).
       The measuring pass also had two rows numbered 18 at the jal sprite_newSprite2DDefault
       of beam_showFadeSprite and sprite_showFadeSprite ({ 92, 1 }, desc.cycleType): 0 at all 20 reads, so that byte is
       a constant edit, and site 18 is not used. */
    { 0x151721e8, 19, 0, 2, { { 132, 4 }, { 128, 4 } }, 52, 0, 0, stale_gate_floor },
    /* 20: gActorQuadAnchor (actorquad.c, the static s16[1][3] at 0x800C3FC4, just after gActorQuadVtx[1]).
       model_allocActorQuadVtx (0x15004D50) stores the pointer of each view 1 to gScreenLayout at gActorQuadVtx[i] with
       sw v0,0(s1) (+0x5C), so the stores of views 1 and 2 land on the anchor (0x800C3FC4 to 0x800C3FCA). That store
       arms the site (stale_gate_quad_arm, never a row). The port edit takes the bytes at the first call of
       model_placeActorQuadAnchor (0x15036570) after that. Its first use of the anchor is a row: the snap branch's first
       store, sh t9,0(v0) (+0x120), before it overwrites the bytes, or the ease branch's first read, lh t2,0(v0)
       (+0x248). $v0 is the anchor of the index; the row is the 6 bytes there (x, y, z), only when the site is armed and
       $v0 is 0x800C3FC4 (index 0, the only index that model_drawActorQuad places), and it disarms the site
       (stale_gate_quad). The "# G" word is gScreenLayout (0x80082FA0). No check PC: the row is at the use. $ra is at
       36($sp) in both routines. */
    { 0x15004dac, 20, 0, 0, { { 0, 0 } }, 36, 0, 0, stale_gate_quad_arm },
    { 0x15036690, 20, 0, 1, { { 0, 6 } }, 36, 0, 0, stale_gate_quad, 2 },
    { 0x150367b8, 20, 0, 1, { { 0, 6 } }, 36, 0, 0, stale_gate_quad, 2 },
    /* 21: the unset soundHandle2 of effect_spawnActorBeam (areaspray.c, 0x150FCFD4). Frame 456: the local
       ActorBeamState ext is at 212($sp), and the routine never writes soundHandle2 (+0x56, a u16, so 298($sp); the US
       build has no store to 298 or 299). memcpy(dst, &ext, 0x5C) copies it into the particle, and
       effect_releaseActorBeam calls sound_stop when it is not
       0. The PC is jal memcpy (+0x340), reached only when particle_newQuadParticle gave a particle (beq v0,zero at
       +0x330 skips it), where the port edit is. The delay slot writes only $a2. $ra is at 84($sp). The check PC is
       the return (+0x348): memcpy reads the bytes and writes no byte of the frame. In a recording of a long multiplayer
       match (STATE 37,831) the bytes are 0x00FF: mp_update's text_setColor(0xFF, ...) homed its a0 at that address in
       the same frame. */
    { 0x150fd314, 21, 0x150fd31c, 1, { { 298, 2 } }, 84, 0, 0 },
};
/* STALE_ROWS: with sites 1 to 10, the whole Barn to Cog recording (124,643 callbacks) used 63,030 rows and Cog to
   Bronto 49,330, close to the old limit of 1 << 16 (no row was lost). More sites are coming, so the limit is 1 << 18
   (about 15 MB). Site 15 writes a row for each falling particle and wake puff, so the limit is now 1 << 20
   (about 60 MB). When rows are lost, the header's reads exceed its rows and stale.py refuses the file. */
enum { STALE_SITES = sizeof(stale_sites) / sizeof(stale_sites[0]), STALE_ROWS = 1 << 20, STALE_BYTES = 16 };

struct stale_row {
    uint32_t site, offset, cursor, states, thread, sp, ra, gate, size;
    uint32_t base, checked; /* a heap site: the block, and 1 once its check ran (not written to stale.tsv) */
    uint8_t bytes[STALE_BYTES];
};
static struct stale_row stale_rows[STALE_ROWS];
static size_t stale_nrows;
static uint64_t stale_total, stale_checks, stale_mismatches, stale_unmatched;
static const char *stale_path;

static uint32_t stale_word(const uint32_t *ram, uint32_t addr) { return ram[(addr & 0x7fffff) / 4]; }
static uint8_t stale_byte(const uint32_t *ram, uint32_t addr)
{
    return (uint8_t)(stale_word(ram, addr) >> (24 - 8 * (addr & 3)));
}

/* Site 3: camera_easeHeight writes cappedByCeiling only when camera->AvailableModes (132($s0)) has bit 0x10 clear and
   CharPtr->floorY (384) is below CharPtr->ceilingY (380), with CharPtr at 976($s0) (c.lt.s: false when a value is
   NaN). Not 0 when the local is unset: the port edit uses the same test. No call or store to these fields comes
   between the test and the read. The "# G" word is AvailableModes. */
static int stale_gate_ease(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    uint32_t camera = (uint32_t)regs[16], modes = stale_word(ram, camera + 132), character = stale_word(ram, camera + 976);
    uint32_t floor_word = stale_word(ram, character + 384), ceiling_word = stale_word(ram, character + 380);
    float floor_y, ceiling_y;

    memcpy(&floor_y, &floor_word, sizeof(floor_y));
    memcpy(&ceiling_y, &ceiling_word, sizeof(ceiling_y));
    *gate = modes;
    return (modes & 0x10) != 0 || !(floor_y < ceiling_y);
}

/* Site 4: sound_computePanVolume writes the pan only when its gain is above 400, and then the volume is at least
   (401 * 24000) >> 15 = 293, because both callers of mp3_startTrackAt pass a volume of 24000 or more. So a volume of
   0 (the word at 56($sp)) is exactly the unset case: the port edit uses the same test. The "# G" word is the word at
   64($sp), whose low half is the track id. */
static int stale_gate_pan(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    uint32_t sp = (uint32_t)regs[29];

    *gate = stale_word(ram, sp + 64);
    return stale_word(ram, sp + 56) == 0;
}

/* Site 8, swarm_spawnRing: the first actor gets a sound only when baseType (the word at 224($sp)) is 10. The "# G"
   word is baseType. */
static int stale_gate_ring(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    *gate = stale_word(ram, (uint32_t)regs[29] + 224);
    return *gate != 10;
}

/* Site 12: the address that the newest player_getSpawnPoint call of actor_startSpawnCutscene wrote, 0 when it wrote
   none. The call entry clears it, a store entry sets it to $a0 (outLinkFlag), and neither writes a row. The read
   writes a row only when the call did not write 56($sp). The "# G" word is the address that the call wrote. */
static uint32_t stale_spawn_written;

static int stale_gate_spawn_call(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    (void)ram, (void)regs, (void)gate;
    stale_spawn_written = 0;
    return 0;
}

static int stale_gate_spawn_store(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    (void)ram, (void)gate;
    stale_spawn_written = (uint32_t)regs[4];
    return 0;
}

static int stale_gate_spawn(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    (void)ram;
    *gate = stale_spawn_written;
    return stale_spawn_written != (uint32_t)regs[29] + 56;
}

/* The bytes of a site, at $sp + offset, or at base_reg + offset when base_reg is not 0. */
static size_t stale_read(const uint32_t *ram, const int64_t *regs, const struct stale_site *s, uint32_t sp,
                         uint32_t base_reg, uint8_t *out)
{
    size_t n = 0;
    uint32_t i, k;
    if (s->value_reg != 0) {
        out[n++] = (uint8_t)regs[s->value_reg];
        return n;
    }
    if (base_reg != 0)
        sp = (uint32_t)regs[base_reg];
    for (i = 0; i < s->parts; ++i)
        for (k = 0; k < s->part[i].size && n < STALE_BYTES; ++k)
            out[n++] = stale_byte(ram, sp + s->part[i].offset + k);
    return n;
}

/* Site 13: the loop of sound_computePathPanVolume again, from N64 RAM, as the US build compiles it:
   - path: sll t8,a0,0x2 / sw t8,108(sp) (+0x64, +0x68), so path = the word at 108($sp) / 4.
   - count: lw t6,8456(0x800d << 16) = gSpawnPathCounts (+0x2C, +0x30), addu t7,t6,a0 / lbu s5,0(t7) (+0x3C, +0x40).
   - points: lw t9,8452(0x800d << 16) = gSpawnPaths (+0x5C, +0x60), lw t1,0(t9 + path * 4) (+0x74), stride 8
     (addiu t1,t1,8), x y z by lh 0, 2 and 4 (+0xA4 to +0xAC).
   - x, y and z: lw s0,228(sp), lw s1,232(sp), lw s2,236(sp) (+0xA0, +0x9C and +0x98, the caller's argument words).
   - bestDist = 0x7FFFFFFF (lui v0,0x7fff / ori t3,v0,0xffff / move t5,t3), best = -2 (li ra,-2).
   - dist: subu a1,s0,t9 (32-bit), multu a1,a1 / mflo (low 32 bits), the same for y and z, addu (32-bit wrap).
   - slt at,t0,t5 (signed dist < bestDist): best = i (move ra,t2), beforeBestDist = prevDist (move s3,t3),
     bestDist = dist (t5).
   - else bnel t2,t8 with t8 = ra + 1 (addiu t8,ra,1): when i == best + 1, afterBestDist = dist (addu s4,...).
   - prevDist = dist (move t3,t0 in the delay slot of bne t4,t2).
   Not 0 when best ends at count - 1 and afterBestDist was never set. The "# G" word is path << 16 | count << 8 |
   (the word at 96($sp) / 8) & 0xFF: $v1 = best * 8 after the first adjustment (sw v1,96(sp) at +0x684), so the
   last byte must be count - 2. */
static int stale_gate_path_after(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    uint32_t sp = (uint32_t)regs[29], path = stale_word(ram, sp + 108) / 4;
    uint32_t count = stale_byte(ram, stale_word(ram, 0x800d2108) + path);
    uint32_t points = stale_word(ram, stale_word(ram, 0x800d2104) + path * 4);
    uint32_t x = stale_word(ram, sp + 228), y = stale_word(ram, sp + 232), z = stale_word(ram, sp + 236);
    int32_t best = -2, bestDist = 0x7fffffff, i;
    int set = 0;

    for (i = 0; i < (int32_t)count; i++) {
        uint32_t a = points + (uint32_t)i * 8;
        uint32_t px = (uint32_t)(int32_t)(int16_t)(stale_byte(ram, a) << 8 | stale_byte(ram, a + 1));
        uint32_t py = (uint32_t)(int32_t)(int16_t)(stale_byte(ram, a + 2) << 8 | stale_byte(ram, a + 3));
        uint32_t pz = (uint32_t)(int32_t)(int16_t)(stale_byte(ram, a + 4) << 8 | stale_byte(ram, a + 5));
        uint32_t dx = x - px, dy = y - py, dz = z - pz;
        int32_t dist = (int32_t)(dx * dx + dy * dy + dz * dz);

        if (dist < bestDist) {
            best = i;
            bestDist = dist;
        } else if (i == best + 1) {
            set = 1;
        }
    }
    *gate = path << 16 | (count & 0xff) << 8 | ((stale_word(ram, sp + 96) / 8) & 0xff);
    return best == (int32_t)count - 1 && !set;
}

/* Site 14: sound_getPanVolumeAt passes the volume 0x7FFF, and sound_computePanVolume writes the pan only when its gain
   is above 400; then the volume is at least (401 * 0x7FFF) >> 15 = 400. So a volume of 0 (the word at 76($sp)) is
   exactly the unset case: the port edit uses the same test. The "# G" word is the state, the word at 96($sp). */
static int stale_gate_seq34_pan(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    uint32_t sp = (uint32_t)regs[29];

    *gate = stale_word(ram, sp + 96);
    return stale_word(ram, sp + 76) == 0;
}

/* Site 15, particle_spawnFallingParticle: a row at every call. The "# G" word is the particle's kind (the word at
   148($sp)) in the high half and its velY (the halfword at 120($sp), +0x20 of the template) in the low half. */
static int stale_gate_fall(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    uint32_t sp = (uint32_t)regs[29];

    *gate = (stale_word(ram, sp + 148) & 0xffff) << 16 | (stale_word(ram, sp + 120) >> 16);
    return 1;
}

/* Site 16: a row only at the call of particle_pickPaletteTexture ($t9); "# G" is $s2, the emitter. */
static int stale_gate_palette(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    (void)ram;
    *gate = (uint32_t)regs[18];
    return (uint32_t)regs[25] == 0x1518e5d8u;
}

/* Site 19: a row only when the cached cycle $t0 equals the new cycle $v1 (the switch is skipped); "# G" is $v1. */
static int stale_gate_floor(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    (void)ram;
    *gate = (uint32_t)regs[3];
    return (uint32_t)regs[8] == (uint32_t)regs[3];
}

/* Site 20: armed by a store of model_allocActorQuadVtx at $s1 inside gActorQuadAnchor; never a row. */
static uint32_t stale_quad_armed;
static int stale_gate_quad_arm(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    (void)ram;
    (void)gate;
    if ((uint32_t)regs[17] >= 0x800c3fc4u && (uint32_t)regs[17] < 0x800c3fcau)
        stale_quad_armed = 1;
    return 0;
}

/* Site 20: a row at the first use of the anchor of index 0 after the site is armed; "# G" is gScreenLayout. */
static int stale_gate_quad(const uint32_t *ram, const int64_t *regs, uint32_t *gate)
{
    if (!stale_quad_armed || (uint32_t)regs[2] != 0x800c3fc4u)
        return 0;
    stale_quad_armed = 0;
    *gate = stale_word(ram, 0x80082fa0);
    return 1;
}

static void stale_record(uint32_t index)
{
    struct r4300_core *r4300 = &g_dev.r4300;
    const uint32_t *ram = r4300->rdram->dram;
    const int64_t *regs = r4300_regs(r4300);
    const struct stale_site *s = &stale_sites[index];
    uint32_t sp = (uint32_t)regs[29], thread = stale_word(ram, 0x8002be00), gate = 0;
    struct stale_row *row;

    if (s->gate_reg != 0 && (gate = (uint32_t)regs[s->gate_reg]) == 0)
        return;
    if (s->gate_fn != NULL && !s->gate_fn(ram, regs, &gate))
        return;
    stale_total++;
    if (stale_nrows == STALE_ROWS)
        return;
    row = &stale_rows[stale_nrows++];
    row->site = s->site;
    row->offset = stale_word(ram, 0x80400204);
    row->cursor = stale_word(ram, 0x8040021c);
    row->states = stale_word(ram, 0x80400210);
    row->thread = thread >= 0x80000000u && thread < 0x80400000u ? stale_word(ram, thread + 0x14) : 0xffffffffu;
    row->sp = sp;
    row->ra = stale_word(ram, sp + s->ra_offset);
    row->gate = gate;
    row->base = s->base_reg != 0 ? (uint32_t)regs[s->base_reg] : 0;
    row->checked = 0;
    row->size = (uint32_t)stale_read(ram, regs, s, sp, s->base_reg, row->bytes);
}

static void stale_check(uint32_t index)
{
    struct r4300_core *r4300 = &g_dev.r4300;
    const uint32_t *ram = r4300->rdram->dram;
    const int64_t *regs = r4300_regs(r4300);
    const struct stale_site *s = &stale_sites[index];
    uint32_t sp = (uint32_t)regs[29];
    uint8_t now[STALE_BYTES];
    size_t i, n;

    if (s->check_reg != 0) {
        /* A heap site: the newest row of the same block, checked at its first read only. */
        uint32_t base = (uint32_t)regs[s->check_reg];
        n = stale_read(ram, regs, s, sp, s->check_reg, now);
        for (i = stale_nrows; i-- > 0;)
            if (stale_rows[i].site == s->site && stale_rows[i].base == base) {
                if (stale_rows[i].checked)
                    return;
                stale_rows[i].checked = 1;
                stale_checks++;
                if (stale_rows[i].size != n || memcmp(stale_rows[i].bytes, now, n) != 0)
                    stale_mismatches++;
                return;
            }
        stale_checks++;
        stale_unmatched++;
        return;
    }
    n = stale_read(ram, regs, s, sp, s->base_reg, now);
    stale_checks++;
    for (i = stale_nrows; i-- > 0;)
        if (stale_rows[i].site == s->site && stale_rows[i].sp == sp) {
            if (stale_rows[i].size != n || memcmp(stale_rows[i].bytes, now, n) != 0)
                stale_mismatches++;
            return;
        }
    stale_unmatched++;
}

static void stale_call(uint32_t pc)
{
    size_t i;
    for (i = 0; i < STALE_SITES; ++i) {
        if (pc == stale_sites[i].pc)
            stale_record((uint32_t)i);
        if (stale_sites[i].check_pc != 0 && pc == stale_sites[i].check_pc)
            stale_check((uint32_t)i);
    }
}

static int stale_sites_gated(uint32_t site)
{
    size_t i;
    for (i = 0; i < STALE_SITES; ++i)
        if (stale_sites[i].site == site)
            return stale_sites[i].gate_reg != 0 || stale_sites[i].gate_fn != NULL;
    return 0;
}

__attribute__((destructor)) static void stale_save(void)
{
    FILE *output;
    size_t i, k;

    if (stale_path == NULL)
        return;
    output = fopen(stale_path, "w");
    if (output == NULL) { perror(stale_path); return; }
    fprintf(output, "# stale observer: reads %llu rows %zu checks %llu mismatches %llu unmatched %llu\n",
            (unsigned long long)stale_total, stale_nrows, (unsigned long long)stale_checks,
            (unsigned long long)stale_mismatches, (unsigned long long)stale_unmatched);
    fprintf(output, "# site offset cursor states thread sp ra bytes\n");
    for (i = 0; i < stale_nrows; ++i) {
        const struct stale_row *r = &stale_rows[i];
        fprintf(output, "S %u %u %u %u %u %08x %08x ", r->site, r->offset, r->cursor, r->states, r->thread,
                r->sp, r->ra);
        for (k = 0; k < r->size; ++k)
            fprintf(output, "%02x", r->bytes[k]);
        fputc('\n', output);
        if (stale_sites_gated(r->site))
            fprintf(output, "# G %u %08x %08x\n", r->site, r->sp, r->gate);
    }
    if (fclose(output) != 0)
        perror(stale_path);
}

int q54_gen_observer(struct r4300_core *r4300)
{
    static int configured;
    const uint32_t pc = r4300->recomp.dst->addr;
    size_t i;
    int offset;

    if (!configured)
    {
        stale_path = getenv("CONKER_STALE_ROWS");
        configured = 1;
    }
    if (stale_path == NULL)
        return -1;
    for (i = 0; i < STALE_SITES; ++i)
        if (pc == stale_sites[i].pc || (stale_sites[i].check_pc != 0 && pc == stale_sites[i].check_pc))
            break;
    if (i == STALE_SITES)
        return -1;

    free_registers_move_start(r4300);
    offset = r4300->recomp.code_length;
    mov_reg32_imm32(EDI, pc);
    mov_reg64_imm64(RAX, (uintptr_t)stale_call);
    call_reg64(RAX);
    return offset;
}
