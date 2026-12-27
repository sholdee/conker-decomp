/* Native oracle journals can cross the signed 32-bit file offset boundary. */
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "port/host.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    char path[] = "test-host-file-XXXXXX";
    const char marker[] = "NVO1-ends";
    char result[sizeof(marker)];
    const off_t pos = (off_t)INT32_MAX - 3;
    int fd = mkstemp(path);
    int ok;

    if (fd < 0) return 1;
    close(fd);
    fd = host_fileOpen(path, 1);
    ok = fd >= 0 && lseek(fd, pos, SEEK_SET) == pos &&
         host_fileWrite(fd, marker, sizeof(marker)) == sizeof(marker);
    if (fd >= 0) host_fileClose(fd);
    fd = host_fileOpen(path, 0);
    ok = ok && fd >= 0 && lseek(fd, pos, SEEK_SET) == pos &&
         host_fileRead(fd, result, sizeof(result)) == sizeof(result) &&
         !memcmp(result, marker, sizeof(marker));
    if (fd >= 0) host_fileClose(fd);
    unlink(path);
    return ok ? 0 : 1;
}
