/* runner.exe NAME=VALUE... COMMANDLINE: start COMMANDLINE with these variables and this program's standard handles,
 * and end with its status. Wine sets LOCALAPPDATA and APPDATA itself when it starts a program from Linux, so the
 * tests of the single .exe (test_starter.py, wine_test.py) start it through this program. With the variable
 * RUNNER_STATUS=1 among them, it also writes the whole status last. */
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

int wmain(int argc, wchar_t **argv) {
    STARTUPINFOW startup = {sizeof startup};
    PROCESS_INFORMATION child;
    DWORD status = 99;
    int i;
    if (argc < 2) {
        return 98;
    }
    for (i = 1; i < argc - 1; i++) {
        wchar_t *equals = wcschr(argv[i], L'=');
        if (!equals) {
            return 98;
        }
        *equals = 0;
        SetEnvironmentVariableW(argv[i], equals + 1);
    }
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessW(NULL, argv[argc - 1], NULL, NULL, TRUE, 0, NULL, NULL, &startup, &child)) {
        return 97;
    }
    WaitForSingleObject(child.hProcess, INFINITE);
    GetExitCodeProcess(child.hProcess, &status);
    /* Wine gives Linux only the low 8 bits of the status: with RUNNER_STATUS set, the test reads all 32. */
    if (GetEnvironmentVariableW(L"RUNNER_STATUS", NULL, 0)) {
        wprintf(L"runner: exit status %lu\n", status);
        fflush(stdout);
    }
    return (int)status;
}
