/* F1 E5b: the native renderer F1 in shadow mode on the Vita (SHO_BENCH_REC
 * builds). F1 builds every frame next to the old path from what the game holds,
 * draws nothing, compares its frame with what the old path did and logs the
 * result and its cost. Platform layer only: the adapter, the core and the
 * comparison are the portable f1/ files the PC stand runs on recordings.
 *
 * Game thread (origins_debug_frame, frame hook 088DBFCC): at each frame end the
 * recorder's collectors (sho_bench_rec.c, bench/sho_rec_shadow.h) hand the frame
 * that ended over in one of two table sets and are re-armed into the other; the
 * game thread never waits: when the worker is still busy the frame is skipped
 * (counted). It also prints the worker's finished log text.
 * Worker "sho_f1" (CPU2, the lowest priority: CPU0 is the game, CPU1 the render
 * worker alone, CPU3 the system's): first the archive index (from
 * ux0:data/sho_native/f1/index.bin, else built from SH.ARC inside app0:/game.iso
 * and saved there); then per handed frame: adapter (f1_rw_adapter.c, entries
 * loaded on demand into the cache), passes, draws, the GXM state and uniforms of
 * every draw the backend would take, the shadow comparison (f1_shadow.c).
 * Memory: one memblock (the F1 arena, first-fit with free) for the table sets,
 * the index, the adapter, the core's frame structures and the entry cache.
 *
 * Switch: ux0:data/sho_native/f1_shadow.txt: "0" off; absent or anything else on
 * (the default of this build). Words in it: every=N (hand over one frame in N,
 * default 1), budget=MB (entry cache, default: what the arena leaves).
 * The bench scenario can change it while running (sho_f1_shadow_control: step
 * `f1 on|off|every=N`; off = no collection on the game thread, the worker idle),
 * wait for the index (sho_f1_shadow_index_ready: `wait <s> until=f1_index`) and
 * close the last zone's report at BENCH DONE (sho_f1_shadow_finish).
 *
 * Log (boot.log, every ~300 compared frames per zone and at a zone change):
 *   F1 INDEX source=cache|built entries= models= ... ms=
 *   F1 ZONE zone=<name> final=0|1
 *   F1 SHADOW frames= built= match= mismatch= fallback= | program=ok/n member= pvs= order= fog= keys= | ...
 *   F1 SHADOW REFUSED ... (what the old path keeps drawing: unresolved models, GXM refusals)
 *   F1 SHADOW MISMATCH reason="..." count= first="..."
 *   F1 FALLBACK reason=<r> frames=<n>
 *   PERF F1 zone= frames= collect_ms=avg/max adapter_ms= passes_ms= draws_ms= gxm_ms= check_ms= total_ms= load_ms= loads= skipped_busy= worker_busy_pct=
 *           every= parts_us=<f1a_part_name order, avg per frame> resolves= weak_hits= cpu_ms= cpu_pct= preempt=
 *     (all *_ms wall time of the worker; cpu_ms its run clocks per compared frame and
 *      cpu_pct its share of the interval since the last report, from sceKernelGetThreadInfo
 *      once per report; worker_busy_pct = wall time in frames / the interval)
 *   F1 MEM arena= used= peak= tables= index= cache_resident= cache_peak= budget= gpu_estimate=
 *
 * E5d (2026-11-13): F1 draws the world sectors (f1/f1_sector_draw.h). The worker makes
 * the zone's world entries resident with their GPU blocks (vertex / index streams,
 * texels, palettes) in a GPU-mapped pool ("sho_f1_gpu", uncached, mapped read-only for
 * the GPU) and, after each adapter frame, builds one draw record per resolved sector
 * (meshes, GXM state per program, SceGxmTexture) into a table the game thread reads
 * without locks. The game thread (world_scene_native.c -> sho_f1_sector) asks the table
 * at each sector render call of a main program's world pass; a taken sector puts one
 * marker into the frame's record stream (ngu_native_f1) and the game's sector renderer
 * does not run; ngx_f1_draw.inc draws the record at that place on the render thread.
 * Frames are handed to the worker only when the game thread met a sector the table
 * lacks (a resolve frame, at most one in 8 frames) or the shadow comparison is on
 * (`f1 on|every=N`; off by default in this build: it cost 2-3 ms). Records and GPU
 * blocks are freed only after the render thread drew a frame 3 later than the last
 * that could name them (sho_f1d_drawn_frame), or 3 s later.
 * Switches: ux0:data/sho_native/f1_draw.txt "0" = draw off at start (default on);
 * bench step `f1 draw on|off` (sho_f1_draw_control). f1_shadow.txt "0" = F1 off.
 * Log (game thread, every 300 frames and at each switch):
 *   PERF F1DRAW zone= frames= draw= calls= taken= hidden= meshes= decide_us= | old: off= pass= lamp= torch=
 *     unknown= stale= mesh= callback= marker= | records= resolves= pool_used= pool_peak= pending= ...
 *   (render thread: PERF F1DRAW_GPU, ngx_f1_draw.inc) */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/stat.h>
#include <psprecomp/mem.h>
#include "thread183.h"
#include "bench/sho_bench_io.h"
#include "bench/sho_rec_shadow.h"
#include "f1/f1_rw_adapter.h"
#include "f1/f1_shadow.h"
#include "f1/f1_gxm.h"
#include "f1/f1_sector_draw.h"
#include "f1/f1_marker.h"
#include <psp2/gxm.h>

#define F1V_DIR      "ux0:data/sho_native/f1"
#define F1V_INDEX    F1V_DIR "/index.bin"
#define F1V_FLAG     "ux0:data/sho_native/f1_shadow.txt"
const char *sho_game_iso(void);   /* host.c: ux0:data/sho_native/game.iso or app0:/game.iso */
#define F1V_ISO      sho_game_iso()
#define F1V_REPORT   300u           /* compared frames between reports */
#define F1V_RESERVE  (24u << 20)    /* user memory left to the game (f1d2: 16 -> 24 MB: f1d1 left it 6.3 MB by the 8th zone, f1s2 ~19 MB) */
#define F1V_ARENA_MAX (12u << 20)   /* f1d7: 20 -> 12 MB: the tables cut 13.4 -> 4.3 MB, the cache keeps ~5 MB, the game gets 8 MB more */
/* history: E5d: 28 -> 24 MB, the GPU pool takes the rest; f1d2: 20 MB (cache ~5 MB: the stand takes the same on f1rec2) */
#define F1V_DRAWFLAG "ux0:data/sho_native/f1_draw.txt"
#define F1V_POOL_MAX (10u << 20)    /* f1d2: 16 -> 10 MB (stand e5d --pool 10: the same sectors taken as with 14, f1rec2) */
#define F1V_POOL_MIN (6u << 20)
#define F1V_ARENA_MIN (12u << 20)

static uint64_t now_us(void){ return sceKernelGetProcessTimeWide(); }
static uint64_t thread_cpu_us(int tid);   /* f1d8 */
static uint64_t self_cpu_us(void);

