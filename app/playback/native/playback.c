/*
 * The native half of `playback`: miniaudio behind plain C functions that Blood calls.
 *
 * Handles are u64 values (pointers). Every function that can fail returns a miniaudio result code: 0 is MA_SUCCESS.
 * The end of a file or a song is not an error; it is reported by `at_end`. Positions and lengths are milliseconds.
 *
 * A song is not streamed through miniaudio's own resampler. `bl_pb_source` decodes the file at its own rate and
 * resamples it to the engine's rate with a windowed sinc, so the engine never converts a rate, whatever the device
 * runs at. Nothing runs on a background thread: the audio thread asks for the next frames, and they are decoded then.
 */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#include "miniaudio.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BL_PB_CHANNELS 2
#define BL_PB_PI 3.14159265358979323846
/* Half the kernel's width in input frames: the sinc reaches 24 frames each side, 48 taps in all. */
#define BL_PB_TAPS 24
#define BL_PB_KERNEL (2 * BL_PB_TAPS)
/* Phases of the kernel table: a fraction between two input frames is blended from the two nearest phases. */
#define BL_PB_PHASES 256
/* Decoded input frames held at once. A read needs at most 2 * TAPS of them, so this leaves plenty of room. */
#define BL_PB_RING 4096
/* The cutoff sits a little below Nyquist, so the transition band fits in what is left. */
#define BL_PB_PASS 0.97

/* ---- the resampler --------------------------------------------------------- */

static double bl_pb_sinc(double x) {
    if (fabs(x) < 1e-12) return 1.0;
    double p = BL_PB_PI * x;
    return sin(p) / p;
}

/* The windowed-sinc weight of an input frame `d` frames from the output's place. `cut` is the cutoff in cycles per
 * input frame; the window is Blackman over +-TAPS. */
static double bl_pb_weight(double d, double cut) {
    if (fabs(d) >= BL_PB_TAPS) return 0.0;
    double t = d / BL_PB_TAPS;
    double w = 0.42 + 0.5 * cos(BL_PB_PI * t) + 0.08 * cos(2.0 * BL_PB_PI * t);
    return 2.0 * cut * bl_pb_sinc(2.0 * cut * d) * w;
}

typedef struct {
    ma_data_source_base base; /* must stay first: miniaudio hands this struct back to us */
    ma_decoder decoder;
    uint32_t in_rate;
    uint32_t out_rate;
    double step;        /* input frames per output frame */
    double cut;         /* cutoff, in cycles per input frame */
    uint64_t in_len;    /* input frames; 0 when unknown */
    uint64_t out_len;   /* output frames; 0 when unknown */
    uint64_t out_pos;   /* the next output frame */
    float *table;       /* kernel weights at BL_PB_PHASES + 1 phases, KERNEL taps each */
    float *buf;         /* decoded input, stereo interleaved; buf[0] is input frame buf_start */
    uint64_t buf_start;
    uint64_t buf_len;
    int eof;
} bl_pb_source;

/* Makes input frames [lo, hi] available, dropping those before lo, and reads on until hi is in or the file ends. */
static void bl_pb_fill(bl_pb_source *s, uint64_t lo, uint64_t hi) {
    if (lo > s->buf_start) {
        uint64_t drop = lo - s->buf_start;
        if (drop > s->buf_len) drop = s->buf_len;
        memmove(s->buf, s->buf + drop * BL_PB_CHANNELS, (size_t)((s->buf_len - drop) * BL_PB_CHANNELS) * sizeof(float));
        s->buf_start += drop;
        s->buf_len -= drop;
    }
    while (!s->eof && s->buf_start + s->buf_len <= hi && s->buf_len < BL_PB_RING) {
        ma_uint64 got = 0;
        ma_result r = ma_decoder_read_pcm_frames(&s->decoder, s->buf + s->buf_len * BL_PB_CHANNELS,
                                                 BL_PB_RING - s->buf_len, &got);
        s->buf_len += got;
        if (r != MA_SUCCESS || got == 0) s->eof = 1;
    }
}

