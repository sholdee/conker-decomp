/* Local measurement inside the reference emulator. The game never calls this code. */
#include <arpa/inet.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <zlib.h>
#include "device/device.h"
#include "main/main.h"

static gzFile av_file;
static int av_initialized;
static uint32_t av_fields, av_audio;
static uint32_t av_queued[2][0x40000 / 4];
static uint32_t av_address[2], av_length[2], av_read[2], av_head, av_pending;

static void av_fail(const char *reason)
{
    fprintf(stderr, "US output capture: %s (VI %u, AI %u)\n", reason, av_fields, av_audio);
    exit(97);
}

#include "playback.inc"

static void av_write(const void *data, unsigned int size)
{
    if (staging_enqueue) {
        stage_bytes(&queued_events, data, size);
        return;
    }
    if (gzwrite(av_file, data, size) != (int)size)
        av_fail("file write failed");
}

static int av_enabled(void)
{
    if (!av_initialized) {
        const char *path = getenv("CONKER_AV_CAPTURE");
        av_initialized = 1;
        if (path != NULL) {
            av_file = gzopen(path, "wb1");
            if (av_file == NULL)
                av_fail("cannot create capture");
            av_write("CAV1", 4);
        }
    }
    return av_file != NULL;
}

static void av_header(uint32_t kind, uint32_t ordinal, uint32_t address,
                      uint32_t a, uint32_t b, uint32_t size)
{
    const uint32_t *ram = g_dev.rdram.dram;
    uint32_t words[] = {kind, ordinal, ram[0x400244/4] != 0, ram[0x400210/4],
                        ram[0x400204/4], address, a, b, size};
    unsigned i;
    for (i = 0; i < sizeof(words)/sizeof(words[0]); ++i)
        words[i] = htonl(words[i]);
    av_write(words, sizeof(words));
}

static const uint32_t *av_ram(uint32_t address, uint32_t size)
{
    if ((address & 3) || address >= g_dev.rdram.dram_size ||
            size > g_dev.rdram.dram_size - address)
        av_fail("range outside aligned RDRAM");
    return g_dev.rdram.dram + address/4;
}

static void av_payload(uint32_t address, uint32_t size)
{
    const uint32_t *source = av_ram(address, size);
    uint32_t chunk[1024];
    while (size) {
        unsigned i, bytes = size < sizeof(chunk) ? size : sizeof(chunk);
        for (i = 0; i < (bytes + 3)/4; ++i)
            chunk[i] = htonl(*source++);
        av_write(chunk, bytes);
        size -= bytes;
    }
}

extern void conker_clock_vi(void);

void conker_av_vi(void)
{
    const uint32_t *regs = g_dev.vi.regs;
    uint32_t width, height, base, size;
    conker_clock_vi();
    play_vi();
    if (!av_enabled())
        return;
    if (!(regs[VI_STATUS_REG] & 2) || !(regs[VI_H_START_REG] & 0x3ff) ||
            !regs[VI_ORIGIN_REG]) {
        av_header(1, av_fields++, 0, 0, 0, 0);
        return;
    }
    width = regs[VI_WIDTH_REG] & 0xfff;
    height = g_dev.rdram.dram[0x0be624/4];  /* US gScreenHeight */
    base = (regs[VI_ORIGIN_REG] & 0xffffff) - 2 * width;
    if ((regs[VI_STATUS_REG] & 3) != 2 || width == 0 || width > 1024 || !height ||
            height > 1024 || width != g_dev.rdram.dram[0x0be620/4] ||
            (base != (g_dev.rdram.dram[0x02aae8/4] & 0x1fffffff) &&
             base != (g_dev.rdram.dram[0x02aaec/4] & 0x1fffffff))) {
        fprintf(stderr, "VI origin=%x width=%u height=%u status=%x hstart=%x buffers=%x,%x\n",
                regs[VI_ORIGIN_REG], width, height, regs[VI_STATUS_REG], regs[VI_H_START_REG],
                g_dev.rdram.dram[0x02aae8/4], g_dev.rdram.dram[0x02aaec/4]);
        av_fail("unrecognized US VI surface");
    }
    size = width * height * 2;
    av_header(2, av_fields++, base, width, height, size);
    av_payload(base, size);
}

/* The US game checks AI busy before writing LEN. At enqueue, delayed_carry
   is already the carry that will be applied when the new DMA starts. Compare
   our snapshot with every span the core actually supplies to its audio sink. */
static void av_enqueue(struct ai_controller *ai)
{
    uint32_t address, size, rate, slot;
    play_event("submit", 0);
    if (!av_enabled())
        return;
    if (av_pending == 2)
        av_fail("write to a full AI FIFO");
    size = ai->regs[AI_LEN_REG] & ~7u;
    address = ai->regs[AI_DRAM_ADDR_REG] + (ai->delayed_carry ? 0x2000 : 0);
    rate = ai->vi->clock / (1u + ai->regs[AI_DACRATE_REG]);
    if (!size || size > sizeof(av_queued[0]) || !rate)
        av_fail("invalid audio DMA");
    slot = (av_head + av_pending++) % 2;
    av_address[slot] = address;
    av_length[slot] = size;
    av_read[slot] = 0;
    memcpy(av_queued[slot], av_ram(address, size), size);
    staging_enqueue = played_file != NULL;
    av_header(3, av_audio++, address, rate, 2, size);
    av_payload(address, size);
    staging_enqueue = 0;
}

static void av_consumed(uint32_t address, uint32_t offset, uint32_t size, const unsigned char *actual)
{
    play_event("span", size);
    if (!av_enabled())
        return;
    if (!av_pending || address != av_address[av_head] || offset != av_read[av_head] ||
            offset > av_length[av_head] || size > av_length[av_head] - offset || !size || (offset | size) % 4 ||
            actual != (const unsigned char *)av_ram(address + offset, size))
        av_fail("AI span outside accepted FIFO");
    if (played_file)
        play_payload(address, offset, size, (const uint32_t *)actual);
    else if (memcmp(actual, av_queued[av_head] + offset/4, size))
        av_fail("AI consumption differs from accepted buffer");
    av_read[av_head] += size;
    if (av_read[av_head] == av_length[av_head]) {
        av_head ^= 1;
        --av_pending;
    }
}

/* The core has released RDRAM by shutdown. Footer fields are counts only. */
__attribute__((destructor)) static void av_finish(void)
{
    play_finish();
    if (av_file) {
        uint32_t end[] = {htonl(255), htonl(av_fields + av_audio), 0, 0, 0, 0,
                          htonl(av_fields), htonl(av_audio), 0};
        av_write(end, sizeof(end));
        if (gzclose(av_file) != Z_OK) {
            fprintf(stderr, "US output capture: close failed\n");
            _Exit(97);
        }
    }
}
