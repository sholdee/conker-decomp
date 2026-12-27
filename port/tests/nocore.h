/* For a test child that stops on purpose: a named stop (port_fatal) aborts, and the kernel would write a core file
   of the child (systemd-coredump keeps them in /var/lib/systemd/coredump). The stop is the expected result, so the
   child sets its core size limit to 0 first. Only the child changes: a test that crashes by mistake still writes
   its core file. */
#ifndef PORT_TESTS_NOCORE_H
#define PORT_TESTS_NOCORE_H

#include <sys/resource.h>

static void test_noCoreFile(void) {
    struct rlimit none = {0, 0};
    setrlimit(RLIMIT_CORE, &none);
}

#endif
