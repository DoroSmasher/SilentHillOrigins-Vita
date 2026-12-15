/* The Vita GXM backend's own platform (step 2, STEP2_BACKEND_SPEC_RU.md; interface in
 * vrw_gxm_vita.h). Before step 2 the driver borrowed all of this from the old renderer
 * (vrw_present.inc); here it is made from the Vita SDK alone.
 *
 * GXM (as init_gxm of the old renderer, gxm_core.inc): sceGxmInitialize with the default
 * parameter buffer and no display queue (save_dialog_vita.c's --wrap adds its own queue for
 * the firmware's save dialog); a context with the SDK's default rings; a shader patcher with a
 * 512 KB buffer, 256 KB vertex USSE and 512 KB fragment USSE memory.
 *
 * Memory, every allocation logged in one VRWB MEM line, a failure returned:
 *   slots      3 x vrwb_mem_alloc(1024*544*4, FAST | GPU_RW): CDRAM, 2 MB 256 KB each
 *   GXM blocks the rings, the patcher's buffer and USSE memory: their own allocator below
 *              (gxm_block), uncached LPDDR rounded to 4 KB as the old alloc_gpu, the USSE ones
 *              mapped with sceGxmMapVertexUsseMemory / sceGxmMapFragmentUsseMemory, which
 *              vrwb_mem_alloc cannot express
 *   host       the context's host memory (2 KB), the overlay (1024*544*4), each compiled or
 *              cached program: malloc, logged by host_block
 * Not logged one by one: the shader patcher's and libshacccg's own small host allocations
 * (malloc / free callbacks, as before) and the two thread stacks (made by the kernel, logged
 * with the threads).
 *
 * Frames (as present127 and render155 of the old renderer): the game thread publishes a
 * render function to the render thread (go / done semaphores) and computes the next frame
 * meanwhile; render() takes the current slot (vrwp_target: waits for its "free" semaphore),
 * draws it and ends its scene with the slot's notification; after the join the game thread
 * queues the slot (vrwg_show), the display thread waits for the notification, merges the
 * overlay rows, sets the frame buffer and waits for vblank, then frees the previous front. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/shacccg.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include "vrw_backend.h"
#include "vrw_gxm_vita.h"

#define VRWG_W 960u
#define VRWG_H 544u
#define VRWG_PITCH 1024u
#define VRWG_SLOTS 4u   /* vrw212: up to 4; B.nslots is the count in use (4, or 3 with vrw_slots3.txt "1" / no memory) */
#define VRWG_SLOT_BYTES (VRWG_PITCH * VRWG_H * 4u)
/* the slots' notifications: words 256..258 of the notification region (512 words), apart from
 * every word the old renderer and the movie player use (0..~80, 128, 200, 201) */
#define VRWG_NOTE_FIRST 256u
/* the shader cache: the old renderer's directory and file format (sho_shc_*), so that the
 * cache already on the console fits */
#define VRWG_CACHE_DIR "ux0:data/sho_native/shcache"
#define VRWG_CACHE_MAGIC 0x31434853u
#define VRWG_PRIORITY 0x10000100
/* The display thread shares CPU2 with the sound mixer (0x60, about 6 ms of work every 21 ms). Below it, a vblank inside a
 * sound block woke it 3-4 ms late and the next frame started late. It only waits and flips, so it goes first. */
#define DISPLAY_PRIORITY 0x50

typedef struct {
    vrwb_mem mem;
    uint32_t *pixels;
    SceGxmNotification note;            /* the render thread's scene signals it; the display thread waits */
    SceUID free_sem;                    /* 1 = the slot may be drawn into (not on the screen, not queued) */
    unsigned y0, y1, merge;             /* overlay rows to merge (set by vrwg_show) */
    uint32_t rows[17];                  /* vrw140: which of y0..y1 (bit y; all set = the whole range) */
    uint64_t shown_us;                  /* vrw214: when vrwg_show queued it (the game thread's frame end) */
} vrwg_slot;
/* vrw214 (diagnostic): the way to the screen, per bench row (vrwg_pace_report). lat = queued by vrwg_show -> the vblank
 * of its flip; depth = frames queued and not flipped when a flip lands (this one included); iv = vblanks between flips */
static struct { uint32_t n, lat_sum_ms100, lat_max_us, lat[5], depth[5], iv[4]; uint64_t last_flip_us; uint32_t queued_n, flipped_n; } P;

static struct {
    int booted, ready, slots_ok, compiler_ready;
    SceGxmContext *ctx;
    SceGxmShaderPatcher *patcher;
    vrwg_slot slot[VRWG_SLOTS];
    uint32_t *overlay;
    vrwb_mem overlay_mem;               /* vrw210b: the overlay mapped for the GPU (cached LPDDR), 0 bytes = host memory */
    int merge_gpu;                      /* vrw210b: the transfer engine merges the overlay rows (colour key 0) */
    uint32_t merge_gpu_bands, merge_gpu_fail;
    SceUID work_sem, overlay_sem, go_sem, done_sem, render_thread, present_thread;
    SceKernelLwMutexWork compile_mutex;
    SceShaccCgSourceFile compiler_input;
    /* game thread */
    unsigned cur, queue[VRWG_SLOTS], queued;
    unsigned nslots;   /* vrw212 */
    int frames_started, pending, overlay_held;
    /* render thread (read by the game thread after the join) */
    int claimed;
    void (*render_fn)(void);
    /* counters */
    uint64_t gpu_bytes, cdram_bytes, host_bytes;
    uint64_t compiles, cache_hits, compile_fail, compile_us;
    uint64_t publishes, publish_joins, publish_refused, join_us, render_jobs;
    uint64_t claim_us, claims, claim_fail, target_done, shown, show_empty, overlay_wait_us;
    uint64_t status_shows, status_late;
    /* written by the render and display threads, read (and the times reset) by vrwg_report:
     * 32-bit atomics (a window's microseconds fit) */
    uint32_t render_us, flips, note_wait_us, merge_us, merged_rows, setbuf_fail;
} B;

/* ---- memory ---- */
enum { BLK_GPU_RW, BLK_VERTEX_USSE, BLK_FRAGMENT_USSE, BLK_RING };
/* vrw198: ring placement A/B. ux0:data/sho_native/vrw_ring_cdram.txt "1": the VDM, vertex and
 * fragment rings (per-draw default uniforms: matrices, bones) in CDRAM; a refusal keeps uncached
 * LPDDR. No file: as before. Read once. */
