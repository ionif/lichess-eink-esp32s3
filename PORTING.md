# Porting to another screen or system

The chess and Lichess code (`src/lichess.c`) talks to the hardware through two small interfaces.
Write one file for each that your hardware needs, add it to the build, and nothing else changes.

## A display: `src/display.h`

lichess draws into a **1-bit canvas of 540x960 pixels, upright** (`canvas` in `src/draw.h`): row by
row, `CANVAS_STRIDE` (68) bytes a row, bit 7 = the leftmost pixel, 1 = black. Your file provides:

| Function | What it does |
|---|---|
| `int disp_open(void)` | Start the screen and touch; 0 = ok. The screen starts white. |
| `void disp_show(void)` | Show the canvas. Called after every change, so send only what changed if you can (keep a copy of what you last sent and compare rows). On e-ink, use a fast black-and-white update: lichess never draws real greys. |
| `int disp_wait_fd(void)` | A file descriptor that becomes readable when input waits, or -1 (lichess then checks every 200 ms). |
| `void disp_input(touch, key)` | Deliver waiting input without blocking: `touch(n, x, y)` with n fingers down (0 = lifted) at canvas x, y; `key(c)` for a keyboard ('q' quits). Report a press as n=1, then n=0 on lift: buttons act on lift, the board on press. |
| `void disp_dump(const char* path)` | Optional: write the canvas to a PGM (`canvas_write_pgm` does it). |
| `void disp_close(void)` | Put the screen back. |

Start from `src/display_pgm.c` (about 50 lines): it shows everything a backend has to do, with no
hardware. `src/display_papers3.c` is a real one: it turns the canvas sideways for a landscape panel and
sends only changed rows.

**Another size.** The layout in `lichess.c` (board at x 14, y 78, 64-pixel squares, buttons, text) is
made for 540x960. Two ways:
- *Scale in the display file*: keep the 540x960 canvas and scale it to your panel in `disp_show`
  (nearest pixel is fine for these shapes), and scale touches back. Easiest; works for anything
  portrait and roughly the same shape (for example 480x800, 600x1024).
- *Change the layout*: `CANVAS_W`/`CANVAS_H` in `draw.h` and the positions in `lichess.c`'s drawing
  functions (`draw_game`, `draw_menu`, `draw_seek`). The squares (`SQ`) and pieces are 64 and 56 pixels;
  `tools/mkpieces.swift` makes pieces of another size (`N`).

Build with `make DISPLAY=yourname` for `src/display_yourname.c`.

## A network: `src/net.h`

| Function | What it does |
|---|---|
| `net_init(base_url, token)` | Remember the server (`https://lichess.org`) and the token; every request sends `Authorization: Bearer TOKEN`. |
| `net_open(slot, path, post, line)` | Open a long-lived request in one of 4 slots (game, events, seek, move): GET, or POST a form body (`post`, `""` = empty POST). Split what comes back at newlines and call `line(text)` for each non-empty line. |
| `net_close(slot)` | Stop it. |
| `net_request(path, post)` | A short request that waits for the answer (20 s at most): return the HTTP status (0 = no answer) and put the body in `net_reply`. |
| `net_poll(fd, ms, done)` | Wait up to ms for network data or for `fd` (the display's input) to be readable; handle what came; for each slot whose request ended, close it and call `done(slot, status)`. |

`src/net_curl.c` does this with libcurl's multi interface. Build with `make NET=yourname` for
`src/net_yourname.c`.

## Plain ESP-IDF (no Linux)

Not done yet; this is the plan:

- **Network**: `net_espidf.c` on `esp_http_client`: one client per slot, opened with
  `esp_http_client_open` and read with `esp_http_client_read` in `net_poll` (non-blocking, or one
  FreeRTOS task per open slot feeding a queue). Certificates: `esp_crt_bundle_attach`. Lichess streams
  are chunked `application/x-ndjson` and send an empty line every few seconds to keep alive.
- **Display**: your panel driver (for the PaperS3: epdiy or M5GFX) behind `display.h`; GT911 touch
  for input. `disp_wait_fd` returns -1.
- **Files and time** in `lichess.c`: the token and the time-control choice are read and written with
  `fopen` (`~/.lichess-token`, `~/.lichess-time`): point them at SPIFFS/LittleFS or NVS.
  `clock_gettime(CLOCK_MONOTONIC)`, `sleep`, `signal` and `getenv` need small stand-ins or ESP-IDF's
  newlib versions.
- **Memory**: the canvas is 64 KB and the four stream buffers 16 KB each: fine in PSRAM.