/* ---- the F1 arena: first-fit with free (16-byte blocks, sorted free list, coalescing) ---- */
typedef struct fblk { uint32_t size; uint32_t used; struct fblk *next; uint32_t pad; } fblk;   /* 16 bytes */
static struct { uint8_t *base; uint32_t bytes, used, peak; fblk *free; SceUID uid; } AR;
static void *ar_alloc(void *u, size_t n, size_t al, int kind){
    (void)u; (void)al; (void)kind;
    const uint32_t need = (uint32_t)((n + sizeof(fblk) + 15u) & ~(size_t)15u);
    fblk **pp = &AR.free;
    for (fblk *b = AR.free; b; pp = &b->next, b = b->next) {
        if (b->size < need) continue;
        if (b->size - need >= 64u) {
            fblk *r = (fblk *)((uint8_t *)b + need); r->size = b->size - need; r->used = 0; r->next = b->next;
            *pp = r; b->size = need;
        } else *pp = b->next;
        b->used = 1; b->next = NULL;
        AR.used += b->size; if (AR.used > AR.peak) AR.peak = AR.used;
        return (uint8_t *)b + sizeof(fblk);
    }
    return NULL;
}
static uint32_t ar_largest(void){ uint32_t m = 0; for (fblk *b = AR.free; b; b = b->next) if (b->size > m) m = b->size; return m; }   /* f1d6 */
static void ar_free(void *u, void *p, int kind){
    (void)u; (void)kind;
    if (!p) return;
    fblk *b = (fblk *)((uint8_t *)p - sizeof(fblk));
#ifdef SHO_F1_HOST_TEST
    memset(p, 0xDB, b->size - sizeof(fblk));   /* tests/f1_draw_toggle_test.c: a read after the free shows */
#endif
    b->used = 0; AR.used -= b->size;
    fblk *prev = NULL, *cur = AR.free;
    while (cur && cur < b) { prev = cur; cur = cur->next; }
    b->next = cur;
    if (prev) prev->next = b; else AR.free = b;
    if (cur && (uint8_t *)b + b->size == (uint8_t *)cur) { b->size += cur->size; b->next = cur->next; }
    if (prev && (uint8_t *)prev + prev->size == (uint8_t *)b) { prev->size += b->size; prev->next = b->next; }
}
/* ---- E5d: the GPU pool (64-byte blocks: GXM palettes / texels stay 64-aligned) ---------- */
#define GP_HDR 64u
static struct { uint8_t *base; uint32_t bytes, used, peak; fblk *free; SceUID uid; uint32_t failures; } GP;
static int in_gp(const void *p){ return GP.base && (const uint8_t *)p >= GP.base && (const uint8_t *)p < GP.base + GP.bytes; }
static void *gp_alloc(size_t n){
    const uint32_t need = (uint32_t)((n + GP_HDR + GP_HDR - 1u) & ~(size_t)(GP_HDR - 1u));
    fblk **pp = &GP.free;
    for (fblk *b = GP.free; b; pp = &b->next, b = b->next) {
        if (b->size < need) continue;
        if (b->size - need >= 4u * GP_HDR) {
            fblk *r = (fblk *)((uint8_t *)b + need); r->size = b->size - need; r->used = 0; r->next = b->next;
            *pp = r; b->size = need;
        } else *pp = b->next;
        b->used = 1; b->next = NULL;
        GP.used += b->size; if (GP.used > GP.peak) GP.peak = GP.used;
        return (uint8_t *)b + GP_HDR;
    }
    GP.failures++;
    return NULL;
}
static void gp_release(void *p){
    fblk *b = (fblk *)((uint8_t *)p - GP_HDR);
#ifdef SHO_F1_HOST_TEST
    memset(p, 0xDB, b->size - GP_HDR);
#endif
    b->used = 0; GP.used -= b->size;
    fblk *prev = NULL, *cur = GP.free;
    while (cur && cur < b) { prev = cur; cur = cur->next; }
    b->next = cur;
    if (prev) prev->next = b; else GP.free = b;
    if (cur && (uint8_t *)b + b->size == (uint8_t *)cur) { b->size += cur->size; b->next = cur->next; }
    if (prev && (uint8_t *)prev + prev->size == (uint8_t *)b) { prev->size += b->size; prev->next = b->next; }
}
static int gp_init(uint32_t bytes){
    GP.uid = sceKernelAllocMemBlock("sho_f1_gpu", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes, NULL);
    if (GP.uid < 0) return 0;
    void *base = NULL;
    if (sceKernelGetMemBlockBase(GP.uid, &base) < 0 || !base || sceGxmMapMemory(base, bytes, SCE_GXM_MEMORY_ATTRIB_READ) < 0) { sceKernelFreeMemBlock(GP.uid); GP.uid = -1; return 0; }
    GP.base = base; GP.bytes = bytes; GP.used = GP.peak = 0;
    GP.free = (fblk *)GP.base; GP.free->size = bytes; GP.free->used = 0; GP.free->next = NULL;
    return 1;
}
/* blocks the render thread may still read: freed once it drew a frame 3 past the fence, or 3 s later */
volatile uint32_t sho_f1d_drawn_frame;
typedef struct { void *p; uint32_t fence; uint32_t pool; uint64_t t; } dfree;
#define DF_CAP 16384u
static dfree DF[DF_CAP]; static uint32_t ndf; static uint64_t df_overflow, df_freed;
static volatile uint32_t g_frame_no;   /* the game thread's frame counter (G.frame_no), read by the worker */
static void defer_free(void *p, int pool){
    if (!p) return;
    if (ndf == DF_CAP) { df_overflow++; return; }   /* leaked rather than freed early */
    DF[ndf].p = p; DF[ndf].fence = g_frame_no; DF[ndf].pool = (uint32_t)pool; DF[ndf].t = now_us(); ndf++;
}
static void reclaim(void){
    const uint32_t drawn = sho_f1d_drawn_frame; const uint64_t t = now_us(); uint32_t k = 0;
    for (uint32_t i = 0; i < ndf; i++) {
        const dfree *d = &DF[i];
        if ((int32_t)(drawn - (d->fence + 3u)) >= 0 || t - d->t > 3000000u) { if (d->pool) gp_release(d->p); else ar_free(NULL, d->p, F1_MEM_CPU); df_freed++; }
        else DF[k++] = *d;
    }
    ndf = k;
}
static void *mix_alloc(void *u, size_t n, size_t al, int kind){
    if (kind == F1_MEM_GPU && GP.base) {
        void *p = gp_alloc(n);
        if (!p && ndf) { reclaim(); p = gp_alloc(n); }   /* f1d10: freed blocks waited in DF while the worker sat in one long frame (f1d9: 383 pending, 0 freed) */
        return p;
    }
    return ar_alloc(u, n, al, kind);
}
static void mix_free(void *u, void *p, int kind){
    if (!p) return;
    if (in_gp(p)) { defer_free(p, 1); return; }
    ar_free(u, p, kind);
}
static const f1_alloc g_ar = { mix_alloc, mix_free, NULL };
static void *arc_al(void *u, size_t n){ return ar_alloc(u, n, 16, F1_MEM_CPU); }
static void arc_rl(void *u, void *p){ ar_free(u, p, F1_MEM_CPU); }
static int ar_init(uint32_t bytes){
    AR.uid = sceKernelAllocMemBlock("sho_f1", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, bytes, NULL);
    if (AR.uid < 0) return 0;
    void *base = NULL;
    if (sceKernelGetMemBlockBase(AR.uid, &base) < 0 || !base) { sceKernelFreeMemBlock(AR.uid); return 0; }
    AR.base = base; AR.bytes = bytes; AR.used = AR.peak = 0;
    AR.free = (fblk *)AR.base; AR.free->size = bytes; AR.free->used = 0; AR.free->next = NULL;
    return 1;
}

/* ---- the disc image: SH.ARC's byte range (ISO 9660 path walk) -------------------------- */
static int iso_read(FILE *f, uint64_t off, void *dst, size_t n){ return !fseek(f, (long)off, SEEK_SET) && fread(dst, 1, n, f) == n; }
static int iso_find(FILE *f, const char *path, uint32_t *lba, uint32_t *size){
    uint8_t pvd[2048];
    if (!iso_read(f, 16u * 2048u, pvd, sizeof pvd) || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5)) return 0;
    uint32_t dl, ds; memcpy(&dl, pvd + 156 + 2, 4); memcpy(&ds, pvd + 156 + 10, 4);
    static uint8_t sec[2048];
    while (*path == '/') path++;
    while (*path) {
        const char *e = strchr(path, '/'); const size_t len = e ? (size_t)(e - path) : strlen(path);
        int found = 0;
        for (uint32_t o = 0; o < ds && !found; o += 2048u) {
            if (!iso_read(f, (uint64_t)(dl + o / 2048u) * 2048u, sec, sizeof sec)) return 0;
            for (uint32_t q = 0; q < 2048u && sec[q] && !found;) {
                const uint8_t rl = sec[q], nl = sec[q + 32]; const char *nm = (const char *)sec + q + 33;
                size_t cl = nl; for (size_t k = 0; k < nl; k++) if (nm[k] == ';') { cl = k; break; }
                if (cl == len && !strncasecmp(nm, path, len)) { memcpy(&dl, sec + q + 2, 4); memcpy(&ds, sec + q + 10, 4); found = 1; }
                q += rl;
            }
        }
        if (!found) return 0;
        path += len; while (*path == '/') path++;
    }
    *lba = dl; *size = ds;
    return 1;
}

