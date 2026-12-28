/*
 * The native half of `playback`: miniaudio behind plain C functions that Blood calls.
 *
 * Handles are u64 values (pointers). Every function that can fail returns a miniaudio
 * result code: 0 is MA_SUCCESS, anything else is an error. Positions and lengths are in
 * milliseconds of the file, so the caller never needs to know the file's sample rate.
 */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#include "miniaudio.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The output is always stereo, interleaved float32. */
#define BL_PB_CHANNELS 2

typedef struct {
    ma_sound sound;
    uint32_t rate; /* the file's own sample rate */
} bl_pb_sound;

typedef struct {
    ma_decoder decoder;
} bl_pb_decoder;

static ma_engine *bl_pb_engine_of(uint64_t h) { return (ma_engine *)(uintptr_t)h; }
static bl_pb_sound *bl_pb_sound_of(uint64_t h) { return (bl_pb_sound *)(uintptr_t)h; }
static bl_pb_decoder *bl_pb_decoder_of(uint64_t h) { return (bl_pb_decoder *)(uintptr_t)h; }

/* A NUL-terminated copy of a path given as bytes, which miniaudio needs. */
static char *bl_pb_cpath(const uint8_t *path, size_t len) {
    char *p = (char *)malloc(len + 1);
    if (p == NULL) return NULL;
    memcpy(p, path, len);
    p[len] = '\0';
    return p;
}

/* ---- engine: the output ---------------------------------------------------- */

/* device = 1 opens the computer's sound output; device = 0 renders only when asked (`engine_read`). */
int32_t bl_pb_engine_open(uint32_t device, uint32_t rate, uint64_t *out) {
    ma_engine *e = (ma_engine *)malloc(sizeof *e);
    if (e == NULL) return MA_OUT_OF_MEMORY;
    ma_engine_config cfg = ma_engine_config_init();
    cfg.channels = BL_PB_CHANNELS;
    cfg.sampleRate = rate;
    cfg.noDevice = device ? MA_FALSE : MA_TRUE;
    ma_result r = ma_engine_init(&cfg, e);
    if (r != MA_SUCCESS) {
        free(e);
        return r;
    }
    *out = (uint64_t)(uintptr_t)e;
    return MA_SUCCESS;
}

void bl_pb_engine_close(uint64_t h) {
    ma_engine *e = bl_pb_engine_of(h);
    if (e == NULL) return;
    ma_engine_uninit(e);
    free(e);
}

int32_t bl_pb_engine_volume(uint64_t h, float v) {
    return ma_engine_set_volume(bl_pb_engine_of(h), v);
}

/* Renders into `out` (n floats, interleaved stereo) and reports the frames made in `got`. */
int32_t bl_pb_engine_read(uint64_t h, float *out, size_t n, uint64_t *got) {
    ma_uint64 frames = 0;
    ma_result r = ma_engine_read_pcm_frames(bl_pb_engine_of(h), out, n / BL_PB_CHANNELS, &frames);
    *got = (uint64_t)frames;
    return r == MA_AT_END ? MA_SUCCESS : r;
}

/* ---- sound: one song, streamed from its file ------------------------------ */

int32_t bl_pb_sound_open(uint64_t engine, const uint8_t *path, size_t path_len, uint64_t *out) {
    if (path_len == 0) return MA_INVALID_ARGS;
    char *p = bl_pb_cpath(path, path_len);
    if (p == NULL) return MA_OUT_OF_MEMORY;
    bl_pb_sound *s = (bl_pb_sound *)calloc(1, sizeof *s);
    if (s == NULL) {
        free(p);
        return MA_OUT_OF_MEMORY;
    }
    /* Streamed, so a long file is not held in memory; no 3D placement for a song. */
    ma_result r = ma_sound_init_from_file(bl_pb_engine_of(engine), p,
                                          MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,
                                          NULL, NULL, &s->sound);
    free(p);
    if (r != MA_SUCCESS) {
        free(s);
        return r;
    }
    ma_format format;
    ma_uint32 channels;
    ma_channel map[MA_MAX_CHANNELS];
    ma_sound_get_data_format(&s->sound, &format, &channels, &s->rate, map, MA_MAX_CHANNELS);
    *out = (uint64_t)(uintptr_t)s;
    return MA_SUCCESS;
}

void bl_pb_sound_close(uint64_t h) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    if (s == NULL) return;
    ma_sound_uninit(&s->sound);
    free(s);
}

int32_t bl_pb_sound_play(uint64_t h) { return ma_sound_start(&bl_pb_sound_of(h)->sound); }

int32_t bl_pb_sound_pause(uint64_t h) { return ma_sound_stop(&bl_pb_sound_of(h)->sound); }

