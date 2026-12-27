/* The same pipe ends, sizes and environment values as tools/oschannel.py. */
#include "port/host.h"
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define REQUIRE(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s failed (Windows error %lu)\n", __LINE__, #expr, GetLastError()); \
    exit(1); \
} } while (0)

/* Wine accepts long names without a prefix. Inspect the name at _wopen,
   then read the real locked file. Only the UNC case has no backing share. */
static const WCHAR *expectedPath;

static int openSeed(const WCHAR *path, int flags) {
    REQUIRE(expectedPath);
    if (wcscmp(path, expectedPath)) {
        fprintf(stderr, "_wopen received %ls, expected %ls\n", path, expectedPath);
        exit(1);
    }
    expectedPath = NULL;
    if (!wcsncmp(path, L"\\\\?\\UNC\\", 8)) return -1;
    return _wopen(path, flags);
}

#define _wopen openSeed
#include "../src/platform/host_win32.c"
#undef _wopen

static HANDLE channel(const char *key, DWORD mode, DWORD size, HANDLE *child) {
    char name[128], number[32];
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    snprintf(name, sizeof(name), "\\\\.\\pipe\\test-%lu-%s", GetCurrentProcessId(), key);
    HANDLE peer = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   mode | PIPE_REJECT_REMOTE_CLIENTS, 1, size, size, 0, NULL);
    REQUIRE(peer != INVALID_HANDLE_VALUE);
    *child = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, 0, NULL);
    REQUIRE(*child != INVALID_HANDLE_VALUE);
    snprintf(number, sizeof(number), "%llu", (unsigned long long)(uintptr_t)*child);
    REQUIRE(_putenv_s(key, number) == 0);
    return peer;
}

static int descriptor(const char *name) {
    const char *value = host_getenv(name);
    REQUIRE(value != NULL);
    return (int)port_parseUnsigned(value);
}

static void sendByte(HANDLE pipe, unsigned char value) {
    DWORD n;
    REQUIRE(WriteFile(pipe, &value, 1, &n, NULL) && n == 1);
}

static DWORD queued(HANDLE pipe) {
    DWORD bytes;
    REQUIRE(PeekNamedPipe(pipe, NULL, 0, NULL, &bytes, NULL));
    return bytes;
}

static void packet(HANDLE pipe, unsigned rate, const void *samples, unsigned bytes) {
    unsigned char data[4096];
    DWORD n;
    REQUIRE(ReadFile(pipe, data, sizeof(data), &n, NULL));
    REQUIRE(n == sizeof(rate) + bytes);
    REQUIRE(!memcmp(data, &rate, sizeof(rate)));
    REQUIRE(!memcmp(data + sizeof(rate), samples, bytes));
}

static void audio(void) {
    HANDLE client;
    HANDLE peer = channel("PORT_LIVE_AUDIO_FD", PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, 16384, &client);
    unsigned char samples[736 * 4] = {10, 13, 26, 255};
    int fd = descriptor("PORT_LIVE_AUDIO_FD");
    REQUIRE(_get_osfhandle(fd) == (intptr_t)client);
    sendByte(peer, 1);
    REQUIRE(host_liveAudio(fd, 22018, samples, sizeof(samples), 0) == 1);
    REQUIRE(host_liveAudio(fd, 22020, samples, 552 * 4, 1) == 1);
    packet(peer, 22018, samples, sizeof(samples));
    packet(peer, 22020, samples, 552 * 4);
    REQUIRE(!queued(peer));

    /* Leave the reader idle. The first write that adds no bytes must drop
       the entire packet. A blocking writer times out in CTest. */
    unsigned accepted = 0;
    for (;;) {
        DWORD before = queued(peer);
        REQUIRE(host_liveAudio(fd, 22018 + accepted, samples, sizeof(samples), 1) == 1);
        DWORD after = queued(peer);
        if (before == after) break;
        REQUIRE(after - before == sizeof(unsigned) + sizeof(samples));
        REQUIRE(++accepted < 256);
    }
    REQUIRE(accepted > 0);
    sendByte(peer, 1);
    sendByte(peer, 0);
    REQUIRE(host_liveAudio(fd, 32000, samples, sizeof(samples), 1) == 0);
    for (unsigned i = 0; i < accepted; i++)
        packet(peer, 22018 + i, samples, sizeof(samples));
    REQUIRE(!queued(peer));
    REQUIRE(host_liveAudio(fd, 44100, samples, sizeof(samples), 0) == 0);
    packet(peer, 44100, samples, sizeof(samples));
    REQUIRE(CloseHandle(peer));
    REQUIRE(host_liveAudio(fd, 22018, samples, sizeof(samples), 1) == 0);
    host_fileClose(fd);
    printf("liveaudio: %u packets fit, two dropped, next packet intact\n", accepted);
}

