/* s1b (Fable, 2026-11-02): the game's cloud fields (the drifting fog
 * particles outdoors) as a Vita subsystem.
 *
 * A field (list 089EEC48, next +0x40) owns two particle layers around the
 * player: layer A (+0x4C, count +0x50, radius +0x54, height +0x58) drawn into
 * the fog mask, layer B (+0x68, count +0x6C, radius +0x70, height +0x74)
 * drawn as sprites lit by the flashlight. The game kept both in guest arrays:
 * 08863E34 allocated and seeded them and moved them through 08863AF0 (noise,
 * wind, wrap around the player); 088647AC / 0886432C drew layer A, 08864ED4 /
 * 0886490C layer B through Im3D and GU sprites.
 *
 * Here the particles and the field's moving state (noise offset and angle,
 * wind angle, reference height: +0x84..+0x90, +0xAC) live in host memory,
 * keyed by the field. Boundary (prepare_ptx_native.py, runtime A/B with the
 * particles, ux0:data/sho_native/ptx.txt):
 *   08863E34 field update  -> sho_cloud_update (a0 field, a1 context)
 *   088647AC layer A draws -> sho_cloud_draw_mask: the native fog mask's
 *            sprite snapshot (flash293.c) from the host layer
 *   08864ED4 layer B draws -> sho_cloud_draw_lit: the flashlight fade per
 *            particle (as 0886490C), screen-aligned sprites turned into
 *            camera-facing quads at the sprite's depth, NGU_REC_PTX batches
 *            for the particle pass (ngx_ptx.inc, additive ONE/ONE)
 * 08863AF0, 0886432C and 0886490C no longer run. Read from the game: the
 * field's parameters (every frame), the player's world position, dt, the
 * camera and flashlight objects, the raster +0x48, once the noise table
 * 089F140C. Written back as the game did: the owner's height +0x44 of
 * +0x38 when the field follows it, the field's reference height +0xAC.
 *
 * clouds1 (Fable, 2026-11-03): the particle positions off the game thread.
 * The update splits in two: the field step (sin/cos, wind, follow, the guest
 * writes +0x44/+0xAC) stays on the game thread in the game's order; moving
 * the particles reads only host memory (the particles, the step, a host copy
 * of the noise table) and goes to the worker "sho_cloud" on CPU2 as a queued
 * job. The game thread joins the queue before anything reads or frees the
 * particles (layer draws, reseed, slot reuse), so the draws see exactly the
 * state they saw before -- no frame of lag. The worker's kernel is NEON from
 * end to end: noise cell and fraction in vector registers, gathers as 64-bit
 * pair loads from a 64x65 copy of the table (column 64 = column 0), no
 * scalar float->int conversions or VFP compares per particle.
 * ux0:data/sho_native/cloud_fast.txt "0": the old path (synchronous, as s1c).
 * ux0:data/sho_native/cloudcheck.txt "1": the old path also runs on shadow
 * arrays in the same frame; each join compares (CLOUD CHECK max diff). */
/* SHO_FIX_CLOUD_STEAL (Fable street-fix): cloud_join does not wait for a worker
 * that has not got to the jobs: CPU2 busy, a job sat ~17 ms before its first
 * instruction (PERF CLOUD wake_us 8-20 ms, ~17 ms a wait, run-streetd6). A layer
 * is posted as jobs of CLOUD_JOB_PARTICLES; each job is claimed by one atomic
 * exchange, by the worker from the oldest or by the join from the newest, so the
 * join computes what is left and waits only for the one job the worker is inside.
 * Particles are independent and a job starts on a multiple of 4: same results.
 * 0: the old FIFO, the join waits for all of it. */
#define SHO_FIX_CLOUD_STEAL 1
/* SHO_FIX_CHAINE (chain step E, ngx_vfog_pass.inc): the fog sprites' vertices
 * are built on this worker. The job lives in its own table, never in cq: every
 * cloud_join would otherwise wait for it or run it on the game thread, and
 * sho_cloud_draw_lit joins right after the post. Same value in flash293.c and
 * ngx_vfog_pass.inc; a mismatch is a link error. */
#ifndef SHO_FIX_CHAINE
#define SHO_FIX_CHAINE 1
#endif
#if SHO_FIX_CHAINE && !SHO_FIX_CLOUD_STEAL
#error "SHO_FIX_CHAINE needs the worker loop of SHO_FIX_CLOUD_STEAL"
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include "thread183.h"
#include "a2_particles.h"
#include "n1_words.h"
#include "ngu.h"
#include "ptx_batch.h"
#include "flash293.h"

extern volatile uint32_t sho_prof_fn;
static inline uint32_t cw(uint32_t a){ const uint32_t *p = psp_mem_ptr(a & 0x3FFFFFFFu, 4); return p ? *p : 0; }
static inline float cf(uint32_t a){ const float *p = psp_mem_ptr(a & 0x3FFFFFFFu, 4); return p ? *p : 0.0f; }
static inline uint8_t cb(uint32_t a){ const uint8_t *p = psp_mem_ptr(a & 0x3FFFFFFFu, 1); return p ? *p : 0; }
static inline void cwf(uint32_t a, float v){ float *p = psp_mem_ptr(a & 0x3FFFFFFFu, 4); if (p && *p != v) { *p = v; psp_mem_mark_write(a & 0x3FFFFFFFu, 4); } }

#define CLOUD_FIELDS 16
typedef struct {
    uint32_t field;              /* 0: free */
    uint32_t na, nb; float ra, rb;   /* the layers' size when seeded: a change reseeds */
    a2_field st;                 /* moving state +0x84..+0x90 (the rest are parameters, read each frame) */
    float reference_y;           /* +0xAC */
    a2_particle *a, *b;
    a2_particle *sa, *sb;        /* cloudcheck: the old path's copies of a, b */
    int check_pending;           /* cloudcheck: a, b and sa, sb stepped, not yet compared */
    int have_a;                  /* layer A exists once the game has a player (as its allocation) */
    uint64_t seen;
} cloud_field;
static cloud_field CF[CLOUD_FIELDS];
static uint64_t cloud_tick;
static float cloud_noise[4096]; static int cloud_noise_ok;
static float cloud_noise65[64 * 65] __attribute__((aligned(16)));   /* row ix: columns 0..63, then column 0 again */
static uint32_t cloud_seed = 0x6C8E9CF5u;
static inline float cloud_rand01(void){ uint32_t x = cloud_seed; x ^= x << 13; x ^= x >> 17; x ^= x << 5; cloud_seed = x; return (float)(x >> 8) * (1.0f / 16777216.0f); }
static struct { uint64_t updates, particles, mask_fields, mask_sprites, lit_fields, lit_sprites, batches, reseeds, us, wait_us, waits, jobs, frames, sync_jobs, mask_calls, stolen; } CS;
static struct { uint64_t compares, particles, mismatched, nan; float max_diff; } CK;

