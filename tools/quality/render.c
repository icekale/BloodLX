/*
 * Renders one file through a miniaudio engine at a chosen output rate, with no device, and writes the
 * stereo float32 it makes. This is the path `playback` uses for a song, resampling included.
 *
 *   clang -std=c17 -O2 tools/quality/render.c -o /tmp/bl-render -lm -lpthread -ldl
 *   /tmp/bl-render IN OUT.f32 RATE [lpf]
 *
 * With `lpf`, the resampler's low-pass filter is set to its maximum order (see miniaudio's docs).
 */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#include "../../app/playback/vendor/miniaudio.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s IN OUT.f32 RATE [lpf]\n", argv[0]);
        return 2;
    }
    ma_engine_config cfg = ma_engine_config_init();
    cfg.channels = 2;
    cfg.sampleRate = (ma_uint32)atoi(argv[3]);
    cfg.noDevice = MA_TRUE;
    if (argc > 4) {
        cfg.resourceManagerResampling = ma_resampler_config_init(ma_format_f32, 2, 0, 0, ma_resample_algorithm_linear);
        cfg.resourceManagerResampling.linear.lpfOrder = MA_MAX_FILTER_ORDER;
    }
    ma_engine engine;
    if (ma_engine_init(&cfg, &engine) != MA_SUCCESS) return 1;
    ma_sound sound;
    if (ma_sound_init_from_file(&engine, argv[1], MA_SOUND_FLAG_NO_SPATIALIZATION, NULL, NULL, &sound) != MA_SUCCESS) return 1;
    ma_sound_start(&sound);
    FILE *out = fopen(argv[2], "wb");
    if (out == NULL) return 1;
    enum { BLOCK = 512 };
    float buf[BLOCK * 2];
    ma_uint64 total = 0;
    while (!ma_sound_at_end(&sound)) {
        ma_uint64 got = 0;
        ma_engine_read_pcm_frames(&engine, buf, BLOCK, &got);
        fwrite(buf, sizeof(float), (size_t)(got * 2), out);
        total += got;
    }
    fclose(out);
    printf("%llu\n", (unsigned long long)total);
    ma_sound_uninit(&sound);
    ma_engine_uninit(&engine);
    return 0;
}
