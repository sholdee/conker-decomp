/* The 4 GB windows of src/play/play_window.h, on Linux and Windows. A 32-bit program gets none.
   The last part takes and gives back more addresses than a program has (128 TB). So it fails if a part of a window, or
   of the room for its alignment, stays taken. It never holds more than one window at a time.
   Exit code 77 (skipped): the machine does not give this program the addresses for three windows. */
#include <stdint.h>
#include <stdio.h>
#include "../src/play/play_window.h"

#define EXPECT(expr) do { \
        if (!(expr)) { \
            fprintf(stderr, "play_window line %d: %s\n", __LINE__, #expr); \
            return 1; \
        } \
    } while (0)

int main(void) {
#ifndef PORT_64BIT
    EXPECT(!play_reserveWindow());
#else
    enum { AT = 0x12345000, BYTES = 10000 };
    char *windows[3];
    for (int i = 0; i < 3; i++) {
        windows[i] = play_reserveWindow();
        if (!windows[i]) {
            printf("play_window: skipped: no addresses for window %d of 3 (is there a limit, ulimit -v?)\n", i + 1);
            return 77;
        }
    }
    for (int i = 0; i < 3; i++) {
        EXPECT(!(uint32_t)(uintptr_t)windows[i]);
        for (int k = 0; k < i; k++) EXPECT(windows[k] != windows[i]);
        EXPECT(play_commitWindow(windows[i] + AT, BYTES) && play_commitWindow(windows[i] + 0xfffff000u, 4096));
        for (int k = 0; k < BYTES; k++) EXPECT(!windows[i][AT + k]);
        windows[i][AT + BYTES - 1] = windows[i][0xffffffffu] = 1;
        EXPECT(play_commitWindow(windows[i] + AT, BYTES) && windows[i][AT + BYTES - 1] == 1);
    }
    for (int i = 0; i < 3; i++) play_releaseWindow(windows[i]);
    for (int i = 0; i < 40000; i++) {
        char *window = play_reserveWindow();
        EXPECT(window && !(uint32_t)(uintptr_t)window);
        play_releaseWindow(window);
    }
#endif
    return 0;
}
