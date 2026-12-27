/* The 64-bit build's rewrite of the game's integer-to-pointer conversions (port/tools/idorewrite.py
   --zext-pointers): each pointer is the N64's 32-bit value, zero-extended. The forms are in
   tests/zext_forms.c, which CMake compiles through the rewrite, as game code. */
#include <stdint.h>
#include <stdio.h>

extern void *gMinusOne, *gTable[3];
int zext_isMinusOne(void *p);
void *zext_fromS32(int32_t a);
void *zext_fromS16(int16_t a);
void *zext_fromS8(int8_t a);
void *zext_fromU32(uint32_t a);
int zext_atIndex(int *base, int32_t i);
void *zext_rainLike(int32_t base, int32_t i);
void *zext_allocLike(uint32_t block, uint32_t size);

static int fails;

static void check(const char *what, uint64_t got, uint64_t want) {
    printf("%-36s 0x%016llx  want 0x%016llx  %s\n", what, (unsigned long long)got, (unsigned long long)want,
           got == want ? "ok" : "WRONG");
    fails += got != want;
}

int main(void) {
    int arr[3] = {11, 22, 33};
    check("gMinusOne = (void *)-1", (uintptr_t)gMinusOne, 0xFFFFFFFFu);
    check("gTable[0] = (void *)-2", (uintptr_t)gTable[0], 0xFFFFFFFEu);
    check("gTable[1] = (void *)0x80001234u", (uintptr_t)gTable[1], 0x80001234u);
    check("isMinusOne(fromS32(-1))", (uint64_t)zext_isMinusOne(zext_fromS32(-1)), 1);
    check("fromS32((s32)0x80001234)", (uintptr_t)zext_fromS32((int32_t)0x80001234u), 0x80001234u);
    check("fromS16(-2)", (uintptr_t)zext_fromS16(-2), 0xFFFFFFFEu);
    check("fromS8(-128)", (uintptr_t)zext_fromS8(-128), 0xFFFFFF80u);
    check("fromU32(0x80001234)", (uintptr_t)zext_fromU32(0x80001234u), 0x80001234u);
    check("atIndex(&arr[2], -2)", (uint64_t)zext_atIndex(&arr[2], -2), 11);
    check("rainLike((s32)0x80001000, 3)", (uintptr_t)zext_rainLike((int32_t)0x80001000u, 3), 0x8000100Cu);
    check("allocLike(0x80002000, 0x20)", (uintptr_t)zext_allocLike(0x80002000u, 0x20), 0x80002024u);
    /* wraps past 2^32: in the u32 sum, and in the 64-bit add of sizeof */
    check("allocLike(0xFFFFFFF0, 0x20)", (uintptr_t)zext_allocLike(0xFFFFFFF0u, 0x20), 0x14);
    check("allocLike(0xFFFFFFF0, 0xC)", (uintptr_t)zext_allocLike(0xFFFFFFF0u, 0xC), 0);
    printf("%s\n", fails ? "FAIL" : "every pointer is the N64's 32-bit value");
    return fails != 0;
}