static int ring_cdram = -1;
static int rings_in_cdram(void){
    if (ring_cdram < 0) {
        ring_cdram = 0;
        FILE *f = fopen("ux0:data/sho_native/vrw_ring_cdram.txt", "rb");
        if (f) { char c = 0; if (fread(&c, 1, 1, f) == 1 && c == '1') ring_cdram = 1; fclose(f); }
        fprintf(stderr, "VRWG RINGS placement=%s (ux0:data/sho_native/vrw_ring_cdram.txt 1 = rings in CDRAM)\n", ring_cdram ? "cdram" : "lpddr");
    }
    return ring_cdram;
}
static void *gxm_block_one(const char *name, uint32_t bytes, int kind, unsigned *offset, int cdram);
static void *gxm_block(const char *name, uint32_t bytes, int kind, unsigned *offset){
    if (kind == BLK_RING) {
        if (rings_in_cdram()) { void *p = gxm_block_one(name, bytes, BLK_GPU_RW, offset, 1); if (p) return p; }
        kind = BLK_GPU_RW;
    }
    return gxm_block_one(name, bytes, kind, offset, 0);
}
static void *gxm_block_one(const char *name, uint32_t bytes, int kind, unsigned *offset, int cdram){
    static const char *const type[3] = { "user_rw_uncache/gpu_rw", "user_rw_uncache/vertex_usse", "user_rw_uncache/fragment_usse" };
    const uint32_t size = cdram ? (bytes + 0x3FFFFu) & ~0x3FFFFu : (bytes + 0xFFFu) & ~0xFFFu;
    const char *ty = cdram ? "cdram_rw/gpu_rw" : type[kind];
    const SceUID uid = sceKernelAllocMemBlock(name, cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, NULL);
    if (uid < 0) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=0 result=failed(alloc %08X)\n", name, (unsigned)bytes, ty, (unsigned)uid);
        return NULL;
    }
    void *p = NULL;
    const int rb = sceKernelGetMemBlockBase(uid, &p);
    if (rb < 0 || !p) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=0 result=failed(base %08X)\n", name, (unsigned)bytes, ty, (unsigned)rb);
        sceKernelFreeMemBlock(uid);
        return NULL;
    }
    const int rm = kind == BLK_VERTEX_USSE ? sceGxmMapVertexUsseMemory(p, size, offset)
                 : kind == BLK_FRAGMENT_USSE ? sceGxmMapFragmentUsseMemory(p, size, offset)
                 : sceGxmMapMemory(p, size, SCE_GXM_MEMORY_ATTRIB_RW);
    if (rm < 0) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=0 result=failed(map %08X)\n", name, (unsigned)bytes, ty, (unsigned)rm);
        sceKernelFreeMemBlock(uid);
        return NULL;
    }
    memset(p, 0, size);
    B.gpu_bytes += size;
    fprintf(stderr, "VRWB MEM name=%s bytes=%u given=%u type=%s flags=0 result=ok\n", name, (unsigned)bytes, (unsigned)size, ty);
    return p;
}
static void *host_block(const char *name, uint32_t bytes){
    void *p = bytes ? malloc(bytes) : NULL;
    if (!p) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=malloc flags=0 result=failed\n", name, (unsigned)bytes);
        return NULL;
    }
    B.host_bytes += bytes;
    fprintf(stderr, "VRWB MEM name=%s bytes=%u given=%u type=malloc flags=0 result=ok\n", name, (unsigned)bytes, (unsigned)bytes);
    return p;
}
static void *patcher_alloc(void *user, SceSize n){ (void)user; return malloc(n); }
static void patcher_free(void *user, void *p){ (void)user; free(p); }

