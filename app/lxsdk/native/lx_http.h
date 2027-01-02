#ifndef LX_HTTP_H
#define LX_HTTP_H

#include <stddef.h>

/* Bytes with a 0 behind them; p is NULL while there are none. */
struct lx_text {
    char *p;
    size_t n, cap;
};

/* An answer: its HTTP status, its header lines as they came (those of a redirect before it too), and its body. lx_answer_free frees it. */
struct lx_answer {
    int status;
    struct lx_text head, body;
};

/* The largest body an answer may have: it is all in memory. */
#define LX_BODY_MAX (64 << 20)

/* This request is one for curl itself: see lx_http. */
#define LX_HTTP_CURL (-2)

/* Asks `url` as curl would, but inside this program and over a connection that stays open for the next request to that server, which then needs no
 * new one: three trips to the server less. `headers` are lines `name: value`, and `secs` is the time for all of it. Ends soon after stop is set.
 * Returns 0 with the answer in `to` (empty before), or curl's exit code for what went wrong, or LX_HTTP_CURL: then run curl, for a request or a setting
 * that only curl knows, or to have it say what is wrong. */
int lx_http(const char *url, const char *method, const char *headers, const char *body, int secs, _Atomic int *stop, struct lx_answer *to);

/* Adds n bytes. Returns 0, or -1 when there is no memory. */
int lx_text_add(struct lx_text *t, const void *p, size_t n);
void lx_answer_free(struct lx_answer *a);

#endif
