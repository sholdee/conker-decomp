/* Host-only observer for the pinned US reference build. Included by x86_64/dynarec.c. */

enum { Q54_ROW_LIMIT = 32768, Q54_COLUMNS = 5 };
static uint32_t q54_rows[Q54_ROW_LIMIT][Q54_COLUMNS];
static size_t q54_count;
static int q54_overflow;
static const char *q54_path;

/* The id of the running thread (__osRunningThread->id): 3 for the main thread, 4 for the audio thread. */
static uint32_t q54_thread(const uint32_t *ram)
{
    const uint32_t running = ram[0x0002be00 / 4];

    if ((running & 0xff800003) != 0x80000000)
        return 0xffffffff;
    return ram[((running & 0x007fffff) + 0x14) / 4];
}

static void q54_record(uint32_t pc)
{
    const struct r4300_core *r4300 = &g_dev.r4300;
    const uint32_t *ram = r4300->rdram->dram;
    uint32_t *row;

    if (q54_count == Q54_ROW_LIMIT)
    {
        q54_overflow = 1;
        return;
    }
    row = q54_rows[q54_count++];
    row[0] = pc;
    row[1] = ram[0x00400210 / 4]; /* Completed logic frames. */
    row[2] = ram[0x00400204 / 4]; /* Committed stream cursor. */
    /* The MP3 startup and first synth client rows hold the running thread. */
    row[3] = pc == 0x100095d4 ? (uint32_t)r4300_regs(&g_dev.r4300)[3] :
             pc == 0x100096b4 ? (uint32_t)r4300_regs(&g_dev.r4300)[7] :
             pc == 0x100096bc ? 0 : q54_thread(ram);
    row[4] = ram[0x00400244 / 4] != 0; /* ORC_READY. */
}

__attribute__((destructor)) static void q54_save(void)
{
    FILE *output;
    size_t i;

    if (q54_path == NULL)
        return;
    output = fopen(q54_path, "w");
    if (output == NULL)
    {
        perror(q54_path);
        return;
    }
    fprintf(output, "# pc frame stream_byte value ready\n");
    for (i = 0; i < q54_count; ++i)
    {
        const uint32_t *row = q54_rows[i];
        fprintf(output, "%08x %u %u %u %u\n", row[0], row[1], row[2], row[3], row[4]);
    }
    fprintf(output, "# end %zu overflow %d\n", q54_count, q54_overflow);
    if (fclose(output) != 0)
        perror(q54_path);
}

int q54_gen_observer(struct r4300_core *r4300)
{
    static int configured;
    const uint32_t pc = r4300->recomp.dst->addr;
    int offset;

    if (!configured)
    {
        q54_path = getenv("CONKER_Q54_EVENTS");
        configured = 1;
    }
    if (q54_path == NULL)
        return -1;

    switch (pc)
    {
        case 0x100095d4: /* After audio_handleFrame's load from AI_LEN. */
        case 0x1001c700: /* Before the sequence player joins the synth client list. */
        case 0x100096b4: /* Before calling n_alAudioFrame. */
        case 0x100096bc: /* After n_alAudioFrame returns. */
        case 0x100126d0: /* Before starting the MP3 stream. */
        case 0x151f2b50: /* After mp3_initTables returns. */
        case 0x100126d8: /* After mp3_playStream returns. */
            break;
        default:
            return -1;
    }

    /* Make guest GPRs available in memory. The normal opcode generator still
       emits the original instruction and its original emulated cycle accounting. */
    free_registers_move_start(r4300);
    offset = r4300->recomp.code_length;
    mov_reg32_imm32(EDI, pc);
    mov_reg64_imm64(RAX, (uintptr_t)q54_record);
    call_reg64(RAX);
    return offset;
}
