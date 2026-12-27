/*
 * The modern aiming (play_aim.h). No strict program compiles this file.
 *
 * The look angle of a controller read is used once, by the part that owns the view at the end of the frame. While the player
 * already aims, that is before the game moves the actors, so the body, the shot and the view of that frame have the new
 * angle. In the frame that starts an aim, it is in the camera's update, before the game builds the view. All of it works in
 * the state of the game that a replay has too: never use the host's time, the window or a setting that the record does not
 * hold.
 */
#include "play_aim.h"
#include "play_freecam.h"
#include "play_look.h"
#include "play_side.h"
#include "conker/actor.h"
#include "conker/cont.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/save.h"
#include "conker/sight.h"
#include "conker/view.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#define ANGLE_UNITS (65536.0f / 360.0f)
#define DEG (3.14159265f / 180.0f)
#define HOLD_TICKS 120 /* the free camera holds the view for this time after the last look input (play_freecam.c) */
#define WAIST_LIMIT 9000 /* actor_turnWaist */

static struct {
    u8 fresh;    /* the look angle of the last read is not used yet */
    u8 spent;    /* he or his gun turned to the side by it already. An aim that starts in this frame has only its up and down */
    u8 settles;  /* the aim ended with a turned waist, and the legs turn under the body */
    f32 before;  /* the pitch before the look angle of this frame, for moveEye */
    u8 raised;   /* before is set */
    s16 follows; /* for so many ticks, the gun of the tank points where the free camera looks */
    u16 side;    /* the C button that it presses for this in this frame */
    u16 made;    /* the same, or 0 if the player holds this C button too: then the camera must see it */
    u16 sided;   /* the same of the frame before */
    f32 swing;   /* the turn of the camera that stays behind the player, for port_aimFollow */
    u8 stick;    /* the game aims with the left stick, because this aim had no look input yet */
} players[4];

/* The mouse moved in this session while the player played. W, A, S and D are a full stick, which turns an aim at full
   speed, so from then on the left stick never aims. It comes from the look records alone. A replay and a recovery play all
   records from the first one, so they have the same value at the same read. */
static u8 mouseMoved;
static u8 looked[MAXCONTROLLERS]; /* this controller gave look input in this session. In an aim, its left stick walks from then on */

/* First-person aim starts from Conker's direction, so his direction is the camera's one until the start read it. */
static Actor *turned;
static f32 turnedTheta;
static Camera *starting; /* the game starts the first-person aim of this camera, and did not build its view yet */

/* The zones where the upper body and the shot follow the waist (IS_FACING_ZONE of aimcamera.c, US). */
static int faces(s32 zone) {
    return zone == 9 || zone == 0x38 || zone == 0x39 || zone == 0x37 || zone == 0x3B || zone == 0x15 || zone == 0x26 ||
           zone == 0x3A;
}

/* The turret and the gun of the tank: a first-person aim that starts and ends in the direction of the gun. */
static int gun(s32 zone) {
    return zone == 0x1B || zone == 0x1F || zone == 0x29;
}

/* The other zones of the first-person aim (camera_updateFirstPersonAim). */
static int firstPerson(s32 zone) {
    return zone == 0x23 || zone == 0x24 || zone == 0x16 || zone == 0x18 || zone == 0x41 || zone == 0xC || zone == 0x14 ||
           zone == 0x3F;
}

/* The tank that this player drives alone, or NULL. A partner of a team match has the gun in his own view. */
static Actor *tank(int player) {
    const int slot = movement_obj[player].attach_char;
    Actor *actor = slot != 0 && slot <= 26 ? &movement_obj[slot - 1] : NULL;
    return actor != NULL && actor->type == ACTOR_TYPE_TANK && actor->mv != NULL && movement_obj[player].energy != 0 &&
                   (gIsMultiplayer == 0 || player >= 2 || gPartnerSlots[player] == 0)
               ? actor
               : NULL;
}

static int plays(const Camera *camera) {
    return (port_lookFeatures() & PORT_LOOK_AIM) && camera->CNumber < 4 && camera->mv != NULL &&
           camera->CharPtr != NULL && camera->mv->bot == 0;
}

/* The game sets the direction of the R aim itself: a script, a fixed view or a vehicle. */
static int scripted(const Camera *camera) {
    const s32 zone = camera->CharContext;
    return camera->aim.useOverride || camera->Snap || (camera->SpecialFlags & 2) || zone == 0xF || zone == 3 ||
           zone == 0x1A || zone == 0xD || zone == 0x10;
}

