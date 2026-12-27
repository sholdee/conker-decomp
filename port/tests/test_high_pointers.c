/* The high mode of the rewrite (port/tools/idorewrite.py --high-pointers, rules R1 to R5 and R8 of the macOS layout, ADR 0021):
   each game pointer is H + the N64's 32-bit value, and 0 stays NULL. The forms are in tests/high_forms.c, which CMake
   compiles through the rewrite in the high mode with H = 0x100100000000, as game code. The callees are here. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define H 0x100100000000ull

/* The image range of rule R3, as port/src/platform/host.c defines it with PORT_H. */
extern char __executable_start[], _end[];
const char *const port_imageStart = __executable_start;
const char *const port_imageEnd = _end;

extern void *gHighTable[3];
void *high_fromS32(int32_t a);
void *high_fromS16(int16_t a);
void *high_fromU32(uint32_t a);
void *high_rainLike(int32_t base, int32_t i);
int high_callTakesPtr(int32_t a);
int high_callProtoPtr(int32_t a);
int high_callIndirect(int (*f)(void *, int), int32_t a, int32_t b);
void *high_callResult(void *(*f)(void));
int high_forwardWord(int32_t word);
int high_forwardInt(int32_t word);
int high_forwardWide(long long a, double b);

static uint64_t gGot;

int high_takesPtr(void *p) {
    gGot = (uintptr_t)p;
    return 1;
}

int high_protoPtr(void *p, int b) {
    gGot = (uintptr_t)p;
    return b;
}

static int takesPtrAndInt(void *p, int b) {
    gGot = (uintptr_t)p;
    return b;
}

static long long gGotWide;
static double gGotDouble;

/* The formatter of R8: "s" reads a pointer from the tail, "d" an int, "Lf" a long long and a double. */
int high_format(const char *kind, ...) {
    va_list ap;
    va_start(ap, kind);
    if (strcmp(kind, "s") == 0) {
        gGot = (uintptr_t)va_arg(ap, char *);
    } else if (strcmp(kind, "d") == 0) {
        gGot = (uint64_t)(int64_t)va_arg(ap, int);
    } else {
        gGotWide = va_arg(ap, long long);
        gGotDouble = va_arg(ap, double);
    }
    va_end(ap);
    return 0;
}

static void *gResult;
static void *returnResult(void) {
    return gResult;
}

static int fails;

static void check(const char *what, uint64_t got, uint64_t want) {
    printf("%-44s 0x%016llx  want 0x%016llx  %s\n", what, (unsigned long long)got, (unsigned long long)want,
           got == want ? "ok" : "WRONG");
    fails += got != want;
}

int main(void) {
    static char inImage[16];
    char *heap = malloc(16);
    /* R1 */
    check("gHighTable[0] = (void *)0x80001234u", (uintptr_t)gHighTable[0], H + 0x80001234u);
    check("gHighTable[1] = (void *)-1", (uintptr_t)gHighTable[1], H + 0xFFFFFFFFu);
    check("gHighTable[2] = 0", (uintptr_t)gHighTable[2], 0);
    check("fromS32((s32)0x80001234)", (uintptr_t)high_fromS32((int32_t)0x80001234u), H + 0x80001234u);
    check("fromS32(0): NULL", (uintptr_t)high_fromS32(0), 0);
    check("fromS16(-2)", (uintptr_t)high_fromS16(-2), H + 0xFFFFFFFEu);
    check("fromU32(0x80001234)", (uintptr_t)high_fromU32(0x80001234u), H + 0x80001234u);
    check("rainLike((s32)0x80001000, 3)", (uintptr_t)high_rainLike((int32_t)0x80001000u, 3), H + 0x8000100Cu);
    /* R2, a direct call with no prototype */
    high_callTakesPtr((int32_t)0x80001234u);
    check("takesPtr((s32)0x80001234), no prototype", gGot, H + 0x80001234u);
    high_callTakesPtr(0);
    check("takesPtr(0): NULL", gGot, 0);
    /* R2 and R5, a prototype that disagrees with the definition */
    check("protoPtr's int argument", (uint64_t)high_callProtoPtr((int32_t)0x80005678u), 7);
    check("protoPtr((s32)0x80005678), wrong prototype", gGot, H + 0x80005678u);
    /* R2, an indirect call: an int argument keeps its low 32 bits */
    check("indirect call's int argument", (uint64_t)high_callIndirect(takesPtrAndInt, (int32_t)0x80009ABCu, -5),
          (uint64_t)(int64_t)-5);
    check("indirect call's pointer argument", gGot, H + 0x80009ABCu);
    high_callIndirect(takesPtrAndInt, 0, 1);
    check("indirect call's pointer argument 0: NULL", gGot, 0);
    /* R3 */
    gResult = (void *)returnResult;
    check("result: a function address in the image", (uintptr_t)high_callResult(returnResult), (uintptr_t)returnResult);
    gResult = inImage;
    check("result: data in the image", (uintptr_t)high_callResult(returnResult), (uintptr_t)inImage);
    gResult = (void *)(uintptr_t)0xFFFFFFFF80001234ull;
    check("result: a sign-extended address", (uintptr_t)high_callResult(returnResult), H + 0x80001234u);
    gResult = (void *)(uintptr_t)0xFFFFFFFF00000000ull;
    check("result: low 32 bits 0: NULL", (uintptr_t)high_callResult(returnResult), 0);
    gResult = heap;
    check("result: outside the image", (uintptr_t)high_callResult(returnResult), H + (uint32_t)(uintptr_t)heap);
    free(heap);
    /* R8 */
    high_forwardWord((int32_t)0x80001234u);
    check("tail word read as a pointer (textqueue %s)", gGot, H + 0x80001234u);
    high_forwardWord(0);
    check("tail word 0 read as a pointer: NULL", gGot, 0);
    high_forwardInt(-5);
    check("tail word read as an int: -5", gGot, (uint64_t)(int64_t)-5);
    high_forwardInt(0);
    check("tail word read as an int: 0", gGot, 0);
    high_forwardInt(0x7FFFFFFF);
    check("tail word read as an int: 0x7FFFFFFF", gGot, 0x7FFFFFFF);
    high_forwardWide(-0x123456789LL, 2.5);
    check("tail long long", (uint64_t)gGotWide, (uint64_t)-0x123456789LL);
    check("tail double", gGotDouble == 2.5, 1);
    printf("%s\n", fails ? "FAIL" : "every game pointer is H + the N64's 32-bit value");
    return fails != 0;
}
