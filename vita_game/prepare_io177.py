"""Claude 177 (c76): sceIoReadAsync on an I/O worker for the Vita build.

Applied to repo/src/hle/iofilemgr.c at build time; active with
-DPSPRECOMP_ASYNC_READ. See the comment block it inserts for the contract."""

PAIRS = [
    ('    /* Written since it was opened, so closing it flushes (see io_park). */\n    int      dirty;\n} io_file;\n',
     '    /* Written since it was opened, so closing it flushes (see io_park). */\n    int      dirty;\n    /* Claude 177 (PSPRECOMP_ASYNC_READ): an sceIoReadAsync still reading on\n     * the I/O worker, and the guest destination it will be placed at. */\n    int      async_read;\n    uint32_t async_dst;\n} io_file;\n'),
    ('}\n\nstatic io_file *fd_arg(void) {\n    int32_t fd = (int32_t)psp_arg(0) - 3;\n    if (fd < 0 || fd >= MAX_FILES || !g_file[fd].used) return NULL;',
     '}\n\nstatic void io_async_finish(io_file *h);\n/* The descriptor without completing an asynchronous read still running:\n * only poll and wait, which decide that themselves (Claude 177). */\nstatic io_file *fd_arg_peek(void) {\n    int32_t fd = (int32_t)psp_arg(0) - 3;\n    if (fd < 0 || fd >= MAX_FILES || !g_file[fd].used) return NULL;'),
    ('    if (fd < 0 || fd >= MAX_FILES || !g_file[fd].used) return NULL;\n    return &g_file[fd];\n}\n',
     '    if (fd < 0 || fd >= MAX_FILES || !g_file[fd].used) return NULL;\n    return &g_file[fd];\n}\nstatic io_file *fd_arg(void) {\n    io_file *h = fd_arg_peek();\n    if (h) io_async_finish(h);\n    return h;\n}\n'),
    ('#define SCE_ERROR_NOASYNC  0x8002032Au\n\nstatic void async_done(io_file *h, int64_t value) {\n    h->result = value;',
     "#define SCE_ERROR_NOASYNC  0x8002032Au\n\n#if defined(PSPRECOMP_ASYNC_READ)\n/* Claude 177: sceIoReadAsync really asynchronous. The host read can take\n * 150 ms on the Vita's card; done inside the call it stalled every guest\n * thread. The worker owns only the descriptor's host FILE and a private\n * buffer -- never guest memory, never psp_cpu -- and the guest's thread\n * places the bytes when it collects the result (poll, wait) or before any\n * other call touches that descriptor. A wait that finds the read still\n * running sleeps the calling guest thread, so the others keep running, as\n * on the PSP. Results, positions and errors are the synchronous read's. */\n#include <psprecomp/os.h>\ntypedef struct { FILE *f; uint64_t offset; uint32_t size; uint8_t *buffer; size_t got; int queued, done; } io_async_job;\nstatic io_async_job g_async_job[MAX_FILES];\nstatic psp_os_mutex g_async_lock;static psp_os_cond g_async_cond=PSP_OS_COND_INIT;\nstatic psp_os_thread g_async_thread;static int g_async_started;\nstatic uint64_t g_async_reads,g_async_waits,g_async_sleeps,g_async_bytes,g_async_read_ns,g_async_max_ns;\nstatic uint32_t g_async_poll200,g_async_busy200,g_async_ready200;\nstatic void io_async_worker(void *unused) {\n    (void)unused;\n    for (;;) {\n        psp_os_lock(&g_async_lock);\n        int k = -1;\n        for (;;) {\n            for (int i = 0; i < MAX_FILES && k < 0; i++) if (g_async_job[i].queued) k = i;\n            if (k >= 0) break;\n            psp_os_cond_wait(&g_async_cond, &g_async_lock);\n        }\n        io_async_job j = g_async_job[k];g_async_job[k].queued = 0;\n        psp_os_unlock(&g_async_lock);\n        size_t got = 0;const uint64_t at = psp_os_mono_ns();\n        if (fseeko(j.f, (off_t)j.offset, SEEK_SET) == 0) got = fread(j.buffer, 1, j.size, j.f);\n        const uint64_t ns = psp_os_mono_ns() - at;\n        psp_os_lock(&g_async_lock);\n        g_async_read_ns += ns;if (ns > g_async_max_ns) g_async_max_ns = ns;\n        g_async_job[k].got = got;g_async_job[k].done = 1;\n        psp_os_cond_broadcast(&g_async_cond);\n        psp_os_unlock(&g_async_lock);\n    }\n}\nstatic int io_async_is_done(io_file *h) {\n    psp_os_lock(&g_async_lock);const int done = g_async_job[h - g_file].done;psp_os_unlock(&g_async_lock);\n    return done;\n}\n/* On the guest's thread: wait for the worker, place the bytes as\n * hle_read_body does, and record the result for collection. */\nstatic void io_async_finish(io_file *h) {\n    if (!h->async_read) return;\n    io_async_job *j = &g_async_job[h - g_file];\n    psp_os_lock(&g_async_lock);\n    while (!j->done) psp_os_cond_wait(&g_async_cond, &g_async_lock);\n    psp_os_unlock(&g_async_lock);\n    const size_t got = j->got;\n    if (got && psp_mem_write_block(h->async_dst, j->buffer, (uint32_t)got) != 0)\n        for (size_t i = 0; i < got; i++) psp_write8(h->async_dst + (uint32_t)i, j->buffer[i]);\n    free(j->buffer);j->buffer = NULL;j->done = 0;\n    h->pos = j->offset - h->base + got;\n    g_bytes_read += got;g_async_bytes += got;\n    h->result = (int64_t)(int32_t)(uint32_t)(h->sector_mode ? got / ISO_SECTOR : got);\n    h->async_read = 0;\n}\n/* Start the read of hle_read_body's ordinary case; 0 leaves it to the\n * synchronous path (bad descriptor, empty, at end, allocation failure). */\nstatic int io_async_start(io_file *h) {\n    const uint32_t dst = psp_arg(1);uint32_t size = psp_arg(2);\n    if (!h->f || !size) return 0;\n    if (h->sector_mode) size *= ISO_SECTOR;\n    if (h->pos >= h->len) return 0;\n    if (size > h->len - h->pos) size = (uint32_t)(h->len - h->pos);\n    uint8_t *buffer = (uint8_t *)malloc(size);\n    if (!buffer) return 0;\n    if (!g_async_started) {\n        if (psp_os_thread_start(&g_async_thread, io_async_worker, NULL, 64 * 1024) != 0) { free(buffer); return 0; }\n        g_async_started = 1;\n    }\n    io_async_job *j = &g_async_job[h - g_file];\n    psp_os_lock(&g_async_lock);\n    *j = (io_async_job){ h->f, h->base + h->pos, size, buffer, 0, 1, 0, 0 };\n    psp_os_cond_broadcast(&g_async_cond);\n    psp_os_unlock(&g_async_lock);\n    h->async_read = 1;h->async_dst = dst;g_async_reads++;\n    return 1;\n}\nvoid psp_io_poll_stats200(unsigned long long out[3]) {\n    out[0]=__atomic_exchange_n(&g_async_poll200,0,__ATOMIC_RELAXED);\n    out[1]=__atomic_exchange_n(&g_async_busy200,0,__ATOMIC_RELAXED);\n    out[2]=__atomic_exchange_n(&g_async_ready200,0,__ATOMIC_RELAXED);\n}\nvoid psp_io_async_stats177(unsigned long long out[6]) {\n    psp_os_lock(&g_async_lock);\n    out[0] = g_async_reads;out[1] = g_async_waits;out[2] = g_async_sleeps;out[3] = g_async_bytes;out[4] = g_async_read_ns;out[5] = g_async_max_ns;\n    g_async_reads = g_async_waits = g_async_sleeps = g_async_bytes = g_async_read_ns = g_async_max_ns = 0;\n    psp_os_unlock(&g_async_lock);\n}\n#else\nstatic void io_async_finish(io_file *h) { (void)h; }\n#endif\n\nstatic void async_done(io_file *h, int64_t value) {\n    h->result = value;"),
    ('    io_file *h = async_arg();\n    if (!h) return;\n    g_io_async = 1;\n    hle_Read();',
     '    io_file *h = async_arg();\n    if (!h) return;\n#if defined(PSPRECOMP_ASYNC_READ)\n    if (io_async_start(h)) { h->has_result = 1; h->running = 1; h->result = 0; psp_ret(SCE_KERNEL_ERROR_OK); return; }\n#endif\n    g_io_async = 1;\n    hle_Read();'),
    ('    if (!h) { psp_ret(IO_ERROR_BADF); return; }\n    if (!h->has_result) { psp_ret(IO_ERROR_NO_ASYNC); return; }\n    if (h->running) { h->running = 0; psp_ret(1); return; }\n    collect_async(h, out);',
     "    if (!h) { psp_ret(IO_ERROR_BADF); return; }\n    if (!h->has_result) { psp_ret(IO_ERROR_NO_ASYNC); return; }\n#if defined(PSPRECOMP_ASYNC_READ)\n    /* Poll never waits for the worker. Preserve the initial busy probe,\n     * then collect only a completed job; pending reads keep returning busy. */\n    if (h->async_read) {\n        __atomic_fetch_add(&g_async_poll200,1,__ATOMIC_RELAXED);\n        if (h->running) { h->running = 0; __atomic_fetch_add(&g_async_busy200,1,__ATOMIC_RELAXED); psp_ret(1); return; }\n        if (!io_async_is_done(h)) { __atomic_fetch_add(&g_async_busy200,1,__ATOMIC_RELAXED); psp_ret(1); return; }\n        __atomic_fetch_add(&g_async_ready200,1,__ATOMIC_RELAXED);io_async_finish(h);\n    }\n#endif\n    if (h->running) { h->running = 0; psp_ret(1); return; }\n    collect_async(h, out);"),
    ('    if (!h) { psp_ret(IO_ERROR_BADF); return; }\n    if (!h->has_result) { psp_ret(IO_ERROR_NO_ASYNC); return; }\n    collect_async(h, out);\n}',
     '    if (!h) { psp_ret(IO_ERROR_BADF); return; }\n    if (!h->has_result) { psp_ret(IO_ERROR_NO_ASYNC); return; }\n#if defined(PSPRECOMP_ASYNC_READ)\n    if (h->async_read) {\n        g_async_waits++;\n        /* Sleep this guest thread while the read runs; the others keep going. */\n        while (h->async_read && !io_async_is_done(h) && psp_sched_can_wait() && !psp_ktimer_in_handler()) {\n            g_async_sleeps++;(void)psp_sched_delay(500);\n        }\n        io_async_finish(h);\n    }\n#endif\n    collect_async(h, out);\n}'),
    ('}\n\nstatic void hle_PollAsync(void) { async_poll(fd_arg(), psp_arg(1)); }\nstatic void hle_WaitAsync(void) { async_wait(fd_arg(), psp_arg(1)); }\n\n/* sceIoGetAsyncStat(fd, poll, result): a poll when `poll` is nonzero, a wait',
     '}\n\nstatic void hle_PollAsync(void) { async_poll(fd_arg_peek(), psp_arg(1)); }\nstatic void hle_WaitAsync(void) { async_wait(fd_arg_peek(), psp_arg(1)); }\n\n/* sceIoGetAsyncStat(fd, poll, result): a poll when `poll` is nonzero, a wait'),
    (' * otherwise (disc probe cases 5, 9). */\nstatic void hle_GetAsyncStat(void) {\n    if (psp_arg(1)) async_poll(fd_arg(), psp_arg(2));\n    else async_wait(fd_arg(), psp_arg(2));\n}\n',
     ' * otherwise (disc probe cases 5, 9). */\nstatic void hle_GetAsyncStat(void) {\n    if (psp_arg(1)) async_poll(fd_arg_peek(), psp_arg(2));\n    else async_wait(fd_arg_peek(), psp_arg(2));\n}\n'),
]