static const unsigned char word[] = {0, 10, 13, 26};
static const unsigned char block[] = {26, 13, 10, 0, 26, 255, 10, 13, 0};

static void uncPaths(void) {
    WCHAR path[512], extended[512];
    int n = swprintf(path, ARRAYSIZE(path), L"\\\\server\\share\\%0128u/old/.././%0128u\\start.eep", 1u, 2u);
    REQUIRE(n > MAX_PATH && (size_t)n < ARRAYSIZE(path));
    n = swprintf(extended, ARRAYSIZE(extended), L"\\\\?\\UNC\\server\\share\\%0128u\\%0128u\\start.eep", 1u, 2u);
    REQUIRE(n > MAX_PATH && (size_t)n < ARRAYSIZE(extended));
    REQUIRE(SetEnvironmentVariableW(L"PORT_LIVE_EEPROM", path));
    expectedPath = extended;
    REQUIRE(host_fileOpen(host_getenv("PORT_LIVE_EEPROM"), 0) == -1 && !expectedPath);
    REQUIRE(SetEnvironmentVariableW(L"PORT_LIVE_EEPROM", extended));
    expectedPath = extended;
    REQUIRE(host_fileOpen(host_getenv("PORT_LIVE_EEPROM"), 0) == -1 && !expectedPath);
}

static void child(void) {
    host_threadsInit();
    int pad = descriptor("PORT_LIVE_PAD_FD");
    int video = descriptor("PORT_LIVE_VIDEO_FD");
    int save = descriptor("PORT_LIVE_SAVE_FD");
    REQUIRE(pad != video && pad == descriptor("PORT_LIVE_PAD_FD"));
    REQUIRE(save != pad && save != video && save == descriptor("PORT_LIVE_SAVE_FD"));
    const char *path = host_getenv("PORT_LIVE_EEPROM");
    REQUIRE(path != NULL);
    static WCHAR extended[32768] = L"\\\\?\\";
    DWORD len = GetEnvironmentVariableW(L"PORT_LIVE_EEPROM", extended + 4, ARRAYSIZE(extended) - 4);
    REQUIRE(len > MAX_PATH && len < ARRAYSIZE(extended) - 4);
    expectedPath = extended;
    int seed = host_fileOpen(path, 0);
    REQUIRE(!expectedPath);
    unsigned char image[2048], input[4];
    REQUIRE(seed >= 0 && host_fileRead(seed, image, sizeof(image)) == sizeof(image));
    host_fileClose(seed);
    REQUIRE(host_fileRead(pad, input, sizeof(input)) == sizeof(input));
    REQUIRE(!memcmp(input, word, sizeof(word)));
    REQUIRE(host_fileWrite(video, input, sizeof(input)) == sizeof(input));
    REQUIRE(host_fileWrite(save, block, sizeof(block)) == sizeof(block)); /* cont.c: a written EEPROM block */
    REQUIRE(host_fileWrite(pad, image, sizeof(image)) == sizeof(image));
    /* The menu can quit with a controller read still outstanding. */
    host_fileRead(pad, input, sizeof(input));
    exit(1);
}

