// draw.h - the 1-bit canvas lichess draws on, and the drawing it needs.
//
// The canvas is CANVAS_W x CANVAS_H pixels, upright (portrait), one bit per pixel, row by row:
// byte (y * CANVAS_STRIDE + x / 8), bit 7 = the leftmost pixel, 1 = black. A display backend
// (display.h) shows it. The layout in lichess.c is made for this size; see PORTING.md for other sizes.
#ifndef DRAW_H
#define DRAW_H
#include <stdint.h>

#define CANVAS_W 540
#define CANVAS_H 960
#define CANVAS_STRIDE ((CANVAS_W + 7) / 8)

extern uint8_t canvas[CANVAS_H][CANVAS_STRIDE];

// Four levels. The canvas is black and white, so the greys are patterns: dark grey a 50% checker,
// light grey one dot in four.
enum { BLACK, DARK, LIGHT, WHITE };

void canvas_clear(void);                                           // all white
void px(int x, int y, int level);
void rect(int x0, int y0, int x1, int y1, int level);              // x1, y1 exclusive
void box(int x0, int y0, int x1, int y1, int thick, int level);    // an outline
void disc(int cx, int cy, int r, int level);
int  text(int x, int y, int scale, const char* s, int level, int max);   // 8x8 font; returns the end x
void text_c(int cx, int y, int scale, const char* s, int level);         // centred on cx
int  canvas_write_pgm(const char* path);                          // testing: 0 ok, -1 failed
#endif
