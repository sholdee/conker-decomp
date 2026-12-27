/*
 * The start program of the Windows single .exe (port/docs/packaging.md, "The
 * single .exe"). It holds the program folder of the package as one RCDATA resource, the payload. On each start it:
 *
 * 1. checks the SHA-256 of the whole payload against the value that the build compiled in (S64_PAYLOAD_SHA256),
 * 2. names the runtime folder %LOCALAPPDATA%\Sloprano64\runtime\<version>-<first 12 hex digits of the hash>,
 * 3. uses that folder if its complete.txt holds the hash and each file has the size of the list,
 * 4. else unpacks the payload into <key>.tmp-<process id>, writes complete.txt last and renames the folder to <key>.
 *    If another start won that race, it removes its own folder and uses the other one. After its own unpack it
 *    removes the older runtimes that hold a complete.txt and that no program uses (a folder in use cannot be renamed),
 *    and only folders with the names that this program makes.
 *    The check of a runtime with the opening of its folder, the rename and the removal of old runtimes hold the lock
 *    of %LOCALAPPDATA%\Sloprano64\runtime.lock, so that a start of another version cannot remove a runtime between
 *    its rename and its opening. The unpack itself runs without the lock.
 * 5. starts the native launcher sloprano64.exe of that folder (port/launcher) with the player's arguments, with
 *    SLOPRANO64_FOLDER set to the folder of this program, and ends with the launcher's status. The launcher's start
 *    role finds the ROM, writes the start log and runs its play role (no Python).
 *
 * --console shows the text of the game: the program attaches to the console of the program that started it, or opens
 * one. Without it the text goes only to the log that the launcher writes. --licenses opens the folder of the licenses.
 * Both options are removed before the launcher reads the arguments. The program uses only Windows system DLLs. Its own
 * errors go to a message window and to %LOCALAPPDATA%\Sloprano64\logs\starter-<date>-<time>-<pid>.txt.
 *
 * The payload (port/package/single_exe.py writes it), all numbers little-endian:
 *   "S64PACK1", u32 count, u32 bytes of the list,
 *   the list: per file u16 bytes of the name, u8 method (0: stored), u8 0, u64 size, 32 bytes SHA-256, the name in
 *   UTF-8 with "/" between folders,
 *   then the bytes of each file in the order of the list.
 */
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#ifndef S64_VERSION
#error "S64_VERSION is the version of release.ini, for example \"1.0.0\""
#endif
#ifndef S64_PAYLOAD_SHA256
#error "S64_PAYLOAD_SHA256 is the SHA-256 of the payload in 64 hex digits"
#endif

#define PAYLOAD_ID 1
#define TITLE L"Sloprano 64"
#define BIG 4096 /* characters of a path or a message */
#define HEADER 16
#define ENTRY 44

typedef struct {
    const uint8_t *name;
    uint16_t nameSize;
    uint8_t method;
    uint64_t size;
    const uint8_t *sha256;
    const uint8_t *data;
} Entry;

static Entry *gEntries;
static uint32_t gCount;
static int gConsole;
static HANDLE gOut = INVALID_HANDLE_VALUE; /* the console or the redirected output of --console */
static wchar_t gLogs[BIG];
static wchar_t gHash[65];
static char gHashText[80]; /* the text of complete.txt */
static HANDLE gHold = INVALID_HANDLE_VALUE; /* the runtime folder in use, open while the game runs */

static void writeConsole(const wchar_t *text) {
    HANDLE out = gOut;
    DWORD mode, done;
    if (!gConsole || out == NULL || out == INVALID_HANDLE_VALUE) {
        return;
    }
    if (GetConsoleMode(out, &mode)) {
        WriteConsoleW(out, text, (DWORD)wcslen(text), &done, NULL);
    } else {
        char utf8[3 * BIG];
        int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8, NULL, NULL);
        if (size > 1) {
            WriteFile(out, utf8, (DWORD)(size - 1), &done, NULL);
        }
    }
}

