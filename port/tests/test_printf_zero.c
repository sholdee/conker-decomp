/*
 * The game's printf formatter: func_151EFF94 (sprintf.c), _Printf and _Putfld (xprintf.c), and _Litob (xlitob.c). The
 * first three use the _Pft of conker/libc.h. _Litob uses the _Pft of xstdio.h, the private header of libultra. There
 * nchar is a size_t: 4 bytes on the N64, but 8 bytes at 64 bits, so _Litob read flags at the wrong place and "%02d"
 * lost its zero (a play time of 1:05:24 read "1: 5:24"). port/include/xstdio.h gives nchar 4 bytes at both widths.
 *
 * The test links the real game files, built with the game's flags (and the address sanitizer in the 32-bit Debug
 * build). It checks the zero flag next to each other flag, width and precision, because flags is the field that moved.
 */
#include <ultra64.h>
#include "conker/libc.h"
#include <stdio.h>
#include <string.h>

static int sFailed, sCount;

#define CHECK(want, ...)                                                                                     \
    do {                                                                                                     \
        u8 got[64];                                                                                          \
        memset(got, 0xA5, sizeof(got));                                                                      \
        func_151EFF94(got, (u8 *)__VA_ARGS__);                                                               \
        sCount++;                                                                                            \
        if (memcmp(got, want, sizeof(want)) != 0) {                                                          \
            got[sizeof(got) - 1] = 0;                                                                        \
            fprintf(stderr, "test_printf_zero: line %d: \"%s\", not \"%s\"\n", __LINE__, (char *)got, want); \
            sFailed = 1;                                                                                     \
        }                                                                                                    \
    } while (0)

int main(void) {
    /* The formats of the game's clocks (frontend.c, playeroverlay.c). */
    CHECK("1:05:24", "%d:%02d:%02d", 1, 5, 24);
    CHECK("0:00:00", "%d:%02d:%02d", 0, 0, 0);
    CHECK("3:07", "%d:%02d", 3, 7);
    CHECK(":09", ":%02d", 9);
    CHECK(":59", ":%02d", 59);
    /* The zero flag, with a sign, with other widths, and with the conversions that share _Litob. */
    CHECK("00005", "%05d", 5);
    CHECK("-0007", "%05d", -7);
    CHECK("+0007", "%+05d", 7);
    CHECK("123456", "%05d", 123456);
    CHECK("000042", "%0*d", 6, 42);
    CHECK("0001e240", "%08x", 123456);
    CHECK("0A", "%02X", 10);
    CHECK("0017", "%04o", 15);
    CHECK("00042", "%05u", 42);
    /* No zero flag, or a minus flag, which turns the zeros off, or a precision. */
    CHECK(" 5", "%2d", 5);
    CHECK("   42", "%5d", 42);
    CHECK("42   |", "%-5d|", 42);
    CHECK("42   |", "%-05d|", 42);
    CHECK("  007", "%5.3d", 7);
    CHECK("+5", "%+d", 5);
    CHECK("0x1f", "%#x", 31);
    CHECK("-2147483648", "%d", (int)0x80000000);
    CHECK("4294967295", "%u", 0xFFFFFFFFu);
    /* Strings, a character and the percent sign. */
    CHECK("ab|   ab|ab   |", "%s|%5s|%-5s|", "ab", "ab", "ab");
    CHECK("ab", "%.2s", "abc");
    CHECK("x 50%", "%c %d%%", 'x', 50);
    if (!sFailed) {
        printf("test_printf_zero: %d formats are right\n", sCount);
    }
    return sFailed;
}