static int aims(const Camera *camera) { /* the R aim, after its start */
    return plays(camera) && camera->DoingAim == 2 && camera->mv->SniperState == 0 && !scripted(camera);
}

static int looks(const Camera *camera) { /* the first-person aim */
    return plays(camera) && camera->mv->SniperState == 2 &&
           (firstPerson(camera->CharContext) || gun(camera->CharContext));
}

int port_aimTakes(const Camera *camera) {
    return aims(camera) || looks(camera);
}

/* The game lets a player walk with the C buttons in the direction of the aim here (movement.c, US). */
static int walks(const ActorCtl *mv) {
    const s32 zone = mv->rt_context_b;
    return !(mv->transport & 0xF) && !gun(zone) &&
           (gIsMultiplayer != 0 || (zone == 9 && mv->matrix_physics == 0) || zone == 0x16 || zone == 0x3B);
}

static int drives(const Camera *camera) { /* a tank, without R */
    return plays(camera) && camera->DoingAim == 0 && camera->mv->SniperState == 0 && tank(camera->CNumber) != NULL;
}

/* A player who can walk sideways, and does not aim. */
static int stands(const Camera *camera) {
    return plays(camera) && camera->DoingAim == 0 && camera->mv->SniperState == 0 && walks(camera->mv);
}

/* The camera that the game holds behind such a player (camera_easeYawBehind). The C buttons do not turn it, so the free
   camera never has it. */
static int behind(const Camera *camera) {
    const s32 mode = camera->Mode;
    return stands(camera) &&
           (camera->AvailableModes & 0x200002) == 0x200002 && (mode == 1 || mode == 2 || mode == 8 || mode == 0x800) &&
           camera->CharPtr->energy != 0 && camera->mv->death_State == 0 && camera->mv->ladder == 0 &&
           camera->unk698 == 0 && camera->transition.state == 0 && camera->Snap == 0 && camera->DoingRail == 0;
}

/* The look input turns the player, and his camera with him, without R. Where the C buttons turn the camera, the free camera
   does this itself if it is on. */
static int turnsWith(const Camera *camera) {
    return behind(camera) ||
           (!(port_lookFeatures() & PORT_LOOK_CAMERA) && stands(camera) && port_freeCameraTakes(camera));
}

int port_aimDrives(const Camera *camera) {
    return drives(camera) || turnsWith(camera);
}

/* C-down turns the free camera behind the player, and it drops the look input until it is there. The camera hears of a new
   press only after the actors. */
static int dropped(int player) {
    return port_freeCameraDrops(player) || (gPadTable[player]->button & D_CBUTTONS);
}

static f32 between(f32 value, f32 low, f32 high) {
    return value < low ? low : value > high ? high : value;
}

static f32 half(f32 angle) { /* -180 to 180 */
    return angle - 360.0f * floorf((angle + 180.0f) / 360.0f);
}

/* The view of the zones that follow the waist (camera_updateAim). */
static f32 bodyYaw(const Camera *camera) {
    f32 yaw = ((camera->CharPtr->langle - camera->mv->pssd_waist_tilt) + 0xC000) / ANGLE_UNITS;
    math_normalizeDegrees(&yaw);
    return yaw;
}

/* The direction of the body. The player runs in the direction ANGLE, and the body (LANGLE) follows it. A hit has ANGLE for
   itself until its animation ends: it is the way of the knock back, and the game turns the body to it or against it
   (actor_updateStunned). */
static void face(Actor *body, s32 langle) {
    body->langle = langle;
    if (body->stunned == 0) {
        body->angle = body->langle;
    }
}

/* The game's springs followed the left stick until now. The look input takes over where the view is. */
static void takeOver(Camera *camera) {
    CamAim *aim = &camera->aim;
    ActorCtl *mv = camera->mv;
    if (looks(camera)) {
        mv->aimYawTarget = mv->aimYaw;
        mv->aimPitchTarget = mv->aimPitch;
        mv->aimYawVel = mv->aimPitchVel = 0.0f;
        return;
    }
    if (faces(camera->CharContext)) {
        Actor *body = camera->CharPtr;
        const s32 turn = (s32)(half(camera->CameraAngle - bodyYaw(camera)) * ANGLE_UNITS);
        face(body, body->langle + turn);
    }
    aim->targetYaw = camera->CameraAngle;
    aim->targetPitch = aim->pitch = half(aim->pitch);
    aim->yawVel = aim->pitchVel = 0.0f;
}

/* The look angle of the last read, one time. 0 if it asks for no turn. The caller knows that the aim owns the look input: a
   cutscene can start in this frame. */
