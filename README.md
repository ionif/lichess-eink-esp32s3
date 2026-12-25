# lichess-eink-esp32s3

A little Lichess client for the ESP32-S3 and an e-ink screen. I wanted to play chess on my M5Stack
PaperS3, a 4.7-inch e-ink dev board, the way you'd play on a phone: pick a time control, tap a
piece, tap where it goes.

| The menu | A game against Stockfish |
|---|---|
| ![The menu with the time control list open](docs/menu.png) | ![A game against Stockfish](docs/game.png) |

This app was vibe-coded: most of the code, debugging and documentation was done by Claude Code,
and I tested it on the board. Expect rough edges, and read the code before relying on it.

## What it can do

You can play the computer (Stockfish, levels 1 to 8) or get paired with a real person in a casual
game. Tap one of your pieces and dots show where it can go; tap a square to move. You get both clocks,
the pieces each side has taken, and the last move marked on the board. You can resign, offer or accept
a draw, or leave a game running and pick it up again later.

Time controls go from 3+0 to 30+20. One thing to know: Lichess's Board API, which this uses, doesn't
allow bullet at all, and only allows blitz against the computer. The time menu marks which time
controls work for which.

Everything is black and white. E-ink is much quicker that way, so the dark squares are a dot pattern
rather than grey. It looks fine, and moves show up fast.

## What it runs on

Right now it runs on the PaperS3 under Linux. Yes, Linux on an ESP32-S3: my
[Linux on the M5Stack PaperS3](https://github.com/ionif/Linux-on-esp32-S3) port, based on
[svermigo's Linux-on-ESP32-S3](https://github.com/svermigo/Linux-on-esp32-S3), with a display and
touch engine I added for the PaperS3. On that system this is an ordinary Linux program.
It uses libcurl for HTTPS and draws to the panel through `/dev/epd`.

I'd like it to run on other e-ink screens too, so the hardware parts are kept small and separate. The
chess and Lichess code draws onto a plain 540x960 black-and-white picture in memory and never touches
the screen or the network directly. Two small interfaces do that:

- **Display and touch** ([`src/display.h`](src/display.h)): `display_papers3.c` drives the PaperS3.
  `display_pgm.c` lets you run it on a computer, saving each screen as an image.
- **Network** ([`src/net.h`](src/net.h)): `net_curl.c` uses libcurl.

To bring it to another screen, you write one display file. Running it on plain ESP-IDF or Arduino
(no Linux) also needs a network file built on `esp_http_client`. [PORTING.md](PORTING.md) walks
through both. I haven't done an ESP-IDF version yet; if you do, I'd love to hear about it.

## Setting up your Lichess token

The app signs in with a personal token from your own Lichess account:

1. On lichess.org, open *Preferences > API access tokens*
   ([lichess.org/account/oauth/token](https://lichess.org/account/oauth/token)) and create a token
   with **"Play games with the board API"** ticked.
2. Save it on the device as `~/.lichess-token`, or as a file called `lichess-token` on the microSD
   card. You can also set the `LICHESS_TOKEN` environment variable.

The token only ever goes to Lichess. Keep it out of git: `.gitignore` already covers those file names.

## Building it

To try it on a computer (macOS or Linux, with libcurl installed):

```sh
make
LICHESS_TOKEN=your-token ./lichess
```

There's no window: each screen is saved to `lichess.pgm`, which you can open in an image viewer. To
tap, type `tap X Y` and press Enter.

For the PaperS3, cross-compile with the Buildroot toolchain from the
[Linux port](https://github.com/ionif/Linux-on-esp32-S3). Its sysroot already
has libcurl and mbedTLS.

```sh
XTENSA_GNU_CONFIG=.../xtensa-dynconfig/esp32s3.so \
make DISPLAY=papers3 CC=.../host/bin/xtensa-esp32s3-linux-uclibcfdpic-gcc \
     CFLAGS=-Os LDFLAGS="-Wl,-z,stack-size=65536"
```

Then copy `lichess` to the board and start it from the panel's shell.

## Testing without hitting Lichess

A few environment variables help when you're working on it:

- `LICHESS_URL=http://127.0.0.1:PORT` points it at a stand-in server instead of lichess.org.
- `LICHESS_DUMP=FILE` saves the screen as a PGM image when it quits.
- `LICHESS_SECONDS=N` quits after N seconds.
- `LICHESS_BENCH=N` draws a game position N times and prints how long it took, with no network.
- `LICHESS_EPD=FILE` (PaperS3 display only) writes what would go to the panel into a file instead.

## What's in here

- `src/lichess.c`: the app itself. It covers the Lichess Board API, enough chess rules to show legal
  moves, the menus and the game screen.
- `src/draw.c`, `src/draw.h`: the 540x960 black-and-white canvas and the drawing functions.
- `src/display*`, `src/net*`: the two hardware interfaces and their implementations.
- `src/pieces.h`: the chess pieces. I drew them myself with `tools/mkpieces.swift`; run
  `cd src && swift ../tools/mkpieces.swift` to regenerate them.
- `src/font8x8_basic.h`: an 8x8 pixel font by Daniel Hepper, public domain.

## Licence

GPL-3.0 (see [LICENSE](LICENSE)). The font is public domain. This isn't affiliated with Lichess;
it just uses their public API. Lichess is free and open source, so if you enjoy playing there,
consider supporting them.
