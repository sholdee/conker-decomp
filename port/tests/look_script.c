/* The scripted look input: a test tool for the modern controls (src/play/play_look.h). Only test_side_replay has it. No
 * game that a player starts and no strict program compiles this file.
 *
 * LOOK_SCRIPT names a text file. Its first line is "features N" (1 the free camera, 2 the modern aiming, 3 both). Each
 * other line is an input:
 *
 *     FIRST LAST PORT RX RY MX MY PRESS CLEAR SX SY
 *
 * It holds from controller read FIRST to read LAST, both included. The first read of the run is read 0. LAST is a read
 * and not a count. PORT is 0 to 3. RX and RY are the right stick (-80 to 80, right and up). It presses the C buttons as the
 * launcher does without "Invert camera left/right" (launcher/look.h, finish). MX and MY are the counts of
 * the mouse in each read (right and down, port 0 only). PRESS and CLEAR are hexadecimal pad buttons that the line adds
 * and takes away. C buttons in PRESS are real buttons, not the ones of the right stick. SX and SY replace the left stick
 * if one of them is not 0. A later line goes over an earlier one.
 *
 * The run starts as the replay of a strict recording. The script changes the game, so from then on the game does not make
 * the reads of the recording any more, and this file lets it go on. Leave the recorded audio times out of such a run.
 * Each frame writes one line for each camera, with the number of its read. */
#include "../src/platform/cameraturn.h"
#include "../src/play/play_look.h"
#include "../src/replay/oraclevalue.h"
#include "conker/actor.h"
#include "conker/cont.h"
#include "conker/game.h"
#include "conker/save.h"
#include "conker/view.h"
#include "port/host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int first, last, port, x, y, mouse[2], stick[2];
    unsigned press, clear;
} Input;

static Input inputs[256];
static int count, reads;
static unsigned turns; /* the ports whose camera C left and C right turned at the last read */

static int fits(int value, int limit) {
    return value >= -limit && value <= limit;
}

unsigned port_lookScript(void) {
    static int features = -1;
    const char *name;
    char line[256], rest;
    FILE *file;
    if (features >= 0) {
        return (unsigned)features;
    }
    features = 0;
    if ((name = getenv("LOOK_SCRIPT")) == NULL) {
        return 0;
    }
    if ((file = fopen(name, "r")) == NULL || fgets(line, sizeof(line), file) == NULL ||
        sscanf(line, "features %d %c", &features, &rest) != 1 || features < 1 ||
        features > (PORT_LOOK_CAMERA | PORT_LOOK_AIM)) {
        port_fatal("LOOK_SCRIPT: %s does not start with \"features N\"", name);
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        Input in;
        if (count == 256 ||
            sscanf(line, "%d %d %d %d %d %d %d %x %x %d %d %c", &in.first, &in.last, &in.port, &in.x, &in.y, &in.mouse[0],
                   &in.mouse[1], &in.press, &in.clear, &in.stick[0], &in.stick[1], &rest) != 11 ||
            in.first < 0 || in.last < in.first || in.port < 0 || in.port > 3 || !fits(in.x, 80) || !fits(in.y, 80) ||
            !fits(in.mouse[0], 32767) || !fits(in.mouse[1], 32767) || (in.port != 0 && (in.mouse[0] || in.mouse[1])) ||
            in.press > 0xFFFF || in.clear > 0xFFFF || !fits(in.stick[0], 80) || !fits(in.stick[1], 80)) {
            port_fatal("LOOK_SCRIPT: input %d of %s is wrong", count + 1, name);
        }
        inputs[count++] = in;
    }
    fclose(file);
    return (unsigned)features;
}

