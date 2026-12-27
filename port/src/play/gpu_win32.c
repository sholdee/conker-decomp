/* The in-process renderer on Windows. An import of conker-gpu.dll loads it and its graphics libraries
   before main, when the game's fixed addresses are still free for anyone. So conker-play.exe loads the DLL itself,
   after main took those addresses. The functions of rt64/inproc.h forward to it. */
#include "gpu_win32.h"
#include "port/host.h"
#include "../../rt64/inproc.h"

#include <windows.h>
#include <wchar.h>

/* One word gives the type, the field and the name in the DLL, so no function can take the place of another. */
#define EACH_FUNCTION(DO) DO(interface) DO(start) DO(group_log) DO(write) DO(task) DO(vi) DO(mouse) DO(stick) DO(end)

static struct {
#define FIELD(word) __typeof__(conker_gpu_##word) *word##_;
    EACH_FUNCTION(FIELD)
} gpu;

static int find(HMODULE dll, const char *name, void *function) {
    FARPROC found = GetProcAddress(dll, name);
    if (found == NULL) {
        port_log("the files of this package do not belong together: conker-gpu.dll has no %s", name);
        return 0;
    }
    memcpy(function, &found, sizeof(found));
    return 1;
}

int port_gpuLoad(void) {
    static WCHAR path[32768];
    DWORD length = GetModuleFileNameW(NULL, path, ARRAYSIZE(path));
    WCHAR *name = wcsrchr(path, L'\\');
    HMODULE dll;
    if (length == 0 || length >= ARRAYSIZE(path) || name == NULL || (size_t)(++name - path) + 15 > ARRAYSIZE(path)) {
        port_log("cannot find the program's folder: Windows error %lu", (unsigned long)GetLastError());
        return 0;
    }
    wcscpy(name, L"conker-gpu.dll");
    /* SDL and Vulkan load more DLLs by name later. Keep the current folder and PATH out of that search too. */
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        port_log("cannot set the folders of the DLL search: Windows error %lu", (unsigned long)GetLastError());
        return 0;
    }
    dll = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (dll == NULL) {
        DWORD error = GetLastError();
        port_log("cannot load conker-gpu.dll from the program's folder: Windows error %lu%s", (unsigned long)error,
                 error == ERROR_MOD_NOT_FOUND ? " (the file or a DLL that it needs is missing)" : "");
        return 0;
    }
#define FIND(word) if (!find(dll, "conker_gpu_" #word, &gpu.word##_)) return 0;
    EACH_FUNCTION(FIND)
    if (strcmp(gpu.interface_(), CONKER_GPU_INTERFACE)) {
        port_log("the files of this package do not belong together: conker-gpu.dll is from another build");
        return 0;
    }
    return 1;
}

int conker_gpu_start(int compare, ConkerGraphics graphics, int aspect[2]) {
    return gpu.start_(compare, graphics, aspect);
}

int conker_gpu_group_log(void) {
    return gpu.group_log_();
}

void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    gpu.write_(address, pixels, count);
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    gpu.task_(header, commands, payload, colors, pixels, side);
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    gpu.vi_(regs, pixels, comparison);
}

void conker_gpu_mouse(int movement[2], int playing) {
    gpu.mouse_(movement, playing);
}

void conker_gpu_stick(const double turned[2], int ticks, unsigned long long read) {
    gpu.stick_(turned, ticks, read);
}

void conker_gpu_end(void) {
    gpu.end_();
}