/* ---- configuration (read once at boot, as ptx.txt) ---------------------- */
static int cloud_fast = 1, cloud_check;
static int cloud_read_flag(const char *path, int *v){
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int x; const int ok = fscanf(f, "%d", &x) == 1;
    fclose(f);
    if (ok) *v = x != 0;
    return ok;
}
__attribute__((constructor)) static void cloud_config_boot(void){
    const int has_fast = cloud_read_flag("ux0:data/sho_native/cloud_fast.txt", &cloud_fast);
    const int has_check = cloud_read_flag("ux0:data/sho_native/cloudcheck.txt", &cloud_check);
#if defined(__ARM_NEON)
    const int neon = 1;
#else
    const int neon = 0;
#endif
    fprintf(stderr, "CLOUD FAST CONFIG fast=%d (cloud_fast.txt %s) check=%d (cloudcheck.txt %s) neon=%d worker=sho_cloud cpu_mask=%X\n",
            cloud_fast, has_fast ? "read" : "absent, default 1", cloud_check, has_check ? "read" : "absent, default 0", neon,
            (unsigned)SCE_KERNEL_CPU_MASK_USER_2);
}

/* ---- the new particle kernel ------------------------------------------- */
/* The same arithmetic, in the same order, as a2_particles4 (its results are
 * the reference); only how the noise cells are found and loaded differs.
 * Per coordinate c = p + noise offset: cell = (int)c & 63 when |c| < 2^31,
 * else 0 (a2_noise_index: fmodf(truncf(c), 64) is 0 for such c, and inf/NaN
 * give 0); fraction = c - floor(c), which is c - c (0, or NaN for inf/NaN)
 * outside that range, as floorf gives. */
#if defined(__ARM_NEON)
/* The compare is NEON's vcgt.f32 itself (neon_cmp.h; a2_particles.h uses it
 * too since vmrs1). Differs from the IEEE compare only for denormal operands. */
#define cl_gt sho_vcgtq_f32
static inline float32x4_t cl_floor4(float32x4_t x){   /* a2_floor4 */
    const float32x4_t t = vcvtq_f32_s32(vcvtq_s32_f32(x));
    return vsubq_f32(t, vbslq_f32(cl_gt(t, x), vdupq_n_f32(1.0f), vdupq_n_f32(0.0f)));
}
#endif
#define CLOUD_CHUNK 64u   /* particles per pass 1 / pass 2 round: the indices are long stored when pass 2 loads them */
static void cloud_positions_fast(a2_particle *particles, unsigned count, const a2_field_step *s){
    unsigned k = 0;
#if defined(__ARM_NEON)
    uint32_t off[CLOUD_CHUNK * 2] __attribute__((aligned(16)));   /* per 4 particles: 4 a/c offsets, 4 b/d offsets */
    float frac[CLOUD_CHUNK * 2] __attribute__((aligned(16)));     /* per 4 particles: 4 fx, 4 fz */
    const float32x4_t noise_x = vdupq_n_f32(s->noise_x), noise_z = vdupq_n_f32(s->noise_z), range = vdupq_n_f32(2147483648.0f);
    const uint32x4_t m63 = vdupq_n_u32(63u), one_u = vdupq_n_u32(1u);
    const float32x4_t amp = vdupq_n_f32(s->dt * s->turbulence), dy = vdupq_n_f32(s->dy), dx = vdupq_n_f32(s->dx), dz = vdupq_n_f32(s->dz);
    const float32x4_t xmin = vdupq_n_f32(s->xmin), xmax = vdupq_n_f32(s->xmax), zmin = vdupq_n_f32(s->zmin), zmax = vdupq_n_f32(s->zmax);
    const float32x4_t diameter = vdupq_n_f32(s->diameter), height = vdupq_n_f32(s->height), zero = vdupq_n_f32(0.0f);
    while (k + 4u <= count) {
        unsigned groups = (count - k) / 4u;
        if (groups > CLOUD_CHUNK / 4u) groups = CLOUD_CHUNK / 4u;
        a2_particle *base = particles + k;
        /* pass 1: cells and fractions, in vector registers only */
        for (unsigned g = 0; g < groups; g++) {
            const float32x4x4_t p = vld4q_f32((const float *)(base + 4u * g));
            const float32x4_t x = vaddq_f32(p.val[0], noise_x), z = vaddq_f32(p.val[2], noise_z);
            const uint32x4_t okx = vcaltq_f32(x, range), okz = vcaltq_f32(z, range);   /* |c| < 2^31; false for NaN */
            const uint32x4_t ix = vandq_u32(vandq_u32(vreinterpretq_u32_s32(vcvtq_s32_f32(x)), m63), okx);
            const uint32x4_t iz = vandq_u32(vandq_u32(vreinterpretq_u32_s32(vcvtq_s32_f32(z)), m63), okz);
            const uint32x4_t nx = vandq_u32(vaddq_u32(ix, one_u), m63);
            vst1q_u32(off + 8u * g, vaddq_u32(vmulq_n_u32(ix, 65u), iz));
            vst1q_u32(off + 8u * g + 4u, vaddq_u32(vmulq_n_u32(nx, 65u), iz));
            vst1q_f32(frac + 8u * g, vbslq_f32(okx, vsubq_f32(x, cl_floor4(x)), vsubq_f32(x, x)));
            vst1q_f32(frac + 8u * g + 4u, vbslq_f32(okz, vsubq_f32(z, cl_floor4(z)), vsubq_f32(z, z)));
        }
        /* pass 2: gather (a,c) and (b,d) as pairs, then 0886xxxx's lerp and move */
        for (unsigned g = 0; g < groups; g++) {
            const uint32_t *o = off + 8u * g;
            const float *t = cloud_noise65;
            const float32x4x2_t ac = vuzpq_f32(vcombine_f32(vld1_f32(t + o[0]), vld1_f32(t + o[1])), vcombine_f32(vld1_f32(t + o[2]), vld1_f32(t + o[3])));
            const float32x4x2_t bd = vuzpq_f32(vcombine_f32(vld1_f32(t + o[4]), vld1_f32(t + o[5])), vcombine_f32(vld1_f32(t + o[6]), vld1_f32(t + o[7])));
            const float32x4_t fx = vld1q_f32(frac + 8u * g), fz = vld1q_f32(frac + 8u * g + 4u);
            const float32x4_t av = ac.val[0], cv = ac.val[1], bv = bd.val[0], dv = bd.val[1];
            const float32x4_t lo = vaddq_f32(vmulq_f32(vsubq_f32(bv, av), fx), av);
            const float32x4_t hi = vaddq_f32(vmulq_f32(vsubq_f32(dv, cv), fx), cv);
            const float32x4_t noise = vaddq_f32(vmulq_f32(vsubq_f32(hi, lo), fz), lo);
            float32x4x4_t p = vld4q_f32((const float *)(base + 4u * g));
            p.val[1] = vaddq_f32(dy, vaddq_f32(p.val[1], vmulq_f32(noise, amp)));
            p.val[0] = vaddq_f32(p.val[0], dx); p.val[2] = vaddq_f32(p.val[2], dz);
            p.val[0] = vaddq_f32(p.val[0], vbslq_f32(cl_gt(xmin, p.val[0]), diameter, zero));
            p.val[2] = vaddq_f32(p.val[2], vbslq_f32(cl_gt(zmin, p.val[2]), diameter, zero));
            p.val[0] = vsubq_f32(p.val[0], vbslq_f32(cl_gt(p.val[0], xmax), diameter, zero));
            p.val[2] = vsubq_f32(p.val[2], vbslq_f32(cl_gt(p.val[2], zmax), diameter, zero));
            p.val[1] = vaddq_f32(p.val[1], vbslq_f32(cl_gt(zero, p.val[1]), height, zero));
            p.val[1] = vsubq_f32(p.val[1], vbslq_f32(cl_gt(p.val[1], height), height, zero));
            vst4q_f32((float *)(base + 4u * g), p);
        }
        k += 4u * groups;
    }
#endif
    for (; k < count; k++) a2_particle_one(particles + k, s, cloud_noise);
}

