/* Run a real M_AUDTASK. The observer reads its stereo buffer inside the SP event. */
#include <ultra64.h>
#include "conker/mp3.h"
#include "port/host.h"
#include "port/audiomixer.h"
#include "port/memory.h"
#include "port/os.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

s32 osTvType;
StreamVoice gStreamVoice;
static unsigned char *const ram = (unsigned char *)(uintptr_t)(PORT_H + PORT_RAM_BASE);
static int completed;
static unsigned char want[736];

/* This executable submits only audio tasks. */
void port_pictureTask(const OSTask *task) {
    (void)task;
    port_fatal("audio task sent to graphics");
}

void port_postEvent(OSEvent event) {
    if (event == OS_EVENT_SP && !memcmp(ram + 0x1000, want, sizeof(want))) {
        completed++;
    }
}

int main(void) {
    OSTask task = {0};
    unsigned char init[0x800] = {0};
    /* Convert the first 368 bytes of boot data in the workspace to the right
       channel. The two unaligned load operands select the aligned DMA bases. */
    unsigned words[][2] = {
        {0x0a000000, 0x06500170}, {0x041704e3, 0x00000405},
        {0x020004e5, 0x00000003}, {0x0d000000, 0xdeadbeef},
        {0x062e0002, 0x00001006},
    };
    unsigned i;
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "audio test RAM");
    for (i = 0; i < 368; i++) {
        unsigned sampleByte = 4 * (i / 2) + (i & 1);
        ram[0x400+i] = (unsigned char)(7*i + 0x39);
        init[0x500+i] = (unsigned char)(11*i + 0xb2);
        want[sampleByte] = i >= 5 && i < 21 ? 0 : ram[0x400+i];
        want[sampleByte+2] = init[0x500+i];
    }
    task.t.type = M_AUDTASK;
    task.t.data_ptr = (u64 *)(void *)words;
    task.t.data_size = sizeof(words);
    task.t.ucode_data = (u64 *)(void *)init;
    task.t.ucode_data_size = sizeof(init);
    osSpTaskLoad(&task);
    osSpTaskStartGo(&task);
    port_rspFinish();
    if (completed != 1) {
        fprintf(stderr, "SP completion did not see the expected stereo PCM\n");
        return 1;
    }
    /* Clang Debug places the native decoder ring more than 16 MiB above KSEG0.
       The command carries its full physical address; the low 24 bits alias RDRAM. */
    unsigned mapping = PORT_RAM_BASE + 0x01200000;
    host_mapFixed(mapping, 0x10000, 3, "audio test decoder");
    gStreamVoice.decoder = port_hostPtr(mapping);
    unsigned char *block = gStreamVoice.decoder->outBuf[0];
    memcpy(block, ram + 0x400, 368);
    words[1][1] = (unsigned)(uintptr_t)block - PORT_RAM_BASE;
    osSpTaskLoad(&task);
    osSpTaskStartGo(&task);
    port_rspFinish();
    if (completed != 2) {
        fprintf(stderr, "SP used an aliased address for the native decoder ring\n");
        return 1;
    }
    struct PortAudioMixer mixer = {0};
    static const struct {
        unsigned w0, w1;
        enum AudioResult status;
    } invalid[] = {
        {0xff000000, 0, AUDIO_OPCODE}, {0x06008000, PORT_RAM_SIZE, AUDIO_RANGE},
        {0x06010a98, 0, AUDIO_RANGE}, {0x04009000, 0, AUDIO_RANGE},
        {0x0a000a90, 0x00020020, AUDIO_RANGE}, {0x0c004000, 0x000204e0, AUDIO_MIX_ALIGNMENT},
    };
    for (unsigned j = 0; j < sizeof(invalid) / sizeof(invalid[0]); j++) {
        if (port_audioCommand(&mixer, ram, PORT_RAM_SIZE, invalid[j].w0, invalid[j].w1, 0xff) != invalid[j].status) {
            fprintf(stderr, "unexpected status for %08x %08x\n", invalid[j].w0, invalid[j].w1);
            return 1;
        }
    }
    return 0;
}
