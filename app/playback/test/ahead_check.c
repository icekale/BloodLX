/* Checks the decoding ahead on a thread, which the tests in Blood do not reach, as their engines have no device: every frame comes once and in its
 * order, also after seeks, a song whose bytes still come waits for them, and one that follows another begins right after its last frame. A thread here takes the sound as a device does.
 * usage: clang -std=c17 -g -fsanitize=thread -Iapp/playback/vendor -o /tmp/ahead_check app/playback/test/ahead_check.c -lm -lpthread -ldl && /tmp/ahead_check */
#include "../native/playback.c"
#undef NDEBUG
#include <assert.h>

#define RATE 44100
#define FRAMES (RATE * 20)

static uint8_t *wav; /* frame i holds i + 1, its low 15 bits on the left, so that no frame is silent */
static const size_t wav_len = 44 + (size_t)FRAMES * 4;

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static void make_wav(void) {
    wav = malloc(wav_len);
    memcpy(wav, "RIFF....WAVEfmt \x10\0\0\0\1\0\2\0", 24);
    put32(wav + 4, (uint32_t)wav_len - 8);
    put32(wav + 24, RATE);
    put32(wav + 28, RATE * 4);
    memcpy(wav + 32, "\4\0\x10\0data", 8);
    put32(wav + 40, FRAMES * 4);
    for (uint32_t i = 0; i < FRAMES; i++) put32(wav + 44 + i * 4, ((i + 1) & 0x7FFF) | (i + 1) >> 15 << 16);
}

static uint64_t engine;
static _Atomic int stop;
static _Atomic uint64_t heard, jumps, last, gap; /* `gap` counts the silent frames after the last one of a song */

/* Takes blocks as a device does. The song goes on from frame to frame, or jumps to a place that was sought: those are all on a 441st frame. */
static ma_thread_result MA_THREADCALL listen(void *p) {
    (void)p;
    float buf[441 * 2];
    while (!atomic_load(&stop)) {
        uint64_t got = 0;
        assert(bl_pb_engine_read(engine, buf, 441 * 2, &got) == MA_SUCCESS);
        for (uint64_t i = 0; i < got; i++) {
            uint64_t n = (uint64_t)(buf[2 * i] * 32768.0f) | (uint64_t)(buf[2 * i + 1] * 32768.0f) << 15;
            if (n == 0) {
                if (atomic_load(&last) == FRAMES) atomic_fetch_add(&gap, 1);
                continue;
            }
            if (n != atomic_load(&last) + 1) {
                assert((n - 1) % 441 == 0);
                atomic_fetch_add(&jumps, 1);
            }
            atomic_store(&last, n);
            atomic_fetch_add(&heard, 1);
        }
        struct timespec nap = {0, 200000};
        nanosleep(&nap, NULL);
    }
    return (ma_thread_result)0;
}

static uint64_t ready(size_t come) {
    uint64_t h;
    assert(bl_pb_sound_open_mem(engine, wav, come, wav_len, &h) == MA_SUCCESS);
    bl_pb_source_start(bl_pb_sound_of(h));
    assert(bl_pb_sound_of(h)->threaded);
    return h;
}

static uint64_t song(size_t come) {
    uint64_t h = ready(come);
    atomic_store(&heard, 0);
    atomic_store(&jumps, 0);
    atomic_store(&last, 0);
    assert(bl_pb_sound_play(h, 0) == MA_SUCCESS);
    return h;
}

