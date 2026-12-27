/* One more line for each frame of a run with scripted look input (look_script.c): what the aiming reads and changes.
   Only test_side_replay has it. */
#include "../src/play/play_look.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/math.h"
#include "conker/mp.h"
#include "conker/save.h"
#include "conker/view.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/mman.h> /* MAP_ANONYMOUS: the headers of the release image hide it (Ubuntu 22.04) */
#include <sys/mman.h>
#if defined(__x86_64__) && defined(__has_include)
#if __has_include(<sys/rseq.h>)
#include <sys/rseq.h>
#define KERNEL_RECORD ((const unsigned char *)__builtin_thread_pointer() + __rseq_offset)
#endif
#endif
#include <time.h>

/* LOOK_TRACE=1: the ray of the dot leaves no trace in the game. This copies all memory that the program can write before
   the ray, and compares it after the ray. It skips only the memory that the rays themselves took, the stack from this call
   down, the place of the result just above, and the kernel's record of the thread's CPU. So it prints the notes in play_reticle.c, but no other word may appear. */
static struct {
    const unsigned char *start;
    unsigned size;
} own[64];
static int ownCount, inRay;

void *__real_host_alloc(unsigned bytes);
void *__wrap_host_alloc(unsigned bytes) {
    void *block = __real_host_alloc(bytes);
    if (inRay && ownCount < 64) {
        own[ownCount].start = (const unsigned char *)block - 16; /* with its header */
        own[ownCount++].size = bytes + 32;
    }
    return block;
}

static int isOwn(const unsigned char *at, const unsigned char *partStart) {
    unsigned char here;
    int i;
    if (at >= partStart && partStart <= &here && at < &here + 2048 && &here - partStart < 0x1000000) {
        return 1;
    }
#ifdef KERNEL_RECORD
    /* The kernel writes the number of the CPU there when it moves this thread. */
    if (at >= KERNEL_RECORD && at < KERNEL_RECORD + sizeof(struct rseq)) {
        return 1;
    }
#endif
    for (i = 0; i < ownCount; i++) {
        if (at >= own[i].start && at < own[i].start + own[i].size) {
            return 1;
        }
    }
    return 0;
}

