/* Fable Z1 (2026-11-01): the game's zlib inflate() (089212F4, zlib 1.2.3 as
 * inflateInit_(.., "1.2.3", 0x38) at 08921164 shows) runs as zlib 1.2.3
 * compiled for the Vita instead of recompiled MIPS. At an enemy's appearance
 * the guest decompressed its assets in one frame (fab14: 966 ms, 089212F4 a
 * third of that second's samples).
 *
 * The only caller is the game's compressed file reader (08914ffc's object:
 * 089151a0 read, 089153a8 skip), which owns a standard 56-byte z_stream in
 * guest RAM: next_in, avail_in, total_in, next_out, avail_out, total_out, msg,
 * state, zalloc, zfree, opaque, data_type, adler, reserved. The decoder state
 * lives here, one host z_stream per guest stream, keyed by the guest state
 * pointer the guest inflateInit_ allocated (it stays untouched; the guest
 * inflateEnd frees it as before). A stream is (re)started when the guest's
 * totals are both 0, as after inflateInit_/inflateReset. Input and output are
 * read and written in place in guest RAM; the output's write generation is
 * marked, then the guest z_stream fields are written back. */
/* zlib itself: third_party/zlib123/{adler32,zutil,inftrees,inffast,inflate}.c,
 * compiled apart with the same -DZ_PREFIX -DNO_GZIP (build.py). */
#include "third_party/zlib123/zlib.h"
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/os.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "guest_preemption.h"

/* Z2 (fab38): the game reads its files a few bytes at a time (fab37d: 23639
 * calls for 5.2 MB at a monster's appearance, ~220 bytes each, 15.6 MB/s).
 * zlib's fast decoder needs 258 bytes of output room, so most of those bytes
 * went through the slow one. A small request now inflates into the stream's
 * own 32 KB buffer and is served from it; requests of 4 KB and more with an
 * empty buffer still inflate in place. The guest sees the same bytes, the
 * same totals and the same end; input is consumed earlier (whatever zlib took
 * into the buffer), and adler covers the buffered output too until the end. */
void psp_unimplemented(uint32_t at, const char *what);
void game_inflate_host_report(void);
#define Z1_STREAMS 32
#define Z2_BUF 32768u
#define Z2_DIRECT 4096u
typedef struct { uint32_t state; int live; uint64_t used; z_stream z; unsigned char *buf; uint32_t pos, len; int end; uint32_t head; uint64_t ns; } z1_stream;
static z1_stream z1[Z1_STREAMS];
static uint64_t z1_clock, z1_calls, z1_ns, z1_max_ns, z1_out, z1_starts, z1_evicted_live, z2_buffered, z2_fills;

static z1_stream *z1_find(uint32_t state, int start){
    z1_stream *e = NULL, *victim = NULL;
    for (unsigned i = 0; i < Z1_STREAMS; i++)
        if (z1[i].state == state && z1[i].z.state) { e = &z1[i]; break; }
    /* A new stream takes a free slot, else the least recently used ended one, else the least recently used. */
    for (unsigned i = 0; !e && i < Z1_STREAMS; i++) {
        const z1_stream *c = &z1[i];
        if (!c->z.state) { victim = &z1[i]; break; }
        if (!victim || c->live < victim->live || (c->live == victim->live && c->used < victim->used)) victim = &z1[i];
    }
    if (!e) {
        if (!start) return NULL;   /* a stream begun elsewhere cannot be continued */
        e = victim;
        if (e->z.state) { if (e->live) z1_evicted_live++; inflateEnd(&e->z); }
        unsigned char *buf = e->buf;
        memset(e, 0, sizeof *e); e->buf = buf;
        if (inflateInit(&e->z) != Z_OK) { memset(e, 0, sizeof *e); e->buf = buf; return NULL; }
        e->state = state;
    } else if (start) inflateReset(&e->z);
    if (start) { e->live = 1; e->pos = e->len = 0; e->end = 0; e->head = 0; e->ns = 0; z1_starts++; }
    e->used = ++z1_clock;
    return e;
}

