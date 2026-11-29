/*
 * Runs an audio task on the RSP interpreter, the way the scheduler thread does on the console:
 * osSpTaskLoad copies the OSTask to the end of DMEM and the boot microcode to IMEM, osSpTaskStartGo clears
 * halt, and rspboot loads the audio microcode named by the task and jumps to it.
 *
 * This is also the byte-order boundary between the C (little-endian here) and the RSP (big-endian RDRAM).
 * Two kinds of data are written by the C and read by the RSP:
 *   1. the command list: 32-bit words;
 *   2. the tables that A_LOADADPCM loads: 16-bit coefficients (ADPCM predictors from the bank, low-pass
 *      coefficients that the C computes).
 * Both are converted to big-endian in place before the task, and back after it. Everything else the RSP
 * touches in RDRAM is its own (decoder, resampler, envelope and filter states, delay lines, output) or raw
 * ROM bytes (sample data, loop states), and is never converted.
 */
#include "shim.h"
#include "../rsp/rsp.h"

u32 gTaskInstructions;
u32 gTaskCommands;
u8 *gTaskListCopy;
u32 gTaskListCopyMax;
u32 gTaskListCopyLen;

#define RSP_BUDGET 200000000u /* instructions; an audio frame takes well under a million */

#define MAX_TABLES 512
static struct {
    u32 addr;  /* physical */
    u32 bytes;
} sTables[MAX_TABLES];
static u32 sTableCount;

static u8 sTaskImage[sizeof(OSTask)] __attribute__((aligned(8)));

static void putWord(u8 *p, u32 v) {
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}

/* Collects the distinct A_LOADADPCM operands of the list (src: include/2.0L/PR/abi.h:aLoadADPCM,
 * libultra/audio/n_abi.h:n_aLoadADPCM: w0 = opcode << 24 | byte count, w1 = address). */
static void collectTables(Acmd *list, u32 count) {
    u32 i;
    u32 j;

    sTableCount = 0;
    for (i = 0; i < count; i++) {
        u32 w0 = list[i].words.w0;
        u32 addr;
        u32 bytes;

        if ((w0 >> 24) != A_LOADADPCM) {
            continue;
        }
        bytes = w0 & 0xFFFFFF;
        addr = list[i].words.w1 & 0xFFFFFF;
        if ((addr & 1) != 0 || addr + bytes > RDRAM_SIZE) {
            host_trap(TRAP_UNSUPPORTED, 3);
        }
        for (j = 0; j < sTableCount; j++) {
            if (sTables[j].addr == addr) {
                if (bytes > sTables[j].bytes) {
                    sTables[j].bytes = bytes;
                }
                break;
            }
        }
        if (j == sTableCount) {
            if (sTableCount >= MAX_TABLES) {
                host_trap(TRAP_UNSUPPORTED, 4);
            }
            sTables[sTableCount].addr = addr;
            sTables[sTableCount].bytes = bytes;
            sTableCount++;
        }
    }
}

static void swapTables(void) {
    u32 i;

    for (i = 0; i < sTableCount; i++) {
        swap_halves((u8 *)RDRAM_BASE + sTables[i].addr, sTables[i].bytes / 2);
    }
}

void task_run(OSTask *task) {
    OSTask_t *t = &task->t;
    Acmd *list = (Acmd *)t->data_ptr;
    u32 count = t->data_size / sizeof(Acmd);
    u32 *words = (u32 *)t;
    u32 i;

    gTaskCommands = count;
    if (gTaskListCopy != NULL) {
        gTaskListCopyLen = t->data_size < gTaskListCopyMax ? t->data_size : gTaskListCopyMax;
        __builtin_memcpy(gTaskListCopy, list, gTaskListCopyLen);
    }

    /* to RDRAM byte order */
    collectTables(list, count);
    swapTables();
    swap_words(list, count * 2);

    /* src: libultra/io/sptask.c:_VirtualToPhysicalTask. The image is the OSTask as the RSP reads it. */
    for (i = 0; i < sizeof(OSTask) / 4; i++) {
        putWord(&sTaskImage[i * 4], words[i]);
    }
#define TASK_PTR(field) \
    if (t->field != NULL) putWord(&sTaskImage[__builtin_offsetof(OSTask_t, field)], PHYS(t->field))
    TASK_PTR(ucode);
    TASK_PTR(ucode_data);
    TASK_PTR(dram_stack);
    TASK_PTR(output_buff);
    TASK_PTR(output_buff_size);
    TASK_PTR(data_ptr);
    TASK_PTR(yield_data_ptr);
#undef TASK_PTR

    /* src: libultra/io/sptask.c:osSpTaskLoad */
    rsp_ioWrite(4, SP_CLR_YIELD | SP_CLR_YIELDED | SP_CLR_TASKDONE | SP_SET_INTR_BREAK);
    rsp_setPc(0);
    rsp_ioWrite(0, 0x1000 - sizeof(OSTask)); /* DMEM 0xFC0 */
    rsp_ioWrite(1, PHYS(sTaskImage));
    rsp_ioWrite(2, sizeof(OSTask) - 1);
    rsp_ioWrite(0, 0x1000); /* IMEM 0 */
    rsp_ioWrite(1, PHYS(t->ucode_boot));
    rsp_ioWrite(2, t->ucode_boot_size - 1);
    /* src: libultra/io/sptask.c:osSpTaskStartGo */
    rsp_ioWrite(4, SP_SET_INTR_BREAK | SP_CLR_SSTEP | SP_CLR_BROKE | SP_CLR_HALT);
    gTaskInstructions = rsp_run(RSP_BUDGET);
    if ((rsp_status() & (SP_STATUS_HALT | SP_STATUS_BROKE)) != (SP_STATUS_HALT | SP_STATUS_BROKE)) {
        host_trap(TRAP_RSP, rsp_status());
    }

    /* back to host order */
    swap_words(list, count * 2);
    swapTables();
}