/* ---- the worker: a FIFO of jobs, one producer (the guest thread holding
 * the run token), one consumer on CPU2 ---------------------------------- */
typedef struct { a2_particle *p; unsigned n; a2_field_step s; uint64_t posted; uint32_t state; } cloud_job;
#define CLOUD_JOBS 32u
static cloud_job cq[CLOUD_JOBS];
#if SHO_FIX_CLOUD_STEAL
#define CLOUD_JOB_PARTICLES 512u   /* a multiple of 4; ~0.3 ms on the worker */
enum { CQ_FREE, CQ_POSTED, CQ_TAKEN };   /* a slot is written only while FREE */
static uint32_t cq_head, cq_finished; /* head: game thread only; finished: jobs done by anyone */
#else
static uint32_t cq_head, cq_tail;     /* head: game thread only; tail: worker only (both read across) */
#endif
static int cq_waiting, cq_dead;
static SceUID cq_go = -1, cq_done = -1;
static int cq_state;                  /* 0 not started, 1 running, -1 none (jobs run on the caller) */
static uint32_t cq_worker_us, cq_wake_us, cq_jobs, cq_cores;   /* worker-written, taken by the report */

#if SHO_FIX_CHAINE
extern void sho_ngx_vspr_work(void);   /* ngx_vfog_pass.inc */
extern int sho_ngx_vspr_post(unsigned buf, uint32_t gen, const void *view);
extern uint32_t sho_flash293_last_sprites(unsigned *buf);
extern const void *ngu_current(int blk);
#endif
#if SHO_FIX_CLOUD_STEAL
static inline int cloud_claim(cloud_job *j){
    uint32_t posted = CQ_POSTED;
    return __atomic_compare_exchange_n(&j->state, &posted, CQ_TAKEN, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}
static inline void cloud_finish(cloud_job *j){
    __atomic_store_n(&j->state, CQ_FREE, __ATOMIC_RELEASE);
    __atomic_add_fetch(&cq_finished, 1u, __ATOMIC_SEQ_CST);
}
/* A signal means "there are jobs"; they may already be taken. t can lag behind a
 * slot's reuse: it then finds the newer job there, or nothing, and every job is
 * still run exactly once, by whoever claims it. */
static int cloud_worker(SceSize args, void *argp){
    (void)args; (void)argp;
    uint32_t t = 0;
    for (;;) {
        if (sceKernelWaitSema(cq_go, 1, NULL) < 0) {
            __atomic_store_n(&cq_dead, 1, __ATOMIC_SEQ_CST);
            sceKernelSignalSema(cq_done, 1);
            return 0;
        }
        while (t != __atomic_load_n(&cq_head, __ATOMIC_ACQUIRE)) {
            cloud_job *j = &cq[t++ % CLOUD_JOBS];
            if (!cloud_claim(j)) continue;
            const int core = sceKernelGetCpuId();
            const uint64_t a = sceKernelGetProcessTimeWide();
            cloud_positions_fast(j->p, j->n, &j->s);
            const uint64_t b = sceKernelGetProcessTimeWide();
            __atomic_fetch_add(&cq_worker_us, (uint32_t)(b - a), __ATOMIC_RELAXED);
            __atomic_fetch_add(&cq_wake_us, (uint32_t)(a > j->posted ? a - j->posted : 0), __ATOMIC_RELAXED);
            __atomic_fetch_add(&cq_jobs, 1u, __ATOMIC_RELAXED);
            if (core >= 0 && core < 4) __atomic_fetch_or(&cq_cores, 1u << core, __ATOMIC_RELAXED);
            cloud_finish(j);
            if (__atomic_load_n(&cq_waiting, __ATOMIC_SEQ_CST)) sceKernelSignalSema(cq_done, 1);
        }
#if SHO_FIX_CHAINE
        sho_ngx_vspr_work();   /* after the particles: a join may be waiting for those */
#endif
    }
}
#else
static int cloud_worker(SceSize args, void *argp){
    (void)args; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(cq_go, 1, NULL) < 0) {
            __atomic_store_n(&cq_dead, 1, __ATOMIC_SEQ_CST);
            sceKernelSignalSema(cq_done, 1);
            return 0;
        }
        const uint32_t t = __atomic_load_n(&cq_tail, __ATOMIC_RELAXED);
        const cloud_job *j = &cq[t % CLOUD_JOBS];
        const int core = sceKernelGetCpuId();
        const uint64_t a = sceKernelGetProcessTimeWide();
        cloud_positions_fast(j->p, j->n, &j->s);
        const uint64_t b = sceKernelGetProcessTimeWide();
        __atomic_fetch_add(&cq_worker_us, (uint32_t)(b - a), __ATOMIC_RELAXED);
        __atomic_fetch_add(&cq_wake_us, (uint32_t)(a > j->posted ? a - j->posted : 0), __ATOMIC_RELAXED);
        __atomic_fetch_add(&cq_jobs, 1u, __ATOMIC_RELAXED);
        if (core >= 0 && core < 4) __atomic_fetch_or(&cq_cores, 1u << core, __ATOMIC_RELAXED);
        __atomic_store_n(&cq_tail, t + 1u, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&cq_waiting, __ATOMIC_SEQ_CST)) sceKernelSignalSema(cq_done, 1);
    }
}
#endif
static void cloud_worker_start(void){
    /* CPU2: CPU0 is the game thread this takes the work from, CPU1 belongs to
     * the render worker alone (fab2-fab4: anything beside it starves it),
     * CPU3 is the system's. CPU2 runs SAS/audio, the palette worker and pool
     * lane 2, ~46% busy at the truck: ~1 ms of particles fits its idle time.
     * Priority as the dedicated palette worker on the same core (below audio). */
#if SHO_FIX_CLOUD_STEAL
    /* A stalled worker collects one signal per layer while the join does its jobs. */
    cq_go = sceKernelCreateSema("sho_cloud_go", 0, 0, 0x7FFFFFFF, NULL);
#else
    cq_go = sceKernelCreateSema("sho_cloud_go", 0, 0, (int)CLOUD_JOBS, NULL);
#endif
    cq_done = sceKernelCreateSema("sho_cloud_done", 0, 0, 0x7FFFFFFF, NULL);
    SceUID t = cq_go >= 0 && cq_done >= 0 ? sho_thread183_create("sho_cloud", cloud_worker, 0x10000100, 0x4000, SCE_KERNEL_CPU_MASK_USER_2) : -1;
    cq_state = t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0 ? 1 : -1;
    fprintf(stderr, "CLOUD FAST WORKER started=%d cpu_mask=%X priority=10000100 (jobs run on the game thread if 0)\n", cq_state == 1, (unsigned)SCE_KERNEL_CPU_MASK_USER_2);
}
static void cloud_check_compare(void);
/* Waits until every posted job has finished. Before anything reads or frees
 * a field's particles. Nothing spins: a kernel semaphore, 1 s per try. */
