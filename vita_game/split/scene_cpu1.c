/* Core split, stage 1 (2026-11-20): the frame packet ring and the scene builder thread on CPU1 (split/scene_packet.h).
 *
 * Ring: two sp_frame. CPU0 (the game thread) fills one (sp_open .. sp_close) while CPU1 draws the other. A packet is
 *   0 free -> 1 CPU0 filling -> 2 closed -> 3 CPU1 drawing -> 4 drawn -> 0 (CPU0 takes it back in sp_open: the deferred
 *   guest frees of that frame run there, on CPU0, because a free is guest code and CPU1 never runs guest code).
 * CPU1 draws each pass between vrw_split_begin / vrw_split_end (the driver's second producer), the world part
 *   (scene_world.c sw_draw_pass), then the objects (scene_objects.c so_draw_pass), then vrw_split_frame_done.
 * Deferred frees: a guest function that frees a resource entry the packet references asks sp_defer_call first; while a
 *   live packet leases the entry, the call is queued with its arguments and made by CPU0 once that packet is drawn.
 *
 * Thread: "sp_scene", CPU1 only (SCE_KERNEL_CPU_MASK_USER_1): the Vita RenderWare render thread moves to CPU2
 *   (vrw_gxm_vita.c make_thread "vrw_render": USER_2), CPU3 is the system's. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include "scene_packet.h"
#include "scene_world.h"
#include "scene_objects.h"

#include "sp_time.h"
uint64_t sp_t_us[SPT_N]; unsigned sp_t_fine;   /* vrw188n diagnostic: split/sp_time.h */
volatile int sho_split_on = 1;               /* the switch: 0 = everything as before (debug menu / bench "split on|off") */
static sp_frame SPF[2] __attribute__((aligned(64)));
static SceUID sp_sem_work = -1, sp_sem_free = -1, sp_tid = -1;
static volatile uint32_t sp_work_frame;  /* the frame CPU1 is asked to draw */
#define SP_DEFER 512u
typedef struct { uint32_t frame, fn, a0, a1; } sp_deferred;
static sp_deferred SPD[SP_DEFER]; static unsigned sp_ndefer;
static struct { uint64_t frames, waits, wait_us, deferred, defer_full, cpu1_us, cpu1_frames, early_passes; } SPS;
static sp_frame *sp_cur;                 /* CPU0: the packet frame_close is filling (NULL outside it or with the split off) */
sp_frame *sp_current(void){ return sp_cur; }

int sp_on(void){ return sho_split_on && sp_tid >= 0; }

/* vrw187 (vrw186d at the truck: the same commands split on and off, but the GPU idled 0.35 ms a frame more and was busy
 * 0.25 ms more: CPU1 began a frame's passes only at sp_close, after the whole iMsgDoRender, so the frame was handed
 * over up to ~2 ms after CPU0's show). Now CPU1 draws each pass as soon as CPU0 is done with it (sp_pass_ready at the
 * end of each scene hook; sp_close for the rest): the frames in order (the oldest first), a frame in state 1 (CPU0
 * still filling) up to its nready, in state 2 (closed) to the end, then vrw_split_frame_done. */
