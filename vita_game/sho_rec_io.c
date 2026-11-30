/* Bench stand recorders: one memory block outside the heap, a write ring and
 * the writer thread (bench/sho_rec_io.h). Platform-neutral core; the Vita
 * calls (sceKernelAllocMemBlock, the thread on CPU2, sceIo*) are behind
 * __vita__, host tests get malloc, stdio and no thread. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "bench/sho_rec_io.h"
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include "thread183.h"
#endif

enum { OP_DATA = 1, OP_OPEN = 2, OP_CLOSE = 3, OP_EXT = 4, OP_PAD = 5 };
typedef struct { uint32_t op, file, bytes, serial; } rio_rec;   /* + payload padded to 4 */
typedef struct { const void *p; _Atomic uint32_t *release; uint32_t n, value; } rio_ext;

static struct {
    uint8_t *block; uint32_t block_bytes, used;
    uint8_t *ring; uint32_t ring_bytes;
    _Atomic uint64_t head, tail;               /* head: producer (committed), tail: writer */
    uint64_t reserve_at;                       /* producer: position of the open reservation */
    uint32_t reserve_file, reserve_kind, reserve_tag;
    atomic_flag lock;
    uint8_t *stage[RIO_FILES]; uint32_t staged[RIO_FILES];
#ifdef __vita__
    SceUID uid, fd[RIO_FILES], thread;
#else
    FILE *fd[RIO_FILES];
#endif
    uint32_t open_serial[RIO_FILES];           /* producer: OPENs queued */
    _Atomic uint32_t failed_serial[RIO_FILES]; /* writer: the OPEN serial whose file failed (0 none) */
    uint32_t writer_serial[RIO_FILES];         /* writer: serial of the file it has open */
    _Atomic uint64_t written[RIO_FILES];
    uint64_t queued[RIO_FILES];
    uint32_t files_opened[RIO_FILES], drops, waits, wait_ms, ring_high;
    uint64_t drop_until;                       /* after a timed-out wait: drop at once for a second (a stalled card must not freeze every frame) */
    _Atomic uint32_t write_errors;
    int ready;
} IO;

static uint32_t al4(uint32_t n){ return (n + 3u) & ~3u; }

/* ---- platform ----------------------------------------------------------------------- */
#ifdef __vita__
static uint64_t now_us(void){ return sceKernelGetProcessTimeWide(); }
static void nap(void){ sceKernelDelayThread(500); }
static int f_open(int file, const char *path){
    IO.fd[file] = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    return IO.fd[file] >= 0;
}
static int f_write(int file, const void *p, uint32_t n){
    const uint8_t *c = (const uint8_t *)p;
    while (n) {
        const int w = sceIoWrite(IO.fd[file], c, n);
        if (w <= 0) return 0;
        c += w; n -= (uint32_t)w;
    }
    return 1;
}
static void f_close(int file){ if (IO.fd[file] >= 0) sceIoClose(IO.fd[file]); IO.fd[file] = -1; }
static int f_is_open(int file){ return IO.fd[file] >= 0; }
#else
static uint64_t now_us(void){ return 0; }
static void nap(void){ rio_pump(); }
static int f_open(int file, const char *path){ IO.fd[file] = fopen(path, "wb"); return IO.fd[file] != NULL; }
static int f_write(int file, const void *p, uint32_t n){ return fwrite(p, 1, n, IO.fd[file]) == n; }
static void f_close(int file){ if (IO.fd[file]) fclose(IO.fd[file]); IO.fd[file] = NULL; }
static int f_is_open(int file){ return IO.fd[file] != NULL; }
#endif

