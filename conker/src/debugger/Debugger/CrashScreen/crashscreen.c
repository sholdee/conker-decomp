#include <ultra64.h>

#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/debugger.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/music.h"
#include "conker/rom.h"
#include "conker/script.h"
#include "conker/sched.h"
#include "conker/sound.h"
#include "conker/zone.h"
#include "version.h"

/* Extra bits debugger_run ORs into the held-button mask for the analog stick. */
#define STICK_LEFT  0x10000
#define STICK_RIGHT 0x20000
#define STICK_UP    0x40000
#define STICK_DOWN  0x80000

/* Entries of the main menu before its last one (continue or retry) */
#if VERSION >= VERSION_US
#define DEBUGGER_MENU_ENTRIES 2
#else
#define DEBUGGER_MENU_ENTRIES 13
#endif

/* Pages of the registers screen (debugger_drawRegisters) */
#if VERSION >= VERSION_US
#define DEBUGGER_REG_PAGES 3
#else
#define DEBUGGER_REG_PAGES 6
#endif

/* Result bits of a screen's input handler (see debugger_run's loops). */
#define DEBUGGER_REDRAW 1 /* draw the current screen again */
#define DEBUGGER_CLEAR  2 /* clear the framebuffer before drawing */
#define DEBUGGER_EXIT   4 /* leave the debugger */

/* Screens (gDebuggerScreen) indexing the draw (gDebuggerDrawFuncs) and input (gDebuggerInputFuncs) tables. */
#define SCREEN_PRESS_BUTTON 0
#define SCREEN_MAIN_MENU    1
#define SCREEN_REGISTERS    2
#if VERSION >= VERSION_US
#define SCREEN_STACK        3
#else
/* debug's other screens, by their names in its main menu */
#define SCREEN_MEMORY       3
#define SCREEN_STRUCTS      4
#define SCREEN_MOVEOBJ      5
#define SCREEN_MUSIC        6
#define SCREEN_SOUNDS       7
#define SCREEN_ZONES        8
#define SCREEN_OBJECTS      9
#define SCREEN_CAMERAS      10
#define SCREEN_STACK        11
#define SCREEN_MEMMAP       12
#define SCREEN_SOAKTEST     13
#define SCREEN_TASKS        14
#endif

/* Two-character register name, a space and a terminator, filled in from gDebuggerCpuRegTable. */
typedef struct {
    char text[4];
} DebuggerLabel;

/* libultra's __OSViContext; only framep is used here. */
typedef struct {
    u16 state;
    u16 retraceCount;
    void *framep;
} DebuggerViContext;
/* matching: a libultra internal (PR/viint.h is not on the game's include path); the debugger's own view of it */
extern DebuggerViContext *__osViCurr;

typedef struct DebuggerDecimalPowers {
    s32 power[10];
} DebuggerDecimalPowers;

/* .data, linked at 0x160036F0..0x16003C70 in definition order (with the local initializers of
 * debugger_drawCpuRegisters and debugger_printValue). The debugger has no .bss: its variables are all initialized. */
static OSContPad gDebuggerPads[4] = { 0 }; /* read by debugger_contGetReadData */

/* Lockup reasons, then the error names of a main code lockup: debug's main menu names the status code
 * (US does not reference them) */
static char *gDebuggerLockupReasons[] = {
    "Non",
    "UPDATE_CHARS",
    "DRAW_CHARS",
    "UPDATE_DBOBJ",
    "DRAW_DBOBJ",
    "TASK",
    "Task Exec",
    "Effects",
    "Update_frontend",
    "Draw_frontend",
    "Main-UpdateOncePerView",
    "Gfx-lockup",
    "Maincode-lockup",
    "Deliberate Lockup (Tm)",
    "Scheduler",
    "Audio timer",
    "SCHEDULER_CPU_LOCKUP",
    "NOT_ENOUGH_CUTSCENE_BITS",
    "DODOWNLOAD_DATA_BIGGER_THAN_MEMORY_BUFFER",
    "DODOWNLOAD_COMPRESSED_DATA_BIGGER_THAN_MEMORY_BUFFER",
    "DODOWNLOAD_SIZE_MISMATCH",
    "ZERO_SIZE_LEVEL_INFO_DOWNLOAD",
    "DB_OBJECT_INIT_NOT_ENOUGH_SPACE",
    "NOT_ENOUGH_MEMORY_FOR_VISIBLE_TRI",
    "MOVE_THINGY_ON_OBJECT",
    "OUT_OF_MEMORY_DOWNLOADING_CHARACTER_TO_HEAP",
    "OUT_OF_MEMORY_DOWNLOADING_ANIMATION_TABLES",
    "OUT_OF_MEMORY_DOWNLOADING_CHARACTER_INFO_TABLES",
    "LIGHTING_HARDWARE_TOO_MANY_LIGHTS",
    "LIGHTING_HARDWARE_WRONG_NUMBER_OF_LIGHTS",
    "TOO_MANY_CHARACTERS_TO_DECOMPRESS",
    "LAST_DISPLAY_LIST_NOT_FREED",
    "HEAP_RAN_OUT_OF_MEMORY",
    "HEAP_BLOCK_ERROR",
    "HEAP_SIZE_WRONG",
    "HEAP_ERROR",
    "INVALID_TEXTURE_NUMBER",
    "TASK_OUT_OF_GLIST",
    "TASK_OUT_OF_SAFETY_BUFFER_GLIST",
    "TASK_TOO_MANY_COMMANDS_FOR_GLIST_SAFETY_BUFFER",
    "DB_HITPOLY_INIT INC MAX TRI SPACE",
    "DB_HITPOLY_INIT INC MAX TREE SPACE",
    "HITS.C OUT OF RANGE APD",
    "HEAP_LOW_PRI_TOO_MUCH",
    "SC STACK OVERFLOW",
    "WETCHARACTER MATRIX INDEX ORA",
    "CHARACTERNODE MATRIX INDEX ORA",
    "CHARACTER FIRE CONKER MATRIX",
#if VERSION != VERSION_DEBUG /* debug's list ends here */
    "ABI LIST ERROR (see Mike)",
    "AUDIO CACHE DMA NOT DONE (Mike)",
    "AUDIO CACHE DMA START FAILED (Mike)",
    "EFFECTS STACK OVERFLOW (Andy)",
    "EFFECTS STACK UNDERFLOW (Andy)",
    "AUDIO STACK OVERFLOW (Mike)",
    "MALLOC FREE MISMATCH",
    "CHAREFFECT CORRUPTION",
    "GFX LIST CHECK (Andy)",
#endif
    NULL,
};

/* Register page 0: each entry is a two-character name and the u32 index of the register's (u64)
 * slot in the OSThread; a zero name ends the table. */
static u8 gDebuggerCpuRegTable[] = {
    'v', '0', 10, 'v', '1', 12, 'a', '0', 14, 'a', '1', 16, 'a', '2', 18, 'a', '3', 20,
    't', '0', 22, 't', '1', 24, 't', '2', 26, 't', '3', 28, 't', '4', 30, 't', '5', 32,
    't', '6', 34, 't', '7', 36, 't', '8', 54, 't', '9', 56, 's', '0', 38, 's', '1', 40,
    's', '2', 42, 's', '3', 44, 's', '4', 46, 's', '5', 48, 's', '6', 50, 's', '7', 52,
    's', '8', 62, 's', 'p', 60, 'g', 'p', 58, 'r', 'a', 64, 0,
};

/* Exception names, by the ExcCode field of the cause register */
static char *gDebuggerExceptionNames[16] = {
    "Interupt",
    "TLB Modification",
    "TLB Refill (l/i)",
    "TLB Refill (s)",
    "Addr Error (l/i)",
    "Addr Error (s)",
    "Bus Error (i)",
    "Bus Error (data)",
    "Syscall",
    "Brk Point",
    "Reserved Inst",
    "Cpr     unusable",
    "Arithmetic ovflo",
    "Trap",
    "---",
    "Floating point",
};