static ma_result bl_pb_src_read(ma_data_source *ds, void *out, ma_uint64 count, ma_uint64 *read) {
    bl_pb_source *s = (bl_pb_source *)ds;
    float *o = (float *)out;
    uint64_t done = 0;
    while (done < count) {
        if (s->out_len != 0 && s->out_pos >= s->out_len) break;
        if (s->in_rate == s->out_rate) {
            /* The same rate: a straight copy, so the song is bit for bit the file. */
            uint64_t n = s->out_pos;
            bl_pb_fill(s, n, n);
            if (s->out_len == 0 && s->eof && n >= s->buf_start + s->buf_len) break;
            float l = 0.0f, r = 0.0f;
            if (n >= s->buf_start && n < s->buf_start + s->buf_len) {
                const float *f = s->buf + (n - s->buf_start) * BL_PB_CHANNELS;
                l = f[0];
                r = f[1];
            }
            o[done * 2] = l;
            o[done * 2 + 1] = r;
        } else {
            double x = (double)s->out_pos * s->step;
            int64_t i0 = (int64_t)floor(x);
            int64_t lo = i0 - BL_PB_TAPS + 1;
            int64_t hi = i0 + BL_PB_TAPS;
            bl_pb_fill(s, lo < 0 ? 0 : (uint64_t)lo, hi < 0 ? 0 : (uint64_t)hi);
            if (s->out_len == 0 && s->eof && i0 >= (int64_t)(s->buf_start + s->buf_len)) break;
            /* Pick the two nearest phases of the kernel and blend them by how far between they fall. */
            double f = x - (double)i0;
            double pos = f * BL_PB_PHASES;
            int p0 = (int)pos;
            if (p0 >= BL_PB_PHASES) p0 = BL_PB_PHASES - 1;
            double t = pos - p0;
            const float *a = s->table + (size_t)p0 * BL_PB_KERNEL;
            const float *b = a + BL_PB_KERNEL;
            double al = 0.0, ar = 0.0, norm = 0.0;
            for (int k = 0; k < BL_PB_KERNEL; k++) {
                double w = (1.0 - t) * a[k] + t * b[k];
                norm += w; /* over every tap, so the gain is 1 even at the ends of a song */
                int64_t i = lo + k;
                if (i < 0) continue;
                if (s->in_len != 0 && (uint64_t)i >= s->in_len) continue;
                if ((uint64_t)i < s->buf_start || (uint64_t)i >= s->buf_start + s->buf_len) continue;
                const float *fr = s->buf + ((uint64_t)i - s->buf_start) * BL_PB_CHANNELS;
                al += w * fr[0];
                ar += w * fr[1];
            }
            o[done * 2] = (float)(al / norm);
            o[done * 2 + 1] = (float)(ar / norm);
        }
        done++;
        s->out_pos++;
    }
    *read = done;
    return done == 0 ? MA_AT_END : MA_SUCCESS;
}

static ma_result bl_pb_src_seek(ma_data_source *ds, ma_uint64 frame) {
    bl_pb_source *s = (bl_pb_source *)ds;
    uint64_t first = 0;
    if (s->in_rate == s->out_rate) {
        first = frame;
    } else {
        double x = (double)frame * s->step;
        first = x > BL_PB_TAPS ? (uint64_t)floor(x) - BL_PB_TAPS : 0;
    }
    ma_result r = ma_decoder_seek_to_pcm_frame(&s->decoder, first);
    if (r != MA_SUCCESS) return r;
    s->out_pos = frame;
    s->buf_start = first;
    s->buf_len = 0;
    s->eof = 0;
    return MA_SUCCESS;
}

