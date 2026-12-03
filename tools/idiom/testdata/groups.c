s32 grid_scan(Grid *grid, s32 count, f32 top) {
    s32 i;
    s32 best;
    s32 mode;
    s32 flags;
    s32 extraFlags;
    f32 h;
    f32 spare;
    f32 limit;

    best = -1;
    limit = top;
    flags = 0;
    extraFlags = 0;
    for (i = 0; i < count; i++) {
        h = grid->cells[i].height / 256.0f;
        if (limit < h) {
            limit = h;
            best = i;
        }
        if (h < top) {
            flags = grid->cells[i].flags;
        }
    }
    if (grid->mode == 2) {
        for (i = 0; i < count; i++) {
            h = grid->cells[i].height / 256.0f;
            if (h < limit) {
                limit = h;
            }
        }
    } else {
        for (i = 0; i < count; i++) {
            h = grid->cells[i].bottom / 256.0f;
            if (h < top) {
                extraFlags = grid->cells[i].flags;
            }
        }
    }
    h = grid->scale;
    if ((flags & 0x1F) == 8 && (extraFlags & 0x1F) == 8) {
        best = 0;
    }
    mode = grid->mode;
    switch (mode) {
    case 0:
        best += 1;
        break;
    case 2:
    case 5:
    default:
        best += 2;
        break;
    }
    if (best != 0 && mode != 0) {
        grid->top = limit + h;
    }
    return best;
}
