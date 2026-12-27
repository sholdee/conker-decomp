/*
 * The overlay's types are the host's fixed-width types, and the build is the 32-bit build of ADR 0005.
 * The overlay's own asserts check the sizes; this test checks that each type is the same type as its
 * <stdint.h> name, which a size check cannot tell (int and long are both 4 bytes on i386).
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "PR/ultratypes.h"
#include "port/buildinfo.h"

#define SAME_TYPE(a, b) _Generic((a)0, b: 1, default: 0)

_Static_assert(SAME_TYPE(u8, uint8_t), "u8 is uint8_t");
_Static_assert(SAME_TYPE(u16, uint16_t), "u16 is uint16_t");
_Static_assert(SAME_TYPE(u32, uint32_t), "u32 is uint32_t");
_Static_assert(SAME_TYPE(u64, uint64_t), "u64 is uint64_t");
_Static_assert(SAME_TYPE(s8, int8_t), "s8 is int8_t");
_Static_assert(SAME_TYPE(s16, int16_t), "s16 is int16_t");
_Static_assert(SAME_TYPE(s32, int32_t), "s32 is int32_t");
_Static_assert(SAME_TYPE(s64, int64_t), "s64 is int64_t");
_Static_assert(SAME_TYPE(size_t, __SIZE_TYPE__), "size_t is the host's");
#ifdef PORT_64BIT
_Static_assert(sizeof(void *) == 8, "64-bit build");
#else
_Static_assert(sizeof(void *) == 4, "32-bit build");
#endif

int main(void) {
    /* Little-endian host: the first byte of a u32 is its low byte. */
    u32 word = 0x11223344u;
    u8 first;
    memcpy(&first, &word, 1);
    if (first != 0x44) {
        printf("FAIL: the host is not little-endian\n");
        return 1;
    }
    printf("overlay OK: %s\n", port_buildinfo());
    return 0;
}
