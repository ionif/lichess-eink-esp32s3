// display.h - what lichess needs from a display. One backend file implements it:
//   display_papers3.c  M5Stack PaperS3 under Linux-on-ESP32-S3 (/dev/epd, touch on stdin)
//   display_pgm.c      a host stand-in: each picture to a PGM file, taps typed on stdin (testing, porting)
// See PORTING.md for writing another.
#ifndef DISPLAY_H
#define DISPLAY_H

// Start the display and touch. Returns 0, or -1 (with a message on stderr).
int disp_open(void);

// Show the canvas (draw.h). Called after every change; the backend sends only what changed if it
// can. E-ink backends should prefer a fast black-and-white update: lichess never draws real greys.
void disp_show(void);

// A file descriptor that becomes readable when input is waiting (lichess waits on it together with
// the network), or -1: then lichess just checks disp_input() every 200 ms.
int disp_wait_fd(void);

// Deliver waiting input, without blocking:
//   touch(n, x, y)  n = fingers down (0 = lifted), x, y = canvas coordinates of the first finger
//   key(c)          a key from a keyboard, if there is one ('q' quits)
void disp_input(void (*touch)(int n, int x, int y), void (*key)(int c));

// Testing (optional, may do nothing): write the canvas as it is now to a PGM file.
void disp_dump(const char* path);

// Put the display back as it was.
void disp_close(void);
#endif
