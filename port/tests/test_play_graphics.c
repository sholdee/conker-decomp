/* Report what the in-process renderer would receive, without opening a window. */
#include "../src/play/play_graphics.h"
#include "../src/platform/bestmodel.h"
#include <stdio.h>

static int bestModel;
void port_bestModelStart(void) { bestModel = 1; }

int main(int argc, char **argv) {
    ConkerGraphics graphics = port_playGraphics(argc, argv);
    printf("%d %d", graphics.interpolation, graphics.widescreen);
    if (graphics.aspect[0]) printf(" %d:%d", graphics.aspect[0], graphics.aspect[1]);
    if (graphics.rate) printf(" rate=%d", graphics.rate);
    if (graphics.msaa) printf(" msaa=%d", graphics.msaa);
    if (graphics.supersample) printf(" supersample=%d", graphics.supersample);
    if (graphics.resolution) printf(" resolution=%d", graphics.resolution);
    if (bestModel) printf(" best-model");
    puts("");
    return 0;
}
