#include <ultra64.h>
#include "structs.h"

/* This file's .bss. */
CamMsgQueue *gCameraMsgQueues; // one per camera (allocated by game/Camera/CameraViews/cameraviews.c)

#include "conker/camera.h"



/* Queues message (type, arg) for the camera; arg is a pointer or a small integer, depending on the type. */
void camera_queueMessage(Camera *camera, s32 type, void *arg) {
    gCameraMsgQueues[camera->CNumber].msgs[gCameraMsgQueues[camera->CNumber].tail].type = type;
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 52): store the full pointer in the union so its upper bytes cannot keep an old value */
    gCameraMsgQueues[camera->CNumber].msgs[gCameraMsgQueues[camera->CNumber].tail].arg.data = arg;
#else
    gCameraMsgQueues[camera->CNumber].msgs[gCameraMsgQueues[camera->CNumber].tail].arg.index = (s32)arg;
#endif
    gCameraMsgQueues[camera->CNumber].tail++;
    if (gCameraMsgQueues[camera->CNumber].tail == 20) {
        gCameraMsgQueues[camera->CNumber].tail = 0;
    }
}

// matching: temp is a scratch variable in the parameter list (callers pass only the camera); a local
// changes the register allocation
CamMsg *camera_popMessage(Camera *camera, s32 temp) {
    CamMsg *ret;

    temp = gCameraMsgQueues[camera->CNumber].head;
    ret = &gCameraMsgQueues[camera->CNumber].msgs[temp];
    gCameraMsgQueues[camera->CNumber].head = temp + 1;
    if (gCameraMsgQueues[camera->CNumber].head == 20) {
        gCameraMsgQueues[camera->CNumber].head = 0;
    }
    return ret;
}


void camera_clearMessages(Camera *camera) {
    gCameraMsgQueues[camera->CNumber].head = 0;
    gCameraMsgQueues[camera->CNumber].tail = 0;
}

s32 camera_isQueueEmpty(Camera *camera) {
    return gCameraMsgQueues[camera->CNumber].head == gCameraMsgQueues[camera->CNumber].tail;
}