#if SHO_FIX_CLOUD_STEAL
static void cloud_join(void){
    const uint32_t h = cq_head;
    if (__atomic_load_n(&cq_finished, __ATOMIC_SEQ_CST) != h) {
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        for (uint32_t k = 1; k <= CLOUD_JOBS; k++) {   /* newest first: the worker comes from the other end */
            cloud_job *j = &cq[(h - k) % CLOUD_JOBS];
            if (!cloud_claim(j)) continue;
            cloud_positions_fast(j->p, j->n, &j->s);
            cloud_finish(j);
            CS.stolen++;
        }
        if (__atomic_load_n(&cq_dead, __ATOMIC_SEQ_CST) && cq_state == 1) {   /* it left between jobs: all of them ran here */
            cq_state = -1;
            fprintf(stderr, "CLOUD FAST WORKER gone: jobs on the game thread from now\n");
        }
        if (__atomic_load_n(&cq_finished, __ATOMIC_SEQ_CST) != h) {   /* the job the worker is inside */
            __atomic_store_n(&cq_waiting, 1, __ATOMIC_SEQ_CST);
            int tries = 0;
            while (__atomic_load_n(&cq_finished, __ATOMIC_SEQ_CST) != h) {
                SceUInt us = 1000000;
                if (sceKernelWaitSema(cq_done, 1, &us) < 0 && ++tries == 3) {
                    fprintf(stderr, "CLOUD FAST FATAL: join failed 3 times (head=%u finished=%u)\n", (unsigned)h, (unsigned)__atomic_load_n(&cq_finished, __ATOMIC_SEQ_CST));
                    fflush(stderr);
                    abort();
                }
            }
            __atomic_store_n(&cq_waiting, 0, __ATOMIC_SEQ_CST);
            CS.waits++;
        }
        CS.wait_us += sceKernelGetProcessTimeWide() - t0;
    }
    if (cloud_check) cloud_check_compare();
}
#else
static void cloud_join(void){
    const uint32_t h = cq_head;
    if (__atomic_load_n(&cq_tail, __ATOMIC_ACQUIRE) != h) {
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        __atomic_store_n(&cq_waiting, 1, __ATOMIC_SEQ_CST);
        int tries = 0;
        while (__atomic_load_n(&cq_tail, __ATOMIC_SEQ_CST) != h) {
            if (__atomic_load_n(&cq_dead, __ATOMIC_SEQ_CST)) {   /* the worker has left: its remaining jobs run here */
                for (uint32_t t = __atomic_load_n(&cq_tail, __ATOMIC_SEQ_CST); t != h; t++) cloud_positions_fast(cq[t % CLOUD_JOBS].p, cq[t % CLOUD_JOBS].n, &cq[t % CLOUD_JOBS].s);
                __atomic_store_n(&cq_tail, h, __ATOMIC_SEQ_CST);
                cq_state = -1;
                fprintf(stderr, "CLOUD FAST WORKER gone: jobs on the game thread from now\n");
                break;
            }
            SceUInt us = 1000000;
            if (sceKernelWaitSema(cq_done, 1, &us) < 0 && ++tries == 3) {
                fprintf(stderr, "CLOUD FAST FATAL: join failed 3 times (head=%u tail=%u)\n", (unsigned)h, (unsigned)__atomic_load_n(&cq_tail, __ATOMIC_SEQ_CST));
                fflush(stderr);
                abort();
            }
        }
        __atomic_store_n(&cq_waiting, 0, __ATOMIC_SEQ_CST);
        CS.wait_us += sceKernelGetProcessTimeWide() - t0; CS.waits++;
    }
    if (cloud_check) cloud_check_compare();
}
#endif
/* One layer's positions with this step: the old path, the worker, or here. */
static void cloud_positions(a2_particle *p, unsigned n, a2_particle *shadow, const a2_field_step *s){
    if (!cloud_fast) { a2_update_field_positions(p, n, s, cloud_noise); return; }   /* cloud_fast.txt "0": s1c as it was */
    if (shadow) a2_update_field_positions(shadow, n, s, cloud_noise);           /* cloudcheck: the old path, same frame, same step */
    if (!n) return;
    if (!cq_state) cloud_worker_start();
    if (cq_state != 1) { cloud_positions_fast(p, n, s); CS.sync_jobs++; return; }
#if SHO_FIX_CLOUD_STEAL
    const uint64_t posted = sceKernelGetProcessTimeWide();
    for (unsigned at = 0; at < n; at += CLOUD_JOB_PARTICLES) {
        cloud_job *j = &cq[cq_head % CLOUD_JOBS];
        if (__atomic_load_n(&j->state, __ATOMIC_ACQUIRE) != CQ_FREE) cloud_join();   /* the ring is full */
        j->p = p + at; j->n = n - at < CLOUD_JOB_PARTICLES ? n - at : CLOUD_JOB_PARTICLES; j->s = *s; j->posted = posted;
        __atomic_store_n(&j->state, CQ_POSTED, __ATOMIC_RELEASE);
        __atomic_store_n(&cq_head, cq_head + 1u, __ATOMIC_SEQ_CST);
    }
#else
    if (cq_head - __atomic_load_n(&cq_tail, __ATOMIC_ACQUIRE) >= CLOUD_JOBS) cloud_join();
    cq[cq_head % CLOUD_JOBS] = (cloud_job){ p, n, *s, sceKernelGetProcessTimeWide() };
    __atomic_store_n(&cq_head, cq_head + 1u, __ATOMIC_SEQ_CST);
#endif
    if (sceKernelSignalSema(cq_go, 1) < 0) {
        fprintf(stderr, "CLOUD FAST FATAL: worker signal failed\n");
        fflush(stderr);
        abort();
    }
    CS.jobs++;
}
static float cloud_diff(const a2_particle *a, const a2_particle *b, unsigned n){
    float mx = 0.0f;
    for (unsigned i = 0; i < n; i++) {
        if (!memcmp(&a[i], &b[i], 12)) continue;
        CK.mismatched++;
        const float d[3] = { fabsf(a[i].x - b[i].x), fabsf(a[i].y - b[i].y), fabsf(a[i].z - b[i].z) };
        for (int j = 0; j < 3; j++) { if (d[j] != d[j]) CK.nan++; else if (d[j] > mx) mx = d[j]; }
    }
    return mx;
}
/* cloudcheck: the displayed particles (new path) against the old path's
 * shadow, after the step both took. A difference is resynchronised, so each
 * compare measures one step. */