static sp_frame *sp_next_frame(void){
    sp_frame *best = NULL;
    for (int k = 0; k < 2; k++) {
        sp_frame *f = &SPF[k];
        const uint32_t st = __atomic_load_n(&f->state, __ATOMIC_ACQUIRE);
        if (st != 1u && st != 2u) continue;
        if (!best || (int32_t)(f->frame - best->frame) < 0) best = f;
    }
    return best;
}
static int sp_entry(SceSize a, void *argp){
    (void)a; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(sp_sem_work, 1, NULL) < 0) return 0;
        for (;;) {
            sp_frame *f = sp_next_frame();
            if (!f) break;
            const uint32_t st = __atomic_load_n(&f->state, __ATOMIC_ACQUIRE);
            const uint32_t rd = __atomic_load_n(&f->nready, __ATOMIC_ACQUIRE);   /* after the state: closed means nready is final */
            const uint64_t t0 = sceKernelGetProcessTimeWide();
            const uint32_t from = f->ndrawn;
            for (; f->ndrawn < rd; f->ndrawn++) {
                const sp_pass *p = &f->pass[f->ndrawn];
                vrw_split_begin(f->frame, p->mark);
                sw_draw_pass(f, p);
                so_draw_pass(f, p);
                vrw_split_end();
            }
            if (f->ndrawn > from) { SPS.cpu1_us += sceKernelGetProcessTimeWide() - t0; if (st == 1u) SPS.early_passes += f->ndrawn - from; }
            if (st != 2u) break;   /* CPU0 is still filling it: the next sp_pass_ready / sp_close wakes this thread */
            vrw_split_frame_done(f->frame);
            SPS.cpu1_frames++;
            __atomic_store_n(&f->state, 4u, __ATOMIC_RELEASE);
            sceKernelSignalSema(sp_sem_free, 1);
        }
    }
}
void sp_start(void){
    if (sp_tid >= 0) return;
    sp_sem_work = sceKernelCreateSema("sp_work", 0, 0, 64, NULL);   /* vrw187: a signal a pass */
    sp_sem_free = sceKernelCreateSema("sp_free", 0, 0, 2, NULL);
    if (sp_sem_work < 0 || sp_sem_free < 0) { fprintf(stderr, "SPLIT no semaphores %08X %08X\n", (unsigned)sp_sem_work, (unsigned)sp_sem_free); return; }
    const SceUID t = sceKernelCreateThread("sp_scene", sp_entry, 0xA0, 256u * 1024u, 0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2, NULL);   /* vrw184: CPU1+2, shared with vrw_render */
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) { fprintf(stderr, "SPLIT thread refused %08X\n", (unsigned)t); return; }
    sp_tid = t;
    vrw_split_handover(1);   /* vrw185: the builder hands each frame to the render thread as soon as it is finished */
    fprintf(stderr, "SPLIT THREAD sp_scene tid=%08X priority=A0 mask=%X\n", (unsigned)t, (unsigned)SCE_KERNEL_CPU_MASK_USER_1);
}
/* CPU0: the deferred guest calls of every drawn packet, then the packet is free again */
static void sp_reclaim(sp_frame *f){
    if (__atomic_load_n(&f->state, __ATOMIC_ACQUIRE) != 4u) return;
    unsigned w = 0;
    for (unsigned i = 0; i < sp_ndefer; i++) {
        if (SPD[i].frame != f->frame) { SPD[w++] = SPD[i]; continue; }
        psp_cpu.r[4] = SPD[i].a0; psp_cpu.r[5] = SPD[i].a1; psp_dispatch(SPD[i].fn);
    }
    sp_ndefer = w;
    f->state = 0u;
}
sp_frame *sp_open(uint32_t frame){
    for (;;) {
        for (int k = 0; k < 2; k++) sp_reclaim(&SPF[k]);
        for (int k = 0; k < 2; k++) {
            sp_frame *f = &SPF[k];
            if (f->state != 0u) continue;
            f->frame = frame; f->npasses = f->nsectors = f->natomics = f->nbones = f->nleases = f->overflow = 0;
            f->nready = 0u; f->ndrawn = 0u;
            __atomic_store_n(&f->state, 1u, __ATOMIC_RELEASE);
            SPS.frames++;
            sp_cur = f;
            return f;
        }
        /* both busy: CPU1 is a whole frame behind - wait for it (counted: this is the pipeline's only CPU0 wait) */
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        sceKernelWaitSema(sp_sem_free, 1, NULL);
        SPS.waits++; SPS.wait_us += sceKernelGetProcessTimeWide() - t0;
    }
}
sp_pass *sp_pass_open(sp_frame *f){
    if (!f || f->npasses >= SP_PASSES) { if (f) f->overflow++; return NULL; }
    sp_pass *p = &f->pass[f->npasses];
    memset(p, 0, sizeof *p);
    p->first_sector = f->nsectors; p->first_atomic = f->natomics;
    const unsigned m = vrw_split_mark();
    if (m == ~0u) { f->overflow++; return NULL; }
    p->mark = m;
    f->npasses++;
    return p;
}
void sp_pass_ready(sp_frame *f){
    if (!f || f != sp_cur || __atomic_load_n(&f->nready, __ATOMIC_RELAXED) == f->npasses) return;
    __atomic_store_n(&f->nready, f->npasses, __ATOMIC_RELEASE);
    sceKernelSignalSema(sp_sem_work, 1);
}
void sp_close(sp_frame *f){
    if (!f) return;
    sp_cur = NULL;
    vrw_split_close(f->frame);
    __atomic_store_n(&f->nready, f->npasses, __ATOMIC_RELEASE);   /* vrw187: before the state (CPU1 reads them in that order) */
    __atomic_store_n(&f->state, 2u, __ATOMIC_RELEASE);
    sceKernelSignalSema(sp_sem_work, 1);
    if (SPS.frames % 600u == 0u) {
        fprintf(stderr, "SPLIT FRAME frames=%llu cpu0_waits=%llu cpu0_wait_ms=%.3f cpu1_ms=%.3f early_passes=%llu deferred=%llu defer_full=%llu last_passes=%u sectors=%u atomics=%u bones=%u overflow=%u\n",
                (unsigned long long)SPS.frames, (unsigned long long)SPS.waits, SPS.frames ? SPS.wait_us / 1000.0 / SPS.frames : 0.0,
                SPS.cpu1_frames ? SPS.cpu1_us / 1000.0 / SPS.cpu1_frames : 0.0, (unsigned long long)SPS.early_passes, (unsigned long long)SPS.deferred, (unsigned long long)SPS.defer_full,
                f->npasses, f->nsectors, f->natomics, f->nbones, f->overflow);
        memset(&SPS, 0, sizeof SPS);
    }
}
int sp_lease(sp_frame *f, uint32_t entry){
    if (!f || !entry) return 0;
    for (uint32_t i = 0; i < f->nleases; i++) if (f->lease[i] == entry) return 1;
    if (f->nleases >= SP_LEASES) { f->overflow++; return 0; }
    f->lease[f->nleases++] = entry;
    return 1;
}
/* 1: entry is leased by a packet CPU1 has not finished: the guest call fn(a0, a1) is queued and made after that frame */
int sp_defer_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t entry){
    for (int k = 0; k < 2; k++) {
        sp_frame *f = &SPF[k];
        const uint32_t st = __atomic_load_n(&f->state, __ATOMIC_ACQUIRE);
        if (st < 1u || st > 3u) continue;   /* the frame CPU0 fills (its passes are drawn later) and the frames CPU1 has not drawn */
        for (uint32_t i = 0; i < f->nleases; i++) if (f->lease[i] == entry) {
            if (sp_ndefer >= SP_DEFER) { SPS.defer_full++; return 0; }   /* full: the caller frees now (counted) */
            SPD[sp_ndefer++] = (sp_deferred){ f->frame, fn, a0, a1 };
            SPS.deferred++;
            return 1;
        }
    }
    return 0;
}
int sp_defer_free(uint32_t entry){ (void)entry; return 0; }   /* superseded by sp_defer_call (the caller's guest free and its arguments) */