/* ---- the writer ------------------------------------------------------------------------ */
static void w_fail(int file){
    atomic_store_explicit(&IO.failed_serial[file], IO.writer_serial[file] ? IO.writer_serial[file] : 1u, memory_order_relaxed);
    atomic_fetch_add_explicit(&IO.write_errors, 1, memory_order_relaxed);
}
static void w_flush(int file){
    if (!IO.staged[file]) return;
    if (f_is_open(file)) {
        if (!f_write(file, IO.stage[file], IO.staged[file])) w_fail(file);
        else atomic_fetch_add_explicit(&IO.written[file], IO.staged[file], memory_order_relaxed);
    }
    IO.staged[file] = 0;
}
static void w_append(int file, const uint8_t *p, uint32_t n){
    while (n) {
        uint32_t room = RIO_STAGE_BYTES - IO.staged[file];
        if (!room) { w_flush(file); room = RIO_STAGE_BYTES; }
        const uint32_t k = n < room ? n : room;
        memcpy(IO.stage[file] + IO.staged[file], p, k);
        IO.staged[file] += k; p += k; n -= k;
    }
}
/* One record at the tail; 0 = the ring is empty. */
static int w_step(void){
    const uint64_t tail = atomic_load_explicit(&IO.tail, memory_order_relaxed);
    const uint64_t head = atomic_load_explicit(&IO.head, memory_order_acquire);
    if (tail == head) {
        for (int f = 0; f < RIO_FILES; f++) w_flush(f);   /* idle: what is staged goes to the card */
        return 0;
    }
    const uint32_t at = (uint32_t)(tail % IO.ring_bytes);
    if (IO.ring_bytes - at < sizeof(rio_rec)) {   /* a ring end too short for a header: padding */
        atomic_store_explicit(&IO.tail, tail + (IO.ring_bytes - at), memory_order_release);
        return 1;
    }
    rio_rec r; memcpy(&r, IO.ring + at, sizeof r);
    const uint8_t *payload = IO.ring + at + sizeof r;
    uint64_t next = tail + sizeof r + al4(r.bytes);
    const int f = (int)(r.file < RIO_FILES ? r.file : 0);
    switch (r.op) {
    case OP_PAD: next = tail + (IO.ring_bytes - at); break;
    case OP_DATA: if (f_is_open(f)) w_append(f, payload, r.bytes); break;
    case OP_OPEN:
        w_flush(f); f_close(f);
        IO.writer_serial[f] = r.serial;
        if (!f_open(f, (const char *)payload)) {
            w_fail(f);
            fprintf(stderr, "REC IO open_failed file=%s\n", (const char *)payload);
        }
        break;
    case OP_CLOSE: w_flush(f); f_close(f); break;
    case OP_EXT: {
        rio_ext e; memcpy(&e, payload, sizeof e);
        w_flush(f);
        if (f_is_open(f)) {
            if (!f_write(f, e.p, e.n)) w_fail(f);
            else atomic_fetch_add_explicit(&IO.written[f], e.n, memory_order_relaxed);
        }
        if (e.release) atomic_store_explicit(e.release, e.value, memory_order_release);
        break;
    }
    default: break;
    }
    atomic_store_explicit(&IO.tail, next, memory_order_release);
    return 1;
}
void rio_pump(void){ if (IO.ready) while (w_step()) {} }
#ifdef __vita__
static int w_thread(SceSize args, void *argp){
    (void)args; (void)argp;
    for (;;) if (!w_step()) sceKernelDelayThread(2000);
    return 0;
}
#endif

/* ---- memory ----------------------------------------------------------------------------- */
int rio_ready(void){ return IO.ready; }
uint32_t rio_block_bytes(void){ return IO.block_bytes; }
void *rio_alloc(uint32_t bytes){
    if (!IO.block) return NULL;
    const uint32_t at = (IO.used + 15u) & ~15u;
    if (at > IO.block_bytes || bytes > IO.block_bytes - at) return NULL;
    IO.used = at + bytes;
    memset(IO.block + at, 0, bytes);
    return IO.block + at;
}
int rio_init(uint32_t need){
    if (IO.ready) return 1;
    const uint32_t bytes = (RIO_RING_BYTES + RIO_FILES * RIO_STAGE_BYTES + need + 64u * 1024u + 0xFFFFFu) & ~0xFFFFFu;
#ifdef __vita__
    IO.uid = sceKernelAllocMemBlock("sho_rec", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, bytes, NULL);
    if (IO.uid < 0) { fprintf(stderr, "REC MEM alloc_failed bytes=%u rc=%08X\n", (unsigned)bytes, (unsigned)IO.uid); return 0; }
    void *base = NULL;
    if (sceKernelGetMemBlockBase(IO.uid, &base) < 0 || !base) { sceKernelFreeMemBlock(IO.uid); IO.uid = -1; return 0; }
    IO.block = (uint8_t *)base;
    for (int f = 0; f < RIO_FILES; f++) IO.fd[f] = -1;
#else
    IO.block = (uint8_t *)malloc(bytes);
    if (!IO.block) return 0;
#endif
    IO.block_bytes = bytes; IO.used = 0;
    IO.ring_bytes = RIO_RING_BYTES;
    IO.ring = (uint8_t *)rio_alloc(RIO_RING_BYTES);
    for (int f = 0; f < RIO_FILES; f++) IO.stage[f] = (uint8_t *)rio_alloc(RIO_STAGE_BYTES);
    atomic_flag_clear(&IO.lock);
    IO.ready = 1;
#ifdef __vita__
    /* rec2: 0x10000120 was refused on the device (0x80028023); 0x10000110 is what sho_report uses */
    IO.thread = sho_thread183_create("sho_rec_io", w_thread, 0x10000110, 0x4000, SCE_KERNEL_CPU_MASK_USER_2);
    const int started = IO.thread >= 0 ? sceKernelStartThread(IO.thread, 0, NULL) : IO.thread;
    if (started < 0) {
        fprintf(stderr, "REC MEM writer_thread_failed rc=%08X\n", (unsigned)started);
        if (IO.thread >= 0) sceKernelDeleteThread(IO.thread);
        IO.thread = -1;
        sceKernelFreeMemBlock(IO.uid); IO.uid = -1;   /* rec2: give the block back, a retry must not stack another 25 MB */
        IO.block = NULL; IO.block_bytes = 0; IO.used = 0; IO.ring = NULL;
        for (int f = 0; f < RIO_FILES; f++) IO.stage[f] = NULL;
        IO.ready = 0; return 0;
    }
#endif
    fprintf(stderr, "REC MEM block=sho_rec bytes=%u ring=%u staging=%u need=%u\n", (unsigned)bytes, (unsigned)RIO_RING_BYTES,
            (unsigned)(RIO_FILES * RIO_STAGE_BYTES), (unsigned)need);
    return 1;
}