static void makeFolders(const wchar_t *path) {
    wchar_t part[BIG];
    size_t i;
    wcsncpy(part, path, BIG - 1);
    part[BIG - 1] = 0;
    for (i = 3; part[i]; i++) {
        if (part[i] == L'\\') {
            part[i] = 0;
            CreateDirectoryW(part, NULL);
            part[i] = L'\\';
        }
    }
    CreateDirectoryW(part, NULL);
}

/* The starter's log: logs\starter-<date>-<time>-<pid>.txt. */
static void writeLog(const wchar_t *text) {
    static wchar_t path[BIG];
    SYSTEMTIME now;
    char utf8[3 * BIG];
    HANDLE file;
    DWORD done;
    int size;
    if (!gLogs[0]) {
        return;
    }
    if (!path[0]) {
        makeFolders(gLogs);
        GetLocalTime(&now);
        _snwprintf(path, BIG, L"%ls\\starter-%04u%02u%02u-%02u%02u%02u-%lu.txt", gLogs, now.wYear, now.wMonth,
                   now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
        path[BIG - 1] = 0;
    }
    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    size = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8 - 2, NULL, NULL);
    if (size > 1) {
        utf8[size - 1] = '\r';
        utf8[size] = '\n';
        WriteFile(file, utf8, (DWORD)(size + 1), &done, NULL);
    }
    CloseHandle(file);
}

static __attribute__((noreturn)) void fail(const wchar_t *format, ...) {
    wchar_t text[BIG];
    va_list args;
    va_start(args, format);
    _vsnwprintf(text, BIG, format, args);
    va_end(args);
    text[BIG - 1] = 0;
    writeLog(text);
    writeConsole(text);
    writeConsole(L"\r\n");
    MessageBoxW(NULL, text, TITLE, MB_OK | MB_ICONERROR);
    ExitProcess(1);
}

/* The reason of a Windows error code, as Windows words it. */
static const wchar_t *reason(DWORD code) {
    static wchar_t text[1024];
    DWORD size = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, text,
                                1024, NULL);
    while (size > 0 && (text[size - 1] == L'\r' || text[size - 1] == L'\n' || text[size - 1] == L' ' ||
                        text[size - 1] == L'.')) {
        text[--size] = 0;
    }
    if (!size) {
        _snwprintf(text, 1024, L"Windows error %lu", code);
    }
    return text;
}

static int sha256(const uint8_t *data, uint64_t size, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_HASH_HANDLE hash;
    int ok = 0;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) {
        return 0;
    }
    if (BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) == 0) {
        ok = 1;
        while (size > 0 && ok) {
            ULONG part = size > 0x40000000u ? 0x40000000u : (ULONG)size;
            ok = BCryptHashData(hash, (PUCHAR)data, part, 0) == 0;
            data += part;
            size -= part;
        }
        ok = ok && BCryptFinishHash(hash, out, 32, 0) == 0;
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

static void hex(const uint8_t *bytes, size_t count, wchar_t *out) {
    size_t i;
    for (i = 0; i < count; i++) {
        _snwprintf(out + 2 * i, 3, L"%02x", bytes[i]);
    }
    out[2 * count] = 0;
}

static uint64_t read64(const uint8_t *p) {
    uint64_t value = 0;
    int i;
    for (i = 7; i >= 0; i--) {
        value = value << 8 | p[i];
    }
    return value;
}

/* A name of the list is a relative path of plain parts: no "..", no drive, no backslash, no control character. */
static int goodName(const uint8_t *name, uint16_t size) {
    uint16_t i, start = 0;
    if (size == 0 || name[0] == '/' || name[size - 1] == '/') {
        return 0;
    }
    for (i = 0; i <= size; i++) {
        if (i == size || name[i] == '/') {
            if (i == start || (i - start == 1 && name[start] == '.') ||
                (i - start == 2 && name[start] == '.' && name[start + 1] == '.')) {
                return 0;
            }
            start = (uint16_t)(i + 1);
        } else if (name[i] < 0x20 || name[i] == '\\' || name[i] == ':' || name[i] == '*' || name[i] == '?' ||
                   name[i] == '"' || name[i] == '<' || name[i] == '>' || name[i] == '|') {
            return 0;
        }
    }
    return 1;
}

/* The list of the payload. Any part that does not fit means a damaged program. */
static int readList(const uint8_t *payload, uint64_t size) {
    uint32_t listSize, i;
    uint64_t at, data;
    if (size < HEADER || memcmp(payload, "S64PACK1", 8) != 0) {
        return 0;
    }
    memcpy(&gCount, payload + 8, 4);
    memcpy(&listSize, payload + 12, 4);
    if (gCount == 0 || gCount > 100000 || listSize > size - HEADER) {
        return 0;
    }
    gEntries = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Entry) * gCount);
    if (!gEntries) {
        return 0;
    }
    at = HEADER;
    data = HEADER + (uint64_t)listSize;
    for (i = 0; i < gCount; i++) {
        Entry *e = &gEntries[i];
        if (at + ENTRY > HEADER + (uint64_t)listSize) {
            return 0;
        }
        e->nameSize = (uint16_t)(payload[at] | payload[at + 1] << 8);
        e->method = payload[at + 2];
        e->size = read64(payload + at + 4);
        e->sha256 = payload + at + 12;
        e->name = payload + at + ENTRY;
        at += ENTRY + (uint64_t)e->nameSize;
        if (at > HEADER + (uint64_t)listSize || e->method != 0 || !goodName(e->name, e->nameSize) ||
            e->size > size - data) {
            return 0;
        }
        e->data = payload + data;
        data += e->size;
    }
    return at == HEADER + (uint64_t)listSize && data == size;
}