void port_lookScriptRead(OSContPad *data, PortLookRecord *record) {
    int i;
    memset(record, 0, sizeof(*record));
    for (i = 0; i < 5; i++) {
        record->percent[i] = 100;
    }
    for (i = 0; i < count; i++) {
        const Input *in = &inputs[i];
        if (reads < in->first || reads > in->last) {
            continue;
        }
        record->pad[in->port].x = (s8)in->x;
        record->pad[in->port].y = (s8)in->y;
        if (in->port == 0) {
            record->mouse[0] = (s16)in->mouse[0];
            record->mouse[1] = (s16)in->mouse[1];
        }
        data[in->port].button = (u16)((data[in->port].button | in->press) & ~in->clear);
        if (in->stick[0] != 0 || in->stick[1] != 0) {
            data[in->port].stick_x = (s8)in->stick[0];
            data[in->port].stick_y = (s8)in->stick[1];
        }
    }
    /* The launcher presses the C buttons at half of the stick, and names the ones that only the stick pressed. With the free
       camera on, the stick presses C left to the right where the two buttons turn a camera.
       The launcher's rule for a stick that shares its button with a key (away in look::finish) is not here. */
    turns = port_cameraTurns();
    for (i = 0; i < MAXCONTROLLERS; i++) {
        const int x = record->pad[i].x, y = record->pad[i].y;
        const int turned = (port_lookScript() & PORT_LOOK_CAMERA) && (turns >> i & 1);
        const unsigned right = turned ? L_CBUTTONS : R_CBUTTONS, left = turned ? R_CBUTTONS : L_CBUTTONS;
        const unsigned c = (x > 40 ? right : x < -40 ? left : 0) | (y > 40 ? U_CBUTTONS : y < -40 ? D_CBUTTONS : 0);
        record->pad[i].c = (u8)(c & ~data[i].button);
        data[i].button |= (u16)c;
    }
    reads++;
}

void port_lookScriptFrame(const unsigned owners[4]) {
    int i;
    for (i = 0; i <= gScreenLayout && i < 4; i++) {
        const Camera *c = &camera_global_Cameras[i];
        if (c->mv == NULL || c->CharPtr == NULL) {
            continue;
        }
        fprintf(stderr, "look n=%d view=%d level=%d zone=%x mode=%x avail=%x owner=%u aim=%d first=%d yaw=%.2f pitch=%.2f "
                "dist=%.1f aimyaw=%.2f aimpitch=%.2f body=%.2f waist=%d weapon=%d eye=%.1f,%.1f,%.1f pos=%.1f,%.1f,%.1f pad=%x turns=%x c=%x\n",
                reads - 1, i, level, c->CharContext, c->Mode, c->AvailableModes, owners[i], c->DoingAim, c->mv->SniperState,
                c->CameraAngle, c->CameraPitch, c->TripodMagnitude, c->mv->aimYaw, c->mv->aimPitch, c->CharPtr->theta,
                c->mv->pssd_waist_tilt, c->mv->weapon_status, c->eye.x, c->eye.y, c->eye.z, c->CharPtr->xpos,
                c->CharPtr->ypos, c->CharPtr->zpos, gPadTable[i]->button, turns,
                port_look() != NULL && gPlayerChannels[i] < MAXCONTROLLERS ? port_look()->pad[gPlayerChannels[i]].c : 0u);
    }
}

/* The strict compare of the recording (src/replay/oracle.c calls it). With a script, a difference is no error. */
int __real_ovalue_read(OracleValues *v, unsigned source, unsigned value, char *why, unsigned size);
int __wrap_ovalue_read(OracleValues *v, unsigned source, unsigned value, char *why, unsigned size) {
    return __real_ovalue_read(v, source, value, why, size) && !port_lookScript();
}

int __real_ovalue_endFrame(OracleValues *v, char *why, unsigned size);
int __wrap_ovalue_endFrame(OracleValues *v, char *why, unsigned size) {
    return __real_ovalue_endFrame(v, why, size) && !port_lookScript();
}

int __real_ostale_read(OracleStale *s, unsigned site, unsigned char *bytes, unsigned size, char *why, unsigned whySize);
int __wrap_ostale_read(OracleStale *s, unsigned site, unsigned char *bytes, unsigned size, char *why, unsigned whySize) {
    if (__real_ostale_read(s, site, bytes, size, why, whySize) == 0) return 0;
    if (!port_lookScript()) return 1;
    /* With a script, the bytes are those of free play, as in the real game. Without this, they were what the stack had there. */
    ostale_freePlay(site, bytes, size);
    return 0;
}

int __real_ostale_endFrame(OracleStale *s, char *why, unsigned size);
int __wrap_ostale_endFrame(OracleStale *s, char *why, unsigned size) {
    return __real_ostale_endFrame(s, why, size) && !port_lookScript();
}