static int look(const Camera *camera, f32 angle[2]) {
    const int player = camera->CNumber;
    angle[0] = angle[1] = 0.0f;
    if (!players[player].fresh) {
        return 0;
    }
    players[player].fresh = 0;
    port_lookAngle(gPlayerChannels[player], gFrameTicks, PORT_LOOK_AIM, angle);
    if (players[player].spent) {
        angle[0] = 0.0f;
    }
    return angle[0] != 0.0f || angle[1] != 0.0f;
}

/* The pitch limits of camera_updateAim. The game limits only the target of its spring. */
static f32 aimPitch(s32 zone, f32 pitch) {
    f32 low = -45.0f, high = 80.0f;
    if (zone == 0x34) {
        low = -5.0f, high = 15.0f;
    } else if (zone == 0x12) {
        low = -40.0f, high = 15.0f;
    } else if (zone == 2 || zone == 0xA || zone == 0x13) {
        low = -37.0f, high = 30.0f;
    } else if (gIsMultiplayer == 0 && faces(zone)) {
        low = -20.0f;
    }
    return between(pitch, low, high);
}

/* With zoom, the picture moves at the same speed as without it. */
static f32 zoomOf(const Camera *camera) {
    const f32 width = gViews[camera->CNumber].fovX;
    return between((width + camera->FOVX) / width, 0.05f, 1.0f);
}

void port_aimLate(const Camera *camera, f32 view[3], f32 factor[2]) {
    factor[0] = factor[1] = 0.0f;
    if (camera->mv->SniperState != 0) {
        if (gun(camera->CharContext) || camera->CharContext == 0x1B) {
            return; /* the turret and the tank: not in the test */
        }
        view[0] = half(camera->mv->aimPitch);
        view[1] = -80.0f;
        view[2] = 80.0f;
        factor[0] = factor[1] = zoomOf(camera);
        return;
    }
    if (turnsWith(camera)) { /* only right and left (port_aimFollow) */
        view[0] = view[1] = view[2] = 0.0f;
        factor[0] = 1.0f;
        return;
    }
    view[0] = half(camera->aim.pitch);
    view[1] = aimPitch(camera->CharContext, -180.0f);
    view[2] = aimPitch(camera->CharContext, 180.0f);
    factor[0] = factor[1] = camera->DoingAim == 2 ? 1.0f : 0.0f;
}

/* The R aim turns by the look angle: the body, the view and the values that the actor's update reads. The angle goes
   into the target and into the current value, so the springs of the game have nothing left to do. */
static void turnAim(Camera *camera) {
    CamAim *aim = &camera->aim;
    ActorCtl *mv = camera->mv;
    Actor *body = camera->CharPtr;
    const s32 zone = camera->CharContext;
    const int player = camera->CNumber;
    const f32 before = aim->pitch;
    f32 angle[2];
    if (!look(camera, angle)) {
        return;
    }
    if (faces(zone)) {
        /* actor_turnWaist: the waist turns up to its limit, and the body turns the rest. */
        const s32 waist = mv->pssd_waist_tilt + (s32)(angle[0] * ANGLE_UNITS);
        const s32 kept = waist < -WAIST_LIMIT ? -WAIST_LIMIT : waist > WAIST_LIMIT ? WAIST_LIMIT : waist;
        if (kept != waist) {
            face(body, body->langle - waist + kept);
        }
        mv->pssd_waist_tilt = kept;
    }
    aim->targetYaw -= angle[0];
    camera->CameraAngle -= angle[0];
    math_normalizeDegrees(&aim->targetYaw);
    math_normalizeDegrees(&camera->CameraAngle);
    aim->yawVel = 0.0f;
    /* A larger pitch of the game looks down, because it lifts the eye. */
    if (!players[player].raised) {
        players[player].before = half(aim->pitch);
        players[player].raised = 1;
    }
    aim->targetPitch = aimPitch(zone, half(aim->targetPitch) - angle[1]);
    aim->pitch = aimPitch(zone, half(aim->pitch) - angle[1]);
    port_sideTurned(player, angle[0], half(before - aim->pitch)); /* such a turn is no cut for the pictures in between */
    aim->pitchVel = 0.0f;
    mv->aimYaw = camera->CameraAngle;
    mv->aimPitch = aim->pitch;
}

