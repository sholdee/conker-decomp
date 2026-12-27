/*
 * The native movie version of free play. It is apart from oracle.c because sp.c reads it too (the audio inputs of
 * version 6), and a test program that links sp.c without the oracle's link wraps must not pull in oracle.c.
 */
#include "port/host.h"
#include "port/oracle.h"

/* Free play: the native movie version whose behavior the game has (port/oracle/native_movie.py, check_version). The
   launcher gives it in PORT_LIVE_MOVIE_VERSION: the current version for ordinary play and a new recording, and the
   movie's own version for a replay or a recovery, so that an old movie replays with the behavior that it was recorded
   with. Without the variable the game has the behavior of the oldest version: 0. */
unsigned port_movieVersion(void) {
    static int known;
    static unsigned version;
    if (!known) {
        const char *value = host_getenv("PORT_LIVE_MOVIE_VERSION");
        version = value != NULL ? (unsigned)port_parseUnsigned(value) : 0;
        known = 1;
    }
    return version;
}
