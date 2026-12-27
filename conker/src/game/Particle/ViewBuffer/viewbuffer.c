#include <ultra64.h>
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/particle.h"
#include "version.h"

/* Returns in *out the half of the double buffer slots[index] selected by gDrawBufferIndex, allocating the buffer
   (2 * size bytes) on first use; *allocated (optional) is set when it was allocated now. The buffers hold
   vertices of several types, so slots points to an array of buffer pointers of any type and out to a
   pointer of any type. */
void particle_getViewBuffer(void *slots, s16 index, s32 size, void *out, u8 *allocated) {
    u8 dummy;

    if (allocated == NULL) {
        allocated = &dummy;
    }
    *allocated = 0;
#ifdef NATIVE_PORT /* port: phase 6, byte-view rewrite (question 54): at 64 bits a slot array can sit 4 bytes off pointer alignment in its object, so copy the slot through an aligned local pointer */
    {
        void *buffer;

        __builtin_memcpy(&buffer, (u8 *)slots + index * sizeof(buffer), sizeof(buffer));
        if (buffer == NULL) {
#if VERSION >= VERSION_US
            buffer = allocate_memory(size * 2, 1, 2, 1);
#else
            buffer = allocate_memory(size * 2, 1, 1, 1);
#endif
            __builtin_memcpy((u8 *)slots + index * sizeof(buffer), &buffer, sizeof(buffer));
            if (buffer == NULL) {
                *(void **)out = NULL;
                return;
            }
            *allocated = 1;
        }
        /* as the original, read the slot again */
        __builtin_memcpy(&buffer, (u8 *)slots + index * sizeof(buffer), sizeof(buffer));
        *(void **)out = (u8 *)buffer + ((gDrawBufferIndex != 0) ? 0 : size);
    }
#else
    if (((void **)slots)[index] == NULL) {
#if VERSION >= VERSION_US
        ((void **)slots)[index] = allocate_memory(size * 2, 1, 2, 1);
#else
        ((void **)slots)[index] = allocate_memory(size * 2, 1, 1, 1);
#endif
        if (((void **)slots)[index] == NULL) {
            *(void **)out = NULL;
            return;
        }
        *allocated = 1;
    }
    *(void **)out = (u8 *)((void **)slots)[index] + ((gDrawBufferIndex != 0) ? 0 : size);
#endif
}

/* Releases the four buffers of a particle_getViewBuffer slot array. */
void particle_freeViewBuffers(void *slots) {
    u8 i;

    for (i = 0; i < 4; i++) {
        // matching: the buffer addresses are read as integers and converted to pointers
#ifdef NATIVE_PORT /* port: phase 6, byte-view rewrite (question 54): particle_getViewBuffer stores pointers, so read the four slots at the host pointer width, through an aligned local pointer */
        void *buffer;

        __builtin_memcpy(&buffer, (u8 *)slots + i * sizeof(buffer), sizeof(buffer));
        if (buffer != NULL) {
            heap_setTag(buffer, 3);
        }
#else
        if (((s32 *)slots)[i] != 0) {
            heap_setTag((void *)((s32 *)slots)[i], 3);
        }
#endif
    }
}
