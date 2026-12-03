#include <ultra64.h>
#include <n_libaudio.h>

#include "conker/debugger.h"
#include "controller.h"
#include "conker/actor.h"
#include "conker/audio.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/music.h"
#include "conker/zone.h"
#include "version.h"

s32 debugger_contStartReadData(void)
{
  s32 ret;
  s32 count;
  s32 count2;
  u32 end;
  s32 *ptr;
  if (__osContLastCmd != 1)
  {
    debugger_packReadData();
    debugger_siRawStartDma(1, &__osContPifRam);
    count = 0;
    end = osGetCount() + 0x30D40;
    if (osGetCount() < end)
    {
      do
      {
        count = debugger_returnArg(count);
      }
      while (osGetCount() < end);
    }
    debugger_returnArg(count);
  }
  /* matching: the do must start on the line of the pointer's initialization (IDO schedules the
   * loop by line number) */
  ptr = (s32 *)&__osContPifRam; do {
    *(ptr++) = 0xFF;
  }
  while ((u32)ptr < (u32)&__osContLastCmd);
  /* matching: __osContPifRam.pifstatus, spelled through the next symbol of controller.c's .bss (__osContLastCmd
   * follows it): with __osContPifRam itself IDO keeps its address in a register across the call */
  ((u32 *)&__osContLastCmd)[-1] = 0;
  ret = debugger_siRawStartDma(0, &__osContPifRam);
  __osContLastCmd = 1;
  count2 = 0;
  end = osGetCount() + 0xC3500;
  if (osGetCount() < end)
  {
    do
    {
      count2 = debugger_returnArg(count2);
    }
    while (osGetCount() < end);
  }
  debugger_returnArg(count2);
  return ret;
}

void debugger_contGetReadData(OSContPad *data)
{
  u8 *ptr;
  __OSContReadFormat readformat;
  s32 i;

  ptr = (u8 *)&__osContPifRam;
  i = 0;
  if (__osMaxControllers > 0)
  {
    do
    {
      readformat = *(__OSContReadFormat *)ptr;
      data->errno = (readformat.rxsize & CHNL_ERR_MASK) >> 4;
      if (data->errno == 0)
      {
        data->button = readformat.button;
        data->stick_x = readformat.stick_x;
        data->stick_y = readformat.stick_y;
      }
      i++;
      ptr += sizeof(__OSContReadFormat);
      data++;
    }
    while (i < __osMaxControllers);
  }
}
// __osPackReadData
void debugger_packReadData(void)
{
  u8 *ptr;
  __OSContReadFormat readformat;
  s32 i;

  ptr = (u8 *)&__osContPifRam;
  for (i = 0; i < ARRLEN(__osContPifRam.ramarray) + 1; i++)
  {
    __osContPifRam.ramarray[i] = 0;
  }
  __osContPifRam.pifstatus = 1;

  readformat.dummy = 0xFF;
  readformat.txsize = 1;
  readformat.rxsize = 4;
  readformat.cmd = 1;
  readformat.button = 0xFFFF;
  readformat.stick_x = -1;
  readformat.stick_y = -1;

  for (i = 0; i < __osMaxControllers; i++)
  {
    *(__OSContReadFormat *)ptr = readformat;
    ptr += sizeof(__OSContReadFormat);
  }
  *ptr = 0xFE;
}

// another __osSiDeviceBusy function
s32 debugger_siDeviceBusy()
{
    register u32 stat = IO_READ(SI_STATUS_REG);
    if (stat & (SI_STATUS_DMA_BUSY | SI_STATUS_RD_BUSY))
        return 1;
    return 0;
}

// very similar to __osSiRawStartDma
s32 debugger_siRawStartDma(s32 direction, void *dramAddr) {
    if ((s32)dramAddr & 3) { // what is this checking?
        return -1;
    }
    if (debugger_siDeviceBusy()) {
        return -1;
    }

    if (direction == OS_WRITE) {
        osWritebackDCache(dramAddr, 64);
    }

    IO_WRITE(SI_DRAM_ADDR_REG, osVirtualToPhysical(dramAddr));

    if (direction == OS_READ) {
        IO_WRITE(SI_PIF_ADDR_RD64B_REG, 0x1FC007C0);
    } else {
        IO_WRITE(SI_PIF_ADDR_WR64B_REG, 0x1FC007C0);
    }
    if (direction == OS_READ) {
        osInvalDCache(dramAddr, 64);
    }

    return 0;
}

void func_16001A64(void) {
}

#if VERSION == VERSION_DEBUG
/* Debug .data, linked after crashscreen.c's in definition order (in the debug ROM the two files are one object), then
 * the local initializers of func_debug_16007E04. */
/* The dumpers of func_debug_16003620's struct types (D_debug_1600AE4C names them; the table has no entry 9 and
 * N_ALCSPlayer's dumper after it). */
void func_debug_16003704(Actor *actor, s32 y);
void func_debug_16004324(ActorCtl *mv, s32 y);
void func_debug_16004D68(MusicTrack *tune, s32 y);
void func_debug_160050FC(N_ALCSPlayer *p, s32 y);
void func_debug_160052B0(SoundRecord *s, s32 y);
void func_debug_16005538(TriggerZone *zone, s32 y);
void func_debug_160058B4(WorldObject *obj, s32 y);
void func_debug_16005CD0(Camera *cam, s32 y);
void func_debug_16007B0C(IdRecord *task, s32 y);
void func_debug_16007E04(SoakTest *soak, s32 y);

static void (*D_debug_1600AE00[])() = {
    func_debug_16003704, func_debug_16004324, func_debug_16004D68, func_debug_160052B0, func_debug_16005538,
    func_debug_160058B4, func_debug_16007E04, func_debug_16005CD0, func_debug_16007B0C, NULL,
    func_debug_160050FC,
};
s32 D_debug_1600AE2C[] = { 0x328, 0x1C0, 0x64, 0x30, 0x34, 0x93C, 0x20, 0x8C }; /* the struct sizes, by type */

static char *D_debug_1600AE4C[] = { /* the struct type names */
    "movement_move",
    "mv_struct",
    "struct tune",
    "struct AlSSound",
    "struct zone",
    "db_Object_struct",
    "soak test",
    "Camera struct",
    "Task WorkingSet",
    "N_ALCSPlayer",
};

/* Debug: dumps the struct at addr with the dumper of its type from text row y, under its type name if showName. */
void func_debug_16003620(void *addr, s32 type, s32 y, s32 showName) {
    if (((u32)addr & 3) || ((u32)addr < 0x80000000) || ((u32)addr > 0x80800000)) {
        debugger_printText(0, "ERROR: struct addr is invalid!");
        return;
    }
    if (showName) {
        debugger_setTextColor(0, 0xFF, 0);
        debugger_printText(12, D_debug_1600AE4C[type]);
    }
    gDebuggerFirstRow = 2;
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    D_debug_1600AE00[type](addr, y);
    gDebuggerFirstRow = 0;
}

/* Debug: the movement_move dumper (struct type 0): the globals of the actor update, then the fields of the actor
 * from text position y. */
