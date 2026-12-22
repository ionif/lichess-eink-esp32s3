// draw.c - drawing on the 1-bit canvas (see draw.h).
#include <stdio.h>
#include <string.h>
#include "draw.h"
#include "font8x8_basic.h"

uint8_t canvas[CANVAS_H][CANVAS_STRIDE];

void canvas_clear(void) { memset(canvas, 0, sizeof(canvas)); }

static int ink(int x, int y, int level) {
    return level == BLACK || (level == DARK && !((x + y) & 1)) || (level == LIGHT && !(x & 1) && !(y & 1));
}
void px(int x, int y, int level) {
    if (x < 0 || x >= CANVAS_W || y < 0 || y >= CANVAS_H) return;
    uint8_t m = (uint8_t)(0x80u >> (x & 7));
    if (ink(x, y, level)) canvas[y][x >> 3] |= m; else canvas[y][x >> 3] &= (uint8_t)~m;
}
// A row's pattern byte for a level: the same dots as px() (bit 7 = x divisible by 8, so even x).
static uint8_t pattern(int y, int level) {
    switch (level) {
    case BLACK: return 0xFF;
    case DARK:  return (y & 1) ? 0x55 : 0xAA;
    case LIGHT: return (y & 1) ? 0x00 : 0xAA;
    default:    return 0x00;
    }
}
void rect(int x0, int y0, int x1, int y1, int level) {   // whole bytes where it can
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > CANVAS_W) x1 = CANVAS_W;
    if (y1 > CANVAS_H) y1 = CANVAS_H;
    if (x0 >= x1 || y0 >= y1) return;
    int b0 = x0 >> 3, b1 = (x1 - 1) >> 3;
    uint8_t m0 = (uint8_t)(0xFFu >> (x0 & 7)), m1 = (uint8_t)(0xFFu << (7 - ((x1 - 1) & 7)));
    for (int y = y0; y < y1; ++y) {
        uint8_t* row = canvas[y];
        uint8_t pat = pattern(y, level);
        if (b0 == b1) { uint8_t m = m0 & m1; row[b0] = (uint8_t)((row[b0] & ~m) | (pat & m)); continue; }
        row[b0] = (uint8_t)((row[b0] & ~m0) | (pat & m0));
        if (b1 - b0 > 1) memset(row + b0 + 1, pat, (size_t)(b1 - b0 - 1));
        row[b1] = (uint8_t)((row[b1] & ~m1) | (pat & m1));
    }
}
void box(int x0, int y0, int x1, int y1, int t, int l) {
    rect(x0, y0, x1, y0 + t, l); rect(x0, y1 - t, x1, y1, l); rect(x0, y0, x0 + t, y1, l); rect(x1 - t, y0, x1, y1, l);
}
void disc(int cx, int cy, int r, int l) {
    for (int y = -r; y <= r; ++y) for (int x = -r; x <= r; ++x) if (x * x + y * y <= r * r) px(cx + x, cy + y, l);
}
int text(int x, int y, int sc, const char* s, int l, int max) {
    for (int n = 0; *s && n < max; ++s, ++n, x += 8 * sc) {
        unsigned char c = (unsigned char)*s;
        if (c >= 128) c = '?';
        for (int r = 0; r < 8; ++r) for (int b = 0; b < 8; ++b)
            if (font8x8_basic[c][r] >> b & 1) rect(x + b * sc, y + r * sc, x + (b + 1) * sc, y + (r + 1) * sc, l);
    }
    return x;
}
void text_c(int cx, int y, int sc, const char* s, int l) { int n = (int)strlen(s); text(cx - n * 4 * sc, y, sc, s, l, n); }
int canvas_write_pgm(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) { perror(path); return -1; }
    fprintf(f, "P5\n%d %d\n255\n", CANVAS_W, CANVAS_H);
    for (int y = 0; y < CANVAS_H; ++y) for (int x = 0; x < CANVAS_W; ++x) fputc(canvas[y][x >> 3] >> (7 - (x & 7)) & 1 ? 0 : 255, f);
    return fclose(f) ? -1 : 0;
}