/* ---- the shader compiler and its cache (ngx_compile_ex of ngx.inc, sho_shc_* of build.py) ---- */
static uint64_t shc_fnv(uint64_t h, const void *p, size_t n){
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
/* the same key as sho_shc_key: FNV-1a 64 of a tag, the file name, the entry, the profile, the
 * options from `locale` to the end, the source */
static uint64_t shc_key(const char *file, const char *src, size_t n, const SceShaccCgCompileOptions *o){
    uint64_t h = shc_fnv(14695981039346656037ull, "SHO-SHC174", 10);
    h = shc_fnv(h, file, strlen(file) + 1);
    h = shc_fnv(h, o->entryFunctionName, strlen(o->entryFunctionName) + 1);
    h = shc_fnv(h, &o->targetProfile, sizeof o->targetProfile);
    h = shc_fnv(h, &o->locale, sizeof *o - offsetof(SceShaccCgCompileOptions, locale));
    return shc_fnv(h, src, n);
}
#include "vrw_shader_bundle.inc"
/* vrw283: the programs shipped in the eboot first (a new console has no cache: 195 compiles took 54 s) */
static SceGxmProgram *bundle_load(uint64_t key, const char *name){
    unsigned a = 0, b = sizeof vrw_bundle_index / sizeof *vrw_bundle_index;
    while (a < b) { const unsigned m = (a + b) / 2; if (vrw_bundle_index[m].key < key) a = m + 1; else b = m; }
    if (a >= sizeof vrw_bundle_index / sizeof *vrw_bundle_index || vrw_bundle_index[a].key != key) return NULL;
    SceGxmProgram *p = host_block(name, vrw_bundle_index[a].size);
    if (!p) return NULL;
    memcpy(p, vrw_bundle_blob + vrw_bundle_index[a].at, vrw_bundle_index[a].size);
    if (sceGxmProgramCheck(p) < 0 || sceGxmProgramGetSize(p) != vrw_bundle_index[a].size) { free(p); B.host_bytes -= vrw_bundle_index[a].size; return NULL; }
    return p;
}
static SceGxmProgram *shc_load(uint64_t key, const char *name){
    char path[160];
    snprintf(path, sizeof path, VRWG_CACHE_DIR "/%016llX.gxp", (unsigned long long)key);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint32_t head[4]; SceGxmProgram *p = NULL;
    if (fread(head, 4, 4, f) == 4 && head[0] == VRWG_CACHE_MAGIC && head[1] == (uint32_t)key && head[2] == (uint32_t)(key >> 32)
        && head[3] > 0 && head[3] <= 1048576u && (p = host_block(name, head[3]))) {
        if (fread(p, 1, head[3], f) != head[3] || sceGxmProgramCheck(p) < 0 || sceGxmProgramGetSize(p) != head[3]) {
            free(p); B.host_bytes -= head[3]; p = NULL;
            fprintf(stderr, "VRWG SHADER %s: cache file %s unusable, freed\n", name, path);
        }
    }
    fclose(f);
    return p;
}
static void shc_store(uint64_t key, const SceGxmProgram *p){
    char path[160];
    sceIoMkdir(VRWG_CACHE_DIR, 0777);
    snprintf(path, sizeof path, VRWG_CACHE_DIR "/%016llX.gxp", (unsigned long long)key);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const uint32_t size = sceGxmProgramGetSize(p);
    const uint32_t head[4] = { VRWG_CACHE_MAGIC, (uint32_t)key, (uint32_t)(key >> 32), size };
    const int ok = fwrite(head, 4, 4, f) == 4 && fwrite(p, 1, size, f) == size;
    fclose(f);
    if (!ok) sceIoRemove(path);
}
static SceShaccCgSourceFile *open_shader(const char *n, const SceShaccCgSourceLocation *l, const SceShaccCgCompileOptions *o, const char **e){
    (void)n; (void)l; (void)o; (void)e;
    return &B.compiler_input;
}

SceGxmProgram *vrwp_compile(const char *name, const char *source, int fragment){
    if (!B.compiler_ready || !name || !source) {
        fprintf(stderr, "VRWG SHADER %s: refused (compiler not ready)\n", name ? name : "?");
        return NULL;
    }
    SceShaccCgCompileOptions o;
    if (sceShaccCgInitializeCompileOptions(&o) < 0) { B.compile_fail++; fprintf(stderr, "VRWG SHADER %s: options refused\n", name); return NULL; }
    o.mainSourceFile = name; o.entryFunctionName = "main"; o.targetProfile = fragment ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP;
    o.optimizationLevel = 2; o.useFx = 1;
    const size_t n = strlen(source);
    const uint64_t key = shc_key(name, source, n, &o);
    /* one thread at a time: the compiler's input (open_shader) and libshacccg itself */
    if (sceKernelLockLwMutex(&B.compile_mutex, 1, NULL) < 0) { B.compile_fail++; fprintf(stderr, "VRWG SHADER %s: lock refused\n", name); return NULL; }
    SceGxmProgram *p = bundle_load(key, name);
    if (!p) p = shc_load(key, name);
    if (p) { B.cache_hits++; sceKernelUnlockLwMutex(&B.compile_mutex, 1); return p; }
    const uint64_t at = sceKernelGetProcessTimeWide();
    B.compiler_input = (SceShaccCgSourceFile){ name, source, (SceUInt32)n };
    SceShaccCgCallbackList cb; sceShaccCgInitializeCallbackList(&cb, SCE_SHACCCG_TRIVIAL); cb.openFile = open_shader;
    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&o, &cb, 0);
    if (!out) {
        B.compile_fail++; sceKernelUnlockLwMutex(&B.compile_mutex, 1);
        fprintf(stderr, "VRWG SHADER %s: compiler returned no output\n", name);
        return NULL;
    }
    for (int i = 0; i < out->diagnosticCount; i++)
        fprintf(stderr, "VRWG SHADER %s line %d: %s\n", name, out->diagnostics[i].location ? (int)out->diagnostics[i].location->lineNumber : -1, out->diagnostics[i].message);
    if (!out->programData || !out->programSize) {
        fprintf(stderr, "VRWG SHADER %s: no program (%d diagnostics)\n", name, out->diagnosticCount);
        sceShaccCgDestroyCompileOutput(out); B.compile_fail++; sceKernelUnlockLwMutex(&B.compile_mutex, 1);
        return NULL;
    }
    p = host_block(name, out->programSize);
    if (p) memcpy(p, out->programData, out->programSize);
    const uint32_t size = out->programSize;
    sceShaccCgDestroyCompileOutput(out);
    if (p && sceGxmProgramCheck(p) < 0) {
        fprintf(stderr, "VRWG SHADER %s: program check failed, freed\n", name);
        free(p); B.host_bytes -= size; p = NULL;
    }
    if (p) { shc_store(key, p); B.compiles++; B.compile_us += sceKernelGetProcessTimeWide() - at; }
    else B.compile_fail++;
    sceKernelUnlockLwMutex(&B.compile_mutex, 1);
    return p;
}
uint64_t vrwg_shader_compiles(void){ return B.compiles; }

SceGxmContext *vrwp_context(void){ return B.ctx; }
SceGxmShaderPatcher *vrwp_patcher(void){ return B.patcher; }

/* ---- threads ---- */
/* vrw192a: the overlay merge (display thread). The slot is CDRAM the CPU writes uncached: every store is its own bus
 * write (logs191: 64 us a 960-pixel row, 66 ns a pixel; the debug menu's 930x450 panel + the bar = 475 rows, ~30 ms of
 * CPU2 a flip, the game thread waiting for the overlay meanwhile). The same pixels as before (an overlay pixel that is not
 * 0 replaces the slot's, no blending; the slot is never read), but each run of non-0 pixels goes out in 16-byte NEON
 * stores (dst 16-byte aligned; the source is cached memory, read unaligned). ux0:data/sho_native/vrw_merge_old.txt "1":
 * the old pixel-by-pixel loop (A/B in one build; read once at boot). */