void port_lookScriptRay(int after) {
    static struct {
        unsigned char *start, *copy;
        size_t size;
    } parts[256];
    static int count, on = -1;
    static unsigned rays;
    int i;
    inRay = !after;
    if (on < 0) {
        const char *text = getenv("LOOK_TRACE");
        on = text != NULL && text[0] == '1';
    }
    if (on < 1) {
        /* LOOK_TIME=1: the time of each ray, and the size of its copies. */
        static struct timespec start;
        static int timed = -1;
        if (timed < 0) {
            timed = getenv("LOOK_TIME") != NULL;
        }
        if (timed && !after) {
            timespec_get(&start, TIME_UTC);
        } else if (timed) {
            struct timespec end;
            unsigned size = 0;
            timespec_get(&end, TIME_UTC);
            for (i = 0; i < gWorldObjectCount; i++) {
                size += db_Object_array[i].numVertices * 16u;
            }
            size += (unsigned)gWorldObjectCount * (unsigned)(sizeof(void *) + 1) + (unsigned)gMapTriCounts[2] * 12u;
            fprintf(stderr, "look time ns=%ld copies=%u bytes\n",
                    (end.tv_sec - start.tv_sec) * 1000000000l + end.tv_nsec - start.tv_nsec, size);
        }
        return;
    }
    if (!after) {
        char line[512];
        FILE *file = fopen("/proc/self/maps", "r");
        for (i = 0; i < count; i++) {
            munmap(parts[i].copy, parts[i].size);
        }
        count = 0;
        while (file != NULL && fgets(line, sizeof(line), file) != NULL && count < 256) {
            unsigned long from, to;
            char mode[8];
            if (sscanf(line, "%lx-%lx %7s", &from, &to, mode) == 3 && mode[0] == 'r' && mode[1] == 'w' && from < 0x100000000ul) {
                parts[count].start = (unsigned char *)from;
                parts[count++].size = to - from;
            }
        }
        if (file != NULL) {
            fclose(file);
        }
        for (i = 0; i < count; i++) {
            parts[i].copy = mmap(NULL, parts[i].size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            memcpy(parts[i].copy, parts[i].start, parts[i].size);
        }
        return;
    }
    rays++;
    {
        size_t bytes = 0;
        for (i = 0; i < count; i++) {
            size_t at;
            bytes += parts[i].size;
            if (memcmp(parts[i].copy, parts[i].start, parts[i].size) == 0) {
                continue;
            }
            for (at = 0; at < parts[i].size; at += 4) {
                if (memcmp(parts[i].copy + at, parts[i].start + at, 4) != 0 && !isOwn(parts[i].start + at, parts[i].start)) {
                    fprintf(stderr, "look trace ray=%u at=%lx\n", rays, (unsigned long)(parts[i].start + at));
                }
            }
        }
        fprintf(stderr, "look traced ray=%u bytes=%zu\n", rays, bytes);
#ifdef KERNEL_RECORD
        if (rays == 1) {
            fprintf(stderr, "look trace kernel record at %lx\n", (unsigned long)KERNEL_RECORD);
        }
#endif
    }
}

void port_lookScriptDot(int view, const Vec3f *point, const f32 screen[2]) {
    const Camera *c = &camera_global_Cameras[view];
    fprintf(stderr, "look dot view=%d at=%.2f,%.2f point=%.2f,%.2f,%.2f shake=%.2f,%.2f,%.2f fov=%.2f\n", view, screen[0], screen[1], point->x,
            point->y, point->z, c->DeltaPitch, c->DeltaYaw, c->DeltaRoll, gViews[view].fovX + c->FOVX);
}

void math_getActorAim(Actor *actor, Vec3f *target, Vec3f *dir, Vec3f *offsetDir, f32 pitchOffset);
/* LOOK_ZONE="FRAME VIEW ZONE" (ZONE in hexadecimal) gives the player of a view a weapon from a frame on. VIEW 4 is
   each view. No recording has zone 0x18, and the way to it in the game is long. With a B at the end, only the ground gets the
   zone, and the player draws the weapon with the B button. In a multiplayer level, it becomes the item of the player,
   as from a pickup. */
static void takeZone(int frame) {
    static int first = -2, view;
    static unsigned zone;
    static char drawn;
    int i;
    if (first == -2) {
        const char *text = getenv("LOOK_ZONE");
        if (text == NULL || sscanf(text, "%d %d %x %c", &first, &view, &zone, &drawn) < 3 || view < 0 || view > 4) {
            first = -1;
        }
    }
    for (i = 0; i <= gScreenLayout && i < 4; i++) {
        ActorCtl *mv = camera_global_Cameras[i].mv;
        if (first < 0 || frame < first || mv == NULL || (view != 4 && view != i)) {
            continue;
        }
        if (drawn == 'B' && gIsMultiplayer) {
            gMpGame->itemOverride[i] = (s32)zone;
            continue;
        }
        if (drawn != 'B') {
            mv->rt_context_b = (u8)zone;
        }
        mv->context_b = mv->defaultContext = (u8)zone; /* the zone of the ground, which the game compares */
        if (frame == first && drawn != 'B') {
            mv->weapon_status = WEAPON_STATUS_READY;
        }
    }
}

/* LOOK_SHAKE="FIRST LAST" shakes the camera of each view in these frames, another way in each frame. */
static void shake(int frame) {
    static int first = -2, last;
    int i;
    if (first == -2) {
        const char *text = getenv("LOOK_SHAKE");
        if (text == NULL || sscanf(text, "%d %d", &first, &last) != 2) {
            first = last = -1;
        }
    }
    for (i = 0; first >= 0 && frame >= first && frame <= last && i <= gScreenLayout && i < 4; i++) {
        Camera *c = &camera_global_Cameras[i];
        c->DeltaPitch = (f32)(frame % 5) - 2.0f;
        c->DeltaYaw = (f32)(frame % 7) - 3.0f;
        c->DeltaRoll = (f32)(frame % 3) - 1.0f;
    }
}

/* LOOK_PICTURE="FIRST LAST PATH" writes the software picture of these frames to PATH-FRAME.ppm. Never keep one in git. */
static void picture(int frame) {
    static int first = -2, last;
    static char path[256];
    char name[300];
    FILE *file;
    int i;
    const u16 *pixels = osViGetCurrentFramebuffer();
    if (first == -2) {
        const char *text = getenv("LOOK_PICTURE");
        if (text == NULL || sscanf(text, "%d %d %255s", &first, &last, path) != 3) {
            first = last = -1;
        }
    }
    if (first < 0 || frame < first || frame > last || pixels == NULL) {
        return;
    }
    snprintf(name, sizeof(name), "%s-%d.ppm", path, frame);
    file = fopen(name, "wb");
    if (file == NULL) {
        return;
    }
    fprintf(file, "P6 %d %d 255\n", gScreenWidth, gScreenHeight);
    for (i = 0; i < gScreenWidth * gScreenHeight; i++) {
        const unsigned c = pixels[i];
        fputc((int)(c >> 11 & 31) * 255 / 31, file);
        fputc((int)(c >> 6 & 31) * 255 / 31, file);
        fputc((int)(c >> 1 & 31) * 255 / 31, file);
    }
    fclose(file);
}

void __real_port_lookScriptFrame(const unsigned owners[4]);
void __wrap_port_lookScriptFrame(const unsigned owners[4]) {
    static int frame;
    int i;
    __real_port_lookScriptFrame(owners);
    takeZone(frame);
    shake(frame);
    picture(frame);
    for (i = 0; i <= gScreenLayout && i < 4; i++) {
        const Camera *c = &camera_global_Cameras[i];
        Actor *a = c->CharPtr;
        Vec3f shot; /* the point that the game's shots of the body aim go to */
        if (c->mv == NULL || a == NULL) {
            continue;
        }
        math_getActorAim(a, &shot, NULL, NULL, 0.0f);
        fprintf(stderr,
                "look aim f=%d view=%d zone=%x now=%x doing=%d state=%d first=%d ticks=%d norun=%d anim=%x at=%.1f speed=%.1f "
                "langle=%.2f angle=%.2f waist=%.2f lean=%d gun=%.2f yaw=%.2f target=%.2f pitch=%.2f high=%.2f eye=%.3f,%.3f,%.3f "
                "dir=%.4f,%.4f,%.4f held=%04x press=%04x orbit=%d pos=%.1f,%.1f,%.1f shot=%.2f,%.2f hits=%d walks=%d flags=%x off=%d,%d,%d,%d lock=%.2f hit=%d,%.2f,%.2f,%.2f\n",
                frame, i, c->CharContext, c->mv->rt_context_b, c->DoingAim, c->mv->AimState, c->mv->SniperState, gFrameTicks,
                a->norun, a->animseq.uh, a->anim != NULL ? a->anim->frame[0] : -1.0f, a->speed, a->langle / 182.0444f,
                a->angle / 182.0444f, c->mv->pssd_waist_tilt / 182.0444f, (s8)a->aimPitch,
                movement_obj[i].attach_char && movement_obj[movement_obj[i].attach_char - 1].mv ? movement_obj[movement_obj[i].attach_char - 1].mv->gunYaw : -1.0f,
                c->mv->SniperState ? c->mv->aimYaw : c->CameraAngle, c->mv->SniperState ? c->mv->aimYawTarget : c->aim.targetYaw,
                c->mv->SniperState ? c->mv->aimPitch : c->aim.pitch, c->mv->aimPitch, c->eye.x, c->eye.y, c->eye.z,
                c->mv->aimDir.x, c->mv->aimDir.y, c->mv->aimDir.z, c->PadPtr != NULL ? c->PadPtr->button : 0,
                gButtonsPressed[i], c->orbitDir, a->xpos, a->ypos, a->zpos,
                fmod(atan2(-shot.z, shot.x) * 57.29578 + 360.0, 360.0),
                atan2(-shot.y, hypot(shot.x, shot.z)) * 57.29578, c->SHitsOffLastFrame, c->mv->unk1B3, c->SpecialFlags,
                c->mv->on_fire, c->mv->jump_on_char, c->mv->ladder, c->mv->death_State,
                c->LockedCameraAngle, c->mv->rayHit.hitType, c->mv->rayHit.pos.x, c->mv->rayHit.pos.y, c->mv->rayHit.pos.z);
    }
    frame++;
}
