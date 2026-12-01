/* One process-wide reader. Only it reads/seeks/closes PCM files after open.
 * 512 KiB = 2.97 s of stereo s16 / 44100 Hz, plus a 64 KiB loop landing cache.
 * The consumer never falls back to card I/O. A timed-out whole decode is
 * retried without consuming bytes; SIZE_MAX is deliberately not a short read.
 * File open/size discovery remain at set_data to preserve its failure code. */
#include <psprecomp/os.h>
#include <stdlib.h>
#include <limits.h>
#define PCM_RING_BYTES (512u * 1024u)
#define PCM_CHUNK_BYTES (64u * 1024u)
#define PCM_WAIT_NS 2000000ull
#define PCM_TRACKS 6
#ifndef PCM_READ_AHEAD_READ
#define PCM_READ_AHEAD_READ fread
#endif

typedef struct pcm_stream {
    FILE *file;
    uint64_t size, pos, base, loop_start;
    uint32_t have, generation, loop_bytes;
    int open, error, loop_ready;
    struct pcm_stream *next;
    unsigned char ring[PCM_RING_BYTES], loop_head[PCM_CHUNK_BYTES];
} pcm_stream;
typedef struct pcm_read_stats {
    uint64_t calls, samples, waits, timeouts, wait_max_us, read_max_us;
    uint32_t min_fill;
} pcm_read_stats;
static pcm_stream *pcm_tracks[PCM_TRACKS], *pcm_retired;
static psp_os_mutex pcm_lock = PSP_OS_MUTEX_INIT;
static psp_os_cond pcm_wake = PSP_OS_COND_INIT, pcm_ready = PSP_OS_COND_INIT;
static psp_os_thread pcm_thread;
static int pcm_started, pcm_stopping;
#ifdef PCM_READ_AHEAD_TEST
static int pcm_reader_busy;
#endif
static unsigned pcm_next_track;
static pcm_read_stats pcm_stats = {.min_fill = UINT_MAX};

static void pcm_ring_copy(pcm_stream *s, uint64_t at, void *buffer, uint32_t n, int into_ring) {
    unsigned char *p = buffer;
    while (n) {
        uint32_t offset = (uint32_t)(at % PCM_RING_BYTES);
        uint32_t k = PCM_RING_BYTES - offset;
        if (k > n) k = n;
        if (into_ring) memcpy(s->ring + offset, p, k);
        else memcpy(p, s->ring + offset, k);
        at += k; p += k; n -= k;
    }
}

static void pcm_reader_main(void *unused) {
    unsigned char chunk[PCM_CHUNK_BYTES];
    (void)unused;
    psp_os_lock(&pcm_lock);
    for (;;) {
        /* Deferred close: release never waits for an in-flight card read.
         * The single reader owns the selected stream until it locks again. */
        if (pcm_retired) {
            pcm_stream *s = pcm_retired; pcm_retired = s->next;
#ifdef PCM_READ_AHEAD_TEST
            pcm_reader_busy = 1;
#endif
            psp_os_unlock(&pcm_lock);
            fclose(s->file); free(s);
            psp_os_lock(&pcm_lock);
#ifdef PCM_READ_AHEAD_TEST
            pcm_reader_busy = 0; psp_os_cond_broadcast(&pcm_ready);
#endif
            continue;
        }
        pcm_stream *s = NULL;
        for (unsigned step = 0; step < PCM_TRACKS; ++step) {
            unsigned slot = (pcm_next_track + step) % PCM_TRACKS;
            pcm_stream *c = pcm_tracks[slot];
            if (c && !c->error &&
                ((c->have < PCM_RING_BYTES && c->base + c->have < c->size) ||
                 (!c->loop_ready && c->loop_bytes))) {
                s = c; pcm_next_track = (slot + 1) % PCM_TRACKS; break;
            }
        }
        if (!s) {
            if (pcm_stopping) break;
            psp_os_cond_wait(&pcm_wake, &pcm_lock); continue;
        }
        /* Get a first playable chunk before warming a loop's landing cache. */
        int loop = !s->loop_ready && s->loop_bytes && s->have >= PCM_CHUNK_BYTES;
        if (s->base + s->have >= s->size && !s->loop_ready && s->loop_bytes) loop = 1;
        uint64_t at = loop ? s->loop_start : s->base + s->have;
        uint32_t len = loop ? s->loop_bytes : PCM_RING_BYTES - s->have;
        if (len > PCM_CHUNK_BYTES) len = PCM_CHUNK_BYTES;
        if (len > s->size - at) len = (uint32_t)(s->size - at);
        uint32_t generation = s->generation;
#ifdef PCM_READ_AHEAD_TEST
        pcm_reader_busy = 1;
#endif
        psp_os_unlock(&pcm_lock);
        uint64_t begin = psp_os_mono_ns();
        size_t got = 0;
        if (fseek(s->file, (long)at, SEEK_SET) == 0)
            got = PCM_READ_AHEAD_READ(chunk, 1, len, s->file);
        uint64_t elapsed = (psp_os_mono_ns() - begin) / 1000;
        psp_os_lock(&pcm_lock);
#ifdef PCM_READ_AHEAD_TEST
        pcm_reader_busy = 0;
#endif
        if (elapsed > pcm_stats.read_max_us) pcm_stats.read_max_us = elapsed;
        if (s->open && (loop || s->generation == generation)) {
            if (loop) {
                if (got == len) { memcpy(s->loop_head, chunk, len); s->loop_ready = 1; }
                else s->loop_ready = -1; /* speculative cache failure is not a decode error */
            } else if (s->base + s->have == at) {
                pcm_ring_copy(s, at, chunk, (uint32_t)got, 1);
                s->have += (uint32_t)got;
                if (got != len) s->error = 1; /* never turn an I/O error into EOF */
            }
        }
        psp_os_cond_broadcast(&pcm_ready);
    }
    psp_os_unlock(&pcm_lock);
}

