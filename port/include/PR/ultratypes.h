/*
 * port: the host's replacement for the SDK's PR/ultratypes.h (conker/include/2.0L/PR/ultratypes.h).
 *
 * The SDK defines s32 and u32 as long, which is 64 bits on a 64-bit host. This file defines every
 * fixed-width type as the compiler's own type of that width: the types that <stdint.h> gives as
 * int8_t ... uint64_t. The port's build puts port/include first on the include path and also passes
 * this file with -include, so it comes before the SDK's copy in every translation unit. It uses the
 * SDK's include guard, so the SDK's copy is then skipped, even where an SDK header includes it as
 * "ultratypes.h" from its own directory. Everything else is the SDK's, unchanged: the names, size_t,
 * TRUE, FALSE and NULL. It adds one value of the port, PORT_HEAP_SHIFT (below).
 *
 * The game's build uses -nostdinc, so this file cannot include <stdint.h>. GCC and Clang predefine
 * __INT32_TYPE__ and the others, and their <stdint.h> defines int32_t from them, so the types are
 * the same. port/tests/test_overlay.c checks that.
 */
#ifndef _ULTRATYPES_H_
#define _ULTRATYPES_H_

#if defined(_LANGUAGE_C) || defined(_LANGUAGE_C_PLUS_PLUS)

typedef __UINT8_TYPE__ u8;
typedef __UINT16_TYPE__ u16;
typedef __UINT32_TYPE__ u32;
typedef __UINT64_TYPE__ u64;

typedef __INT8_TYPE__ s8;
typedef __INT16_TYPE__ s16;
typedef __INT32_TYPE__ s32;
typedef __INT64_TYPE__ s64;

typedef volatile u8 vu8;
typedef volatile u16 vu16;
typedef volatile u32 vu32;
typedef volatile u64 vu64;

typedef volatile s8 vs8;
typedef volatile s16 vs16;
typedef volatile s32 vs32;
typedef volatile s64 vs64;

typedef float f32;
typedef double f64;

#if !defined(_SIZE_T) && !defined(_SIZE_T_) && !defined(_SIZE_T_DEF)
#define _SIZE_T
#define _SIZE_T_DEF
typedef __SIZE_TYPE__ size_t;
#endif

/* The sizes that the game's structs and file formats assume. */
_Static_assert(sizeof(u8) == 1 && sizeof(s8) == 1, "8-bit types");
_Static_assert(sizeof(u16) == 2 && sizeof(s16) == 2, "16-bit types");
_Static_assert(sizeof(u32) == 4 && sizeof(s32) == 4, "32-bit types");
_Static_assert(sizeof(u64) == 8 && sizeof(s64) == 8, "64-bit types");
_Static_assert(sizeof(f32) == 4 && sizeof(f64) == 8, "float types");
_Static_assert(sizeof(int) == 4, "int is 32 bits, as on the N64");
/*
 * The first build is a 32-bit program (port/docs/adr/0005-32-bit-first.md): the game stores pointers
 * in 32-bit slots. The 64-bit build (CMake option PORT_64BIT) keeps the game's memory in the low
 * 4 GB, so a 32-bit slot still holds each address that the
 * game stores (port/docs/adr/0021-phase6-64bit-plan.md).
 */
/*
 * PORT_HEAP_SHIFT: the game structs of the 64-bit build hold 8-byte pointers, so the same live
 * heap blocks need more room than on the N64. heap_initMemoryLayout (memorylayout.c) moves the heap's end, the RDP
 * output buffer and the decompress area up by this many bytes, into the upper 4 MB of the port's map
 * (port/include/port/memory.h), which the port does not use otherwise. The 32-bit build keeps the N64's layout. Raise
 * the value, up to 0x40000, only with a measured need.
 */
#ifdef PORT_64BIT
_Static_assert(sizeof(void *) == 8, "PORT_64BIT is the 64-bit build (ADR 0005)");
#define PORT_HEAP_SHIFT 0x20000u
#else
_Static_assert(sizeof(void *) == 4 && sizeof(long) == 4, "the first build is 32-bit (ADR 0005)");
#define PORT_HEAP_SHIFT 0u
#endif

#endif /* _LANGUAGE_C */

#ifndef TRUE
#define TRUE 1
#endif

#ifndef FALSE
#define FALSE 0
#endif

#ifndef NULL
#define NULL 0
#endif

#endif /* _ULTRATYPES_H_ */