/* ---- state ------------------------------------------------------------------------------ */
typedef struct {
    uint64_t frames, collect_us, collect_max, adapter_us, adapter_max, passes_us, draws_us, gxm_us, check_us, total_us, total_max, load_us, skipped_busy;
    uint64_t part_us[F1A_PART_COUNT], resolves, weak_hits;
    uint32_t loads0;
} f1v_perf;
/* the interval since the last report (busy share, run clocks) */
typedef struct { uint64_t t0, busy_us, clocks0, frames0; uint32_t preempt0; int clocks_ok; } f1v_interval;
static struct {
    int state;                       /* 0 not started, 1 on, -1 off */
    int every, armed, cur, index_ready;
    uint32_t frame_no;
    void *set[2]; uint32_t set_bytes;
    sho_rec_shadow_view view[2];
    char zone_job[48];
    SceUID thread, sema;
    _Atomic int job;                 /* -1 none, else the set the worker owns */
    /* game-thread side counters (read by the worker for its PERF line) */
    _Atomic uint64_t collect_us, collect_max, collected, skipped_busy;
    /* the worker's finished text, printed by the game thread */
    char text[2][8192]; _Atomic int text_ready[2]; int text_next;
    double budget_mb;
    _Atomic int flush;               /* 1 report now, 2 final report (bench done) */
    /* E5d */
    int draw_on, job_check[2], cur_check;
    _Atomic int want_resolve; uint32_t last_arm, backoff_until;
    uint32_t lamp_frame, torch_frame;   /* the last frame with a lamp scene pass / a torch section (+1) */
    struct { uint64_t frames, calls, taken, hidden, meshes, why[F1D_R_COUNT], decide_us, arms, arms_check; } ds;
    uint32_t ds_since; char ds_zone[48];
} G;
static struct {
    f1_arc arc; f1_index X; f1_cache C; f1a *A;
    f1_scene S; f1_passes P; f1_draws D;
    f1s_stats st; f1v_perf pf; char zone[48]; uint32_t since_report;
    f1v_interval iv; uint64_t frames_all; uint32_t index_bytes;
    float vu[F1G_VU_FLOATS], fu[F1G_FU_FLOATS];
    uint32_t tex_slot[4096]; const sho_rec_shadow_view *v;
    /* E5d: worlds' entries, the sector records */
    uint32_t records, built, refused[F1D_KINDS], publish_us, gpu_loads_failed, mesh_why[F1D_M_COUNT], retries; uint64_t resolves;
    /* f1d3b: where a sector is lost before its record (TO_TH: unknown on every call on the device, built on the stand) */
    struct { uint32_t frames, no_sectors, sectors, resolved, worlds_missing, fb_budget, fb_other, no_model, no_geom, alloc_fail, put_fail; } pub;
    /* f1d8: worker time per resolve frame (frame() up to publish), the wait from the shadow end to it */
    struct { uint32_t n; uint64_t wall_us, cpu_us, max_us, lag_us, armed_at; } tm;
    uint64_t rep_cpu0, rep_wall0, rep_lcpu0, rep_lwall0; uint32_t rep_loads0;
} W;

static void draw_report_tick(void);
static void post_text(const char *t){
    const int i = G.text_next;
    if (atomic_load_explicit(&G.text_ready[i], memory_order_acquire)) return;   /* the game thread has not printed the last one: drop */
    snprintf(G.text[i], sizeof G.text[i], "%s", t);
    atomic_store_explicit(&G.text_ready[i], 1, memory_order_release);
    G.text_next ^= 1;
}

/* ---- the worker -------------------------------------------------------------------------- */
static const uint8_t *v_mem(void *u, uint32_t addr, uint32_t n){
    (void)u;
    if (addr < PSP_RAM_BASE || (uint64_t)addr + n > (uint64_t)PSP_RAM_BASE + PSP_RAM_SIZE) return NULL;
    return (const uint8_t *)psp_mem_read_ptr(addr, n);
}
/* texture rows of the frame by (texture, raster), the newest row */
static const shrec_texture *v_tex(void *u, uint32_t t, uint32_t r){
    (void)u; const sho_rec_shadow_view *v = W.v;
    uint32_t s = ((t * 2654435761u) ^ r) & 4095u;
    for (uint32_t q = 0; q < 4096u; q++, s = (s + 1u) & 4095u) {
        const uint32_t i = W.tex_slot[s];
        if (!i) return NULL;
        const shrec_texture *x = &v->texture[i - 1u];
        if (x->texture == t && x->raster == r) return x;
    }
    return NULL;
}
static void tex_table(const sho_rec_shadow_view *v){
    memset(W.tex_slot, 0, sizeof W.tex_slot);
    for (uint32_t i = 0; i < v->ntexture && i < 4000u; i++) {
        uint32_t s = ((v->texture[i].texture * 2654435761u) ^ v->texture[i].raster) & 4095u;
        while (W.tex_slot[s] && !(v->texture[W.tex_slot[s] - 1u].texture == v->texture[i].texture && v->texture[W.tex_slot[s] - 1u].raster == v->texture[i].raster)) s = (s + 1u) & 4095u;
        W.tex_slot[s] = i + 1u;
    }
}