typedef uint32_t vrwg_q __attribute__((vector_size(16)));
static int merge_old;
static void merge_run(uint32_t *d, const uint32_t *o, unsigned n){
    while (n && ((uintptr_t)d & 15u)) { *d++ = *o++; n--; }
    while (n >= 16u) {   /* 64 bytes: two 32-byte stores (the compiler alone splits them into 8-byte vstr) */
        __asm__ volatile("vld1.32 {d16-d19}, [%0]!\n\tvld1.32 {d20-d23}, [%0]!\n\t"
                         "vst1.32 {d16-d19}, [%1 :128]!\n\tvst1.32 {d20-d23}, [%1 :128]!"
                         : "+r"(o), "+r"(d) : : "d16", "d17", "d18", "d19", "d20", "d21", "d22", "d23", "memory");
        n -= 16u;
    }
    while (n >= 4u) { vrwg_q a; memcpy(&a, o, 16); *(vrwg_q *)(void *)d = a; d += 4; o += 4; n -= 4u; }
    while (n--) *d++ = *o++;
}
static void merge_row(uint32_t *d, const uint32_t *o){
    if (merge_old) { for (unsigned x = 0; x < VRWG_W; x++) { const uint32_t q = o[x]; if (q) d[x] = q; } return; }
    unsigned x = 0;
    while (x < VRWG_W) {
        while (x < VRWG_W && !o[x]) x++;
        const unsigned b = x;
        while (x < VRWG_W && o[x]) x++;
        if (x > b) merge_run(d + b, o + b, x - b);
    }
}
static int render_entry(SceSize args, void *argp){
    (void)args; (void)argp;
    for (;;) {
        const int rw = sceKernelWaitSema(B.go_sem, 1, NULL);
        if (rw < 0) { fprintf(stderr, "VRWG RENDER wait failed %08X: thread stops\n", (unsigned)rw); return rw; }
        __sync_synchronize();
        void (*fn)(void) = B.render_fn;
        const uint64_t at = sceKernelGetProcessTimeWide();
        if (fn) fn();
        __atomic_fetch_add(&B.render_us, (uint32_t)(sceKernelGetProcessTimeWide() - at), __ATOMIC_RELAXED); B.render_jobs++;
        __sync_synchronize();
        sceKernelSignalSema(B.done_sem, 1);
    }
    return 0;
}
/* vblanks the pictures stayed on the screen beyond their first one, since boot (the game's step: stage_diag.c) */
static int32_t repeated_vblanks;
int32_t vrwg_repeated_vblanks(void){ return __atomic_load_n(&repeated_vblanks, __ATOMIC_RELAXED); }
static int present_entry(SceSize args, void *argp){
    (void)args; (void)argp;
    unsigned front = 0;   /* slot 0 is the status screen's: on the screen until the first flip */
    unsigned sequence = 0;
    for (;;) {
        const int rw = sceKernelWaitSema(B.work_sem, 1, NULL);
        if (rw < 0) { fprintf(stderr, "VRWG PRESENT wait failed %08X: thread stops\n", (unsigned)rw); return rw; }
        __sync_synchronize();
        const unsigned index = B.queue[sequence % B.nslots];
        vrwg_slot *s = &B.slot[index];
        uint64_t at = sceKernelGetProcessTimeWide();
        sceGxmNotificationWait(&s->note);
        const uint64_t waited = sceKernelGetProcessTimeWide();
        __atomic_fetch_add(&B.note_wait_us, (uint32_t)(waited - at), __ATOMIC_RELAXED);
        if (s->merge) {
            unsigned merged = 0;
            if (B.merge_gpu) {   /* vrw210b: each band of touched rows on the transfer engine, the overlay's 0 pixels rejected */
                for (unsigned y = s->y0; y < s->y1; ) {
                    if (!(s->rows[y >> 5] >> (y & 31u) & 1u)) { y++; continue; }
                    const unsigned b = y;
                    while (y < s->y1 && (s->rows[y >> 5] >> (y & 31u) & 1u)) y++;
                    const int rc = sceGxmTransferCopy(VRWG_W, y - b, 0u, 0xFFFFFFFFu, SCE_GXM_TRANSFER_COLORKEY_REJECT,
                                                      SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, B.overlay, 0, b, (int32_t)(VRWG_PITCH * 4u),
                                                      SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, s->pixels, 0, b, (int32_t)(VRWG_PITCH * 4u),
                                                      NULL, 0, NULL);
                    if (rc < 0) {   /* refused: these rows the CPU way */
                        __atomic_fetch_add(&B.merge_gpu_fail, 1u, __ATOMIC_RELAXED);
                        for (unsigned r = b; r < y; r++) merge_row(s->pixels + r * VRWG_PITCH, B.overlay + r * VRWG_PITCH);
                    } else __atomic_fetch_add(&B.merge_gpu_bands, 1u, __ATOMIC_RELAXED);
                    merged += y - b;
                }
                sceGxmTransferFinish();   /* the rows are in the slot, and the overlay is no longer read */
            } else
            for (unsigned y = s->y0; y < s->y1; y++) {
                if (!(s->rows[y >> 5] >> (y & 31u) & 1u)) continue;   /* vrw140: an untouched row */
                merged++;
                merge_row(s->pixels + y * VRWG_PITCH, B.overlay + y * VRWG_PITCH);   /* vrw192a */
            }
            __atomic_fetch_add(&B.merged_rows, merged, __ATOMIC_RELAXED);
            __sync_synchronize();
            sceKernelSignalSema(B.overlay_sem, 1);   /* the overlay is the game thread's again */
            const uint32_t mus = (uint32_t)(sceKernelGetProcessTimeWide() - waited);
            __atomic_fetch_add(&B.merge_us, mus, __ATOMIC_RELAXED);
            vrw_ab_add(VRW_PT_MERGE_US, mus); vrw_ab_add(VRW_PT_MERGE_ROWS, merged);   /* vrw192a: VRW FADE / LOADEP */
        }
        vrw_ab_add(VRW_PT_FLIPS, 1);
        SceDisplayFrameBuf fb = { .size = sizeof fb, .base = s->pixels, .pitch = VRWG_PITCH,
                                  .pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, .width = VRWG_W, .height = VRWG_H };
        if (sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) __atomic_fetch_add(&B.setbuf_fail, 1u, __ATOMIC_RELAXED);
        sceDisplayWaitVblankStart();
        {   /* vrw214 */
            const uint64_t now = sceKernelGetProcessTimeWide();
            const uint32_t lat = (uint32_t)(now - s->shown_us), fl = __atomic_add_fetch(&P.flipped_n, 1u, __ATOMIC_RELAXED);
            const uint32_t q = __atomic_load_n(&P.queued_n, __ATOMIC_RELAXED), depth = q - fl + 1u;
            __atomic_fetch_add(&P.n, 1u, __ATOMIC_RELAXED); __atomic_fetch_add(&P.lat_sum_ms100, lat / 10u, __ATOMIC_RELAXED);
            if (lat > P.lat_max_us) P.lat_max_us = lat;
            const unsigned lb = lat <= 17000u ? 0u : lat <= 34000u ? 1u : lat <= 50000u ? 2u : lat <= 67000u ? 3u : 4u;
            __atomic_fetch_add(&P.lat[lb], 1u, __ATOMIC_RELAXED);
            __atomic_fetch_add(&P.depth[depth < 4u ? depth : 4u], 1u, __ATOMIC_RELAXED);
            if (P.last_flip_us) {
                const uint32_t v = (uint32_t)((now - P.last_flip_us + 8341u) / 16683u);
                __atomic_fetch_add(&P.iv[v < 3u ? v : 3u], 1u, __ATOMIC_RELAXED);
                __atomic_fetch_add(&repeated_vblanks, (int32_t)v - 1, __ATOMIC_RELAXED);
            }
            P.last_flip_us = now;
        }
        /* the previous front may be drawn into only after the new flip took effect */
        sceKernelSignalSema(B.slot[front].free_sem, 1);
        front = index; sequence++; __atomic_fetch_add(&B.flips, 1u, __ATOMIC_RELAXED);
    }
    return 0;
}

