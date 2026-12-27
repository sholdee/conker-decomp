#include "../src/replay/avout.h"
#include <stdio.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    OSViMode mode = {0};
    mode.comRegs.ctrl = VI_CTRL_TYPE_16 | VI_CTRL_DITHER_FILTER_ON;
    mode.comRegs.width = 292;
    mode.fldRegs[0].origin = mode.fldRegs[1].origin = 584;
    CHECK(port_avPackedScanout(&mode, 292));
    CHECK(!port_avPackedScanout(&mode, 320));
    mode.comRegs.ctrl = VI_CTRL_TYPE_32;
    CHECK(!port_avPackedScanout(&mode, 292));
    mode.comRegs.ctrl = VI_CTRL_TYPE_16;
    mode.fldRegs[0].origin = 0;
    CHECK(!port_avPackedScanout(&mode, 292));
    mode.fldRegs[0].origin = 584;
    mode.fldRegs[1].origin = 1168;
    CHECK(!port_avPackedScanout(&mode, 292));
    return 0;
}
