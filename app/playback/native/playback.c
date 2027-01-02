/*
 * The native half of `playback`: miniaudio behind plain C functions that Blood calls.
 *
 * Handles are u64 values (pointers). Every function that can fail returns a miniaudio result code: 0 is MA_SUCCESS.
 * The end of a file or a song is not an error; it is reported by `at_end`. Positions and lengths are milliseconds.
 *
 * A song is not streamed through miniaudio's own resampler. `bl_pb_source` decodes the file at its own rate and
 * resamples it to the engine's rate with a windowed sinc, so the engine never converts a rate, whatever the device
 * runs at. On a sound output a thread of each song does that about a second ahead, and the audio thread only takes what is
 * ready: a slow disk, or a long way to seek in an MP3, never holds it up. An engine without a device decodes as it is read.
 */
#define _DEFAULT_SOURCE /* pread, which plain C17 hides */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
/* Nor are its tone generators and its resource manager used here; the program is smaller without them. */
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
/* On a computer without a sound output miniaudio would take its Null device, and the songs would play into nothing without a word. */
#define MA_NO_NULL
#include "miniaudio.h"

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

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
/* Frames decoded ahead at a time, at most: between two times a seek or the end is looked for. */
#define BL_PB_STEP 4096
#define BL_PB_NOWHERE UINT64_MAX

/* A song that is still being downloaded plays on while this many bytes past the place the decoder reads at have come: more than one pass of any
 * decoder takes, as MP3 reads 64 KB at a time. */
#define BL_PB_AHEAD (128 * 1024)
/* Once it has run dry it waits for this many, so that a slow line does not stop it again at once. */
#define BL_PB_REFILL (512 * 1024)

/* ---- a file that is still being downloaded, or decoded ---------------------- */

/* The decoder is told nothing of how far the file has come: it would take the end of what is there for the end of the song. */
typedef struct {
    uint8_t *mem; /* the file, when it is one in memory (the WAV that Blood decodes an AAC song to, while it plays); else NULL */
    _Atomic uint64_t come; /* the bytes that are in `mem` */
#ifdef _WIN32
    HANDLE file;
#else
    int file;
#endif
    uint64_t whole; /* the bytes the file will have; 0 when the song is no such file */
    uint64_t here;  /* the bytes it had when last looked at */
    uint64_t pos;   /* where the decoder reads next */
    int dry;        /* a read asked for bytes that have not come */
} bl_pb_growing;

/* Opened so that the file may be written to, renamed and deleted meanwhile, which Windows else forbids. */
static ma_result bl_pb_growing_open(bl_pb_growing *g, const char *path, uint64_t whole) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *w = (wchar_t *)malloc((size_t)(n + 1) * sizeof(wchar_t));
    if (w == NULL) return MA_OUT_OF_MEMORY;
    w[0] = 0;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n);
    g->file = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (g->file == INVALID_HANDLE_VALUE) return MA_DOES_NOT_EXIST;
#else
    g->file = open(path, O_RDONLY | O_CLOEXEC);
    if (g->file < 0) return MA_DOES_NOT_EXIST;
#endif
    g->whole = whole;
    return MA_SUCCESS;
}

static void bl_pb_growing_close(bl_pb_growing *g) {
    if (g->whole == 0) return;
    if (g->mem != NULL) {
        free(g->mem);
        return;
    }
#ifdef _WIN32
    CloseHandle(g->file);
#else
    close(g->file);
#endif
}

/* Whether the first `upto` bytes have come, or the file is whole. */
static int bl_pb_growing_has(bl_pb_growing *g, uint64_t upto) {
    if (g->mem != NULL) {
        g->here = atomic_load(&g->come);
    } else if (g->here < g->whole && g->here < upto) {
#ifdef _WIN32
        LARGE_INTEGER size;
        if (GetFileSizeEx(g->file, &size)) g->here = (uint64_t)size.QuadPart;
#else
        struct stat st;
        if (fstat(g->file, &st) == 0) g->here = (uint64_t)st.st_size;
#endif
    }
    return g->here >= g->whole || g->here >= upto;
}

/* Reads the next `n` bytes, or as many as are there, and returns how many. */
static size_t bl_pb_growing_get(bl_pb_growing *g, void *out, size_t n) {
    size_t done = 0;
    if (g->mem != NULL) {
        uint64_t come = atomic_load(&g->come);
        if (g->pos >= come) return 0;
        done = come - g->pos < n ? (size_t)(come - g->pos) : n;
        memcpy(out, g->mem + g->pos, done);
        g->pos += done;
        return done;
    }
    while (done < n) {
#ifdef _WIN32
        OVERLAPPED at;
        memset(&at, 0, sizeof at);
        at.Offset = (DWORD)g->pos;
        at.OffsetHigh = (DWORD)(g->pos >> 32);
        DWORD got = 0;
        if (!ReadFile(g->file, (char *)out + done, (DWORD)(n - done), &got, &at) || got == 0) break;
#else
        ssize_t got = pread(g->file, (char *)out + done, n - done, (off_t)g->pos);
        if (got <= 0) break;
#endif
        done += (size_t)got;
        g->pos += (uint64_t)got;
    }
    return done;
}

static ma_result bl_pb_growing_read(ma_decoder *d, void *out, size_t n, size_t *read) {
    bl_pb_growing *g = (bl_pb_growing *)d->pUserData;
    size_t done = bl_pb_growing_get(g, out, n);
    if (done < n && !bl_pb_growing_has(g, g->pos + (n - done))) g->dry = 1;
    *read = done;
    return done == 0 && n > 0 ? MA_AT_END : MA_SUCCESS;
}

static ma_result bl_pb_growing_seek(ma_decoder *d, ma_int64 offset, ma_seek_origin origin) {
    bl_pb_growing *g = (bl_pb_growing *)d->pUserData;
    ma_int64 from = origin == ma_seek_origin_start ? 0 : (ma_int64)(origin == ma_seek_origin_end ? g->whole : g->pos);
    if (from + offset < 0) return MA_BAD_SEEK;
    g->pos = (uint64_t)(from + offset);
    return MA_SUCCESS;
}

/* Whether such a song goes on: yes; its decoder needs bytes that have not come, while there is sound ahead of them; that has run out as well. */
enum { BL_PB_GOES, BL_PB_SHORT, BL_PB_STILL };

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

/* Whether the audio thread is through with a song: it stands at its end, and may be moved back; or the next one plays, and it is not touched again. */
enum { BL_PB_ENDED = 1, BL_PB_LEFT };

/* A song, as the handles of sounds point to it. */
typedef struct {
    ma_decoder decoder;
    bl_pb_growing grow; /* the file, when it is still being downloaded or decoded; the next four belong to such a song */
    _Atomic int need;       /* BL_PB_GOES and so on: the decoding half says SHORT and GOES, the audio thread STILL */
    int moved;          /* the song was moved to out_pos and the decoder is not there yet: it goes once `moved_at` bytes are there */
    uint64_t moved_at;
    uint64_t guess_len; /* output frames the song has going by its first frame, for an MP3 that does not say; 0 when out_len is known */
    uint32_t in_rate;
    uint32_t out_rate;
    double step;        /* input frames per output frame */
    double cut;         /* cutoff, in cycles per input frame */
    uint64_t in_len;    /* input frames; 0 when unknown */
    uint64_t out_len;   /* output frames; 0 when unknown */
    uint64_t out_pos;   /* the next output frame to decode */
    float *table;       /* kernel weights at BL_PB_PHASES + 1 phases, KERNEL taps each */
    float *buf;         /* decoded input, stereo interleaved; buf[0] is input frame buf_start */
    uint64_t buf_start;
    uint64_t buf_len;
    int eof;
    /* The frames that are ready, `cap` of them at most, at the engine's rate. Both counts only grow: what lies between them is in the ring. The
     * fields above belong to the half that decodes, the thread when there is one. */
    float *ring;
    uint64_t cap;
    _Atomic uint64_t put;
    _Atomic uint64_t took;  /* the audio thread's */
    _Atomic uint64_t at;    /* the song's place as it is heard: the next frame the audio thread takes, or the one it was moved to */
    _Atomic int ended;      /* the song's last frame is in the ring */
    /* A seek: any thread leaves the frame in `seek_to`. The audio thread hands it on in `go_to` and counts `asked` up; the other half follows, says
     * where the frames of the new place begin in the ring and in the song, and sets `done` to the same count; then the audio thread goes on from
     * there. It takes nothing meanwhile. */
    _Atomic uint64_t seek_to; /* BL_PB_NOWHERE for none */
    _Atomic uint64_t go_to;
    _Atomic uint32_t asked;
    _Atomic uint32_t done;
    uint32_t met;       /* the count the audio thread has gone on at */
    uint64_t skip;
    uint64_t skip_at;
    /* The song's own volume, which goes with it and not with the deck, so that one song can follow another at a volume of its own. What is asked for
     * is left for the audio thread: a float in the high 32 bits, and below them the frames the way there takes. */
    _Atomic uint64_t volume;
    uint64_t volume_met;    /* the one followed now; this and the rest belong to the audio thread */
    double gain;
    double gain_to;
    uint32_t gain_left;     /* frames of the way still to go */
    int threaded;
    ma_thread thread;
    ma_event wake;
    _Atomic int quit;
    _Atomic int over;   /* 0 until its last frame was taken, then BL_PB_ENDED or BL_PB_LEFT */
    struct bl_pb_deck *deck;
} bl_pb_source;