/* ---- the producer ------------------------------------------------------------------------- */
#ifdef __vita__
static void lock(void){ while (atomic_flag_test_and_set_explicit(&IO.lock, memory_order_acquire)) {} }
static void unlock(void){ atomic_flag_clear_explicit(&IO.lock, memory_order_release); }
#else
/* Host: no writer thread; by default every record is written at once (as an
 * idle writer would), a test clears this to make the ring fill and wrap. */
int rio_host_autopump = 1;
static int pumping;
static void lock(void){ while (atomic_flag_test_and_set_explicit(&IO.lock, memory_order_acquire)) {} }
static void unlock(void){
    atomic_flag_clear_explicit(&IO.lock, memory_order_release);
    if (rio_host_autopump && !pumping) { pumping = 1; rio_pump(); pumping = 0; }
}
#endif
/* Contiguous room for `total` bytes at the head (a PAD record fills the end of
 * the ring when needed); waits for the writer. Returns the ring position, or
 * ~0 when it gave up (the caller drops). Under the lock. */
static uint64_t room(uint32_t total){
    if (total + sizeof(rio_rec) > IO.ring_bytes / 2u) return ~0ull;
    uint64_t start = 0; int waited = 0;
    for (;;) {
        const uint64_t head = atomic_load_explicit(&IO.head, memory_order_relaxed);
        const uint64_t tail = atomic_load_explicit(&IO.tail, memory_order_acquire);
        const uint32_t at = (uint32_t)(head % IO.ring_bytes), end = IO.ring_bytes - at;
        const uint64_t need = end < total ? (uint64_t)end + total : total;
        if (IO.ring_bytes - (head - tail) >= need) {
            if (end < total) {   /* pad to the end; the record starts at 0 */
                const rio_rec pad = { OP_PAD, 0, 0, 0 };
                if (end >= sizeof pad) memcpy(IO.ring + at, &pad, sizeof pad);
                atomic_store_explicit(&IO.head, head + end, memory_order_release);
                continue;
            }
            const uint32_t fill = (uint32_t)(head - tail) + total;
            if (fill > IO.ring_high) IO.ring_high = fill;
            if (waited) { IO.waits++; IO.wait_ms += (uint32_t)((now_us() - start) / 1000u); }
            return head;
        }
        if (!waited) { waited = 1; start = now_us(); }
#ifdef __vita__
        if (now_us() < IO.drop_until) { IO.drops++; return ~0ull; }
        if (now_us() - start > RIO_WAIT_US) { IO.drops++; IO.waits++; IO.wait_ms += RIO_WAIT_US / 1000u; IO.drop_until = now_us() + 1000000u; return ~0ull; }
#endif
        nap();
    }
}
/* The PAD record of a ring end shorter than a record header: the writer must
 * still skip it, so rio_rec headers never straddle; room() guarantees records
 * start where a header fits or at 0. */
