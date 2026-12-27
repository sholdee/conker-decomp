/* What the port was built with. The tests print it, so a log shows the compiler and the pointer size. */
#include "port/buildinfo.h"

#include <stdio.h>

const char *port_buildinfo(void) {
    static char text[128];
#if defined(__clang__)
    const char *compiler = "clang " __clang_version__;
#elif defined(__GNUC__)
    const char *compiler = "gcc " __VERSION__;
#else
    const char *compiler = "unknown compiler";
#endif
    snprintf(text, sizeof(text), "%s, %u-bit pointers", compiler, (unsigned)(sizeof(void *) * 8));
    return text;
}