static pcm_stream *pcm_stream_open(const char *path, uint64_t loop_start, int has_loop) {
    pcm_stream *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->file = fopen(path, "rb");
    if (!s->file) { free(s); return NULL; }
    if (fseek(s->file, 0, SEEK_END) != 0) { fclose(s->file); free(s); return NULL; }
    long end = ftell(s->file);
    if (end < 0) { fclose(s->file); free(s); return NULL; }
    s->size = (uint64_t)end; s->loop_start = loop_start;
    if (has_loop && loop_start < s->size) {
        uint64_t n = s->size - loop_start;
        s->loop_bytes = (uint32_t)(n < PCM_CHUNK_BYTES ? n : PCM_CHUNK_BYTES);
    }
    psp_os_lock(&pcm_lock);
    int slot = -1;
    for (int i = 0; i < PCM_TRACKS; ++i) if (!pcm_tracks[i]) { slot = i; break; }
    if (slot >= 0 && !pcm_started) {
        psp_os_cond_use_monotonic(&pcm_wake); psp_os_cond_use_monotonic(&pcm_ready);
        /* os_vita binds runtime threads to CPU0|CPU2, leaving CPU1 to render. */
        if (psp_os_thread_start(&pcm_thread, pcm_reader_main, NULL, 128u * 1024u)) slot = -1;
        else pcm_started = 1;
    }
    if (slot >= 0) { s->open = 1; pcm_tracks[slot] = s; psp_os_cond_broadcast(&pcm_wake); }
    psp_os_unlock(&pcm_lock);
    if (slot < 0) { fclose(s->file); free(s); return NULL; }
    return s;
}

/* Called with pcm_lock. A timeout can leave a speculative window elsewhere
 * while the consumer cursor is rolled back. Reuse it on an identical retry. */
static void pcm_window_seek(pcm_stream *s, uint64_t off) {
    s->pos = off;
    if (off < s->base || off > s->base + s->have) {
        s->base = off; s->have = 0; ++s->generation; s->error = 0;
        if (off == s->loop_start && s->loop_ready == 1) {
            pcm_ring_copy(s, off, s->loop_head, s->loop_bytes, 1);
            s->have = s->loop_bytes;
        }
    }
    psp_os_cond_broadcast(&pcm_wake);
}
static void pcm_stream_seek(pcm_stream *s, uint64_t off) {
    psp_os_lock(&pcm_lock);
    pcm_window_seek(s, off);
    psp_os_unlock(&pcm_lock);
}
static void pcm_stream_restore_cursor(pcm_stream *s, uint64_t off) {
    psp_os_lock(&pcm_lock); s->pos = off; psp_os_unlock(&pcm_lock);
}