static ma_result bl_pb_src_format(ma_data_source *ds, ma_format *format, ma_uint32 *channels, ma_uint32 *rate,
                                  ma_channel *map, size_t map_cap) {
    bl_pb_source *s = (bl_pb_source *)ds;
    *format = ma_format_f32;
    *channels = BL_PB_CHANNELS;
    *rate = s->out_rate;
    if (map != NULL && map_cap >= 2) {
        map[0] = MA_CHANNEL_FRONT_LEFT;
        map[1] = MA_CHANNEL_FRONT_RIGHT;
    }
    return MA_SUCCESS;
}

static ma_result bl_pb_src_cursor(ma_data_source *ds, ma_uint64 *cursor) {
    *cursor = ((bl_pb_source *)ds)->out_pos;
    return MA_SUCCESS;
}

static ma_result bl_pb_src_length(ma_data_source *ds, ma_uint64 *length) {
    bl_pb_source *s = (bl_pb_source *)ds;
    *length = s->out_len;
    return s->out_len == 0 ? MA_NOT_IMPLEMENTED : MA_SUCCESS;
}

static ma_data_source_vtable bl_pb_source_vtable = {
    bl_pb_src_read, bl_pb_src_seek, bl_pb_src_format, bl_pb_src_cursor, bl_pb_src_length, NULL, 0,
};

/* Opens `path` as a source at `out_rate`. Only the first frames are read now; the rest is decoded as it is asked for. */
static ma_result bl_pb_source_open(bl_pb_source *s, const char *path, uint32_t out_rate) {
    memset(s, 0, sizeof *s);
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, BL_PB_CHANNELS, 0);
    ma_result r = ma_decoder_init_file(path, &cfg, &s->decoder);
    if (r != MA_SUCCESS) return r;
    ma_data_source_config base = ma_data_source_config_init();
    base.vtable = &bl_pb_source_vtable;
    r = ma_data_source_init(&base, &s->base);
    if (r != MA_SUCCESS) {
        ma_decoder_uninit(&s->decoder);
        return r;
    }
    s->in_rate = s->decoder.outputSampleRate;
    s->out_rate = out_rate;
    s->step = (double)s->in_rate / (double)out_rate;
    /* Up-sampling keeps the input's own band; down-sampling must cut to the output's band or it aliases. */
    s->cut = 0.5 * BL_PB_PASS * (out_rate < s->in_rate ? (double)out_rate / (double)s->in_rate : 1.0);
    ma_uint64 len = 0;
    if (ma_decoder_get_length_in_pcm_frames(&s->decoder, &len) == MA_SUCCESS) s->in_len = len;
    if (s->in_len != 0) s->out_len = (s->in_len * out_rate + s->in_rate / 2) / s->in_rate;

    s->table = (float *)malloc(sizeof(float) * (BL_PB_PHASES + 1) * BL_PB_KERNEL);
    s->buf = (float *)malloc(sizeof(float) * BL_PB_RING * BL_PB_CHANNELS);
    if (s->table == NULL || s->buf == NULL) {
        free(s->table);
        free(s->buf);
        ma_data_source_uninit(&s->base);
        ma_decoder_uninit(&s->decoder);
        return MA_OUT_OF_MEMORY;
    }
    for (int p = 0; p <= BL_PB_PHASES; p++) {
        double f = (double)p / BL_PB_PHASES;
        for (int k = 0; k < BL_PB_KERNEL; k++) {
            s->table[(size_t)p * BL_PB_KERNEL + k] = (float)bl_pb_weight((k - BL_PB_TAPS + 1) - f, s->cut);
        }
    }
    return MA_SUCCESS;
}

static void bl_pb_source_close(bl_pb_source *s) {
    ma_data_source_uninit(&s->base);
    ma_decoder_uninit(&s->decoder);
    free(s->table);
    free(s->buf);
}

/* ---- handles -------------------------------------------------------------- */

