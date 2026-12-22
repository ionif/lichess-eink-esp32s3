# lichess-eink-esp32s3
#   make                      the host build: display_pgm.c (pictures to lichess.pgm, taps on stdin)
#   make DISPLAY=papers3      the M5Stack PaperS3 under Linux-on-ESP32-S3 (/dev/epd); cross-compile with
#                             CC=xtensa-esp32s3-linux-uclibcfdpic-gcc and CFLAGS/LDFLAGS for that toolchain
# Needs libcurl.
DISPLAY ?= pgm
CC      ?= cc
CFLAGS  ?= -O2
CFLAGS  += -Wall -Wextra -std=gnu11
LDLIBS  += -lcurl
NET     ?= curl
SRC = src/lichess.c src/draw.c src/display_$(DISPLAY).c src/net_$(NET).c

lichess: $(SRC) src/*.h
	$(CC) $(CFLAGS) $(SRC) -o $@ $(LDFLAGS) $(LDLIBS)

clean:
	rm -f lichess lichess.pgm

.PHONY: clean