static int run_clocks(uint64_t *clocks, uint32_t *preempt){
    SceKernelThreadInfo info; memset(&info, 0, sizeof info); info.size = sizeof info;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) return 0;
    *clocks = info.runClocks; *preempt = info.threadPreemptCount;
    return 1;
}
static void interval_start(void){
    W.iv.t0 = now_us(); W.iv.busy_us = 0; W.iv.frames0 = W.frames_all;
    W.iv.clocks_ok = run_clocks(&W.iv.clocks0, &W.iv.preempt0);
}
static void report(int final){
    static char t[8192]; int n = 0;
    const f1v_perf *p = &W.pf; const double fr = p->frames ? (double)p->frames : 1.0;
    /* this interval: wall, the worker's run clocks (us) and preemptions */
    const uint64_t tn = now_us(), span = tn > W.iv.t0 ? tn - W.iv.t0 : 1u, ivf = W.frames_all - W.iv.frames0;
    uint64_t clocks = 0; uint32_t pre = 0; const int cok = W.iv.clocks_ok && run_clocks(&clocks, &pre);
    const double cpu_us = cok ? (double)(clocks - W.iv.clocks0) : -1000.0;
    n += snprintf(t + n, sizeof t - (size_t)n, "F1 ZONE zone=%s final=%d\n", W.zone[0] ? W.zone : "-", final);
    n += f1s_report(&W.st, t + n, (int)sizeof t - n);
    const uint64_t col = atomic_load(&G.collected), cus = atomic_load(&G.collect_us), cmax = atomic_load(&G.collect_max);
    if (n < (int)sizeof t)
        n += snprintf(t + n, sizeof t - (size_t)n, "PERF F1 zone=%s frames=%llu collect_ms=%.3f/%.3f adapter_ms=%.3f/%.3f passes_ms=%.3f draws_ms=%.3f gxm_ms=%.3f check_ms=%.3f total_ms=%.3f/%.3f load_ms=%.1f loads=%u skipped_busy=%llu worker_busy_pct=%.1f\n",
                      W.zone[0] ? W.zone : "-", (unsigned long long)p->frames, col ? cus / 1000.0 / (double)col : 0.0, cmax / 1000.0,
                      p->adapter_us / 1000.0 / fr, p->adapter_max / 1000.0, p->passes_us / 1000.0 / fr, p->draws_us / 1000.0 / fr, p->gxm_us / 1000.0 / fr, p->check_us / 1000.0 / fr,
                      p->total_us / 1000.0 / fr, p->total_max / 1000.0, p->load_us / 1000.0, W.C.loads - p->loads0, (unsigned long long)atomic_load(&G.skipped_busy),
                      100.0 * (double)W.iv.busy_us / (double)span);
    if (n < (int)sizeof t) {
        n += snprintf(t + n, sizeof t - (size_t)n, "PERF F1 zone=%s every=%d parts_us=", W.zone[0] ? W.zone : "-", G.every);
        for (unsigned k = 0; k < F1A_PART_COUNT && n < (int)sizeof t; k++) n += snprintf(t + n, sizeof t - (size_t)n, "%s%.0f", k ? "/" : "", (double)p->part_us[k] / fr);
        if (n < (int)sizeof t)
            n += snprintf(t + n, sizeof t - (size_t)n, " (%s/%s/%s/%s/%s/%s/%s/%s) resolves=%.2f weak_hits=%.2f cpu_ms=%.3f cpu_pct=%.1f preempt=%u interval_s=%.1f interval_frames=%llu\n",
                          f1a_part_name(0), f1a_part_name(1), f1a_part_name(2), f1a_part_name(3), f1a_part_name(4), f1a_part_name(5), f1a_part_name(6), f1a_part_name(7),
                          (double)p->resolves / fr, (double)p->weak_hits / fr, cok && ivf ? cpu_us / 1000.0 / (double)ivf : -1.0, cok ? 100.0 * cpu_us / (double)span : -1.0, cok ? pre - W.iv.preempt0 : 0u,
                          span / 1e6, (unsigned long long)ivf);
    }
    if (n < (int)sizeof t)
        n += snprintf(t + n, sizeof t - (size_t)n, "F1 MEM arena=%.1f used=%.1f peak=%.1f tables=%.1f index=%.1f cache_resident=%.1f cache_peak=%.1f budget=%.1f entries=%u evictions=%u load_failures=%u over_budget=%u gpu_estimate=%.1f (MB)\n",
                      AR.bytes / 1048576.0, AR.used / 1048576.0, AR.peak / 1048576.0, 2.0 * G.set_bytes / 1048576.0, W.index_bytes / 1048576.0,
                      W.C.used / 1048576.0, W.C.peak / 1048576.0, W.C.budget / 1048576.0, W.C.loads, W.C.evictions, W.C.failures, W.C.over_budget, W.C.trimmed / 1048576.0);
    post_text(t);
    W.since_report = 0;
    interval_start();
}
/* ---- E5d: the sector records (worker writes, game thread reads; no locks) ------------------ */
#define F1M_SLOTS 4096u
static _Atomic uint32_t MK[F1M_SLOTS];
static f1d_sector *_Atomic MV[F1M_SLOTS];
static uint32_t m_slot(uint32_t s){ s ^= s >> 15; s *= 0x2c1b3c6du; s ^= s >> 12; return s & (F1M_SLOTS - 1u); }
static const f1d_sector *map_get(uint32_t sector){
    uint32_t i = m_slot(sector);
    for (unsigned q = 0; q < 64u; q++, i = (i + 1u) & (F1M_SLOTS - 1u)) {
        const uint32_t k = atomic_load_explicit(&MK[i], memory_order_acquire);
        if (k == sector) return atomic_load_explicit(&MV[i], memory_order_acquire);
        if (!k) return NULL;
    }
    return NULL;
}
static int map_put(uint32_t sector, f1d_sector *r){
    uint32_t i = m_slot(sector);
    for (unsigned q = 0; q < 64u; q++, i = (i + 1u) & (F1M_SLOTS - 1u)) {
        const uint32_t k = atomic_load_explicit(&MK[i], memory_order_relaxed);
        if (k == sector) { f1d_sector *old = atomic_exchange_explicit(&MV[i], r, memory_order_acq_rel); if (old) { defer_free(old, 0); W.records--; } W.records++; return 1; }
        if (!k) { atomic_store_explicit(&MV[i], r, memory_order_release); atomic_store_explicit(&MK[i], sector, memory_order_release); W.records++; return 1; }
    }
    return 0;
}
/* every record (entry < 0: zone change) or those naming an archive entry (its blocks go) */
static void map_drop(int entry){
    for (uint32_t i = 0; i < F1M_SLOTS; i++) {
        f1d_sector *r = atomic_load_explicit(&MV[i], memory_order_relaxed);
        if (!r) continue;
        int hit = entry < 0;
        for (unsigned e = 0; e < r->nentries && !hit; e++) hit = r->entries[e] == (uint32_t)entry;
        if (!hit) continue;
        atomic_store_explicit(&MV[i], NULL, memory_order_release); defer_free(r, 0); W.records--;
    }
    if (entry < 0) for (uint32_t i = 0; i < F1M_SLOTS; i++) atomic_store_explicit(&MK[i], 0u, memory_order_release);
}
static void on_evict(void *u, uint32_t entry){ (void)u; map_drop((int)entry); }
static const SceGxmTextureFormat f1v_fmt[6] = { (SceGxmTextureFormat)0, SCE_GXM_TEXTURE_FORMAT_P8_ABGR, SCE_GXM_TEXTURE_FORMAT_U5U6U5_BGR, SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ABGR,
                                                SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ABGR, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR };
_Static_assert(sizeof(SceGxmTexture) <= sizeof(((f1d_mesh *)0)->platform), "f1d_mesh.platform holds a SceGxmTexture");
/* the platform half of a record (f1d_sector_make): GPU memory = the pool; the GXM texture of a textured mesh */
static int pl_in_gpu(void *u, const void *p){ (void)u; return in_gp(p); }
static int pl_texture(void *u, f1d_mesh *dm){
    (void)u;
    const f1d_tex *t = &dm->tex;
    if (t->fmt < 1u || t->fmt > 5u) return 0;
    SceGxmTexture *g = (SceGxmTexture *)dm->platform;
    const unsigned bpp = t->fmt == F1_TF_P8 ? 1u : t->fmt == F1_TF_8888 ? 4u : 2u;
    const int rc = t->stride == t->w ? sceGxmTextureInitLinear(g, t->texels, f1v_fmt[t->fmt], t->w, t->h, 0)
                                     : sceGxmTextureInitLinearStrided(g, t->texels, f1v_fmt[t->fmt], t->w, t->h, (unsigned)t->stride * bpp);
    if (rc < 0) return 0;
    if (t->fmt == F1_TF_P8 && sceGxmTextureSetPalette(g, t->palette) < 0) return 0;
    const f1_gxm_state *st = &dm->st[0];
    sceGxmTextureSetMinFilter(g, (SceGxmTextureFilter)st->min_filter); sceGxmTextureSetMagFilter(g, (SceGxmTextureFilter)st->mag_filter);
    sceGxmTextureSetUAddrMode(g, (SceGxmTextureAddrMode)st->addr_u); sceGxmTextureSetVAddrMode(g, (SceGxmTextureAddrMode)st->addr_v);
    return 1;
}
static const f1d_platform g_pl = { pl_in_gpu, pl_texture, NULL, 0 };
/* the engine's world and its split-tree root now (the identity world_scene_native.c keys its import by) */
static void world_now(uint32_t *world, uint32_t *root){
    *world = *root = 0;
    const uint8_t *e = v_mem(NULL, 0x08CF8634u, 4); if (!e) return;
    uint32_t eng; memcpy(&eng, e, 4);
    const uint8_t *w = v_mem(NULL, eng + 4u, 4); if (!w) return;
    memcpy(world, w, 4);
    const uint8_t *r = *world ? v_mem(NULL, *world + 0x1Cu, 4) : NULL; if (r) memcpy(root, r, 4);
}
/* after an adapter frame: a record for every resolved sector the table lacks */
static void publish(const f1a_out *o){
    W.pub.frames++; W.pub.sectors += o->st.sectors; W.pub.resolved += o->st.sectors_resolved; W.pub.worlds_missing += o->st.worlds_missing;
    if (o->fallback == F1_FB_BUDGET) W.pub.fb_budget++; else if (o->fallback) W.pub.fb_other++;
    if (!GP.base || !o->draw.sector) { W.pub.no_sectors++; return; }
    const uint64_t t0 = now_us();
    const f1_pass_camera *cams[3] = { &o->pass.main, &o->pass.lamp, &o->pass.plain };
    for (unsigned k = 0; k < 3; k++) {
        if (!o->draw.sector[k]) continue;
        for (uint32_t q = 0; q < o->draw.nsector[k] && q < cams[k]->nsector; q++) {
            const f1_draw_sector *ds = &o->draw.sector[k][q];
            const uint32_t id = cams[k]->sector[q].id;
            if (!ds->model || !id) { W.pub.no_model++; continue; }
            const uint8_t *g = v_mem(NULL, id + 0x82u, 4);
            if (!g) { W.pub.no_geom++; continue; }
            uint16_t verts, polys; memcpy(&verts, g, 2); memcpy(&polys, g + 2, 2);
            const f1d_sector *have = map_get(id);
            uint32_t wd, wr; world_now(&wd, &wr);
            const int same = have && have->polygons == polys && have->vertices == verts && have->world == wd && have->root == wr;
            if (same && !have->retry) continue;   /* f1d2: a record refused for blocks being reloaded is built again */
            f1d_sector *r = ar_alloc(NULL, f1d_sector_bytes(ds->model->mesh_count), 16, F1_MEM_CPU);
            if (!r) { W.pub.alloc_fail++; continue; }
            memset(r, 0, sizeof *r);
            f1d_sector_make(r, ds->model, ds->tex, &W.C, &g_pl, same ? have->tries + 1u : 0u);
            r->sector = id; r->polygons = polys; r->vertices = verts; r->world = wd; r->root = wr;
            for (unsigned z = 0; z < F1D_KINDS; z++) { W.refused[z] += r->refuse[z] != 0; if (r->refuse[z] && r->refuse[z] < F1D_M_COUNT) W.mesh_why[r->refuse[z]] += z == 0; }
            W.retries += r->retry;
            if (!map_put(id, r)) { ar_free(NULL, r, F1_MEM_CPU); W.pub.put_fail++; continue; }
            W.built++;
        }
    }
    W.publish_us += (uint32_t)(now_us() - t0);
}