/* The first-person aim turns by the look angle. Its yaw is the camera's yaw plus 90 degrees. */
static void turnView(Camera *camera) {
    ActorCtl *mv = camera->mv;
    const s32 zone = camera->CharContext;
    const f32 low = zone == 0x1B ? -60.0f : -80.0f, high = zone == 0x1B ? 50.0f : gun(zone) ? 30.0f : 80.0f;
    f32 angle[2];
    if (look(camera, angle)) {
        const f32 zoom = zoomOf(camera);
        mv->aimYawTarget -= angle[0] * zoom;
        mv->aimYaw -= angle[0] * zoom;
        math_normalizeDegrees(&mv->aimYawTarget);
        math_normalizeDegrees(&mv->aimYaw);
        mv->aimPitchTarget = between(half(mv->aimPitchTarget) - angle[1] * zoom, low, high);
        port_sideTurned(camera->CNumber, angle[0] * zoom, half(mv->aimPitch));
        mv->aimPitch = between(half(mv->aimPitch) - angle[1] * zoom, low, high);
        port_sideTurned(camera->CNumber, 0.0f, -mv->aimPitch);
        mv->aimYawVel = mv->aimPitchVel = 0.0f;
    }
}

/* The zones where the body bends to the height of the view (movement.c, US). */
static int bends(s32 zone) {
    return zone == 9 || zone == 0x38 || zone == 0x39 || zone == 0x37 || zone == 0x3B || zone == 0x15 || zone == 0x12 ||
           zone == 0x16 || zone == 0xC;
}

/* The height of the body for a view, with the game's own formula. One unit is about 1.1 degrees. */
static f32 bend(const ActorCtl *mv) {
    f32 height = half(mv->aimPitch) * 0.91022223f;
    if (mv->rt_context_b == 0x38) {
        height -= mv->gunRecoil >> 8;
    }
    return height;
}

/* The game moves the body 3 units in a frame. A shot before the end of this movement goes past the place of the view. */
static void bendBody(Actor *body) {
    if (bends(body->mv->rt_context_b)) {
        body->aimPitch = (s8)bend(body->mv);
    }
}

/* The shots of the body aim take the height of the body in whole units. Here they take the exact height of the view. */
void __real_math_getActorAim(Actor *actor, Vec3f *target, Vec3f *dir, Vec3f *offsetDir, f32 pitchOffset);
void __wrap_math_getActorAim(Actor *actor, Vec3f *target, Vec3f *dir, Vec3f *offsetDir, f32 pitchOffset) {
    const ptrdiff_t player = actor - movement_obj;
    __real_math_getActorAim(actor, target, dir, offsetDir, pitchOffset);
    if ((port_lookFeatures() & PORT_LOOK_AIM) && player >= 0 && player <= gScreenLayout && player < 4 &&
        aims(&camera_global_Cameras[player]) && !players[player].stick && faces(actor->mv->rt_context_b) &&
        bends(actor->mv->rt_context_b) && actor->mv->matrix_physics == 0) {
        const u16 yaw = (u16)(actor->langle - actor->mv->pssd_waist_tilt);
        const f32 pitch = bend(actor->mv) * 200.0f / ANGLE_UNITS, turn = yaw / ANGLE_UNITS * DEG;
        actor_splitVelocity(yaw, 2000.0f, pitch, &target->x, &target->z, &target->y);
        if (dir != NULL) {
            dir->x = sinf(pitch * DEG) * 1000.0f * cosf(turn);
            dir->y = cosf(pitch * DEG) * 1000.0f;
            dir->z = -sinf(pitch * DEG) * 1000.0f * sinf(turn);
            if (offsetDir != NULL) {
                const f32 offset = pitch * DEG + pitchOffset;
                offsetDir->x = sinf(offset) * 1000.0f * cosf(turn);
                offsetDir->y = cosf(offset) * 1000.0f;
                offsetDir->z = -sinf(offset) * 1000.0f * sinf(turn);
            }
        }
    }
}

/* The waist goes back to the front after an aim (actor_updateWalkAnim). The camera stands behind the waist, so the legs
   turn by the same angle, and the view stays. */
static void settle(int player, s32 waist) {
    Actor *body = &movement_obj[player];
    ActorCtl *mv = body->mv;
    if (mv->SniperState != 0 || body->stickspeed > 0.0f || mv->pssd_waist_tilt == 0) {
        players[player].settles = 0;
    }
    if (body->stunned == 0 && body->angle == body->langle) {
        body->angle += (u16)(mv->pssd_waist_tilt - waist);
    }
    body->langle += (u16)(mv->pssd_waist_tilt - waist);
}

/* The driver of a tank who does not hold R. The game turns the gun with C-left and C-right, 3 degrees in a frame, and sets
   its height itself. Here the gun points where the free camera looks while the player holds the view. After that it stays
   as it is on the tank, so it does not swing back with the automatic camera. Without the free camera, the look input turns
   the gun. */