static void cloud_check_compare(void){
    for (unsigned i = 0; i < CLOUD_FIELDS; i++) {
        cloud_field *c = &CF[i];
        if (!c->field || !c->check_pending) continue;
        c->check_pending = 0;
        float mx = 0.0f;
        if (c->a && c->sa) { mx = fmaxf(mx, cloud_diff(c->a, c->sa, c->na)); memcpy(c->sa, c->a, c->na * sizeof *c->a); CK.particles += c->na; }
        if (c->b && c->sb) { mx = fmaxf(mx, cloud_diff(c->b, c->sb, c->nb)); memcpy(c->sb, c->b, c->nb * sizeof *c->b); CK.particles += c->nb; }
        if (mx > CK.max_diff) CK.max_diff = mx;
        CK.compares++;
    }
}

#ifndef SHO_FIX_LITFACE
#define SHO_FIX_LITFACE 1   /* see layer B */
#endif
static struct { float lo, hi; uint32_t gated, dark; } LF = { 2.0f, -2.0f, 0, 0 };
static void cloud_report(uint64_t now){
    static uint64_t next;
    if (now < next) return;
    if (!next) { next = now + 10000000u; return; }
    next = now + 10000000u;
    const uint32_t worker_us = __atomic_exchange_n(&cq_worker_us, 0u, __ATOMIC_RELAXED), wake_us = __atomic_exchange_n(&cq_wake_us, 0u, __ATOMIC_RELAXED);
    const uint32_t wjobs = __atomic_exchange_n(&cq_jobs, 0u, __ATOMIC_RELAXED), cores = __atomic_load_n(&cq_cores, __ATOMIC_RELAXED);
    const uint64_t frames = CS.frames ? CS.frames : CS.mask_calls;
    const double fr = frames ? (double)frames : 1.0;
    /* game_ms: the game thread's update calls plus its joins, per frame with clouds;
     * worker_ms: the particles on the worker; cores: where it ran (bit n = CPUn) */
    fprintf(stderr, "PERF CLOUD updates=%llu particles=%llu mask_fields=%llu mask_sprites=%llu lit_fields=%llu lit_sprites=%llu batches=%llu reseeds=%llu us=%llu"
            " mode=%s check=%d frames=%llu game_ms=%.3f update_ms=%.3f wait_ms=%.3f waits=%llu worker_ms=%.3f worker_cores=%X wake_us=%.0f jobs=%llu sync_jobs=%llu stolen=%llu\n",
            (unsigned long long)CS.updates, (unsigned long long)CS.particles, (unsigned long long)CS.mask_fields, (unsigned long long)CS.mask_sprites,
            (unsigned long long)CS.lit_fields, (unsigned long long)CS.lit_sprites, (unsigned long long)CS.batches, (unsigned long long)CS.reseeds,
            (unsigned long long)CS.us,
            !cloud_fast ? "old" : cq_state == 1 ? "fast_async" : "fast_sync", cloud_check, (unsigned long long)frames,
            (double)(CS.us + CS.wait_us) / 1000.0 / fr, (double)CS.us / 1000.0 / fr, (double)CS.wait_us / 1000.0 / fr, (unsigned long long)CS.waits,
            (double)worker_us / 1000.0 / fr, (unsigned)cores, wjobs ? (double)wake_us / wjobs : 0.0, (unsigned long long)CS.jobs, (unsigned long long)CS.sync_jobs, (unsigned long long)CS.stolen);
    fprintf(stderr, "PERF LITFACE on=%d facing=%.2f..%.2f gated_fields=%u dark_sprites=%u\n", SHO_FIX_LITFACE, (double)LF.lo, (double)LF.hi, (unsigned)LF.gated, (unsigned)LF.dark);
    LF.lo = 2.0f; LF.hi = -2.0f; LF.gated = LF.dark = 0;
    if (cloud_check)
        fprintf(stderr, "CLOUD CHECK compares=%llu particles=%llu mismatched=%llu nan=%llu max_diff=%.9g\n",
                (unsigned long long)CK.compares, (unsigned long long)CK.particles, (unsigned long long)CK.mismatched, (unsigned long long)CK.nan, (double)CK.max_diff);
    memset(&CS, 0, sizeof CS);
    memset(&CK, 0, sizeof CK);
}
static void seed(a2_particle *p, uint32_t n, float radius, float height){   /* 08863E34's seeding (its rand, ours) */
    for (uint32_t i = 0; i < n; i++) {
        p[i].x = (cloud_rand01() * 2.0f - 1.0f) * radius;
        p[i].y = cloud_rand01() * height;
        p[i].z = (cloud_rand01() * 2.0f - 1.0f) * radius;
        p[i].payload = 0;
    }
}
static cloud_field *field_get(uint32_t f, int create){
    cloud_field *free_slot = NULL, *oldest = NULL;
    for (unsigned i = 0; i < CLOUD_FIELDS; i++) {
        if (CF[i].field == f) return &CF[i];
        if (!CF[i].field && !free_slot) free_slot = &CF[i];
        if (CF[i].field && (!oldest || CF[i].seen < oldest->seen)) oldest = &CF[i];
    }
    if (!create) return NULL;
    cloud_field *c = free_slot ? free_slot : oldest;
    if (c->a || c->b) cloud_join();   /* clouds1: no job may still move them */
    free(c->a); free(c->b); free(c->sa); free(c->sb);
    memset(c, 0, sizeof *c); c->field = f;
    memcpy(&c->st, psp_mem_ptr(f + 0x84u, sizeof c->st), sizeof c->st);   /* the game's state as the field starts */
    c->reference_y = cf(f + 0xACu);
    return c;
}
/* The field's moving state with this frame's parameters. */
static void field_params(cloud_field *c, uint32_t f){
    const a2_field *g = psp_mem_ptr(f + 0x84u, sizeof *g);
    if (!g) return;
    c->st.fall_speed = g->fall_speed; c->st.noise_drift = g->noise_drift; c->st.turbulence = g->turbulence;
    c->st.wind_speed = g->wind_speed; c->st.noise_turn = g->noise_turn; c->st.wind_turn = g->wind_turn; c->st.follow = g->follow;
    c->st.reference_y = c->reference_y;
}
void sho_cloud_update(void){   /* 08863E34 (a0 field, a1 context) */
    const uint32_t owner = sho_prof_fn; sho_prof_fn = 0x08863E34u;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const uint32_t f = psp_cpu.r[PSP_REG_A0], ctx = psp_cpu.r[PSP_REG_A1];
    if (!cloud_noise_ok) { const float *t = psp_mem_ptr(0x089F140Cu, sizeof cloud_noise); if (t) {
        memcpy(cloud_noise, t, sizeof cloud_noise); cloud_noise_ok = 1;
        for (unsigned r = 0; r < 64u; r++) { memcpy(cloud_noise65 + r * 65u, cloud_noise + r * 64u, 64u * sizeof(float)); cloud_noise65[r * 65u + 64u] = cloud_noise[r * 64u]; }
    } }
    const uint32_t player = cw(ctx + 0x14u);
    cloud_field *c = f ? field_get(f, 1) : NULL;
    if (c && cloud_noise_ok && player) {
        c->seen = ++cloud_tick;
        const uint32_t na = cw(f + 0x50u), nb = cw(f + 0x6Cu);
        const float ra = cf(f + 0x54u), rb = cf(f + 0x70u), ha = cf(f + 0x58u), hb = cf(f + 0x74u);
        if (c->have_a && (na != c->na || nb != c->nb || ra != c->ra || rb != c->rb)) {   /* another layer set: start again */
            cloud_join();   /* clouds1: no job may still move them */
            free(c->a); free(c->b); free(c->sa); free(c->sb); c->a = c->b = c->sa = c->sb = NULL; c->have_a = 0; CS.reseeds++;
        }
        const uint32_t world = cw(player + 0x38u);
        if (!c->have_a) {
            c->na = na < 8192u ? na : 8192u; c->nb = nb < 8192u ? nb : 8192u; c->ra = ra; c->rb = rb;
            c->a = c->na ? malloc(c->na * sizeof *c->a) : NULL; seed(c->a, c->a ? c->na : 0, ra, ha);
            c->b = c->nb ? malloc(c->nb * sizeof *c->b) : NULL; seed(c->b, c->b ? c->nb : 0, rb, ha);   /* layer B seeded with A's height, as the game */
            c->have_a = 1; c->reference_y = cf(world + 0x44u);
            if (cloud_check && cloud_fast) {   /* the old path's shadow starts from the same seed */
                if (c->a && (c->sa = malloc(c->na * sizeof *c->a))) memcpy(c->sa, c->a, c->na * sizeof *c->a);
                if (c->b && (c->sb = malloc(c->nb * sizeof *c->b))) memcpy(c->sb, c->b, c->nb * sizeof *c->b);
            }
        }
        const float *cp = psp_mem_ptr(world + 0x40u, 12);
        const a2_position centre = cp ? (a2_position){ cp[0], cp[1], cp[2] } : (a2_position){ 0, 0, 0 };
        const float dt = cf(ctx + 8u);
        const uint32_t attached = c->st.follow ? cw(f + 0x38u) + 0x44u : 0;
        float attached_y;
        /* Each layer's update moves the field's state on, as the game's two calls did. */
        /* clouds1: a2_update_field split: the step here, the positions by cloud_positions. */
        if (cloud_check && cloud_fast) cloud_join();   /* compare the previous step before this one */
        {   static uint64_t last_seq; extern volatile uint64_t sho_prof_frame_seq;
            const uint64_t seq = sho_prof_frame_seq; if (seq && seq != last_seq) { last_seq = seq; CS.frames++; } }   /* 0: no frame clock, mask calls count */
        a2_particle none;
        field_params(c, f);
        const a2_field_step step_a = a2_prepare_field_step(&c->st, centre, dt, ra, ha, attached ? &attached_y : NULL);
        cloud_positions(c->a ? c->a : &none, c->a ? c->na : 0, c->a ? c->sa : NULL, &step_a);
        if (c->b) {
            field_params(c, f);
            const a2_field_step step_b = a2_prepare_field_step(&c->st, centre, dt, rb, hb, attached ? &attached_y : NULL);
            cloud_positions(c->b, c->nb, c->sb, &step_b);
        }
        if (cloud_check && cloud_fast) c->check_pending = 1;
        if (attached) cwf(attached, attached_y);
        c->reference_y = cf(world + 0x44u);
        cwf(f + 0xACu, c->reference_y);
        CS.particles += c->na + (c->b ? c->nb : 0);
    }
    CS.updates++;
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    CS.us += t1 - t0;
    cloud_report(t1);
    sho_prof_fn = owner;
}

