/* The game's side of the live audio pipe for tests/test_live_audio.py on
   Windows: host_liveAudio of src/platform/host_win32.c on PORT_LIVE_AUDIO_FD, as
   src/platform/sp.c calls it. Each stdin line is one command:
     send RATE BYTES COUNT PACE_MS   send COUNT packets, PACE_MS apart
   and the answer on stdout is "sent COUNT ahead A", with A the last device
   state that the helper reported. Packet n of a run holds the 16-bit word n
   in every sample, so a merged or split packet changes the helper's counts.
   EOF on stdin closes the pipe. */
#include "port/host.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    static unsigned char samples[0x40000];
    const char *value = host_getenv("PORT_LIVE_AUDIO_FD");
    if (!value) {
        fprintf(stderr, "live_audio_sender: PORT_LIVE_AUDIO_FD is not set\n");
        return 2;
    }
    int fd = (int)port_parseUnsigned(value);
    int ahead = 0;
    unsigned number = 0;
    char line[128];
    while (fgets(line, sizeof(line), stdin)) {
        unsigned rate, bytes, count, pace;
        if (sscanf(line, "send %u %u %u %u", &rate, &bytes, &count, &pace) != 4 || bytes > sizeof(samples) ||
            bytes % 4) {
            fprintf(stderr, "live_audio_sender: bad command %s", line);
            return 2;
        }
        unsigned long long next = host_nanoseconds();
        for (unsigned i = 0; i < count; i++, number++) {
            for (unsigned j = 0; j < bytes; j += 2) {
                samples[j] = (unsigned char)(number >> 8);
                samples[j + 1] = (unsigned char)number;
            }
            ahead = host_liveAudio(fd, rate, samples, bytes, ahead);
            next += pace * 1000000ULL;
            if (pace) host_sleepUntil(next);
        }
        printf("sent %u ahead %d\n", count, ahead);
        fflush(stdout);
    }
    host_fileClose(fd);
    return 0;
}