int32_t bl_pb_sound_seek_ms(uint64_t h, uint64_t ms) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    if (s->rate == 0) return MA_INVALID_OPERATION;
    return ma_sound_seek_to_pcm_frame(&s->sound, ms * s->rate / 1000);
}

uint64_t bl_pb_sound_pos_ms(uint64_t h) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    ma_uint64 cursor = 0;
    if (s->rate == 0 || ma_sound_get_cursor_in_pcm_frames(&s->sound, &cursor) != MA_SUCCESS) return 0;
    return (uint64_t)cursor * 1000 / s->rate;
}

/* 0 when the length is not known, as for some streams. */
uint64_t bl_pb_sound_len_ms(uint64_t h) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    ma_uint64 length = 0;
    if (s->rate == 0 || ma_sound_get_length_in_pcm_frames(&s->sound, &length) != MA_SUCCESS) return 0;
    return (uint64_t)length * 1000 / s->rate;
}

int32_t bl_pb_sound_playing(uint64_t h) { return ma_sound_is_playing(&bl_pb_sound_of(h)->sound) ? 1 : 0; }

int32_t bl_pb_sound_at_end(uint64_t h) { return ma_sound_at_end(&bl_pb_sound_of(h)->sound) ? 1 : 0; }

int32_t bl_pb_sound_volume(uint64_t h, float v) {
    ma_sound_set_volume(&bl_pb_sound_of(h)->sound, v);
    return MA_SUCCESS;
}

/* ---- decoder: a file as float32, a block at a time ------------------------ */

int32_t bl_pb_dec_open(const uint8_t *path, size_t path_len, uint64_t *out) {
    if (path_len == 0) return MA_INVALID_ARGS;
    char *p = bl_pb_cpath(path, path_len);
    if (p == NULL) return MA_OUT_OF_MEMORY;
    bl_pb_decoder *d = (bl_pb_decoder *)calloc(1, sizeof *d);
    if (d == NULL) {
        free(p);
        return MA_OUT_OF_MEMORY;
    }
    /* Float output, and the file's own channels and rate. */
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_result r = ma_decoder_init_file(p, &cfg, &d->decoder);
    free(p);
    if (r != MA_SUCCESS) {
        free(d);
        return r;
    }
    *out = (uint64_t)(uintptr_t)d;
    return MA_SUCCESS;
}

void bl_pb_dec_close(uint64_t h) {
    bl_pb_decoder *d = bl_pb_decoder_of(h);
    if (d == NULL) return;
    ma_decoder_uninit(&d->decoder);
    free(d);
}

uint32_t bl_pb_dec_rate(uint64_t h) { return bl_pb_decoder_of(h)->decoder.outputSampleRate; }

uint32_t bl_pb_dec_channels(uint64_t h) { return bl_pb_decoder_of(h)->decoder.outputChannels; }

/* Frames in the file; 0 when it is not known. */
uint64_t bl_pb_dec_length(uint64_t h) {
    ma_uint64 length = 0;
    if (ma_decoder_get_length_in_pcm_frames(&bl_pb_decoder_of(h)->decoder, &length) != MA_SUCCESS) return 0;
    return (uint64_t)length;
}

/* Reads up to n floats' worth of frames into `out`; `got` is the frames made (0 at the end). */
int32_t bl_pb_dec_read(uint64_t h, float *out, size_t n, uint64_t *got) {
    bl_pb_decoder *d = bl_pb_decoder_of(h);
    ma_uint64 frames = 0;
    uint32_t channels = d->decoder.outputChannels;
    if (channels == 0) return MA_INVALID_OPERATION;
    ma_result r = ma_decoder_read_pcm_frames(&d->decoder, out, n / channels, &frames);
    *got = (uint64_t)frames;
    /* The end of the file is not an error: it comes back as zero frames. */
    return r == MA_AT_END ? MA_SUCCESS : r;
}

/* ---- files: what a song needs before it plays ----------------------------- */

/* The sample rate a file plays at, read from its header. */
int32_t bl_pb_file_rate(const uint8_t *path, size_t path_len, uint32_t *rate) {
    if (path_len == 0) return MA_INVALID_ARGS;
    char *p = bl_pb_cpath(path, path_len);
    if (p == NULL) return MA_OUT_OF_MEMORY;
    ma_decoder d;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_result r = ma_decoder_init_file(p, &cfg, &d);
    free(p);
    if (r != MA_SUCCESS) return r;
    *rate = d.outputSampleRate;
    ma_decoder_uninit(&d);
    return MA_SUCCESS;
}

/* ---- time ------------------------------------------------------------------ */

void bl_pb_sleep_ms(uint64_t ms) { ma_sleep((ma_uint32)ms); }