/* folder\name of an entry, with backslashes. */
static int entryPath(const wchar_t *folder, const Entry *e, wchar_t *out) {
    wchar_t name[BIG];
    int count, i;
    count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)e->name, e->nameSize, name, BIG - 1);
    if (count <= 0) {
        return 0;
    }
    name[count] = 0;
    for (i = 0; i < count; i++) {
        if (name[i] == L'/') {
            name[i] = L'\\';
        }
    }
    return _snwprintf(out, BIG, L"%ls\\%ls", folder, name) > 0;
}

/* A runtime folder is complete when complete.txt holds the hash and each file has its size. The folder then stays
 * open without the right to delete it (gHold), so that another start cannot rename it away to remove it. */
static int complete(const wchar_t *folder) {
    wchar_t path[BIG];
    char text[80];
    WIN32_FILE_ATTRIBUTE_DATA info;
    HANDLE file;
    DWORD done = 0;
    uint32_t i;
    if (gHold != INVALID_HANDLE_VALUE) {
        CloseHandle(gHold);
        gHold = INVALID_HANDLE_VALUE;
    }
    _snwprintf(path, BIG, L"%ls\\complete.txt", folder);
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    memset(text, 0, sizeof text);
    ReadFile(file, text, sizeof text - 1, &done, NULL);
    CloseHandle(file);
    if (strcmp(text, gHashText) != 0) {
        return 0;
    }
    gHold = CreateFileW(folder, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (gHold == INVALID_HANDLE_VALUE) {
        return 0; /* without the handle another start could remove the folder while the game runs */
    }
    for (i = 0; i < gCount; i++) {
        if (!entryPath(folder, &gEntries[i], path) || !GetFileAttributesExW(path, GetFileExInfoStandard, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow) != gEntries[i].size) {
            CloseHandle(gHold);
            gHold = INVALID_HANDLE_VALUE;
            return 0;
        }
    }
    return 1;
}

/* Remove a folder and all that it holds. A link inside is removed, not followed. */
static void removeTree(const wchar_t *folder) {
    wchar_t pattern[BIG], path[BIG];
    WIN32_FIND_DATAW found;
    HANDLE find;
    _snwprintf(pattern, BIG, L"%ls\\*", folder);
    find = FindFirstFileW(pattern, &found);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(found.cFileName, L".") || !wcscmp(found.cFileName, L"..")) {
                continue;
            }
            _snwprintf(path, BIG, L"%ls\\%ls", folder, found.cFileName);
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                !(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                removeTree(path);
            } else if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                RemoveDirectoryW(path);
            } else {
                SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(path);
            }
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
    RemoveDirectoryW(folder);
}