/* ---- boot ---- */
void sho_log_drain(void);   /* log126.c */
static int refuse(const char *what, int rc){
    fprintf(stderr, "VRWG BOOT refused at %s rc=%08X (gpu_bytes=%llu cdram_bytes=%llu host_bytes=%llu kept)\n", what, (unsigned)rc,
            (unsigned long long)B.gpu_bytes, (unsigned long long)B.cdram_bytes, (unsigned long long)B.host_bytes);
    sho_log_drain();   /* the game exits right after (vrw_present.inc): the line must reach the card first */
    return 0;
}
/* vrw171: the stacks of the threads made here (vrwb_backend_thread) */
static uintptr_t bt_lo[8], bt_hi[8]; static unsigned bt_n;
static SceUID make_thread(const char *name, SceKernelThreadEntry entry, SceSize stack, int mask){
    const SceUID tid = sceKernelCreateThread(name, entry, VRWG_PRIORITY, stack, 0, mask, NULL);
    if (tid < 0) { fprintf(stderr, "VRWB MEM name=%s_stack bytes=%u given=0 type=thread_stack flags=0 result=failed(%08X)\n", name, (unsigned)stack, (unsigned)tid); return tid; }
    const int actual = sceKernelGetThreadCpuAffinityMask(tid);
    if (actual != mask) {
        fprintf(stderr, "VRWG THREAD %s mask requested=%X actual=%X: refused\n", name, (unsigned)mask, (unsigned)actual);
        sceKernelDeleteThread(tid); return -1;
    }
    {   /* vrw171: its stack, before it runs */
        SceKernelThreadInfo ti; memset(&ti, 0, sizeof ti); ti.size = sizeof ti;
        if (bt_n < 8u && sceKernelGetThreadInfo(tid, &ti) >= 0 && ti.stack) { bt_lo[bt_n] = (uintptr_t)ti.stack; bt_hi[bt_n] = bt_lo[bt_n] + (uintptr_t)ti.stackSize; __atomic_store_n(&bt_n, bt_n + 1u, __ATOMIC_RELEASE); }
    }
    const int rs = sceKernelStartThread(tid, 0, NULL);
    if (rs < 0) { sceKernelDeleteThread(tid); fprintf(stderr, "VRWG THREAD %s start failed %08X\n", name, (unsigned)rs); return rs; }
    fprintf(stderr, "VRWB MEM name=%s_stack bytes=%u given=%u type=thread_stack flags=0 result=ok\n", name, (unsigned)stack, (unsigned)stack);
    fprintf(stderr, "VRWG THREAD %s tid=%08X priority=%X mask=%X\n", name, (unsigned)tid, (unsigned)VRWG_PRIORITY, (unsigned)actual);
    return tid;
}
/* vrw171: the driver queue's recorder (vrw_backend.h) */
static SceUID vq_sema = -1; static void (*vq_body)(void);
static int vq_entry(SceSize a, void *p){ (void)a; (void)p; vq_body(); return 0; }
int vrwb_worker_start(const char *name, void (*body)(void)){
    vq_sema = sceKernelCreateSema("vrw_queue_kick", 0, 0, 1, NULL);
    if (vq_sema < 0) { fprintf(stderr, "VRWG THREAD %s semaphore failed %08X\n", name, (unsigned)vq_sema); return 0; }
    vq_body = body;
    return make_thread(name, vq_entry, 256u * 1024u, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2) >= 0;
}
void vrwb_worker_wake(void){ sceKernelSignalSema(vq_sema, 1); }
void vrwb_worker_wait(void){ sceKernelWaitSema(vq_sema, 1, NULL); }
int vrwb_thread_stack(uintptr_t *lo, uintptr_t *hi){
    SceKernelThreadInfo i; memset(&i, 0, sizeof i); i.size = sizeof i;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &i) < 0 || !i.stack || !i.stackSize) return 0;
    *lo = (uintptr_t)i.stack; *hi = *lo + (uintptr_t)i.stackSize; return 1;
}
int vrwb_backend_thread(void){
    const uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
    const unsigned n = __atomic_load_n(&bt_n, __ATOMIC_ACQUIRE);
    for (unsigned k = 0; k < n; k++) if (sp >= bt_lo[k] && sp < bt_hi[k]) return 1;
    return 0;
}