void func_debug_16003704(Actor *actor, s32 y) {
    debugger_printText(y, "level");
    debugger_printValue(y + 16, PRINT_DEC, level);
    y += 32;
    debugger_printText(y, "dc_glbl_CharNum");
    debugger_printValue(y + 16, PRINT_DEC, dc_glbl_CharNum);
    y += 32;
    debugger_printText(y, "debug_conker");
    debugger_printValue(y + 16, PRINT_HEX, debug_conker);
    y += 64;
    debugger_printText(y, "type:");
    debugger_printValue(y + 16, PRINT_DEC, actor->type);
    y += 32;
    debugger_printText(y, "character_type:");
    debugger_printValue(y + 16, PRINT_DEC, actor->character_type);
    y += 32;
    debugger_printText(y, "drawtype:");
    debugger_printValue(y + 16, PRINT_DEC, actor->drawtype);
    y += 64;
    debugger_printText(y, "xpos:");
    debugger_printFloat(y + 16, actor->xpos);
    y += 32;
    debugger_printText(y, "ypos:");
    debugger_printFloat(y + 16, actor->ypos);
    y += 32;
    debugger_printText(y, "zpos:");
    debugger_printFloat(y + 16, actor->zpos);
    y += 64;
    debugger_printText(y, "old_xpos:");
    debugger_printFloat(y + 16, actor->old_xpos);
    y += 32;
    debugger_printText(y, "old_ypos:");
    debugger_printFloat(y + 16, actor->old_ypos);
    y += 32;
    debugger_printText(y, "old_zpos:");
    debugger_printFloat(y + 16, actor->old_zpos);
    y += 64;
    debugger_printText(y, "yspd:");
    debugger_printFloat(y + 16, actor->yspd);
    y += 32;
    debugger_printText(y, "ygrav:");
    debugger_printFloat(y + 16, actor->ygrav);
    y += 32;
    debugger_printText(y, "shad:");
    debugger_printFloat(y + 16, actor->shad);
    y += 64;
    debugger_printText(y, "unique_id:");
    debugger_printValue(y + 16, PRINT_DEC, actor->unique_id);
    y += 64;
    debugger_printText(y, "speed:");
    debugger_printFloat(y + 16, actor->speed);
    y += 32;
    debugger_printText(y, "theta:");
    debugger_printFloat(y + 16, actor->theta);
    y += 32;
    debugger_printText(y, "stickspeed:");
    debugger_printFloat(y + 16, actor->stickspeed);
    y += 32;
    debugger_printText(y, "speedup:");
    debugger_printFloat(y + 16, actor->speedup);
    y += 32;
    debugger_printText(y, "animsp:");
    debugger_printFloat(y + 16, actor->animsp);
    y += 32;
    debugger_printText(y, "wantanimsp:");
    debugger_printFloat(y + 16, actor->wantanimsp);
    y += 64;
    debugger_printText(y, "basemtx:");
    debugger_printValue(y + 16, PRINT_HEX, actor->basemtx);
    y += 32;
    debugger_printText(y, "ob_matrix_ptr:");
    debugger_printValue(y + 16, PRINT_HEX, (u32)actor->ob_matrix_ptr);
    y += 32;
    debugger_printText(y, "attach_char:");
    debugger_printValue(y + 16, PRINT_DEC, actor->attach_char);
    y += 64;
    debugger_printText(y, "angle:");
    debugger_printValue(y + 16, PRINT_DEC, actor->angle);
    y += 32;
    debugger_printText(y, "fangle:");
    debugger_printValue(y + 16, PRINT_DEC, actor->fangle);
    y += 32;
    debugger_printText(y, "langle:");
    debugger_printValue(y + 16, PRINT_DEC, actor->langle);
    y += 32;
    debugger_printText(y, "mod_angle:");
    debugger_printValue(y + 16, PRINT_DEC, actor->mod_angle);
    y += 64;
    debugger_printText(y, "count1:");
    debugger_printValue(y + 16, PRINT_DEC, actor->count1);
    y += 32;
    debugger_printText(y, "count2:");
    debugger_printValue(y + 16, PRINT_DEC, actor->count2);
    y += 32;
    debugger_printText(y, "count3:");
    debugger_printValue(y + 16, PRINT_DEC, actor->count3);
    y += 32;
    debugger_printText(y, "count4:");
    debugger_printValue(y + 16, PRINT_DEC, actor->count4);
    y += 32;
    debugger_printText(y, "count5:");
    debugger_printValue(y + 16, PRINT_DEC, actor->count5);
    y += 64;
    debugger_printText(y, "animseq:");
    debugger_printValue(y + 16, PRINT_DEC, actor->animseq.uh);
    y += 32;
    debugger_printText(y, "norun:");
    debugger_printValue(y + 16, PRINT_DEC, actor->norun);
    y += 32;
    debugger_printText(y, "nojump:");
    debugger_printValue(y + 16, PRINT_DEC, actor->nojump);
    y += 64;
    debugger_printText(y, "inwater:");
    debugger_printValue(y + 16, PRINT_DEC, actor->inwater);
    y += 32;
    debugger_printText(y, "vtilt:");
    debugger_printFloat(y + 16, actor->vtilt);
    y += 32;
    debugger_printText(y, "wantspeed:");
    debugger_printFloat(y + 16, actor->wantspeed);
    y += 32;
    debugger_printText(y, "lean_angle:");
    debugger_printFloat(y + 16, actor->lean_angle);
    y += 32;
    debugger_printText(y, "doing_hit:");
    debugger_printValue(y + 16, PRINT_DEC, actor->doing_hit);
    y += 64;
    debugger_printText(y, "noshove:");
    debugger_printValue(y + 16, PRINT_HEX, actor->noshove);
    y += 32;
    debugger_printText(y, "mvmt_control:");
    debugger_printValue(y + 16, PRINT_HEX, actor->mvmt_control);
    y += 32;
    debugger_printText(y, "stunned:");
    debugger_printValue(y + 16, PRINT_DEC, actor->stunned);
    y += 32;
    debugger_printText(y, "stunnednum:");
    debugger_printValue(y + 16, PRINT_DEC, actor->stunnednum);
    y += 32;
    debugger_printText(y, "stunnedseq:");
    debugger_printValue(y + 16, PRINT_DEC, actor->stunnedseq);
    y += 32;
    debugger_printText(y, "ivehitit:");
    debugger_printValue(y + 16, PRINT_DEC, actor->ivehitit);
    y += 64;
    debugger_printText(y, "owner:");
    debugger_printValue(y + 16, PRINT_DEC, actor->owner);
    y += 32;
    debugger_printText(y, "imune:");
    debugger_printValue(y + 16, PRINT_DEC, actor->imune);
    y += 32;
    debugger_printText(y, "playernumber:");
    debugger_printValue(y + 16, PRINT_DEC, actor->playernumber);
    y += 32;
    debugger_printText(y, "team:");
    debugger_printValue(y + 16, PRINT_DEC, actor->team);
    y += 32;
    debugger_printText(y, "speccnt:");
    debugger_printValue(y + 16, PRINT_DEC, actor->speccnt);
    y += 32;
    debugger_printText(y, "family:");
    debugger_printValue(y + 16, PRINT_DEC, actor->family);
    y += 64;
    debugger_printText(y, "lifting:");
    debugger_printValue(y + 16, PRINT_DEC, actor->lifting);
    y += 32;
    debugger_printText(y, "carried:");
    debugger_printValue(y + 16, PRINT_DEC, actor->carried);
    y += 32;
    debugger_printText(y, "listpos:");
    debugger_printValue(y + 16, PRINT_DEC, actor->listpos);
    y += 32;
    debugger_printText(y, "listpos_ptr:");
    debugger_printValue(y + 16, PRINT_HEX, (u32)actor->listpos_ptr);
    y += 64;
    debugger_printText(y, "scale_xz:");
    debugger_printFloat(y + 16, actor->scale_xz);
    y += 32;
    debugger_printText(y, "scale_y:");
    debugger_printFloat(y + 16, actor->scale_y);
    y += 32;
    debugger_printText(y, "shadow_size:");
    debugger_printValue(y + 16, PRINT_DEC, actor->shadow_size);
    y += 64;
    debugger_printText(y, "current_lod:");
    debugger_printValue(y + 16, PRINT_DEC, actor->current_lod);
    y += 32;
    debugger_printText(y, "forced_lod:");
    debugger_printValue(y + 16, PRINT_DEC, actor->forced_lod);
    y += 32;
    debugger_printText(y, "energy:");
    debugger_printValue(y + 16, PRINT_DEC, actor->energy);
    y += 64;
    debugger_printText(y, "intelwalk:");
    debugger_printValue(y + 16, PRINT_DEC, actor->intelwalk);
    y += 32;
    debugger_printText(y, "intelhitroute:");
    debugger_printValue(y + 16, PRINT_DEC, actor->intelhitroute);
    y += 32;
    debugger_printText(y, "intel_animseq:");
    debugger_printValue(y + 16, PRINT_DEC, actor->intel_animseq);
    y += 32;
    debugger_printText(y, "intel_animspd:");
    debugger_printValue(y + 16, PRINT_DEC, actor->intel_animspd);
    y += 32;
    debugger_printText(y, "intel_accel:");
    debugger_printValue(y + 16, PRINT_DEC, actor->intel_accel);
    y += 32;
    debugger_printText(y, "intel_decel:");
    debugger_printValue(y + 16, PRINT_DEC, actor->intel_decel);
    y += 64;
    debugger_printText(y, "ob_slopex:");
    debugger_printFloat(y + 16, actor->ob_slopex);
    y += 32;
    debugger_printText(y, "ob_slopey:");
    debugger_printFloat(y + 16, actor->ob_slopex); /* sic: x again */
    y += 32;
    debugger_printText(y, "ob_overslopex:");
    debugger_printFloat(y + 16, actor->ob_overslopex);
    y += 32;
    debugger_printText(y, "ob_overslopey:");
    debugger_printFloat(y + 16, actor->ob_overslopex); /* sic: x again */
    y += 64;
    debugger_printText(y, "task_attrib:");
    debugger_printValue(y + 16, PRINT_HEX, actor->task_attrib);
    y += 64;
    debugger_printText(y, "->CameraPtr:");
    debugger_printValue(y + 16, PRINT_HEX, (u32)actor->CameraPtr);
    y += 32;
    debugger_printText(y, "->mv:");
    debugger_printValue(y + 16, PRINT_HEX, (u32)actor->mv);
    y += 64;
    debugger_printText(y, "taskint 0:");
    debugger_printValue(y + 16, PRINT_DEC, actor->taskint[0]);
    y += 32;
    debugger_printText(y, "    int 1:");
    debugger_printValue(y + 16, PRINT_DEC, actor->taskint[1]);
    y += 32;
    debugger_printText(y, "    int 2:");
    debugger_printValue(y + 16, PRINT_DEC, actor->taskint[2]);
    y += 64;
    debugger_printText(y, "hit_vtx_array:");
    debugger_printValue(y + 16, PRINT_HEX, actor->hit_vtx_array);
    y += 32;
    debugger_printText(y, "hit_box_array:");
    debugger_printValue(y + 16, PRINT_HEX, actor->hit_box_array);
    y += 32;
    debugger_printText(y, "hit_ylimit_array:");
    debugger_printValue(y + 16, PRINT_HEX, actor->hit_ylimit_array);
    y += 32;
    debugger_printText(y, "cull_radius_xz:");
    debugger_printFloat(y + 16, actor->cull_radius_xz);
    y += 32;
    debugger_printText(y, "stand_on_char:");
    debugger_printValue(y + 16, PRINT_DEC, actor->stand_on_char);
    y += 32;
    debugger_printText(y, "touching_char:");
    debugger_printValue(y + 16, PRINT_DEC, actor->touching_char);
    y += 32;
    debugger_setTextColor(255, 0, 0);
    y += 64;
    debugger_printText(y, "If you want more then add to");
    debugger_printText(y + 32, "rom_debug_struct.c");
}

/* Debug: the mv_struct dumper (struct type 1): the fields of an actor's control block from text position y. */
void func_debug_16004324(ActorCtl *mv, s32 y) {
    debugger_printText(y, "actual_speed");
    debugger_printFloat(y + 16, mv->actual_speed);
    y += 32;
    debugger_printText(y, "duck_tilt");
    debugger_printValue(y + 16, PRINT_DEC, mv->duck_tilt);
    y += 64;
    debugger_printText(y, "pissed_up");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_up);
    y += 32;
    debugger_printText(y, "pissed_amount");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_amount);
    y += 32;
    debugger_printText(y, "pissed_cycle");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_cycle);
    y += 32;
    debugger_printText(y, "pissed_stumble");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_stumble);
    y += 32;
    debugger_printText(y, "pissed_walk");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_walk);
    y += 32;
    debugger_printText(y, "pssd_is_pissing");
    debugger_printValue(y + 16, PRINT_DEC, mv->pssd_is_pissing);
    y += 32;
    debugger_printText(y, "pissed_angle");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_angle);
    y += 32;
    debugger_printText(y, "pssd_waist_tilt");
    debugger_printValue(y + 16, PRINT_DEC, mv->pssd_waist_tilt);
    y += 32;
    debugger_printText(y, "pssd_waist_wobble");
    debugger_printValue(y + 16, PRINT_DEC, mv->pssd_waist_wobble);
    y += 32;
    debugger_printText(y, "pissed_hangover");
    debugger_printValue(y + 16, PRINT_DEC, mv->pissed_hangover);
    y += 64;
    debugger_printText(y, "env_suit");
    debugger_printValue(y + 16, PRINT_DEC, mv->env_suit);
    y += 64;
    debugger_printText(y, "injured");
    debugger_printValue(y + 16, PRINT_DEC, mv->injured);
    y += 32;
    debugger_printText(y, "ind.cnt.");
    debugger_printValue(y + 16, PRINT_DEC, mv->ind_cnt);
    y += 64;
    debugger_printText(y, "water_up");
    debugger_printFloat(y + 16, mv->water_up);
    y += 32;
    debugger_printText(y, "water_attribs");
    debugger_printValue(y + 16, PRINT_DEC, mv->water_attribs);
    y += 64;
    debugger_printText(y, "door_walkf_time");
    debugger_printValue(y + 16, PRINT_DEC, mv->door_walkf_time);
    y += 32;
    debugger_printText(y, "gun_before_reload");
    debugger_printValue(y + 18, PRINT_DEC, mv->gun_before_reload);
    y += 32;
    debugger_printText(y, "break_stun");
    debugger_printValue(y + 16, PRINT_DEC, mv->break_stun);
    y += 32;
    debugger_printText(y, "jump_on_char");
    debugger_printValue(y + 16, PRINT_DEC, mv->jump_on_char);
    y += 64;
    debugger_printText(y, "swing_xvel");
    debugger_printFloat(y + 16, mv->swing_xvel);
    y += 32;
    debugger_printText(y, "swing_zvel");
    debugger_printFloat(y + 16, mv->swing_zvel);
    y += 64;
    debugger_printText(y, "gpoint");
    debugger_printValue(y + 16, PRINT_DEC, mv->gpoint);
    y += 32;
    debugger_printText(y, "prop");
    debugger_printValue(y + 16, PRINT_DEC, mv->prop);
    y += 32;
    debugger_printText(y, "walk_attrib");
    debugger_printValue(y + 16, PRINT_HEX, mv->walk_attrib);
    y += 64;
    debugger_printText(y, "over_edge");
    debugger_printValue(y + 16, PRINT_DEC, mv->over_edge);
    y += 32;
    debugger_printText(y, "dwalk");
    debugger_printValue(y + 16, PRINT_DEC, mv->dwalk);
    y += 32;
    debugger_printText(y, "old_keys");
    debugger_printValue(y + 16, PRINT_HEX, mv->old_keys);
    y += 64;
    debugger_printText(y, "turn");
    debugger_printValue(y + 16, PRINT_DEC, mv->turn);
    y += 32;
    debugger_printText(y, "xslopeangle");
    debugger_printValue(y + 16, PRINT_DEC, mv->xslopeangle);
    y += 32;
    debugger_printText(y, "lean_last");
    debugger_printFloat(y + 16, mv->lean_last);
    y += 64;
    debugger_printText(y, "camjolt");
    debugger_printValue(y + 16, PRINT_DEC, mv->camjolt);
    y += 32;
    debugger_printText(y, "bitten");
    debugger_printValue(y + 16, PRINT_DEC, mv->bitten);
    y += 32;
    debugger_printText(y, "lockout");
    debugger_printValue(y + 16, PRINT_DEC, mv->lockout);
    y += 32;
    debugger_printText(y, "chased");
    debugger_printValue(y + 16, PRINT_DEC, mv->chased);
    y += 32;
    debugger_printText(y, "chasing");
    debugger_printValue(y + 16, PRINT_DEC, mv->chasing);
    y += 64;
    debugger_printText(y, "press_angle");
    debugger_printValue(y + 16, PRINT_DEC, mv->press_angle);
    y += 64;
    debugger_printText(y, "transport");
    debugger_printValue(y + 18, PRINT_DEC, mv->transport);
    y += 32;
    debugger_printText(y, "transport_surface");
    debugger_printValue(y + 18, PRINT_DEC, mv->transport_surface);
    y += 64;
    debugger_printText(y, "land_floor");
    debugger_printValue(y + 16, PRINT_DEC, mv->land_floor);
    y += 64;
    debugger_printText(y, "use_cam_butt");
    debugger_printValue(y + 16, PRINT_DEC, mv->use_cam_butt);
    y += 32;
    debugger_printText(y, "hang_ledge");
    debugger_printValue(y + 16, PRINT_DEC, mv->hang_ledge);
    y += 32;
    debugger_printText(y, "side");
    debugger_printValue(y + 16, PRINT_DEC, mv->side);
    y += 32;
    debugger_printText(y, "save_done");
    debugger_printValue(y + 16, PRINT_DEC, mv->save_done);
    y += 64;
    debugger_printText(y, "context_exclude_time");
    debugger_printValue(y + 20, PRINT_DEC, mv->context_exclude_time);
    y += 32;
    debugger_printText(y, "context_a");
    debugger_printValue(y + 20, PRINT_DEC, mv->context_a);
    y += 32;
    debugger_printText(y, "context_b");
    debugger_printValue(y + 20, PRINT_DEC, mv->context_b);
    y += 32;
    debugger_printText(y, "context_z");
    debugger_printValue(y + 20, PRINT_DEC, mv->context_z);
    y += 32;
    debugger_printText(y, "rt_context_a");
    debugger_printValue(y + 20, PRINT_DEC, mv->rt_context_a);
    y += 32;
    debugger_printText(y, "rt_context_b");
    debugger_printValue(y + 20, PRINT_DEC, mv->rt_context_b);
    y += 32;
    debugger_printText(y, "rt_context_z");
    debugger_printValue(y + 20, PRINT_DEC, mv->rt_context_z);
    y += 32;
    debugger_printText(y, "cont_zone_ind");
    debugger_printValue(y + 20, PRINT_DEC, mv->cont_zone_ind);
    y += 32;
    debugger_printText(y, "inst_context");
    debugger_printValue(y + 20, PRINT_DEC, mv->inst_context);
    y += 64;
    debugger_printText(y, "bot");
    debugger_printValue(y + 16, PRINT_DEC, mv->bot);
    y += 64;
    debugger_printText(y, "ladder");
    debugger_printValue(y + 16, PRINT_DEC, mv->ladder);
    y += 64;
    debugger_printText(y, "rope");
    debugger_printValue(y + 16, PRINT_DEC, mv->rope);
    y += 64;
    debugger_printText(y, "weapon_status");
    debugger_printValue(y + 16, PRINT_DEC, mv->weapon_status);
    y += 64;
    debugger_printText(y, "being_sniped");
    debugger_printValue(y + 16, PRINT_DEC, mv->being_sniped);
    y += 32;
    debugger_printText(y, "being_s_char");
    debugger_printValue(y + 16, PRINT_DEC, mv->being_s_char);
    y += 64;
    debugger_printText(y, "SniperState");
    debugger_printValue(y + 16, PRINT_DEC, mv->SniperState);
    y += 32;
    debugger_printText(y, "AimState");
    debugger_printValue(y + 16, PRINT_DEC, mv->AimState);
    y += 64;
    debugger_printText(y, "shotCount");
    debugger_printValue(y + 20, PRINT_DEC, mv->shotCount);
    y += 32;
    debugger_printText(y, "numGrenades");
    debugger_printValue(y + 20, PRINT_DEC, mv->numGrenades);
    y += 32;
    debugger_printText(y, "GrenadeThrowState");
    debugger_printValue(y + 20, PRINT_DEC, mv->GrenadeThrowState);
    y += 32;
    debugger_printText(y, "GrenadeTimer");
    debugger_printValue(y + 20, PRINT_DEC, mv->GrenadeTimer);
    y += 32;
    debugger_printText(y, "ReloadTimer");
    debugger_printValue(y + 20, PRINT_DEC, mv->ReloadTimer);
    y += 64;
    debugger_printText(y, "shotsfired");
    debugger_printValue(y + 16, PRINT_DEC, mv->shotsfired);
    y += 32;
    debugger_printText(y, "on_fire");
    debugger_printValue(y + 16, PRINT_DEC, mv->on_fire);
    y += 32;
    debugger_printText(y, "ammo_count");
    debugger_printValue(y + 16, PRINT_DEC, mv->ammo_count);
    y += 64;
    debugger_printText(y, "death_State");
    debugger_printValue(y + 16, PRINT_DEC, mv->death_State);
    y += 96;
    debugger_setTextColor(255, 0, 0);
    debugger_printText(y, "If you want more then add to");
    debugger_printText(y + 32, "rom_debug_struct.c");
}