static void writeAll(const wchar_t *path, const uint8_t *data, uint64_t size, const wchar_t *folder) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD done;
    if (file == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        removeTree(folder);
        fail(L"Sloprano 64 cannot write the file %ls.\n\n%ls.", path, reason(code));
    }
    while (size > 0) {
        DWORD part = size > 0x1000000u ? 0x1000000u : (DWORD)size;
        if (!WriteFile(file, data, part, &done, NULL) || done != part) {
            DWORD code = GetLastError();
            CloseHandle(file);
            removeTree(folder);
            fail(L"Sloprano 64 cannot write the file %ls.\n\n%ls.", path, reason(code));
        }
        data += part;
        size -= part;
    }
    if (!CloseHandle(file)) {
        DWORD code = GetLastError();
        removeTree(folder);
        fail(L"Sloprano 64 cannot write the file %ls.\n\n%ls.", path, reason(code));
    }
}

/* Unpack every file into a new folder, then complete.txt. */
static void unpack(const wchar_t *folder) {
    wchar_t path[BIG];
    uint8_t digest[32];
    uint32_t i;
    removeTree(folder); /* a folder of a process with this id that ended */
    makeFolders(folder);
    for (i = 0; i < gCount; i++) {
        wchar_t *slash;
        if (!entryPath(folder, &gEntries[i], path)) {
            removeTree(folder);
            fail(L"The program file is damaged. Download it again.\n\n(A name in its list is not UTF-8.)");
        }
        if (!sha256(gEntries[i].data, gEntries[i].size, digest) || memcmp(digest, gEntries[i].sha256, 32) != 0) {
            removeTree(folder);
            fail(L"The program file is damaged. Download it again.\n\n(The file %ls does not have its SHA-256.)",
                 path + wcslen(folder) + 1);
        }
        slash = wcsrchr(path, L'\\');
        *slash = 0;
        makeFolders(path);
        *slash = L'\\';
        writeAll(path, gEntries[i].data, gEntries[i].size, folder);
    }
    _snwprintf(path, BIG, L"%ls\\complete.txt", folder);
    writeAll(path, (const uint8_t *)gHashText, strlen(gHashText), folder);
}

/* True if the process with this id ended: the process of a temporary folder <key>.tmp-<pid>. */
static int ended(unsigned long pid) {
    HANDLE process;
    int done;
    if (pid == GetCurrentProcessId()) {
        return 0;
    }
    process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) {
        return GetLastError() == ERROR_INVALID_PARAMETER; /* no such process */
    }
    done = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
    CloseHandle(process);
    return done;
}

/* Skip a decimal number at p as this program writes it: no leading 0 (except "0" itself), at most 0xFFFFFFFF. NULL
 * for any other text. */
static const wchar_t *skipNumber(const wchar_t *p, unsigned long *value) {
    const wchar_t *start = p;
    uint64_t number = 0;
    while (*p >= L'0' && *p <= L'9' && p - start < 10) {
        number = number * 10 + (uint64_t)(*p++ - L'0');
    }
    if (p == start || (*p >= L'0' && *p <= L'9') || (*start == L'0' && p - start > 1) || number > 0xFFFFFFFFu) {
        return NULL;
    }
    *value = (unsigned long)number;
    return p;
}

/* Read a name that this program makes in runtime\: <version>-<12 hex digits>, then perhaps .tmp-<pid>, then perhaps
 * .remove-<pid>. The version is three numbers with dots. 0 for any other name. */
static int runtimeName(const wchar_t *name, unsigned long *tmpPid, int *temporary, int *left) {
    const wchar_t *p = name;
    unsigned long number;
    int i;
    for (i = 0; i < 3; i++) {
        if (!(p = skipNumber(p, &number)) || *p++ != (i < 2 ? L'.' : L'-')) {
            return 0;
        }
    }
    for (i = 0; i < 12; i++, p++) {
        if (!((*p >= L'0' && *p <= L'9') || (*p >= L'a' && *p <= L'f'))) {
            return 0;
        }
    }
    *temporary = *left = 0;
    if (!wcsncmp(p, L".tmp-", 5)) {
        if (!(p = skipNumber(p + 5, tmpPid))) {
            return 0;
        }
        *temporary = 1;
    }
    if (!wcsncmp(p, L".remove-", 8)) {
        if (!(p = skipNumber(p + 8, &number))) {
            return 0;
        }
        *left = 1;
    }
    return *p == 0;
}