static void zone_change(const char *zone){
    if (W.st.frames) report(1);
    memset(&W.st, 0, sizeof W.st); memset(&W.pf, 0, sizeof W.pf); W.pf.loads0 = W.C.loads;
    interval_start();
    atomic_store(&G.collected, 0); atomic_store(&G.collect_us, 0); atomic_store(&G.collect_max, 0); atomic_store(&G.skipped_busy, 0);
    snprintf(W.zone, sizeof W.zone, "%s", zone);
    f1a_forget(W.A);
    map_drop(-1);   /* E5d: sector addresses are reused by the next zone */
}

static void frame(const sho_rec_shadow_view *v){
    W.v = v;
    const uint64_t t0 = now_us(), l0 = W.C.load_us, u0 = self_cpu_us();
    W.tm.lag_us += t0 > W.tm.armed_at && W.tm.armed_at ? t0 - W.tm.armed_at : 0u;
    tex_table(v);
    f1a_rows r; memset(&r, 0, sizeof r);
    r.fr = &v->frame; r.pass = v->pass; r.npass = v->npass; r.atomic = v->atomic; r.natomic = v->natomic; r.mesh = v->mesh; r.nmesh = v->nmesh;
    r.bones = v->bones; r.nbones = v->nbones; r.light = v->light; r.nlight = v->nlight; r.sector = v->sector; r.nsector = v->nsector; r.matfx = v->matfx; r.nmatfx = v->nmatfx;
    r.atomic2 = v->atomic2; r.alight = v->alight; r.nalight = v->nalight; r.globals = v->globals; r.sector2 = v->sector2; r.smesh = v->smesh; r.nsmesh = v->nsmesh;
    r.matfx2 = v->matfx2; r.spvs = v->spvs; r.nspvs = v->nsector; r.texture = v_tex; r.mem = v_mem;
    f1a_out o; f1a_frame(W.A, &r, &W.S, &o);
    const uint64_t t1 = now_us(), loads = W.C.load_us - l0;
    W.pf.load_us += loads;
    const uint64_t ad = t1 - t0 - loads;
    W.resolves++;
    publish(&o);
    { const uint64_t w = now_us() - t0; W.tm.n++; W.tm.wall_us += w; W.tm.cpu_us += self_cpu_us() - u0; if (w > W.tm.max_us) W.tm.max_us = w; }
    if (!G.job_check[v == &G.view[0] ? 0 : 1]) return;   /* E5d: a resolve frame only */
    if (o.fallback) { f1s_fallback(&W.st, o.fallback); return; }
    int rc = f1_passes_build(&W.P, &o.pass);
    const uint64_t t2 = now_us();
    f1_draw_input din = o.draw; din.passes = &W.P;
    if (!rc) rc = f1_draws_build(&W.D, &din);
    const uint64_t t3 = now_us();
    if (rc) { f1s_fallback(&W.st, F1_FB_SCENE_OVERFLOW); return; }
    /* what the GXM backend would do on the CPU per draw: the state and the uniform blocks */
    f1s_backend_cpu(&W.S, &W.P, &W.D, &o, W.vu, W.fu);
    const uint64_t t4 = now_us();
    char where[96]; snprintf(where, sizeof where, "zone %s frame %u", W.zone, G.frame_no);
    const f1s_frame sf = { &r, &o, &W.S, &W.P, &W.D, where };
    f1s_check(&W.st, &sf, 1);
    const uint64_t t5 = now_us();
    f1v_perf *p = &W.pf;
    for (unsigned k = 0; k < F1A_PART_COUNT; k++) p->part_us[k] += o.st.part_us[k];
    p->resolves += o.st.resolves; p->weak_hits += o.st.weak_hits;
    p->frames++; p->adapter_us += ad; if (ad > p->adapter_max) p->adapter_max = ad;
    p->passes_us += t2 - t1; p->draws_us += t3 - t2; p->gxm_us += t4 - t3; p->check_us += t5 - t4;
    const uint64_t tot = t5 - t0 - loads; p->total_us += tot; if (tot > p->total_max) p->total_max = tot;
    W.since_report++;
}

#ifdef SHO_F1_HOST_TEST
/* tests/f1_draw_toggle_test.c: no disc image; the test's stand-in sets up the archive and index */
int sho_f1_test_index(f1_arc *arc, f1_index *X);
static int index_ready(void){ return sho_f1_test_index(&W.arc, &W.X); }
static uint64_t thread_cpu_us(int tid){ (void)tid; return now_us(); }
static uint64_t self_cpu_us(void){ return now_us(); }
static uint32_t f1_big_fails(void){ return 0; }
void *sho_f1_test_gpu_alloc(size_t n){ return gp_alloc(n); }
void sho_f1_test_stats(uint32_t *pending, uint64_t *freed, uint32_t *records, uint64_t *overflow){ *pending = ndf; *freed = df_freed; *records = W.records; *overflow = df_overflow; }
#else
/* f1d6: the inflate output of a large entry in a memory block of its own for the length of the
 * load (the arena's free space is fragmented: f1d5 TO_TH 4.68 MB free and still no 3.47 MB piece) */