static u8 gDebuggerFbIndex = 0; /* framebuffer index (gFramebuffers) to draw into */
static u16 gDebuggerTextColor = 0xFFFF; /* text colour (RGBA5551) */
static s32 gDebuggerButtonsPressed = 0; /* buttons newly pressed */
static s32 gDebuggerButtonsHeld = 0; /* buttons held now (with the STICK_* bits) */
static s32 gDebuggerButtonsPrev = 0; /* buttons held on the previous poll */
static OSThread *gDebuggerThread = NULL; /* faulted thread */
s32 gDebuggerFirstRow = 0; /* first text row that may be drawn */
static u8 gDebuggerIsLockup = 0; /* the fault is a deliberate lockup */
static s32 gDebuggerFbWidth = 292; /* framebuffer width in pixels */

/* COP0 TLB snapshot taken by debugger_readTlb: EntryLo0, EntryLo1, EntryHi and PageMask of each entry. */
u32 gTlbEntryLo0[32] = { 0 };
u32 gTlbEntryLo1[32] = { 0 };
u32 gTlbEntryHi[32] = { 0 };
#if VERSION == VERSION_DEBUG /* debug's debugger_readTlb does not read PageMask */
static u32 D_debug_1600AB78[16] = { 0 }; /* not referenced */

/* debug's other screens (defined below), by their names in its main menu */
void func_debug_16000DB0(void); /* MEMORY */
s32 func_debug_160010D0(void);
void func_debug_16001208(void); /* STRUCTS */
s32 func_debug_1600129C(void);
void func_debug_16001510(void); /* MOVEOBJ */
s32 func_debug_16001624(void);
void func_debug_16001728(void); /* MUSIC */
s32 func_debug_16001834(void);
void func_debug_1600193C(void); /* SOUND EMITTERS */
s32 func_debug_16001A40(void);
void func_debug_16001B48(void); /* ZONES */
s32 func_debug_16001C54(void);
void func_debug_16001D5C(void); /* OBJECTS */
s32 func_debug_16001E60(void);
void func_debug_16001F68(void); /* CAMERAS */
s32 func_debug_16002078(void);
void func_debug_16002504(void); /* MEMMAP */
s32 func_debug_16002524(void);
void func_debug_16002554(void); /* SOAKTEST */
s32 func_debug_160025C0(void);
void func_debug_160025F0(void); /* TASK WS */
s32 func_debug_16002734(void);

static u8 gDebuggerScreen = SCREEN_PRESS_BUTTON; /* current screen */
static void (*gDebuggerDrawFuncs[15])(void) = {
    debugger_drawPrompt,   debugger_drawMainMenu, debugger_drawRegisters, func_debug_16000DB0, func_debug_16001208,
    func_debug_16001510,   func_debug_16001728,   func_debug_1600193C,    func_debug_16001B48, func_debug_16001D5C,
    func_debug_16001F68,   debugger_drawStack,    func_debug_16002504,    func_debug_16002554, func_debug_160025F0,
};
static s32 (*gDebuggerInputFuncs[15])(void) = {
    debugger_inputPrompt,  debugger_inputMainMenu, debugger_inputRegisters, func_debug_160010D0, func_debug_1600129C,
    func_debug_16001624,   func_debug_16001834,    func_debug_16001A40,     func_debug_16001C54, func_debug_16001E60,
    func_debug_16002078,   debugger_inputStack,    func_debug_16002524,     func_debug_160025C0, func_debug_16002734,
};
#else
u32 gTlbPageMask[32] = { 0 };
static u32 D_16003AAC[17] = { 0 }; /* not referenced */

static s32 gDebuggerCanResume = 1; /* the faulted thread can be resumed */
static u8 gDebuggerScreen = SCREEN_PRESS_BUTTON; /* current screen */
static void (*gDebuggerDrawFuncs[4])(void) = { debugger_drawPrompt, debugger_drawMainMenu, debugger_drawRegisters, debugger_drawStack };
static s32 (*gDebuggerInputFuncs[4])(void) = { debugger_inputPrompt, debugger_inputMainMenu, debugger_inputRegisters, debugger_inputStack };
static u32 D_16003B18 = 0x80500000; /* not referenced */
#endif
static s8 gDebuggerMenuSelection = 0; /* selected main menu entry */

/* SCREEN_PRESS_BUTTON: draw "PRESS BUTTON". */
void debugger_drawPrompt(void) {
    debugger_printText(278, "PRESS BUTTON");
}

#if VERSION == VERSION_DEBUG
static char *gDebuggerMenuEntries[13] = {
    "REGISTERS", "MEMORY", "STRUCTS", "MOVEOBJ", "MUSIC", "SOUND EMITTERS", "ZONES",
    "OBJECTS",   "CAMERAS", "STACK",  "MEMMAP",  "SOAKTEST", "TASK WS",
};
#else
static char *gDebuggerMenuEntries[2] = { "REGISTERS", "STACK" };
#endif
static s8 gDebuggerRegPage = 0; /* register page */
#if VERSION <= VERSION_DEBUG
static s8 D_debug_1600AC70 = 0; /* the first TLB entry that debug's TLB page shows */
#endif
#if VERSION != VERSION_DEBUG
static s32 D_16003B2C = 0; /* not referenced */
#endif

/* SCREEN_PRESS_BUTTON input: A or B opens the main menu. */
s32 debugger_inputPrompt(void) {
    if (gDebuggerButtonsPressed & (A_BUTTON | B_BUTTON)) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        return DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return 0;
}

/* SCREEN_MAIN_MENU: draw the menu with the selected entry (gDebuggerMenuSelection) in red, then the build info.
 * Debug also names the status code that the game posted (gDebugStatusCode). */
void debugger_drawMainMenu(void) {
    s32 i;
    s32 position;
#if VERSION == VERSION_DEBUG
    u32 trace;
    char **reason;
#endif

    debugger_setTextColor(255, 255, 255);
#if VERSION == VERSION_DEBUG
    debugger_printText(76, "MAIN MENU");
    position = 140;
#else
    debugger_printText(44, "MAIN MENU");
    position = 108;
#endif
    for (i = 0; i < DEBUGGER_MENU_ENTRIES; i++) {
        if (gDebuggerMenuSelection == i) {
            debugger_setTextColor(255, 0, 0);
        } else {
            debugger_setTextColor(255, 255, 255);
        }
        debugger_printText(position, gDebuggerMenuEntries[i]);
        position += 32;
    }
    if (gDebuggerMenuSelection == DEBUGGER_MENU_ENTRIES) {
        debugger_setTextColor(255, 0, 0);
    } else {
#if VERSION == VERSION_DEBUG
        typedef s32 padA; // matching: a scope with a declaration (-g3) keeps as1 from moving the last argument of the call above
#endif
        debugger_setTextColor(255, 255, 255);
    }
#if VERSION == VERSION_DEBUG
    if ((gDebuggerThread->context.cause == EXC_SYSCALL) && (gDebuggerIsLockup == 0)) {
        debugger_printText(position, "CONTINUE");
    } else {
        debugger_printText(position, "HOSTDEBUG");
    }
#else
    if (gDebuggerCanResume != 0) {
        if ((gDebuggerThread->context.cause == EXC_SYSCALL) && (gDebuggerIsLockup == 0)) {
            debugger_printText(position, "CONTINUE");
        } else if (gDebuggerCanResume != 0) {
            debugger_printText(position, "HOSTDEBUG");
        }
    } else {
        debugger_printText(position, "RETRY CODE");
    }
#endif
    debugger_setTextColor(255, 255, 255);
    debugger_printText(611, "Version");
#if VERSION == VERSION_EU
    debugger_printValue(619, PRINT_DEC, 19);
#elif VERSION == VERSION_DEBUG
    debugger_printValue(619, PRINT_DEC, 133);
#else
    debugger_printValue(619, PRINT_DEC, 163);
#endif
    debugger_printText(643, "Built");
#if VERSION == VERSION_EU
    debugger_printText(651, "Jan 31 2001");
    debugger_printText(663, "13:29:42");
#elif VERSION == VERSION_DEBUG
    debugger_printText(651, "Oct 25 2000");
    debugger_printText(663, "22:45:59");
#else
    debugger_printText(651, "Dec 19 2000");
    debugger_printText(663, "09:57:42");
#endif
#if VERSION == VERSION_DEBUG
    /* The status code's top byte is a lockup reason. In a main code lockup (12), the low 24 bits from 50 to 81
     * are an error: gDebuggerLockupReasons names it after the 16 reasons (50 - 16 is 34). */
    trace = ((u32)gDebugStatusCode >> 24) & 0xFF;
    if (trace < 16) {
        debugger_setTextColor(0, 255, 0);
        debugger_printText(707, "RDBUG_TRACE:");
        debugger_setTextColor(255, 0, 0);
        debugger_printText(739, "NAME:");
        debugger_printText(771, "VAL:");
        debugger_setTextColor(255, 255, 255);
        reason = &gDebuggerLockupReasons[trace];
        debugger_printText(746, *reason);
        if ((trace == 12) && (((u32)gDebugStatusCode & 0xFFFFFF) >= 50) &&
            (((u32)gDebugStatusCode & 0xFFFFFF) < 82)) {
            // matching: the range test is unsigned (sltiu); the value goes to the call as signed
            debugger_printValue(778, PRINT_DEC, (s32)((u32)gDebugStatusCode & 0xFFFFFF));
            debugger_printText(800, gDebuggerLockupReasons[((u32)gDebugStatusCode & 0xFFFFFF) - 34]);
        } else {
            debugger_printValue(778, PRINT_DEC, (u32)gDebugStatusCode & 0xFFFFFF);
        }
    }
#endif
}