static void channels(void) {
    HANDLE a, b, c, d;
    HANDLE pad = channel("PORT_LIVE_PAD_FD", PIPE_TYPE_BYTE, 65536, &a);
    HANDLE video = channel("PORT_LIVE_VIDEO_FD", PIPE_TYPE_BYTE, 1 << 20, &b);
    HANDLE quit = channel("PORT_LIVE_QUIT_FD", PIPE_TYPE_BYTE, 65536, &c);
    HANDLE save = channel("PORT_LIVE_SAVE_FD", PIPE_TYPE_BYTE, 65536, &d);
    /* Wine can reject non-ASCII filenames. Test the wide lookup separately
       and use a real locked file for the child, as in test_host_create. */
    REQUIRE(SetEnvironmentVariableW(L"PORT_LIVE_EEPROM", L"\u65e5\\start.eep"));
    const char *wide = host_getenv("PORT_LIVE_EEPROM");
    REQUIRE(wide && !strcmp(wide, "\xe6\x97\xa5\\start.eep"));
    /* The launcher can lock a long path and pass it without the extended
       prefix. Keep each component within the file system's own limit. */
    static WCHAR path[32768] = L"\\\\?\\";
    DWORD len = GetCurrentDirectoryW(ARRAYSIZE(path) - 4, path + 4);
    REQUIRE(len && len < ARRAYSIZE(path) - 4 && path[5] == L':');
    if (path[4 + len - 1] == L'\\') len--;
    size_t left = ARRAYSIZE(path) - 4 - len;
    int added = swprintf(path + 4 + len, left, L"\\test-%0128lu-%lu\\%0128u-start.eep",
                         GetCurrentProcessId(), GetTickCount(), 0u);
    REQUIRE(added > 0 && (size_t)added < left && wcslen(path + 4) > MAX_PATH);
    WCHAR *end = wcsrchr(path, L'\\');
    *end = L'\0';
    REQUIRE(CreateDirectoryW(path, NULL));
    *end = L'\\';
    unsigned char image[2048], copy[2048], input[4];
    for (unsigned i = 0; i < sizeof(image); i++) image[i] = (unsigned char)i;
    DWORD n;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    REQUIRE(WriteFile(file, image, sizeof(image), &n, NULL) && n == sizeof(image));
    REQUIRE(CloseHandle(file));
    HANDLE lock = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    REQUIRE(lock != INVALID_HANDLE_VALUE && SetEnvironmentVariableW(L"PORT_LIVE_EEPROM", path + 4));
    REQUIRE(_putenv_s("PORT_ORACLE_REPLAY", "hidden") == 0);
    REQUIRE(!host_getenv("PORT_LIVE_PAD_FD") && !host_getenv("PORT_LIVE_EEPROM") &&
            !host_getenv("PORT_LIVE_QUIT_FD") && !host_getenv("PORT_LIVE_SAVE_FD"));
    REQUIRE(_putenv_s("PORT_ORACLE_REPLAY", "") == 0);
    REQUIRE(_putenv_s("PORT_ORACLE_AV_OUT", "hidden") == 0);
    REQUIRE(!host_getenv("PORT_LIVE_VIDEO_FD") && !host_getenv("PORT_LIVE_QUIT_FD"));
    REQUIRE(_putenv_s("PORT_ORACLE_AV_OUT", "") == 0);

    static WCHAR exe[32768];
    WCHAR command[] = L"test_livechannels child";
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process;
    DWORD length = GetModuleFileNameW(NULL, exe, ARRAYSIZE(exe));
    REQUIRE(length && length < ARRAYSIZE(exe));
    REQUIRE(CreateProcessW(exe, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process));
    CloseHandle(process.hThread);
    CloseHandle(a);
    CloseHandle(b);
    CloseHandle(c);
    CloseHandle(d);
    REQUIRE(WriteFile(pad, word, sizeof(word), &n, NULL) && n == sizeof(word));
    REQUIRE(ReadFile(video, input, sizeof(input), &n, NULL) && n == sizeof(input));
    REQUIRE(!memcmp(input, word, sizeof(word)));
    REQUIRE(ReadFile(pad, copy, sizeof(copy), &n, NULL) && n == sizeof(copy));
    REQUIRE(!memcmp(copy, image, sizeof(image)));
    REQUIRE(WriteFile(quit, "quit", 4, &n, NULL) && n == 4);
    REQUIRE(WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0);
    DWORD status;
    REQUIRE(GetExitCodeProcess(process.hProcess, &status) && status == 0);
    CloseHandle(process.hProcess);
    /* The written block is still there after the game ended. */
    REQUIRE(ReadFile(save, copy, sizeof(copy), &n, NULL) && n == sizeof(block) && !memcmp(copy, block, n));
    REQUIRE(!ReadFile(save, copy, sizeof(copy), &n, NULL) && GetLastError() == ERROR_BROKEN_PIPE);
    CloseHandle(save);
    CloseHandle(pad);
    CloseHandle(video);
    CloseHandle(quit);
    CloseHandle(lock);
    REQUIRE(DeleteFileW(path));
    *end = L'\0';
    REQUIRE(RemoveDirectoryW(path));

    uncPaths();
}

