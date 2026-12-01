#include <ultra64.h>
#include "version.h"
#include "conker/beam.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/math.h"
#include "conker/script.h"

/* The ends of the segment that camera_levelHookBank measures progress along. */
static const Vec3f gSegmentProgressStart = { 0.0f, 98.0f, -5530.0f };
static const Vec3f gSegmentProgressEnd = { 0.0f, 98.0f, 1198.0f };

#define LERP(a, b, t) (((b) - (a)) * (t) + (a))

/*
 * While query 0x4003 holds and the camera's character is alive, measures how far the camera's focus has progressed
 * along the segment from gSegmentProgressStart to gSegmentProgressEnd (scaled by 0.75, clamped to [0, 1]) and passes values
 * derived from it to script_command; also sets unk374 and turns unk37C via math_springAngleTo. Otherwise clears
 * the flags it set.
 */
void camera_levelHookBank(Camera *camera) {
    f32 vertical;
    Vec3f normalized;
    Vec3f offset;
    Vec3f direction;
    f32 blend;
    f32 inverseLength;
    f32 lateral;
    f32 projection;
    f32 clamped;

#if VERSION >= VERSION_US
    if (script_query(1, 0x4003, ZONE_QUERY_CONTAINS, 0x2000) && camera->CharPtr->energy) {
        camera->AvailableModes |= 0xC0001000;
#else
    if (script_query(1, 0x4003, ZONE_QUERY_CONTAINS, 0x2000)) {
        camera->AvailableModes |= 0xC0000000;
#endif
        math_vec3Diff(&gSegmentProgressStart, &camera->focus, &offset);
        math_vec3Diff(&gSegmentProgressStart, &gSegmentProgressEnd, &direction);
        inverseLength = 1.0f / math_length3(&direction.x);
        math_vec3Unit(&direction, &normalized);
        projection = math_dot3(&normalized.x, &offset.x) * inverseLength * 0.75f;
        if (projection < 0.0f) {
            blend = 0.0f;
        } else {
            // matching: IDO needs the separate clamped temporary (and the f32 vertical below) for this frame layout
            clamped = (projection > 1.0f) ? 1.0f : projection;
            blend = clamped;
        }
#if VERSION >= VERSION_US
        if (script_query(4, 0x2000, ACTOR_QUERY_FIND_ZONE, 0x4040, 0x4041, 0x4042, 0x4043)) {
            lateral = LERP(-900.0f, -900.0f, blend);
            camera->IdealTripodMagnitude = 220.0f;
        } else if (script_query(4, 0x2000, ACTOR_QUERY_FIND_ZONE, 0x4047, 0x4046, 0x4045, 0x4044)) {
            lateral = LERP(900.0f, 900.0f, blend);
            camera->IdealTripodMagnitude = 220.0f;
        } else {
            camera->IdealTripodMagnitude = 294.0f;
            lateral = LERP(0.0f, 0.0f, blend);
        }
#else
        lateral = LERP(0.0f, 0.0f, blend);
#endif
        vertical = -20.0f;
        script_command(3, 0x4003, ZONE_CMD_SET_POSITION, (s32)lateral, (s32)vertical, (s32)LERP(-5530.0f, 1198.0f, blend)); // z of the segment ends
        math_springAngleTo(&camera->CameraAngle, math_vec3Heading(&gLastBeamDir) - 180.0f, &camera->AutoBehindAngleVel, 8.0f, 10.0f, camera->SpringTime);
        camera->CameraAngleRad = camera->CameraAngle * 0.01745329238f; // degrees to radians
    } else {
#if VERSION >= VERSION_US
        camera->AvailableModes &= 0x3FFFEFFF;
#else
        camera->AvailableModes &= 0x9FFFFFFF;
#endif
    }
}
