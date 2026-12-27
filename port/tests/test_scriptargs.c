/*
 * script_query and script_command (game/Script/TaskSet/taskset.c), as the game build compiles them, called with
 * known arguments. Each must pass the handler of its type the command (cmdWord & 0xFFF), arg and
 * the buffer [command, arg, the unnamed arguments], with gScriptCmdWordCount = count + 2 during the call. The
 * file's other symbols are defined here. Only the two functions under test are called.
 */
typedef int s32;

void abort(void);
int printf(const char *format, ...);

s32 script_query(s32 count, s32 cmdWord, s32 arg, ...);
s32 script_command(s32 count, s32 cmdWord, s32 arg, ...);

/* What taskset.c needs, besides the two functions. */
s32 gScriptCmdWordCount;
s32 (*gScriptQueryHandlers[16])(s32, s32, s32 *);
s32 (*gScriptCommandHandlers[16])(s32, s32, s32 *);
char gCheckpointLevel[64], gCurrentSaveSlot[64], gDebugStatusCode[64], gIsMultiplayer[64], gNextLevel[64];
char gPendingCutscene[64], gScriptSavedSp[64], level[64];
void allocate_memory(void) { abort(); }
void heap_free(void) { abort(); }
void math_random(void) { abort(); }
void rom_loadPath(void) { abort(); }
void save_requestWriteSlot(void) { abort(); }
void script_areTaskDepsDone(void) { abort(); }
void script_clearPoseCommands(void) { abort(); }
void script_runTask(void) { abort(); }
void script_updatePoseCommands(void) { abort(); }
void bcopy(const void *src, void *dst, unsigned long n) {
    while (n-- != 0) {
        ((char *)dst)[n] = ((const char *)src)[n];
    }
}
void bzero(void *dst, unsigned long n) {
    while (n-- != 0) {
        ((char *)dst)[n] = 0;
    }
}

static s32 gGotHandler, gGotCmd, gGotArg, gGotWords, gGotBuffer[8];
static int gFailures;

static s32 record(s32 which, s32 cmd, s32 arg, s32 *buffer) {
    s32 i;
    gGotHandler = which;
    gGotCmd = cmd;
    gGotArg = arg;
    gGotWords = gScriptCmdWordCount;
    for (i = 0; i < gScriptCmdWordCount && i < 8; i++) {
        gGotBuffer[i] = buffer[i];
    }
    return 100 + which;
}
static s32 query1(s32 c, s32 a, s32 *b) { return record(1, c, a, b); }
static s32 query3(s32 c, s32 a, s32 *b) { return record(3, c, a, b); }
static s32 command5(s32 c, s32 a, s32 *b) { return record(105, c, a, b); }

static void expect(const char *what, s32 got, s32 want) {
    if (got != want) {
        printf("FAIL: %s: %d, want %d\n", what, got, want);
        gFailures++;
    }
}

static void expectCall(const char *what, s32 result, s32 handler, s32 cmd, s32 arg, s32 words, const s32 *buffer) {
    s32 i;
    expect(what, result, 100 + handler);
    expect(what, gGotHandler, handler);
    expect(what, gGotCmd, cmd);
    expect(what, gGotArg, arg);
    expect(what, gGotWords, words);
    for (i = 0; i < words; i++) {
        expect(what, gGotBuffer[i], buffer[i]);
    }
}

int main(void) {
    static const s32 b1[] = { 0x93, 6 }, b2[] = { 0x04D, -7, 11, 12 }, b3[] = { 0x123, 0x55, 1, 2, 3 };

    gScriptQueryHandlers[1] = query1;
    gScriptQueryHandlers[3] = query3;
    gScriptCommandHandlers[5] = command5;
    gScriptCmdWordCount = 9;
    /* type = (cmdWord >> 12) - 1 */
    expectCall("query, no unnamed", script_query(0, 0x2093, 6), 1, 0x93, 6, 2, b1);
    expect("query restores the word count", gScriptCmdWordCount, 9);
    expectCall("query, two unnamed", script_query(2, 0x404D, -7, 11, 12), 3, 0x04D, -7, 4, b2);
    expectCall("command, three unnamed", script_command(3, 0x6123, 0x55, 1, 2, 3), 105, 0x123, 0x55, 5, b3);
    expect("command restores the word count", gScriptCmdWordCount, 9);
    if (gFailures == 0) {
        printf("scriptargs: script_query and script_command pass their arguments\n");
    }
    return gFailures != 0;
}
