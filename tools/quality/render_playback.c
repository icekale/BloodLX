/*
 * Renders one file through the same C code `playback` uses (the song source and the engine), offline, at a chosen
 * rate, and writes the stereo float32 it makes:
 *
 *   clang -std=c17 -O2 -I app/playback/vendor tools/quality/render_playback.c -o /tmp/bl-render-pb -lm -lpthread -ldl
 *   /tmp/bl-render-pb IN OUT.f32 RATE
 */
#include "../../app/playback/native/playback.c"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr, "usage: %s IN OUT.f32 RATE\n", argv[0]);
        return 2;
    }
    uint64_t engine = 0;
    uint32_t flags = 0;
    if (bl_pb_engine_open(0, (uint32_t)atoi(argv[3]), 0, NULL, 0, &engine, &flags) != MA_SUCCESS) return 1;
    uint64_t sound = 0;
    if (bl_pb_sound_open(engine, (const uint8_t *)argv[1], strlen(argv[1]), 0, &sound) != MA_SUCCESS) return 1;
    FILE *out = fopen(argv[2], "wb");
    if (out == NULL) return 1;
    bl_pb_sound_play(sound, 0);
    float buf[512 * 2];
    uint64_t total = 0, rounds = 0;
    while (!bl_pb_sound_at_end(sound) && rounds < 1000000) {
        uint64_t got = 0;
        bl_pb_engine_read(engine, buf, 512 * 2, &got);
        fwrite(buf, sizeof(float), (size_t)(got * 2), out);
        total += got;
        rounds++;
    }
    fclose(out);
    printf("%llu\n", (unsigned long long)total);
    bl_pb_sound_close(sound);
    bl_pb_engine_close(engine);
    return 0;
}