/* fab47e: layer A's particle count of field f (0 if the subsystem has none).
 * The game's array +0x4C no longer exists, so the fog marker asks here. */
uint32_t sho_cloud_mask_count(uint32_t f){
    cloud_field *c = f ? field_get(f, 0) : NULL;
    return c && c->a ? c->na : 0u;
}

#if SHO_FIX_CHAINE
/* The snapshot just taken, to the worker. Never blocks. The last particle join
 * was this frame's draw_mask, so the worker is normally idle here. */
static void cloud_vspr_post(void){
    static uint32_t last_gen;
    unsigned buf; const uint32_t gen = sho_flash293_last_sprites(&buf);
    if (gen == last_gen) return;   /* sho_flash293_fog_sprites_from took none */
    last_gen = gen;
    if (cloud_fast && cq_state == 1 && sho_ngx_vspr_post(buf, gen, ngu_current(NGU_BLK_VIEW))) sceKernelSignalSema(cq_go, 1);
}
#endif
/* ---- layer A: the fog mask's sprites (flash293.c draws them natively) ---- */
void sho_cloud_draw_mask(void){   /* 088647AC (a0 as the game's) */
    const uint32_t owner = sho_prof_fn; sho_prof_fn = 0x088647ACu;
    cloud_join();   /* clouds1: the worker's positions are this frame's */
    CS.mask_calls++;
    /* s1c: not sho_flash293_fog_mask_native(): that waits for a fog pass that
     * only these records open (fab46d: no fog at all) */
    {   static unsigned diag;   /* fab47d: which part of the mask gate fails */
        if (++diag <= 60u || diag % 300u == 0u) {
            extern void sho_flash293_fog_diag(uint32_t *, uint32_t *, uint32_t *);
            uint32_t s, p, t; sho_flash293_fog_diag(&s, &p, &t);
            const uint32_t f0 = cw(0x089EEC48u); cloud_field *c0 = f0 ? field_get(f0, 0) : NULL;
            fprintf(stderr, "CLOUD MASK GATE n=%u frame=%d spr_on=%u fog_serial=%u pub=%u target=%08X field=%08X host=%d na=%u\n",
                    diag, sho_flash293_fog_frame(), sho_flash293_fog_sprites_on, s, p, t, f0, c0 != NULL, c0 ? (unsigned)c0->na : 0u);
        } }
    if (sho_flash293_fog_frame() && sho_flash293_fog_sprites_on)
        for (uint32_t f = cw(0x089EEC48u); f; f = cw(f + 0x40u)) {
            cloud_field *c = field_get(f, 0);
            if (!c || !c->a || !c->na) continue;
            const uint32_t raster = cw(f + 0x48u);
            uint32_t words[32]; const unsigned nw = raster ? n1_raster(cw, raster, words) : 0;
            ngu_cloud_mask_field(words, nw);   /* opens the mask pass; the field's raster for its sprites */
            sho_flash293_fog_sprites_from(f, &c->a[0].x, c->na);
#if SHO_FIX_CHAINE
            cloud_vspr_post();
#endif
            CS.mask_fields++; CS.mask_sprites += c->na;
        }
    sho_prof_fn = owner;
}