typedef struct {
    ma_sound sound;
    bl_pb_source source;
    uint32_t rate; /* the engine's rate: every position in milliseconds is measured at it */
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

/* device = 1 opens the computer's sound output, at `rate` or at the device's own rate when rate = 0.
 * device = 0 renders only when asked (`engine_read`), and needs a rate. */
int32_t bl_pb_engine_open(uint32_t device, uint32_t rate, uint64_t *out) {
    if (!device && rate == 0) return MA_INVALID_ARGS;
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

uint32_t bl_pb_engine_rate(uint64_t h) { return ma_engine_get_sample_rate(bl_pb_engine_of(h)); }

int32_t bl_pb_engine_volume(uint64_t h, float v) { return ma_engine_set_volume(bl_pb_engine_of(h), v); }

/* Renders into `out` (n floats, interleaved stereo) and reports the frames made in `got`. */
int32_t bl_pb_engine_read(uint64_t h, float *out, size_t n, uint64_t *got) {
    ma_uint64 frames = 0;
    ma_result r = ma_engine_read_pcm_frames(bl_pb_engine_of(h), out, n / BL_PB_CHANNELS, &frames);
    *got = (uint64_t)frames;
    return r == MA_AT_END ? MA_SUCCESS : r;
}

/* ---- sound: one song, resampled as it is read ------------------------------ */

int32_t bl_pb_sound_open(uint64_t engine, const uint8_t *path, size_t path_len, uint64_t *out) {
    if (path_len == 0) return MA_INVALID_ARGS;
    ma_engine *e = bl_pb_engine_of(engine);
    char *p = bl_pb_cpath(path, path_len);
    if (p == NULL) return MA_OUT_OF_MEMORY;
    bl_pb_sound *s = (bl_pb_sound *)calloc(1, sizeof *s);
    if (s == NULL) {
        free(p);
        return MA_OUT_OF_MEMORY;
    }
    uint32_t rate = ma_engine_get_sample_rate(e);
    ma_result r = bl_pb_source_open(&s->source, p, rate);
    free(p);
    if (r != MA_SUCCESS) {
        free(s);
        return r;
    }
    /* No 3D placement for a song, and no pitch stage: at pitch 1 its linear interpolator only adds a frame of delay.
     * The source already runs at the engine's rate, so the engine adds no conversion. */
    r = ma_sound_init_from_data_source(e, &s->source, MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH, NULL, &s->sound);
    if (r != MA_SUCCESS) {
        bl_pb_source_close(&s->source);
        free(s);
        return r;
    }
    s->rate = rate;
    *out = (uint64_t)(uintptr_t)s;
    return MA_SUCCESS;
}

void bl_pb_sound_close(uint64_t h) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    if (s == NULL) return;
    ma_sound_uninit(&s->sound);
    bl_pb_source_close(&s->source);
    free(s);
}

int32_t bl_pb_sound_play(uint64_t h) { return ma_sound_start(&bl_pb_sound_of(h)->sound); }

int32_t bl_pb_sound_pause(uint64_t h) { return ma_sound_stop(&bl_pb_sound_of(h)->sound); }

int32_t bl_pb_sound_seek_ms(uint64_t h, uint64_t ms) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    return ma_sound_seek_to_pcm_frame(&s->sound, ms * s->rate / 1000);
}

uint64_t bl_pb_sound_pos_ms(uint64_t h) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    ma_uint64 cursor = 0;
    if (ma_sound_get_cursor_in_pcm_frames(&s->sound, &cursor) != MA_SUCCESS) return 0;
    return (uint64_t)cursor * 1000 / s->rate;
}

/* 0 when the length is not known. */
uint64_t bl_pb_sound_len_ms(uint64_t h) {
    bl_pb_sound *s = bl_pb_sound_of(h);
    ma_uint64 length = 0;
    if (ma_sound_get_length_in_pcm_frames(&s->sound, &length) != MA_SUCCESS) return 0;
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
    /* Float output, stereo, and the file's own rate. */
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, BL_PB_CHANNELS, 0);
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
    return r == MA_AT_END ? MA_SUCCESS : r;
}

/* ---- time ------------------------------------------------------------------ */

void bl_pb_sleep_ms(uint64_t ms) { ma_sleep((ma_uint32)ms); }
