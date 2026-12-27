/* External test process. The viewer interprets the user's original rspboot
   and audio programs. Nothing from this executable is linked into the port. */
#include "../../viewer/wasm/rsp/rsp.h"
#include <stdio.h>

static uint8_t ram[0x810000];

int main(void) {
    rsp_reset();
    rsp_bindRdram(ram, sizeof(ram));
    if (fread(rsp.mem + 0x1000, 1, 0xd0, stdin) != 0xd0 ||
        fread(rsp.mem + 0xfc0, 1, 64, stdin) != 64 ||
        fread(ram, 1, sizeof(ram), stdin) != sizeof(ram)) return 1;
    rsp_setPc(0);
    rsp_run(2000000);
    if ((rsp_status() & 3) != 3) {
        fprintf(stderr, "original audio microcode did not break (PC %x)\n", rsp.pc);
        return 1;
    }
    return fwrite(rsp.mem, 1, 4096, stdout) != 4096 ||
           fwrite(ram, 1, 0x800000, stdout) != 0x800000;
}