static int put_rec(uint32_t op, int file, const void *a, uint32_t na, const void *b, uint32_t nb){
    if (!IO.ready) return 0;
    lock();
    const uint32_t total = (uint32_t)sizeof(rio_rec) + al4(na + nb);
    const uint64_t head = room(total);
    if (head == ~0ull) { unlock(); return 0; }
    uint8_t *p = IO.ring + head % IO.ring_bytes;
    const rio_rec r = { op, (uint32_t)file, na + nb, IO.open_serial[file] };
    memcpy(p, &r, sizeof r);
    if (na) memcpy(p + sizeof r, a, na);
    if (nb) memcpy(p + sizeof r + na, b, nb);
    if (al4(na + nb) > na + nb) memset(p + sizeof r + na + nb, 0, al4(na + nb) - (na + nb));
    atomic_store_explicit(&IO.head, head + total, memory_order_release);
    unlock();
    return 1;
}
void rio_open(int file, const char *path){
    if (!IO.ready || file < 0 || file >= RIO_FILES) return;
    IO.open_serial[file]++; IO.files_opened[file]++;
    put_rec(OP_OPEN, file, path, (uint32_t)strlen(path) + 1u, NULL, 0);
}
void rio_close(int file){ if (IO.ready && file >= 0 && file < RIO_FILES) put_rec(OP_CLOSE, file, NULL, 0, NULL, 0); }
int rio_write(int file, const void *a, uint32_t na, const void *b, uint32_t nb){
    if (file < 0 || file >= RIO_FILES) return 0;
    const int ok = put_rec(OP_DATA, file, a, na, b, nb);
    if (ok) IO.queued[file] += na + nb;
    return ok;
}
uint32_t rio_chunk(int file, uint32_t kind, uint32_t tag, const void *a, uint32_t na, const void *b, uint32_t nb){
    uint8_t *p = (uint8_t *)rio_chunk_begin(file, kind, tag, na + nb);
    if (!p) return 0;
    if (na) memcpy(p, a, na);
    if (nb) memcpy(p + na, b, nb);
    return rio_chunk_commit(na + nb);
}
void *rio_chunk_begin(int file, uint32_t kind, uint32_t tag, uint32_t max_payload){
    if (!IO.ready || file < 0 || file >= RIO_FILES) return NULL;
    lock();
    const uint32_t total = (uint32_t)sizeof(rio_rec) + 12u + al4(max_payload);
    const uint64_t head = room(total);
    if (head == ~0ull) { unlock(); return NULL; }
    IO.reserve_at = head; IO.reserve_file = (uint32_t)file; IO.reserve_kind = kind; IO.reserve_tag = tag;
    return IO.ring + head % IO.ring_bytes + sizeof(rio_rec) + 12u;   /* lock held until the commit */
}
uint32_t rio_chunk_commit(uint32_t payload){
    uint8_t *p = IO.ring + IO.reserve_at % IO.ring_bytes;
    const uint32_t padded = al4(payload);
    if (padded > payload) memset(p + sizeof(rio_rec) + 12u + payload, 0, padded - payload);
    const rio_rec r = { OP_DATA, IO.reserve_file, 12u + padded, IO.open_serial[IO.reserve_file] };
    const uint32_t c[3] = { IO.reserve_kind, padded, IO.reserve_tag };
    memcpy(p, &r, sizeof r); memcpy(p + sizeof r, c, sizeof c);
    atomic_store_explicit(&IO.head, IO.reserve_at + sizeof r + 12u + padded, memory_order_release);
    IO.queued[IO.reserve_file] += 12u + padded;
    unlock();
    return 12u + padded;
}
int rio_write_external(int file, const void *p, uint32_t n, _Atomic uint32_t *release, uint32_t release_value){
    const rio_ext e = { p, release, n, release_value };
    const int ok = put_rec(OP_EXT, file, &e, sizeof e, NULL, 0);
    if (ok) IO.queued[file] += n;
    else if (release) atomic_store_explicit(release, release_value, memory_order_release);   /* never keep the slot */
    return ok;
}
int rio_flush_wait(uint32_t max_us){
    if (!IO.ready) return 1;
#ifdef __vita__
    const uint64_t t = now_us();
    while (atomic_load_explicit(&IO.tail, memory_order_acquire) != atomic_load_explicit(&IO.head, memory_order_acquire)) {
        if (now_us() - t > max_us) return 0;
        sceKernelDelayThread(1000);
    }
    return 1;
#else
    (void)max_us; rio_pump(); return 1;
#endif
}
int rio_failed(int file){
    if (file < 0 || file >= RIO_FILES) return 0;
    const uint32_t s = atomic_load_explicit(&IO.failed_serial[file], memory_order_relaxed);
    return s && s == IO.open_serial[file];
}
void rio_stats_read(rio_stats *s){
    memset(s, 0, sizeof *s);
    for (int f = 0; f < RIO_FILES; f++) {
        s->queued[f] = IO.queued[f];
        s->written[f] = atomic_load_explicit(&IO.written[f], memory_order_relaxed);
        s->files_opened[f] = IO.files_opened[f];
    }
    s->drops = IO.drops; s->waits = IO.waits; s->wait_ms = IO.wait_ms;
    s->write_errors = atomic_load_explicit(&IO.write_errors, memory_order_relaxed);
    s->ring_bytes = IO.ring_bytes; s->ring_high = IO.ring_high; s->block_bytes = IO.block_bytes; s->used_bytes = IO.used;
}