/* What miniaudio's sound plays: one song, and in the same block on into the next one when that is there. Each song has a deck of its own until it is
 * to follow another, and then that one's. */
typedef struct bl_pb_deck {
    ma_data_source_base base; /* must stay first: miniaudio hands this struct back to us */
    ma_sound sound;
    int open;           /* miniaudio has it */
    int users;          /* how many songs hold it */
    uint32_t rate;
    _Atomic(bl_pb_source *) song; /* the audio thread's to change */
    _Atomic(bl_pb_source *) next; /* whoever exchanges it for NULL has it: the audio thread to play it, or the other to take it back */
    /* The level, on top of the volume: 1 while it plays, 0 while it is paused, and on its way there for as long as play or pause asked.
     * They leave an order for the audio thread: bit 32 is the level to go to, the low 32 bits are the frames the way from one end to the other
     * takes, and the bits above count the orders. */
    _Atomic uint64_t order;
    uint64_t taken;     /* the order followed now; this and the rest belong to the audio thread */
    double level;
    double from;        /* the level that order found */
    uint32_t fade_at;
    uint32_t fade_len;
} bl_pb_deck;

/* Moves the decoder to the input frames that output frame `frame` is made from. */
static ma_result bl_pb_src_go(bl_pb_source *s, uint64_t frame) {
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

/* Has the song go on at out_pos once the first `bytes` of the file are there. */
static void bl_pb_src_later(bl_pb_source *s, uint64_t bytes) {
    s->moved = 1;
    s->moved_at = bytes;
    s->buf_start = 0;
    s->buf_len = 0;
    s->eof = 0;
}

/* Whether the decoder may read on, which it always may in a file that is whole. */
static int bl_pb_src_ready(bl_pb_source *s) {
    if (s->grow.whole == 0) return 1;
    uint64_t upto = s->moved ? s->moved_at : s->grow.pos + (atomic_load(&s->need) == BL_PB_STILL ? BL_PB_REFILL : BL_PB_AHEAD);
    if (bl_pb_growing_has(&s->grow, upto)) {
        if (!s->moved) {
            atomic_store(&s->need, BL_PB_GOES);
            return 1;
        }
        s->moved = 0;
        /* To the start first: an MP3 decoder that has met an end reads on only from there. */
        ma_result r = ma_decoder_seek_to_pcm_frame(&s->decoder, 0);
        if (r == MA_SUCCESS) r = bl_pb_src_go(s, s->out_pos);
        if (!s->grow.dry) {
            atomic_store(&s->need, BL_PB_GOES);
            if (r != MA_SUCCESS) s->eof = 1;
            return 1;
        }
        s->grow.dry = 0;
        bl_pb_src_later(s, s->grow.whole);
    }
    int goes = BL_PB_GOES;
    atomic_compare_exchange_strong(&s->need, &goes, BL_PB_SHORT);
    return 0;
}

/* Makes input frames [lo, hi] available: reads on until hi is in or the file ends, which drops those before lo. 0 when the song has to wait for them. */
static int bl_pb_fill(bl_pb_source *s, uint64_t lo, uint64_t hi) {
    /* It is called for every output frame, and the move below is slow on Windows: done each time, it took a tenth of a core while a song played. */
    if (s->eof || s->buf_start + s->buf_len > hi) return 1;
    if (lo > s->buf_start) {
        uint64_t drop = lo - s->buf_start;
        if (drop > s->buf_len) drop = s->buf_len;
        memmove(s->buf, s->buf + drop * BL_PB_CHANNELS, (size_t)((s->buf_len - drop) * BL_PB_CHANNELS) * sizeof(float));
        s->buf_start += drop;
        s->buf_len -= drop;
    }
    while (!s->eof && s->buf_start + s->buf_len <= hi && s->buf_len < BL_PB_RING) {
        if (!bl_pb_src_ready(s)) return 0;
        ma_uint64 got = 0;
        ma_result r = ma_decoder_read_pcm_frames(&s->decoder, s->buf + s->buf_len * BL_PB_CHANNELS,
                                                 BL_PB_RING - s->buf_len, &got);
        if (s->grow.dry) {
            /* It took the end of what is there for the song's: again, from here, in the whole file. */
            s->grow.dry = 0;
            bl_pb_src_later(s, s->grow.whole);
            continue;
        }
        /* A file of floats can hold any: one that is no number would stay in the equalizer for good, and silence every song after this one. */
        for (float *v = s->buf + s->buf_len * BL_PB_CHANNELS, *end = v + got * BL_PB_CHANNELS; v < end; v++) if (!(fabsf(*v) < 1e6f)) *v = 0.0f;
        s->buf_len += got;
        if (r != MA_SUCCESS || got == 0) s->eof = 1;
    }
    return 1;
}

/* Decodes the song's next frames as the file has them, and returns how many. Fewer than `count` at its end, or with `there` 0 where its file ends by now. */
static uint64_t bl_pb_src_frames(bl_pb_source *s, float *o, uint64_t count, int *there) {
    uint64_t done = 0;
    *there = 1;
    while (done < count) {
        if (s->out_len != 0 && s->out_pos >= s->out_len) break;
        if (s->in_rate == s->out_rate) {
            /* The same rate: a straight copy, so the song is bit for bit the file. */
            uint64_t n = s->out_pos;
            *there = bl_pb_fill(s, n, n);
            if (!*there) break;
            if (s->eof && n >= s->buf_start + s->buf_len) break;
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
            *there = bl_pb_fill(s, lo < 0 ? 0 : (uint64_t)lo, hi < 0 ? 0 : (uint64_t)hi);
            if (!*there) break;
            if (s->eof && i0 >= (int64_t)(s->buf_start + s->buf_len)) break;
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
    return done;
}

/* Moves the decoder to output frame `frame`. */
static ma_result bl_pb_src_move(bl_pb_source *s, uint64_t frame) {
    if (s->grow.whole == 0) return bl_pb_src_go(s, frame);
    /* About where the frame is in the file: when the decoder needs bytes further on, the song waits for the whole file. */
    uint64_t len = s->out_len != 0 ? s->out_len : s->guess_len;
    s->out_pos = frame;
    bl_pb_src_later(s, frame < len ? (uint64_t)((double)s->grow.whole * frame / len) + BL_PB_REFILL : s->grow.whole);
    return MA_SUCCESS;
}

/* ---- decoding ahead --------------------------------------------------------- */

/* One step of it: follows a seek, or puts the next frames into the ring. 0 when there is nothing to do by now: the ring is full, the song has
 * ended, or its bytes have not come. */
static int bl_pb_src_step(bl_pb_source *s) {
    uint32_t asked = atomic_load(&s->asked);
    uint64_t put = atomic_load(&s->put), took = atomic_load(&s->took);
    if (asked != atomic_load(&s->done)) {
        int went = bl_pb_src_move(s, atomic_load(&s->go_to)) == MA_SUCCESS;
        if (went) atomic_store(&s->ended, 0);
        /* A place the decoder refuses leaves the song where it is, with what is in the ring. */
        s->skip = went ? put : took;
        s->skip_at = s->out_pos - (put - s->skip);
        atomic_store(&s->done, asked);
        return 1;
    }
    uint64_t at = put % s->cap, n = s->cap - (put - took);
    if (n > s->cap - at) n = s->cap - at;
    if (n > BL_PB_STEP) n = BL_PB_STEP;
    if (n == 0 || atomic_load(&s->ended)) return 0;
    int there;
    uint64_t got = bl_pb_src_frames(s, s->ring + at * BL_PB_CHANNELS, n, &there);
    atomic_store(&s->put, put + got);
    if (there && got < n) atomic_store(&s->ended, 1);
    return there || got > 0;
}

static ma_thread_result MA_THREADCALL bl_pb_src_thread(void *p) {
    bl_pb_source *s = (bl_pb_source *)p;
    while (!atomic_load(&s->quit)) {
        if (!bl_pb_src_step(s)) ma_event_wait(&s->wake);
    }
    return (ma_thread_result)0;
}

/* Has a thread do the decoding. Where none is to be had the audio thread does it, as in an engine without a device. */
static void bl_pb_source_start(bl_pb_source *s) {
    if (ma_event_init(&s->wake) != MA_SUCCESS) return;
    s->threaded = 1;
    if (ma_thread_create(&s->thread, ma_thread_priority_normal, 0, bl_pb_src_thread, s, NULL) != MA_SUCCESS) {
        s->threaded = 0;
        ma_event_uninit(&s->wake);
    }
}

/* Hands a seek on to the decoding half, and goes on from its place once the decoder is there. 0 while it is not. */
static int bl_pb_src_met(bl_pb_source *s) {
    uint64_t to = atomic_load(&s->seek_to);
    if (to != BL_PB_NOWHERE) {
        atomic_store(&s->over, 0);
        atomic_store(&s->at, to);
        atomic_store(&s->go_to, to);
        atomic_fetch_add(&s->asked, 1u);
        if (s->threaded) ma_event_signal(&s->wake);
        atomic_compare_exchange_strong(&s->seek_to, &to, BL_PB_NOWHERE); /* unless another has come */
    }
    uint32_t done = atomic_load(&s->done);
    if (done != atomic_load(&s->asked)) return 0;
    if (done != s->met) {
        s->met = done;
        atomic_store(&s->took, s->skip);
        atomic_store(&s->at, s->skip_at);
        if (s->threaded) ma_event_signal(&s->wake); /* the ring was full of the old place, perhaps */
    }
    return 1;
}

/* Takes the song's next frames, with silence for those that are not ready. Fewer than `count` only at its end. */
static uint64_t bl_pb_src_take(bl_pb_source *s, float *o, uint64_t count) {
    uint64_t done = 0;
    while (done < count) {
        int ended = 0;
        uint64_t took = 0, n = 0;
        if (bl_pb_src_met(s)) {
            ended = atomic_load(&s->ended); /* before `put`, which counts no further then */
            took = atomic_load(&s->took);
            n = atomic_load(&s->put) - took;
        }
        if (n == 0) {
            if (ended) return done;
            if (!s->threaded && bl_pb_src_step(s)) continue;
            break;
        }
        uint64_t at = took % s->cap;
        if (n > s->cap - at) n = s->cap - at;
        if (n > count - done) n = count - done;
        memcpy(o + done * BL_PB_CHANNELS, s->ring + at * BL_PB_CHANNELS, (size_t)n * BL_PB_CHANNELS * sizeof(float));
        atomic_store(&s->took, took + n);
        atomic_fetch_add(&s->at, n);
        done += n;
    }
    if (done < count) {
        int missing = BL_PB_SHORT;
        atomic_compare_exchange_strong(&s->need, &missing, BL_PB_STILL);
        memset(o + done * BL_PB_CHANNELS, 0, (size_t)(count - done) * BL_PB_CHANNELS * sizeof(float));
    }
    if (s->threaded && atomic_load(&s->put) - atomic_load(&s->took) <= s->cap / 2) ma_event_signal(&s->wake);
    return count;
}

static void bl_pb_src_ask(bl_pb_source *s, float v, uint32_t frames) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    atomic_store(&s->volume, (uint64_t)bits << 32 | frames);
}

/* Brings the next `count` frames of the song to its own volume. */
static void bl_pb_src_level(bl_pb_source *s, float *o, uint64_t count) {
    uint64_t asked = atomic_load(&s->volume);
    if (asked != s->volume_met) {
        uint32_t bits = (uint32_t)(asked >> 32);
        float to;
        memcpy(&to, &bits, sizeof to);
        s->volume_met = asked;
        s->gain_to = to;
        s->gain_left = (uint32_t)asked;
    }
    for (uint64_t k = 0; k < count; k++) {
        if (s->gain_left == 0) {
            s->gain = s->gain_to;
            if (s->gain == 1.0) return;
        }
        o[2 * k] *= (float)s->gain;
        o[2 * k + 1] *= (float)s->gain;
        if (s->gain_left > 0) s->gain += (s->gain_to - s->gain) / s->gain_left--;
    }
}

/* ---- the deck --------------------------------------------------------------- */

/* Takes the next frames of the song, and with `on` those of the next one from the frame after its last. Fewer than `count` when there is none. */
static uint64_t bl_pb_deck_take(bl_pb_deck *d, float *o, uint64_t count, int on) {
    uint64_t done = 0;
    for (;;) {
        bl_pb_source *s = atomic_load(&d->song);
        uint64_t n = bl_pb_src_take(s, o + done * BL_PB_CHANNELS, count - done);
        bl_pb_src_level(s, o + done * BL_PB_CHANNELS, n);
        done += n;
        if (done == count || !on) return done;
        if (atomic_load(&d->next) != NULL) atomic_store(&s->over, 0); /* it may have ended before the next one came (bl_pb_sound_at_end) */
        bl_pb_source *next = atomic_exchange(&d->next, NULL);
        if (next != NULL) atomic_store(&d->song, next);
        atomic_store(&s->over, next != NULL ? BL_PB_LEFT : BL_PB_ENDED); /* the last of it here: it may be closed from now on */
        if (next == NULL) return done;
    }
}

/* The next frames at the deck's level. Once a pause has made it silent nothing more is taken, so the song waits there. It never ends for miniaudio,
 * which would stop a sound that has, in a block where it may have been started again. */
static ma_result bl_pb_deck_read(ma_data_source *ds, void *out, ma_uint64 count, ma_uint64 *read) {
    bl_pb_deck *d = (bl_pb_deck *)ds;
    float *o = (float *)out;
    uint64_t order = atomic_load(&d->order);
    double to = (double)((order >> 32) & 1);
    if (order != d->taken) {
        d->taken = order;
        d->from = d->level;
        d->fade_at = 0;
        /* Part of the way already: the rest of the time. */
        d->fade_len = (uint32_t)((double)(uint32_t)order * fabs(to - d->from));
        if (d->fade_len == 0) d->level = to;
    }
    ma_uint64 got = 0, k = 0;
    bl_pb_src_met(atomic_load(&d->song));
    /* A song that ends on its way to a pause is paused like any other: the end shows, and the next one begins, when it plays on. */
    if (to != 0.0 || d->level != 0.0) got = bl_pb_deck_take(d, o, count, to != 0.0);
    for (; k < got && d->level != to; k++) {
        d->fade_at++;
        d->level = d->fade_at == d->fade_len ? to : d->from + (to - d->from) * (0.5 - 0.5 * cos(BL_PB_PI * d->fade_at / d->fade_len));
        o[2 * k] *= (float)d->level;
        o[2 * k + 1] *= (float)d->level;
    }
    if (to == 0.0) {
        if (got < count) d->level = 0.0;
        if (d->level == 0.0) got = k;
    }
    memset(o + 2 * got, 0, (size_t)(count - got) * BL_PB_CHANNELS * sizeof(float));
    *read = count;
    return MA_SUCCESS;
}

static ma_result bl_pb_deck_format(ma_data_source *ds, ma_format *format, ma_uint32 *channels, ma_uint32 *rate,
                                   ma_channel *map, size_t map_cap) {
    *format = ma_format_f32;
    *channels = BL_PB_CHANNELS;
    *rate = ((bl_pb_deck *)ds)->rate;
    if (map != NULL && map_cap >= 2) {
        map[0] = MA_CHANNEL_FRONT_LEFT;
        map[1] = MA_CHANNEL_FRONT_RIGHT;
    }
    return MA_SUCCESS;
}

static ma_data_source_vtable bl_pb_deck_vtable = { bl_pb_deck_read, NULL, bl_pb_deck_format, NULL, NULL, NULL, 0 };

/* Has miniaudio let go of it. */
static void bl_pb_deck_stop(bl_pb_deck *d) {
    if (!d->open) return;
    d->open = 0;
    ma_sound_uninit(&d->sound);
    ma_data_source_uninit(&d->base);
}

/* One song fewer holds it. */
static void bl_pb_deck_drop(bl_pb_deck *d) {
    if (--d->users > 0) return;
    bl_pb_deck_stop(d);
    free(d);
}

/* Gives the song a deck of its own on `e`. */
static ma_result bl_pb_deck_make(ma_engine *e, bl_pb_source *s) {
    bl_pb_deck *d = (bl_pb_deck *)calloc(1, sizeof *d);
    if (d == NULL) return MA_OUT_OF_MEMORY;
    d->users = 1;
    d->rate = s->out_rate;
    atomic_store(&d->song, s);
    ma_data_source_config base = ma_data_source_config_init();
    base.vtable = &bl_pb_deck_vtable;
    ma_result r = ma_data_source_init(&base, &d->base);
    /* No 3D placement for a song, and no pitch stage: at pitch 1 its linear interpolator only adds a frame of delay.
     * The source already runs at the engine's rate, so the engine adds no conversion. */
    if (r == MA_SUCCESS) r = ma_sound_init_from_data_source(e, d, MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH, NULL, &d->sound);
    if (r != MA_SUCCESS) {
        free(d);
        return r;
    }
    d->open = 1;
    s->deck = d;
    return MA_SUCCESS;
}

/* ---- opening and closing a song --------------------------------------------- */

/* Opens `path`, or the file in memory that begins with the `size` bytes at `data` (copied) when `data` is not NULL, as a source at `out_rate`. Only
 * the first bytes are read now (see bl_pb_source_start). With `whole` the file is still being downloaded, or decoded, and will
 * have that many bytes: MA_BUSY says that too few of them are there. */
static ma_result bl_pb_source_open(bl_pb_source *s, const char *path, const uint8_t *data, size_t size, uint64_t whole, uint32_t out_rate) {
    memset(s, 0, sizeof *s);
    atomic_store(&s->seek_to, BL_PB_NOWHERE);
    bl_pb_src_ask(s, 1.0f, 0);
    s->volume_met = atomic_load(&s->volume);
    s->gain = s->gain_to = 1.0;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, BL_PB_CHANNELS, 0);
    ma_result r;
    if (whole != 0) {
        if (data != NULL) {
            s->grow.mem = (uint8_t *)malloc((size_t)whole);
            if (s->grow.mem == NULL) return MA_OUT_OF_MEMORY;
            memcpy(s->grow.mem, data, size);
            s->grow.come = size;
            s->grow.whole = whole;
        } else {
            r = bl_pb_growing_open(&s->grow, path, whole);
            if (r != MA_SUCCESS) return r;
        }
        r = ma_decoder_init(bl_pb_growing_read, bl_pb_growing_seek, &s->grow, &cfg, &s->decoder);
        if (s->grow.dry) {
            if (r == MA_SUCCESS) ma_decoder_uninit(&s->decoder);
            r = MA_BUSY;
        }
    } else {
        r = ma_decoder_init_file(path, &cfg, &s->decoder);
    }
    /* A damaged FLAC file can say 0 Hz, and the lengths below are divided by the rate. */
    if (r == MA_SUCCESS && s->decoder.outputSampleRate == 0) {
        ma_decoder_uninit(&s->decoder);
        r = MA_INVALID_FILE;
    }
    if (r != MA_SUCCESS) {
        bl_pb_growing_close(&s->grow);
        return r;
    }
    s->in_rate = s->decoder.outputSampleRate;
    s->out_rate = out_rate;
    s->step = (double)s->in_rate / (double)out_rate;
    /* Up-sampling keeps the input's own band; down-sampling must cut to the output's band or it aliases. */
    s->cut = 0.5 * BL_PB_PASS * (out_rate < s->in_rate ? (double)out_rate / (double)s->in_rate : 1.0);
    ma_uint64 len = 0;
    const ma_dr_mp3 *mp3 = s->decoder.pBackendVTable == &g_ma_decoding_backend_vtable_mp3 ? &((ma_mp3 *)s->decoder.pBackend)->dr : NULL;
    if (whole != 0 && mp3 != NULL && mp3->totalPCMFrameCount == MA_UINT64_MAX) {
        /* Its length is counted by decoding all of it, which is not there. */
        unsigned kbps = ma_dr_mp3_hdr_bitrate_kbps(mp3->decoder.header);
        if (kbps != 0 && whole > mp3->streamStartOffset) s->guess_len = (whole - mp3->streamStartOffset) * 8 * out_rate / (kbps * 1000u);
    } else if (ma_decoder_get_length_in_pcm_frames(&s->decoder, &len) == MA_SUCCESS) {
        s->in_len = len;
    }
    if (s->in_len != 0) s->out_len = (s->in_len * out_rate + s->in_rate / 2) / s->in_rate;

    s->table = (float *)malloc(sizeof(float) * (BL_PB_PHASES + 1) * BL_PB_KERNEL);
    s->buf = (float *)malloc(sizeof(float) * BL_PB_RING * BL_PB_CHANNELS);
    s->cap = out_rate; /* a second */
    s->ring = (float *)malloc(sizeof(float) * s->cap * BL_PB_CHANNELS);
    if (s->table == NULL || s->buf == NULL || s->ring == NULL) {
        free(s->table);
        free(s->buf);
        free(s->ring);
        ma_decoder_uninit(&s->decoder);
        bl_pb_growing_close(&s->grow);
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

/* The audio thread must have let go of it. */
static void bl_pb_source_close(bl_pb_source *s) {
    if (s->threaded) {
        atomic_store(&s->quit, 1);
        ma_event_signal(&s->wake);
        ma_thread_wait(&s->thread);
        ma_event_uninit(&s->wake);
    }
    ma_decoder_uninit(&s->decoder);
    free(s->table);
    free(s->buf);
    free(s->ring);
    bl_pb_growing_close(&s->grow);
}

/* ---- handles -------------------------------------------------------------- */

typedef struct {
    ma_default_vfs files;
    ma_decoder decoder;
} bl_pb_decoder;

static bl_pb_source *bl_pb_sound_of(uint64_t h) { return (bl_pb_source *)(uintptr_t)h; }
static bl_pb_decoder *bl_pb_decoder_of(uint64_t h) { return (bl_pb_decoder *)(uintptr_t)h; }

/* A NUL-terminated copy of a path given as bytes, which miniaudio needs. */
static char *bl_pb_cpath(const uint8_t *path, size_t len) {
    char *p = (char *)malloc(len + 1);
    if (p == NULL) return NULL;
    memcpy(p, path, len);
    p[len] = '\0';
    return p;
}

/* ---- formats: the codes Blood uses, and how samples go out ---------------- */

/* 1 = 16-bit integer, 2 = 24-bit integer, 3 = 32-bit integer, 4 = 32-bit float. 0 = not known. */
static uint32_t bl_pb_code_of(ma_format f) {
    switch (f) {
    case ma_format_s16: return 1;
    case ma_format_s24: return 2;
    case ma_format_s32: return 3;
    case ma_format_f32: return 4;
    default: return 0;
    }
}

static size_t bl_pb_frame_bytes(ma_format f) {
    switch (f) {
    case ma_format_s16: return 2 * BL_PB_CHANNELS;
    case ma_format_s24: return 3 * BL_PB_CHANNELS;
    case ma_format_s32: return 4 * BL_PB_CHANNELS;
    default: return sizeof(float) * BL_PB_CHANNELS;
    }
}

/* Writes `frames` stereo frames from `in` (float32, the engine's own format) into `out` in `fmt`.
 * The scale is a power of two, so a sample that came from an n-bit integer goes back to exactly that integer.
 * Nothing is rounded to a near scale or dithered; only values beyond the integer range are clipped. */
static void bl_pb_write_out(void *out, const float *in, ma_uint32 frames, ma_format fmt) {
    ma_uint32 n = frames * BL_PB_CHANNELS;
    switch (fmt) {
    case ma_format_s16: {
        int16_t *o = (int16_t *)out;
        for (ma_uint32 i = 0; i < n; i++) {
            long v = lrintf(in[i] * 32768.0f);
            if (v < -32768) v = -32768;
            if (v > 32767) v = 32767;
            o[i] = (int16_t)v;
        }
        break;
    }
    case ma_format_s24: {
        uint8_t *o = (uint8_t *)out;
        for (ma_uint32 i = 0; i < n; i++) {
            long v = lrint((double)in[i] * 8388608.0);
            if (v < -8388608) v = -8388608;
            if (v > 8388607) v = 8388607;
            o[3 * i] = (uint8_t)(v & 0xFF);
            o[3 * i + 1] = (uint8_t)((v >> 8) & 0xFF);
            o[3 * i + 2] = (uint8_t)((v >> 16) & 0xFF);
        }
        break;
    }
    case ma_format_s32: {
        int32_t *o = (int32_t *)out;
        for (ma_uint32 i = 0; i < n; i++) {
            long long v = llrint((double)in[i] * 2147483648.0);
            if (v < -2147483648LL) v = -2147483648LL;
            if (v > 2147483647LL) v = 2147483647LL;
            o[i] = (int32_t)v;
        }
        break;
    }
    default:
        memcpy(out, in, sizeof(float) * n);
        break;
    }
}

/* ---- engine: the output ---------------------------------------------------- */

#define BL_PB_SCRATCH 1024 /* frames rendered per step inside the device callback */
#define BL_PB_BANDS 10
#define BL_PB_EQ_MAX_DB 12.0f
#define BL_PB_LIMIT 0.94406f      /* -0.5 dB of full scale */
#define BL_PB_LIMIT_BACK_S 0.080  /* how long the limiter takes to let go */
static const double BL_PB_BAND_HZ[BL_PB_BANDS] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

typedef struct {
    ma_engine engine;
    ma_device device;
    int has_device;     /* 1 when `device` is open and this engine renders into it */
    int exclusive;      /* 1 when the device runs in exclusive mode */
    ma_format format;   /* the device's sample format */
    float *scratch;     /* BL_PB_SCRATCH stereo frames, for the device callback */
    ma_timer clock;
    _Atomic uint32_t asked_ms; /* when the device last asked for sound, by `clock` */
    /* The equalizer. The UI thread sets a band's gain in hundredths of a dB and bumps `eq_gen`; the render thread rebuilds
     * the coefficients when the generation moves. A band at 0 is skipped, so a flat equalizer is bit for bit the engine. */
    _Atomic int32_t eq_cdb[BL_PB_BANDS];
    _Atomic uint32_t eq_gen;
    uint32_t coef_gen;                             /* the generation `coef` was built for; render thread only */
    int32_t coef_cdb[BL_PB_BANDS];
    double coef[BL_PB_BANDS][5];                   /* b0 b1 b2 -a1 -a2, normalised */
    double eq_st[BL_PB_BANDS][BL_PB_CHANNELS][4];  /* x1 x2 y1 y2 per channel */
    float limit_gain;                              /* what the limiter turns the sound down to, 1 when it does not */
} bl_pb_engine;

/* Peaking bands from the RBJ cookbook, Q √2 (an octave wide), at the centres below. */
static void bl_pb_eq_refresh(bl_pb_engine *e) {
    uint32_t gen = atomic_load(&e->eq_gen);
    if (gen == e->coef_gen) return;
    double rate = (double)ma_engine_get_sample_rate(&e->engine);
    for (int b = 0; b < BL_PB_BANDS; b++) {
        int32_t cdb = atomic_load(&e->eq_cdb[b]);
        if (BL_PB_BAND_HZ[b] * 2.0 >= rate) cdb = 0; /* at or above Nyquist the filter is unstable, so the band is left out */
        if (e->coef_cdb[b] == 0) memset(e->eq_st[b], 0, sizeof e->eq_st[b]); /* a band switched on starts from silence */
        e->coef_cdb[b] = cdb;
        if (cdb == 0) continue;
        double A = pow(10.0, cdb / 4000.0); /* dB / 40 */
        double w0 = 2.0 * MA_PI * BL_PB_BAND_HZ[b] / rate;
        double alpha = sin(w0) / (2.0 * 1.41421356237309504880); /* Q = sqrt(2) */
        double cw = cos(w0);
        double a0 = 1.0 + alpha / A;
        e->coef[b][0] = (1.0 + alpha * A) / a0;
        e->coef[b][1] = (-2.0 * cw) / a0;
        e->coef[b][2] = (1.0 - alpha * A) / a0;
        e->coef[b][3] = 2.0 * cw / a0;
        e->coef[b][4] = -(1.0 - alpha / A) / a0;
    }
    e->coef_gen = gen;
}

/* Keeps what the bands made louder than full scale from being cut off, which crackles: both channels are turned down at once, as far as the louder
 * one needs, and come back over some 80 ms. Ported from the limiter of NonsPlayer (see NOTICE).
 * Copyright (C) 2026-2027 Miaoyww; GPL-3.0. */
static void bl_pb_limit(bl_pb_engine *e, float *buf, size_t frames) {
    const float stay = (float)exp(-1.0 / (BL_PB_LIMIT_BACK_S * ma_engine_get_sample_rate(&e->engine)));
    float gain = e->limit_gain;
    for (size_t k = 0; k < frames; k++) {
        float *s = &buf[k * BL_PB_CHANNELS];
        float peak = fmaxf(fabsf(s[0]), fabsf(s[1]));
        float want = peak > BL_PB_LIMIT ? BL_PB_LIMIT / peak : 1.0f;
        gain = want < gain ? want : stay * gain + (1.0f - stay) * want;
        s[0] *= gain;
        s[1] *= gain;
    }
    e->limit_gain = gain;
}

/* Runs the ten bands over `frames` interleaved stereo frames in place, one band after another, and the limiter when any does something. */
static void bl_pb_eq_apply(bl_pb_engine *e, float *buf, size_t frames) {
    bl_pb_eq_refresh(e);
    int flat = 1;
    for (int b = 0; b < BL_PB_BANDS; b++) {
        if (e->coef_cdb[b] == 0) continue;
        flat = 0;
        const double *c = e->coef[b];
        for (int ch = 0; ch < BL_PB_CHANNELS; ch++) {
            double *st = e->eq_st[b][ch];
            for (size_t k = 0; k < frames; k++) {
                float *s = &buf[k * BL_PB_CHANNELS + ch];
                double x = *s;
                double y = c[0] * x + c[1] * st[0] + c[2] * st[1] + c[3] * st[2] + c[4] * st[3];
                st[1] = st[0];
                st[0] = x;
                st[3] = st[2];
                st[2] = y;
                *s = (float)y;
            }
        }
    }
    if (flat) e->limit_gain = 1.0f;
    else bl_pb_limit(e, buf, frames);
}

static bl_pb_engine *bl_pb_engine_of(uint64_t h) { return (bl_pb_engine *)(uintptr_t)h; }

static uint32_t bl_pb_engine_ms(bl_pb_engine *e) { return (uint32_t)(ma_timer_get_time_in_seconds(&e->clock) * 1000.0); }

/* The device calls this on its own thread. It renders the engine's float output, then writes it in the device format. */
static void bl_pb_device_cb(ma_device *dev, void *out, const void *in, ma_uint32 frames) {
    (void)in;
    bl_pb_engine *e = (bl_pb_engine *)dev->pUserData;
    atomic_store(&e->asked_ms, bl_pb_engine_ms(e));
    size_t fb = bl_pb_frame_bytes(dev->playback.format);
    uint8_t *o = (uint8_t *)out;
    ma_uint32 done = 0;
    while (done < frames) {
        ma_uint32 n = frames - done;
        if (n > BL_PB_SCRATCH) n = BL_PB_SCRATCH;
        ma_uint64 got = 0;
        ma_engine_read_pcm_frames(&e->engine, e->scratch, n, &got);
        for (ma_uint64 k = got; k < n; k++) {
            e->scratch[2 * k] = 0.0f;
            e->scratch[2 * k + 1] = 0.0f;
        }
        bl_pb_eq_apply(e, e->scratch, n);
        bl_pb_write_out(o + (size_t)done * fb, e->scratch, n, dev->playback.format);
        done += n;
    }
}

/* Whether the sound reaches the device in this format and rate. `internal*` is what the device runs at: `sampleRate` and `format` only repeat
 * what was asked for, and miniaudio converts when they differ. */
static int bl_pb_runs_as_asked(const ma_device *d, uint32_t rate, ma_format fmt) {
    return d->playback.internalFormat == fmt && d->playback.internalChannels == BL_PB_CHANNELS && d->playback.internalSampleRate == rate;
}

/* The system that knows each output by an id that lasts, and the only one a chosen output is listed and opened with: to any other its id means
 * nothing. Only WASAPI has a real exclusive mode, too. Left to choose, miniaudio goes on to DirectSound, whose "exclusive" Windows still mixes
 * and converts. */
#if defined(_WIN32)
static const ma_backend bl_pb_system = ma_backend_wasapi;
#define BL_PB_ID wasapi
#elif defined(__APPLE__)
static const ma_backend bl_pb_system = ma_backend_coreaudio;
#define BL_PB_ID coreaudio
#else
/* shortcut: where only ALSA runs no output can be chosen, upgrade when there is a Linux version. */
static const ma_backend bl_pb_system = ma_backend_pulseaudio;
#define BL_PB_ID pulse
#endif
#define BL_PB_ID_LEN (sizeof ((ma_device_id *)0)->BL_PB_ID / sizeof ((ma_device_id *)0)->BL_PB_ID[0])

/* Opens the device in `fmt` at `rate` (0 = the device's own rate): the output `id`, or the one the system uses for NULL. An exclusive device is
 * refused unless it runs exactly so; a shared one may convert. */
static ma_result bl_pb_device_open(bl_pb_engine *e, const ma_device_id *id, uint32_t rate, ma_format fmt, int exclusive) {
    ma_device_config dc = ma_device_config_init(ma_device_type_playback);
    dc.playback.pDeviceID = id;
    dc.playback.format = fmt;
    dc.playback.channels = BL_PB_CHANNELS;
    dc.playback.shareMode = exclusive ? ma_share_mode_exclusive : ma_share_mode_shared;
    dc.sampleRate = rate;
    dc.dataCallback = bl_pb_device_cb;
    dc.pUserData = e;
    ma_result r = exclusive || id != NULL ? ma_device_init_ex(&bl_pb_system, 1, NULL, &dc, &e->device) : ma_device_init(NULL, &dc, &e->device);
    if (r != MA_SUCCESS) return r;
    if (e->device.playback.format != fmt || e->device.playback.channels != BL_PB_CHANNELS ||
        (rate != 0 && e->device.sampleRate != rate) || (exclusive && !bl_pb_runs_as_asked(&e->device, rate, fmt))) {
        ma_device_uninit(&e->device);
        return MA_INVALID_OPERATION;
    }
    return MA_SUCCESS;
}

/* The result of the last exclusive attempt: 0 when it worked, else why the device refused. Diagnostics only. */
static int32_t bl_pb_exclusive_last = 0;

int32_t bl_pb_exclusive_error(void) { return bl_pb_exclusive_last; }

/* device = 1 opens the computer's sound output: the one with the id `output` (bl_pb_outputs), or the system's own when that is empty.
 * exclusive = 1 asks for exclusive mode at `rate`; the device may refuse, and then the output is shared at the device's own rate and flags bit 1
 * is set.
 * flags bit 0 = exclusive in use. device = 0 renders only when asked (`engine_read`), at `rate`. */
/* Test only: while on, every open of a sound output fails and every engine has stopped, so a caller's failure path can be checked on any machine. */
static int bl_pb_fail_device = 0;
void bl_pb_test_fail_device(uint32_t on) { bl_pb_fail_device = on != 0; }

int32_t bl_pb_engine_open(uint32_t device, uint32_t rate, uint32_t exclusive, const uint8_t *output, size_t output_len, uint64_t *out, uint32_t *flags) {
    *flags = 0;
    if (device && (bl_pb_fail_device || output_len >= BL_PB_ID_LEN)) return MA_NO_DEVICE;
    ma_device_id chosen = {0};
    for (size_t i = 0; i < output_len; i++) chosen.BL_PB_ID[i] = output[i];
    const ma_device_id *id = output_len > 0 ? &chosen : NULL;
    bl_pb_engine *e = (bl_pb_engine *)calloc(1, sizeof *e);
    if (e == NULL) return MA_OUT_OF_MEMORY;
    e->limit_gain = 1.0f;
    if (!device) {
        if (rate == 0) {
            free(e);
            return MA_INVALID_ARGS;
        }
        ma_engine_config cfg = ma_engine_config_init();
        cfg.channels = BL_PB_CHANNELS;
        cfg.sampleRate = rate;
        cfg.noDevice = MA_TRUE;
        ma_result r = ma_engine_init(&cfg, &e->engine);
        if (r != MA_SUCCESS) {
            free(e);
            return r;
        }
        *out = (uint64_t)(uintptr_t)e;
        return MA_SUCCESS;
    }

    e->scratch = (float *)malloc(sizeof(float) * BL_PB_SCRATCH * BL_PB_CHANNELS);
    if (e->scratch == NULL) {
        free(e);
        return MA_OUT_OF_MEMORY;
    }
    ma_timer_init(&e->clock);
    ma_result r = MA_ERROR;
    if (exclusive) {
#if defined(_WIN32)
        /* miniaudio implements exclusive mode for WASAPI only. The widest format comes first: a song of fewer bits is the same in it, and what a
         * lower volume or the equalizer makes of it is not rounded to 16 bits. */
        if (rate != 0) {
            static const ma_format cands[3] = {ma_format_s32, ma_format_s24, ma_format_s16};
            for (int i = 0; i < 3 && !e->exclusive; i++) {
                ma_result tried = bl_pb_device_open(e, id, rate, cands[i], 1);
                bl_pb_exclusive_last = (int32_t)tried;
                if (tried == MA_SUCCESS) {
                    e->exclusive = 1;
                    e->format = cands[i];
                    r = MA_SUCCESS;
                }
            }
        }
#endif
        if (!e->exclusive) *flags |= 2; /* asked for exclusive, not given it */
    }
    if (!e->exclusive) {
        r = bl_pb_device_open(e, id, 0, ma_format_f32, 0);
        if (r != MA_SUCCESS) {
            free(e->scratch);
            free(e);
            return r;
        }
        e->format = ma_format_f32;
    }
    if (e->exclusive) *flags |= 1;

    ma_engine_config cfg = ma_engine_config_init();
    cfg.channels = BL_PB_CHANNELS;
    cfg.sampleRate = e->device.sampleRate;
    cfg.pDevice = &e->device; /* the device callback renders the engine; see bl_pb_device_cb */
    r = ma_engine_init(&cfg, &e->engine);
    if (r != MA_SUCCESS) {
        ma_device_uninit(&e->device);
        free(e->scratch);
        free(e);
        return r;
    }
    r = ma_device_start(&e->device);
    if (r != MA_SUCCESS) {
        ma_engine_uninit(&e->engine);
        ma_device_uninit(&e->device);
        free(e->scratch);
        free(e);
        return r;
    }
    e->has_device = 1;
    atomic_store(&e->asked_ms, bl_pb_engine_ms(e));
    *out = (uint64_t)(uintptr_t)e;
    return MA_SUCCESS;
}

void bl_pb_engine_close(uint64_t h) {
    bl_pb_engine *e = bl_pb_engine_of(h);
    if (e == NULL) return;
    if (e->has_device) {
        ma_device_stop(&e->device);
        ma_engine_uninit(&e->engine);
        ma_device_uninit(&e->device);
    } else {
        ma_engine_uninit(&e->engine);
    }
    free(e->scratch);
    free(e);
}

uint32_t bl_pb_engine_rate(uint64_t h) { return ma_engine_get_sample_rate(&bl_pb_engine_of(h)->engine); }

uint32_t bl_pb_engine_exclusive(uint64_t h) { return bl_pb_engine_of(h)->exclusive ? 1 : 0; }

/* The device's format code, or 0 for an engine that renders on request. */
uint32_t bl_pb_engine_format(uint64_t h) {
    bl_pb_engine *e = bl_pb_engine_of(h);
    return e->has_device ? bl_pb_code_of(e->format) : 0;
}

/* How long a device may take to ask for more sound, in ms; they do so every few ms. */
#define BL_PB_STILL_MS 500

/* Whether the device no longer asks for sound. One whose output was pulled out or got another format stays so for good; while miniaudio takes a shared
 * one to another output, it lasts a moment. Of a chosen output that was pulled out miniaudio says so after 5 seconds on Windows and never on macOS, so
 * the time since it last asked tells. */
uint32_t bl_pb_engine_stopped(uint64_t h) {
    bl_pb_engine *e = bl_pb_engine_of(h);
    if (bl_pb_fail_device) return 1;
    if (!e->has_device) return 0;
    uint32_t asked = atomic_load(&e->asked_ms); /* before the clock, or it could be the later one */
    return !ma_device_is_started(&e->device) || bl_pb_engine_ms(e) - asked > BL_PB_STILL_MS ? 1 : 0;
}

int32_t bl_pb_engine_volume(uint64_t h, float v) { return ma_engine_set_volume(&bl_pb_engine_of(h)->engine, v); }

/* Sets band `band` (0 to 9, 31 Hz to 16 kHz) to `db` decibels, -12 to 12. Any value outside that, NaN included, is refused. */
int32_t bl_pb_engine_eq(uint64_t h, uint32_t band, float db) {
    if (band >= BL_PB_BANDS || !(db >= -BL_PB_EQ_MAX_DB && db <= BL_PB_EQ_MAX_DB)) return MA_INVALID_ARGS;
    atomic_store(&bl_pb_engine_of(h)->eq_cdb[band], (int32_t)lroundf(db * 100.0f));
    atomic_fetch_add(&bl_pb_engine_of(h)->eq_gen, 1u);
    return MA_SUCCESS;
}

/* Renders into `out` (n floats, interleaved stereo) and reports the frames made in `got`. Only for an engine without
 * a device: with one, the device does the rendering. */
int32_t bl_pb_engine_read(uint64_t h, float *out, size_t n, uint64_t *got) {
    bl_pb_engine *e = bl_pb_engine_of(h);
    *got = 0;
    if (e->has_device) return MA_INVALID_OPERATION;
    ma_uint64 frames = 0;
    ma_result r = ma_engine_read_pcm_frames(&e->engine, out, n / BL_PB_CHANNELS, &frames);
    bl_pb_eq_apply(e, out, (size_t)frames);
    *got = (uint64_t)frames;
    return r == MA_AT_END ? MA_SUCCESS : r;
}

/* ---- sound: one song, resampled as it is read ------------------------------ */

/* A sound of the file at `path`, which may still be growing to `whole` bytes, or of one in memory that does (see bl_pb_source_open). */
static int32_t bl_pb_sound_make(uint64_t engine, const char *path, const uint8_t *data, size_t len, uint64_t whole, uint64_t *out) {
    ma_engine *e = &bl_pb_engine_of(engine)->engine;
    bl_pb_source *s = (bl_pb_source *)malloc(sizeof *s);
    if (s == NULL) return MA_OUT_OF_MEMORY;
    ma_result r = bl_pb_source_open(s, path, data, len, whole, ma_engine_get_sample_rate(e));
    if (r != MA_SUCCESS) {
        free(s);
        return r;
    }
    r = bl_pb_deck_make(e, s);
    if (r != MA_SUCCESS) {
        bl_pb_source_close(s);
        free(s);
        return r;
    }
    if (bl_pb_engine_of(engine)->has_device) bl_pb_source_start(s);
    *out = (uint64_t)(uintptr_t)s;
    return MA_SUCCESS;
}

/* The song at `path`; with `whole` not 0 the file is still being downloaded and will have that many bytes. */
int32_t bl_pb_sound_open(uint64_t engine, const uint8_t *path, size_t path_len, uint64_t whole, uint64_t *out) {
    if (path_len == 0) return MA_INVALID_ARGS;
    char *p = bl_pb_cpath(path, path_len);
    if (p == NULL) return MA_OUT_OF_MEMORY;
    int32_t r = bl_pb_sound_make(engine, p, NULL, 0, whole, out);
    free(p);
    return r;
}

/* A song given as a file in memory: its first `len` bytes of `whole`, which are copied. bl_pb_sound_more gives the others. */
int32_t bl_pb_sound_open_mem(uint64_t engine, const uint8_t *data, size_t len, uint64_t whole, uint64_t *out) {
    if (len == 0 || len > whole) return MA_INVALID_ARGS;
    return bl_pb_sound_make(engine, NULL, data, len, whole, out);
}

/* The next bytes of such a song, which may play meanwhile. */
void bl_pb_sound_more(uint64_t h, const uint8_t *data, size_t len) {
    bl_pb_source *s = bl_pb_sound_of(h);
    uint64_t come = atomic_load(&s->grow.come);
    if (s->grow.mem == NULL || len > s->grow.whole - come) return;
    memcpy(s->grow.mem + come, data, len);
    atomic_store(&s->grow.come, come + len);
    if (s->threaded) ma_event_signal(&s->wake);
}

/* Has the song `next_h` begin in the frame after the last one of `h`. Until then closing it takes it back. Not for one that has played itself, and one
 * can follow at a time. */
int32_t bl_pb_sound_follow(uint64_t h, uint64_t next_h) {
    bl_pb_source *next = bl_pb_sound_of(next_h);
    bl_pb_deck *d = bl_pb_sound_of(h)->deck, *own = next->deck;
    if (d == own || !d->open || d->rate != own->rate || atomic_load(&own->order) != 0 || atomic_load(&d->next) != NULL) return MA_INVALID_OPERATION;
    d->users++;
    next->deck = d;
    bl_pb_deck_drop(own);
    atomic_store(&d->next, next);
    return MA_SUCCESS;
}

void bl_pb_sound_close(uint64_t h) {
    bl_pb_source *s = bl_pb_sound_of(h);
    if (s == NULL) return;
    bl_pb_source *waits = s;
    /* Unless it still waited its turn or has had it, the audio thread may be at it. */
    if (!atomic_compare_exchange_strong(&s->deck->next, &waits, NULL) && atomic_load(&s->over) != BL_PB_LEFT) bl_pb_deck_stop(s->deck);
    bl_pb_deck_drop(s->deck);
    bl_pb_source_close(s);
    free(s);
}

/* Sends the deck to the level `to`, 1 or 0, in `fade_ms` when that is the whole way, 0 for at once (bl_pb_deck_read). */
static void bl_pb_sound_order(bl_pb_deck *d, uint64_t to, uint32_t fade_ms) {
    uint64_t count = (atomic_load(&d->order) >> 33) + 1;
    atomic_store(&d->order, count << 33 | to << 32 | (uint32_t)((uint64_t)fade_ms * d->rate / 1000));
}

/* A song at its end plays again from the start, unless it was moved since. */
int32_t bl_pb_sound_play(uint64_t h, uint32_t fade_ms) {
    bl_pb_source *s = bl_pb_sound_of(h);
    uint64_t none = BL_PB_NOWHERE;
    if (!s->deck->open) return MA_INVALID_OPERATION;
    if (atomic_load(&s->over) == BL_PB_ENDED) atomic_compare_exchange_strong(&s->seek_to, &none, 0);
    bl_pb_sound_order(s->deck, 1, fade_ms);
    return ma_sound_start(&s->deck->sound);
}

/* miniaudio's sound goes on and gets silence. Stopped here, it would leave out the way down. */
void bl_pb_sound_pause(uint64_t h, uint32_t fade_ms) { bl_pb_sound_order(bl_pb_sound_of(h)->deck, 0, fade_ms); }

int32_t bl_pb_sound_seek_ms(uint64_t h, uint64_t ms) {
    bl_pb_source *s = bl_pb_sound_of(h);
    atomic_store(&s->seek_to, ms * s->out_rate / 1000);
    return MA_SUCCESS;
}

uint64_t bl_pb_sound_pos_ms(uint64_t h) {
    bl_pb_source *s = bl_pb_sound_of(h);
    uint64_t to = atomic_load(&s->seek_to);
    return (to != BL_PB_NOWHERE ? to : atomic_load(&s->at)) * 1000 / s->out_rate;
}

/* 0 when the length is not known. */
uint64_t bl_pb_sound_len_ms(uint64_t h) {
    bl_pb_source *s = bl_pb_sound_of(h);
    return (s->out_len != 0 ? s->out_len : s->guess_len) * 1000 / s->out_rate;
}

/* One that stands at its end goes on when it was moved, and is not through while a next one waits. Both are read before `over`, which the audio thread
 * clears before it takes the seek or the next song. So a song at its end with one after it has been left, and can be closed without stopping that. */
int32_t bl_pb_sound_at_end(uint64_t h) {
    bl_pb_source *s = bl_pb_sound_of(h);
    int goes_on = atomic_load(&s->seek_to) != BL_PB_NOWHERE || atomic_load(&s->deck->next) != NULL;
    int over = atomic_load(&s->over);
    return over == BL_PB_LEFT || (over == BL_PB_ENDED && !goes_on) ? 1 : 0;
}

int32_t bl_pb_sound_playing(uint64_t h) {
    bl_pb_source *s = bl_pb_sound_of(h);
    return ((atomic_load(&s->deck->order) >> 32) & 1) && atomic_load(&s->deck->song) == s && !bl_pb_sound_at_end(h) ? 1 : 0;
}

/* 1 while the song plays, and stands still because its file has not come far enough. */
int32_t bl_pb_sound_waiting(uint64_t h) { return bl_pb_sound_playing(h) && atomic_load(&bl_pb_sound_of(h)->need) == BL_PB_STILL ? 1 : 0; }

/* The song's own volume, on top of the engine's: at once, or evenly from where it is in `fade_ms`. At 1 its frames are not touched. */
void bl_pb_sound_volume(uint64_t h, float v, uint32_t fade_ms) {
    bl_pb_source *s = bl_pb_sound_of(h);
    bl_pb_src_ask(s, v, (uint32_t)((uint64_t)fade_ms * s->out_rate / 1000));
}

/* ---- decoder: a file as float32, a block at a time ------------------------ */

#ifdef _WIN32
/* miniaudio's own way to open a file fails on Windows while the file is still being downloaded. */
static ma_result bl_pb_shared_open(ma_vfs *files, const char *path, ma_uint32 mode, ma_vfs_file *file) {
    (void)files;
    (void)mode;
    bl_pb_growing g;
    ma_win32_fileio_init();
    ma_result r = bl_pb_growing_open(&g, path, 0);
    *file = r == MA_SUCCESS ? (ma_vfs_file)g.file : NULL;
    return r;
}
#endif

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
    ma_result r = ma_default_vfs_init(&d->files, NULL);
#ifdef _WIN32
    d->files.cb.onOpen = bl_pb_shared_open;
#endif
    if (r == MA_SUCCESS) r = ma_decoder_init_vfs(&d->files, p, &cfg, &d->decoder);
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

/* ---- files: what a song needs before it plays ----------------------------- */

/* Opens the file at `path` as it is now. miniaudio's own ways to open one fail on Windows while the file is still being downloaded. */
static ma_result bl_pb_file_open(bl_pb_growing *g, const uint8_t *path, size_t path_len) {
    if (path_len == 0) return MA_INVALID_ARGS;
    char *p = bl_pb_cpath(path, path_len);
    if (p == NULL) return MA_OUT_OF_MEMORY;
    memset(g, 0, sizeof *g);
    ma_result r = bl_pb_growing_open(g, p, UINT64_MAX);
    free(p);
    if (r == MA_SUCCESS) bl_pb_growing_has(g, UINT64_MAX);
    return r;
}

/* The sample rate and sample format a file plays at, read from its header, in the codes of bl_pb_code_of. */
int32_t bl_pb_file_info(const uint8_t *path, size_t path_len, uint32_t *rate, uint32_t *format) {
    bl_pb_growing g;
    ma_result r = bl_pb_file_open(&g, path, path_len);
    if (r != MA_SUCCESS) return r;
    ma_decoder d;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_unknown, 0, 0);
    r = ma_decoder_init(bl_pb_growing_read, bl_pb_growing_seek, &g, &cfg, &d);
    if (r == MA_SUCCESS) {
        *rate = d.outputSampleRate;
        *format = bl_pb_code_of(d.outputFormat);
        ma_decoder_uninit(&d);
    }
    bl_pb_growing_close(&g);
    return r;
}

/* The size in bytes of the file at `path`. */
int32_t bl_pb_file_size(const uint8_t *path, size_t path_len, uint64_t *size) {
    bl_pb_growing g;
    ma_result r = bl_pb_file_open(&g, path, path_len);
    if (r != MA_SUCCESS) return r;
    bl_pb_growing_close(&g);
    *size = g.here;
    return MA_SUCCESS;
}

/* Reads the start of the file at `path` into `out`, up to its `cap` bytes; `got` is how many were read. */
int32_t bl_pb_file_read(const uint8_t *path, size_t path_len, uint8_t *out, size_t cap, uint64_t *got) {
    bl_pb_growing g;
    ma_result r = bl_pb_file_open(&g, path, path_len);
    if (r != MA_SUCCESS) return r;
    size_t n = bl_pb_growing_get(&g, out, cap);
    bl_pb_growing_close(&g);
    if (n < cap && n < g.here) return MA_IO_ERROR;
    *got = (uint64_t)n;
    return MA_SUCCESS;
}

/* ---- outputs: what the default output device reports ----------------------- */

/* Names the default playback device and lists the formats it reports; the exclusive ones are marked. */
int32_t bl_pb_output_info(uint8_t *out, size_t cap, uint32_t *len) {
    *len = 0;
    ma_context ctx;
    ma_result r = ma_context_init(NULL, 0, NULL, &ctx);
    if (r != MA_SUCCESS) return r;
    ma_device_info *play = NULL;
    ma_uint32 nplay = 0;
    r = ma_context_get_devices(&ctx, &play, &nplay, NULL, NULL);
    if (r == MA_SUCCESS) {
        char text[4096];
        size_t n = 0;
        const ma_device_info *d = NULL;
        for (ma_uint32 i = 0; i < nplay; i++) {
            if (play[i].isDefault) {
                d = &play[i];
                break;
            }
        }
        if (d == NULL) {
            n = (size_t)snprintf(text, sizeof text, "no default output\n");
        } else {
            n = (size_t)snprintf(text, sizeof text, "default output: %s\n", d->name);
            /* Some backends only list formats when the device is asked for by id, so ask again for the default. */
            ma_device_info full;
            const ma_device_info *f = d;
            if (d->nativeDataFormatCount == 0 && ma_context_get_device_info(&ctx, ma_device_type_playback, &d->id, &full) == MA_SUCCESS) {
                f = &full;
            }
            for (ma_uint32 k = 0; k < f->nativeDataFormatCount && n + 96 < sizeof text; k++) {
                n += (size_t)snprintf(text + n, sizeof text - n, "  format %u, rate %u, channels %u, %s\n",
                                      (unsigned)bl_pb_code_of(f->nativeDataFormats[k].format),
                                      (unsigned)f->nativeDataFormats[k].sampleRate,
                                      (unsigned)f->nativeDataFormats[k].channels,
                                      (f->nativeDataFormats[k].flags & MA_DATA_FORMAT_FLAG_EXCLUSIVE_MODE) ? "exclusive" : "shared");
            }
        }
        if (n > cap) n = cap;
        memcpy(out, text, n);
        *len = (uint32_t)n;
    }
    ma_context_uninit(&ctx);
    return r;
}

/* Lists the outputs there are now: the id of each, which stays the same when it comes back, and its name, each with a 0 byte after it. */
int32_t bl_pb_outputs(uint8_t *out, size_t cap, uint32_t *len) {
    *len = 0;
    ma_context ctx;
    ma_result r = ma_context_init(&bl_pb_system, 1, NULL, &ctx);
    if (r != MA_SUCCESS) return r;
    ma_device_info *play = NULL;
    ma_uint32 nplay = 0;
    r = ma_context_get_devices(&ctx, &play, &nplay, NULL, NULL);
    size_t n = 0;
    for (ma_uint32 i = 0; r == MA_SUCCESS && i < nplay; i++) {
        size_t name = strlen(play[i].name) + 1;
        if (n + BL_PB_ID_LEN + name > cap) break;
        /* Windows' wide letters are plain ones here: braces, dots and hex digits. */
        for (size_t k = 0; k < BL_PB_ID_LEN - 1 && play[i].id.BL_PB_ID[k] != 0; k++) out[n++] = (uint8_t)play[i].id.BL_PB_ID[k];
        out[n++] = 0;
        memcpy(out + n, play[i].name, name);
        n += name;
    }
    *len = (uint32_t)n;
    ma_context_uninit(&ctx);
    return r;
}

/* ---- time ------------------------------------------------------------------ */

void bl_pb_sleep_ms(uint64_t ms) { ma_sleep((ma_uint32)ms); }