# vrw247 (B36): the synchronous sceIoRead's host read on the same I/O worker, the calling guest thread asleep.
PAIRS += [
    # the result of each synchronous read by its ticket (a read another thread completed keeps its own count)
    ('    int      async_read;\n    uint32_t async_dst;\n} io_file;\n',
     '    int      async_read;\n    uint32_t async_dst;\n'
     '    /* vrw247: a synchronous read on the worker: its ticket while in flight, the results by ticket */\n'
     '    uint32_t sync_ticket, sync_pending;\n    int64_t  sync_result[4];\n} io_file;\n'),
    # whoever completes the worker's job records a synchronous read's count under its ticket
    ('    h->async_read = 0;\n}\n/* Start the read of hle_read_body',
     '    if (h->sync_pending) { h->sync_result[h->sync_pending & 3u] = h->result; h->sync_pending = 0; }   /* vrw247 */\n'
     '    h->async_read = 0;\n}\n/* Start the read of hle_read_body'),
    # the synchronous read on the worker
    ('void psp_io_poll_stats200(unsigned long long out[3]) {',
     '/* vrw247 (B36): a synchronous sceIoRead on the same worker. On the PSP the reading thread sleeps while the drive\n'
     ' * works and the others run; done inside the call, a slow card read (16 KB in up to 200-600 ms on the Vita: IO READ\n'
     ' * INTERVAL max_body_ms) held every guest thread, and the loading screen\'s fade stood still (VRW FADEK dt 200 ms).\n'
     ' * The caller now sleeps until the worker is done; bytes, position, count and errors are hle_read_body\'s (the same\n'
     ' * worker read and io_async_finish placement as sceIoReadAsync). 0: not taken (cannot sleep here, an asynchronous\n'
     ' * read of the descriptor, nothing to read, no memory): the read happens in the call as before. */\n'
     'static uint64_t g_sync_reads, g_sync_sleeps;\n'
     'static int io_sync_offload(io_file *h, uint32_t dst, uint32_t size) {\n'
     '    if (g_io_async || h->async_read || !h->f || !size || h->pos >= h->len) return 0;\n'
     '    if (!psp_sched_can_wait() || psp_ktimer_in_handler()) return 0;\n'
     '    if (size > h->len - h->pos) size = (uint32_t)(h->len - h->pos);\n'
     '    uint8_t *buffer = (uint8_t *)malloc(size);\n'
     '    if (!buffer) return 0;\n'
     '    if (!g_async_started) {\n'
     '        if (psp_os_thread_start(&g_async_thread, io_async_worker, NULL, 64 * 1024) != 0) { free(buffer); return 0; }\n'
     '        g_async_started = 1;\n'
     '    }\n'
     '    const int64_t keep = h->result;   /* an asynchronous result waiting to be collected stays */\n'
     '    if (!++h->sync_ticket) ++h->sync_ticket;\n'
     '    const uint32_t ticket = h->sync_ticket;\n'
     '    io_async_job *j = &g_async_job[h - g_file];\n'
     '    psp_os_lock(&g_async_lock);\n'
     '    *j = (io_async_job){ h->f, h->base + h->pos, size, buffer, 0, 1, 0, 0 };\n'
     '    psp_os_cond_broadcast(&g_async_cond);\n'
     '    psp_os_unlock(&g_async_lock);\n'
     '    h->async_read = 1; h->async_dst = dst; h->sync_pending = ticket; g_sync_reads++;\n'
     '    while (h->async_read && h->sync_pending == ticket && !io_async_is_done(h) && psp_sched_can_wait() && !psp_ktimer_in_handler()) {\n'
     '        g_sync_sleeps++; (void)psp_sched_delay(500);\n'
     '    }\n'
     '    if (h->async_read && h->sync_pending == ticket) io_async_finish(h);\n'
     '    const int64_t r = h->sync_result[ticket & 3u];\n'
     '    h->result = keep;\n'
     '    psp_ret((uint32_t)r);\n'
     '    if (g_sync_reads % 500u == 1u) fprintf(stderr, "IO SYNCREAD reads=%llu sleeps=%llu (vrw247: sceIoRead on the I/O worker)\\n",\n'
     '                                           (unsigned long long)g_sync_reads, (unsigned long long)g_sync_sleeps);\n'
     '    return 1;\n'
     '}\n'
     'void psp_io_poll_stats200(unsigned long long out[3]) {'),
    ('#else\nstatic void io_async_finish(io_file *h) { (void)h; }\n#endif',
     '#else\nstatic void io_async_finish(io_file *h) { (void)h; }\n'
     'static int io_sync_offload(io_file *h, uint32_t dst, uint32_t size) { (void)h; (void)dst; (void)size; return 0; }\n#endif'),
    # the read body hands its ordinary case to the worker first
    ('static void hle_read_body(io_file *h, uint32_t dst, uint32_t size) {\n'
     '    /* What the caller asked for, in its own unit: sectors on the raw device. */\n'
     '    const uint32_t asked = h->sector_mode ? size / ISO_SECTOR : size;\n',
     'static int io_sync_offload(io_file *h, uint32_t dst, uint32_t size);   /* vrw247 */\n'
     'static void hle_read_body(io_file *h, uint32_t dst, uint32_t size) {\n'
     '    if (io_sync_offload(h, dst, size)) return;   /* vrw247: the host read on the I/O worker, this guest thread asleep */\n'
     '    /* What the caller asked for, in its own unit: sectors on the raw device. */\n'
     '    const uint32_t asked = h->sector_mode ? size / ISO_SECTOR : size;\n'),
]