/* Remove the other runtimes that hold a complete.txt and that nothing uses, the temporary folders of starts that
 * ended, and folders that an earlier removal left. A folder in which a file is open cannot be renamed on Windows, so a
 * rename comes first, as the test. */
static void removeOld(const wchar_t *runtime, const wchar_t *key) {
    wchar_t pattern[BIG], path[BIG], aside[BIG], marker[BIG];
    WIN32_FIND_DATAW found;
    HANDLE find;
    _snwprintf(pattern, BIG, L"%ls\\*", runtime);
    find = FindFirstFileW(pattern, &found);
    if (find == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        const wchar_t *name = found.cFileName;
        unsigned long pid = 0;
        int left, temporary, old;
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !wcscmp(name, key) ||
            !runtimeName(name, &pid, &temporary, &left)) {
            continue; /* only the folders that this program makes */
        }
        _snwprintf(path, BIG, L"%ls\\%ls", runtime, name);
        _snwprintf(marker, BIG, L"%ls\\complete.txt", path);
        old = temporary ? ended(pid) : GetFileAttributesW(marker) != INVALID_FILE_ATTRIBUTES;
        if (left) {
            removeTree(path);
            continue;
        }
        if (!old) {
            continue;
        }
        _snwprintf(aside, BIG, L"%ls.remove-%lu", path, GetCurrentProcessId());
        if (MoveFileExW(path, aside, 0)) {
            removeTree(aside);
        }
    } while (FindNextFileW(find, &found));
    FindClose(find);
}

/* Append one argument to a command line, quoted as CommandLineToArgvW and the C runtime read it. */
static void quote(wchar_t *line, size_t room, const wchar_t *arg) {
    size_t at = wcslen(line);
    const wchar_t *p;
    int plain = arg[0] != 0 && !wcspbrk(arg, L" \t\n\v\"");
#define PUT(c)                       \
    do {                             \
        if (at + 2 >= room) {        \
            fail(L"The arguments are too long."); \
        }                            \
        line[at++] = (c);            \
    } while (0)
    if (at) {
        PUT(L' ');
    }
    if (plain) {
        for (p = arg; *p; p++) {
            PUT(*p);
        }
        line[at] = 0;
        return;
    }
    PUT(L'"');
    for (p = arg;; p++) {
        size_t slashes = 0;
        while (*p == L'\\') {
            p++;
            slashes++;
        }
        if (!*p) {
            while (slashes--) {
                PUT(L'\\');
                PUT(L'\\');
            }
            break;
        }
        if (*p == L'"') {
            while (slashes--) {
                PUT(L'\\');
                PUT(L'\\');
            }
            PUT(L'\\');
            PUT(L'"');
        } else {
            while (slashes--) {
                PUT(L'\\');
            }
            PUT(*p);
        }
    }
    PUT(L'"');
    line[at] = 0;
#undef PUT
}

/* --console: the output of a redirected start, else the console of the parent, else a new console. */
static int openConsole(HANDLE *in, HANDLE *out, HANDLE *err) {
    SECURITY_ATTRIBUTES inheritable = {sizeof inheritable, NULL, TRUE};
    int allocated;
    *in = GetStdHandle(STD_INPUT_HANDLE);
    *out = GetStdHandle(STD_OUTPUT_HANDLE);
    *err = GetStdHandle(STD_ERROR_HANDLE);
    if (*out && *out != INVALID_HANDLE_VALUE && GetFileType(*out) != FILE_TYPE_UNKNOWN && *err &&
        *err != INVALID_HANDLE_VALUE && GetFileType(*err) != FILE_TYPE_UNKNOWN) {
        gOut = *err;
        return 0; /* redirected: the child gets these handles */
    }
    *in = *out = *err = NULL;
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        allocated = 0;
    } else if (AllocConsole()) {
        allocated = 1;
    } else {
        return 0;
    }
    /* The child gets handles of this console, open for inheritance, so that it does not depend on the defaults of
     * Windows for a GUI parent without standard handles. */
    *in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                      OPEN_EXISTING, 0, NULL);
    *out = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                       OPEN_EXISTING, 0, NULL);
    if (*in == INVALID_HANDLE_VALUE || *out == INVALID_HANDLE_VALUE) {
        *in = *out = NULL;
        return allocated;
    }
    *err = *out;
    gOut = *out;
    return allocated;
}

