/* A stand-in for the launcher sloprano64.exe in the payload of the start program's tests (test_starter.py). It writes
 * its arguments and SLOPRANO64_FOLDER, one per line in UTF-8, to the file that TEST_REPORT names, prints one line,
 * sleeps TEST_SLEEP_MS milliseconds and ends with the status TEST_STATUS. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static void line(HANDLE file, const wchar_t *text) {
    char utf8[8192];
    DWORD done;
    int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8 - 1, NULL, NULL);
    if (size > 0) {
        utf8[size - 1] = '\n';
        WriteFile(file, utf8, (DWORD)size, &done, NULL);
    }
}

int wmain(int argc, wchar_t **argv) {
    wchar_t value[4096];
    int i;
    if (GetEnvironmentVariableW(L"TEST_REPORT", value, 4096)) {
        HANDLE file = CreateFileW(value, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        line(file, GetEnvironmentVariableW(L"SLOPRANO64_FOLDER", value, 4096) ? value : L"(none)");
        for (i = 0; i < argc; i++) {
            line(file, argv[i]);
        }
        CloseHandle(file);
    }
    printf("fake launcher output line\n");
    fflush(stdout);
    if (GetEnvironmentVariableW(L"TEST_SLEEP_MS", value, 4096)) {
        Sleep((DWORD)_wtoi(value));
    }
    return GetEnvironmentVariableW(L"TEST_STATUS", value, 4096) ? _wtoi(value) : 0;
}
