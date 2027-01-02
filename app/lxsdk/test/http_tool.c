/* http_tool: sends the requests http_check.py gives it, one line of stdin each, through lx.request of the host, and prints each answer on a line.
 *   http_tool SCRIPT    SCRIPT is testdata/request.js; a line is a request to lx_resolve, with a number of ms before it after which it is stopped (0: never).
 *                       An answer has the ms it took before it, and for one that was stopped the ms since the stop. */
#define _GNU_SOURCE /* nanosleep */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#define nap() Sleep(1)
#else
#define nap() nanosleep(&(struct timespec){0, 1000000}, NULL)
#endif

#define JOB_RESOLVE 2 /* as in qjs_lx.c */
int32_t lx_job_start(int32_t op, const char *a, const char *b, int32_t line);
void lx_job_stop(int32_t line);
int32_t lx_sdk_poll(int32_t line);
const char *lx_sdk_take(int32_t line);

static long ms(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (long)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

int main(int argc, char **argv) {
    static char line[1 << 16];
    if (argc != 2) return 2;
    while (fgets(line, sizeof line, stdin)) {
        char *request;
        long stop = strtol(line, &request, 10), from = ms();
        if (lx_job_start(JOB_RESOLVE, argv[1], request, 0) != 0) return 1;
        while (!lx_sdk_poll(0)) {
            if (stop && ms() - from >= stop) {
                lx_job_stop(0);
                stop = 0;
                from = ms();
            }
            nap();
        }
        printf("%ld %s\n", ms() - from, lx_sdk_take(0));
        fflush(stdout);
    }
    return 0;
}