/* The lock of the runtime folders, a file that all starts of all versions open. Windows frees it when the process
 * ends. */
static HANDLE lockRuntime(const wchar_t *path) {
    OVERLAPPED at;
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        fail(L"Sloprano 64 cannot write the file %ls.\n\n%ls.", path, reason(GetLastError()));
    }
    memset(&at, 0, sizeof at);
    if (!LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &at)) {
        fail(L"Sloprano 64 cannot lock the file %ls.\n\n%ls.", path, reason(GetLastError()));
    }
    return file;
}

static void unlockRuntime(HANDLE file) {
    OVERLAPPED at;
    memset(&at, 0, sizeof at);
    UnlockFileEx(file, 0, 1, 0, &at);
    CloseHandle(file);
}

#ifdef S64_TEST_PAUSE
/* Tests only (test_starter.py): wait after the rename, before the runtime is opened. */
static void testPause(void) {
    wchar_t text[32];
    if (GetEnvironmentVariableW(L"S64_TEST_PAUSE_MS", text, 32)) {
        Sleep((DWORD)wcstoul(text, NULL, 10));
    }
}
#else
#define testPause() ((void)0)
#endif

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR commandLine, int show) {
    static wchar_t base[BIG], runtime[BIG], key[64], folder[BIG], temp[BIG], aside[BIG], line[BIG], exeDir[BIG],
        launcher[BIG], licenses[BIG], lockPath[BIG];
    HRSRC resource;
    HGLOBAL loaded;
    const uint8_t *payload;
    uint64_t size;
    uint8_t digest[32];
    wchar_t **argv;
    int argc, i, licensesOnly = 0, allocated = 0, unpacked = 0, inherit = 0, ready;
    DWORD length, status = 1;
    HANDLE in = NULL, out = NULL, err = NULL, lock;
    STARTUPINFOW startup;
    PROCESS_INFORMATION child;
    (void)instance;
    (void)previous;
    (void)commandLine;
    (void)show;

    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        fail(L"Sloprano 64 cannot read its arguments.\n\n%ls.", reason(GetLastError()));
    }
    for (i = 1; i < argc; i++) {
        gConsole |= !wcscmp(argv[i], L"--console");
        licensesOnly |= !wcscmp(argv[i], L"--licenses");
    }
    if (gConsole) {
        allocated = openConsole(&in, &out, &err);
        inherit = out != NULL;
    }

    length = GetEnvironmentVariableW(L"LOCALAPPDATA", line, BIG);
    if (length == 0 || length >= BIG - 200 || !GetFullPathNameW(line, BIG - 200, base, NULL)) {
        fail(L"Sloprano 64 needs the folder LOCALAPPDATA, and Windows does not name it.");
    }
    length = (DWORD)wcslen(base);
    while (length > 3 && base[length - 1] == L'\\') {
        base[--length] = 0;
    }
    _snwprintf(gLogs, BIG, L"%ls\\Sloprano64\\logs", base);

    resource = FindResourceW(NULL, MAKEINTRESOURCEW(PAYLOAD_ID), MAKEINTRESOURCEW(10)); /* RT_RCDATA */
    loaded = resource ? LoadResource(NULL, resource) : NULL;
    payload = loaded ? LockResource(loaded) : NULL;
    size = resource ? SizeofResource(NULL, resource) : 0;
    if (!payload || !sha256(payload, size, digest)) {
        fail(L"The program file is damaged. Download it again.\n\n(It holds no payload.)");
    }
    hex(digest, 32, gHash);
    if (wcscmp(gHash, L"" S64_PAYLOAD_SHA256) != 0) {
        fail(L"The program file is damaged. Download it again.\n\n(The SHA-256 of its payload is %ls, not "
             L"" S64_PAYLOAD_SHA256 L".)",
             gHash);
    }
    if (!readList(payload, size)) {
        fail(L"The program file is damaged. Download it again.\n\n(The list of its payload does not fit.)");
    }
    for (i = 0; i < 64; i++) {
        gHashText[i] = (char)gHash[i];
    }
    memcpy(gHashText + 64, "\r\n", 3);

    _snwprintf(key, 64, L"%ls-%.12ls", L"" S64_VERSION, gHash);
    _snwprintf(runtime, BIG, L"%ls\\Sloprano64\\runtime", base);
    _snwprintf(lockPath, BIG, L"%ls\\Sloprano64\\runtime.lock", base);
    _snwprintf(folder, BIG, L"%ls\\%ls", runtime, key);
    makeFolders(runtime);
    lock = lockRuntime(lockPath);
    ready = complete(folder);
    unlockRuntime(lock);
    if (!ready) {
        _snwprintf(temp, BIG, L"%ls.tmp-%lu", folder, GetCurrentProcessId());
        unpack(temp);
        lock = lockRuntime(lockPath);
        if (MoveFileExW(temp, folder, 0)) {
            testPause();
            unpacked = 1;
        } else if (complete(folder)) {
            removeTree(temp); /* another start was first */
        } else {
            /* A damaged runtime of this key: put it aside, or else run from the new folder. */
            _snwprintf(aside, BIG, L"%ls.remove-%lu", folder, GetCurrentProcessId());
            if (MoveFileExW(folder, aside, 0) && MoveFileExW(temp, folder, 0)) {
                removeTree(aside);
                unpacked = 1;
            } else if (complete(folder)) {
                removeTree(temp);
            } else {
                wcscpy(folder, temp);
            }
        }
        if (!complete(folder)) {
            unlockRuntime(lock); /* the message window waits for the player: other starts must not wait too */
            fail(L"Sloprano 64 unpacked its files into %ls, and they are not complete there.", folder);
        }
        if (unpacked) {
            removeOld(runtime, key);
        }
        unlockRuntime(lock);
    }

    if (licensesOnly) {
        _snwprintf(licenses, BIG, L"%ls\\licenses", folder);
        ShellExecuteW(NULL, L"open", licenses, NULL, NULL, SW_SHOWNORMAL);
        return 0;
    }

    length = GetModuleFileNameW(NULL, exeDir, BIG);
    if (length == 0 || length >= BIG || !wcsrchr(exeDir, L'\\')) {
        fail(L"Sloprano 64 cannot find its own file.\n\n%ls.", reason(GetLastError()));
    }
    *wcsrchr(exeDir, L'\\') = 0;
    SetEnvironmentVariableW(L"SLOPRANO64_FOLDER", exeDir);

    _snwprintf(launcher, BIG, L"%ls\\sloprano64.exe", folder);
    line[0] = 0;
    quote(line, BIG, launcher);
    for (i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--console") && wcscmp(argv[i], L"--licenses")) {
            quote(line, BIG, argv[i]);
        }
    }
    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    if (inherit) {
        /* A --console start: the game's text goes where this program's text goes. */
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = in;
        startup.hStdOutput = out;
        startup.hStdError = err;
        SetHandleInformation(in, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        SetHandleInformation(out, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        SetHandleInformation(err, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    }
    if (!CreateProcessW(launcher, line, NULL, NULL, inherit, gConsole ? 0 : CREATE_NO_WINDOW, NULL, NULL, &startup,
                        &child)) {
        fail(L"Sloprano 64 cannot start %ls.\n\n%ls.", launcher, reason(GetLastError()));
    }
    CloseHandle(child.hThread);
    WaitForSingleObject(child.hProcess, INFINITE);
    GetExitCodeProcess(child.hProcess, &status);
    CloseHandle(child.hProcess);
    if (allocated) {
        wchar_t answer[4];
        DWORD read;
        HANDLE input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                   OPEN_EXISTING, 0, NULL);
        writeConsole(L"\r\nPress Enter to close this window.\r\n");
        ReadConsoleW(input, answer, 4, &read, NULL);
    }
    return (int)status;
}