int main(void) {
    uint32_t flags;
    make_wav();
    assert(bl_pb_engine_open(0, RATE, 0, NULL, 0, &engine, &flags) == MA_SUCCESS);
    ma_thread ears;
    assert(ma_thread_create(&ears, ma_thread_priority_normal, 0, listen, NULL, NULL) == MA_SUCCESS);

    uint64_t h = song(wav_len);
    while (atomic_load(&heard) < FRAMES || !bl_pb_sound_at_end(h)) ma_sleep(1);
    assert(atomic_load(&heard) == FRAMES && atomic_load(&jumps) == 0 && bl_pb_sound_pos_ms(h) == 20000);
    /* From its end it plays again from the start. */
    assert(bl_pb_sound_play(h, 0) == MA_SUCCESS);
    while (atomic_load(&heard) < FRAMES + 50000) ma_sleep(1);
    assert(!bl_pb_sound_at_end(h));
    bl_pb_sound_close(h);

    /* A song of which a quarter has come: it waits there, and for a place further on, and then goes on. */
    h = song(wav_len / 4);
    while (!bl_pb_sound_waiting(h)) ma_sleep(1);
    ma_sleep(50);
    uint64_t so_far = atomic_load(&last);
    assert(so_far > RATE && so_far < FRAMES / 4 && bl_pb_sound_pos_ms(h) == so_far * 1000 / RATE);
    bl_pb_sound_more(h, wav + wav_len / 4, wav_len / 2);
    while (atomic_load(&last) < so_far + RATE) ma_sleep(1);
    bl_pb_sound_seek_ms(h, 19000);
    while (!bl_pb_sound_waiting(h)) ma_sleep(1);
    assert(bl_pb_sound_pos_ms(h) == 19000);
    bl_pb_sound_more(h, wav + wav_len / 4 + wav_len / 2, wav_len - wav_len / 4 - wav_len / 2);
    while (atomic_load(&last) < FRAMES || !bl_pb_sound_at_end(h)) ma_sleep(1);
    assert(atomic_load(&jumps) == 1);
    bl_pb_sound_close(h);

    /* Seeks, pauses and closes at any moment. */
    srand(7);
    for (int i = 0; i < 40; i++) {
        h = song(wav_len);
        for (int k = 0; k < 10; k++) {
            uint64_t ms = (uint64_t)(rand() % 1900) * 10;
            bl_pb_sound_seek_ms(h, ms);
            uint64_t at = bl_pb_sound_pos_ms(h);
            assert(at >= ms && at < ms + 1000);
            if (k % 4 == 1) bl_pb_sound_pause(h, 0);
            if (k % 4 == 2) bl_pb_sound_play(h, 0);
            ma_sleep((ma_uint32)(rand() % 4));
        }
        bl_pb_sound_close(h);
    }
    /* Songs that follow each other, and some that are taken back or closed while their turn may be coming. */
    h = song(wav_len);
    for (int i = 0; i < 150; i++) {
        uint64_t next = ready(wav_len);
        while (atomic_load(&last) == 0 || atomic_load(&last) > FRAMES / 2) ma_sleep(1);
        if (i % 3 != 0) {
            while (atomic_load(&bl_pb_sound_of(next)->put) < RATE) ma_sleep(1);
            atomic_store(&gap, 0);
            assert(bl_pb_sound_follow(h, next) == MA_SUCCESS);
            bl_pb_sound_seek_ms(h, 19900);
            while (!bl_pb_sound_at_end(h)) { }
            assert(bl_pb_sound_playing(next));
            bl_pb_sound_close(h);
            while (atomic_load(&last) > FRAMES / 2) ma_sleep(1);
            assert(atomic_load(&gap) == 0);
            h = next;
            continue;
        }
        bl_pb_sound_seek_ms(h, 19900);
        assert(bl_pb_sound_follow(h, next) == MA_SUCCESS);
        for (volatile int k = rand() % 2000000; k > 0; k--) { }
        bl_pb_sound_close(i % 2 ? h : next);
        bl_pb_sound_close(i % 2 ? next : h);
        h = song(wav_len);
    }
    bl_pb_sound_close(h);
    atomic_store(&stop, 1);
    ma_thread_wait(&ears);
    bl_pb_engine_close(engine);
    free(wav);
    puts("ahead check: ok");
    return 0;
}