# vrw276: the worker reads through the disc read-ahead again. Since vrw247 every synchronous sceIoRead went to the
# worker's own fseeko/fread, around ra_take/ra_after: the read-ahead windows were never filled (vrw275 log: not one
# IO_RA line) and each 4-6 KB movie read went to the card, some of them 100-205 ms (IO READ INTERVAL max_body_ms in
# SCENE01, the movie stuttering). Now the worker takes a ready window, or waits for the window that is loading the
# bytes instead of reading them beside it; the guest thread queues the next window when it places the bytes.
PAIRS += [
    # the read-ahead thread wakes a worker waiting for the window it finished
    ('        if (got) { g_ra[k].len = (uint32_t)got; g_ra[k].state = 2; g_ra[k].used = ++g_ra_tick; }\n'
     '        else { free(g_ra[k].buf); g_ra[k].buf = NULL; g_ra[k].state = 0; }\n'
     '        psp_os_unlock(&g_ra_lock);\n',
     '        if (got) { g_ra[k].len = (uint32_t)got; g_ra[k].state = 2; g_ra[k].used = ++g_ra_tick; }\n'
     '        else { free(g_ra[k].buf); g_ra[k].buf = NULL; g_ra[k].state = 0; }\n'
     '        psp_os_cond_broadcast(&g_ra_cond);   /* vrw276: a worker may be waiting for this window */\n'
     '        psp_os_unlock(&g_ra_lock);\n'),
    # a job remembers whether a window served it
    ('typedef struct { FILE *f; uint64_t offset; uint32_t size; uint8_t *buffer; size_t got; int queued, done; } io_async_job;',
     'typedef struct { FILE *f; uint64_t offset; uint32_t size; uint8_t *buffer; size_t got; int queued, done, hit; } io_async_job;'),
    # take a ready window, or wait for the one loading these bytes
    ('static void io_async_worker(void *unused) {\n',
     '/* vrw276: [off, off+n) from a ready read-ahead window (1), after waiting for a window that is loading it; 0 when\n'
     ' * no window covers it (the worker then reads the card itself). */\n'
     'static uint64_t g_ra_waits;\n'
     'static int ra_take_wait(FILE *f, uint64_t off, void *dst, uint32_t n) {\n'
     '    if (g_ra_dead || !g_ra_started || !ra_is_image(f)) return 0;\n'
     '    psp_os_lock(&g_ra_lock);\n'
     '    for (int waited = 0;; waited = 1) {\n'
     '        int loading = 0;\n'
     '        for (int i = 0; i < RA_SLOTS; i++) {\n'
     '            ra_slot *s = &g_ra[i];\n'
     '            if (s->state == 2 && off >= s->off && off + n <= s->off + s->len) {\n'
     '                memcpy(dst, s->buf + (off - s->off), n); s->used = ++g_ra_tick;\n'
     '                if (waited) g_ra_waits++;\n'
     '                psp_os_unlock(&g_ra_lock);\n'
     '                return 1;\n'
     '            }\n'
     '            if (s->state == 1 && off >= s->off && off + n <= s->off + s->want) loading = 1;\n'
     '        }\n'
     '        if (!loading) break;\n'
     '        psp_os_cond_wait(&g_ra_cond, &g_ra_lock);\n'
     '    }\n'
     '    psp_os_unlock(&g_ra_lock);\n'
     '    return 0;\n'
     '}\n'
     'static void io_async_worker(void *unused) {\n'),
    ('        if (fseeko(j.f, (off_t)j.offset, SEEK_SET) == 0) got = fread(j.buffer, 1, j.size, j.f);\n'
     '        const uint64_t ns = psp_os_mono_ns() - at;\n',
     '        const int hit = ra_take_wait(j.f, j.offset, j.buffer, j.size);   /* vrw276 */\n'
     '        if (hit) got = j.size;\n'
     '        else if (fseeko(j.f, (off_t)j.offset, SEEK_SET) == 0) got = fread(j.buffer, 1, j.size, j.f);\n'
     '        const uint64_t ns = psp_os_mono_ns() - at;\n'),
    ('        g_async_job[k].got = got;g_async_job[k].done = 1;\n',
     '        g_async_job[k].got = got;g_async_job[k].hit = hit;g_async_job[k].done = 1;\n'),
    # the guest thread, placing the bytes, keeps the next window coming (ra_after: counts, sequential detection)
    ('    h->pos = j->offset - h->base + got;\n',
     '    h->pos = j->offset - h->base + got;\n'
     '    ra_after(h, j->offset, (uint32_t)got, j->hit);   /* vrw276 */\n'),
    # the waits in the read-ahead report
    ('    fprintf(stderr, "IO_RA hits=%llu misses=%llu kb=%llu\\n", (unsigned long long)g_ra_hits,\n'
     '            (unsigned long long)g_ra_misses, (unsigned long long)(g_ra_bytes >> 10));\n',
     '    extern uint64_t sho_ra_waits(void);\n'
     '    fprintf(stderr, "IO_RA hits=%llu misses=%llu kb=%llu worker_waits=%llu\\n", (unsigned long long)g_ra_hits,\n'
     '            (unsigned long long)g_ra_misses, (unsigned long long)(g_ra_bytes >> 10), (unsigned long long)sho_ra_waits());\n'),
    ('void psp_io_poll_stats200(unsigned long long out[3]) {',
     'uint64_t sho_ra_waits(void) { return g_ra_waits; }   /* vrw276 */\n'
     'void psp_io_poll_stats200(unsigned long long out[3]) {'),
]


def prepare(source):
    source = source.replace(chr(13) + chr(10), chr(10))
    for old, new in PAIRS:
        assert source.count(old) == 1, old[:70]
        source = source.replace(old, new)
    return source