void psp_func_089212F4(void){
    GUEST_PREEMPT_CHECK(0x089212F4u);
    const uint32_t strm = psp_cpu.r[4]; const int flush = (int)psp_cpu.r[5];
    uint32_t g[14];
    if (!strm || psp_mem_read_block(g, strm, sizeof g)) { psp_cpu.r[2] = (uint32_t)Z_STREAM_ERROR; return; }
    if (!g[7]) { psp_cpu.r[2] = (uint32_t)Z_STREAM_ERROR; return; }   /* zlib: no state */
    const int fresh = g[2] == 0 && g[5] == 0;
    z1_stream *e = z1_find(g[7], fresh);
    if (!e) { psp_unimplemented(0x089212F4u, "Z1 inflate of a stream not started natively"); return; }
    unsigned char *in = g[0] && g[1] ? psp_mem_ptr(g[0], g[1]) : NULL;
    unsigned char *out = g[3] && g[4] ? psp_mem_ptr(g[3], g[4]) : NULL;
    if ((g[1] && !in) || (g[4] && !out)) { psp_unimplemented(0x089212F4u, "Z1 inflate buffer outside guest RAM"); return; }
    z_stream *z = &e->z;
    z->next_in = in ? in : (unsigned char *)(g[0] ? "" : NULL); z->avail_in = g[1];
    const uint64_t at = psp_os_mono_ns();
    int ret; uint32_t used, made;
    if (!e->buf && g[4] < Z2_DIRECT) e->buf = malloc(Z2_BUF);
    if (e->pos == e->len && (g[4] >= Z2_DIRECT || !e->buf)) {   /* in place, as Z1 */
        z->next_out = out ? out : (unsigned char *)(g[3] ? (void *)z1 : NULL); z->avail_out = g[4];
        ret = inflate(z, flush);
        used = g[1] - z->avail_in; made = g[4] - z->avail_out;
    } else {   /* Z2: from the stream's buffer, refilled while the request is not met */
        made = 0; ret = Z_OK;
        for (;;) {
            const uint32_t k = e->len - e->pos < g[4] - made ? e->len - e->pos : g[4] - made;
            if (k) { memcpy(out + made, e->buf + e->pos, k); e->pos += k; made += k; }
            if (made == g[4]) { ret = e->end && e->pos == e->len ? Z_STREAM_END : Z_OK; break; }
            if (e->end) { ret = Z_STREAM_END; break; }
            e->pos = e->len = 0;
            if (g[4] - made >= Z2_DIRECT) {   /* the rest of a big request: in place */
                z->next_out = out + made; z->avail_out = g[4] - made;
                ret = inflate(z, flush);
                made = g[4] - z->avail_out;
                break;
            }
            z->next_out = e->buf; z->avail_out = Z2_BUF;
            const int r = inflate(z, flush == Z_FINISH ? Z_NO_FLUSH : flush);
            e->len = Z2_BUF - z->avail_out; z2_fills++;
            if (r == Z_STREAM_END) e->end = 1;
            else if (r < 0 && r != Z_BUF_ERROR) { ret = r; break; }
            else if (!e->len) break;   /* the input is used up */
        }
        used = g[1] - z->avail_in; z2_buffered++;
        if (!made && !used && ret == Z_OK) ret = Z_BUF_ERROR;
    }
    const uint64_t ns = psp_os_mono_ns() - at;
    if (made) psp_mem_mark_write(g[3], made);
    g[0] += used; g[1] = z->avail_in; g[2] += used;
    g[3] += made; g[4] -= made; g[5] += made;   /* the guest's room, not the Z2 buffer's (fab38 crash) */
    if (ret < 0 && ret != Z_BUF_ERROR) g[6] = 0;   /* the message is a host string */
    g[11] = (uint32_t)z->data_type; g[12] = (uint32_t)z->adler;
    psp_mem_write_block(strm, g, sizeof g);
    /* fab38: one line per finished stream (an FNV hash of its first 256 input
     * bytes, sizes, inflate time): shows whether a monster's appearance
     * decompresses the same files again. At most 4000 lines. */
    if (fresh && in && !e->head) { uint32_t h = 2166136261u; for (uint32_t i = 0; i < used && i < 256u; i++) h = (h ^ in[i]) * 16777619u; e->head = h | 1u; }
    e->ns += ns;
    if (ret == Z_STREAM_END && e->live) {
        static unsigned lines;
        if (lines++ < 4000) fprintf(stderr, "INFLATE STREAM t_ms=%llu head=%08X in=%u out=%u ms=%.2f\n", (unsigned long long)(at / 1000000u), (unsigned)e->head, (unsigned)g[2], (unsigned)g[5], e->ns / 1e6);
    }
    if (ret == Z_STREAM_END || (ret < 0 && ret != Z_BUF_ERROR)) e->live = 0;
    z1_calls++; z1_ns += ns; if (ns > z1_max_ns) z1_max_ns = ns; z1_out += made;
    psp_cpu.r[2] = (uint32_t)ret;
    static uint64_t reported; if (at - reported >= 5000000000ull) { reported = at; game_inflate_host_report(); }
}

void game_inflate_host_report(void){
    if (!z1_calls) return;
    fprintf(stderr, "INFLATE HOST calls=%llu output_bytes=%llu wall_ms=%.3f max_ms=%.3f starts=%llu evicted_live=%llu buffered=%llu fills=%llu\n",
            (unsigned long long)z1_calls, (unsigned long long)z1_out, z1_ns / 1e6, z1_max_ns / 1e6,
            (unsigned long long)z1_starts, (unsigned long long)z1_evicted_live, (unsigned long long)z2_buffered, (unsigned long long)z2_fills);
    z1_calls = z1_ns = z1_max_ns = z1_out = z2_buffered = z2_fills = 0;
}