static void turnGun(int player) {
    const Camera *camera = &camera_global_Cameras[player];
    const unsigned owner = port_lookOwner(camera);
    Actor *actor = drives(camera) ? tank(player) : NULL;
    f32 angle[2] = {0.0f, 0.0f};
    if (actor == NULL || owner == 0) {
        players[player].follows = 0;
        return;
    }
    if (players[player].fresh) { /* the boost of the stick belongs to an aim */
        port_lookAngle(gPlayerChannels[player], gFrameTicks, owner == PORT_LOOK_AIM ? PORT_LOOK_TURN : owner, angle);
    }
    if (owner == PORT_LOOK_AIM) {
        actor->mv->gunYaw += angle[0];
        players[player].spent = 1;
    } else {
        if (dropped(player)) {
            players[player].follows = 0; /* this ends the free view too */
        } else if (angle[0] != 0.0f || angle[1] != 0.0f) {
            players[player].follows = HOLD_TICKS;
        }
        if (players[player].follows <= 0) {
            return;
        }
        players[player].follows -= gFrameTicks;
        /* The free camera uses the angle of this frame only after the actors. */
        actor->mv->gunYaw = actor->theta - 180.0f - (camera->CameraAngle - angle[0]);
        players[player].spent = 1;
    }
    math_normalizeDegrees(&actor->mv->gunYaw);
}

/* A player in a place with the sideways walk, who does not hold R. The look input turns his body, and the camera with
   it: the free camera does that itself, and else it is done here. While he walks sideways, he looks where the camera
   looks. */
static void turnBody(int player) {
    Camera *camera = &camera_global_Cameras[player];
    Actor *body = &movement_obj[player];
    const int mine = turnsWith(camera);
    const unsigned owner = port_lookOwner(camera);
    const u16 side = players[player].side, sided = players[player].sided;
    f32 angle[2] = {0.0f, 0.0f};
    players[player].sided = side;
    if (camera->mv != body->mv || camera->CharPtr != body || !stands(camera) || owner != (mine ? PORT_LOOK_AIM : PORT_LOOK_CAMERA) ||
        (!mine && dropped(player))) {
        return;
    }
    if (players[player].fresh) {
        port_lookAngle(gPlayerChannels[player], gFrameTicks, mine ? PORT_LOOK_TURN : owner, angle);
    }
    if (mine) {
        players[player].spent = 1;
        players[player].swing = angle[0];
    }
    if (side && (mine ? !sided : side != sided)) {
        /* Each camera uses the angle of this frame only after the actors. The camera that stays behind the player lags a
           little, so there the walk keeps the direction in which it started. */
        face(body, (s32)((camera->CameraAngle - angle[0] + 90.0f) * ANGLE_UNITS));
        if (behind(camera)) {
            /* The camera is behind him now, so its spring must not carry it on. In multiplayer the game makes this spring
               stronger only slowly (camera_easeYawBehind), and the view turns in that time. */
            camera->AutoBehindAngleVel = camera->speedVel = camera->limitVel = 0.0f;
            camera->speed = 5.0f;
            camera->limit = 8.0f;
        }
    } else if (angle[0] != 0.0f) {
        s32 turn = (s32)(angle[0] * ANGLE_UNITS);
        if (side && !mine) {
            /* Beside a wall, the free camera goes to a side by itself. That does not turn the walk. With the player's own turn,
               the walk goes to the view evenly, as a run does (walks of play_freecam.c). */
            const f32 rest = (s16)((s32)((camera->CameraAngle + 90.0f) * ANGLE_UNITS) - body->langle);
            const f32 most = 2.0f * gFrameTicks * ANGLE_UNITS;
            turn -= (s32)between(rest, -most, most);
        }
        body->langle -= turn;
        if (body->stunned == 0) {
            body->angle -= turn;
        }
    }
}

