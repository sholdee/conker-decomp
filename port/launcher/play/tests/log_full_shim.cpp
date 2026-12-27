/* A full disk for the start log only, at a line chosen by its text (start_play.py, Linux, LD_PRELOAD).
 *
 * The start log is the file "LOGS/YYYYMMDD-HHMMSS-PID.txt" under the folder in LOG_FULL_FOLDER. For it, fstat gives
 * st_blksize 2, so the start role's buffer (BufferedWriter, sized by st_blksize) holds at most 2 bytes and each line
 * goes to the file in the write() calls of its own log write. The first write() whose bytes hold the text in
 * LOG_FULL_AT fails with ENOSPC, as every later write() to the log does: that line is the one whose log write fails,
 * whatever the lengths of the lines and paths before it. Every other file is written as usual. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

int full;

int is_log(int fd) {
    const char *folder = getenv("LOG_FULL_FOLDER");
    char link[64], path[4096];
    if (!folder || fd < 0) return 0;
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, path, sizeof path - 1);
    if (n <= 0) return 0;
    path[n] = 0;
    size_t len = static_cast<size_t>(n), prefix = strlen(folder);
    return len > prefix + 4 && !strncmp(path, folder, prefix) && path[prefix] == '/' &&
           !strchr(path + prefix + 1, '/') && !strcmp(path + len - 4, ".txt") && !strstr(path + prefix, "crash");
}

int holds(const void *data, size_t size, const char *text) {
    return text && *text && memmem(data, size, text, strlen(text)) != nullptr;
}

}  // namespace

extern "C" ssize_t write(int fd, const void *data, size_t size) {
    static ssize_t (*real)(int, const void *, size_t);
    if (!real) real = reinterpret_cast<ssize_t (*)(int, const void *, size_t)>(dlsym(RTLD_NEXT, "write"));
    if (size && is_log(fd)) {
        if (!full && holds(data, size, getenv("LOG_FULL_AT"))) full = 1;
        if (full) {
            errno = ENOSPC;
            return -1;
        }
    }
    return real(fd, data, size);
}

extern "C" int fstat(int fd, struct stat *info) noexcept {
    static int (*real)(int, struct stat *);
    if (!real) real = reinterpret_cast<int (*)(int, struct stat *)>(dlsym(RTLD_NEXT, "fstat"));
    int result = real(fd, info);
    if (result == 0 && is_log(fd)) info->st_blksize = 2;
    return result;
}

extern "C" int fstat64(int fd, struct stat64 *info) noexcept {
    static int (*real)(int, struct stat64 *);
    if (!real) real = reinterpret_cast<int (*)(int, struct stat64 *)>(dlsym(RTLD_NEXT, "fstat64"));
    int result = real(fd, info);
    if (result == 0 && is_log(fd)) info->st_blksize = 2;
    return result;
}
