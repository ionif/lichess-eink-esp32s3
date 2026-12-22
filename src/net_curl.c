// net_curl.c - net.h on libcurl: one multi handle drives the streams, one easy handle (reused, so its
// connection stays open) does the short requests.
// Certificates: LICHESS_CA (a PEM file), else /usr/share/browse/roots.pem if it is there (the PaperS3
// image), else libcurl's own.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <curl/curl.h>
#include "net.h"

static char base[200], auth[200];
static struct curl_slist* hdrs;
static CURLM* multi;
static CURL* req;
struct stream { CURL* h; char buf[16384]; int len; void (*line)(char*); };
static struct stream st[NET_NSTREAMS];
char net_reply[8192];
static size_t reply_len;

int net_init(const char* base_url, const char* token) {
    snprintf(base, sizeof(base), "%s", base_url);
    if (curl_global_init(CURL_GLOBAL_DEFAULT)) return -1;
    multi = curl_multi_init();
    snprintf(auth, sizeof(auth), "Authorization: Bearer %s", token);
    hdrs = curl_slist_append(NULL, auth);
    return multi && hdrs ? 0 : -1;
}
static void setup(CURL* h, const char* path) {
    char url[400];
    snprintf(url, sizeof(url), "%s%s", base, path);
    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "lichess-eink-esp32s3/0.1");
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(h, CURLOPT_BUFFERSIZE, 4096L);   // small buffers: the PaperS3 has little memory
    const char* ca = getenv("LICHESS_CA");
    if (!ca && !access("/usr/share/browse/roots.pem", R_OK)) ca = "/usr/share/browse/roots.pem";
    if (ca) curl_easy_setopt(h, CURLOPT_CAINFO, ca);
}
static size_t on_stream(char* p, size_t sz, size_t n, void* u) {
    struct stream* s = u;
    size_t len = sz * n;
    for (size_t i = 0; i < len; ++i) {
        if (p[i] == '\n') { s->buf[s->len] = 0; if (s->len) s->line(s->buf); s->len = 0; continue; }
        if (s->len < (int)sizeof(s->buf) - 1) s->buf[s->len++] = p[i];
    }
    return len;
}
void net_close(int i) {
    struct stream* s = &st[i];
    if (!s->h) return;
    curl_multi_remove_handle(multi, s->h); curl_easy_cleanup(s->h); s->h = NULL; s->len = 0;
}
void net_open(int i, const char* path, const char* post, void (*fn)(char*)) {
    struct stream* s = &st[i];
    net_close(i);
    s->h = curl_easy_init(); s->line = fn; s->len = 0;
    setup(s->h, path);
    if (post) curl_easy_setopt(s->h, CURLOPT_COPYPOSTFIELDS, post);
    curl_easy_setopt(s->h, CURLOPT_WRITEFUNCTION, on_stream);
    curl_easy_setopt(s->h, CURLOPT_WRITEDATA, s);
    curl_easy_setopt(s->h, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_multi_add_handle(multi, s->h);
}
static size_t on_reply(char* p, size_t sz, size_t n, void* u) {
    (void)u;
    size_t len = sz * n, k = len < sizeof(net_reply) - 1 - reply_len ? len : sizeof(net_reply) - 1 - reply_len;
    memcpy(net_reply + reply_len, p, k); reply_len += k; net_reply[reply_len] = 0;
    return len;
}
long net_request(const char* path, const char* post) {
    if (!req) req = curl_easy_init();
    curl_easy_reset(req);
    setup(req, path);
    curl_easy_setopt(req, CURLOPT_TIMEOUT, 20L);
    if (post) curl_easy_setopt(req, CURLOPT_COPYPOSTFIELDS, post);
    curl_easy_setopt(req, CURLOPT_WRITEFUNCTION, on_reply);
    reply_len = 0; net_reply[0] = 0;
    long code = 0;
    CURLcode rc = curl_easy_perform(req);
    if (rc == CURLE_OK) curl_easy_getinfo(req, CURLINFO_RESPONSE_CODE, &code);
    else fprintf(stderr, "lichess: %s: %s\n", path, curl_easy_strerror(rc));
    return code;
}
void net_poll(int fd, int ms, void (*done)(int s, long status)) {
    int running;
    curl_multi_perform(multi, &running);
    CURLMsg* m;
    int left;
    while ((m = curl_multi_info_read(multi, &left))) {
        if (m->msg != CURLMSG_DONE) continue;
        long code = 0;
        curl_easy_getinfo(m->easy_handle, CURLINFO_RESPONSE_CODE, &code);
        for (int i = 0; i < NET_NSTREAMS; ++i)
            if (st[i].h == m->easy_handle) { net_close(i); done(i, code); break; }
    }
    struct curl_waitfd in = { fd, CURL_WAIT_POLLIN, 0 };
    curl_multi_poll(multi, &in, fd >= 0 ? 1 : 0, ms, NULL);
}
void net_cleanup(void) {
    for (int i = 0; i < NET_NSTREAMS; ++i) net_close(i);
    if (req) curl_easy_cleanup(req);
    curl_multi_cleanup(multi); curl_slist_free_all(hdrs); curl_global_cleanup();
}