/* The game's frame: the pads, the actors, the cameras, the shots. A cutscene calls this too, but no angle is fresh then. */
void __real_actor_updateAll(void);
void __wrap_actor_updateAll(void) {
    s32 waist[4];
    u8 released[4] = {0};
    int i;
    if (!(port_lookFeatures() & PORT_LOOK_AIM)) {
        __real_actor_updateAll();
        return;
    }
    for (i = 0; i < 4; i++) {
        Camera *camera = &camera_global_Cameras[i];
        waist[i] = movement_obj[i].mv != NULL ? movement_obj[i].mv->pssd_waist_tilt : 0;
        if (i <= gScreenLayout) {
            turnGun(i);
            turnBody(i);
        }
        if (i > gScreenLayout || !players[i].fresh || players[i].stick || camera->mv != movement_obj[i].mv) {
            continue;
        }
        if (port_lookOwner(camera) != PORT_LOOK_AIM) {
            continue;
        }
        if (aims(camera)) {
            turnAim(camera);
            /* If R went up in this frame, the waist goes back now, but the camera ends the aim only after the actors. The view
               of this frame comes from the body (bodyYaw), so the legs turn under it already now. */
            released[i] = faces(camera->CharContext) && !(gPadTable[i]->button & R_TRIG);
            waist[i] = released[i] ? camera->mv->pssd_waist_tilt : waist[i];
            bendBody(&movement_obj[i]);
        } else if (looks(camera)) {
            turnView(camera);
            bendBody(&movement_obj[i]);
        }
    }
    __real_actor_updateAll();
    for (i = 0; i < 4; i++) {
        /* The actors read the buttons of the walk. A camera must not: C-left and C-right turn it by a step. */
        if (players[i].made) {
            gButtonsPressed[i] &= ~players[i].made;
            gPadTable[i]->button &= ~players[i].made;
        }
        if ((players[i].settles || released[i]) && movement_obj[i].mv != NULL) {
            settle(i, waist[i]);
        }
    }
}

static void turnBack(void) {
    starting = NULL;
    if (turned != NULL) {
        turned->theta = turnedTheta;
        turned = NULL;
    }
}

/* The first-person aim has its start, its view and its end in one function of the game, which comes after this call. The
   call also comes in a cutscene, where no angle is fresh and no one owns the look input. */
void port_aimFrame(Camera *camera) {
    turnBack(); /* the camera of another player */
    if (port_aimTakes(camera) && port_lookOwner(camera) == PORT_LOOK_AIM) {
        /* After a fixed camera of a level this counter stays for the whole aim. The game then ends the aim at the first step
           of a walk (camera_filterButtons) and takes no R for one second. The end of the aim sets it again. */
        camera->SHitsOffLastFrame = 0;
    }
    if (!plays(camera)) {
        return;
    }
    if (looks(camera)) {
        if (port_lookOwner(camera) != PORT_LOOK_AIM) {
            return;
        }
        if (!players[camera->CNumber].stick) {
            camera->PadPtr->stick_x = camera->PadPtr->stick_y = 0;
        }
        if (!gun(camera->CharContext)) {
            camera->mv->savedCameraYaw = camera->mv->aimYaw - 90.0f; /* the camera stays here when the aim ends */
        }
    } else if (firstPerson(camera->CharContext) && players[camera->CNumber].fresh && (camera->PadPtr->button & R_TRIG) &&
               camera->mv->weapon_status == WEAPON_STATUS_READY) {
        /* If the aim starts now, sight_startPlayerEffects gives Conker his direction back. */
        turned = camera->CharPtr;
        turnedTheta = turned->theta;
        turned->theta = camera->CameraAngle + 180.0f;
        players[camera->CNumber].spent = 0; /* this view did not turn yet, also if his body did */
        camera->mv->aimReset = 1;
    }
}

void __real_sight_startPlayerEffects(Camera *camera, s32 zone);
void __wrap_sight_startPlayerEffects(Camera *camera, s32 zone) {
    turnBack();
    __real_sight_startPlayerEffects(camera, zone);
    starting = camera;
}

/* camera_updateFirstPersonAim calls this one time in the frame that starts the aim, after it set the first direction. After
   it, the function reads the left stick and builds the view. So the look angle of this frame is in this view, and the left
   stick does not move the target if it does not aim. */
void __real_view_recordFovChange(s32 view, f32 x, f32 y, f32 scale);
void __wrap_view_recordFovChange(s32 view, f32 x, f32 y, f32 scale) {
    Camera *camera = starting;
    __real_view_recordFovChange(view, x, y, scale);
    if (camera != NULL && camera->CNumber == view && looks(camera) && port_lookOwner(camera) == PORT_LOOK_AIM) {
        if (!players[view].stick) {
            camera->PadPtr->stick_x = camera->PadPtr->stick_y = 0;
        }
        turnView(camera);
    }
    starting = NULL;
}

/* No first-person aim started. An R aim can start after this. The free camera turns only after that, so it uses the look angle
   of this frame only if no aim started. */
