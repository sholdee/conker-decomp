s32 rect_draw(Rect *r, s32 x, s32 y, f32 scale, s32 n) {
    s32 i;
    s32 w;
    f32 h;
    s32 cells[4];

    w = x * 4;
    cells[0] = 8 * y + n;
    cells[1] = (x + r->left) << 2;
    cells[2] = r->bottom << 5;
    rect_put(r, x * 2, (y * 4 > 0 ? y * 4 : 0), (x + n) * 2);
    h = scale * 2;
    h += (float)n * 4;
    for (i = 0; i < n * 3; i++) {
        w += cells[i & 3] << n;
    }
    w += r->right << 9;
    w += x << 2 << 1;
    w += n * 4U;
    return w + (1 << 3) + y * 256;
}
