/*
 * host_fileCreateNew, which the replay's save export uses (port/src/platform/cont.c, PORT_ORACLE_EEPROM_OUT): it creates a new
 * file, and it refuses every existing name without opening, following or truncating it. The cases are the ones that
 * beat an earlier guard that compared the path's text: the same file by "./NAME", a hard link, a symbolic link
 * to the file, a dangling symbolic link, and a folder. Each refusal must leave the existing file's bytes unchanged.
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "port/host.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures;

static void expect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "test_host_create: %s\n", what);
        failures++;
    }
}

static int unchanged(const char *path) {
    char data[16] = {0};
    FILE *f = fopen(path, "rb");
    size_t got = f ? fread(data, 1, sizeof(data), f) : 0;
    if (f) fclose(f);
    return got == 5 && memcmp(data, "STATE", 5) == 0;
}

static void refuses(const char *path, const char *what) {
    int fd = host_fileCreateNew(path);
    expect(fd == -1, what);
    if (fd >= 0) host_fileClose(fd);
}

#ifdef _WIN32
/* Wine can fail even on a UTF-16 literal with an accent. Inspect the name at CreateFileW and simulate
   an existing file for those cases only. All other calls go to the real file system. */
static const wchar_t *expectedName;

static HANDLE testCreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                              DWORD disposition, DWORD flags, HANDLE templateFile) {
    if (expectedName != NULL) {
        expect(wcscmp(path, expectedName) == 0, "CreateFileW received a different name");
        expect(disposition == CREATE_NEW && (flags & FILE_FLAG_OPEN_REPARSE_POINT), "unsafe create flags");
        expectedName = NULL;
        SetLastError(ERROR_FILE_EXISTS);
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(path, access, share, security, disposition, flags, templateFile);
}

#define CreateFileW testCreateFileW
#include "../src/platform/host_win32.c"
#undef CreateFileW

static const char *exportPath(const wchar_t *wide, const char *utf8) {
    /* Update both the CRT and Win32 environment so the old narrow lookup also sees the variable. */
    expect(_wputenv_s(L"PORT_ORACLE_EEPROM_OUT", wide) == 0, "could not set the export path");
    const char *path = host_getenv("PORT_ORACLE_EEPROM_OUT");
    if (!path || strcmp(path, utf8) != 0) {
        expect(0, "the environment lookup changed the export path");
        return NULL;
    }
    return path;
}

static void accentedPath(const wchar_t *wide, const char *utf8) {
    const char *path = exportPath(wide, utf8);
    if (!path) return;
    expectedName = wide;
    refuses(path, "an existing accented name was opened");
    expect(expectedName == NULL && errno == EEXIST, "the accented path did not reach CreateFileW");
    expectedName = NULL;
}

static void refusesLink(const char *link, const char *target) {
    BOOLEAN made = CreateSymbolicLinkA(link, target, SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!made && GetLastError() == ERROR_INVALID_PARAMETER) {
        made = CreateSymbolicLinkA(link, target, 0); /* Older Windows lacks the unprivileged flag. */
    }
    if (!made) {
        DWORD error = GetLastError();
        if (error == ERROR_PRIVILEGE_NOT_HELD || error == ERROR_ACCESS_DENIED ||
            error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION || error == ERROR_CALL_NOT_IMPLEMENTED) {
            printf("test_host_create: skip %s, Windows denied or lacks symbolic links (error %lu)\n", link, error);
        } else {
            fprintf(stderr, "test_host_create: cannot create %s (error %lu)\n", link, error);
            failures++;
        }
        return;
    }
    DWORD attrs = GetFileAttributesA(link);
    if (attrs == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) {
        printf("test_host_create: skip %s, CreateSymbolicLink reported success but created no link\n", link);
        return;
    }
    expect(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT), "expected a symbolic link");
    refuses(link, "a symbolic link was opened");
    expect(DeleteFileA(link), "could not remove the symbolic link");
}
#endif