int vrwg_boot(void){
    if (B.booted) { fprintf(stderr, "VRWG BOOT again: ready=%d\n", B.ready); return B.ready; }
    B.booted = 1;
    for (unsigned i = 0; i < VRWG_SLOTS; i++) B.slot[i].free_sem = -1;
    B.work_sem = B.overlay_sem = B.go_sem = B.done_sem = B.render_thread = B.present_thread = -1;
    int rc;

    /* GXM without a display queue: save_dialog_vita.c's wrapper adds the firmware dialog's */
    /* vrw193: parameter buffer size A/B. A full parameter buffer makes GXM split a scene into
     * partial renders (every tile stored and reloaded mid-scene); fight frames grow with geometry
     * even when no pixel is drawn (vrw143d). ux0:data/sho_native/vrw_pb_mb.txt = size in MB
     * (16..64, multiple of 4); no file = the SDK default 16 MB. If the bigger size is refused,
     * the default is used and the log says so. */
    SceGxmInitializeParams ip; memset(&ip, 0, sizeof ip);
    unsigned pb_mb = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE >> 20;
    {
        FILE *f = fopen("ux0:data/sho_native/vrw_pb_mb.txt", "rb");
        if (f) {
            char t[8]; const size_t n = fread(t, 1, sizeof t, f); unsigned v = 0;
            for (size_t i = 0; i < n && t[i] >= '0' && t[i] <= '9'; i++) v = v * 10u + (unsigned)(t[i] - '0');
            if (v >= 16u && v <= 64u) pb_mb = v & ~3u;
            fclose(f);
        }
    }
    ip.parameterBufferSize = pb_mb << 20;
    rc = sceGxmInitialize(&ip);
    fprintf(stderr, "VRWG PB asked_mb=%u rc=%08X (ux0:data/sho_native/vrw_pb_mb.txt, default %u)\n",
            pb_mb, (unsigned)rc, (unsigned)(SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE >> 20));
    if (rc < 0 && ip.parameterBufferSize != SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE) {
        ip.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
        rc = sceGxmInitialize(&ip);
        fprintf(stderr, "VRWG PB fallback_mb=%u rc=%08X\n", (unsigned)(SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE >> 20), (unsigned)rc);
    }
    if (rc < 0) return refuse("sceGxmInitialize", rc);

    /* the slots first: slot 0 is the status screen */
    volatile unsigned int *region = sceGxmGetNotificationRegion();
    if (!region) return refuse("sceGxmGetNotificationRegion", -1);
    {   /* vrw212: 4 slots (one more frame of slack between the render thread and the display); ux0:data/sho_native/vrw_slots3.txt "1" = 3 */
        FILE *f = fopen("ux0:data/sho_native/vrw_slots3.txt", "rb"); char c = 0;
        if (f) { if (fread(&c, 1, 1, f) != 1) c = 0; fclose(f); }
        B.nslots = c == '1' ? 3u : VRWG_SLOTS;
    }
    for (unsigned i = 0; i < B.nslots; i++) {
        vrwg_slot *s = &B.slot[i];
        if (!vrwb_mem_alloc(&s->mem, "vrw_slot", VRWG_SLOT_BYTES, VRWB_MEM_FAST | VRWB_MEM_GPU_RW)) {
            if (i == 3u) { fprintf(stderr, "VRWG SLOTS fourth slot: no memory, 3 slots\n"); B.nslots = 3u; break; }
            return refuse("slot memory", (int)i);
        }
        B.cdram_bytes += s->mem.bytes;
        s->pixels = (uint32_t *)(void *)s->mem.base;
        memset(s->pixels, 0, VRWG_SLOT_BYTES);
        s->note.address = region + VRWG_NOTE_FIRST + i; *s->note.address = 0; s->note.value = 0;
        /* slot 0 starts on the screen (status): free after the first flip; 1 and 2 are free */
        s->free_sem = sceKernelCreateSema("vrw_slot_free", 0, i ? 1 : 0, 1, NULL);
        if (s->free_sem < 0) return refuse("slot semaphore", s->free_sem);
    }
    B.slots_ok = 1;

    /* the context (gxm_core.inc init_gxm: host memory, the SDK's default ring sizes) */
    SceGxmContextParams cp; memset(&cp, 0, sizeof cp);
    cp.hostMem = host_block("vrwg_context_host", SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE); cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    cp.vdmRingBufferMem = gxm_block("vrwg_vdm_ring", SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE, BLK_RING, NULL);
    cp.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
    cp.vertexRingBufferMem = gxm_block("vrwg_vertex_ring", SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE, BLK_RING, NULL);
    cp.vertexRingBufferMemSize = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
    cp.fragmentRingBufferMem = gxm_block("vrwg_fragment_ring", SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE, BLK_RING, NULL);
    cp.fragmentRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
    cp.fragmentUsseRingBufferMem = gxm_block("vrwg_fragment_usse_ring", SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE, BLK_FRAGMENT_USSE, &cp.fragmentUsseRingBufferOffset);
    cp.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
    if (!cp.hostMem || !cp.vdmRingBufferMem || !cp.vertexRingBufferMem || !cp.fragmentRingBufferMem || !cp.fragmentUsseRingBufferMem)
        return refuse("context memory", -1);
    if ((rc = sceGxmCreateContext(&cp, &B.ctx)) < 0) { B.ctx = NULL; return refuse("sceGxmCreateContext", rc); }

    /* the shader patcher (init_gxm: 512 KB buffer, 256 KB vertex USSE, 512 KB fragment USSE) */
    SceGxmShaderPatcherParams pp; memset(&pp, 0, sizeof pp);
    pp.hostAllocCallback = patcher_alloc; pp.hostFreeCallback = patcher_free;
    pp.bufferMemSize = 512u * 1024u; pp.bufferMem = gxm_block("vrwg_patcher_buffer", pp.bufferMemSize, BLK_GPU_RW, NULL);
    pp.vertexUsseMemSize = 256u * 1024u; pp.vertexUsseMem = gxm_block("vrwg_patcher_vertex_usse", pp.vertexUsseMemSize, BLK_VERTEX_USSE, &pp.vertexUsseOffset);
    pp.fragmentUsseMemSize = 512u * 1024u; pp.fragmentUsseMem = gxm_block("vrwg_patcher_fragment_usse", pp.fragmentUsseMemSize, BLK_FRAGMENT_USSE, &pp.fragmentUsseOffset);
    if (!pp.bufferMem || !pp.vertexUsseMem || !pp.fragmentUsseMem) return refuse("patcher memory", -1);
    if ((rc = sceGxmShaderPatcherCreate(&pp, &B.patcher)) < 0) { B.patcher = NULL; return refuse("sceGxmShaderPatcherCreate", rc); }

    /* the run-time shader compiler */
    /* the standard place first, then ScePiglet's (the same order as vitaGL, gxm.c start_shader_compiler);
     * every try is logged with its result */
    {
        static const char *const where[] = {"ur0:/data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx"};
        rc = -1;
        for (unsigned k = 0; k < sizeof where / sizeof *where && rc < 0; k++) {
            rc = sceKernelLoadStartModule(where[k], 0, NULL, 0, NULL, NULL);
            fprintf(stderr, "VRWG COMPILER path=%s rc=%08X\n", where[k], (unsigned)rc);
        }
        if (rc < 0) return refuse("load libshacccg.suprx", rc);
    }
    if ((rc = sceShaccCgSetDefaultAllocator(malloc, free)) < 0) return refuse("sceShaccCgSetDefaultAllocator", rc);
    if ((rc = sceKernelCreateLwMutex(&B.compile_mutex, "vrw_compile", 0, 0, NULL)) < 0) return refuse("compile mutex", rc);
    fprintf(stderr, "VRWG COMPILER %s\n", sceShaccCgGetVersionString());
    B.compiler_ready = 1;

    /* the overlay: one CPU buffer, empty. vrw210b: mapped for the GPU (cached LPDDR, like the meshes the CPU writes) so the
     * display thread merges it with the transfer engine instead of CPU stores into the uncached CDRAM slot (vrw210: ~65 us a
     * row, 1.7-3.3 ms of CPU2 a frame while the slot stays held). ux0:data/sho_native/vrw_merge_gpu.txt "0" = the CPU merge. */
    {
        FILE *f = fopen("ux0:data/sho_native/vrw_merge_gpu.txt", "rb"); char c = '1';
        if (f) { if (fread(&c, 1, 1, f) != 1) c = '1'; fclose(f); }
        if (c != '0' && vrwb_mem_alloc(&B.overlay_mem, "vrwg_overlay", VRWG_SLOT_BYTES, VRWB_MEM_GPU_RW)) {
            B.overlay = (uint32_t *)(void *)B.overlay_mem.base; B.merge_gpu = 1;
        } else B.overlay = host_block("vrwg_overlay", VRWG_SLOT_BYTES);
        fprintf(stderr, "VRWG OVERLAY merge=%s (ux0:data/sho_native/vrw_merge_gpu.txt 0 = CPU)\n", B.merge_gpu ? "gpu_transfer" : "cpu");
    }
    if (!B.overlay) return refuse("overlay memory", -1);
    memset(B.overlay, 0, VRWG_SLOT_BYTES);

    /* the threads and their semaphores (present127, render155) */
    B.work_sem = sceKernelCreateSema("vrw_present_work", 0, 0, (int)B.nslots, NULL);
    B.overlay_sem = sceKernelCreateSema("vrw_overlay_free", 0, 1, 1, NULL);
    B.go_sem = sceKernelCreateSema("vrw_render_go", 0, 0, 1, NULL);
    B.done_sem = sceKernelCreateSema("vrw_render_done", 0, 0, 1, NULL);
    if (B.work_sem < 0 || B.overlay_sem < 0 || B.go_sem < 0 || B.done_sem < 0) return refuse("frame semaphores", -1);
    {   /* vrw192a: the overlay merge's A/B switch (merge_row) */
        FILE *f = fopen("ux0:data/sho_native/vrw_merge_old.txt", "rb"); char c = 0;
        if (f) { if (fread(&c, 1, 1, f) != 1) c = 0; fclose(f); }
        merge_old = c == '1';
        fprintf(stderr, "VRWG MERGE mode=%s (ux0:data/sho_native/vrw_merge_old.txt 1 = old)\n", merge_old ? "old_pixels" : "neon_runs");
    }
    B.cur = 1;   /* slot 0 holds the status screen until the first flip */
    B.present_thread = make_thread("vrw_present", present_entry, 64u * 1024u, SCE_KERNEL_CPU_MASK_USER_2);
    if (B.present_thread < 0) return refuse("display thread", B.present_thread);
    const int raised = sceKernelChangeThreadPriority(B.present_thread, DISPLAY_PRIORITY);
    if (raised < 0) fprintf(stderr, "VRWG DISPLAY priority not raised %08X\n", (unsigned)raised);
    B.render_thread = make_thread("vrw_render", render_entry, 512u * 1024u, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);   /* vrw184: back on CPU1+2 (vrw183d: on CPU2 alone next to audio the GPU waited 2-3 ms a frame for work) */
    if (B.render_thread < 0) return refuse("render thread", B.render_thread);

    B.ready = 1;
    fprintf(stderr, "VRWG BOOT ok slots=%u slot_bytes=%u notifications=%u..%u gpu_bytes=%llu cdram_bytes=%llu host_bytes=%llu display_queue=0\n",
            B.nslots, VRWG_SLOT_BYTES, VRWG_NOTE_FIRST, VRWG_NOTE_FIRST + B.nslots - 1u,
            (unsigned long long)B.gpu_bytes, (unsigned long long)B.cdram_bytes, (unsigned long long)B.host_bytes);
    return 1;
}