static SceUID big_uid = -1; static uint32_t big_fails;
static void *big_al(size_t n){
    if (big_uid >= 0) return NULL;
    const SceSize sz = (SceSize)((n + 0xFFFu) & ~(size_t)0xFFFu);
    big_uid = sceKernelAllocMemBlock("sho_f1_inflate", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, sz, NULL);
    void *b = NULL;
    if (big_uid < 0 || sceKernelGetMemBlockBase(big_uid, &b) < 0 || !b) { if (big_uid >= 0) sceKernelFreeMemBlock(big_uid); big_uid = -1; big_fails++; return NULL; }
    return b;
}
static void big_fr(void *p){ (void)p; if (big_uid >= 0) { sceKernelFreeMemBlock(big_uid); big_uid = -1; } }
static uint32_t f1_big_fails(void){ return big_fails; }
/* f1d8: CPU time a thread has run (us, runClocks), 0 when it cannot be read */
static uint64_t thread_cpu_us(int tid){ SceKernelThreadInfo info; memset(&info, 0, sizeof info); info.size = sizeof info; return tid >= 0 && sceKernelGetThreadInfo(tid, &info) >= 0 ? (uint64_t)info.runClocks : 0u; }
static uint64_t self_cpu_us(void){ return thread_cpu_us(sceKernelGetThreadId()); }
static int index_ready(void){
    const uint64_t t0 = now_us();
    FILE *f = fopen(F1V_ISO, "rb");
    uint32_t lba = 0, size = 0;
    if (!f || !iso_find(f, "/PSP_GAME/USRDIR/SH.ARC", &lba, &size)) { if (f) fclose(f); fprintf(stderr, "F1 INDEX failed reason=no_sh_arc_in_%s\n", F1V_ISO); return 0; }
    fclose(f);
    W.arc.alloc = arc_al; W.arc.release = arc_rl; W.arc.user = NULL;   /* inflate buffers from the arena, not the game's heap */
    if (f1_arc_open_at(&W.arc, F1V_ISO, (uint64_t)lba * 2048u)) { fprintf(stderr, "F1 INDEX failed reason=archive_header\n"); return 0; }
    W.arc.big_alloc = big_al; W.arc.big_free = big_fr;   /* f1d6 */
    uint32_t *words = malloc((size_t)W.arc.count * 12u + 4u);
    if (!words) return 0;
    for (uint32_t i = 0; i < W.arc.count; i++) { words[3 * i] = W.arc.entry[i].offset; words[3 * i + 1] = W.arc.entry[i].stored; words[3 * i + 2] = W.arc.entry[i].raw; }
    const uint64_t id = f1x_archive_id(W.arc.count, words, 3u * W.arc.count);
    free(words);
    /* the stored index */
    const char *source = "cache";
    FILE *ix = fopen(F1V_INDEX, "rb"); int ok = 0;
    if (ix) {
        fseek(ix, 0, SEEK_END); const long n = ftell(ix); fseek(ix, 0, SEEK_SET);
        uint8_t *b = n > 0 ? ar_alloc(NULL, (size_t)n, 16, F1_MEM_CPU) : NULL;
        int rc = -9;
        if (b && fread(b, 1, (size_t)n, ix) == (size_t)n) rc = f1x_load(&W.X, &g_ar, b, (size_t)n, W.arc.count, id);
        ok = !rc;
        if (b) ar_free(NULL, b, F1_MEM_CPU);
        fclose(ix);
        if (!ok) fprintf(stderr, "F1 INDEX cache_rejected bytes=%ld rc=%d (-2 other archive / version, -3 size / content, -9 read)\n", n, rc);
    }
    else fprintf(stderr, "F1 INDEX cache_absent %s\n", F1V_INDEX);
    if (!ok) {
        source = "built";
        f1_index B; f1x_begin(&B, &g_ar, W.arc.count, id);
        uint32_t failed = 0;
        for (uint32_t i = 0; i < W.arc.count; i++) {
            size_t n = 0;
            uint8_t *d = f1_arc_read(&W.arc, i, &n);
            if (!d) { failed++; continue; }
            f1_pack pk; const int rc = f1_pack_load(&pk, &g_ar, W.arc.entry[i].name, d, n);
            f1_arc_free(&W.arc, d);
            if (rc == -1 || f1x_add_pack(&B, i, &pk)) { failed++; }
            f1_pack_free(&pk);
        }
        if (f1x_finish(&B)) { fprintf(stderr, "F1 INDEX failed reason=memory\n"); return 0; }
        const size_t n = f1x_save_size(&B); uint8_t *b = ar_alloc(NULL, n, 16, F1_MEM_CPU);
        if (b && f1x_save(&B, b, n) == n) {
            sceIoMkdir(F1V_DIR, 0777);
            FILE *o = fopen(F1V_INDEX, "wb");
            if (o) { fwrite(b, 1, n, o); fclose(o); }
            ok = !f1x_load(&W.X, &g_ar, b, n, W.arc.count, id);
        }
        if (b) ar_free(NULL, b, F1_MEM_CPU);
        f1x_free(&B);
        if (failed) fprintf(stderr, "F1 INDEX entries_failed=%u\n", failed);
    }
    if (!ok) { fprintf(stderr, "F1 INDEX failed reason=load\n"); return 0; }
    W.index_bytes = (uint32_t)f1x_save_size(&W.X);
    fprintf(stderr, "F1 INDEX source=%s entries=%u models=%u meshes=%u worlds=%u textures=%u bytes=%u sh_arc_lba=%u ms=%.0f\n", source, W.arc.count, W.X.nmodel, W.X.nmesh, W.X.nworld, W.X.ntex, W.index_bytes, lba, (now_us() - t0) / 1000.0);
    return 1;
}

#endif

static int worker(SceSize args, void *argp){
    (void)args; (void)argp;
    if (!index_ready()) { G.state = -1; return 0; }
    W.A = NULL;
    const f1_scene_caps caps = { 32, 512, 2048, 512, 8192, 1024 };   /* f1d7: was { 128, 2048, 8192, 2048, 16384, 8192 } (1.9 MB); tour max 8 passes, 44 atomics, 1674 bones */
    if (f1_scene_init(&W.S, &g_ar, &caps) || f1_passes_init(&W.P, &g_ar, 4096, 512) || f1_draws_init(&W.D, &g_ar, 4096)) { fprintf(stderr, "F1 SHADOW off reason=memory_core\n"); G.state = -1; return 0; }
    uint64_t budget = AR.bytes - AR.used > (3u << 19) + 2u * 1048576u ? AR.bytes - AR.used - (3u << 19) : (2u << 20);   /* the adapter's ~1.2 MB (f1d7; was 2.6) and slack stay out */
    if (G.budget_mb > 0 && G.budget_mb * 1048576.0 < (double)budget) budget = (uint64_t)(G.budget_mb * 1048576.0);
    if (f1c_init(&W.C, &g_ar, &W.arc, budget, 0)) { fprintf(stderr, "F1 SHADOW off reason=memory_cache\n"); G.state = -1; return 0; }
    W.C.clock_us = now_us; W.C.cpu_us = self_cpu_us;   /* f1d8 */
    /* E5d: the worlds' entries keep their GPU blocks (F1 draws from them), the rest is trimmed */
    /* f1d2: as sticky keep levels (f1c_set_keep), so the textures of sector meshes found in other entries join them (f1d_sector_make) */
    W.C.on_evict = on_evict; W.C.hook_user = NULL; W.C.cur_keep = 0; W.C.split = 1;
    if (GP.base) for (uint32_t w = 0; w < W.X.nworld; w++) if (W.X.world[w].entry < W.arc.count) f1c_set_keep(&W.C, W.X.world[w].entry, 2);
    if (GP.base) { W.C.cpu_budget = budget; W.C.budget += GP.bytes; W.C.gpu_budget = GP.bytes - (512u << 10); }   /* f1d5: the CPU part keeps its own budget */   /* f1d2: room for the first-fit pool's fragments */
    W.A = f1a_create(&g_ar, &W.X, &W.C);
    if (!W.A) { fprintf(stderr, "F1 SHADOW off reason=memory_adapter\n"); G.state = -1; return 0; }
    f1a_set_clock(W.A, now_us);
    fprintf(stderr, "F1 SHADOW ready arena=%u used=%u cache_budget=%llu tables=%u\n", AR.bytes, AR.used, (unsigned long long)budget, 2u * G.set_bytes);
    interval_start();
    G.index_ready = 1;
    for (;;) {
        { SceUInt to = 200000u; sceKernelWaitSema(G.sema, 1, &to); }   /* E5d: wakes now and then to free deferred blocks */
        const int s = atomic_load_explicit(&G.job, memory_order_acquire);
        if (s >= 0) {
            const uint64_t t0 = now_us();
            if (strcmp(G.zone_job, W.zone)) zone_change(G.zone_job);
            frame(&G.view[s]);
            W.iv.busy_us += now_us() - t0; W.frames_all++;
            atomic_store_explicit(&G.job, -1, memory_order_release);
        }
        reclaim();
        /* a control change reports the part before it; the bench end closes the last zone */
        const int fl = atomic_exchange(&G.flush, 0);
        if (fl == 2 && W.st.frames) { report(1); memset(&W.st, 0, sizeof W.st); memset(&W.pf, 0, sizeof W.pf); W.pf.loads0 = W.C.loads; }
        else if ((fl == 1 && W.st.frames) || W.since_report >= F1V_REPORT) report(0);
    }
    return 0;
}