/* Debug: the struct tune dumper (struct type 2): the audio-frame counters, then the fields of a music track from text
 * position y. */
void func_debug_16004D68(MusicTrack *tune, s32 y) {
    debugger_printText(y, "messageNotServicedCount");
    debugger_printValue(y + 25, PRINT_DEC, messageNotServicedCount);
    y += 32;
    debugger_printText(y, "starvationCount");
    debugger_printValue(y + 25, PRINT_DEC, starvationCount);
    y += 32;
    debugger_printText(y, "interfaceBusyCount");
    debugger_printValue(y + 25, PRINT_DEC, interfaceBusyCount);
    y += 96;
    debugger_printText(y, "player");
    debugger_printValue(y + 17, PRINT_DEC, tune->player);
    y += 32;
    debugger_printText(y, "seq number");
    debugger_printValue(y + 17, PRINT_DEC, tune->seq_number);
    y += 64;
    debugger_printText(y, "fullVolume");
    debugger_printValue(y + 17, PRINT_DEC, tune->fullVolume);
    y += 32;
    debugger_printText(y, "currentVolume");
    debugger_printValue(y + 17, PRINT_DEC, tune->currentVolume);
    y += 32;
    debugger_printText(y, "tuneStatus");
    debugger_printValue(y + 17, PRINT_HEX, tune->tuneStatus);
    y += 32;
    debugger_printText(y, "tuneOffChannels");
    debugger_printValue(y + 17, PRINT_HEX, tune->tuneOffChannels);
    y += 64;
    debugger_printText(y, "waitingTune");
    debugger_printValue(y + 17, PRINT_HEX, (u32)tune->waitingTune);
    y += 64;
    debugger_printText(y, "syncTune");
    debugger_printValue(y + 17, PRINT_HEX, (u32)tune->syncTune);
    y += 32;
    debugger_printText(y, "syncTogether");
    debugger_printValue(y + 17, PRINT_DEC, tune->syncTogether);
    y += 32;
    debugger_printText(y, "startSync");
    debugger_printValue(y + 17, PRINT_DEC, tune->startSync);
    y += 32;
    debugger_printText(y, "volumeSlideSync");
    debugger_printValue(y + 17, PRINT_DEC, tune->volumeSlideSync);
    y += 64;
    debugger_printText(y, "jumpPoint");
    debugger_printValue(y + 17, PRINT_DEC, tune->jumpPoint);
    y += 32;
    debugger_printText(y, "jumpVolume");
    debugger_printValue(y + 17, PRINT_DEC, tune->jumpVolume);
    y += 32;
    debugger_printText(y, "jumpSync");
    debugger_printValue(y + 17, PRINT_DEC, tune->jumpSync);
    y += 64;
    debugger_printText(y, "internallyPaused");
    debugger_printValue(y + 17, PRINT_DEC, tune->internallyPaused);
    y += 64;
    debugger_printText(y, "vol0.current");
    debugger_printValue(y + 17, PRINT_DEC, tune->vol0.current);
    y += 32;
    debugger_printText(y, "vol0.intended");
    debugger_printValue(y + 17, PRINT_DEC, tune->vol0.intended);
    y += 32;
    debugger_printText(y, "vol1.current");
    debugger_printValue(y + 17, PRINT_DEC, tune->vol1.current);
    y += 32;
    debugger_printText(y, "vol1.intended");
    debugger_printValue(y + 17, PRINT_DEC, tune->vol1.intended);
    y += 32;
    debugger_printText(y, "vol2.current");
    debugger_printValue(y + 17, PRINT_DEC, tune->vol2.current);
    y += 32;
    debugger_printText(y, "vol2.intended");
    debugger_printValue(y + 17, PRINT_DEC, tune->vol2.intended);
}

/* Debug: the N_ALCSPlayer dumper (struct type 10): the fields of a compact sequence player from text position y. */
void func_debug_160050FC(N_ALCSPlayer *p, s32 y) {
    debugger_printText(y, "state");
    debugger_printValue(y + 20, PRINT_DEC, p->state);
    y += 32;
    debugger_printText(y, "ALPlayer.callTime");
    debugger_printValue(y + 20, PRINT_DEC, p->node.callTime);
    y += 32;
    debugger_printText(y, "ALPlayer.samplesLeft");
    debugger_printValue(y + 20, PRINT_DEC, p->node.samplesLeft);
    y += 32;
    debugger_printText(y, "uspt");
    debugger_printValue(y + 20, PRINT_DEC, p->uspt);
    y += 32;
    debugger_printText(y, "nextDelta");
    debugger_printValue(y + 20, PRINT_DEC, p->nextDelta);
    y += 32;
    debugger_printText(y, "frameTime");
    debugger_printValue(y + 20, PRINT_DEC, p->frameTime);
    y += 64;
    debugger_printText(y, "chanMask");
    debugger_printValue(y + 20, PRINT_HEX, p->chanMask);
    y += 32;
    debugger_printText(y, "vol");
    debugger_printValue(y + 20, PRINT_DEC, p->vol);
    y += 32;
    debugger_printText(y, "mpegBank");
    debugger_printValue(y + 20, PRINT_DEC, p->mpegBank);
    y += 32;
    debugger_printText(y, "voiceLimit");
    debugger_printValue(y + 20, PRINT_DEC, p->voiceLimit);
    y += 32;
    debugger_printText(y, "voiceCount");
    debugger_printValue(y + 20, PRINT_DEC, p->voiceCount);
}

/* Debug: the struct AlSSound dumper (struct type 3): the fields of a dynamic sound record from text position y. */
void func_debug_160052B0(SoundRecord *s, s32 y) {
    debugger_printText(y, "sample");
    debugger_printValue(y + 17, PRINT_DEC, s->sample);
    y += 64;
    debugger_printText(y, "current volume");
    debugger_printValue(y + 17, PRINT_DEC, s->current_volume);
    y += 32;
    debugger_printText(y, "        pan");
    debugger_printValue(y + 17, PRINT_DEC, s->pan);
    y += 32;
    debugger_printText(y, "        pitch");
    debugger_printFloat(y + 17, s->pitch);
    y += 64;
    debugger_printText(y, "x");
    debugger_printValue(y + 17, PRINT_DEC, s->x);
    y += 32;
    debugger_printText(y, "y");
    debugger_printValue(y + 17, PRINT_DEC, s->y);
    y += 32;
    debugger_printText(y, "z");
    debugger_printValue(y + 17, PRINT_DEC, s->z);
    y += 32;
    debugger_printText(y, "distance max");
    debugger_printValue(y + 17, PRINT_DEC, s->distance_max);
    y += 32;
    debugger_printText(y, "         loudest");
    debugger_printValue(y + 17, PRINT_DEC, s->distance_loudest);
    y += 32;
    debugger_printText(y, "         current");
    debugger_printValue(y + 17, PRINT_DEC, s->distance_current);
    y += 32;
    debugger_printText(y, "max volume");
    debugger_printValue(y + 17, PRINT_DEC, s->max_volume);
    y += 32;
    debugger_printText(y, "pitch shift (cent)");
    debugger_printValue(y + 18, PRINT_DEC, s->pitch_shift_cent);
    y += 64;
    debugger_printText(y, "sound id");
    debugger_printValue(y + 17, PRINT_HEX, s->sound_id);
    y += 32;
    debugger_printText(y, "flags");
    debugger_printValue(y + 17, PRINT_HEX, s->flags);
    y += 32;
    debugger_printText(y, "callback ptr");
    debugger_printValue(y + 17, PRINT_HEX, (u32)s->callback_ptr);
    y += 32;
    debugger_printText(y, "callback param1");
    debugger_printValue(y + 17, PRINT_DEC, (u32)s->callback_param1.ptr);
    y += 32;
    debugger_printText(y, "callback param2");
    debugger_printValue(y + 17, PRINT_DEC, s->callback_param2.val);
}

static char *D_debug_1600AE74[] = { /* the zone type names (enum ZoneType) */
    "Camera",
    "Char Flags",
    "Sound",
    "Neutral",
    "Mini Shape",
    "Baddy Group",
    "Reflection",
    "Tune Channel",
    "Warp",
    "Light Setup",
    "Light Control",
    "Context",
    "Effect",
    "Cutscene",
    "Tune",
    "Light Ambient Local",
    "Light Directional",
    "PointGlow",
    "Fire",
    "Flack",
    "Bullet",
    "Missile",
    "Disco Ball",
    "Laser Tube",
    "Light Directional Local",
    "Audio Control",
    NULL,
};

/* Debug: the struct zone dumper (struct type 4): a trigger zone's type, the characters inside it and its fields from
 * text position y. */
