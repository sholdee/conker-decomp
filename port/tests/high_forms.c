/* The forms of the high mode of port/tools/idorewrite.py (--high-pointers, rules R1 to R5 and R8 of the macOS
   layout), compiled as game code is: gnu89, no warnings, through the rewrite, with the definition table
   tests/high_forms_defs.json. tests/test_high_pointers.c defines the callees and checks the results. */
typedef int s32;
typedef short s16;
typedef unsigned int u32;

/* R1 */
void *gHighTable[3] = {(void *)0x80001234u, (void *)-1, 0};
void *high_fromS32(s32 a) { return (void *)a; }
void *high_fromS16(s16 a) { return (void *)a; }
void *high_fromU32(u32 a) { return (void *)a; }
void *high_rainLike(s32 base, s32 i) { return (void *)(base + i * sizeof(u32)); }

/* R2: a call through a declaration with no prototype. The definition takes a pointer. */
int high_takesPtr();
int high_callTakesPtr(s32 a) { return high_takesPtr(a); }

/* R2 and R5: a prototype that says s32 where the definition takes a pointer. */
int high_protoPtr(s32 a, s32 b);
int high_callProtoPtr(s32 a) { return high_protoPtr(a, 7); }

/* R2: an indirect call, through a type that says s32 where the callee takes a pointer. */
int high_callIndirect(int (*f)(s32, s32), s32 a, s32 b) { return f(a, b); }

/* R3: the pointer result of an indirect call. */
void *high_callResult(void *(*f)(void)) { return f(); }

/* R8: words in a variadic tail. textqueue.c keeps its text arguments in 32-bit words and forwards one to the
   formatter for %s, which reads it as a pointer. */
int high_format(const char *kind, ...);
int high_forwardWord(s32 word) { return high_format("s", word); }
int high_forwardInt(s32 word) { return high_format("d", word); }
int high_forwardWide(long long a, double b) { return high_format("Lf", a, b); }
