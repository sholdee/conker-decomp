/* rope_message follows a swap of two actors. The game reads the rider of a Rope as word 0x11 of the struct. That is the rider
   only with 4-byte pointers. At 64 bits the index reads past the rope, so the rope keeps the wrong rider when the rider is
   the second actor of the swap. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "conker/rope.h"

static Actor gActors[3];

static int check(const char *name, Actor *rider, u8 msg, Actor *behind, Actor *expected) {
    struct {
        Rope rope;
        Actor *after[4]; /* the memory behind the rope, which the index reads at 64 bits */
    } block;
    Actor *actors[2] = { &gActors[0], &gActors[1] };

    memset(&block, 0, sizeof(block));
    for (int i = 0; i < 4; i++) {
        block.after[i] = behind;
    }
    block.rope.rider = rider;
    rope_message(&block.rope, actors, msg);
    if (block.rope.rider != expected) {
        fprintf(stderr, "%s: the rope has the wrong rider\n", name);
        return 1;
    }
    return 0;
}

int main(void) {
    int failed = 0;

    failed |= check("the rider is the first actor", &gActors[0], MSG_2D, NULL, &gActors[1]);
    failed |= check("the rider is the second actor", &gActors[1], MSG_2D, NULL, &gActors[0]);
    failed |= check("the rider is another actor", &gActors[2], MSG_2D, &gActors[1], &gActors[2]);
    failed |= check("no rider", NULL, MSG_2D, &gActors[1], NULL);
    failed |= check("the rider is removed", &gActors[0], MSG_00, NULL, NULL);
    return failed;
}
