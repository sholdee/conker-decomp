#include "port/host.h"
#include "port/oracle.h"

/* No sound bank record for a fetch: a counted port edit of audio_fetchBank calls it (audiomgr.c). Without a replay the
   fetch returns NULL, as on the N64. The slot keeps its ROM reference, and the sound player or the sequencer tries the
   fetch again 33 ms later. The line in the log also shows a build whose bank lists are wrong:
   tests/romdata_boot_check.py fails on it. */
void port_bankExhausted(u32 romRef) {
    static int logged;
    if (port_replayActive()) {
        port_fatal("check: audio_fetchBank: no free bank record and none to reuse, for ROM reference 0x%08X"
                   ". A replay stops here; ordinary play goes on", (unsigned)romRef);
    }
    if (!logged) {
        logged = 1;
        port_log("audio_fetchBank: no free bank record for ROM reference 0x%08X, so the sound waits", (unsigned)romRef);
    }
}
