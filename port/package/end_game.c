/* end_game.exe PROGRAM SECONDS [--parent STATUS]: a helper of wine_test.py, never in the package.

   It waits up to SECONDS for a program with the file name PROGRAM, for example conker.exe, and opens it at once. It
   lets that same process run for 5 seconds and ends it with status 3, as a crash would. Its status is 0 if it ended
   the program, and 1 if the program ended earlier by itself.

   With --parent it first ends the process that started PROGRAM with STATUS, for example 3221225477 (0xC0000005, an
   access violation) for a crash of the launcher that started the game. Then it ends PROGRAM with status 3. */
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The process id of the program with this file name, or 0. *parent gets the id of the process that started it. */
static DWORD running(const char *program, DWORD *parent) {
    PROCESSENTRY32 entry = {.dwSize = sizeof(entry)};
    DWORD id = 0;
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return 0;
    for (BOOL more = Process32First(list, &entry); more && !id; more = Process32Next(list, &entry))
        if (!_stricmp(entry.szExeFile, program)) {
            id = entry.th32ProcessID;
            *parent = entry.th32ParentProcessID;
        }
    CloseHandle(list);
    return id;
}

int main(int argc, char **argv) {
    if (argc != 3 && !(argc == 5 && !strcmp(argv[3], "--parent"))) {
        fprintf(stderr, "usage: end_game.exe PROGRAM SECONDS [--parent STATUS]\n");
        return 2;
    }
    DWORD id, parent = 0, deadline = GetTickCount() + 1000u * atoi(argv[2]);
    while (!(id = running(argv[1], &parent))) {
        if (GetTickCount() > deadline) {
            printf("end_game: %s did not start\n", argv[1]);
            return 1;
        }
        Sleep(100);
    }
    /* The handles keep these processes: their ids cannot go to other ones while the handles are open. */
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id);
    HANDLE starter = argc == 5 ? OpenProcess(PROCESS_TERMINATE, FALSE, parent) : NULL;
    if (!process || (argc == 5 && !starter)) {
        printf("end_game: %s or its parent could not be opened\n", argv[1]);
        return 1;
    }
    if (WaitForSingleObject(process, 5000) != WAIT_TIMEOUT) {
        printf("end_game: %s ended by itself\n", argv[1]);
        CloseHandle(process);
        return 1;
    }
    if (starter) {
        DWORD status = strtoul(argv[4], NULL, 10);
        int ended = TerminateProcess(starter, status);
        CloseHandle(starter);
        printf("end_game: the parent of %s %s %lu\n", argv[1], ended ? "ended with status" : "could not be ended with",
               status);
        if (!ended) return 1;
    }
    int ended = TerminateProcess(process, 3);
    CloseHandle(process);
    printf("end_game: %s %s\n", argv[1], ended ? "ended with status 3" : "could not be ended");
    return !ended;
}
