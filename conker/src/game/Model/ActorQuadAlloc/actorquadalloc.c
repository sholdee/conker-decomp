#include <ultra64.h>

#include "conker/heap.h"
#include "conker/model.h"
#include "conker/view.h"


void model_allocActorQuadVtx(void) { 
    s32 i; //s0
    Vtx **s1;

    gActorQuadVtx[0] = gActorQuadVtxTemplate;
    for( i = 1;  i <= gScreenLayout; i++){
        /* port: gActorQuadVtx has one entry, so the N64 stores the pointers of views 1 to 3 past it, over
           gActorQuadAnchor (0x800C3FC4) and its padding. No code reads them back (model_drawActorQuad draws actor 0
           only). The port keeps them in a spare area, so no port memory is damaged (each store is 8 bytes at 64
           bits), and marks the anchor unset with the views whose store reaches it: view 1 covers x and y, view 2
           covers z, and view 3 lands on the file's padding at 0x800C3FCC. The mark only rises until the read. Its next use takes the N64
           bytes, a STALE read (question 71, site 20) */
#ifdef NATIVE_PORT
        {
            extern void port_actorQuadAnchorStore(unsigned view);
            extern void port_fatal(const char *fmt, ...);
            static Vtx *spare[3];

            if (i > 3) {
                port_fatal("check: model_allocActorQuadVtx: view %d is past the 3 spare quad pointers", (int)i);
            }
            spare[i - 1] = allocate_memory(sizeof(gActorQuadVtxTemplate), 1, 2, 0);
            bcopy(gActorQuadVtx[0], spare[i - 1], sizeof(gActorQuadVtxTemplate));
            port_actorQuadAnchorStore(i);
        }
#else
        gActorQuadVtx[i] = allocate_memory(sizeof(gActorQuadVtxTemplate), 1, 2, 0);
        bcopy(gActorQuadVtx[0], gActorQuadVtx[i], sizeof(gActorQuadVtxTemplate));
#endif
    }
}