void func_debug_16005538(TriggerZone *zone, s32 y) {
    u32 i;      /* the zone type, then the character */
    u32 inside; /* a bit per character inside the zone */
    s32 word;   /* the zone's word in each gActorZoneBits row */
    s32 index;  /* the zone's index in zones, -1 if out of range */

    index = zone - zones;
    if ((index > 192) || (index < 0)) {
        index = -1;
    }
    i = ZONE_TYPE(zone);
    if (i >= 26) {
        debugger_printText(y, "type (invalid)");
        debugger_printValue(y + 17, PRINT_DEC, i);
    } else {
        debugger_printText(y, "zone type");
        debugger_printText(y + 17, D_debug_1600AE74[i]);
    }
    y += 32;
    debugger_printText(y, "inactive");
    debugger_printValue(y + 17, PRINT_DEC, zone->inactive);
    y += 32;
    if (index != -1) {
        inside = 0;
        word = index >> 6;
        for (i = 0; i < 16; i++) {
            if (gActorZoneBits[i][word] & (1LL << (index & 63))) {
                inside |= 1 << i;
            }
        }
        debugger_printText(y, "Chars inside");
        debugger_printValue(y + 17, PRINT_HEX, inside);
        y += 32;
    }
    y += 32;
    debugger_printText(y, "x");
    debugger_printValue(y + 17, PRINT_DEC, zone->x);
    y += 32;
    debugger_printText(y, "y");
    debugger_printValue(y + 17, PRINT_DEC, zone->y);
    y += 32;
    debugger_printText(y, "z");
    debugger_printValue(y + 17, PRINT_DEC, zone->z);
    y += 64;
    debugger_printText(y, "zone area type");
    debugger_printValue(y + 17, PRINT_DEC, ZONE_AREA_TYPE(zone));
    y += 32;
    debugger_printText(y, "xSize");
    debugger_printValue(y + 17, PRINT_DEC, zone->xSize);
    y += 32;
    debugger_printText(y, "ySize");
    debugger_printValue(y + 17, PRINT_DEC, zone->ySize);
    y += 32;
    debugger_printText(y, "zSize");
    debugger_printValue(y + 17, PRINT_DEC, zone->zSize);
    y += 64;
    debugger_printText(y, "flags");
    debugger_printValue(y + 17, PRINT_HEX, zone->flags);
    y += 32;
    debugger_printText(y, "subTypeData");
    debugger_printValue(y + 17, PRINT_HEX, zone->subTypeData);
    y += 32;
    /* as in the ROM, the data2 and data3 rows print data1 again */
    debugger_printText(y, "data1");
    debugger_printValue(y + 17, PRINT_HEX, zone->data1);
    y += 32;
    debugger_printText(y, "data2");
    debugger_printValue(y + 17, PRINT_HEX, zone->data1);
    y += 32;
    debugger_printText(y, "data3");
    debugger_printValue(y + 17, PRINT_HEX, zone->data1);
}

static char *D_debug_1600AEE0[] = { /* the task_flag states (enum TaskFlag) */
    "off",
    "going off",
    "going on",
    "on",
};

/* Debug: the db_Object_struct dumper (struct type 5): the fields of a world object from text position y. */
void func_debug_160058B4(WorldObject *obj, s32 y) {
    s32 state;    /* enum TaskFlag: off, going off, going on, on */
    s32 taskFlag;

    debugger_printText(y, "unique_id");
    debugger_printValue(y + 17, PRINT_DEC, obj->unique_id);
    y += 32;
    debugger_printText(y, "object_num");
    debugger_printValue(y + 17, PRINT_DEC, obj->object_num);
    y += 32;
    debugger_printText(y, "inactive");
    debugger_printValue(y + 17, PRINT_DEC, obj->inactive);
    y += 64;
    debugger_printText(y, "x");
    debugger_printValue(y + 17, PRINT_DEC, obj->x);
    y += 32;
    debugger_printText(y, "y");
    debugger_printValue(y + 17, PRINT_DEC, obj->y);
    y += 32;
    debugger_printText(y, "z");
    debugger_printValue(y + 17, PRINT_DEC, obj->z);
    y += 64;
    debugger_printText(y, "t");
    debugger_printFloat(y + 17, obj->t);
    y += 32;
    debugger_printText(y, "u");
    debugger_printFloat(y + 17, obj->u);
    y += 32;
    debugger_printText(y, "v");
    debugger_printFloat(y + 17, obj->v);
    y += 32;
    debugger_printText(y, "xScale");
    debugger_printFloat(y + 17, obj->xScale);
    y += 32;
    debugger_printText(y, "yScale");
    debugger_printFloat(y + 17, obj->yScale);
    y += 32;
    debugger_printText(y, "zScale");
    debugger_printFloat(y + 17, obj->zScale);
    y += 64;
    debugger_printText(y, "task_flag");
    debugger_printValue(y + 17, PRINT_HEX, obj->task_flag);
    y += 32;
    taskFlag = obj->task_flag;
    if ((taskFlag & TASK_FLAG_LOCKED) == TASK_FLAG_LOCKED) {
        debugger_printText(y + 8, "locked");
    } else {
        debugger_printText(y + 8, "unlocked");
    }
    state = taskFlag & TASK_FLAG_STATE;
    debugger_printText(y + 17, D_debug_1600AEE0[state]);
    y += 32;
    debugger_printText(y, "moveProc");
    debugger_printValue(y + 17, PRINT_HEX, (u32)obj->moveProc);
    y += 32;
    debugger_printText(y, "moveData");
    debugger_printValue(y + 17, PRINT_HEX, (u32)obj->moveData.data);
    y += 32;
    debugger_printText(y, "touch.i.a");
    debugger_printValue(y + 17, PRINT_HEX, obj->touch.i.a);
    y += 32;
    debugger_printText(y, "touch.i.b");
    debugger_printValue(y + 17, PRINT_HEX, obj->touch.i.b);
    y += 32;
    debugger_printText(y, "touch.i.c");
    debugger_printValue(y + 17, PRINT_HEX, obj->touch.i.c);
    y += 64;
    debugger_printText(y, "object_status");
    debugger_printValue(y + 17, PRINT_HEX, obj->object_status);
    y += 32;
    debugger_printText(y, "floorHitAttrib");
    debugger_printValue(y + 17, PRINT_HEX, obj->floorHitAttrib);
    y += 32;
    debugger_printText(y, "sound_id");
    debugger_printValue(y + 17, PRINT_HEX, obj->sound_id);
    y += 64;
    debugger_printText(y, "alpha");
    debugger_printValue(y + 17, PRINT_DEC, obj->alpha);
    y += 32;
    debugger_printText(y, "dst_fade_alpha[1");
    debugger_printValue(y + 17, PRINT_DEC, obj->dst_fade_alpha[0]);
    y += 32;
    debugger_printText(y, "dst_fade_alpha[2");
    debugger_printValue(y + 17, PRINT_DEC, obj->dst_fade_alpha[1]);
    y += 32;
    debugger_printText(y, "dst_fade_alpha[3");
    debugger_printValue(y + 17, PRINT_DEC, obj->dst_fade_alpha[2]);
    y += 32;
    debugger_printText(y, "dst_fade_alpha[4");
    debugger_printValue(y + 17, PRINT_DEC, obj->dst_fade_alpha[3]);
}