/* ---- layer B: the flashlight-lit sprites (0886490C's fade) -------------- */
/* litface (2026-11-07): the flashlight towards the camera halved the frame (Vita: 30 FPS, 59 without these
 * sprites, 32 with them at a quarter of the fragments). A sprite is a screen rectangle at its depth, so the beam
 * running along the lens makes ~90 quads of 12-14 screens, and the player sees nothing the light falls on. The
 * game asks only how bright a sprite is, never where the beam points. Here the fade also goes with the angle:
 * as the game's from LITFACE_FULL (beam across the view) to nothing at LITFACE_NONE, then no sprite is built.
 * A sprite whose colour truncates to 0 adds nothing and is not built either. */
#define LITFACE_FULL 0.0f
#define LITFACE_NONE (-0.35f)
static uint32_t lit_colour(float intensity){
    const float g = intensity < 0.0f ? 0.0f : intensity;
    uint32_t grey = g >= 255.0f ? 255u : (uint32_t)(int32_t)g;
    return 0xFF000000u | (grey & 0xFFu) | (grey & 0xFFu) << 8 | (grey & 0xFFu) << 16;
}
#define CLOUD_BATCH 1024u
static struct { sho_ptx_header h; sho_ptx_vertex v[CLOUD_BATCH * 4]; } cloud_batch;
static void lit_flush(uint32_t raster, const uint32_t *words, unsigned nw){
    if (!cloud_batch.h.quads) return;
    cloud_batch.h.raster = raster; cloud_batch.h.mode = 3;
    extern int ngu_ptx_record(const uint32_t *, unsigned, const void *, uint32_t);
    if (ngu_ptx_record(words, nw, &cloud_batch, (uint32_t)(sizeof cloud_batch.h + cloud_batch.h.quads * 4u * sizeof(sho_ptx_vertex)))) CS.batches++;
    cloud_batch.h.quads = 0;
}
/* The GU sprite between a and b (GE space) is a screen rectangle at b's
 * depth: its corners as GE-space points through the record's own camera. */