void port_aimFollow(Camera *camera) {
    const int player = camera->CNumber;
    turnBack();
    if (player >= 4) {
        return;
    }
    if (players[player].swing != 0.0f && turnsWith(camera)) {
        /* The game takes the direction from the eye again before it moves the camera. */
        const f32 angle = players[player].swing * DEG;
        const f32 x = camera->eye.x - camera->target.x, z = camera->eye.z - camera->target.z;
        camera->eye.x = camera->target.x + x * cosf(angle) - z * sinf(angle);
        camera->eye.z = camera->target.z + z * cosf(angle) + x * sinf(angle);
        camera->CameraAngle -= players[player].swing;
        math_normalizeDegrees(&camera->CameraAngle);
        camera->CameraAngleRad = camera->CameraAngle * DEG;
        camera->AutoBehindAngleVel = 0.0f; /* the rest of the way behind the player is as before */
        port_sideTurned(player, players[player].swing, 0.0f);
    }
    players[player].swing = 0.0f;
}

void __real_camera_enterAim(Camera *camera);
void __wrap_camera_enterAim(Camera *camera) {
    const f32 yaw = camera->CameraAngle;
    CamAim *aim = &camera->aim;
    Actor *body = camera->CharPtr;
    __real_camera_enterAim(camera);
    if (!plays(camera) || scripted(camera)) {
        return;
    }
    /* The game turns the camera to Conker for one second and reads no stick then. Here the aim starts where the camera
       looks, in this frame. */
    if (faces(camera->CharContext)) {
        /* The game takes the direction from the body: langle - waist - 90 degrees. */
        face(body, (s32)((yaw + 90.0f) * ANGLE_UNITS) + camera->mv->pssd_waist_tilt);
    }
    aim->targetYaw = yaw;
    aim->yawVel = aim->pitchVel = 0.0f;
    aim->savedYaw = yaw;
    camera->mv->aimYaw = yaw;
    camera->mv->AimState = 1;
    camera->Tightness = 1; /* as state 1 does */
    camera->DoingAim = 2;
    players[camera->CNumber].settles = 0;
}

/* The game moves the distance and the height of the eye to the pitch with springs. Move the eye by the change now, so the
   springs keep only what they had to do before it. */
static void moveEye(Camera *camera, f32 before, f32 after) {
    const f32 arm = camera->aim.distance;
    const f32 dx = camera->eye.x - camera->target.x, dz = camera->eye.z - camera->target.z;
    const f32 distance = sqrtf(dx * dx + dz * dz);
    f32 wanted = distance + arm * (cosf(after * DEG) - cosf(before * DEG));
    if (distance < 1.0f || before == after) {
        return;
    }
    if (wanted < 1.0f) {
        wanted = 1.0f;
    }
    camera->eye.x = camera->target.x + dx * wanted / distance;
    camera->eye.z = camera->target.z + dz * wanted / distance;
    camera->eye.y += arm * (sinf(after * DEG) - sinf(before * DEG));
}

void __real_camera_updateAim(Camera *camera);
void __wrap_camera_updateAim(Camera *camera) {
    CamAim *aim = &camera->aim;
    const int player = camera->CNumber;
    const int modern = aims(camera) && port_lookOwner(camera) == PORT_LOOK_AIM;
    if (modern) {
        turnAim(camera); /* only in the frame that starts the aim: later, the actors' update used the angle */
        /* The game takes the angle of the view from the place of the eye, which a wall or Conker's walk can move, and turns
           it to the target with a spring. */
        if (!players[player].stick) {
            camera->CameraAngle = faces(camera->CharContext) ? bodyYaw(camera) : aim->targetYaw;
        }
        if (players[player].raised) {
            moveEye(camera, players[player].before, aim->pitch);
            players[player].raised = 0;
        }
        if (!players[player].stick) {
            camera->PadPtr->stick_x = camera->PadPtr->stick_y = 0;
        }
        if (camera->CharContext == 0) {
            /* State 1 does this in zone 0, and state 2 does it only in the other zones. */
            math_springTo(&camera->XZOffset, camera->XZOffsetTget, &camera->OffsetXZVel, 5.0f, 9.0f, camera->SpringTime);
            math_springTo(&camera->YOffset, camera->YOffsetTget, &camera->OffsetYVel, 5.0f, 9.0f, camera->SpringTime);
        }
    }
    __real_camera_updateAim(camera);
    if (modern) {
        aim->savedYaw = camera->CameraAngle; /* the camera stays here when the aim ends */
        if (camera->DoingAim != 2) { /* 3, or 0 where a fixed camera of the level comes back */
            aim->yawVel = 0.0f;
            players[player].settles = faces(camera->CharContext) && camera->mv->pssd_waist_tilt != 0;
        }
    }
}

