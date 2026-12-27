/* The forms of the game's integer-to-pointer conversions, compiled as game code is in the 64-bit build: through
   port/tools/idorewrite.py --zext-pointers. tests/test_zext_pointers.c calls them. */
typedef int s32;
typedef short s16;
typedef signed char s8;
typedef unsigned int u32;

void *gMinusOne = (void *)-1;                                    /* a folded constant in a global initializer */
void *gTable[3] = {(void *)-2, (void *)0x80001234u, 0};
int zext_isMinusOne(void *p) { return p == (void *)-1; }        /* a folded constant in a comparison */
void *zext_fromS32(s32 a) { return (void *)a; }
void *zext_fromS16(s16 a) { return (void *)a; }
void *zext_fromS8(s8 a) { return (void *)a; }
void *zext_fromU32(u32 a) { return (void *)a; }
int zext_atIndex(int *base, s32 i) { return base[i]; }           /* a sign extension that feeds an index keeps its sign */
/* rain.c and allocator.c: sizeof is a 64-bit size_t, so the sum is 64-bit, with the sign extension inside it */
void *zext_rainLike(s32 base, s32 i) { return (void *)(base + i * sizeof(u32)); }
void *zext_allocLike(u32 block, u32 size) { return (void *)(block + size + sizeof(u32)); }
