// display_papers3.c - the M5Stack PaperS3 (ESP32-S3, 4.7" 960x540 e-ink, GT911 touch) running
// Linux-on-ESP32-S3 (github.com/svermigo/Linux-on-esp32-S3) with the PaperS3 panel engine: pictures go to
// /dev/epd as packets, touches come back on stdin.
//
// The panel is landscape (960 wide, 540 rows); the canvas is upright, so canvas x is panel row 539-x and
// canvas y is the column. Only what changed is turned and sent: changed panel rows as "ESC _ p x"
// column packets (black and white), then "ESC ] pbsync BEL" to show them together.
// Env: LICHESS_EPD=FILE writes the packet stream to FILE instead of /dev/epd (testing on a host).
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include "display.h"
#include "draw.h"

#define PANEL_COLS 960                  // a panel row: canvas y 0..959
#define PANEL_ROWS 540                  // canvas x 0..539
#define LBYTES (PANEL_COLS / 8)         // bytes in a panel row: bit (y & 7) of byte y / 8
#define MAXPKT 512
#define HDR 10

static int epd = -1, raw;
static struct termios saved;
static uint8_t panel[PANEL_ROWS][LBYTES], shown[PANEL_ROWS][LBYTES];
static uint8_t last[CANVAS_H][CANVAS_STRIDE];   // the canvas at the last disp_show

static void put(const void* p, size_t n) {
    while (n) {
        ssize_t r = write(epd, p, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return;
        p = (const char*)p + r; n -= (size_t)r;
    }
}
static void ctl(const char* s) { put(s, strlen(s)); }

int disp_open(void) {
    const char* file = getenv("LICHESS_EPD");
    const char* dev = file ? file : "/dev/epd";
    epd = open(dev, O_WRONLY | O_CREAT | (file ? O_TRUNC : 0), 0644);
    if (epd < 0) { perror(dev); return -1; }
    if (isatty(STDIN_FILENO) && !tcgetattr(STDIN_FILENO, &saved)) {   // touches arrive as bytes: raw, no echo
        struct termios t = saved;
        t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG); t.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        raw = !tcsetattr(STDIN_FILENO, TCSANOW, &t);
    }
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    ctl("\033]pbgfx=3\007");            // full screen, starts white (shown[] and last[] are white too)
    ctl("\033]pbtouch=1\007");          // raw touch reports
    return 0;
}

// Turn the canvas area that changed since the last call into panel rows.
static void turn(void) {
    int y0 = -1, y1 = -1, b0 = CANVAS_STRIDE, b1 = -1;
    for (int y = 0; y < CANVAS_H; ++y) {
        if (!memcmp(canvas[y], last[y], CANVAS_STRIDE)) continue;
        if (y0 < 0) y0 = y;
        y1 = y;
        int l = 0, h = CANVAS_STRIDE - 1;
        while (canvas[y][l] == last[y][l]) ++l;
        while (canvas[y][h] == last[y][h]) --h;
        if (l < b0) b0 = l;
        if (h > b1) b1 = h;
        memcpy(last[y], canvas[y], CANVAS_STRIDE);
    }
    if (y0 < 0) return;
    y0 &= ~7;
    for (int by = y0; by <= y1; by += 8)          // 8x8 blocks: canvas rows by..by+7, bytes b0..b1
        for (int b = b0; b <= b1; ++b)
            for (int j = 0; j < 8; ++j) {         // canvas x = 8b + j -> panel row 539 - x
                int x = 8 * b + j;
                if (x >= PANEL_ROWS) break;
                uint8_t v = 0;
                for (int i = 0; i < 8 && by + i < CANVAS_H; ++i) v |= (uint8_t)((canvas[by + i][b] >> (7 - j) & 1) << i);
                panel[PANEL_ROWS - 1 - x][by >> 3] = v;
            }
}

void disp_show(void) {
    turn();
    unsigned char pkt[MAXPKT];
    int y = 0;
#define SAME(r) (!memcmp(panel[r], shown[r], LBYTES))
    while (y < PANEL_ROWS) {                       // runs of changed panel rows, the changed bytes of each
        if (SAME(y)) { ++y; continue; }
        int lo = LBYTES, hi = -1, y1 = y;
        while (y1 < PANEL_ROWS && !SAME(y1)) {
            int l = 0, h = LBYTES - 1;
            while (panel[y1][l] == shown[y1][l]) ++l;
            while (panel[y1][h] == shown[y1][h]) --h;
            int nlo = l < lo ? l : lo, nhi = h > hi ? h : hi;
            if ((y1 - y + 1) * (nhi - nlo + 1) > MAXPKT - HDR) break;
            lo = nlo; hi = nhi; ++y1;
        }
        int nb = hi - lo + 1, nc = y1 - y, x0 = PANEL_ROWS - y1;   // packet columns ascend = rows descend
        pkt[0] = 0x1b; pkt[1] = '_'; pkt[2] = 'p'; pkt[3] = 'x';
        pkt[4] = (unsigned char)x0; pkt[5] = (unsigned char)(x0 >> 8); pkt[6] = (unsigned char)lo; pkt[7] = (unsigned char)nb;
        pkt[8] = (unsigned char)nc; pkt[9] = (unsigned char)(nc >> 8);
        unsigned char* p = pkt + HDR;
        for (int r = y1 - 1; r >= y; --r) { memcpy(p, panel[r] + lo, (size_t)nb); p += nb; memcpy(shown[r], panel[r], LBYTES); }
        put(pkt, (size_t)(p - pkt));
        y = y1;
    }
#undef SAME
    ctl("\033]pbsync\007");
}

int disp_wait_fd(void) { return STDIN_FILENO; }

static int two(const unsigned char* p) { return ((p[0] - '0') << 6) | (p[1] - '0'); }
// Touch reports: "ESC G T n" then n fingers of 4 bytes (x and y, 6 bits a byte, offset '0'), upright.
// Other ESC G x reports are 3 bytes. Anything else is a key.
void disp_input(void (*touch)(int n, int x, int y), void (*key)(int c)) {
    static unsigned char buf[256];
    static int len, stale;
    ssize_t r = read(STDIN_FILENO, buf + len, sizeof(buf) - (size_t)len);
    if (r > 0) len += (int)r;
    int i = 0;
    while (i < len) {
        if (buf[i] != 0x1b) { key(buf[i] == 3 ? 'q' : buf[i]); ++i; continue; }
        int have = len - i;
        if (have < 3) break;
        if (buf[i + 1] == 'G' && buf[i + 2] == 'T') {
            if (have < 4) break;
            int n = buf[i + 3] - '0';
            if (n < 0 || n > 2) { i += 4; continue; }
            if (have < 4 + 4 * n) break;
            touch(n, n ? two(buf + i + 4) : 0, n ? two(buf + i + 6) : 0);
            i += 4 + 4 * n; continue;
        }
        i += 3;
    }
    if (i >= len) len = 0; else if (i > 0) { memmove(buf, buf + i, (size_t)(len - i)); len -= i; }
    if (len && r <= 0) { if (++stale > 10) { len = 0; stale = 0; } } else stale = 0;   // a cut-off report
}

void disp_dump(const char* path) { canvas_write_pgm(path); }

void disp_close(void) {
    if (epd >= 0) { ctl("\033]pbtouch=0\007"); ctl("\033]pbgfx=0\007"); close(epd); epd = -1; }
    if (raw) { tcsetattr(STDIN_FILENO, TCSANOW, &saved); raw = 0; }
}