/* ---- the game thread ---------------------------------------------------------------------- */
static void start(void){
    G.state = -1; G.every = 0; G.budget_mb = 0;   /* E5d: the shadow comparison is off by default (`f1 on` / every=N) */
    G.draw_on = 1;
    { FILE *d = fopen(F1V_DRAWFLAG, "r"); if (d) { if (fgetc(d) == '0') G.draw_on = 0; fclose(d); } }
    atomic_store(&G.job, -1);
    FILE *f = fopen(F1V_FLAG, "r");
    if (f) {
        char line[128] = { 0 }; const size_t n = fread(line, 1, sizeof line - 1, f); fclose(f); line[n] = 0;
        if (line[0] == '0') { fprintf(stderr, "F1 SHADOW off (f1_shadow.txt 0)\n"); return; }
        const char *e = strstr(line, "every="); if (e) { G.every = atoi(e + 6); if (G.every < 0) G.every = 0; }
        const char *b = strstr(line, "budget="); if (b) G.budget_mb = atof(b + 7);
    }
    SceKernelFreeMemorySizeInfo m = { .size = sizeof m };
    if (sceKernelGetFreeMemorySize(&m) < 0) { fprintf(stderr, "F1 SHADOW off reason=memory_query\n"); return; }
    uint32_t arena = m.size_user > F1V_RESERVE ? (uint32_t)m.size_user - F1V_RESERVE : 0u;
    if (arena > F1V_ARENA_MAX) arena = F1V_ARENA_MAX;
    arena &= ~0xFFFFFu;
    if (arena < F1V_ARENA_MIN || !ar_init(arena)) { fprintf(stderr, "F1 SHADOW off reason=no_memory free_user=%u arena=%u\n", (unsigned)m.size_user, arena); return; }
    /* E5d: the GPU pool for the worlds' streams and texels, from what the arena left (the game keeps its reserve) */
    {
        SceKernelFreeMemorySizeInfo m2 = { .size = sizeof m2 };
        uint32_t pool = sceKernelGetFreeMemorySize(&m2) >= 0 && m2.size_user > F1V_RESERVE ? (uint32_t)m2.size_user - F1V_RESERVE : 0u;
        if (pool > F1V_POOL_MAX) pool = F1V_POOL_MAX;
        pool &= ~0xFFFFFu;
        if (pool < F1V_POOL_MIN || !gp_init(pool)) { fprintf(stderr, "F1 DRAW off reason=no_gpu_pool free_user=%u pool=%u\n", (unsigned)m2.size_user, pool); G.draw_on = 0; }
        else fprintf(stderr, "F1 DRAW pool=%u draw=%d (f1_draw.txt)\n", GP.bytes, G.draw_on);
    }
    G.set_bytes = sho_rec_shadow_set_bytes();
    G.set[0] = ar_alloc(NULL, G.set_bytes, 16, F1_MEM_CPU); G.set[1] = ar_alloc(NULL, G.set_bytes, 16, F1_MEM_CPU);
    if (!G.set[0] || !G.set[1]) { fprintf(stderr, "F1 SHADOW off reason=no_memory_tables\n"); return; }
    G.sema = sceKernelCreateSema("sho_f1", 0, 0, 1, NULL);
    G.thread = sho_thread183_create("sho_f1", worker, 0x1000011F, 0x40000, SCE_KERNEL_CPU_MASK_USER_2);
    if (G.thread < 0) G.thread = sho_thread183_create("sho_f1", worker, 0x10000110, 0x40000, SCE_KERNEL_CPU_MASK_USER_2);
    if (G.sema < 0 || G.thread < 0 || sceKernelStartThread(G.thread, 0, NULL) < 0) { fprintf(stderr, "F1 SHADOW off reason=thread sema=%08X thread=%08X\n", (unsigned)G.sema, (unsigned)G.thread); return; }
    fprintf(stderr, "F1 SHADOW start free_user=%u arena=%u every=%d budget_mb=%.1f\n", (unsigned)m.size_user, arena, G.every, G.budget_mb);
    G.state = 1;
}

/* the bench (sho_bench.c): every <= 0 pauses (nothing collected, the worker idle), else one
 * frame in `every`; the part before the change is reported. Returns the previous every, -1 off. */
int sho_f1_shadow_control(int every){
    if (G.state <= 0) return -1;
    const int was = G.every;
    G.every = every;
    fprintf(stderr, "F1 SHADOW control every=%d was=%d\n", every, was);
    atomic_store(&G.flush, 1); sceKernelSignalSema(G.sema, 1);
    return was;
}
/* 1 when the worker has its index (or F1 is off: nothing to wait for) */
int sho_f1_shadow_index_ready(void){ return G.state < 0 || G.index_ready; }
/* BENCH DONE: the zone's final report */
void sho_f1_shadow_finish(void){
    if (G.state <= 0) return;
    atomic_store(&G.flush, 2); sceKernelSignalSema(G.sema, 1);
}

void sho_f1_shadow_frame(void){
    if (G.state == 0) start();
    for (int i = 0; i < 2; i++)
        if (atomic_load_explicit(&G.text_ready[i], memory_order_acquire)) { fputs(G.text[i], stderr); atomic_store_explicit(&G.text_ready[i], 0, memory_order_release); }
    if (G.state < 0) return;
    G.frame_no++; g_frame_no = G.frame_no;
    draw_report_tick();
    if (G.armed) {
        G.armed = 0;
        if (sho_rec_shadow_end(&G.view[G.cur])) {
            const uint64_t c = G.view[G.cur].collect_us;
            atomic_fetch_add(&G.collected, 1); atomic_fetch_add(&G.collect_us, c);
            if (c > atomic_load(&G.collect_max)) atomic_store(&G.collect_max, c);
            if (atomic_load_explicit(&G.job, memory_order_acquire) < 0) {
                bench_zone_active(G.zone_job, sizeof G.zone_job);
                W.tm.armed_at = now_us();   /* f1d8: lag_ms = this to the worker's frame() */
                atomic_store_explicit(&G.job, G.cur, memory_order_release);
                sceKernelSignalSema(G.sema, 1);
                G.cur ^= 1;
            } else atomic_fetch_add(&G.skipped_busy, 1);
        }
    }
    if (!G.index_ready) return;
    const int check = G.every > 0 && !(G.frame_no % (uint32_t)G.every);
    const int resolve = GP.base && G.draw_on && atomic_load(&G.want_resolve) && G.frame_no - G.last_arm >= 8u;
    if (!check && !resolve) return;
    /* the set the worker is not reading */
    if (atomic_load_explicit(&G.job, memory_order_acquire) == G.cur) return;
    G.armed = sho_rec_shadow_begin(G.set[G.cur]);
    if (G.armed) {
        G.job_check[G.cur] = check; G.last_arm = G.frame_no; G.ds.arms++; G.ds.arms_check += (uint64_t)check;
        if (resolve) atomic_store(&G.want_resolve, 0);
    }
}

