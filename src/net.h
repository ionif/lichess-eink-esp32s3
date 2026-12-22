// net.h - what lichess needs from the network: HTTPS to lichess.org with the token, a few long-lived
// streams of JSON lines (newline-delimited), and short requests. One file implements it:
//   net_curl.c   libcurl (Linux, macOS, Linux-on-ESP32-S3)
// An ESP-IDF build would add net_espidf.c (esp_http_client); see PORTING.md.
#ifndef NET_H
#define NET_H
#include <stddef.h>

// The streams lichess keeps open, one slot each.
enum { NET_GAME, NET_EVENTS, NET_SEEK, NET_MOVE, NET_NSTREAMS };

// base_url: "https://lichess.org" (or a stand-in server for testing). Returns 0, or -1.
int  net_init(const char* base_url, const char* token);
void net_cleanup(void);

// Open stream slot s (closing what was there): GET path, or POST the form body `post` ("" = empty
// POST). Each complete line of the answer goes to line() as it arrives (empty keep-alive lines are
// skipped). Lines longer than 16 KB are cut.
void net_open(int s, const char* path, const char* post, void (*line)(char* text));
void net_close(int s);

// A short request, waiting for the answer (up to 20 s). Returns the HTTP status (0 = no answer);
// the body is in net_reply (cut at 8 KB).
long net_request(const char* path, const char* post);
extern char net_reply[8192];

// Wait up to ms milliseconds for network activity, or for fd to become readable (fd -1: none), and
// handle what came (line() calls). For each stream that ended since, done(s, http_status) is called
// with the slot already closed; done may open it again.
void net_poll(int fd, int ms, void (*done)(int s, long status));
#endif