static size_t pcm_stream_read(pcm_stream *s, void *dst, size_t elem, size_t count) {
    if (!elem || count > SIZE_MAX / elem || elem * count > PCM_RING_BYTES) return 0;
    psp_os_lock(&pcm_lock);
    if (s->pos < s->base || s->pos > s->base + s->have) pcm_window_seek(s, s->pos);
    uint32_t want = (uint32_t)(elem * count);
    if (s->pos >= s->size) want = 0;
    else if (want > s->size - s->pos) want = (uint32_t)(s->size - s->pos);
    uint32_t available = (uint32_t)(s->base + s->have - s->pos);
    if (available < pcm_stats.min_fill) pcm_stats.min_fill = available;
    if (available < want && !s->error) {
        uint64_t begin = psp_os_mono_ns(), deadline = begin + PCM_WAIT_NS;
        ++pcm_stats.waits;
        do {
            psp_os_cond_broadcast(&pcm_wake);
            psp_os_cond_wait_until(&pcm_ready, &pcm_lock, deadline);
            available = (uint32_t)(s->base + s->have - s->pos);
        } while (available < want && !s->error && psp_os_mono_ns() < deadline);
        uint64_t elapsed = (psp_os_mono_ns() - begin) / 1000;
        if (elapsed > pcm_stats.wait_max_us) pcm_stats.wait_max_us = elapsed;
        if (available < want && !s->error) {
            ++pcm_stats.timeouts;
            psp_os_unlock(&pcm_lock); return SIZE_MAX;
        }
    }
    if (want > available) {
        want = available; /* real short read, retain legacy cursor */
        s->error = 0; /* next call may retry a transient read failure, as fread does */
    }
    pcm_ring_copy(s, s->pos, dst, want, 0);
    s->pos += want; s->have -= (uint32_t)(s->pos - s->base); s->base = s->pos;
    psp_os_cond_broadcast(&pcm_wake);
    psp_os_unlock(&pcm_lock);
    return want / elem;
}

static void pcm_stream_close(pcm_stream *s) {
    psp_os_lock(&pcm_lock);
    for (int i = 0; i < PCM_TRACKS; ++i) if (pcm_tracks[i] == s) pcm_tracks[i] = NULL;
    s->open = 0; s->next = pcm_retired; pcm_retired = s;
    psp_os_cond_broadcast(&pcm_wake);
    psp_os_unlock(&pcm_lock);
}

static void pcm_decode_begin(void) {
    psp_os_lock(&pcm_lock); ++pcm_stats.calls; psp_os_unlock(&pcm_lock);
}
static void pcm_decode_samples(uint32_t n) {
    psp_os_lock(&pcm_lock); pcm_stats.samples += n; psp_os_unlock(&pcm_lock);
}
static void pcm_decode_report(int force) {
    psp_os_lock(&pcm_lock);
    if (!force && pcm_stats.calls < 1024) { psp_os_unlock(&pcm_lock); return; }
    pcm_read_stats stats = pcm_stats;
    pcm_stats = (pcm_read_stats){.min_fill = UINT_MAX};
    psp_os_unlock(&pcm_lock);
    /* Never print while holding the ring lock. Device stderr is LOG126 queued. */
    fprintf(stderr, "PERF ATRAC218 calls=%llu samples=%llu min_fill_bytes=%u waits=%llu timeouts=%llu wait_max_us=%llu reader_read_max_us=%llu\n",
        (unsigned long long)stats.calls, (unsigned long long)stats.samples,
        stats.min_fill == UINT_MAX ? 0 : stats.min_fill,
        (unsigned long long)stats.waits, (unsigned long long)stats.timeouts,
        (unsigned long long)stats.wait_max_us, (unsigned long long)stats.read_max_us);
}

#ifdef PCM_READ_AHEAD_TEST
static void pcm_reader_quiesce(void) {
    psp_os_lock(&pcm_lock);
    while (pcm_retired || pcm_reader_busy) psp_os_cond_wait(&pcm_ready, &pcm_lock);
    psp_os_unlock(&pcm_lock);
}
/* Desktop fixture only. All active streams must be released first. */
static void pcm_reader_shutdown(void) {
    psp_os_lock(&pcm_lock); pcm_stopping = 1; psp_os_cond_broadcast(&pcm_wake); psp_os_unlock(&pcm_lock);
    if (pcm_started) psp_os_thread_join(&pcm_thread);
}
#endif
