#ifndef PORT_WIDESCREEN_MATH_H
#define PORT_WIDESCREEN_MATH_H

/* The shape of all 292 columns of the picture (ADR 0024). The game leaves 2 columns black on each side, so
 * the 288 columns between them fill the window. The caller keeps the shape of the first nonempty drawable
 * for the session. A zero size means that the caller must wait for a drawable. */
typedef struct {
    int width, height;
} WideAspect;

typedef struct {
    int x, y, width, height;
} WideViewport;

/* The shape for a window: 292:216 up to 4:3, 146:81 from 16:9 on. Both numbers are at most 65535, and 73 divides the
 * width. So it is reduced except for that factor. */
WideAspect wide_target(int width, int height);
/* The shape that a recording stored or that the renderer reported: the same numbers, inside those limits.
 * Recordings before version 1.1.0 hold the shape of the window, 16:9 at most, and keep their side bars. */
WideAspect wide_stored(int width, int height);
float wide_scale(WideAspect target);
/* The place of the 288 columns in a window. */
WideViewport wide_viewport(WideAspect target, int width, int height);

/* Apply once to fresh game results, before guMtxF2L and the visibility tests. */
void wide_projection(float projection[4][4], float k);
void wide_planes(float planes[4][3], float k);
float wide_slopeX(float slope, float k);

#endif