int main(void) {
#ifdef _WIN32
    char dir[64];
    const char *state = "state.orc", *alias = "./state.orc", *hard = "hard.eep", *folder = "folder";
    const char *fresh = "final.eep";
    snprintf(dir, sizeof(dir), "test-host-create-%lu-%lu", GetCurrentProcessId(), GetTickCount());
    if (!CreateDirectoryA(dir, NULL) || !SetCurrentDirectoryA(dir)) return 1;
#else
    char dir[] = "/tmp/test-host-create-XXXXXX";
    char state[256], alias[256], hard[256], soft[256], dangling[256], folder[256], fresh[256], cwd[4096];
    if (mkdtemp(dir) == NULL || getcwd(cwd, sizeof(cwd)) == NULL || chdir(dir) != 0) return 1;
    snprintf(state, sizeof(state), "%s/state.orc", dir);
    snprintf(alias, sizeof(alias), "./state.orc");
    snprintf(hard, sizeof(hard), "%s/hard.eep", dir);
    snprintf(soft, sizeof(soft), "%s/soft.eep", dir);
    snprintf(dangling, sizeof(dangling), "%s/dangling.eep", dir);
    snprintf(folder, sizeof(folder), "%s/folder", dir);
    snprintf(fresh, sizeof(fresh), "%s/final.eep", dir);
#endif
    int fd;
    FILE *f = fopen(state, "wb");
    if (f == NULL || fwrite("STATE", 1, 5, f) != 5 || fclose(f) != 0) return 1;
#ifdef _WIN32
    if (!CreateHardLinkA(hard, state, NULL) || !CreateDirectoryA(folder, NULL)) return 1;
#else
    if (link(state, hard) != 0 || symlink(state, soft) != 0 || symlink("missing.eep", dangling) != 0 ||
        mkdir(folder, 0755) != 0)
        return 1;
#endif

    refuses(state, "the existing file was opened");
    refuses(alias, "the existing file was opened by ./state.orc");
    refuses(hard, "the existing file was opened by a hard link");
#ifdef _WIN32
    refusesLink("soft.eep", state);
    refusesLink("dangling.eep", "missing.eep");
    expect(GetFileAttributesA("missing.eep") == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
           "the dangling link's target was created");
#else
    refuses(soft, "the existing file was opened by a symbolic link");
    refuses(dangling, "a dangling symbolic link was followed");
    expect(access(dir, F_OK) == 0 && access("missing.eep", F_OK) != 0, "the dangling link's target was created");
#endif
    refuses(folder, "a folder was opened");
    expect(unchanged(state), "a refusal changed the existing file");

#ifdef _WIN32
    refuses("invalid-\xFF.eep", "an invalid UTF-8 name was accepted");
    expect(errno == EILSEQ, "an invalid UTF-8 name did not report EILSEQ");
    accentedPath(L"final-\u00e9.eep", "final-\xc3\xa9.eep");
    accentedPath(L"final-\u00c3\u00a9.eep", "final-\xc3\x83\xc2\xa9.eep");
    expect(SetEnvironmentVariableW(L"PORT_ORACLE_EEPROM_OUT", NULL), "could not unset the export path");
    expect(host_getenv("PORT_ORACLE_EEPROM_OUT") == NULL, "an unset export path returned a value");
    expect(SetEnvironmentVariableW(L"PORT_ORACLE_EEPROM_OUT", L""), "could not set an empty export path");
    const char *empty = host_getenv("PORT_ORACLE_EEPROM_OUT");
    expect(empty && !*empty, "an empty export path was lost");
    fresh = exportPath(L"final.eep", fresh);
    if (!fresh) return 1;
    expect(_putenv_s("PORT_ORACLE_FRAMES", "1730") == 0, "could not set the frame count");
    const char *frames = host_getenv("PORT_ORACLE_FRAMES");
    expect(frames && strcmp(frames, "1730") == 0 && strcmp(fresh, "final.eep") == 0,
           "another lookup changed an ASCII value");
#endif
    fd = host_fileCreateNew(fresh);
    expect(fd >= 0 && host_fileWrite(fd, "EEPROM\n", 7) == 7, "a new file was not created");
    if (fd >= 0) host_fileClose(fd);
    errno = 0;
    refuses(fresh, "the new file was opened a second time");
    expect(errno == EEXIST, "the second create did not report EEXIST");

    f = fopen(fresh, "rb");
    char data[8];
    expect(f && fread(data, 1, sizeof(data), f) == 7 && memcmp(data, "EEPROM\n", 7) == 0,
           "the new file did not keep the exact bytes");
    if (f) fclose(f);
#ifdef _WIN32
    if (!DeleteFileA(fresh) || !DeleteFileA(hard) || !DeleteFileA(state) || !RemoveDirectoryA(folder) ||
        !SetCurrentDirectoryA("..") || !RemoveDirectoryA(dir))
        failures++;
#else
    unlink(fresh), unlink(dangling), unlink(soft), unlink(hard), unlink(state), rmdir(folder);
    if (chdir(cwd) != 0 || rmdir(dir) != 0) failures++;
#endif
    if (failures == 0) printf("test_host_create: pass\n");
    return failures != 0;
}