/* A replay hides the RT64 pipe like the other live channels. Play stops with a message. The test passes on the two
   messages in this order, and fails if play goes on (CMakeLists.txt). */
static void rdp(void) {
    REQUIRE(!host_getenv("PORT_LIVE_RDP_FD"));
    REQUIRE(_putenv_s("PORT_LIVE_RDP_FD", "400") == 0);
    REQUIRE(_putenv_s("PORT_ORACLE_REPLAY", "hidden") == 0);
    REQUIRE(!host_getenv("PORT_LIVE_RDP_FD"));
    REQUIRE(_putenv_s("PORT_ORACLE_REPLAY", "") == 0);
    fputs("replay hid the RT64 pipe\n", stderr);
    host_getenv("PORT_LIVE_RDP_FD");
    fputs("play continued\n", stderr);
}

/* The volume channel of the shadow mix (PORT_LIVE_MIX_FD): a message pipe, as tools/oschannel.py makes it. Each read
   gives one message, a long one cut to the buffer, and an oracle replay hides the channel. */
static void mix(void) {
    HANDLE client;
    HANDLE peer = channel("PORT_LIVE_MIX_FD", PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, 65536, &client);
    int fd = descriptor("PORT_LIVE_MIX_FD");
    char text[32];
    DWORD n;
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 0);
    REQUIRE(WriteFile(peer, "50 30 0", 7, &n, NULL) && n == 7);
    REQUIRE(WriteFile(peer, "1 2 3", 5, &n, NULL) && n == 5);
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 7 && !memcmp(text, "50 30 0", 7));
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 5 && !memcmp(text, "1 2 3", 5));
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 0);
    static const char longer[] = "100 100 100 100 100 100 100 100 100 100 100 100 100 100 100 100 100 100";
    REQUIRE(WriteFile(peer, longer, sizeof(longer) - 1, &n, NULL) && n == sizeof(longer) - 1);
    REQUIRE(WriteFile(peer, "0 0 0", 5, &n, NULL) && n == 5);
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == (int)sizeof(text) && !memcmp(text, longer, sizeof(text)));
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 5 && !memcmp(text, "0 0 0", 5));
    /* Empty messages are skipped, also the ones before the end of the channel. */
    REQUIRE(WriteFile(peer, "", 0, &n, NULL) && WriteFile(peer, "", 0, &n, NULL));
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 0);
    REQUIRE(WriteFile(peer, "", 0, &n, NULL) && WriteFile(peer, "", 0, &n, NULL));
    REQUIRE(WriteFile(peer, "7 8 9", 5, &n, NULL) && n == 5);
    REQUIRE(CloseHandle(peer));
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == 5 && !memcmp(text, "7 8 9", 5));
    REQUIRE(host_liveMix(fd, text, sizeof(text)) == -1);
    REQUIRE(_putenv_s("PORT_ORACLE_REPLAY", "hidden") == 0);
    REQUIRE(!host_getenv("PORT_LIVE_MIX_FD"));
    REQUIRE(_putenv_s("PORT_ORACLE_REPLAY", "") == 0);
    REQUIRE(_putenv_s("PORT_ORACLE_AV_OUT", "hidden") == 0);
    REQUIRE(!host_getenv("PORT_LIVE_MIX_FD"));
    REQUIRE(_putenv_s("PORT_ORACLE_AV_OUT", "") == 0);
}

int main(int argc, char **argv) {
    REQUIRE(argc == 2);
    if (!strcmp(argv[1], "audio")) audio();
    else if (!strcmp(argv[1], "mix")) mix();
    else if (!strcmp(argv[1], "channels")) channels();
    else if (!strcmp(argv[1], "child")) child();
    else if (!strcmp(argv[1], "rdp")) rdp();
    else return 1;
    return 0;
}
