/* A conversion that the 64-bit build's rewrite (port/tools/idorewrite.py --zext-pointers) must refuse: the division
   makes the host's 64-bit value differ from the N64's 32-bit one in its low 32 bits. With base (s32)0x80001000 the
   host gives 0xC0000802 and the N64 0x40000802. CMake's test zext_pointers_refused compiles it through the rewrite
   and expects the stop. */
typedef int s32;
typedef unsigned int u32;

void *zext_halfLike(s32 base) { return (void *)((base + sizeof(u32)) / 2); }