/* Debug: the Camera struct dumper (struct type 7): the fields of a player camera from text position y. */
void func_debug_16005CD0(Camera *cam, s32 y) {
    debugger_printText(y, "ModeIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->ModeIndex);
    y += 32;
    debugger_printText(y, "Mode");
    debugger_printValue(y + 16, PRINT_HEX, cam->Mode);
    y += 64;
    debugger_printText(y, "MCache[NORMAL]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_NORMAL]);
    y += 32;
    debugger_printText(y, "MCache[AIM]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_AIM]);
    y += 32;
    debugger_printText(y, "MCache[ZONES]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_ZONES]);
    y += 32;
    debugger_printText(y, "MCache[TRANSPORT]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_TRANSPORT]);
    y += 32;
    debugger_printText(y, "MCache[ANIM]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_ANIM]);
    y += 32;
    debugger_printText(y, "MCache[PAUSE]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_PAUSE]);
    y += 32;
    debugger_printText(y, "MCache[RAIL]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_RAIL]);
    y += 32;
    debugger_printText(y, "MCache[ZONE_FLAGS]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_ZONE_FLAGS]);
    y += 32;
    debugger_printText(y, "MCache[PICKED_UP]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_PICKED_UP]);
    y += 32;
    debugger_printText(y, "MCache[DOOR]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_DOOR]);
    y += 32;
    debugger_printText(y, "MCache[CUTSCENE]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_CUTSCENE]);
    y += 32;
    debugger_printText(y, "MCache[DEBUG]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_DEBUG]);
    y += 32;
    debugger_printText(y, "MCache[FIXED]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_FIXED]);
    y += 32;
    debugger_printText(y, "MCache[SFLY]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_SFLY]);
    y += 32;
    debugger_printText(y, "MCache[GUIDE_RAIL]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_GUIDE_RAIL]);
    y += 32;
    debugger_printText(y, "MCache[BEHIND_BACK]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_BEHIND_BACK]);
    y += 32;
    debugger_printText(y, "MCache[BOMB]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_BOMB]);
    y += 32;
    debugger_printText(y, "MCache[TASK]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_TASK]);
    y += 32;
    debugger_printText(y, "MCache[ROB_MODES]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_ROB_MODES]);
    y += 32;
    debugger_printText(y, "MCache[ON_LADDER]");
    debugger_printValue(y + 16, PRINT_HEX, cam->MCache[CAMERA_MODE_ON_LADDER]);
    y += 64;
    debugger_printText(y, "FCache[NORMAL]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_NORMAL]);
    y += 32;
    debugger_printText(y, "FCache[AIM]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_AIM]);
    y += 32;
    debugger_printText(y, "FCache[ZONES]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_ZONES]);
    y += 32;
    debugger_printText(y, "FCache[TRANSPORT]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_TRANSPORT]);
    y += 32;
    debugger_printText(y, "FCache[ANIM]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_ANIM]);
    y += 32;
    debugger_printText(y, "FCache[PAUSE]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_PAUSE]);
    y += 32;
    debugger_printText(y, "FCache[RAIL]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_RAIL]);
    y += 32;
    debugger_printText(y, "FCache[ZONE_FLAGS]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_ZONE_FLAGS]);
    y += 32;
    debugger_printText(y, "FCache[PICKED_UP]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_PICKED_UP]);
    y += 32;
    debugger_printText(y, "FCache[DOOR]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_DOOR]);
    y += 32;
    debugger_printText(y, "FCache[CUTSCENE]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_CUTSCENE]);
    y += 32;
    debugger_printText(y, "FCache[DEBUG]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_DEBUG]);
    y += 32;
    debugger_printText(y, "FCache[FIXED]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_FIXED]);
    y += 32;
    debugger_printText(y, "FCache[SFLY]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_SFLY]);
    y += 32;
    debugger_printText(y, "FCache[GUIDE_RAIL]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_GUIDE_RAIL]);
    y += 32;
    debugger_printText(y, "FCache[BEHIND_BACK]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_BEHIND_BACK]);
    y += 32;
    debugger_printText(y, "FCache[BOMB]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_BOMB]);
    y += 32;
    debugger_printText(y, "FCache[TASK]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_TASK]);
    y += 32;
    debugger_printText(y, "FCache[ROB_MODES]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_ROB_MODES]);
    y += 32;
    debugger_printText(y, "FCache[ON_LADDER]");
    debugger_printValue(y + 16, PRINT_HEX, cam->FCache[CAMERA_MODE_ON_LADDER]);
    y += 64;
    debugger_printText(y, "AvailableModes");
    debugger_printValue(y + 16, PRINT_HEX, cam->AvailableModes);
    y += 32;
    debugger_printText(y, "Motion");
    debugger_printValue(y + 16, PRINT_HEX, cam->Motion);
    y += 32;
    debugger_printText(y, "Tightness");
    debugger_printValue(y + 16, PRINT_HEX, cam->Tightness);
    y += 64;
    debugger_printText(y, "YOffset");
    debugger_printFloat(y + 16, cam->YOffset);
    y += 32;
    debugger_printText(y, "YOffsetTget");
    debugger_printFloat(y + 16, cam->YOffsetTget);
    y += 32;
    debugger_printText(y, "XZOffset");
    debugger_printFloat(y + 16, cam->XZOffset);
    y += 32;
    debugger_printText(y, "XZOffsetTget");
    debugger_printFloat(y + 16, cam->XZOffsetTget);
    y += 64;
    debugger_printText(y, "FOVX");
    debugger_printFloat(y + 16, cam->FOVX);
    y += 32;
    debugger_printText(y, "FOVY");
    debugger_printFloat(y + 16, cam->FOVY);
    y += 32;
    debugger_printText(y, "TgetFOVX");
    debugger_printFloat(y + 16, cam->TgetFOVX);
    y += 32;
    debugger_printText(y, "TgetFOVY");
    debugger_printFloat(y + 16, cam->TgetFOVY);
    y += 32;
    debugger_printText(y, "LastFOVX");
    debugger_printFloat(y + 16, cam->LastFOVX);
    y += 32;
    debugger_printText(y, "LastFOVY");
    debugger_printFloat(y + 16, cam->LastFOVY);
    y += 64;
    debugger_printText(y, "DistIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->DistIndex);
    y += 32;
    debugger_printText(y, "DistMask");
    debugger_printValue(y + 16, PRINT_HEX, cam->DistMask);
    y += 64;
    debugger_printText(y, "LastFrame");
    debugger_printValue(y + 16, PRINT_DEC, cam->LastFrame);
    y += 32;
    debugger_printText(y, "Snap");
    debugger_printValue(y + 16, PRINT_DEC, cam->Snap);
    y += 32;
    debugger_printText(y, "CNumber");
    debugger_printValue(y + 16, PRINT_DEC, cam->CNumber);
    y += 32;
    debugger_printText(y, "CharContext");
    debugger_printValue(y + 16, PRINT_DEC, cam->CharContext);
    y += 32;
    debugger_printText(y, "SpecialMove");
    debugger_printValue(y + 16, PRINT_HEX, cam->SpecialMove);
    y += 64;
    debugger_printText(y, "InterestCharIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->InterestCharIndex);
    y += 32;
    debugger_printText(y, "InterestCharPtr");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->InterestCharPtr);
    y += 64;
    debugger_printText(y, "DistSpeedXZ");
    debugger_printFloat(y + 16, cam->DistSpeedXZ);
    y += 32;
    debugger_printText(y, "DistSpeedY");
    debugger_printFloat(y + 16, cam->DistSpeedY);
    y += 32;
    debugger_printText(y, "DistSpeedXZVel");
    debugger_printFloat(y + 16, cam->DistSpeedXZVel);
    y += 64;
    debugger_printText(y, "XZVel");
    debugger_printFloat(y + 16, cam->XZVel);
    y += 32;
    debugger_printText(y, "YVel");
    debugger_printFloat(y + 16, cam->YVel);
    y += 32;
    debugger_printText(y, "LOSVel");
    debugger_printFloat(y + 16, cam->LOSVel);
    y += 32;
    debugger_printText(y, "RollVel");
    debugger_printFloat(y + 16, cam->RollVel);
    y += 64;
    debugger_printText(y, "ShortToMidt");
    debugger_printFloat(y + 16, cam->ShortToMidt);
    y += 32;
    debugger_printText(y, "SlackenK");
    debugger_printFloat(y + 16, cam->SlackenK);
    y += 64;
    debugger_printText(y, "FCameraIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->FCameraIndex);
    y += 32;
    debugger_printText(y, "FToFromStatus");
    debugger_printValue(y + 16, PRINT_HEX, cam->FToFromStatus);
    y += 32;
    debugger_printText(y, "FTgetRadius");
    debugger_printFloat(y + 16, cam->FTgetRadius);
    y += 32;
    debugger_printText(y, "FixedVel");
    debugger_printFloat(y + 16, cam->FixedVel);
    y += 64;
    debugger_printText(y, "CharMoved");
    debugger_printValue(y + 16, PRINT_DEC, cam->CharMoved);
    y += 32;
    debugger_printText(y, "DrunkRoll");
    debugger_printFloat(y + 16, cam->DrunkRoll);
    y += 64;
    debugger_printText(y, "LOSYVel");
    debugger_printFloat(y + 16, cam->LOSYVel);
    y += 64;
    debugger_printText(y, "PadNumber");
    debugger_printValue(y + 16, PRINT_DEC, cam->PadNumber);
    y += 32;
    debugger_printText(y, "CameraButtons");
    debugger_printValue(y + 16, PRINT_HEX, cam->CameraButtons);
    y += 32;
    debugger_printText(y, "PadPtr");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->PadPtr);
    y += 64;
    debugger_printText(y, "TripodMagnitude");
    debugger_printFloat(y + 16, cam->TripodMagnitude);
    y += 32;
    debugger_printText(y, "IdealTripodMagnitude");
    debugger_printFloat(y + 16, cam->IdealTripodMagnitude);
    y += 32;
    debugger_printText(y, "IdealTripodMagLatch");
    debugger_printFloat(y + 16, cam->IdealTripodMagLatch);
    y += 64;
    debugger_printText(y, "CameraAngle");
    debugger_printFloat(y + 16, cam->CameraAngle);
    y += 32;
    debugger_printText(y, "TrueCameraAngle");
    debugger_printFloat(y + 16, cam->TrueCameraAngle);
    y += 32;
    debugger_printText(y, "LockedCameraAngle");
    debugger_printFloat(y + 16, cam->LockedCameraAngle);
    y += 32;
    debugger_printText(y, "CameraPitch");
    debugger_printFloat(y + 16, cam->CameraPitch);
    y += 32;
    debugger_printText(y, "AddOnPitch");
    debugger_printFloat(y + 16, cam->AddOnPitch);
    y += 32;
    debugger_printText(y, "CharRelAngle");
    debugger_printFloat(y + 16, cam->CharRelAngle);
    y += 32;
    debugger_printText(y, "FCameraAngle");
    debugger_printFloat(y + 16, cam->FCameraAngle);
    y += 32;
    debugger_printText(y, "CameraPitchRad");
    debugger_printFloat(y + 16, cam->CameraPitchRad);
    y += 32;
    debugger_printText(y, "CameraAngleRad");
    debugger_printFloat(y + 16, cam->CameraAngleRad);
    y += 32;
    debugger_printText(y, "TrueCameraAngleRad");
    debugger_printFloat(y + 16, cam->TrueCameraAngleRad);
    y += 32;
    debugger_printText(y, "CutbackAngle");
    debugger_printFloat(y + 16, cam->CutbackAngle);
    y += 32;
    debugger_printText(y, "APitchAngle");
    debugger_printFloat(y + 16, cam->APitchAngle);
    y += 32;
    debugger_printText(y, "APitchUpperBound");
    debugger_printFloat(y + 16, cam->APitchUpperBound);
    y += 32;
    debugger_printText(y, "APitchLowerBound");
    debugger_printFloat(y + 16, cam->APitchLowerBound);
    y += 64;
    debugger_printText(y, "AccelA");
    debugger_printFloat(y + 16, cam->AccelA);
    y += 32;
    debugger_printText(y, "AccelB");
    debugger_printFloat(y + 16, cam->AccelB);
    y += 32;
    debugger_printText(y, "AccelLevel");
    debugger_printValue(y + 16, PRINT_DEC, cam->AccelLevel);
    y += 32;
    debugger_printText(y, "CurrentVelX");
    debugger_printFloat(y + 16, cam->CurrentVelX);
    y += 32;
    debugger_printText(y, "CurrentVelY");
    debugger_printFloat(y + 16, cam->CurrentVelY);
    y += 32;
    debugger_printText(y, "CurrentVelZ");
    debugger_printFloat(y + 16, cam->CurrentVelZ);
    y += 64;
    debugger_printText(y, "CharIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->CharIndex);
    y += 32;
    debugger_printText(y, "CharPtr");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->CharPtr);
    y += 32;
    debugger_printText(y, "*mv");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->mv);
    y += 64;
    debugger_printText(y, "LOSAdjustFactor");
    debugger_printFloat(y + 16, cam->LOSAdjustFactor);
    y += 32;
    debugger_printText(y, "SwimLockedRy");
    debugger_printFloat(y + 16, cam->SwimLockedRy);
    y += 64;
    debugger_printText(y, "FZoneAdjustAngleRad");
    debugger_printFloat(y + 16, cam->FZoneAdjustAngleRad);
    y += 32;
    debugger_printText(y, "FZoneEnteredLatch");
    debugger_printFloat(y + 16, cam->FZoneEnteredLatch);
    y += 64;
    debugger_printText(y, "TonyHitsClear");
    debugger_printValue(y + 16, PRINT_DEC, cam->TonyHitsClear);
    y += 32;
    debugger_printText(y, "SideHitsRxz");
    debugger_printFloat(y + 16, cam->SideHitsRxz);
    y += 32;
    debugger_printText(y, "SHitsPIPOutTimer");
    debugger_printValue(y + 16, PRINT_DEC, cam->SHitsPIPOutTimer);
    y += 32;
    debugger_printText(y, "SHitsPIPOutXZ");
    debugger_printFloat(y + 16, cam->SHitsPIPOutXZ);
    y += 32;
    debugger_printText(y, "SHitsPIPOutY");
    debugger_printFloat(y + 16, cam->SHitsPIPOutY);
    y += 32;
    debugger_printText(y, "HitVelX");
    debugger_printFloat(y + 16, cam->HitVelX);
    y += 32;
    debugger_printText(y, "HitVelY");
    debugger_printFloat(y + 16, cam->HitVelY);
    y += 32;
    debugger_printText(y, "HitVelZ");
    debugger_printFloat(y + 16, cam->HitVelZ);
    y += 64;
    debugger_printText(y, "LockedCamAngleK");
    debugger_printFloat(y + 16, cam->LockedCamAngleK);
    y += 64;
    debugger_printText(y, "ClampYAngle");
    debugger_printFloat(y + 16, cam->ClampYAngle);
    y += 32;
    debugger_printText(y, "ClampYTop");
    debugger_printFloat(y + 16, cam->ClampYTop);
    y += 32;
    debugger_printText(y, "ClampYBottom");
    debugger_printFloat(y + 16, cam->ClampYBottom);
    y += 64;
    debugger_printText(y, "PanButtonAddOn");
    debugger_printFloat(y + 16, cam->PanButtonAddOn);
    y += 64;
    debugger_printText(y, "IdealYaw");
    debugger_printFloat(y + 16, cam->IdealYaw);
    y += 32;
    debugger_printText(y, "CurrentYaw");
    debugger_printFloat(y + 16, cam->CurrentYaw);
    y += 32;
    debugger_printText(y, "YawAngle");
    debugger_printFloat(y + 16, cam->YawAngle);
    y += 32;
    debugger_printText(y, "Roll");
    debugger_printFloat(y + 16, cam->Roll);
    y += 64;
    debugger_printText(y, "SpecialFlags");
    debugger_printValue(y + 16, PRINT_HEX, cam->SpecialFlags);
    y += 32;
    debugger_printText(y, "CliffEdgeDelta");
    debugger_printFloat(y + 16, cam->CliffEdgeDelta);
    y += 64;
    debugger_printText(y, "SideHitsClear");
    debugger_printValue(y + 16, PRINT_DEC, cam->SideHitsClear);
    y += 32;
    debugger_printText(y, "UDHitsCounter");
    debugger_printValue(y + 16, PRINT_DEC, cam->UDHitsCounter);
    y += 32;
    debugger_printText(y, "SHitsOffLastFrame");
    debugger_printValue(y + 16, PRINT_DEC, cam->SHitsOffLastFrame);
    y += 32;
    debugger_printText(y, "CurrentHitsWidth");
    debugger_printFloat(y + 16, cam->CurrentHitsWidth);
    y += 32;
    debugger_printText(y, "CurrentHitsHeight");
    debugger_printFloat(y + 16, cam->CurrentHitsHeight);
    y += 64;
    debugger_printText(y, "PivotPtr");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->PivotPtr);
    y += 32;
    debugger_printText(y, "AutoRotateAngleVel");
    debugger_printFloat(y + 16, cam->AutoRotateAngleVel);
    y += 32;
    debugger_printText(y, "CurrentChainIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->CurrentChainIndex);
    y += 64;
    debugger_printText(y, "ForceAttribute");
    debugger_printValue(y + 16, PRINT_HEX, cam->ForceAttribute);
    y += 32;
    debugger_printText(y, "AttributeSet");
    debugger_printValue(y + 16, PRINT_HEX, cam->AttributeSet);
    y += 32;
    debugger_printText(y, "Attributes");
    debugger_printValue(y + 16, PRINT_HEX, cam->Attributes);
    y += 32;
    debugger_printText(y, "TrianglePtr");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->TrianglePtr);
    y += 64;
    debugger_printText(y, "CentPitchAngleVel");
    debugger_printFloat(y + 16, cam->CentPitchAngleVel);
    y += 32;
    debugger_printText(y, "CentYawAngleVel");
    debugger_printFloat(y + 16, cam->CentYawAngleVel);
    y += 64;
    debugger_printText(y, "CharTrackingSpeed");
    debugger_printFloat(y + 16, cam->CharTrackingSpeed);
    y += 32;
    debugger_printText(y, "CharTrackingSpeedTarget");
    debugger_printFloat(y + 16, cam->CharTrackingSpeedTarget);
    y += 32;
    debugger_printText(y, "CharTrackingSpeedVel");
    debugger_printFloat(y + 16, cam->CharTrackingSpeedVel);
    y += 64;
    debugger_printText(y, "NearPlane");
    debugger_printFloat(y + 16, cam->NearPlane);
    y += 64;
    debugger_printText(y, "BigGTargetXZ");
    debugger_printFloat(y + 16, cam->BigGTargetXZ);
    y += 32;
    debugger_printText(y, "BigGTargetY");
    debugger_printFloat(y + 16, cam->BigGTargetY);
    y += 32;
    debugger_printText(y, "BigGMagXZ");
    debugger_printFloat(y + 16, cam->BigGMagXZ);
    y += 32;
    debugger_printText(y, "BigGMagY");
    debugger_printFloat(y + 16, cam->BigGMagY);
    y += 32;
    debugger_printText(y, "BigGOnce");
    debugger_printValue(y + 16, PRINT_DEC, cam->BigGOnce);
    y += 32;
    debugger_printText(y, "BigGRecoil");
    debugger_printFloat(y + 16, cam->BigGRecoil);
    y += 64;
    debugger_printText(y, "LastMagsZone");
    debugger_printValue(y + 16, PRINT_DEC, cam->LastMagsZone);
    y += 32;
    debugger_printText(y, "LastMagsZoneConsider");
    debugger_printValue(y + 16, PRINT_DEC, cam->LastMagsZoneConsider);
    y += 64;
    debugger_printText(y, "DoingAim");
    debugger_printValue(y + 16, PRINT_DEC, cam->DoingAim);
    y += 32;
    debugger_printText(y, "BackOffAngle");
    debugger_printFloat(y + 16, cam->BackOffAngle);
    y += 32;
    debugger_printText(y, "DeBounceAimButton");
    debugger_printValue(y + 16, PRINT_DEC, cam->DeBounceAimButton);
    y += 32;
    debugger_printText(y, "WaterDx");
    debugger_printFloat(y + 16, cam->WaterDx);
    y += 32;
    debugger_printText(y, "SpringTime");
    debugger_printFloat(y + 16, cam->SpringTime);
    y += 64;
    debugger_printText(y, "ZoomCounter");
    debugger_printValue(y + 16, PRINT_DEC, cam->ZoomCounter);
    y += 64;
    debugger_printText(y, "CentreBias");
    debugger_printFloat(y + 16, cam->CentreBias);
    y += 32;
    debugger_printText(y, "CentreBiasTarget");
    debugger_printFloat(y + 16, cam->CentreBiasTarget);
    y += 32;
    debugger_printText(y, "CentreBiasVel");
    debugger_printFloat(y + 16, cam->CentreBiasVel);
    y += 32;
    debugger_printText(y, "AutoBehindAngleVel");
    debugger_printFloat(y + 16, cam->AutoBehindAngleVel);
    y += 32;
    debugger_printText(y, "DelayOneFrame");
    debugger_printValue(y + 16, PRINT_DEC, cam->DelayOneFrame);
    y += 64;
    debugger_printText(y, "OffsetXZVel");
    debugger_printFloat(y + 16, cam->OffsetXZVel);
    y += 32;
    debugger_printText(y, "OffsetYVel");
    debugger_printFloat(y + 16, cam->OffsetYVel);
    y += 64;
    debugger_printText(y, "WaterEffectVel");
    debugger_printFloat(y + 16, cam->WaterEffectVel);
    y += 32;
    debugger_printText(y, "WaterEffectTargetAmp");
    debugger_printFloat(y + 16, cam->WaterEffectTargetAmp);
    y += 32;
    debugger_printText(y, "MatrixEffectDirection");
    debugger_printFloat(y + 16, cam->MatrixEffectDirection);
    y += 32;
    debugger_printText(y, "DoingSpecialContextCase");
    debugger_printValue(y + 16, PRINT_DEC, cam->DoingSpecialContextCase);
    y += 32;
    debugger_printText(y, "AlignBehindCounter");
    debugger_printValue(y + 16, PRINT_DEC, cam->AlignBehindCounter);
    y += 64;
    debugger_printText(y, "CameraRadius");
    debugger_printFloat(y + 16, cam->CameraRadius);
    y += 32;
    debugger_printText(y, "CameraRadiusAngle");
    debugger_printFloat(y + 16, cam->CameraRadiusAngle);
    y += 32;
    debugger_printText(y, "CameraRadiusAngleVel");
    debugger_printFloat(y + 16, cam->CameraRadiusAngleVel);
    y += 64;
    debugger_printText(y, "LerpHeightTarget");
    debugger_printFloat(y + 16, cam->transition.LerpHeightTarget);
    y += 32;
    debugger_printText(y, "LerpHeightStarting");
    debugger_printFloat(y + 16, cam->transition.LerpHeightStarting);
    y += 32;
    debugger_printText(y, "LerpCurrentFrames");
    debugger_printValue(y + 16, PRINT_DEC, cam->transition.LerpCurrentFrames);
    y += 64;
    debugger_printText(y, "LadderAngleVel");
    debugger_printFloat(y + 16, cam->LadderAngleVel);
    y += 64;
    debugger_printText(y, "AimTimeOuts");
    debugger_printValue(y + 16, PRINT_DEC, cam->AimTimeOuts);
    y += 32;
    debugger_printText(y, "AimTargetOn");
    debugger_printValue(y + 16, PRINT_DEC, cam->AimTargetOn);
    y += 64;
    debugger_printText(y, "DoingDeltas");
    debugger_printValue(y + 16, PRINT_DEC, cam->DoingDeltas);
    y += 32;
    debugger_printText(y, "DeltaCurrentIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->DeltaCurrentIndex);
    y += 32;
    debugger_printText(y, "DeltaPlaying");
    debugger_printValue(y + 16, PRINT_DEC, cam->DeltaPlaying);
    y += 32;
    debugger_printText(y, "DeltaRoll");
    debugger_printFloat(y + 16, cam->DeltaRoll);
    y += 32;
    debugger_printText(y, "DeltaPitch");
    debugger_printFloat(y + 16, cam->DeltaPitch);
    y += 32;
    debugger_printText(y, "DeltaYaw");
    debugger_printFloat(y + 16, cam->DeltaYaw);
    y += 32;
    debugger_printText(y, "DeltaX");
    debugger_printFloat(y + 16, cam->DeltaX);
    y += 32;
    debugger_printText(y, "DeltaY");
    debugger_printFloat(y + 16, cam->DeltaY);
    y += 32;
    debugger_printText(y, "DeltaZ");
    debugger_printFloat(y + 16, cam->DeltaZ);
    y += 32;
    debugger_printText(y, "ForceSwimAngle");
    debugger_printFloat(y + 16, cam->ForceSwimAngle);
    y += 32;
    debugger_printText(y, "LastGunRecoil");
    debugger_printFloat(y + 16, cam->LastGunRecoil);
    y += 64;
    debugger_printText(y, "HitsZBufferReadFlag");
    debugger_printValue(y + 16, PRINT_DEC, cam->HitsZBufferReadFlag);
    y += 32;
    debugger_printText(y, "HitsZBufferRowIndex");
    debugger_printValue(y + 16, PRINT_DEC, cam->HitsZBufferRowIndex);
    y += 32;
    debugger_printText(y, "HitsZBufferHoriDataPtr");
    debugger_printValue(y + 16, PRINT_HEX, (u32)cam->HitsZBufferHoriDataPtr);
    y += 64;
    debugger_printText(y, "AutoAlignTargetYawVel");
    debugger_printFloat(y + 16, cam->AutoAlignTargetYawVel);
    y += 64;
    debugger_printText(y, "TargetRopeDisp");
    debugger_printFloat(y + 16, cam->TargetRopeDisp);
    y += 32;
    debugger_printText(y, "RopeDispVel");
    debugger_printFloat(y + 16, cam->RopeDispVel);
    y += 32;
    debugger_printText(y, "RopeDisp");
    debugger_printFloat(y + 16, cam->RopeDisp);
    y += 32;
    debugger_printText(y, "RopeDirection");
    debugger_printValue(y + 16, PRINT_DEC, cam->RopeDirection);
    y += 64;
    debugger_printText(y, "PredictSpeedTarget");
    debugger_printFloat(y + 16, cam->PredictSpeedTarget);
    y += 32;
    debugger_printText(y, "PredictSpeedVel");
    debugger_printFloat(y + 16, cam->PredictSpeedVel);
    y += 32;
    debugger_printText(y, "PredictSpeed");
    debugger_printFloat(y + 16, cam->PredictSpeed);
    y += 64;
    debugger_printText(y, "AlignBehindAngleVel");
    debugger_printFloat(y + 16, cam->AlignBehindAngleVel);
    y += 32;
    debugger_printText(y, "DoingAlignBehind");
    debugger_printValue(y + 16, PRINT_DEC, cam->DoingAlignBehind);
    y += 32;
    debugger_printText(y, "AlignBehindTimeOut");
    debugger_printValue(y + 16, PRINT_DEC, cam->AlignBehindTimeOut);
    y += 32;
    debugger_printText(y, "LockedBehind");
    debugger_printValue(y + 16, PRINT_DEC, cam->LockedBehind);
    y += 64;
    debugger_printText(y, "DontMoveTilCharacterDoes");
    debugger_printValue(y + 16, PRINT_DEC, cam->DontMoveTilCharacterDoes);
    y += 64;
    debugger_printText(y, "RailWantedX");
    debugger_printFloat(y + 16, cam->RailWantedX);
    y += 32;
    debugger_printText(y, "RailWantedXVel");
    debugger_printFloat(y + 16, cam->RailWantedXVel);
    y += 32;
    debugger_printText(y, "RailWantedY");
    debugger_printFloat(y + 16, cam->RailWantedY);
    y += 32;
    debugger_printText(y, "RailWantedYVel");
    debugger_printFloat(y + 16, cam->RailWantedYVel);
    y += 32;
    debugger_printText(y, "RailWantedZ");
    debugger_printFloat(y + 16, cam->RailWantedZ);
    y += 32;
    debugger_printText(y, "RailWantedZVel");
    debugger_printFloat(y + 16, cam->RailWantedZVel);
    y += 32;
    debugger_printText(y, "RailAccelA");
    debugger_printFloat(y + 16, cam->RailAccelA);
    y += 32;
    debugger_printText(y, "RailAccelB");
    debugger_printFloat(y + 16, cam->RailAccelB);
    y += 32;
    debugger_printText(y, "RailAccelATarget");
    debugger_printFloat(y + 16, cam->RailAccelATarget);
    y += 32;
    debugger_printText(y, "RailAccelBTarget");
    debugger_printFloat(y + 16, cam->RailAccelBTarget);
    y += 32;
    debugger_printText(y, "RailAccelAVel");
    debugger_printFloat(y + 16, cam->RailAccelAVel);
    y += 32;
    debugger_printText(y, "RailAccelBVel");
    debugger_printFloat(y + 16, cam->RailAccelBVel);
    y += 32;
    debugger_printText(y, "RailFlags");
    debugger_printValue(y + 16, PRINT_HEX, cam->RailFlags);
    y += 32;
    debugger_printText(y, "RailMagXZ");
    debugger_printFloat(y + 16, cam->RailMagXZ);
    y += 32;
    debugger_printText(y, "RailMagY");
    debugger_printFloat(y + 16, cam->RailMagY);
    y += 32;
    debugger_printText(y, "DoingRail");
    debugger_printValue(y + 16, PRINT_DEC, cam->DoingRail);
}

static char *D_debug_1600AEF0[] = { /* not referenced */
    "PURGE_BIT_MASK",
    "INIT_BIT_MASK",
};

static char *D_debug_1600AEF8[] = { /* the task flag names */
    "SUSPEND_BETWEEN_SECTIONS",
    "PURGE_BETWEEN_SECTIONS",
    "RUN_BETWEEN_SECTIONS",
    "DO_NOT_CLEAR_BSS",
    "RUN_INIT_ONCE_ONLY",
};

static char *D_debug_1600AF0C[] = { /* the task names, by task index */
    "D_TASKS_TRAINING_DRUNKEN_SCARECROW",
    "D_TASKS_TRAINING_CURE_HANG_OVER",
    "D_TASKS_TRAINING_BEARDY_HELIUM",
    "D_TASKS_TRAINING_BEARDY_EXTRA_DRINK",
    "D_TASKS_TRAINING_JUMPING",
    "D_TASKS_TRAINING_FRYING_PAN",
    "D_TASKS_TRAINING_THE_BADDIE_INTRO",
    "D_TASKS_TRAINING_THE_BADDIE",
    "D_TASKS_TRAINING_DOORS",
    "D_TASKS_TRAINING_WATERFALL_CASH",
    "D_TASKS_THE_SAD_BEES_HIVE",
    "D_TASKS_THE_BEE_HIVE_AGAIN_WITH_CUTSCENE",
    "D_TASKS_THE_BEE_HIVE_AGAIN",
    "D_TASKS_THE_BEE_HIVE_AGAIN_MUSIC",
    "D_TASKS_THE_BEE_HIVE_AGAIN_LEVEL_CUTSCENE",
    "D_TASKS_AFTER_HIVE_RETURNED",
    "D_TASKS_AFTER_HIVE_RETURNED_AGAIN",
    "D_TASKS_WASP_GRUB_SHOOTING",
    "D_TASKS_HONEY_MONEY",
    "D_TASKS_BUY_CATAPULT_MANUAL",
    "D_TASKS_BEETLES_INTRO",
    "D_TASKS_STOMP_THE_STUMPS",
    "D_TASKS_GAS_MASK_START",
    "D_TASKS_GAS_MASK",
    "D_TASKS_OPEN_POO_CABIN",
    "D_TASKS_POO_BALL_START",
    "D_TASKS_POO_BALL",
    "D_TASKS_POO_MOUNTAIN_BIG_BEETLE",
    "D_TASKS_POO_MOUNTAIN",
    "D_TASKS_POO_MONEY",
    "D_TASKS_WHIRLPOOL_POO_CLANG",
    "D_TASKS_WHIRLPOOL_CLANGS",
    "D_TASKS_WHIRLPOOL",
    "D_TASKS_STONE_FACED_ISLAND",
    "D_TASKS_ROLL_AND_RAT_START",
    "D_TASKS_ROLL_AND_RAT_STILL_NO_MONEY",
    "D_TASKS_ROLL_AND_RAT_STILL_NO_MONEY2",
    "D_TASKS_ROLL_AND_RAT_STILL_NO_MONEY3",
    "D_TASKS_ROLL_AND_RAT",
    "D_TASKS_WINDMILL_WORMS",
    "D_TASKS_BEEN_TO_THE_CABIN",
    "D_TASKS_WINDMILL_EXPLODED",
    "D_TASKS_BEE_CAVERN_DEEP_STRIKE",
    "D_TASKS_BEE_CAVERN_DEEP_STRIKE_RETURN",
    "D_TASKS_MR_AND_MRS_CRATE",
    "D_TASKS_CHEESE_FRENZY_ARENA",
    "D_TASKS_CREAKY_CRATE",
    "D_TASKS_BARN_DOORS",
    "D_TASKS_BARN_HATCH",
    "D_TASKS_SECRET_CHEESE_DOOR",
    "D_TASKS_LEAVE_THE_BARN",
    "D_TASKS_BARN_ROOF_CASH",
    "D_TASKS_WATER_TOWER",
    "D_TASKS_MEET_KING_BEE",
    "D_TASKS_SUNFLOWER_BABE",
    "D_TASKS_SUNFLOWER_BABE_BOUNCEABLE",
    "D_TASKS_SUNFLOWER_BABE_CASH",
    "D_TASKS_BARN_HIGH_DIVE_CASH",
    "D_TASKS_LEAP_OF_FAITH",
    "D_TASKS_POKE_THE_STACKS",
    "D_TASKS_BURN_THE_BATS_START",
    "D_TASKS_BURN_THE_BATS",
    "D_TASKS_FREE_FRANKIE",
    "D_TASKS_CREATE_TERMINATOR_HAYSTACK",
    "D_TASKS_TERMINATOR_HAYSTACK",
    "D_TASKS_BARN_INSIDE_BACK_ROOM",
    "D_TASKS_TERMINATOR_HAYSTACK_2",
    "D_TASKS_BARN_ARENA_ESCAPE",
    "D_TASKS_SNOBBY_CATFISH",
    "D_TASKS_OPEN_THE_SAFE",
    "D_TASKS_CATFISH_MONEY_COUNT",
    "D_TASKS_A_TASTY_MORSEL",
    "D_TASKS_DOGFISH_CRASH_CASH",
    "D_TASKS_SECOND_SAFE_LOCK_INTRO",
    "D_TASKS_SECOND_SAFE_LOCK",
    "D_TASKS_MINERS_HELMET",
    "D_TASKS_MINERS_HELMET_WORN",
    "D_TASKS_INSIDE_SAFE_CASH",
    "D_TASKS_DOG_FISH_NURSERY_PART1",
    "D_TASKS_NASTY_AND_NICE_COGS",
    "D_TASKS_COGS_ORDER",
    "D_TASKS_TURN_THE_COGS",
    "D_TASKS_COG_LAND_LIFT",
    "D_TASKS_VAMPIRE_BATS",
    "D_TASKS_RAMPARTS_CASH",
    "D_TASKS_ROCK_ROLLING_CAVERN",
    "D_TASKS_ENTER_BRONTO_CAVERN",
    "D_TASKS_SACRIFICE",
    "D_TASKS_BABY_DINO_IN_CAVERN",
    "D_TASKS_ROCKY_BOUNCERS",
    "D_TASKS_BRONTO_HEAD",
    "D_TASKS_FLAMER_ROCKS",
    "D_TASKS_BRONTO_SNOT_HEAD",
    "D_TASKS_BRONTO_BACK_CASH",
    "D_TASKS_WORSHIP_ME",
    "D_TASKS_WEASEL_CAVERN_BOMB",
    "D_TASKS_WEASEL_BOMB_TIMER",
    "D_TASKS_BRONTO_CAVERN_DOORS",
    "D_TASKS_BRONTO_MOUTH_TONSIL",
    "D_TASKS_BRONTO_THROAT",
    "D_TASKS_HATCH_THE_EGG",
    "D_TASKS_GET_BABY_DINO_TO_CAVERN",
    "D_TASKS_FIND_UGGA_HAT",
    "D_TASKS_THROW_BOMB_IN_NEST",
    "D_TASKS_RAPTOR_NEST_FIREBALLS",
    "D_TASKS_ROCK_SOLID",
    "D_TASKS_ROCK_SOLID_ROLL_ROCK",
    "D_TASKS_ROCK_SOLID_DOOR",
    "D_TASKS_ROCK_SOLID_CASH",
    "D_TASKS_ROCK_SOLID_DANCING",
    "D_TASKS_MEET_WEASEL_BOSS",
    "D_TASKS_DINING_DINO",
    "D_TASKS_UGGA_BOSS",
    "D_TASKS_MEET_THE_UGGA_BABE",
    "D_TASKS_DINO_ARENA_CASH",
    "D_TASKS_ENTER_POO_CABIN_START",
    "D_TASKS_ENTER_POO_CABIN",
    "D_TASKS_POO_CABIN_TAPS",
    "D_TASKS_LEAVE_POO_CABIN",
    "D_TASKS_POO_CABIN_MONEY",
    "D_TASKS_POO_SWEETCORN_TEETH",
    "D_TASKS_POO_BOSS",
    "D_TASKS_POO_BOSS_FLUSH",
    "D_TASKS_POO_BOSS_CASH",
    "D_TASKS_WEASEL_POO_SCAM",
    "D_TASKS_INSIDE_VOLCANO_CASH",
    "D_TASKS_INSIDE_VOLCANO_LIFT",
    "D_TASKS_INSIDE_VOLCANO_DINOS",
    "D_TASKS_UGGA_LAVA_RACE_START",
    "D_TASKS_UGGA_LAVA_RACE",
    "D_TASKS_BULL_SHITTERS_TAP",
    "D_TASKS_BULL_SHITTERS",
    "D_TASKS_FIRE_IMP_FRENZY",
    "D_TASKS_BOILER_BIG_NUTS",
    "D_TASKS_BOWLING_BOLLOCKS",
    "D_TASKS_BOWLING_BOLLOCKS_DONE",
    "D_TASKS_BEACH_ASSAULT",
    "D_TASKS_BUNKER_PADLOCK",
    "D_TASKS_BEACH_ESCAPE",
    "D_TASKS_BEACH_SAIL_AWAY",
    "D_TASKS_LIFT_TUNNEL",
    "D_TASKS_LIFT_TUNNEL_ESCAPE",
    "D_TASKS_FLAME_TUNNEL",
    "D_TASKS_MACHINE_GUN_NEST",
    "D_TASKS_ANNIHILATION",
    "D_TASKS_EXECUTE_PRIVATE_RODENT",
    "D_TASKS_SAVED_PRIVATE_RODENT",
    "D_TASKS_MOLEY_MINE_FIELD",
    "D_TASKS_CANYON_LOCK",
    "D_TASKS_CANYON_END_TEDIZ",
    "D_TASKS_TANK_START",
    "D_TASKS_TANK",
    "D_TASKS_TANK_BLOW_TUNNEL_DOOR",
    "D_TASKS_REMOTETANK",
    "D_TASKS_TANK_TUNNEL",
    "D_TASKS_TANK_TUNNEL_RISEN_ACID",
    "D_TASKS_ELECTRIC_EEL",
    "D_TASKS_BLOW_UP_THE_PLANE",
    "D_TASKS_HARBOUR_RETURN",
    "D_TASKS_UP_PERISCOPE",
    "D_TASKS_WAR_BOSS",
    "D_TASKS_WAR_BOSS_COUNTDOWN",
    "D_TASKS_MEDICAL_MAYHEM",
    "D_TASKS_MEDICAL_SWITCHES",
    "D_TASKS_ZOMBIE_INTRO",
    "D_TASKS_ZOMBIE_GRAVE_SHOOT",
    "D_TASKS_HAUNTED_WORMS",
    "D_TASKS_COUNT_BATULA_START",
    "D_TASKS_COUNT_BATULA",
    "D_TASKS_ZOMBIE_FEST",
    "D_TASKS_ZOMBIE_FEST_BATS",
    "D_TASKS_HAUNTED_BARREL_ROLL",
    "D_TASKS_HAUNTED_BARREL_ROLL_END",
    "D_TASKS_BANK_ENTRANCE_START",
    "D_TASKS_BANK_ENTRANCE",
    "D_TASKS_THE_HEIST",
    "D_TASKS_BANK_VAULT",
    "D_TASKS_BLADE_BOARDROOM",
    "D_TASKS_END_ARENA_START",
    "D_TASKS_FIGHT_THE_ALIEN_NO_SUIT",
    "D_TASKS_FIGHT_THE_ALIEN",
    "D_TASKS_MP_HEIST",
    "D_TASKS_MP_TANK",
    "D_TASKS_MP_BEACH",
    "D_TASKS_MP_WAR",
    "D_TASKS_MP_BEACH_WAR",
    "D_TASKS_MP_VOLCANO",
    "D_TASKS_MP_TUNNELS",
    "D_TASKS_MP_RAPTOR",
    "D_TASKS_INTRODUCTION",
    "D_TASKS_THE_TABLE_PROBLEM",
    "D_TASKS_THE_EXPERIMENT",
    "D_TASKS_A_RED_SQUIRREL",
    "D_TASKS_THE_BANK_BRIDGE",
    "D_TASKS_ROCKY_GETS_BERRI",
    "D_TASKS_ITS_WAR",
    "D_TASKS_CONKER_MATRIX",
    "D_TASKS_END_GAME_CUTSCENE",
    "D_TASKS_FRONTEND",
    "D_TASKS_LOGOSCREEN",
    "D_TASKS_FIRST_DEATH",
    "D_TASKS_HA_HA_HA_YOUR_DEAD",
    NULL,
};

/* Debug: the Task WorkingSet dumper (struct type 8): a loaded task's id, its flags by name, and its header from
 * text position y. */
void func_debug_16007B0C(IdRecord *task, s32 y) {
    char *flagName;
    u16 id;
    u16 flags;
    char *name;

    id = task->TaskID & TASK_ID_MASK;
    flags = task->TaskID & TASK_FLAGS;
    name = D_debug_1600AF0C[id] + 8;
    debugger_printText(y, "TaskID : ", name);
    debugger_printText(y + 8, name);
    y += 64;
    if (flags & SUSPEND_BETWEEN_SECTIONS) {
        debugger_printText(y, "R_TYPE : ");
        flagName = D_debug_1600AEF8[0];
        debugger_printText(y + 8, flagName);
        y += 32;
    } else if (flags & PURGE_BETWEEN_SECTIONS) {
        debugger_printText(y, "R_TYPE : ");
        flagName = D_debug_1600AEF8[1];
        debugger_printText(y + 8, flagName);
        y += 32;
    } else {
        debugger_printText(y, "R_TYPE : ");
        flagName = D_debug_1600AEF8[2];
        debugger_printText(y + 8, flagName);
        y += 32;
    }
    y += 32;
    if (flags & DO_NOT_CLEAR_BSS) {
        debugger_printText(y, "FLAGS : ");
        flagName = D_debug_1600AEF8[3];
        debugger_printText(y + 8, flagName);
        y += 32;
    }
    if (flags & RUN_INIT_ONCE_ONLY) {
        debugger_printText(y, "FLAGS : ");
        flagName = D_debug_1600AEF8[4];
        debugger_printText(y + 8, flagName);
        y += 32;
    }
    y += 32;
    debugger_printText(y, "LoadSection : ");
    debugger_printValue(y + 14, PRINT_DEC, task->LoadSection);
    y += 32;
    debugger_printText(y, "TaskSize    : ");
    debugger_printValue(y + 14, PRINT_DEC, task->TaskSize);
    y += 32;
    debugger_printText(y, "BSSSize     : ");
    debugger_printValue(y + 14, PRINT_DEC, task->BSSSize);
    y += 64;
    debugger_printText(y, "DataOffset  : ");
    debugger_printValue(y + 14, PRINT_DEC, task->DataOffset);
    y += 32;
    debugger_printText(y, "BssOffset   : ");
    debugger_printValue(y + 14, PRINT_DEC, task->BssOffset);
    y += 32;
    debugger_printText(y, "InitOffset  : ");
    debugger_printValue(y + 14, PRINT_DEC, task->InitOffset);
    y += 32;
    debugger_printText(y, "RunOffset   : ");
    debugger_printValue(y + 14, PRINT_DEC, task->RunOffset);
    y += 32;
    debugger_printText(y, "PurgeOffset : ");
    debugger_printValue(y + 14, PRINT_DEC, task->PurgeOffset);
    y += 32;
    debugger_printText(y, "DoneOffset  : ");
    debugger_printValue(y + 14, PRINT_DEC, task->DoneOffset);
    y += 64;
    debugger_printText(y, "NextTaskPtr : ");
    debugger_printValue(y + 14, PRINT_HEX, (u32)task->NextTaskPtr);
    y += 32;
    debugger_printText(y, "PrevTaskPtr : ");
    debugger_printValue(y + 14, PRINT_HEX, (u32)task->PrevTaskPtr);
}

static char *D_debug_1600B238[] = { /* the level names (enum LevelId) */
    "D_BACKGROUNDS_W1_BULL_PADDOCK",
    "D_BACKGROUNDS_W1_BARN_INSIDE",
    "D_BACKGROUNDS_W1_BRONTO_CAVERN",
    "D_BACKGROUNDS__W2_MOLEHOLE",
    "D_BACKGROUNDS_W2_OUTSIDE_MOLEHOLE",
    "D_BACKGROUNDS_INTRO_CUTSCENE",
    "D_BACKGROUNDS_THE_WINDMILL",
    "D_BACKGROUNDS_W1_DOG_FISH",
    "D_BACKGROUNDS_ANIMTEST",
    "D_BACKGROUNDS__HITS_TEST",
    "D_BACKGROUNDS_W2_BOILERROOM",
    "D_BACKGROUNDS_W1_COG_LAND",
    "D_BACKGROUNDS_W1_BARN_OUTSIDE",
    "D_BACKGROUNDS__W2_WARZONE",
    "D_BACKGROUNDS_W2_TANK_FACTORY",
    "D_BACKGROUNDS__W2_MISSILE_SILO",
    "D_BACKGROUNDS_W1_BARN_ARENA",
    "D_BACKGROUNDS__W1_DOG_FISH_NURSERY",
    "D_BACKGROUNDS_W1_INSIDE_SAFE",
    "D_BACKGROUNDS_W2_HARBOUR",
    "D_BACKGROUNDS_W1_DINO_ARENA",
    "D_BACKGROUNDS__W3_ED_TEST",
    "D_BACKGROUNDS__MARK_TEST",
    "D_BACKGROUNDS_W1_DOG_FISH_NURSERY_PART1",
    "D_BACKGROUNDS_W5_THRONE_ROOM",
    "D_BACKGROUNDS_W1_VOLCANO_INSIDE",
    "D_BACKGROUNDS_WMP_HEIST",
    "D_BACKGROUNDS_W2_LIFTTUNNEL",
    "D_BACKGROUNDS_W2_CANYON",
    "D_BACKGROUNDS_FRONTEND",
    "D_BACKGROUNDS_W2_FLAMETUNNEL",
    "D_BACKGROUNDS__PRESENT_CUTSCENE",
    "D_BACKGROUNDS_FRONTEND_CUTSCENE",
    "D_BACKGROUNDS_WFRONTEND_TABLE",
    "D_BACKGROUNDS_WFRONTEND_HELL",
    "D_BACKGROUNDS_W2_WARBOSS",
    "D_BACKGROUNDS_WMP_TANK",
    "D_BACKGROUNDS_GENERIC_CUTSCENES",
    "D_BACKGROUNDS_W2_MACHINEGUNNEST",
    "D_BACKGROUNDS_W1_BEE_CAVERN",
    "D_BACKGROUNDS_W2_TANKTUNNEL",
    "D_BACKGROUNDS_W1_TRAINING",
    "D_BACKGROUNDS_WMP_ARENA",
    "D_BACKGROUNDS_WMP_BEACH",
    "D_BACKGROUNDS_W1_POO_CABIN",
    "D_BACKGROUNDS_WMP_MAIN_WAR",
    "D_BACKGROUNDS_W1_TRAINING_CAVE",
    "D_BACKGROUNDS_W2_LAB",
    "D_BACKGROUNDS_WMP_BEACH_WAR",
    "D_BACKGROUNDS_W1_ROCK_SOLID",
    "D_BACKGROUNDS_W1_VOLCANO_RACE",
    "D_BACKGROUNDS_WMP_VOLCANO_RACE",
    "D_BACKGROUNDS_WMP_TUNNELS",
    "D_BACKGROUNDS_W1_POO_BOSS",
    "D_BACKGROUNDS_W5_BANK",
    "D_BACKGROUNDS_W1_U_BEND",
    "D_BACKGROUNDS_W5_BLADE_BOARDROOM",
    "D_BACKGROUNDS_W5_BANK_ENTRANCE",
    "D_BACKGROUNDS_W5_BANK_END",
    "D_BACKGROUNDS_W1_WINDMILL_EXPLODED",
    "D_BACKGROUNDS_W3_HAUNTED_HOUSE",
    "D_BACKGROUNDS_W3_HAUNTED_OUTHOUSE",
    "D_BACKGROUNDS__WMP_HAUNTED_HOUSE",
    "D_BACKGROUNDS_WMP_RAPTOR",
    "D_BACKGROUNDS_W5_END_ARENA",
    "D_BACKGROUNDS_W3_HORROR_INTRO",
    "D_BACKGROUNDS_W1_BRONTO_THROAT",
    "D_BACKGROUNDS_W1_RAPTOR_NEST",
    "D_BACKGROUNDS_W1_RAPTOR_NEST_FLOODED",
    NULL,
};

/* Debug: the soak test dumper (struct type 6): the fields of the soak test's record from text position y. */
void func_debug_16007E04(SoakTest *soak, s32 y) {
    char *stateName;
    char *stateNames[6] = {
        "NOT STARTED", "LOADING EACH LEVEL", "PLAYING EACH CHAPTER", "PLAYING EACH TASK", "PLAYING EACH CUTSCENE",
        "FINISHED",
    };
    char *resultNames[3] = { "Not done yet", "Failed", "Okay" };
    char *name;
    s32 task;

    if (soak->state < 6) {
        debugger_printText(y, "state");
        stateName = stateNames[soak->state];
        debugger_printText(y + 10, stateName);
        y += 32;
    } else {
        debugger_printText(y, "state");
        debugger_printValue(y + 16, PRINT_DEC, soak->state);
        y += 32;
    }
    debugger_printText(y, "sub state");
    debugger_printValue(y + 16, PRINT_DEC, soak->subState);
    y += 32;
    debugger_printText(y, "timer");
    debugger_printValue(y + 16, PRINT_DEC, soak->timer);
    y += 64;
    if (soak->level >= 0 && soak->level < LEVEL_COUNT) {
        debugger_printText(y, "level");
        debugger_printText(y + 10, D_debug_1600B238[soak->level] + 14);
        y += 32;
    }
    debugger_printText(y, "level");
    debugger_printValue(y + 16, PRINT_DEC, soak->level);
    y += 64;
    debugger_printText(y, "chapter");
    debugger_printValue(y + 16, PRINT_DEC, soak->chapter);
    y += 32;
    debugger_printText(y, "task index");
    debugger_printValue(y + 16, PRINT_DEC, soak->chapterTaskIndex);
    y += 32;
    debugger_printText(y, "total index");
    debugger_printValue(y + 16, PRINT_DEC, soak->chapterTaskTotal);
    y += 32;
    debugger_printText(y, "chapter task");
    debugger_printValue(y + 16, PRINT_DEC, soak->chapterTask);
    y += 32;
    task = soak->chapterTask;
    if (task >= 0 && task < 202) {
        name = D_debug_1600AF0C[task] + 8;
        debugger_printText(y, "task", name);
        debugger_printText(y + 8, name);
        y += 32;
    }
    y += 32;
    debugger_printText(y, "task");
    debugger_printValue(y + 16, PRINT_DEC, soak->task);
    y += 32;
    debugger_printText(y, "task index");
    debugger_printValue(y + 16, PRINT_DEC, soak->taskIndex);
    y += 32;
    task = soak->task;
    if (task >= 0 && task < 202) {
        name = D_debug_1600AF0C[task] + 8;
        debugger_printText(y, "task", name);
        debugger_printText(y + 8, name);
        y += 32;
    }
    y += 32;
    debugger_printText(y, "cutscene");
    debugger_printValue(y + 16, PRINT_DEC, soak->cutscene);
    y += 32;
    debugger_printText(y, "num cutscenes");
    debugger_printValue(y + 16, PRINT_DEC, soak->numCutscenes);
    y += 64;
    debugger_printText(y, "Level Test");
    debugger_printText(y + 16, resultNames[soak->levelTest]);
    y += 32;
    debugger_printText(y, "Chapter Test");
    debugger_printText(y + 16, resultNames[soak->chapterTest]);
    y += 32;
    debugger_printText(y, "Task Test");
    debugger_printText(y + 16, resultNames[soak->taskTest]);
    y += 32;
    debugger_printText(y, "Cutscene Test");
    debugger_printText(y + 16, resultNames[soak->cutsceneTest]);
}

/* 12 bytes of padding at 0x16008204..0x16008210. Not code: in the debug ROM this file and crashscreen.c are one
 * object (crashscreen's code ends at 0x160032B4, which is not 16-aligned), and IDO pads that object's .text to 16
 * bytes. This file alone ends on a multiple of 16, so the padding must be stated, or debugger/Debugger/HeapScreen/heapscreen slides. */
GLOBAL_ASM(
glabel pad_debug_16008204
    nop
    nop
    nop
)
#endif

#if VERSION >= VERSION_US
s32 debugger_isBadFloat(f32 arg0) {
    s32 tmp = *(s32*) &arg0;

    if ((tmp * 2) == 0) {
        return 0;
    }
    tmp = (tmp & 0x7F800000) >> 0x17;
    if ((tmp <= 0) || (tmp >= 255)) {
        return 1;
    }
    return 0;
}
#endif