void port_aimFrameEnd(void) {
    int i;
    turnBack();
    for (i = 0; i < 4; i++) {
        players[i].fresh = players[i].raised = 0;
        players[i].swing = 0.0f;
    }
}

/* The game's other conditions for this walk: only for this moment. */
static int canWalk(const Actor *actor) {
    return actor->energy != 0 && actor->stunned == 0 && actor->shad == 0.0f &&
           (actor->mv->weapon_status == WEAPON_STATUS_READY || actor->mv->weapon_status == WEAPON_STATUS_NONE);
}

/* The left stick presses these C buttons, so the player walks and looks at the same time. */
static void walk(const Actor *actor, OSContPad *pad) {
    const ActorCtl *mv = actor->mv;
    const int x = pad->stick_x, y = pad->stick_y;
    if (canWalk(actor)) {
        const int all = mv->rt_context_b != 0 && (mv->SniperState == 0 || mv->rt_context_b == 0x16) &&
                        mv->GrenadeThrowState == 0;
        /* Eight directions: a part counts if it is more than a third of the other one. */
        if (abs(x) > 20 && 3 * abs(x) > abs(y)) {
            pad->button |= x > 0 ? R_CBUTTONS : L_CBUTTONS;
        }
        if (all && abs(y) > 20 && 3 * abs(y) > abs(x)) {
            pad->button |= y > 0 ? U_CBUTTONS : D_CBUTTONS;
        }
    }
}

/* Without R: left and right of the stick are C-left and C-right. The game adds forward and back from the stick to them, and
   without them the player runs as today. */
static u16 sidestep(const Actor *actor, OSContPad *pad) {
    const int x = pad->stick_x;
    u16 side = 0;
    if (canWalk(actor)) {
        if (abs(x) > 20 && 3 * abs(x) > abs(pad->stick_y)) {
            side = x > 0 ? R_CBUTTONS : L_CBUTTONS;
        }
        if (side != 0) { /* else he runs as today, also a little to the side */
            pad->button |= side;
            pad->stick_x = 0;
        }
    }
    return side;
}

/* Whether the record of this read has look input of a port. The mouse belongs to port 1. */
static int asks(const PortLookRecord *record, int port) {
    const int mouse = port == 0 && (record->mouse[0] != 0 || record->mouse[1] != 0);
    mouseMoved |= mouse;
    return mouse || record->pad[port].x != 0 || record->pad[port].y != 0;
}

void port_aimPads(OSContPad *data) {
    const PortLookRecord *record = port_look();
    int player;
    for (player = 0; player < 4; player++) {
        const Actor *actor = &movement_obj[player];
        Camera *camera = &camera_global_Cameras[player];
        const int port = gPlayerChannels[player];
        int asked, aiming, stick;
        if (player > gScreenLayout || actor->mv == NULL || actor->mv->bot != 0 || port >= MAXCONTROLLERS || record == NULL) {
            players[player].fresh = players[player].stick = players[player].side = players[player].made = 0;
            continue;
        }
        players[player].fresh = 1;
        players[player].spent = 0;
        asked = asks(record, port);
        looked[port] |= asked;
        aiming = camera->mv == actor->mv && port_aimTakes(camera);
        /* Where the game has the walk, the left stick walks from the player's first look input of the session. Else it aims
           as today until the first look input of the aim. The read before the start of an aim counts to it, because the
           aim starts with its angle. */
        stick = !asked && !(port == 0 && mouseMoved) && !(looked[port] && walks(actor->mv)) &&
                (!aiming || players[player].stick);
        if (aiming && players[player].stick && !stick) {
            takeOver(camera);
        }
        players[player].stick = (u8)stick;
        if (aiming && !stick) {
            if (walks(actor->mv)) {
                walk(actor, &data[port]);
            }
            data[port].stick_x = data[port].stick_y = 0;
        }
        players[player].side = players[player].made = 0;
        /* Without R, the walk sideways is there from the first moment with a gun. In multiplayer, it waits for the first look
           input of this player, who has the game's own controls until then. */
        if ((looked[port] || !gIsMultiplayer) && camera->mv == actor->mv && camera->CharPtr == actor &&
            stands(camera) && (turnsWith(camera) || port_lookOwner(camera) == PORT_LOOK_CAMERA)) {
            const u16 held = data[port].button;
            players[player].side = sidestep(actor, &data[port]);
            players[player].made = players[player].side & ~held;
        }
    }
}
