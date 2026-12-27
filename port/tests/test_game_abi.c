/*
 * A game translation unit (port_game_abi: -malign-double) lays out structs with 8-byte members as the N64
 * does. It includes game and SDK headers only, and no host-library header (port/docs/adr/0010).
 */
#include "PR/ultratypes.h"
#include <PR/gbi.h>

struct with_u64 {
    u8 tag;
    u64 value;
};

_Static_assert(sizeof(Mtx) == 64, "Mtx is 64 bytes");
_Static_assert(_Alignof(Mtx) == 8, "Mtx is 8-aligned, as on the N64");
_Static_assert(sizeof(struct with_u64) == 16, "a u64 member is 8-aligned");
_Static_assert(sizeof(f64) == 8 && _Alignof(f64) == 8, "f64 is 8-aligned");

int main(void) {
    return 0;
}