/* ---- status screen ---- */
uint32_t *vrwg_status_pixels(void){ return B.slots_ok ? B.slot[0].pixels : NULL; }
void vrwg_status_show(void){
    if (!B.slots_ok) return;
    if (B.frames_started) { B.status_late++; return; }
    SceDisplayFrameBuf fb = { .size = sizeof fb, .base = B.slot[0].pixels, .pitch = VRWG_PITCH,
                              .pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, .width = VRWG_W, .height = VRWG_H };
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    B.status_shows++;
}

/* ---- overlay ---- */
uint32_t *vrwg_overlay(void){ return B.overlay; }
void vrwg_overlay_wait(void){
    if (!B.ready || B.overlay_held) return;
    const uint64_t at = sceKernelGetProcessTimeWide();
    if (sceKernelWaitSema(B.overlay_sem, 1, NULL) < 0) { fprintf(stderr, "VRWG OVERLAY wait failed\n"); return; }
    B.overlay_wait_us += sceKernelGetProcessTimeWide() - at;
    B.overlay_held = 1;
}

/* ---- frames ---- */
void vrwg_join(void){
    if (!B.pending) return;
    const uint64_t at = sceKernelGetProcessTimeWide();
    sceKernelWaitSema(B.done_sem, 1, NULL);
    __sync_synchronize();
    B.pending = 0;
    B.join_us += sceKernelGetProcessTimeWide() - at;
}
void vrwg_publish(void (*render)(void)){
    if (!B.ready) {
        if (!B.publish_refused++) fprintf(stderr, "VRWG PUBLISH refused: backend not ready\n");
        return;
    }
    if (B.pending) { B.publish_joins++; vrwg_join(); }
    B.frames_started = 1;
    B.render_fn = render;
    __sync_synchronize();
    if (sceKernelSignalSema(B.go_sem, 1) < 0) { fprintf(stderr, "VRWG PUBLISH signal failed\n"); return; }
    B.pending = 1; B.publishes++;
}
/* on the render thread: the current slot, once it is free */
uint32_t *vrwp_target(unsigned *pitch, SceGxmNotification **done){
    if (!B.ready) return NULL;
    vrwg_slot *s = &B.slot[B.cur];
    if (!B.claimed) {
        const uint64_t at = sceKernelGetProcessTimeWide();
        if (sceKernelWaitSema(s->free_sem, 1, NULL) < 0) { B.claim_fail++; return NULL; }
        B.claim_us += sceKernelGetProcessTimeWide() - at; B.claims++;
        if (s->note.value == UINT32_MAX) { B.claim_fail++; sceKernelSignalSema(s->free_sem, 1); return NULL; }
        s->note.value++;
        B.claimed = 1;
    }
    *pitch = VRWG_PITCH; *done = &s->note;
    return s->pixels;
}
void vrwp_target_done(void){ B.target_done++; }
/* vrw31: the pixels of the last slot queued for the display (the frame shown last), NULL none */
const uint32_t *vrwg_last_shown(unsigned *pitch){
    if (!B.ready || !B.queued) return NULL;
    *pitch = VRWG_PITCH;
    return B.slot[B.queue[(B.queued - 1u) % B.nslots]].pixels;
}
void vrwg_show(unsigned y0, unsigned y1){ vrwg_show_rows(y0, y1, NULL); }
void vrwg_show_rows(unsigned y0, unsigned y1, const uint32_t rows[17]){
    if (!B.ready) return;
    if (!B.claimed) { B.show_empty++; return; }   /* render() drew into no slot: nothing new to show */
    if (y1 > VRWG_H) y1 = VRWG_H;
    if (y0 > y1) y0 = y1;
    vrwg_slot *s = &B.slot[B.cur];
    if (y1 > y0 && !B.overlay_held) vrwg_overlay_wait();
    s->y0 = y0; s->y1 = y1; s->merge = y1 > y0 && B.overlay_held;
    if (rows) memcpy(s->rows, rows, sizeof s->rows); else memset(s->rows, 0xFF, sizeof s->rows);   /* vrw140 */
    if (s->merge) B.overlay_held = 0;   /* the display thread gives it back after the merge */
    B.queue[B.queued % B.nslots] = B.cur; B.queued++;
    s->shown_us = sceKernelGetProcessTimeWide(); __atomic_add_fetch(&P.queued_n, 1u, __ATOMIC_RELAXED);   /* vrw214 */
    __sync_synchronize();
    sceKernelSignalSema(B.work_sem, 1);
    B.cur = (B.cur + 1u) % B.nslots; B.claimed = 0; B.shown++;
}

