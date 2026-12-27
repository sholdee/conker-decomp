#include "widescreen_math.h"

#include <math.h>
#include <stdint.h>

/* The game draws only columns 2 to 290 (view_setScissor, view_clampRect). These 288 fill the window. */
enum { originalWidth = 292, originalHeight = 216, shownWidth = 288 };

/* 292 columns whose 288 inner ones are 16:9. */
static const WideAspect original = {originalWidth, originalHeight}, widest = {146, 81};

WideAspect wide_stored(int width, int height) {
    if (width <= 0 || height <= 0) {
        return (WideAspect){0, 0};
    }
    if ((int64_t)width * original.height <= (int64_t)height * original.width) {
        return original;
    }
    if ((int64_t)width * widest.height >= (int64_t)height * widest.width) {
        return widest;
    }
    return (WideAspect){width, height};
}

static int64_t greatestDivisor(int64_t a, int64_t b) {
    while (b) {
        int64_t rest = a % b;
        a = b;
        b = rest;
    }
    return a;
}

WideAspect wide_target(int width, int height) {
    if (width <= 0 || height <= 0) {
        return (WideAspect){0, 0};
    }
    if ((int64_t)width * 3 <= (int64_t)height * 4) {
        return original;
    }
    if ((int64_t)width * 9 >= (int64_t)height * 16) {
        return widest;
    }
    /* 73 * width : 72 * height. Reduce it, but keep the factor 73 in the width: it tells the shape of a window from the one
     * of a recording that is older than this rule (wideColumns). */
    int64_t w = width, h = height, factor = greatestDivisor(w, h);
    w /= factor;
    h /= factor;
    factor = greatestDivisor(w, 72);
    w = 73 * (w / factor);
    h *= 72 / factor;
    /* The view_aspect of a movie holds at most 65535. */
    enum { most = 73 * 897 };
    if (w > most) {
        h = (h * most + w / 2) / w;
        w = most;
    }
    return wide_stored((int)w, (int)h);
}

float wide_scale(WideAspect target) {
    if (!target.height) {
        return 1.0f;
    }
    return (float)((target.width * (double)originalHeight) / (target.height * (double)originalWidth));
}

WideViewport wide_viewport(WideAspect target, int width, int height) {
    if (width <= 0 || height <= 0 || !target.width || !target.height) {
        return (WideViewport){0};
    }
    /* Fit in whole pixels, rounded up, so that no column stays dark. An odd extra pixel goes on the right or bottom. */
    int64_t shapeWidth = (int64_t)target.width * shownWidth, shapeHeight = (int64_t)target.height * originalWidth;
    if (width * shapeHeight < shapeWidth || height * shapeWidth < shapeHeight) {
        return (WideViewport){0}; /* less than one row or column, such as 1 x 648 */
    }
    int64_t w = (height * shapeWidth + shapeHeight - 1) / shapeHeight;
    int64_t h = (width * shapeHeight + shapeWidth - 1) / shapeWidth;
    int fitWidth = w < width ? (int)w : width;
    int fitHeight = h < height ? (int)h : height;
    return (WideViewport){(width - fitWidth) / 2, (height - fitHeight) / 2, fitWidth, fitHeight};
}

void wide_projection(float projection[4][4], float k) {
    /* guPerspectiveF stores scale * cot(horizontal angle / 2).
     * Dividing it by K gives the angle 2 atan(K tan(old / 2)). */
    if (k != 1.0f) {
        projection[0][0] /= k;
    }
}

void wide_planes(float planes[4][3], float k) {
    if (k == 1.0f) {
        return;
    }
    /* view_buildFrustumPlanes puts the two sides first. Restore unit
     * length so view_testCylinderInView can compare against a radius. */
    for (int i = 0; i < 2; ++i) {
        float *p = planes[i];
        p[0] /= k;
        float length = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        p[0] /= length;
        p[1] /= length;
        p[2] /= length;
    }
}

float wide_slopeX(float slope, float k) {
    return slope / k;
}