/* SCREEN_MAIN_MENU input: stick up/down moves the selection, A picks it. */
s32 debugger_inputMainMenu(void) {
    s32 result = 0;

    if (gDebuggerButtonsPressed & STICK_UP) {
        gDebuggerMenuSelection--;
        result = DEBUGGER_REDRAW;
    }
    if (gDebuggerButtonsPressed & STICK_DOWN) {
        gDebuggerMenuSelection++;
        result = DEBUGGER_REDRAW;
    }
    if (gDebuggerMenuSelection >= DEBUGGER_MENU_ENTRIES + 1) {
        gDebuggerMenuSelection = 0;
    }
    if (gDebuggerMenuSelection < 0) {
        gDebuggerMenuSelection = DEBUGGER_MENU_ENTRIES;
    }
    if (gDebuggerButtonsPressed & A_BUTTON) {
        switch (gDebuggerMenuSelection) {
#if VERSION >= VERSION_US
            case 0:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_REGISTERS;
                break;
            case 1:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_STACK;
                break;
            case 2:
                result = DEBUGGER_EXIT;
                break;
#else
            case 0:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_REGISTERS;
                break;
            case 1:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_MEMORY;
                break;
            case 2:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_STRUCTS;
                break;
            case 3:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_MOVEOBJ;
                break;
            case 4:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_MUSIC;
                break;
            case 5:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_SOUNDS;
                break;
            case 6:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_ZONES;
                break;
            case 7:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_OBJECTS;
                break;
            case 8:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_CAMERAS;
                break;
            case 9:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_STACK;
                break;
            case 10:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_MEMMAP;
                break;
            case 11:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_SOAKTEST;
                break;
            case 12:
                result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
                gDebuggerScreen = SCREEN_TASKS;
                break;
            case 13:
                result = DEBUGGER_EXIT;
                break;
#endif
        }
    }
    return result;
}

#if VERSION >= VERSION_US
void func_16000304(void) {
}

void func_1600030C(void) {
}
#endif

#if VERSION == VERSION_DEBUG
/* The histories that debug's registers screen shows. The page-fault handler (init/Boot/Paging/pagesetup_debug.s)
 * keeps two rings of 16 words with a cursor each: the pages it loaded and the pc of each fault (bit 0: the page was
 * loaded). The exception handler (init/Boot/Exception/exceptasm_debug.s) keeps a ring of 16 interrupt records. */
extern u32 D_debug_8001A3C8[16]; /* loaded pages */
extern u32 D_debug_8001A408[16]; /* faulted pcs */
extern u32 *D_debug_8001A448;    /* cursor of the loaded pages */
extern u32 *D_debug_8001A44C;    /* cursor of the faulted pcs */
typedef struct {
    u32 cause;
    u32 epc;
} InterruptRecord;
extern InterruptRecord D_debug_8000BFB0[16];
extern InterruptRecord *D_debug_8000C030; /* cursor */
#endif

/* SCREEN_REGISTERS: page 0 shows the CPU registers, pages 1 and 2 the FPU registers. Debug has three more pages:
 * the page-fault history, 16 TLB entries and the interrupt history. */
void debugger_drawRegisters(void) {
    switch (gDebuggerRegPage) {
        case 0:
            debugger_drawCpuStatus(gDebuggerThread);
            debugger_drawCpuRegisters(gDebuggerThread);
            break;
        case 1:
        case 2:
            debugger_drawFpuRegisters(gDebuggerThread);
            break;
#if VERSION == VERSION_DEBUG
        case 3: {
            u32 *loaded = D_debug_8001A448;
            u32 *faulted = D_debug_8001A44C;
            u32 addr;
            s32 i;

            debugger_setTextColor(0, 255, 0);
            debugger_printText(2, "VIRTUAL MEMORY INFO");
            debugger_setTextColor(255, 255, 255);
            debugger_printText(68, "faulted pc");
            debugger_printText(85, "page loaded");
            for (i = 0; i < 16; i++) {
                faulted--;
                if ((u32)faulted < (u32)D_debug_8001A408) {
                    faulted = &D_debug_8001A408[15];
                }
                addr = *faulted;
                if (addr & 1) {
                    addr &= ~1;
                    debugger_printText(140 + i * 32, " L");
                } else {
                    debugger_printText(140 + i * 32, "  ");
                }
                debugger_printValue(132 + i * 32, PRINT_HEX, addr);
            }
            for (i = 0; i < 16; i++) {
                loaded--;
                if ((u32)loaded < (u32)D_debug_8001A3C8) {
                    loaded = &D_debug_8001A3C8[15];
                }
                debugger_printValue(149 + i * 32, PRINT_HEX, *loaded);
            }
            break;
        }
        case 4: {
            s32 i;
            u32 lo;

            debugger_setTextColor(0, 255, 0);
            debugger_printText(34, "TLB INFO");
            debugger_setTextColor(255, 255, 255);
            for (i = 0; i < 16; i++) {
                debugger_printText(224 + i * 32, "   ");
                debugger_printValue(224 + i * 32, PRINT_DEC, D_debug_1600AC70 + i);
                debugger_printValue(228 + i * 32, PRINT_HEX, gTlbEntryHi[D_debug_1600AC70 + i] & 0xFFFFF000);
                lo = gTlbEntryLo0[D_debug_1600AC70 + i];
                debugger_printValue(237 + i * 32, PRINT_HEX, ((lo << 6) & 0xFFFFF000) | 0x80000000 | (lo & 0x3F));
                lo = gTlbEntryLo1[D_debug_1600AC70 + i];
                debugger_printValue(246 + i * 32, PRINT_HEX, ((lo << 6) & 0xFFFFF000) | 0x80000000 | (lo & 0x3F));
            }
            break;
        }
        case 5: {
            InterruptRecord *entry = D_debug_8000C030;
            s32 i;
            u32 cause;
            u32 exception;
            char *name;

            debugger_setTextColor(0, 255, 0);
            debugger_printText(34, "INTERUPT HISTORY");
            debugger_setTextColor(255, 255, 255);
            debugger_printText(73, "cause");
            debugger_printText(64, "epc");
            for (i = 0; i < 16; i++) {
                entry--;
                if ((u32)entry < (u32)D_debug_8000BFB0) {
                    entry = &D_debug_8000BFB0[15];
                }
                debugger_printValue(128 + i * 32, PRINT_HEX, entry->epc);
                debugger_printValue(137 + i * 32, PRINT_HEX, entry->cause);
                cause = entry->cause;
                exception = (cause >> 2) & 0xF;
                name = gDebuggerExceptionNames[exception];
                debugger_printText(146 + i * 32, name);
                if (exception == 11) {
                    debugger_printValue(150 + i * 32, PRINT_DEC, (cause >> 28) & 3);
                }
                // matching: an empty test with three reads of entry (compiled-out code, most likely) makes entry the
                // first saved register of the loop
                if ((entry->epc == 0) && (entry->cause == 0) && (entry == D_debug_8000C030)) {
                }
            }
            break;
        }
#endif
    }
}

