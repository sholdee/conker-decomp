/* A full disk for chosen files (disk_full.py, by LD_PRELOAD: Linux, and the Unix side of Wine).
 *
 * DISK_FULL holds one rule for each line, "FLAG|PATTERN|ROOM|LEFT". While FLAG exists (the test or the fake game makes
 * and removes it), the disk is full for each regular file whose path holds PATTERN: ROOM more bytes fit, and a write
 * that is longer gives a short count, as a real disk does. Then write() fails with ENOSPC. An empty ROOM fails no
 * write. LEFT, if it is not empty, is the free space that statvfs(), or fstatfs() in Wine, gives for a path that holds
 * PATTERN.
 * DISK_QUOTA is "FLAG|LIMIT|BYTES|FOLDER|FOLDER...": while FLAG exists, all files below the folders share one small
 * disk with blocks of 4 KiB. BYTES more fit from the first look on (the file LIMIT keeps the end for all processes). A
 * write takes the blocks that the file needs new, and a removed, renamed-over or emptied file gives its blocks back.
 * DISK_HANG is "FLAG|SECONDS|CALL|PATTERN|SIGNAL": while FLAG exists, CALL (statvfs, write, ftruncate or close) waits
 * that long for a path that holds PATTERN, as for a drive that does not answer. The first one sends SIGNAL (a number,
 * 0: none) to its own process when it starts to wait.
 * DISK_TRIES names a file that gets "hang SECONDS" for each such wait, "save SECONDS" for each write to the save's new
 * file, also one that fails, and "last SECONDS" for each new handler of SIGINT, with the time of the clock. The save
 * takes SIGINT when the wait for its last write starts, and gives it back after it (save/player_save.cpp finish()).
 * DISK_HIDDEN: the free space of DISK_QUOTA does not show in statvfs(), as for a player's own quota.
 * DISK_THREAD names a flag: while it exists, the first new thread of each process fails with EAGAIN.
 * DISK_CLOSE is a part of a path: close() of such a file closes it and gives ENOSPC, as a disk on a network can do.
 * DISK_LOG names a file that gets the name of each file at its first write and at each change to another file, so that
 * the test sees the order of the writes. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>

namespace {

constexpr int RULES = 8;
struct Rule {
    char flag[1024], pattern[256];
    bool fails, leaves;
    long room, left;
} rules[RULES];
int count = -1;
char last[4096];
pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

void load() {
    if (count >= 0) return;
    count = 0;
    const char *text = getenv("DISK_FULL");
    while (text && *text && count < RULES) {
        Rule &rule = rules[count];
        char room[32] = "", left[32] = "";
        const char *end = strchr(text, '\n');
        const size_t size = end ? size_t(end - text) : strlen(text);
        char line[2048];
        snprintf(line, sizeof line, "%.*s", int(size), text);
        char *at = line;
        char *fields[4] = {rule.flag, rule.pattern, room, left};
        const size_t sizes[4] = {sizeof rule.flag, sizeof rule.pattern, sizeof room, sizeof left};
        for (int i = 0; i < 4 && at; i++) snprintf(fields[i], sizes[i], "%s", strsep(&at, "|"));
        rule.fails = *room;
        rule.leaves = *left;
        rule.room = atol(room);
        rule.left = atol(left);
        count++;
        text = end ? end + 1 : nullptr;
    }
}

// The rule that is active for this path, with a write to fail (or with free space to give).
Rule *active(const char *path, bool space) {
    load();
    for (int i = 0; i < count; i++)
        if ((space ? rules[i].leaves : rules[i].fails) && strstr(path, rules[i].pattern) &&
            access(rules[i].flag, F_OK) == 0)
            return &rules[i];
    return nullptr;
}

void note(const char *path) {
    const char *log = getenv("DISK_LOG");
    if (!log || !strcmp(last, path)) return;
    snprintf(last, sizeof last, "%s", path);
    const int fd = open(log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
    if (fd < 0) return;
    dprintf(fd, "%s\n", path);
    close(fd);
}

void tried(const char *what) {
    const char *log = getenv("DISK_TRIES");
    const int fd = log ? open(log, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666) : -1;
    if (fd < 0) return;
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    dprintf(fd, "%s %.3f\n", what, double(now.tv_sec) + double(now.tv_nsec) / 1e9);
    close(fd);
}

// DISK_HANG.
void hang(const char *call, const char *path) {
    const char *text = getenv("DISK_HANG");
    if (!text || !*text) return;
    char line[8192];
    snprintf(line, sizeof line, "%s", text);
    char *at = line;
    const char *flag = strsep(&at, "|"), *seconds = strsep(&at, "|"), *name = strsep(&at, "|"),
               *pattern = strsep(&at, "|");
    if (!at || strcmp(name, call) || !strstr(path, pattern) || access(flag, F_OK) != 0) return;
    static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER;
    static bool sent = false;
    pthread_mutex_lock(&once);
    const int number = sent ? 0 : atoi(at);
    sent = true;
    pthread_mutex_unlock(&once);
    tried("hang");
    if (number) kill(getpid(), number);
    // A signal's handler ends one sleep only.
    struct timespec rest = {atoi(seconds), 0};
    while (nanosleep(&rest, &rest) != 0 && errno == EINTR) {
    }
}

void hang(const char *call, int fd) {
    if (!getenv("DISK_HANG")) return;
    char link[64], path[4096];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t n = readlink(link, path, sizeof path - 1);
    if (n <= 0) return;
    path[n] = 0;
    hang(call, path);
}

// DISK_QUOTA.
constexpr long long BLOCK = 4096;
long long blocks(long long size) { return (size + BLOCK - 1) / BLOCK; }

long long used(const char *folder) {
    DIR *open = opendir(folder);
    if (!open) return 0;
    long long sum = 1;  // the folder itself
    while (const dirent *entry = readdir(open)) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char path[4096];
        struct stat info;
        if (snprintf(path, sizeof path, "%s/%s", folder, entry->d_name) >= int(sizeof path) || lstat(path, &info) != 0)
            continue;
        sum += S_ISDIR(info.st_mode) ? used(path) : S_ISREG(info.st_mode) ? blocks(info.st_size) : 0;
    }
    closedir(open);
    return sum;
}

// The small disk of a path: its free blocks, or -1 if the path is on another disk. The lock stays until the object goes.
struct Quota {
    int lock = -1;
    long long left = -1;
    // above: a folder on the way to one that does not exist yet is on the small disk too (statvfs).
    explicit Quota(const char *path, bool above = false) {
        const char *text = getenv("DISK_QUOTA");
        if (!text || !*text) return;
        char line[8192];
        snprintf(line, sizeof line, "%s", text);
        char *at = line;
        const char *flag = strsep(&at, "|"), *limit = strsep(&at, "|"), *bytes = strsep(&at, "|"), *folders[8];
        int n = 0;
        bool here = false;
        while (at && n < 8) {
            const char *folder = folders[n++] = strsep(&at, "|");
            const size_t size = strlen(folder);
            const size_t whole = strlen(path);
            here = here || (!strncmp(path, folder, size) && (!path[size] || path[size] == '/')) ||
                   (above && !strncmp(path, folder, whole) && folder[whole] == '/' && access(folder, F_OK) != 0);
        }
        if (!here || access(flag, F_OK) != 0) return;
        lock = open(limit, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
        if (lock < 0 || flock(lock, LOCK_EX) != 0) return;
        long long sum = 0, end = 0;
        for (int i = 0; i < n; i++) sum += used(folders[i]);
        if (pread(lock, &end, sizeof end, 0) != sizeof end) {
            end = sum + atoll(bytes) / BLOCK;
            if (pwrite(lock, &end, sizeof end, 0) != sizeof end) abort();
        }
        left = end > sum ? end - sum : 0;
    }
    ~Quota() {
        if (lock >= 0) close(lock);
    }
};

}  // namespace

extern "C" ssize_t write(int fd, const void *data, size_t size) {
    static ssize_t (*real)(int, const void *, size_t);
    if (!real) real = reinterpret_cast<ssize_t (*)(int, const void *, size_t)>(dlsym(RTLD_NEXT, "write"));
    struct stat info;
    hang("write", fd);
    if ((!getenv("DISK_FULL") && !getenv("DISK_QUOTA")) || !size || fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) return real(fd, data, size);
    char link[64], path[4096];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t n = readlink(link, path, sizeof path - 1);
    if (n <= 0) return real(fd, data, size);
    path[n] = 0;
    if (const char *log = getenv("DISK_LOG"); log && !strcmp(path, log)) return real(fd, data, size);
    if (strstr(path, "sloprano64-us.eep.tmp")) tried("save");
    pthread_mutex_lock(&mutex);
    if (Rule *rule = active(path, false)) {
        if (rule->room <= 0) {
            pthread_mutex_unlock(&mutex);
            errno = ENOSPC;
            return -1;
        }
        if (long(size) > rule->room) size = size_t(rule->room);
        rule->room -= long(size);
    } else {
        note(path);
    }
    pthread_mutex_unlock(&mutex);
    const Quota quota(path);
    if (quota.left >= 0) {
        fstat(fd, &info);
        const long long from = fcntl(fd, F_GETFL) & O_APPEND ? info.st_size : lseek(fd, 0, SEEK_CUR);
        if (from > (1LL << 40)) return real(fd, data, size);  // no such file: the file system itself must refuse it
        const long long room = (blocks(info.st_size) + quota.left) * BLOCK - from;
        if (room <= 0) {
            errno = ENOSPC;
            return -1;
        }
        if (static_cast<long long>(size) > room) size = size_t(room);
    }
    return real(fd, data, size);
}

extern "C" int ftruncate(int fd, off_t size) noexcept {
    static int (*real)(int, off_t);
    if (!real) real = reinterpret_cast<int (*)(int, off_t)>(dlsym(RTLD_NEXT, "ftruncate"));
    hang("ftruncate", fd);
    return real(fd, size);
}

extern "C" int pthread_create(pthread_t *thread, const pthread_attr_t *how, void *(*run)(void *), void *data) noexcept {
    static int (*real)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
    if (!real) real = reinterpret_cast<decltype(real)>(dlsym(RTLD_NEXT, "pthread_create"));
    static bool failed = false;
    if (const char *flag = getenv("DISK_THREAD"); flag && !failed && access(flag, F_OK) == 0) {
        failed = true;
        tried("thread");
        return EAGAIN;
    }
    return real(thread, how, run, data);
}

extern "C" int sigaction(int number, const struct sigaction *now, struct sigaction *before) noexcept {
    static int (*real)(int, const struct sigaction *, struct sigaction *);
    if (!real) real = reinterpret_cast<decltype(real)>(dlsym(RTLD_NEXT, "sigaction"));
    if (number == SIGINT && now && now->sa_handler != SIG_DFL && now->sa_handler != SIG_IGN) tried("last");
    return real(number, now, before);
}

extern "C" int close(int fd) {
    static int (*real)(int);
    if (!real) real = reinterpret_cast<int (*)(int)>(dlsym(RTLD_NEXT, "close"));
    hang("close", fd);
    const char *pattern = getenv("DISK_CLOSE");
    char link[64], path[4096];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t n = pattern && *pattern ? readlink(link, path, sizeof path - 1) : -1;
    const bool write = n > 0 && (fcntl(fd, F_GETFL) & O_ACCMODE) != O_RDONLY;
    const int result = real(fd);
    if (n <= 0) return result;
    path[n] = 0;
    if (!write || !strstr(path, pattern)) return result;
    errno = ENOSPC;
    return -1;
}

extern "C" int statvfs(const char *path, struct statvfs *info) noexcept {
    static int (*real)(const char *, struct statvfs *);
    if (!real) real = reinterpret_cast<int (*)(const char *, struct statvfs *)>(dlsym(RTLD_NEXT, "statvfs"));
    hang("statvfs", path);
    const int result = real(path, info);
    char whole[4096];
    if (result != 0 || !getenv("DISK_FULL") || !realpath(path, whole)) return result;
    pthread_mutex_lock(&mutex);
    if (const Rule *rule = active(whole, true)) {
        info->f_bavail = info->f_bfree = fsblkcnt_t(rule->left) / info->f_frsize;
    }
    pthread_mutex_unlock(&mutex);
    if (getenv("DISK_HIDDEN")) return result;
    if (const Quota quota(whole, true); quota.left >= 0)
        info->f_bavail = info->f_bfree = fsblkcnt_t(quota.left * BLOCK) / info->f_frsize;
    return result;
}

namespace {

// Wine: GetDiskFreeSpaceEx (ntdll's NtQueryVolumeInformationFile). Wine's builds call one of the two names.
template <typename Info> int file_system(const char *name, int fd, Info *info) {
    const auto real = reinterpret_cast<int (*)(int, Info *)>(dlsym(RTLD_NEXT, name));
    const int result = real(fd, info);
    char link[64], path[4096];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t n = result == 0 && getenv("DISK_FULL") ? readlink(link, path, sizeof path - 1) : -1;
    if (n <= 0) return result;
    path[n] = 0;
    pthread_mutex_lock(&mutex);
    if (const Rule *rule = active(path, true)) {
        info->f_bavail = info->f_bfree = decltype(info->f_bfree)(rule->left) / decltype(info->f_bfree)(info->f_bsize);
    }
    pthread_mutex_unlock(&mutex);
    if (const Quota quota(path, true); quota.left >= 0)
        info->f_bavail = info->f_bfree = decltype(info->f_bfree)(quota.left * BLOCK) / decltype(info->f_bfree)(info->f_bsize);
    return result;
}

}  // namespace

extern "C" int fstatfs(int fd, struct statfs *info) noexcept { return file_system("fstatfs", fd, info); }
extern "C" int fstatfs64(int fd, struct statfs64 *info) noexcept { return file_system("fstatfs64", fd, info); }