/* ---- E5d: the game thread's sector decision ------------------------------------------------ */
int ngu_native_f1(const void *payload, uint32_t bytes);   /* ngu.c */
int ngu_alpha_test_on(void);
static uint32_t gw32(uint32_t a){ const uint8_t *p = v_mem(NULL, a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static void draw_report(const char *why){
    char z[48]; bench_zone_active(z, sizeof z);
    char t[3072]; int n = snprintf(t, sizeof t, "PERF F1DRAW zone=%s at=%s frames=%llu draw=%d calls=%llu taken=%llu hidden=%llu meshes=%llu decide_us=%.1f/frame |",
                                   z, why, (unsigned long long)G.ds.frames, G.draw_on, (unsigned long long)G.ds.calls, (unsigned long long)G.ds.taken, (unsigned long long)G.ds.hidden,
                                   (unsigned long long)G.ds.meshes, G.ds.frames ? (double)G.ds.decide_us / (double)G.ds.frames : 0.0);
    for (unsigned r = 1; r < F1D_R_COUNT && n < (int)sizeof t; r++) n += snprintf(t + n, sizeof t - (size_t)n, " %s=%llu", f1d_reason_name(r), (unsigned long long)G.ds.why[r]);
    if (n < (int)sizeof t)
        n += snprintf(t + n, sizeof t - (size_t)n, " | records=%u built=%u refused=%u/%u/%u resolves=%llu arms=%llu checks=%llu pool_used=%.1f pool_peak=%.1f pool_fail=%u pending=%u freed=%llu leaked=%llu publish_ms=%.1f gpu_load_fail=%u\n",
                      W.records, W.built, W.refused[0], W.refused[1], W.refused[2], (unsigned long long)W.resolves, (unsigned long long)G.ds.arms, (unsigned long long)G.ds.arms_check,
                      GP.used / 1048576.0, GP.peak / 1048576.0, GP.failures, ndf, (unsigned long long)df_freed, (unsigned long long)df_overflow, W.publish_us / 1000.0, W.C.gpu_failures);
    /* f1d2: why records were refused (first kind, since start) and the cache's reloads with GPU blocks */
    if (n > 0 && n < (int)sizeof t && t[n - 1] == '\n') n--;
    if (n < (int)sizeof t) n += snprintf(t + n, sizeof t - (size_t)n, " | rec_mesh:");
    for (unsigned r = 1; r < F1D_M_COUNT && n < (int)sizeof t; r++) if (W.mesh_why[r]) n += snprintf(t + n, sizeof t - (size_t)n, " %s=%u", f1d_mesh_reason_name(r), W.mesh_why[r]);
    if (n < (int)sizeof t) n += snprintf(t + n, sizeof t - (size_t)n, " retries=%u reloads=%u loads=%u evictions=%u cache_used=%.1f", W.retries, W.C.reloads, W.C.loads, W.C.evictions, W.C.used / 1048576.0);
    if (n < (int)sizeof t) n += snprintf(t + n, sizeof t - (size_t)n, " | publish: frames=%u no_sectors=%u sectors=%u resolved=%u worlds_missing=%u fb_budget=%u fb_other=%u no_model=%u no_geom=%u alloc_fail=%u put_fail=%u cache_fail=%u over_budget=%u arena_free=%.2f arena_largest=%.2f big_fails=%u",
                                         W.pub.frames, W.pub.no_sectors, W.pub.sectors, W.pub.resolved, W.pub.worlds_missing, W.pub.fb_budget, W.pub.fb_other, W.pub.no_model, W.pub.no_geom,
                                         W.pub.alloc_fail, W.pub.put_fail, W.C.failures, W.C.over_budget, (AR.bytes - AR.used) / 1048576.0, ar_largest() / 1048576.0, f1_big_fails());
    memset(&W.pub, 0, sizeof W.pub);
    {   /* f1d8: where the worker's time goes (TO_TH f1d7: 3 resolves and 12 loads in 2 min) */
        const uint64_t now = now_us(), cpu = thread_cpu_us(G.thread), wall = now - W.rep_wall0;
        const uint32_t nl = W.C.loads - W.rep_loads0;
        if (n > 0 && n < (int)sizeof t) n += snprintf(t + n, sizeof t - (size_t)n, " | worker: cpu_pct=%.1f resolves=%u resolve_ms=%.1f resolve_cpu_ms=%.1f resolve_max_ms=%.1f lag_ms=%.1f loads=%u load_ms=%.1f load_cpu_ms=%.1f load_max_ms=%.1f\n",
                             W.rep_wall0 && wall ? 100.0 * (double)(cpu - W.rep_cpu0) / (double)wall : -1.0, W.tm.n, W.tm.wall_us / 1000.0, W.tm.cpu_us / 1000.0, W.tm.max_us / 1000.0,
                             W.tm.n ? W.tm.lag_us / 1000.0 / W.tm.n : 0.0, nl, (W.C.load_us - W.rep_lwall0) / 1000.0, (W.C.load_cpu_us - W.rep_lcpu0) / 1000.0, W.C.load_max_us / 1000.0);
        W.rep_cpu0 = cpu; W.rep_wall0 = now; W.rep_lcpu0 = W.C.load_cpu_us; W.rep_lwall0 = W.C.load_us; W.rep_loads0 = W.C.loads; W.C.load_max_us = 0;
        const uint64_t armed = W.tm.armed_at; memset(&W.tm, 0, sizeof W.tm); W.tm.armed_at = armed;
    }

    fputs(t, stderr);
    memset(&G.ds, 0, sizeof G.ds); G.ds_since = 0;
}
static void draw_report_tick(void){
    G.ds.frames++;
    if (++G.ds_since >= 300u) draw_report("tick");
}
/* the bench step `f1 draw on|off`: returns the previous state, -1 when F1 cannot draw in this run */
int sho_f1_draw_control(int on){
    if (G.state <= 0 || !GP.base) return -1;
    const int was = G.draw_on;
    draw_report(on ? "before_on" : "before_off");
    G.draw_on = on != 0;
    fprintf(stderr, "F1 DRAW control draw=%d was=%d\n", G.draw_on, was);
    return was;
}
/* 089655D0 / 08965B9C calls (world_scene_native.c): the lamp's scene pass and the torch section */
void sho_f1_scene_event(uint32_t ra){
    if (ra == 0x08846710u || ra == 0x08846728u) G.lamp_frame = G.frame_no + 1u;
    else if (ra == 0x088470C4u) G.torch_frame = G.frame_no + 1u;
}
/* f1d3b: the bench's torch check from the renderer's side (the player's bytes 0x188F/0x1890
 * said "off" in MO_1_Room500_D after its arrival cutscene while the beam was drawn): 1 = a lamp
 * scene pass or the torch section ran this frame or the last one, 0 = neither, -1 = F1 is not running */
int sho_f1_torch_lit(void){
    if (G.state <= 0) return -1;
    return (G.lamp_frame && G.lamp_frame >= G.frame_no) || (G.torch_frame && G.torch_frame >= G.frame_no);
}
/* one sector render call of the scene walk (089655D0, ra = its caller): -1 the old path draws it;
 * else F1 took it: 1 drawn (one marker at this place), 0 skipped by the PVS as the game's renderer */
int sho_f1_sector(uint32_t sector, uint32_t ra){
    if (G.state <= 0) return -1;
    const uint64_t t0 = now_us();
    G.ds.calls++;
    f1d_ask a; memset(&a, 0, sizeof a);
    a.draw_on = (unsigned)(G.draw_on && GP.base && G.index_ready && sho_f1d_gxm_ready);
    a.program = f1a_main_program(ra);
    a.lamp_pass = G.lamp_frame == G.frame_no + 1u;
    a.torch = G.torch_frame && G.torch_frame >= G.frame_no;   /* this frame's or the last one's (it runs after the world pass) */
    a.ge_atest = (unsigned)ngu_alpha_test_on();
    a.sector = sector;
    { const uint8_t *g = v_mem(NULL, sector + 0x82u, 4); if (g) { memcpy(&a.vertices, g, 2); memcpy(&a.polygons, g + 2, 2); } }
    world_now(&a.world, &a.root);
    a.s = a.draw_on ? map_get(sector) : NULL;
    unsigned why = f1d_decide(&a);
    int result = -1;
    if (why == F1D_OK) {
        /* the game's sector render callback (world +0x68): RW's default, or RpPVS's 0894EAF0 over the default */
        const uint32_t world = a.world, cb = gw32(world + 0x68u);
        unsigned pvs_on = 0, seen = 1;
        if (cb == 0x0894EAF0u) {
            const uint32_t pw = gw32(0x08D8D400u), pd = pw + gw32(0x08D8D404u);
            pvs_on = pw ? gw32(pd + 0x14u) : 0u;
            if (pw != world || (!pvs_on && gw32(pd + 0x28u) != 0x089625BCu)) why = F1D_R_CALLBACK;
            else if (pvs_on) {
                const uint32_t idx = gw32(sector + gw32(0x08D8D408u)), view = gw32(0x08D8D430u), map = view ? gw32(view + 0xCu) : 0u;
                const uint8_t *q = map ? v_mem(NULL, map + (idx >> 3), 1) : NULL;
                seen = q ? (*q >> (idx & 7u)) & 1u : 0u;
                if (!q) why = F1D_R_CALLBACK;
            }
        } else if (cb != 0x089625BCu) why = F1D_R_CALLBACK;
        if (why == F1D_OK) {
            if (!f1d_pvs_keep(pvs_on, seen)) { result = 0; G.ds.hidden++; }   /* the PVS statistics words of 0894EAF0 are not kept */
            else {
                f1_marker mk; memset(&mk, 0, sizeof mk);
                mk.s = a.s; mk.kind = (uint32_t)f1d_kind_of(a.program); mk.frame = G.frame_no + 1u; mk.ge_atest = a.ge_atest;
                const uint8_t *og = v_mem(NULL, 0x08D8B580u, 12); if (og) memcpy(mk.origin, og, 12);
                if (ngu_native_f1(&mk, sizeof mk)) { result = 1; G.ds.meshes += a.s->meshes_drawn; }
                else why = F1D_R_MARKER;
            }
        }
    }
    if (result >= 0) G.ds.taken++;
    else { G.ds.why[why]++; if (why == F1D_R_UNKNOWN || why == F1D_R_STALE || (why == F1D_R_MESH && a.s && a.s->retry)) atomic_store(&G.want_resolve, 1); }
    G.ds.decide_us += now_us() - t0;
    return result;
}