typedef struct { float v[4][3], inv[4][3]; } cloud_cam;
static int cam_load(cloud_cam *k){
    extern const void *ngu_current(int blk);
    const ngu_view *vw = ngu_current(NGU_BLK_VIEW);
    if (!vw) return 0;
    memcpy(k->v, vw->view.r, sizeof k->v);
    const float (*m)[3] = k->v;
    const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1], i = m[2][2];
    const float A = e * i - f * h, B = f * g - d * i, C = d * h - e * g, det = a * A + b * B + c * C;
    if (!(fabsf(det) > 1e-20f)) return 0;
    const float s = 1.0f / det;
    float (*r)[3] = k->inv;
    r[0][0] = A * s; r[0][1] = (c * h - b * i) * s; r[0][2] = (b * f - c * e) * s;
    r[1][0] = B * s; r[1][1] = (a * i - c * g) * s; r[1][2] = (c * d - a * f) * s;
    r[2][0] = C * s; r[2][1] = (b * g - a * h) * s; r[2][2] = (a * e - b * d) * s;
    for (int j = 0; j < 3; j++) r[3][j] = -(m[3][0] * r[0][j] + m[3][1] * r[1][j] + m[3][2] * r[2][j]);
    return 1;
}
static inline void m43(float *o, const float *p, const float (*m)[3]){
    for (int j = 0; j < 3; j++) o[j] = p[0] * m[0][j] + p[1] * m[1][j] + p[2] * m[2][j] + m[3][j];
}
static int sprite_quad(const cloud_cam *k, const float *a, const float *b, sho_ptx_vertex *v, uint32_t colour){
    float ea[3], eb[3]; m43(ea, a, k->v); m43(eb, b, k->v);
    if (!(fabsf(ea[2]) > 1e-6f) || !(fabsf(eb[2]) > 1e-6f)) return 0;
    const float s = eb[2] / ea[2], ax = ea[0] * s, ay = ea[1] * s;
    const float e4[4][3] = { { ax, ay, eb[2] }, { eb[0], ay, eb[2] }, { eb[0], eb[1], eb[2] }, { ax, eb[1], eb[2] } };
    static const float uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    for (int i = 0; i < 4; i++) { float g[3]; m43(g, e4[i], k->inv); v[i] = (sho_ptx_vertex){ g[0], g[1], g[2], uv[i][0], uv[i][1], colour }; }
    return 1;
}
static void lit_field(uint32_t f, const cloud_field *c, const cloud_cam *k){
    uint32_t light = cw(0x089EE8F4u);
    while (light && !cb(light + 0xEEu)) light = cw(light + 0xE8u);
    if (!light) return;
    const uint32_t camera_owner = cw(cw(0x08CF8634u));
    const float *camera = psp_mem_ptr(cw(camera_owner + 4u), 0x4C);
    const float *basis = psp_mem_ptr(cw(light + 0x38u) + 0x10u, 60), *origin = psp_mem_ptr(0x08D8B580u, 12), *settings = psp_mem_ptr(f + 0x70u, 16);
    if (!camera || !basis || !origin || !settings) return;
    const float forward_x = camera[12], forward_y = camera[13], forward_z = camera[14];
#if SHO_FIX_LITFACE
    const float facing = (forward_x * basis[8] + forward_y * basis[9]) + forward_z * basis[10];   /* 1 the beam leaves the camera, -1 it comes at it */
    if (facing < LF.lo) LF.lo = facing;
    if (facing > LF.hi) LF.hi = facing;
    if (facing <= LITFACE_NONE) { LF.gated++; return; }
    const float face = facing >= LITFACE_FULL ? 1.0f : (facing - LITFACE_NONE) / (LITFACE_FULL - LITFACE_NONE);
#endif
    const float plane = -((camera[16] * forward_x + camera[17] * forward_y) + camera[18] * forward_z);
    const float near_clip = cf(camera_owner + 0x80u), fade_edge = near_clip + 0.5f;
    const float size = cf(f + 0x80u);
    const float half[3] = { camera[8] * size - camera[4] * size, camera[9] * size - camera[5] * size, camera[10] * size - camera[6] * size };
    const float base_y = cf(cw(f + 0x38u) + 0x44u), fade_top = cf(f + 0x74u) - cf(f + 0x7Cu);
    const uint32_t raster = cw(f + 0x48u);
    uint32_t words[32]; const unsigned nw = raster ? n1_raster(cw, raster, words) : 0;
    unsigned drawn = 0;
    for (uint32_t i = 0; i < c->nb; i++) {
        const a2_particle *p = &c->b[i];
        const float world_y = base_y + p->y;
        const float depth = ((forward_x * p->x + forward_y * world_y) + forward_z * p->z) + plane;
        if (!(near_clip < depth)) continue;
        const float lx = p->x - basis[12], ly = world_y - basis[13], lz = p->z - basis[14];
        const float light_depth = (lx * basis[8] + ly * basis[9]) + lz * basis[10];
        float fade = 0.0f;
        if (!(light_depth < 0.0f)) {
            const float rcp = 1.0f / (light_depth + 0.03f);
            const float rx = ((lx * basis[0] + ly * basis[1]) + lz * basis[2]) * rcp, ry = ((lx * basis[4] + ly * basis[5]) + lz * basis[6]) * rcp;
            const float r2 = rx * rx + ry * ry;
            if (r2 <= 0.5f) fade = (1.0f - light_depth / settings[0]) * (1.0f - r2 * 2.0f);
        }
        if (depth < fade_edge) fade *= (depth - near_clip) * 2.0f;
        const float height_fade = settings[3];
        if (p->y < height_fade) fade *= p->y / height_fade;
        else if (fade_top < p->y) fade *= (settings[1] - p->y) / height_fade;
#if SHO_FIX_LITFACE
        fade *= face;
#endif
        if (fade <= 0.0f) continue;
#if SHO_FIX_LITFACE
        if (fade * settings[2] < 1.0f) { LF.dark++; continue; }
#endif
        const float x = p->x - origin[0], y = world_y - origin[1], z = p->z - origin[2];
        const float a[3] = { x - half[0], y - half[1], z - half[2] }, b[3] = { x + half[0], y + half[1], z + half[2] };
        if (cloud_batch.h.quads == CLOUD_BATCH) lit_flush(raster, words, nw);
        if (sprite_quad(k, a, b, &cloud_batch.v[cloud_batch.h.quads * 4u], lit_colour(fade * settings[2]))) { cloud_batch.h.quads++; drawn++; }
    }
    lit_flush(raster, words, nw);
    CS.lit_fields++; CS.lit_sprites += drawn;
}
void sho_cloud_draw_lit(void){   /* 08864ED4 */
    const uint32_t owner = sho_prof_fn; sho_prof_fn = 0x08864ED4u;
    cloud_join();   /* clouds1 */
    cloud_cam k;
    if (cam_load(&k))
        for (uint32_t f = cw(0x089EEC48u); f; f = cw(f + 0x40u)) {
            cloud_field *c = field_get(f, 0);
            if (c && c->b && c->nb) lit_field(f, c, &k);
        }
    sho_prof_fn = owner;
}
