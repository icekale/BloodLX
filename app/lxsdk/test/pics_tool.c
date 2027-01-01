/* pics_tool: drives the picture job of qjs_lx.c, for pics_check.sh.
 *   pics_tool get DIR [URL NAME]...    downloads one batch into DIR and waits for it
 *   pics_tool stop DIR [URL NAME]...   stops the batch after 300 ms, and prints how long the stop and then the end of the batch took
 *   pics_tool beside DIR SLOW FAST N   N times: a batch of SLOW beside a request of the SDK's job for FAST, and prints how long the
 *                                      slowest of those requests took */
#define _GNU_SOURCE /* usleep */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#define nap() Sleep(1)
#else
#include <unistd.h>
#define nap() usleep(1000)
#endif

int32_t lx_pics_start(const char *dir, const uint8_t *list, size_t len);
int32_t lx_pics_poll(void);
void lx_pics_stop(void);
int32_t lx_job_start(int32_t op, const char *a, const char *b, int32_t line);
int32_t lx_sdk_poll(int32_t line);
const char *lx_sdk_take(int32_t line);
int lx_remove(const char *path);

static long ms(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (long)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* The arguments as the list lx_pics_start takes: each with its NUL. */
static int start(const char *dir, char **args, int n) {
    size_t len = 0;
    for (int i = 0; i < n; i++) len += strlen(args[i]) + 1;
    uint8_t *list = malloc(len + 1);
    size_t at = 0;
    for (int i = 0; i < n; i++) {
        memcpy(list + at, args[i], strlen(args[i]) + 1);
        at += strlen(args[i]) + 1;
    }
    int rc = lx_pics_start(dir, list, len);
    free(list);
    return rc;
}

int main(int argc, char **argv) {
    if (argc >= 3 && strcmp(argv[1], "get") == 0) {
        if (start(argv[2], argv + 3, argc - 3) != 0) return 1;
        while (lx_pics_poll()) nap();
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "stop") == 0) {
        if (start(argv[2], argv + 3, argc - 3) != 0) return 1;
        long t0 = ms();
        while (ms() - t0 < 300) nap();
        long t1 = ms();
        lx_pics_stop();
        long t2 = ms();
        while (lx_pics_poll()) nap();
        printf("%ld %ld\n", t2 - t1, ms() - t2);
        return 0;
    }
    if (argc == 6 && strcmp(argv[1], "beside") == 0) {
        long slowest = 0;
        for (int i = 0; i < atoi(argv[5]); i++) {
            char *pair[] = {argv[3], "slow"};
            long t0 = ms();
            if (lx_job_start(3, argv[4], NULL, 0) != 0 || start(argv[2], pair, 2) != 0) return 1;
            while (!lx_sdk_poll(0)) nap();
            if (ms() - t0 > slowest) slowest = ms() - t0;
            /* {"ok":true,"value":"PATH"} */
            char path[512] = "";
            if (sscanf(lx_sdk_take(0), "{\"ok\":true,\"value\":\"%511[^\"]", path) != 1) return 1;
            lx_remove(path);
            lx_pics_stop();
            while (lx_pics_poll()) nap();
        }
        printf("%ld\n", slowest);
        return 0;
    }
    fprintf(stderr, "usage: pics_tool get|stop DIR [URL NAME]... | beside DIR SLOW FAST N\n");
    return 2;
}