/* SCREEN_REGISTERS input: C buttons flip through the pages, B returns to the main menu. */
s32 debugger_inputRegisters(void) {
    s32 result = 0;

    if (gDebuggerButtonsPressed & (R_CBUTTONS | D_CBUTTONS)) {
        gDebuggerRegPage++;
        if (gDebuggerRegPage >= DEBUGGER_REG_PAGES) {
            gDebuggerRegPage = 0;
        }
        return DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & (L_CBUTTONS | U_CBUTTONS)) {
        gDebuggerRegPage--;
        if (gDebuggerRegPage < 0) {
            gDebuggerRegPage = DEBUGGER_REG_PAGES - 1;
        }
        return DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
#if VERSION <= VERSION_DEBUG
    /* up and down scroll debug's TLB page */
    if (gDebuggerRegPage == 4) {
        if (gDebuggerButtonsPressed & U_JPAD) {
            D_debug_1600AC70--;
            result = DEBUGGER_REDRAW;
        } else if (gDebuggerButtonsPressed & D_JPAD) {
            D_debug_1600AC70++;
            result = DEBUGGER_REDRAW;
        }
        if (D_debug_1600AC70 < 0) {
            D_debug_1600AC70 = 0;
            result = 0;
        }
        if (D_debug_1600AC70 > 16) {
            D_debug_1600AC70 = 16;
            result = 0;
        }
    }
#endif
    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

/* Register page 0, top half: pc, cause (with its exception name), sr, badvaddr and thread id. */
void debugger_drawCpuStatus(OSThread *faulted) {
    u32 cause;
    u32 exception;
    OSThread *thread = faulted; // matching: the extra local keeps IDO's stack-slot layout

    debugger_setTextColor(255, 255, 255);
    debugger_printText(35, "Pc");
    debugger_printValue(43, PRINT_HEX, thread->context.pc);
    debugger_printText(67, "Cause");
    debugger_printValue(75, PRINT_HEX, thread->context.cause);
    debugger_setTextColor(128, 128, 255);
    cause = thread->context.cause;
    exception = (cause >> 2) & 0xF;

    debugger_printText(107, gDebuggerExceptionNames[exception]); // exception name
    if (exception == 11) { // coprocessor unusable: show which one
        debugger_printValue(111, PRINT_DEC, (cause >> 28) & 3);
    }
    debugger_setTextColor(255, 255, 255);
    debugger_printText(131, "Sr");
    debugger_printValue(139, PRINT_HEX, thread->context.sr);
    debugger_printText(163, "Badvadr");
    debugger_printValue(171, PRINT_HEX, thread->context.badvaddr);
    debugger_printText(195, "Thread");
    debugger_printValue(203, PRINT_DEC, thread->id);
    if (gDebuggerIsLockup != 0) {
        debugger_printText(52, "Lockup_Now");
    }
}

/* FPCSR cause names, from bit 12 up */
static char *gFpuExceptionNames[6] = { "Inexact op", "Underflow", "Overflow", "Div by 0", "Invalid op", "Unimplemented op" };

/* Register pages 1 and 2: the FPCSR with its raised exception causes, then 16 FPU registers. */
void debugger_drawFpuRegisters(OSThread *thread) {
    s32 position;
    s32 i;
    s32 word;
    u32 bits;
    u32 page = 0;
    u32 *words = (u32 *)thread;

    bits = thread->context.fpcsr;
    debugger_printText(3, "Fpcsr:");
    debugger_printValue(10, PRINT_HEX, bits);
    bits >>= 12; // cause bits: inexact, underflow, overflow, div by zero, invalid, unimplemented
    position = 44;
    for (i = 0; i < 6; i++, bits >>= 1) {
        if (bits & 1) {
            debugger_printText(position, gFpuExceptionNames[i]);
            position += 32;
        }
    }
    i = 0;
    position = 195;
    if (gDebuggerRegPage == 1) {
        word = 0x4C; // context.fp0
    } else {
        word = 0x6C; // 16 registers past context.fp0, i.e. past the end of the OSThread
        page = 16;
    }
    do {
        debugger_printText(position, "fp");
        debugger_printValue(position + 2, PRINT_DEC, i + page);
        debugger_printValue(position + 5, PRINT_FLOAT, words[word + 1]); // f_even, the register's low word
        word += 2;
        position += 32;
        i++;
    } while (i < 16);
}

/*
 * Register page 0, bottom half: each gDebuggerCpuRegTable entry is a two-character name followed by
 * the u32 index of the register's (u64) slot in the OSThread; a zero name ends the table.
 */
void debugger_drawCpuRegisters(OSThread *thread) {
    DebuggerLabel label = { { 0, 0, ' ', '\0' } };
    s32 position = 291;
    u8 *entry = gDebuggerCpuRegTable;
    s32 index;

    debugger_setTextColor(192, 192, 255);
    do {
        label.text[0] = entry[0];
        label.text[1] = entry[1];
        debugger_printText(position, label.text);
        position += 3;
        index = entry[2];
        debugger_printValue(position, PRINT_HEX, ((u32 *)thread)[index + 1]); // low word
        position += 13;
        entry += 3;
    } while (entry[0] != 0);
}

#if VERSION == VERSION_DEBUG
/* Debug's MEMORY screen: an address, the hex digit that up and down change, and the view mode */
static u8 *D_debug_1600AC90 = (u8 *)0x80000000;
static s8 D_debug_1600AC94 = 0;
static s8 D_debug_1600AC98 = 0;

/* Debug's MEMORY screen: 22 words from the address. A word of the game code (0x15000000 up) is read through its
 * page slot, when the page is loaded and does not lie in the debugger's copy. */
void func_debug_16000DB0(void) {
    u32 address = (u32)D_debug_1600AC90;
    s32 i;
    s32 pos;
    s32 page;
    u32 physical;
    u32 debuggerCopy;
    u32 debuggerEnd;
    u32 codeOffset;
    s32 *slot;
    u32 pageOffset;

    debugger_setTextColor(0, 0, 255);
    debugger_printText(65, "         ");
    debugger_printText(72 - D_debug_1600AC94, "*");
    debugger_setTextColor(255, 0, 0);
    debuggerCopy = (gPagePool & 0xFFFF0000) + 0x80001000;
    for (pos = 97, i = 0; i < 22; i++, pos += 32, address += 4) {
        debugger_printValue(pos, PRINT_HEX, address);
        debugger_printText(pos + 8, ":");
        if ((address >= 0x80000000 && address <= 0x80800000) || (address >= 0x10000000 && address <= 0x10400000)
            || (address >= 0x16000000 && address <= 0x16010000)) {
            if (D_debug_1600AC98 == 0) {
                debugger_printValue(pos + 12, PRINT_HEX, *(u32 *)address);
                debugger_printText(pos + 22, "             ");
                debugger_printValue(pos + 22, PRINT_DEC, *(u32 *)address);
            } else {
                debugger_printText(pos + 12, "                     ");
                debugger_printValue(pos + 12, PRINT_FLOAT, *(u32 *)address);
            }
        } else if (address >= 0x15000000 && address <= 0x15400000) {
            codeOffset = address - 0x15000000;
            page = codeOffset >> 12;
            if (page >= 0 && page < 0x214) {
                debugger_printText(pos + 12, "                    ");
                slot = &gPageSlots[page * 2];
                physical = *slot;
                if (physical == 0) {
                    debugger_printText(pos + 12, "   page not loaded   ");
                } else {
                    pageOffset = address & 0xFFF;
                    physical |= 0x80000000;
                    physical += pageOffset;
                    debuggerEnd = debuggerCopy + (D_1A33F0 - &debugger_us_ROM_START);
                    if (physical >= debuggerCopy && physical <= debuggerEnd) {
                        debugger_printText(pos + 12, "   page corrupted  ");
                    } else if (physical > 0x80000000 && physical < 0x807F0000) {
                        debugger_printValue(pos + 12, PRINT_HEX, physical);
                        debugger_printText(pos + 22, "             ");
                        debugger_printValue(pos + 22, PRINT_HEX, *(u32 *)physical);
                    }
                }
            } else {
                debugger_printText(pos + 12, "                     ");
            }
        } else {
            debugger_printText(pos + 12, "                     ");
        }
        debugger_setTextColor(255, 255, 255);
    }
}

s32 func_debug_160010D0(void) {
    s32 result = 0;
    s32 step;

    if (D_debug_1600AC94 == 0) {
        step = 4;
    } else {
        step = 1 << (D_debug_1600AC94 * 4);
    }
    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600AC90 -= step;
        result = DEBUGGER_REDRAW;
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600AC90 += step;
        result = DEBUGGER_REDRAW;
    }
    if (gDebuggerButtonsPressed & (L_JPAD | R_JPAD)) {
        D_debug_1600AC98 = 1 - D_debug_1600AC98;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600AC94--;
        result = DEBUGGER_REDRAW;
        if (D_debug_1600AC94 < 0) {
            D_debug_1600AC94 = 0;
        }
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600AC94++;
        result = DEBUGGER_REDRAW;
        if (D_debug_1600AC94 >= 8) {
            D_debug_1600AC94 = 7;
        }
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

/* Debug's STRUCTS screen: the struct type, the rows scrolled, the hex digit edited and the address */
static s8 D_debug_1600AC9C = 0;
static s8 D_debug_1600ACA0 = 0;
static s8 D_debug_1600ACA4 = 0;
static u8 *D_debug_1600ACA8 = (u8 *)0x80000000;

void func_debug_16001208(void) {
    s32 y;

    debugger_setTextColor(0, 0, 0xFF);
    debugger_printText(1, "         ");
    debugger_printText(8 - D_debug_1600ACA4, "*");
    debugger_printValue(33, PRINT_HEX, (u32)D_debug_1600ACA8);
    y = 97 - D_debug_1600ACA0 * 32;
    func_debug_16003620(D_debug_1600ACA8, D_debug_1600AC9C, y, TRUE);
}

/* The stick scrolls, left and right C pick the hex digit that up and down C change in the address, up and down
 * on the pad step by the size of the struct, left and right on the pad change its type. */
s32 func_debug_1600129C(void) {
    s32 result = 0;
    u8 *old = D_debug_1600ACA8;
    s32 step;

    if (D_debug_1600ACA4 == 0) {
        step = 4;
    } else {
        step = 1 << (D_debug_1600ACA4 * 4);
    }
    if (gDebuggerPads[0].stick_y >= 41) {
        D_debug_1600ACA0--;
        if (D_debug_1600ACA0 < 0) {
            D_debug_1600ACA0 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if (gDebuggerPads[0].stick_y < -40) {
        D_debug_1600ACA0++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACA4--;
        result = DEBUGGER_REDRAW;
        if (D_debug_1600ACA4 < 0) {
            D_debug_1600ACA4 = 0;
        }
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACA4++;
        result = DEBUGGER_REDRAW;
        if (D_debug_1600ACA4 >= 6) {
            D_debug_1600ACA4 = 5;
        }
    }
    if (gDebuggerButtonsPressed & U_CBUTTONS) {
        result = DEBUGGER_REDRAW;
        D_debug_1600ACA8 -= step;
        if (D_debug_1600ACA8 < (u8 *)0x80000000) {
            D_debug_1600ACA8 = (u8 *)0x80000000;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & D_CBUTTONS) {
        D_debug_1600ACA8 += step;
        result = DEBUGGER_REDRAW;
        if (D_debug_1600ACA8 >= (u8 *)0x80800000) {
            D_debug_1600ACA8 = old;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & L_JPAD) {
        D_debug_1600AC9C--;
        if (D_debug_1600AC9C < 0) {
            D_debug_1600AC9C = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_JPAD) {
        D_debug_1600AC9C++;
        if (D_debug_1600AC9C >= 11) {
            D_debug_1600AC9C = 10;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & U_JPAD) {
        D_debug_1600ACA8 -= D_debug_1600AE2C[D_debug_1600AC9C];
        result = DEBUGGER_REDRAW;
        if (D_debug_1600ACA8 < (u8 *)0x80000000) {
            D_debug_1600ACA8 = (u8 *)0x80000000;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & D_JPAD) {
        D_debug_1600ACA8 += D_debug_1600AE2C[D_debug_1600AC9C];
        result = DEBUGGER_REDRAW;
        if (D_debug_1600ACA8 >= (u8 *)0x80800000) {
            D_debug_1600ACA8 = old;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}
#endif

#if VERSION == VERSION_DEBUG
/* Debug's struct viewers: each shows one element of a game array with func_debug_16003620. Left and right
 * C pick the element, up and down C (or the stick) scroll the dump, B goes back to the main menu. */
static s8 D_debug_1600ACAC = 0; /* movement_obj viewer: the element */
static s8 D_debug_1600ACB0 = 0; /* and the rows scrolled */

void func_debug_16001510(void) {
    char buffer[56];
    s32 y;
    Actor *element;

    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    if (((u32)movement_obj & 3) || ((u32)movement_obj < 0x80000000) || ((u32)movement_obj > 0x80800000)) {
        debugger_printText(0, "ERROR: movement_obj[] is invalid!");
        debugger_printValue(39, PRINT_HEX, (u32)movement_obj);
        return;
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "MOVEMENT_OBJ[%d]", D_debug_1600ACAC);
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    y = 65 - D_debug_1600ACB0 * 32;
    element = &movement_obj[D_debug_1600ACAC];
    func_debug_16003620(element, 0, y, FALSE);
}

s32 func_debug_16001624(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600ACB0--;
        if (D_debug_1600ACB0 < 0) {
            D_debug_1600ACB0 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600ACB0++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACAC--;
        if (D_debug_1600ACAC < 0) {
            D_debug_1600ACAC = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACAC++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

/* tuneArray viewer (tuneArray: a global of init/Audio/Tune/tune.c) */
static s8 D_debug_1600ACB4 = 0;
static s8 D_debug_1600ACB8 = 0;

void func_debug_16001728(void) {
    char buffer[56];
    s32 y;
    MusicTrack *element;

    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    if (((u32)tuneArray & 3) || ((u32)tuneArray < 0x80000000) || ((u32)tuneArray > 0x80800000)) {
        debugger_printText(0, "ERROR: tuneArray[] is invalid!");
        debugger_printValue(39, PRINT_HEX, (u32)tuneArray);
        return;
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "tuneArray[%d]", D_debug_1600ACB4);
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    y = 65 - D_debug_1600ACB8 * 32;
    element = &tuneArray[D_debug_1600ACB4];
    func_debug_16003620(element, 2, y, FALSE);
}

s32 func_debug_16001834(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600ACB8--;
        if (D_debug_1600ACB8 < 0) {
            D_debug_1600ACB8 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600ACB8++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACB4--;
        if (D_debug_1600ACB4 < 0) {
            D_debug_1600ACB4 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACB4++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        D_debug_1600ACB4 = 0;
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

/* dynamicSounds viewer (dynamicSounds: a global of init/Audio/DynamicSound/dynamicsound.c) */
static s8 D_debug_1600ACBC = 0;
static s8 D_debug_1600ACC0 = 0;

void func_debug_1600193C(void) {
    char buffer[56];
    s32 y;
    SoundRecord *element;

    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    if (((u32)dynamicSounds & 3) || ((u32)dynamicSounds < 0x80000000) || ((u32)dynamicSounds > 0x80800000)) {
        debugger_printText(0, "ERROR: dynamicSounds[] is invalid!");
        debugger_printValue(39, PRINT_HEX, (u32)dynamicSounds);
        return;
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "dynamicSounds[%d]", D_debug_1600ACBC);
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    y = 65 - D_debug_1600ACC0 * 32;
    element = &dynamicSounds[D_debug_1600ACBC];
    func_debug_16003620(element, 3, y, FALSE);
}

s32 func_debug_16001A40(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600ACC0--;
        if (D_debug_1600ACC0 < 0) {
            D_debug_1600ACC0 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600ACC0++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACBC--;
        if (D_debug_1600ACBC < 0) {
            D_debug_1600ACBC = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACBC++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        D_debug_1600ACBC = 0;
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

static s8 D_debug_1600ACC4 = 0; /* zones viewer */
static s8 D_debug_1600ACC8 = 0;

void func_debug_16001B48(void) {
    TriggerZone *array;
    char buffer[50];
    s32 y;
    TriggerZone *element;

    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    array = zones;
    if (((u32)array & 3) || ((u32)array < 0x80000000) || ((u32)array > 0x80800000)) {
        debugger_printText(0, "ERROR: zones[] is invalid!");
        debugger_printValue(39, PRINT_HEX, (u32)array);
        return;
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "zones[%d]", D_debug_1600ACC4);
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    y = 65 - D_debug_1600ACC8 * 32;
    element = &zones[D_debug_1600ACC4];
    func_debug_16003620(element, 4, y, FALSE);
}

s32 func_debug_16001C54(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600ACC8--;
        if (D_debug_1600ACC8 < 0) {
            D_debug_1600ACC8 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600ACC8++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACC4--;
        if (D_debug_1600ACC4 < 0) {
            D_debug_1600ACC4 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACC4++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        D_debug_1600ACC4 = 0;
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

static s8 D_debug_1600ACCC = 0; /* db_Object_array viewer */
static s8 D_debug_1600ACD0 = 0;

void func_debug_16001D5C(void) {
    WorldObject *array;
    char buffer[50];
    s32 y;
    WorldObject *element;

    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    array = db_Object_array;
    if (((u32)array & 3) || ((u32)array < 0x80000000) || ((u32)array > 0x80800000)) {
        debugger_printText(0, "ERROR: db_Object_array[] is invalid!");
        debugger_printValue(39, PRINT_HEX, (u32)array);
        return;
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "db_Object_array[%d]", D_debug_1600ACCC);
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    y = 65 - D_debug_1600ACD0 * 32;
    element = &db_Object_array[D_debug_1600ACCC];
    func_debug_16003620(element, 5, y, FALSE);
}

s32 func_debug_16001E60(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600ACD0--;
        if (D_debug_1600ACD0 < 0) {
            D_debug_1600ACD0 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600ACD0++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACCC--;
        if (D_debug_1600ACCC < 0) {
            D_debug_1600ACCC = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACCC++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        D_debug_1600ACCC = 0;
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

static u8 D_debug_1600ACD4 = 0; /* camera_global_Cameras viewer: the player */
static u8 D_debug_1600ACD8 = 0;

void func_debug_16001F68(void) {
    Camera *array = camera_global_Cameras;
    char buffer[50];
    s32 y;
    Camera *element;

    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    if (((u32)array & 3) || ((u32)array < 0x80000000) || ((u32)array > 0x80800000)) {
        debugger_printText(0, "ERROR: camera_global_Cameras[] is invalid!");
        debugger_printValue(39, PRINT_HEX, (u32)array);
        return;
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "camera_global_Cameras[%d]", D_debug_1600ACD4);
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    y = 65 - D_debug_1600ACD8 * 32;
    element = &array[D_debug_1600ACD4];
    func_debug_16003620(element, 7, y, FALSE);
}

s32 func_debug_16002078(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        D_debug_1600ACD8--;
        if (D_debug_1600ACD8 < 0) {
            D_debug_1600ACD8 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        D_debug_1600ACD8++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACD4--;
        if (D_debug_1600ACD4 < 0) {
            D_debug_1600ACD4 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACD4++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        if (D_debug_1600ACD4 >= 4) {
            D_debug_1600ACD4 = 3;
        }
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        D_debug_1600ACD4 = 0;
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

#endif

static s32 gDebuggerStackOffset = 0; /* first stack word shown */

/* True when addr lies in the 0x400 bytes at the start of BSS. */
#define IN_BSS_START(addr) (((u32)(addr) >= (u32)&gIdleThreadStack) && ((u32)(addr) < (u32)&gIdleThreadStack + 0x400))
/* True when addr lies in the 0x4000 bytes at gMainThreadStack. */
#define IN_D_8002D8B0(addr) (((u32)(addr) >= (u32)&gMainThreadStack) && ((u32)(addr) < (u32)&gMainThreadStack + 0x4000))

/*
 * SCREEN_STACK: 22 words of the thread's stack from sp + gDebuggerStackOffset words, each as its address,
 * its hex value (coloured by the segment it points into) and its decimal value.
 */
void debugger_drawStack(void) {
    u32 *stack;
    u32 *address;
    s32 position;
    s32 row;
    s32 decimal_position;
    u32 value;
    u32 segment;

    stack = (u32 *)(u32)gDebuggerThread->context.sp;
    debugger_setTextColor(0, 255, 0);
    debugger_printText(11, "STACK-VIEW");
    address = stack + gDebuggerStackOffset;
    if (!((u32)address & 3) && ((u32)address >= 0x80000000) && ((u32)address < 0x80800001)) {
        if (gDebuggerStackOffset == 0) {
            debugger_setTextColor(255, 0, 0);
        } else if (IN_BSS_START(address)) {
            debugger_setTextColor(128, 128, 255);
        } else if (IN_D_8002D8B0(address)) {
            debugger_setTextColor(255, 128, 128);
        } else {
            debugger_setTextColor(255, 255, 255);
        }
        position = 97;
        for (row = 0; row < 22; row++) {
            debugger_printValue(position, PRINT_HEX, (u32)address);
            debugger_printText(position + 8, ":");
            value = *address;
            segment = (value >> 24) & 0xFF;
            if (segment == 0x80) {
                debugger_setTextColor(128, 128, 255);
            } else if (segment == 0x15) {
                debugger_setTextColor(255, 0, 0);
            } else if (segment == 0x16) {
                debugger_setTextColor(128, 255, 128);
            } else if (segment == 0x10) {
                debugger_setTextColor(255, 0, 0);
            } else {
                debugger_setTextColor(255, 255, 255);
            }
            debugger_printValue(position + 12, PRINT_HEX, value);
            decimal_position = position + 22;
            debugger_printText(decimal_position, "             "); // blank out the previous number
            debugger_setTextColor(255, 255, 255);
            debugger_printValue(decimal_position, PRINT_DEC, value);
            if (IN_BSS_START(address)) {
                debugger_setTextColor(128, 128, 255);
            } else if (IN_D_8002D8B0(address)) {
                debugger_setTextColor(255, 128, 128);
            } else {
                debugger_setTextColor(255, 255, 255);
            }
            position += 32;
            address++;
        }
    }
}

/* SCREEN_STACK input: stick or C up/down scrolls through the stack, B returns to the main menu. */
s32 debugger_inputStack(void) {
    s32 result = 0;

    if ((gDebuggerPads[0].stick_y >= 41) || (gDebuggerButtonsPressed & U_CBUTTONS)) {
        gDebuggerStackOffset--;
        if (gDebuggerStackOffset < 0) {
            gDebuggerStackOffset = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    } else if ((gDebuggerPads[0].stick_y < -40) || (gDebuggerButtonsPressed & D_CBUTTONS)) {
        gDebuggerStackOffset++;
#if VERSION >= VERSION_US
        if (gDebuggerStackOffset >= 201) {
            gDebuggerStackOffset = 200;
        }
#endif
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

#if VERSION == VERSION_DEBUG
/* Debug's heap screen (debugger_drawHeapMap in debugger/Debugger/MemMap/memmap.c) */
void func_debug_16002504(void) {
    debugger_drawHeapMap();
}

s32 func_debug_16002524(void) {
    s32 result = 0;

    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

/* Debug's soak test screen: the soak test state (struct type 6) */
void func_debug_16002554(void) {
    char buffer[52];

    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "Soak Test Information");
    debugger_printText(7, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    func_debug_16003620(&gSoakTest, 6, 65, FALSE);
}
#endif

#if VERSION == VERSION_DEBUG
s32 func_debug_160025C0(void) {
    s32 result = 0;

    if (gDebuggerButtonsPressed & B_BUTTON) {
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}

static s8 D_debug_1600ACE0 = 0; /* the task viewer's task: its place in gTaskWorkingSet */

/* Debug: shows one task of gTaskWorkingSet. (It tests the address of its own task variable, not the task.) */
void func_debug_160025F0(void) {
    char buffer[56];
    u8 i;
    IdRecord *task;
    u8 count;

    task = gTaskWorkingSet.head;
    count = gTaskWorkingSet.count;
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    if (count == 0) {
        debugger_printText(0, "No Tasks in Working Set");
        return;
    }
    for (i = 0; i < D_debug_1600ACE0; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): follow the next task link */
        task = (IdRecord *)(size_t)task->NextTaskPtr;
#else
        task = task->NextTaskPtr;
#endif
        if (((u32)&task & 3) || ((u32)&task < 0x80000000) || ((u32)&task > 0x80800000)) {
            debugger_printText(0, "ERROR: task Working Set [] is invalid!");
            debugger_printValue(39, PRINT_HEX, (u32)&task);
            return;
        }
    }
    debugger_setTextColor(0, 0xFF, 0);
    debugger_sprintf(buffer, "Task Working Set [%d] : %X", D_debug_1600ACE0, task);
    debugger_printText(2, buffer);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    func_debug_16003620(task, 8, 65, FALSE);
}

s32 func_debug_16002734(void) {
    s32 result = 0;
    u16 count = gTaskWorkingSet.count;

    if (gDebuggerButtonsPressed & L_CBUTTONS) {
        D_debug_1600ACE0--;
        if (D_debug_1600ACE0 < 0) {
            D_debug_1600ACE0 = 0;
        } else {
            result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        }
    }
    if (gDebuggerButtonsPressed & R_CBUTTONS) {
        D_debug_1600ACE0++;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
        if (D_debug_1600ACE0 > count - 1) {
            D_debug_1600ACE0 = count - 1;
        }
    }
    if (gDebuggerButtonsPressed & B_BUTTON) {
        D_debug_1600ACE0 = 0;
        gDebuggerScreen = SCREEN_MAIN_MENU;
        result = DEBUGGER_REDRAW | DEBUGGER_CLEAR;
    }
    return result;
}
#endif

/*
 * Debugger entry for a faulted thread (called from boot_runFaultDebugger): run the screens until one
 * returns DEBUGGER_EXIT. Returns 1 when the thread should be resumed.
 */
s32 debugger_run(OSThread *thread) {
    u32 *tlb;
    u32 *framebuffer;
#if VERSION >= VERSION_US
    u32 entryLo;
#endif
    s32 first;
    s32 result;
    s32 stick;
#if VERSION >= VERSION_US
    u32 page;
    s32 odd;
    s32 i;
    u32 *tlbCopy;
#endif
    void (*draw)(void);
    s32 (*input)(void);

    result = 0;
    first = TRUE;
    if (gResetPending != 0) {
        return 0;
    }
    gDebuggerFbIndex = 0;
    if ((gFramebuffers[0] == NULL) || (gFramebuffers[1] == NULL)) {
        gFramebuffers[0] = (u16 *)0x80350000;
        gFramebuffers[1] = (u16 *)0x80350000;
        return 0;
    }
#if VERSION <= VERSION_DEBUG
    if ((((u32)gDebugStatusCode >> 24) & 0xFF) == 0xC) {
        thread = &gMainThread;
    }
#endif
    debugger_readTlb();
    tlb = gFaultTlbEntry;
#if VERSION <= VERSION_DEBUG
    gTlbEntryLo0[15] = tlb[0];
    gTlbEntryLo1[15] = tlb[1];
    gTlbEntryHi[15] = tlb[2];
#else
    tlbCopy = tlb; // matching: a second pointer keeps IDO's stack slot layout
    gTlbEntryLo0[15] = tlbCopy[0];
    gTlbEntryLo1[15] = tlbCopy[1];
    gTlbEntryHi[15] = tlbCopy[2];
    gTlbPageMask[15] = tlbCopy[3];
    if ((thread->context.pc & 0xFF000000) != 0x15000000) {
        gDebuggerCanResume = 1;
    } else {
        // the pc is in a TLB-mapped segment: look for a valid mapping of its page
        page = thread->context.pc & ~0xFFF;
        odd = page & 0x1000;
        page &= ~0x1000;
        gDebuggerCanResume = 0;
        for (i = 0; i < 32; i++) {
            if (page == gTlbEntryHi[i]) {
                entryLo = odd ? gTlbEntryLo1[i] : gTlbEntryLo0[i];
                if (entryLo & 2) { // valid
                    gDebuggerCanResume = 1;
                }
            }
        }
    }
    if ((((u32)gDebugStatusCode >> 24) & 0xFF) == 0xC) {
        thread = &gMainThread;
    }
#endif
    framebuffer = __osViCurr->framep;
    if (framebuffer == (u32 *)gFramebuffers[1]) {
#if VERSION >= VERSION_US
        *(s8 *)&gDebuggerFbIndex = 1; // matching: an s8 store lets IDO reuse the 1 already in a register
#else
        gDebuggerFbIndex = 1;
#endif
    }
#if VERSION <= VERSION_DEBUG
    if (gScreenMode != 1) {
        gDebuggerFbWidth = 456;
    }
#endif
    gDebuggerThread = thread;
    gDebuggerIsLockup = 0;
    if ((thread->context.cause == EXC_SYSCALL) && (thread->context.pc == (u32)debug_fatalTrap)) {
#if VERSION >= VERSION_US
        *(s8 *)&gDebuggerIsLockup = 1; // matching: as above
#else
        gDebuggerIsLockup = 1;
#endif
    }
    do {
        if (!first && (result & DEBUGGER_CLEAR)) {
            debugger_clearScreen();
        }
        draw = gDebuggerDrawFuncs[gDebuggerScreen];
        if (draw != NULL) {
            draw();
        }
        osWritebackDCacheAll();
        do {
            result = 0;
            gDebuggerButtonsPrev = gDebuggerButtonsHeld;
            debugger_contStartReadData();
            debugger_contGetReadData(gDebuggerPads);
            if (first) {
                gDebuggerButtonsPrev = gDebuggerButtonsHeld;
            }
            gDebuggerButtonsHeld = gDebuggerPads[0].button;
            stick = gDebuggerPads[0].stick_x;
            if (stick >= 51) {
                gDebuggerButtonsHeld |= STICK_RIGHT;
            }
            if (stick < -50) {
                gDebuggerButtonsHeld |= STICK_LEFT;
            }
            stick = gDebuggerPads[0].stick_y;
            if (stick >= 51) {
                gDebuggerButtonsHeld |= STICK_UP;
            }
            if (stick < -50) {
                gDebuggerButtonsHeld |= STICK_DOWN;
            }
            gDebuggerButtonsPressed = (gDebuggerButtonsHeld ^ gDebuggerButtonsPrev) & gDebuggerButtonsHeld; // newly pressed
            input = gDebuggerInputFuncs[gDebuggerScreen];
            if (input != NULL) {
                result = input();
            }
#if VERSION <= VERSION_DEBUG
            /* L switches between the two framebuffer widths */
            if ((gDebuggerButtonsPressed & L_TRIG) && !first) {
                if (gDebuggerFbWidth == 292) {
                    gDebuggerFbWidth = 456;
                } else {
                    gDebuggerFbWidth = 292;
                }
                result |= DEBUGGER_REDRAW | DEBUGGER_CLEAR;
            }
#endif
        } while (!(result & (DEBUGGER_REDRAW | DEBUGGER_EXIT)));
        first = FALSE;
    } while (!(result & DEBUGGER_EXIT));
#if VERSION >= VERSION_US
    if (gDebuggerCanResume == 0) {
        thread->state = OS_STATE_RUNNING;
        thread->flags = 0;
        return 1;
    }
#endif
    if ((thread->context.cause == EXC_SYSCALL) && (gDebuggerIsLockup == 0)) {
        thread->context.pc += 4; // step over the syscall
        return 1;
    }
    return 0;
}
/* Print a float at a text position ("NaN" for NaN, infinity and denormals). */
void debugger_printFloat(s32 position, f32 value) {
    f32 copy;
    char buffer[44];
    u32 exponent;

    if ((position >= (gDebuggerFirstRow << 5)) && (position < 833)) {
        copy = value;
        exponent = (u32)(*(s32 *)&copy & 0x7F800000) >> 23;
        // matching: reusing exponent for the shifted bits keeps them in the same register
        if (((exponent == 0) || (exponent >= 255)) && ((exponent = *(s32 *)&copy << 1) != 0)) {
            debugger_printText(position, "NaN");
            return;
        }
        debugger_sprintf(buffer, "%s%s%f", "", "", value);
        debugger_printText(position, buffer);
    }
}

/* Print value at a text position as 8 hex digits (PRINT_HEX), signed decimal (PRINT_DEC) or as float bits (PRINT_FLOAT). */
void debugger_printValue(s32 position, s32 mode, u32 value) {
    s32 i;
    s32 started;
    s32 place;
    s32 digit;
    s32 exponent;
    u8 character;
    DebuggerDecimalPowers powers = { { 1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000 } };
    s32 power;
    u32 mantissa;
    f32 copy;
    char buffer[36];
    u8 *destination;

    if ((position >= (gDebuggerFirstRow << 5)) && (position < 833)) {
        destination = debugger_getTextAddr(position);
        switch (mode) {
        case PRINT_HEX:
            destination += 7 * 16; // last digit first
            i = 0;
            do {
                character = value & 0xF;
                if (character >= 10) {
                    character += 'A' - '0' - 10;
                }
                character += '0';
                debugger_drawGlyph(destination, character);
                value = (s32)value >> 4;
                i++;
                destination -= 16;
            } while (i != 8);
            break;
        case PRINT_DEC:
            if ((s32)value < 0) {
                destination = debugger_drawGlyph(destination, '-');
                value = -value;
            }
            started = FALSE;
            for (place = 9; place >= 0; place--) {
                power = powers.power[place];
                digit = (s32)value / power;
                value = (s32)value % power;
                if ((digit > 0) || started || (place == 0)) {
                    destination = debugger_drawGlyph(destination, digit + '0');
                    started = TRUE;
                }
            }
            break;
        case PRINT_FLOAT:
            exponent = (s32)(value & 0x7F800000) >> 23;
            mantissa = value << 9;
            if (((exponent <= 0) || (exponent >= 255)) && ((exponent != 0) || mantissa)) {
                debugger_printText(position, "NaN");
                return;
            }
            *(u32 *)&copy = value;
            debugger_sprintf(buffer, "%s%s%f", "", "", copy);
            debugger_printText(position, buffer);
            break;
        }
    }
}

/* Print a NUL-terminated string at a text position (row * 32 + column). */
void debugger_printText(position, text)
    s32 position;
    const char *text;
{
    u8 *destination;
    u8 character;

    if ((text != NULL) && (position >= (gDebuggerFirstRow << 5)) && (position < 833)) {
        destination = debugger_getTextAddr(position);
        while ((character = *text) != '\0') {
            destination = debugger_drawGlyph(destination, character);
            text++;
        }
    }
}

/* Set the text colour (gDebuggerTextColor) as an opaque RGBA5551 pixel. */
void debugger_setTextColor(u8 red, u8 green, u8 blue) {
    gDebuggerTextColor = ((red & 0xF8) << 8) | ((green & 0xF8) << 3) | ((blue & 0xF8) >> 2) | 1;
}

/* Fill the pixel rectangle (left, top)..(right, bottom), inclusive, with the text colour. */
void debugger_fillRect(s16 left, s16 top, s16 right, s16 bottom) {
    u16 *pixel;
    s32 count;

    if ((right < left) || (bottom < top)) {
        return;
    }
    if ((left < 0) || (top < 0)) {
        return;
    }
    right++;
    bottom++;
    pixel = (u16 *)debugger_getTextAddr(0);
    pixel += left + top * gDebuggerFbWidth;
    right -= left;
    bottom -= top;
    while (bottom > 0) {
        for (count = right; count > 0; count--) {
            *pixel++ = gDebuggerTextColor;
        }
        bottom--;
        pixel += gDebuggerFbWidth - right;
    }
}

/*
 * Draw one 8x8 glyph of the font (D_16003CE0, from ' ' up) at destination in the text colour
 * on the background pixel 1; returns the position of the next character.
 */
u8 *debugger_drawGlyph(u8 *destination, u8 character) {
    u16 *pixel;
    u16 color;
    u32 column;
    u16 bits;
    u32 row;
    const u8 *glyph;
    s32 code;
    u16 pixelValue;

    pixel = (u16 *)destination;
    color = gDebuggerTextColor;
    column = character; // matching: routing the char through column puts both in the same register
    code = column;
    if (code < ' ') {
        code = ' ';
    }
    row = 0, glyph = D_16003CE0 + ((code - ' ') << 3); // matching: own line steers as1's scheduling
    for (; row < 8; row++, glyph++) {
        for (column = 0, bits = *glyph; column < 8; column++) {
            pixelValue = (bits & 0x80) ? color : 1;
            bits <<= 1;
            *pixel++ = pixelValue;
        }
        pixel += gDebuggerFbWidth - 8;
    }
    return destination + 16;
}

/*
 * Framebuffer address of a text position (row * 32 + column) in the current framebuffer
 * (gFramebuffers[gDebuggerFbIndex]), whose width in pixels is gDebuggerFbWidth. Text rows are 8 scanlines
 * apart when the width is 292 and 10 otherwise; the text area starts 2 scanlines and
 * 8 pixels in.
 */
u8 *debugger_getTextAddr(s32 position) {
    s32 row = position & 0xFFE0;
    s32 offset = row;

    if (gDebuggerFbWidth != 292) {
        offset = (row >> 2) + row;
    }
    offset = (offset >> 2) * (gDebuggerFbWidth << 1);
    offset += (position & 0x1F) * 16;
    offset += gDebuggerFbWidth * 4;
    offset += 16;
    return (u8 *)gFramebuffers[gDebuggerFbIndex] + offset;
}

/* Clear the current framebuffer to pixel value 1 (215 scanlines at width 292, 264 otherwise). */
void debugger_clearScreen(void) {
    u32 *cursor = (u32 *)gFramebuffers[gDebuggerFbIndex];
    s32 lines;
    u32 *end;

    if (gDebuggerFbWidth == 292) {
        lines = 215;
    } else {
        lines = 264;
    }
    end = (gDebuggerFbWidth >> 1) * lines + cursor;
    while (cursor < end) {
        cursor[0] = 0x10001;
        cursor[1] = 0x10001;
        cursor[2] = 0x10001;
        cursor[3] = 0x10001;
        cursor += 4;
    }
}

s32 debugger_returnArg(s32 value) {
    return value;
}

/* Three sets of VI registers (not referenced): a PAL and an MPAL 320-pixel mode and a 292-pixel mode */
static u32 gDebuggerViRegs[3][20] = {
    { 0x1E000000, 0x140, 0x404233A, 0x271, 0x150C69, 0xC6F0C6E, 0x800300, 0x200, 0, 0x280, 0x400, 0x5F0239, 0x9026B, 2, 0x280, 0x400, 0x5F0239, 0x9026B, 2, 0 },
    { 0x1E000000, 0x140, 0x4651E39, 0x20D, 0x40C11, 0xC190C1A, 0x6C02EC, 0x200, 0, 0x280, 0x400, 0x2501FF, 0xE0204, 2, 0x280, 0x400, 0x2501FF, 0xE0204, 2, 0 },
    { 0x3E000000, 0x124, 0x3E52239, 0x20D, 0xC15, 0xC150C15, 0x8C02D5, 0x200, 0, 0x248, 0x400, 0x3D01E8, 0xE0204, 2, 0x248, 0x400, 0x3D01E8, 0xE0204, 2, 0 },
};
