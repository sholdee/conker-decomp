/*
 * The stop of the ROM table loader (ADR 0025, port/include/port/romtables.h). It is in its own file and uses only its
 * own strings, the C library and, on Windows, kernel32 and user32 by name: no port code and no game code. So a program
 * that links port_host and calls it through host_win32.c gets nothing else of the loader.
 */
#include "port/romtables.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

void port_romTablesFail(const char *fmt, ...) {
    char msg[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    fprintf(stderr, "conker: %s\n", msg);
    fflush(stderr);
#ifdef _WIN32
    {
        /* A program started without a console (from Explorer) has no stderr: the player sees the box. user32 is
           loaded only here, so the program's imports stay as they are. */
        HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        if (err == NULL || err == INVALID_HANDLE_VALUE || GetFileType(err) == FILE_TYPE_UNKNOWN) {
            HMODULE user = LoadLibraryA("user32.dll");
            FARPROC box = user != NULL ? GetProcAddress(user, "MessageBoxA") : NULL;
            if (box != NULL) {
                ((int(WINAPI *)(HWND, LPCSTR, LPCSTR, UINT))(void (*)(void))box)(NULL, msg, "Conker",
                                                                                  MB_OK | MB_ICONERROR);
            }
        }
    }
#endif
    _exit(2);
}
