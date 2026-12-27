/* Optional playback capture (campaign_av.py). Commit device events on the next VI, so callbacks
 * between the final VI and emulator shutdown never enter a capture. */
struct av_stage { unsigned char *data; size_t used, capacity; };
static struct av_stage queued_events, played_events, timed_events;
static gzFile played_file;
static FILE *timing_file;
static int play_initialized, staging_enqueue;
static uint32_t play_vis, play_tasks, play_spans, play_pairs, play_rows;
static uint32_t last_logic, last_reads, last_dispatches, last_tasks, last_rows;
static uint32_t last_audio, last_spans, last_pairs, last_pending, last_tail[2][4];
/* From av-observer/clock.inc. Weak, so that an image built with another clock observer (story/observer.inc)
 * still links; such an image refuses a playback capture. */
extern uint32_t conker_clock_reads(void) __attribute__((weak));
extern uint32_t conker_clock_dispatches(void) __attribute__((weak));

static void stage_bytes(struct av_stage *s, const void *data, size_t bytes)
{
    size_t needed = s->used + bytes;
    if (needed < s->used || needed > INT_MAX) av_fail("too much audio between VIs");
    if (needed > s->capacity) {
        size_t cap = needed > s->capacity * 2 ? needed : s->capacity * 2;
        void *p = realloc(s->data, cap);
        if (!p) av_fail("cannot allocate audio staging");
        s->data = p;
        s->capacity = cap;
    }
    memcpy(s->data + s->used, data, bytes);
    s->used = needed;
}

static int play_enabled(void)
{
    if (!play_initialized) {
        const char *played = getenv("CONKER_AI_PLAYBACK");
        const char *timing = getenv("CONKER_AI_TIMING");
        play_initialized = 1;
        if (played && (!timing || !getenv("CONKER_AV_CAPTURE")))
            av_fail("playback requires timing and accepted capture");
        if (timing) {
            if (!getenv("CONKER_AV_CLOCK") || !conker_clock_reads || !conker_clock_dispatches)
                av_fail("AI timing requires the CPU clock of av-observer/clock.inc");
            timing_file = fopen(timing, "w");
            if (!timing_file || fputs("CPT1\n", timing_file) < 0) av_fail("cannot open AI timing");
        }
        if (played) {
            played_file = gzopen(played, "wb1");
            if (!played_file || gzwrite(played_file, "CPS1", 4) != 4) av_fail("cannot open played capture");
        }
    }
    return timing_file != NULL;
}

static void play_event(const char *kind, uint32_t value)
{
    char line[160];
    int n;
    if (!play_enabled()) return;
    n = snprintf(line, sizeof(line), "%s %u %u %u %u %u %u\n", kind, play_vis,
                 g_dev.rdram.dram[0x400210/4], conker_clock_reads(),
                 conker_clock_dispatches(), play_tasks, value);
    if (n < 0 || (size_t)n >= sizeof(line) || play_rows == UINT32_MAX) av_fail("AI timing overflow");
    stage_bytes(&timed_events, line, n);
    ++play_rows;
}

void conker_play_task_done(void)
{
    if (play_enabled()) {
        ++play_tasks;
        play_event("task", 0);
    }
}

static void play_record(uint32_t kind, uint32_t index, uint32_t vi, uint32_t logic,
                        uint32_t addr, uint32_t offset, uint32_t bytes, uint32_t length)
{
    uint32_t words[] = {htonl(kind), htonl(index), htonl(vi), htonl(logic), htonl(addr),
                        htonl(offset), htonl(bytes), htonl(length)};
    stage_bytes(&played_events, words, sizeof(words));
}

static void play_payload(uint32_t address, uint32_t offset, uint32_t bytes, const uint32_t *source)
{
    uint32_t temp[256];
    uint32_t n = bytes / 4;
    if (play_spans == UINT32_MAX || n > UINT32_MAX - play_pairs) av_fail("AI playback overflow");
    ++play_spans;
    play_pairs += n;
    play_record(1, av_audio-av_pending, play_vis, g_dev.rdram.dram[0x400210/4],
                address, offset, bytes, av_length[av_head]);
    while (n) {
        unsigned i, count = n > 256 ? 256 : n;
        for (i = 0; i < count; ++i) temp[i] = htonl(*source++);
        stage_bytes(&played_events, temp, count*4);
        n -= count;
    }
}

static void stage_flush_gz(struct av_stage *s, gzFile file)
{
    if (s->used && gzwrite(file, s->data, s->used) != (int)s->used) av_fail("AI stream write failed");
    s->used = 0;
}

static void play_vi(void)
{
    if (!play_enabled()) return;
    ++play_vis;
    last_logic = g_dev.rdram.dram[0x400210/4];
    last_reads = conker_clock_reads();
    last_dispatches = conker_clock_dispatches();
    last_tasks = play_tasks;
    last_rows = play_rows;
    if (timed_events.used && fwrite(timed_events.data, 1, timed_events.used, timing_file) != timed_events.used)
        av_fail("AI timing write failed");
    timed_events.used = 0;
    if (played_file) {
        unsigned i;
        stage_flush_gz(&queued_events, av_file);
        stage_flush_gz(&played_events, played_file);
        last_audio = av_audio;
        last_spans = play_spans;
        last_pairs = play_pairs;
        last_pending = av_pending;
        for (i=0; i<last_pending; ++i) {
            unsigned slot = (av_head+i)%2;
            last_tail[i][0] = av_audio-av_pending+i;
            last_tail[i][1] = av_address[slot];
            last_tail[i][2] = av_read[slot];
            last_tail[i][3] = av_length[slot];
        }
    }
}

static void play_finish(void)
{
    if (timing_file) {
        if (fprintf(timing_file,"end %u %u %u %u %u %u\n",play_vis,last_logic,last_reads,
                    last_dispatches,last_tasks,last_rows) < 0 || fclose(timing_file)) _Exit(97);
    }
    if (played_file) {
        unsigned i;
        played_events.used = 0;
        for (i=0; i<last_pending; ++i) {
            const uint32_t *tail = last_tail[i];
            play_record(2,tail[0],play_vis,last_logic,tail[1],tail[2],tail[3]-tail[2],tail[3]);
        }
        play_record(255,last_audio,play_vis,last_logic,last_spans,last_pairs,last_pending,0);
        stage_flush_gz(&played_events,played_file);
        if (gzclose(played_file) != Z_OK) _Exit(97);
        av_audio = last_audio;
    }
    free(queued_events.data);
    free(played_events.data);
    free(timed_events.data);
}
