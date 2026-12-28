/*
 * Decodes one file with miniaudio's own decoder (the same one `playback` uses) to raw float32,
 * interleaved, and prints "rate channels frames" on stdout.
 *
 *   clang -std=c17 -O2 tools/quality/dump.c -o /tmp/bl-dump -lm -lpthread -ldl
 *   /tmp/bl-dump IN.mp3 OUT.f32
 */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#include "../../app/playback/vendor/miniaudio.h"

#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s IN OUT.f32\n", argv[0]);
        return 2;
    }
    ma_decoder decoder;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    if (ma_decoder_init_file(argv[1], &cfg, &decoder) != MA_SUCCESS) {
        fprintf(stderr, "cannot decode %s\n", argv[1]);
        return 1;
    }
    FILE *out = fopen(argv[2], "wb");
    if (out == NULL) return 1;
    enum { BLOCK = 4096 };
    float buf[BLOCK * MA_MAX_CHANNELS];
    ma_uint64 total = 0;
    for (;;) {
        ma_uint64 got = 0;
        ma_decoder_read_pcm_frames(&decoder, buf, BLOCK, &got);
        if (got == 0) break;
        fwrite(buf, sizeof(float), (size_t)(got * decoder.outputChannels), out);
        total += got;
    }
    fclose(out);
    printf("%u %u %llu\n", decoder.outputSampleRate, decoder.outputChannels, (unsigned long long)total);
    ma_decoder_uninit(&decoder);
    return 0;
}
