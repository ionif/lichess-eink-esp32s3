// display_pgm.c - a stand-in display for a computer: no screen, each picture is written to a PGM
// image, and taps are typed on stdin. For trying lichess without hardware, for tests, and as the
// smallest example of a backend (see PORTING.md).
//
//   LICHESS_PGM=FILE      the picture after every change (default lichess.pgm); open it in any viewer
//   LICHESS_PGM_ALL=DIR   also keep every picture as DIR/0001.pgm, 0002.pgm, ...
// Input, one command a line: "tap X Y" (finger down and up at canvas X, Y), "down X Y", "up", "q".
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "display.h"
#include "draw.h"

static const char* out;
static const char* all;
static int nshown;

int disp_open(void) {
    out = getenv("LICHESS_PGM");
    if (!out) out = "lichess.pgm";
    all = getenv("LICHESS_PGM_ALL");
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    return 0;
}
void disp_show(void) {
    canvas_write_pgm(out);
    if (all) { char p[512]; snprintf(p, sizeof(p), "%s/%04d.pgm", all, ++nshown); canvas_write_pgm(p); }
}
int disp_wait_fd(void) { return STDIN_FILENO; }

void disp_input(void (*touch)(int n, int x, int y), void (*key)(int c)) {
    static char buf[512];
    static int len;
    ssize_t r = read(STDIN_FILENO, buf + len, sizeof(buf) - 1 - (size_t)len);
    if (r > 0) len += (int)r;
    buf[len] = 0;
    char* nl;
    while ((nl = strchr(buf, '\n'))) {
        *nl = 0;
        int x, y;
        if (sscanf(buf, "tap %d %d", &x, &y) == 2) { touch(1, x, y); touch(0, 0, 0); }
        else if (sscanf(buf, "down %d %d", &x, &y) == 2) touch(1, x, y);
        else if (!strncmp(buf, "up", 2)) touch(0, 0, 0);
        else if (buf[0]) key((unsigned char)buf[0]);
        len -= (int)(nl + 1 - buf);
        memmove(buf, nl + 1, (size_t)len + 1);
    }
    if (r == 0 && !len) key('q');   // end of input: done
}
void disp_dump(const char* path) { canvas_write_pgm(path); }
void disp_close(void) {}
