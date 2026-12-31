/* Checks that exclusive output counts only when the device itself runs at the song's rate and format, not when miniaudio converts for it.
 * usage: clang -std=c17 -Iapp/playback/vendor -o /tmp/exclusive_check app/playback/test/exclusive_check.c -lm -lpthread -ldl && /tmp/exclusive_check */
#include "../native/playback.c"
#undef NDEBUG
#include <assert.h>

int main(void) {
    static ma_device d; /* asked for 96000 Hz, 24-bit */
    d.sampleRate = 96000;
    d.playback.format = ma_format_s24;
    d.playback.channels = 2;
    d.playback.internalSampleRate = 96000;
    d.playback.internalFormat = ma_format_s24;
    d.playback.internalChannels = 2;
    assert(bl_pb_runs_as_asked(&d, 96000, ma_format_s24));
    d.playback.internalSampleRate = 48000;
    assert(!bl_pb_runs_as_asked(&d, 96000, ma_format_s24));
    d.playback.internalSampleRate = 96000;
    d.playback.internalFormat = ma_format_s16;
    assert(!bl_pb_runs_as_asked(&d, 96000, ma_format_s24));
    d.playback.internalFormat = ma_format_s24;
    d.playback.internalChannels = 8;
    assert(!bl_pb_runs_as_asked(&d, 96000, ma_format_s24));
    puts("exclusive check: ok");
    return 0;
}