/* vrw214: one line per bench row, the counters then start again */
void vrwg_pace_reset(void){
    __atomic_store_n(&P.n, 0u, __ATOMIC_RELAXED); __atomic_store_n(&P.lat_sum_ms100, 0u, __ATOMIC_RELAXED); __atomic_store_n(&P.lat_max_us, 0u, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < 5u; i++) { __atomic_store_n(&P.lat[i], 0u, __ATOMIC_RELAXED); __atomic_store_n(&P.depth[i], 0u, __ATOMIC_RELAXED); }
    for (unsigned i = 0; i < 4u; i++) __atomic_store_n(&P.iv[i], 0u, __ATOMIC_RELAXED);
}
void vrwg_pace_report(const char *label){
    const uint32_t n = __atomic_exchange_n(&P.n, 0u, __ATOMIC_RELAXED), sum = __atomic_exchange_n(&P.lat_sum_ms100, 0u, __ATOMIC_RELAXED);
    const uint32_t mx = __atomic_exchange_n(&P.lat_max_us, 0u, __ATOMIC_RELAXED);
    uint32_t l[5], d[5], v[4];
    for (unsigned i = 0; i < 5u; i++) { l[i] = __atomic_exchange_n(&P.lat[i], 0u, __ATOMIC_RELAXED); d[i] = __atomic_exchange_n(&P.depth[i], 0u, __ATOMIC_RELAXED); }
    for (unsigned i = 0; i < 4u; i++) v[i] = __atomic_exchange_n(&P.iv[i], 0u, __ATOMIC_RELAXED);
    fprintf(stderr, "VRWG PACE name=%s flips=%u lat_avg_ms=%.2f lat_max_ms=%.2f lat_le17=%u le34=%u le50=%u le67=%u gt67=%u "
            "depth1=%u depth2=%u depth3=%u depth4plus=%u flip_vblanks1=%u v2=%u v3plus=%u v0=%u\n",
            label ? label : "-", n, n ? sum / 100.0 / n : 0.0, mx / 1000.0, l[0], l[1], l[2], l[3], l[4],
            d[1], d[2], d[3], d[4], v[1], v[2], v[3], v[0]);
}

void vrwg_report(void){
    const unsigned flips = __atomic_load_n(&B.flips, __ATOMIC_RELAXED), setbuf_fail = __atomic_load_n(&B.setbuf_fail, __ATOMIC_RELAXED);
    const double render_ms = __atomic_exchange_n(&B.render_us, 0u, __ATOMIC_RELAXED) / 1000.0;
    const double note_ms = __atomic_exchange_n(&B.note_wait_us, 0u, __ATOMIC_RELAXED) / 1000.0;
    const double merge_ms = __atomic_exchange_n(&B.merge_us, 0u, __ATOMIC_RELAXED) / 1000.0;
    const unsigned rows = __atomic_exchange_n(&B.merged_rows, 0u, __ATOMIC_RELAXED);
    fprintf(stderr, "VRWG REPORT publishes=%llu shown=%llu flips=%u show_empty=%llu publish_joins=%llu join_ms=%.3f render_ms=%.3f render_jobs=%llu "
            "claim_ms=%.3f claims=%llu claim_fail=%llu note_wait_ms=%.3f merge_ms=%.3f merged_rows=%u overlay_wait_ms=%.3f setbuf_fail=%u "
            "status_shows=%llu status_late=%llu compiles=%llu cache_hits=%llu compile_fail=%llu compile_ms=%.3f merge_gpu=%d bands=%u band_fail=%u\n",
            (unsigned long long)B.publishes, (unsigned long long)B.shown, flips, (unsigned long long)B.show_empty,
            (unsigned long long)B.publish_joins, B.join_us / 1000.0, render_ms, (unsigned long long)B.render_jobs,
            B.claim_us / 1000.0, (unsigned long long)B.claims, (unsigned long long)B.claim_fail, note_ms, merge_ms,
            rows, B.overlay_wait_us / 1000.0, setbuf_fail,
            (unsigned long long)B.status_shows, (unsigned long long)B.status_late, (unsigned long long)B.compiles, (unsigned long long)B.cache_hits,
            (unsigned long long)B.compile_fail, B.compile_us / 1000.0,
            B.merge_gpu, __atomic_exchange_n(&B.merge_gpu_bands, 0u, __ATOMIC_RELAXED), __atomic_exchange_n(&B.merge_gpu_fail, 0u, __ATOMIC_RELAXED));
    /* the times and merged rows are per report window */
    B.join_us = B.claim_us = B.overlay_wait_us = 0;
}
