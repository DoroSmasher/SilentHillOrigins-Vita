/* Claude 310: the game's libgu as native code (see ngu.h). */
#include "ngu.h"
#include "nrw.h"   /* NRW WP0: the native emit entries below (ngu_emit_draw ...) */
#include <psprecomp/mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "ngu_payload.h"
#include "render_matrix.h"
#include <stdatomic.h>
#include "ngu_texture.h"
#include "defer208.h"
void ngu_phase(uint32_t tag);   /* P67/P68: timed tags, defined with NGU_PROF */

/* fix mask (street, 2026-11-05). Each switch alone; 0 restores the old path.
 * DRAW_SKIP: the world redraw into the fog mask records nothing but its first
 *   draw (world_scene_native.c opens the scope; see ngu_mask_redraw).
 * LOAD1: one psp_mem_ptr per matrix, vector and material, not one per float.
 * VCHECK256: the vertex cache's byte check every 256th hit (was 32nd; the
 *   streetd6 run: mismatches=0 throughout). The first two hits of a copy stay. */
#define SHO_FIX_MASK_DRAW_SKIP 1
#define SHO_FIX_LOAD1 1
#define SHO_FIX_VCHECK256 1

/* fix textures (street, 2026-11-05). 0 restores the old path.
 * TEX_BUDGET: new texels are decoded in full up to a budget per recorded frame;
 * past it a 3D draw gets a stand-in of 1/4 the size per side, made whole by
 * later draws of the same texture as the budget allows (see ngu_tb_step). */
#define SHO_FIX_TEX_BUDGET 1

/* fix touch (native-hot, 2026-11-05). 0 restores the old path.
 * TOUCH_FAST: the mark every state write leaves for ngu_call_exit, always inline.
 *   gcc inlined ngu_touch at some sites only: ngu_tex_raster (each mesh, F000000D)
 *   kept six calls of it (table loads, bounds, a byte loop) with four memcmp and
 *   four memcpy for one-word arrays. The field, its block and its size are
 *   constants at an NGU_PUT, so what is left is a store and the two range
 *   compares. Same bytes marked, same ranges (test_ngu_touch.py). */
#define SHO_FIX_TOUCH_FAST 1
/* MATERIAL_PUT: ngu_rw_material (F0000003) writes its fields itself, not through
 * the switch of ngu_material and the two halves of ngu_ambient. */
#define SHO_FIX_MATERIAL_PUT 1

/* Fable N4 (2026-11-02): equality of n bytes, !memcmp(a, b, n). The checks
 * below only ask "equal?", over vertex streams and texture sources of up to
 * hundreds of KB a draw (fab29d slow frames: F000000B 1.45, F0000029 2.07 ms).
 * newlib's memcmp takes a word per ~9 instructions on the Vita; here eight
 * words share one test and the next lines are requested ahead. */
typedef uint32_t __attribute__((may_alias)) ngu_u32a;
static int ngu_same(const void *a, const void *b, size_t n){
    const uint8_t *p = a, *q = b;
    if (((uintptr_t)p | (uintptr_t)q) & 3u) return !memcmp(p, q, n);
    for (; n >= 32u; p += 32, q += 32, n -= 32u) {
        __builtin_prefetch(p + 256); __builtin_prefetch(q + 256);
        const ngu_u32a *x = (const ngu_u32a *)p, *y = (const ngu_u32a *)q;
        if (((x[0] ^ y[0]) | (x[1] ^ y[1]) | (x[2] ^ y[2]) | (x[3] ^ y[3]) |
             (x[4] ^ y[4]) | (x[5] ^ y[5]) | (x[6] ^ y[6]) | (x[7] ^ y[7])) != 0u) return 0;
    }
    return !n || !memcmp(p, q, n);
}
/* A state field written only when its bytes change (floats bit for bit): an
 * unchanged block keeps its frozen copy, and the next draw shares it instead
 * of copying the block into the arena again. Records see the same contents. */
/* fmv2: every write also marks its bytes as set by the list being recorded
 * (ngu_touch), whether or not the value changed: what a called list leaves
 * behind on the GE (see ngu_call_exit). */
#if SHO_FIX_TOUCH_FAST
#define NGU_TOUCH(b, field, n) ngu_touch_all((b), (field), (n))   /* defined with ngu_list */
#else
static void ngu_touch(int b, const void *field, unsigned n, uint8_t bits);
#define NGU_TOUCH(b, field, n) ngu_touch((b), (field), (n), 0xFFu)
#endif
#define NGU_PUT(b, field, value) do { const __typeof__(field) ngu_v_ = (value); NGU_TOUCH((b), &(field), sizeof ngu_v_); \
    if (memcmp(&(field), &ngu_v_, sizeof ngu_v_)) { ngu_edit(b); (field) = ngu_v_; } } while (0)
#define NGU_PUTN(b, dst, src, n) do { NGU_TOUCH((b), (dst), (n)); if (memcmp((dst), (src), (n))) { ngu_edit(b); memcpy((dst), (src), (n)); } } while (0)

/* ---- current state ------------------------------------------------------ */
static ngu_xform ngu_X;
static ngu_view ngu_V;
static ngu_light_block ngu_L;
static ngu_texture ngu_T;
static ngu_raster ngu_R;
static void *const NGU_CUR[NGU_BLKS] = { &ngu_X, &ngu_V, &ngu_L, &ngu_T, &ngu_R };
static const uint32_t NGU_SIZE[NGU_BLKS] = { sizeof ngu_X, sizeof ngu_V, sizeof ngu_L, sizeof ngu_T, sizeof ngu_R };
/* fmv2: all five blocks side by side, for a list's touched bytes and exit state */
typedef nrw_state ngu_state_all;   /* NRW: the same struct (nrw.h) */
static const uint32_t NGU_OFF[NGU_BLKS] = { offsetof(ngu_state_all, x), offsetof(ngu_state_all, v), offsetof(ngu_state_all, l),
                                            offsetof(ngu_state_all, t), offsetof(ngu_state_all, r) };
static const void *ngu_frozen[NGU_BLKS];   /* the arena copy of each block, NULL once edited */

/* ---- display lists ------------------------------------------------------ */
/* Each GE list the game builds (sceGuStart) records into its own slot, keyed
 * by its address: the frame is a list the direct list calls, the copy to the
 * screen a list built once at boot and called by every sceGuSwapBuffers. */
/* P1 (Claude, 2026-10-29): a published frame no longer copies the lists'
 * arenas (4-5 MB a frame at the truck, ngu_expand ~13 ms on the game's
 * thread); its records point into them. Each list keeps up to three arenas
 * and records into one no published frame holds (ngu_arena_pinned): at most
 * two frames are held, the one executing and one waiting. */
#define NGU_ARENAS 3
typedef struct {
    uint32_t base;
    uint8_t *arena; uint32_t arena_cap, used;
    uint8_t *arenas[NGU_ARENAS]; uint32_t arena_caps[NGU_ARENAS]; unsigned arena_cur;
    ngu_record *rec; uint32_t cap, n;
    int overflow;
    uint32_t temporary_lo,temporary_hi;
    uint32_t payload_slot[2048]; /* record indices; reset with the recording */
    /* fmv2: the state bytes this list sets (bit masks; enable bits singly),
     * their values at its sceGuFinish, and the touched range per block. */
    uint8_t touch[sizeof(ngu_state_all)], exit_state[sizeof(ngu_state_all)];
    uint16_t touch_lo[NGU_BLKS], touch_hi[NGU_BLKS];
    int finished, has_exit;
#ifdef SHO_BENCH_REC
    uint32_t rec_tag;   /* F1 recorder: the newest frame tag noted while this recording ran */
#endif
} ngu_list;
#define NGU_LISTS 16
static ngu_list ngu_lists[NGU_LISTS]; static unsigned ngu_nlists;
static ngu_list *ngu_Lp;   /* the list the game is recording */
static ngu_list *ngu_prev_list;   /* fmv2: the list recorded before it */
#define ngu_F (*ngu_Lp)
uint64_t ngu_stats[12];   /* draws, clears, copies, block copies, overflows, frames, dropped frames, calls, unknown calls, list slots reused, P1 queued frames, P1 arena switches */
static int ngu_arena_pinned(const uint8_t *arena);
static int ngu_list_alloc(ngu_list *L, uint32_t base, int words){
    uint32_t cap = words > 0 ? (uint32_t)words / 8u + 16u : 64u;
    if (cap < 32u) cap = 32u; if (cap > 6144u) cap = 6144u;
    uint32_t arena = cap * 384u; if (arena < (32u << 10)) arena = 32u << 10; if (arena > (2u << 20)) arena = 2u << 20;
    if (L->arena) { L->arenas[L->arena_cur] = L->arena; L->arena_caps[L->arena_cur] = L->arena_cap; }
    if (L->arena && ngu_arena_pinned(L->arena)) {   /* a held frame reads it: record into another */
        unsigned k = L->arena_cur;
        for (unsigned j = 1; j < NGU_ARENAS; j++) { const unsigned c = (L->arena_cur + j) % NGU_ARENAS; if (!L->arenas[c] || !ngu_arena_pinned(L->arenas[c])) { k = c; break; } }
        if (k == L->arena_cur) return 0;
        L->arena_cur = k; L->arena = L->arenas[k]; L->arena_cap = L->arena_caps[k]; ngu_stats[11]++;
    }
    if (L->cap < cap) {
        free(L->rec); L->rec = malloc(cap * sizeof *L->rec);
        if (!L->rec) { L->cap = 0; return 0; }
        L->cap = cap;
    }
    if (L->arena_cap < arena) {
        free(L->arena); L->arena = malloc(arena);
        if (!L->arena) { L->arena_cap = 0; L->arenas[L->arena_cur] = NULL; L->arena_caps[L->arena_cur] = 0; return 0; }
        L->arena_cap = arena;
    }
    L->arenas[L->arena_cur] = L->arena; L->arena_caps[L->arena_cur] = L->arena_cap;
    L->base = base; L->n = 0; L->used = 0; L->overflow = 0;
#ifdef SHO_BENCH_REC
    L->rec_tag = 0;
#endif
    L->temporary_lo=L->temporary_hi=0;
    memset(L->payload_slot,0,sizeof L->payload_slot);
    return 1;
}
static ngu_list *ngu_list_find(uint32_t base){
    for (unsigned i = 0; i < ngu_nlists; i++) if (ngu_lists[i].base == base) return &ngu_lists[i];
    return NULL;
}
static void ngu_touch_reset(ngu_list *L){
    memset(L->touch, 0, sizeof L->touch);
    for (int b = 0; b < NGU_BLKS; b++) { L->touch_lo[b] = 0xFFFFu; L->touch_hi[b] = 0; }
    L->finished = 0; L->has_exit = 0;
}
#if SHO_FIX_TOUCH_FAST
/* always inline: b, the field's offset and n fold at every NGU_PUT */
static inline __attribute__((always_inline)) uint8_t *ngu_touch_at(ngu_list *L, int b, const void *field, unsigned n){
    const unsigned off = (unsigned)((const uint8_t *)field - (const uint8_t *)NGU_CUR[b]);
    if (off >= NGU_SIZE[b] || n > NGU_SIZE[b] - off) return NULL;
    if (off < L->touch_lo[b]) L->touch_lo[b] = (uint16_t)off;
    if (off + n > L->touch_hi[b]) L->touch_hi[b] = (uint16_t)(off + n);
    return L->touch + NGU_OFF[b] + off;
}
static inline __attribute__((always_inline)) void ngu_touch_all(int b, const void *field, unsigned n){
    ngu_list *L = ngu_Lp;
    if (!L || L->finished) return;   /* after sceGuFinish the GE never sees the words */
    uint8_t *t = ngu_touch_at(L, b, field, n);
    if (t) memset(t, 0xFF, n);
}
#else
static void ngu_touch(int b, const void *field, unsigned n, uint8_t bits){
    ngu_list *L = ngu_Lp;
    if (!L || L->finished) return;   /* after sceGuFinish the GE never sees the words */
    const unsigned off = (unsigned)((const uint8_t *)field - (const uint8_t *)NGU_CUR[b]);
    if (off >= NGU_SIZE[b] || n > NGU_SIZE[b] - off) return;
    uint8_t *t = L->touch + NGU_OFF[b] + off;
    for (unsigned i = 0; i < n; i++) t[i] |= bits;
    if (off < L->touch_lo[b]) L->touch_lo[b] = (uint16_t)off;
    if (off + n > L->touch_hi[b]) L->touch_hi[b] = (uint16_t)(off + n);
}
#endif
/* sceGuFinish (089833E4): the state the list leaves on the GE. */
static void ngu_list_close(ngu_list *L){
    if (!L || L->finished) return;
    for (int b = 0; b < NGU_BLKS; b++) memcpy(L->exit_state + NGU_OFF[b], NGU_CUR[b], NGU_SIZE[b]);
    L->has_exit = 1; L->finished = 1;
}
void ngu_finish(void){ ngu_list_close(ngu_Lp); }
/* NRW: the arena copy of each block the last ngu_emit_draw used (shared by the
 * next emit while its block is clean), and a count of list switches (ngu_mark). */
static const void *ngu_emit_last[NGU_BLKS];
static uint32_t ngu_list_epoch;
static void ngu_list_switch(uint32_t base, int words){
    ngu_list_epoch++;
    for (int b = 0; b < NGU_BLKS; b++) ngu_emit_last[b] = NULL;
    if (ngu_Lp) ngu_list_close(ngu_Lp);   /* started anew without a finish: its state so far */
    ngu_prev_list = ngu_Lp;
    ngu_list *L = ngu_list_find(base);
    if (!L) { if (ngu_nlists < NGU_LISTS) L = &ngu_lists[ngu_nlists++]; else { L = &ngu_lists[NGU_LISTS - 1]; ngu_stats[9]++; } }
    if (!ngu_list_alloc(L, base, words)) L->base = 0xFFFFFFFFu;
    ngu_touch_reset(L);
    if (ngu_prev_list == L) ngu_prev_list = NULL;
    ngu_Lp = L;
    for (int b = 0; b < NGU_BLKS; b++) ngu_frozen[b] = NULL;   /* the blocks frozen so far belong to the other list */
}
static void ngu_list_ensure(void){ if (!ngu_Lp) ngu_list_switch(0, 4096 * 8); }

/* The frame the executor takes: the direct list with its calls expanded, in
 * the order the GE runs them. One buffer: while the executor has it, frames
 * are dropped. */
#define NGU_PINS 32
typedef struct { uint8_t *arena; uint32_t arena_cap, used; ngu_record *rec; uint32_t cap, n; const uint8_t *pins[NGU_PINS]; unsigned npins; uint64_t mem_serial;
#ifdef SHO_BENCH_REC
    uint32_t tag;   /* F1 recorder: the newest tag of the lists expanded into it */
#endif
} ngu_frame;   /* P55 mem_serial: guest write serial at publish */
/* P1: three frames: the executor's (ngu_ready), one waiting for it
 * (ngu_waiting, replaced by a newer one) and the one being built. */
static ngu_frame ngu_pubs[3];
static _Atomic(ngu_frame *) ngu_ready;
static ngu_frame *ngu_waiting;
static atomic_flag ngu_pub_lock=ATOMIC_FLAG_INIT;
static void ngu_pub_take(void){ while(atomic_flag_test_and_set_explicit(&ngu_pub_lock,memory_order_acquire)){} }
static void ngu_pub_give(void){ atomic_flag_clear_explicit(&ngu_pub_lock,memory_order_release); }
static int ngu_frame_pins(const ngu_frame *f,const uint8_t *arena){
    if(f)for(unsigned i=0;i<f->npins;i++)if(f->pins[i]==arena)return 1;
    return 0;
}
static int ngu_arena_pinned(const uint8_t *arena){
    ngu_pub_take();
    const int pinned=ngu_frame_pins(atomic_load_explicit(&ngu_ready,memory_order_acquire),arena)||ngu_frame_pins(ngu_waiting,arena);
    ngu_pub_give();return pinned;
}
static _Atomic uint32_t ngu_published_serial;
uint32_t ngu_publication_serial(void){
    return atomic_load_explicit(&ngu_published_serial,memory_order_acquire);
}

static int ngu_image_reserve(uint32_t bytes);
static int ngu_capture_texture(ngu_record *record);
static const void *ngu_freeze(int b){
    ngu_list_ensure();
    if (ngu_frozen[b]) return ngu_frozen[b];
    const uint32_t n = (NGU_SIZE[b] + 15u) & ~15u;
    if (!ngu_image_reserve(n)) { ngu_F.overflow = 1; ngu_stats[4]++; return NGU_CUR[b]; }
    void *p = ngu_F.arena + ngu_F.used; ngu_F.used += n;
    memcpy(p, NGU_CUR[b], NGU_SIZE[b]); ngu_stats[3]++;
    return ngu_frozen[b] = p;
}
static void ngu_edit(int b){ ngu_frozen[b] = NULL; }
static int ngu_grab_on;   /* bug56: inside REA 088E910C (ngu_grab_scope) */
void ngu_grab_scope(int on){ ngu_grab_on = on; }
#if SHO_VRW
/* vrw51: who still draws through the old path. Each draw and clear recorded
 * here under the driver is counted by its caller in the game (the return address of the sceGu call);
 * ngu_vrw_frame_drop prints the table (VRW OLDCALLERS) and clears it. Read only. */
#include <psprecomp/cpu.h>
enum { NGU_CALLERS = 24 };
static struct { uint32_t ra; uint32_t draws, clears; } ngu_callers[NGU_CALLERS];
static uint32_t ngu_callers_other;
static void ngu_caller_count(int kind){
    if (kind != NGU_REC_DRAW && kind != NGU_REC_CLEAR) return;
    const uint32_t ra = psp_cpu.r[31];
    for (unsigned i = 0; i < NGU_CALLERS; i++) {
        if (ngu_callers[i].ra == ra || !ngu_callers[i].ra) {
            ngu_callers[i].ra = ra;
            if (kind == NGU_REC_DRAW) ngu_callers[i].draws++; else ngu_callers[i].clears++;
            return;
        }
    }
    ngu_callers_other++;
}
/* prints the old path's callers since the last print (draws/clears each), then clears them; `tag`:
 * why (every 300 frames, or a tour point: tour_diag.c) */
void ngu_vrw_callers_flush(const char *tag){
    fprintf(stderr, "VRW OLDCALLERS %s", tag ? tag : "-");
    for (unsigned i = 0; i < NGU_CALLERS && ngu_callers[i].ra; i++)
        fprintf(stderr, " %08X=%u/%u", (unsigned)ngu_callers[i].ra, (unsigned)ngu_callers[i].draws, (unsigned)ngu_callers[i].clears);
    fprintf(stderr, " other=%u\n", (unsigned)ngu_callers_other);
    memset(ngu_callers, 0, sizeof ngu_callers); ngu_callers_other = 0;
}
#endif
static ngu_record *ngu_rec_new(int kind){
#if SHO_VRW
    ngu_caller_count(kind);
#endif
    ngu_list_ensure();
    if (ngu_F.n >= ngu_F.cap) { ngu_F.overflow = 1; ngu_stats[4]++; return NULL; }
    ngu_record *r = &ngu_F.rec[ngu_F.n++];
    memset(r, 0, sizeof *r); r->kind = (uint8_t)kind;
    for (int b = 0; b < NGU_BLKS; b++) r->blk[b] = ngu_freeze(b);
    if (ngu_grab_on && (kind == NGU_REC_DRAW || kind == NGU_REC_CLEAR)) r->copy[0] = NGU_GRAB_MARK;   /* bug56: copy[] is unused by draws */
    return r;
}

/* ---- reading game memory ------------------------------------------------ */
static float ngu_rf(uint32_t a){ float v = 0; const void *p = psp_mem_ptr(a, 4); if (p) memcpy(&v, p, 4); return v; }
/* ScePspFMatrix4 at a, dropping column w (libgu's 4x3 upload). */
#if SHO_FIX_LOAD1
/* One mapping per object. A span the memory map cannot give whole (the end of
 * a region) reads float by float, each unmapped float 0, as before. */
static void ngu_load43(uint32_t a, ngu_m43 *m){
    const uint8_t *s = psp_mem_ptr(a, 15u * sizeof(float));   /* the last column is not read */
    if (s) { for (int r = 0; r < 4; r++) memcpy(m->r[r], s + 16 * r, sizeof m->r[r]); return; }
    for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m->r[r][c] = ngu_rf(a + 16u * r + 4u * c);
}
static void ngu_load44(uint32_t a, ngu_m44 *m){
    const void *s = psp_mem_ptr(a, sizeof m->r);
    if (s) { memcpy(m->r, s, sizeof m->r); return; }
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m->r[r][c] = ngu_rf(a + 16u * r + 4u * c);
}
static void ngu_v3(uint32_t a, float *v){
    const void *s = psp_mem_ptr(a, 3u * sizeof(float));
    if (s) { memcpy(v, s, 3u * sizeof(float)); return; }
    for (int c = 0; c < 3; c++) v[c] = ngu_rf(a + 4u * c);
}
#else
static void ngu_load43(uint32_t a, ngu_m43 *m){ for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m->r[r][c] = ngu_rf(a + 16u * r + 4u * c); }
static void ngu_load44(uint32_t a, ngu_m44 *m){ for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m->r[r][c] = ngu_rf(a + 16u * r + 4u * c); }
static void ngu_v3(uint32_t a, float *v){ for (int c = 0; c < 3; c++) v[c] = ngu_rf(a + 4u * c); }
#endif

/* ---- libgu ---------------------------------------------------------------- */
#define G_ORIGIN 0x08D8B580u   /* the camera origin the camera-relative upload subtracts */

void ngu_set_enable(int bit, int on){
    const uint32_t v = on ? ngu_R.enable | 1u << bit : ngu_R.enable & ~(1u << bit);
    if (v != ngu_R.enable) { ngu_edit(NGU_BLK_RASTER); ngu_R.enable = v; }
#if SHO_FIX_TOUCH_FAST
    ngu_list *L = ngu_Lp;
    if (L && !L->finished) {
        uint8_t *t = ngu_touch_at(L, NGU_BLK_RASTER, (const uint8_t *)&ngu_R.enable + (bit >> 3), 1);
        if (t) *t |= (uint8_t)(1u << (bit & 7));   /* this bit only */
    }
#else
    ngu_touch(NGU_BLK_RASTER, (const uint8_t *)&ngu_R.enable + (bit >> 3), 1, (uint8_t)(1u << (bit & 7)));   /* this bit only */
#endif
}
#if SHO_FIX_MATERIAL_PUT&&SHO_FIX_TOUCH_FAST
/* Several ngu_set_enable of constant bits as one write: on and off are disjoint. */
static inline __attribute__((always_inline)) void ngu_set_enables(uint32_t on, uint32_t off){
    const uint32_t v = (ngu_R.enable | on) & ~off, bits = on | off;
    if (v != ngu_R.enable) { ngu_edit(NGU_BLK_RASTER); ngu_R.enable = v; }
    ngu_list *L = ngu_Lp;
    if (!L || L->finished) return;
    for (unsigned k = 0; k < 4; k++) if (bits >> (8u * k) & 0xFFu) {
        uint8_t *t = ngu_touch_at(L, NGU_BLK_RASTER, (const uint8_t *)&ngu_R.enable + k, 1);
        if (t) *t |= (uint8_t)(bits >> (8u * k));
    }
}
#endif
/* sceGuSetMatrix (0898A99C, 0898AABC, 0898B1D8) and the game's camera-relative
 * variant (0898A3F4: translation minus the camera origin). */
void ngu_set_matrix(int type, uint32_t m, int relative){
    ngu_m43 a; ngu_m44 p;
    switch (type) {
    case 0: ngu_load44(m, &p); NGU_PUTN(NGU_BLK_VIEW, &ngu_V.proj, &p, sizeof p); break;
    case 1: ngu_load43(m, &a); if (relative) { float o[3]; ngu_v3(G_ORIGIN, o); for (int c = 0; c < 3; c++) a.r[3][c] -= o[c]; } NGU_PUTN(NGU_BLK_VIEW, &ngu_V.view, &a, sizeof a); break;
    case 2: ngu_load43(m, &a); if (relative) { float o[3]; ngu_v3(G_ORIGIN, o); for (int c = 0; c < 3; c++) a.r[3][c] -= o[c]; } NGU_PUTN(NGU_BLK_XFORM, &ngu_X.world, &a, sizeof a); break;
    case 3: ngu_load43(m, &a); NGU_PUTN(NGU_BLK_VIEW, &ngu_V.texmtx, &a, sizeof a); break;
    }
}
/* REA 0898A2EC / 0898A3F4. Only this boundary resolves game addresses;
 * the transform itself takes ordinary immutable float arrays. The absolute
 * writer's type=0 is a no-op. The relative writer can update the first
 * twelve projection components; its original leaves the last four alone. */
void ngu_native_matrix43(int type, uint32_t matrix, int camera_relative){
    if (!camera_relative && type==0) return;
    if (type<0 || type>3) {
        fprintf(stderr,"FATAL native affine matrix kind=%d\n",type);abort();
    }
    /* The discarded fourth column must not extend the final memory read. */
    const void *input=psp_mem_ptr(matrix,15*sizeof(float));
    const void *camera=camera_relative?psp_mem_ptr(G_ORIGIN,3*sizeof(float)):NULL;
    if (!input || (camera_relative && !camera)) {
        fprintf(stderr,"FATAL native affine matrix unmapped input\n");abort();
    }
    float source[16]={0},origin[3],value[12];
    memcpy(source,input,15*sizeof(float));
    if (camera_relative) memcpy(origin,camera,sizeof origin);
    sho_render_matrix_affine(value,source,camera_relative?origin:NULL);
    if (type==2) NGU_PUTN(NGU_BLK_XFORM,&ngu_X.world,value,sizeof value);
    else if (type==0) NGU_PUTN(NGU_BLK_VIEW,&ngu_V.proj,value,sizeof value);
    else if (type==1) NGU_PUTN(NGU_BLK_VIEW,&ngu_V.view,value,sizeof value);
    else NGU_PUTN(NGU_BLK_VIEW,&ngu_V.texmtx,value,sizeof value);
}
void ngu_bone_matrix(int i, uint32_t m){
    if (i < 0 || i > 7) return;
    ngu_m43 a; ngu_load43(m, &a);
    NGU_PUTN(NGU_BLK_XFORM, &ngu_X.bone[i], &a, sizeof a); NGU_PUT(NGU_BLK_XFORM, ngu_X.vtype_bones, ngu_X.vtype_bones | 1u << i);
}
void ngu_viewport(int cx, int cy, int w, int h){
    NGU_PUT(NGU_BLK_VIEW, ngu_V.vp_scale[0], (float)(w >> 1)); NGU_PUT(NGU_BLK_VIEW, ngu_V.vp_scale[1], (float)(-h >> 1));
    NGU_PUT(NGU_BLK_VIEW, ngu_V.vp_centre[0], (float)cx); NGU_PUT(NGU_BLK_VIEW, ngu_V.vp_centre[1], (float)cy);
}
void ngu_offset(int x, int y){ NGU_PUT(NGU_BLK_VIEW, ngu_V.off[0], (float)x); NGU_PUT(NGU_BLK_VIEW, ngu_V.off[1], (float)y); }
/* The scissor: sceGuScissor stores a rectangle that is in force only while
 * GU_SCISSOR_TEST is on; off, the region is the whole draw buffer. */
static int ngu_scissor_on, ngu_scissor_rect[4];
static void ngu_scissor_apply(const int *r){ NGU_PUTN(NGU_BLK_VIEW, ngu_V.scissor, r, sizeof ngu_V.scissor); }
void ngu_scissor_set(int x, int y, int w, int h){ const int r[4] = { x, y, x + w - 1, y + h - 1 }; ngu_scissor_apply(r); }   /* 08981F28 */
void ngu_scissor(int x, int y, int w, int h){                                                                              /* 08981E9C */
    ngu_scissor_rect[0] = x; ngu_scissor_rect[1] = y; ngu_scissor_rect[2] = x + w - 1; ngu_scissor_rect[3] = y + h - 1;
    if (ngu_scissor_on) ngu_scissor_apply(ngu_scissor_rect);
}
void ngu_scissor_enable(int on){                                                                                           /* 08982014 */
    ngu_scissor_on = on;
    if (on) { ngu_scissor_apply(ngu_scissor_rect); return; }
    const uint32_t *wh = (const uint32_t *)psp_mem_ptr(0x08D8BA8Cu, 8);   /* libgu's draw buffer size */
    const int r[4] = { 0, 0, wh ? (int)wh[0] - 1 : 479, wh ? (int)wh[1] - 1 : 271 };
    ngu_scissor_apply(r);
}
void ngu_depth_range(int near_, int far_){
    NGU_PUT(NGU_BLK_VIEW, ngu_V.depth_range[0], (float)near_); NGU_PUT(NGU_BLK_VIEW, ngu_V.depth_range[1], (float)far_);
    NGU_PUT(NGU_BLK_VIEW, ngu_V.min_z, (float)(near_ < far_ ? near_ : far_)); NGU_PUT(NGU_BLK_VIEW, ngu_V.max_z, (float)(near_ < far_ ? far_ : near_));
}
/* Targets. */
/* P5: the VRAM address the game draws into now (as ngx_vram). */
uint32_t ngu_draw_target(void){ const uint32_t a = ngu_R.fbp & 0x0FFFFFFFu; return a < 0x00200000u || (a & 0x0F000000u) == 0x04000000u ? 0x04000000u | (a & 0x001FFFFFu) : a; }
void ngu_draw_buffer(int psm, uint32_t fbp, uint32_t fbw){ NGU_PUT(NGU_BLK_RASTER, ngu_R.psm, psm); NGU_PUT(NGU_BLK_RASTER, ngu_R.fbp, fbp); NGU_PUT(NGU_BLK_RASTER, ngu_R.fbw, fbw); }
void ngu_depth_buffer(uint32_t zbp, uint32_t zbw){ NGU_PUT(NGU_BLK_RASTER, ngu_R.zbp, zbp); NGU_PUT(NGU_BLK_RASTER, ngu_R.zbw, zbw); }
/* Fragment state. */
void ngu_blend_func(int op, int src, int dst){ NGU_PUT(NGU_BLK_RASTER, ngu_R.blend_op, op); NGU_PUT(NGU_BLK_RASTER, ngu_R.blend_src, src); NGU_PUT(NGU_BLK_RASTER, ngu_R.blend_dst, dst); }
void ngu_blend_fix(int dst, uint32_t c){ if (dst) NGU_PUT(NGU_BLK_RASTER, ngu_R.blend_fix_dst, c & 0xFFFFFFu); else NGU_PUT(NGU_BLK_RASTER, ngu_R.blend_fix_src, c & 0xFFFFFFu); }
void ngu_alpha_func(int f, int ref, int mask){ NGU_PUT(NGU_BLK_RASTER, ngu_R.alpha_func, f); NGU_PUT(NGU_BLK_RASTER, ngu_R.alpha_ref, ref & 0xFF); NGU_PUT(NGU_BLK_RASTER, ngu_R.alpha_mask, mask & 0xFF); }
void ngu_depth_func(int f){ NGU_PUT(NGU_BLK_RASTER, ngu_R.depth_func, f); }
void ngu_depth_mask(int off){ NGU_PUT(NGU_BLK_RASTER, ngu_R.depth_write, !off); }
void ngu_stencil_func(int f, int ref, int mask){ NGU_PUT(NGU_BLK_RASTER, ngu_R.stencil_func, f); NGU_PUT(NGU_BLK_RASTER, ngu_R.stencil_ref, ref & 0xFF); NGU_PUT(NGU_BLK_RASTER, ngu_R.stencil_mask, mask & 0xFF); }
void ngu_stencil_op(int fail, int zfail, int zpass){ NGU_PUT(NGU_BLK_RASTER, ngu_R.stencil_fail, fail); NGU_PUT(NGU_BLK_RASTER, ngu_R.stencil_zfail, zfail); NGU_PUT(NGU_BLK_RASTER, ngu_R.stencil_zpass, zpass); }
void ngu_pixel_mask(uint32_t m){ NGU_PUT(NGU_BLK_RASTER, ngu_R.pixel_mask, m); }
void ngu_front_face(int f){ NGU_PUT(NGU_BLK_RASTER, ngu_R.front_face, f); }
void ngu_shade_model(int m){ NGU_PUT(NGU_BLK_RASTER, ngu_R.shade_model, m); }
void ngu_fog(float near_, float far_, uint32_t colour){
    NGU_PUT(NGU_BLK_RASTER, ngu_R.fog_color, colour & 0xFFFFFFu); NGU_PUT(NGU_BLK_RASTER, ngu_R.fog_far, far_);
    NGU_PUT(NGU_BLK_RASTER, ngu_R.fog_dist, far_ - near_ > 0.0f ? 1.0f / (far_ - near_) : 0.0f);
}
void ngu_color_func(int f, uint32_t ref, uint32_t mask){ NGU_PUT(NGU_BLK_RASTER, ngu_R.color_func, f); NGU_PUT(NGU_BLK_RASTER, ngu_R.color_ref, ref & 0xFFFFFFu); NGU_PUT(NGU_BLK_RASTER, ngu_R.color_mask, mask & 0xFFFFFFu); }
void ngu_logic_op(int op){ NGU_PUT(NGU_BLK_RASTER, ngu_R.logic_op, op); }
/* Lights and materials. */
void ngu_light(int l, int type, int comps, uint32_t pos){
    if (l < 0 || l > 3) return;
    float p[3]; ngu_v3(pos, p);
    NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].type, type); NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].comps, comps == 8 ? 2 : comps == 6 ? 1 : 0);
    NGU_PUTN(NGU_BLK_LIGHT, ngu_L.light[l].pos, p, sizeof p);
}
void ngu_light_att(int l, float a0, float a1, float a2){ if (l < 0 || l > 3) return; NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].atten[0], a0); NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].atten[1], a1); NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].atten[2], a2); }
void ngu_light_spot(int l, float exp_, float cutoff, uint32_t dir){
    if (l < 0 || l > 3) return;
    float d[3]; ngu_v3(dir, d);
    NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].spot_exp, exp_); NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].spot_cutoff, cutoff); NGU_PUTN(NGU_BLK_LIGHT, ngu_L.light[l].dir, d, sizeof d);
}
void ngu_light_color(int l, int which, uint32_t c){   /* 0 ambient, 1 diffuse, 2 specular */
    if (l < 0 || l > 3) return;
    c &= 0xFFFFFFu;
    if (which == 0) NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].ambient, c); else if (which == 1) NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].diffuse, c); else NGU_PUT(NGU_BLK_LIGHT, ngu_L.light[l].specular, c);
}
void ngu_light_mode(int m){ NGU_PUT(NGU_BLK_LIGHT, ngu_L.light_mode, m & 1); }
void ngu_ambient(uint32_t abgr, int part){   /* part 1 colour, 2 alpha, 3 both */
    uint32_t v = ngu_L.light_ambient;
    if (part & 1) v = (v & 0xFF000000u) | (abgr & 0xFFFFFFu);
    if (part & 2) v = (v & 0xFFFFFFu) | ((abgr & 0xFFu) << 24);
    NGU_PUT(NGU_BLK_LIGHT, ngu_L.light_ambient, v);
}
void ngu_material(int which, uint32_t c){   /* 0 emissive, 1 ambient, 2 diffuse, 3 specular, 4 ambient alpha */
    switch (which) {
    case 0: NGU_PUT(NGU_BLK_LIGHT, ngu_L.emissive, c & 0xFFFFFFu); break;
    case 1: NGU_PUT(NGU_BLK_LIGHT, ngu_L.ambient, (ngu_L.ambient & 0xFF000000u) | (c & 0xFFFFFFu)); break;
    case 2: NGU_PUT(NGU_BLK_LIGHT, ngu_L.diffuse, c & 0xFFFFFFu); break;
    case 3: NGU_PUT(NGU_BLK_LIGHT, ngu_L.specular, c & 0xFFFFFFu); break;
    case 4: NGU_PUT(NGU_BLK_LIGHT, ngu_L.ambient, (ngu_L.ambient & 0xFFFFFFu) | ((c & 0xFFu) << 24)); break;
    }
}
void ngu_color_material(uint32_t m){ NGU_PUT(NGU_BLK_LIGHT, ngu_L.update, m & 7u); }
void ngu_specular(float p){ NGU_PUT(NGU_BLK_LIGHT, ngu_L.spec_pow, p); }
/* Textures. */
void ngu_tex_mode(int psm, int maxmips, int multiclut, int swizzle){ NGU_PUT(NGU_BLK_TEX, ngu_T.format, psm & 0xF); NGU_PUT(NGU_BLK_TEX, ngu_T.levels, maxmips & 7); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_multi, multiclut & 1); NGU_PUT(NGU_BLK_TEX, ngu_T.swizzle, swizzle & 1); }
static int ngu_log2i(uint32_t v){ int n = 0; while (v > 1u) { v >>= 1; n++; } return n; }
void ngu_tex_image(int level, int w, int h, uint32_t tbw, uint32_t tbp){
    if (level < 0 || level > 7) return;
    NGU_PUT(NGU_BLK_TEX, ngu_T.addr[level], tbp & 0x0FFFFFFFu); NGU_PUT(NGU_BLK_TEX, ngu_T.bw[level], tbw);
    NGU_PUT(NGU_BLK_TEX, ngu_T.w[level], ngu_log2i((uint32_t)w)); NGU_PUT(NGU_BLK_TEX, ngu_T.h[level], ngu_log2i((uint32_t)h));
}
void ngu_tex_func(int tfx, int tcc){ NGU_PUT(NGU_BLK_TEX, ngu_T.func, tfx & 7); NGU_PUT(NGU_BLK_TEX, ngu_T.alpha, tcc & 1); }
void ngu_tex_double(int on){ NGU_PUT(NGU_BLK_TEX, ngu_T.dbl, on & 1); }
void ngu_tex_env_color(uint32_t c){ NGU_PUT(NGU_BLK_TEX, ngu_T.env, c & 0xFFFFFFu); }
void ngu_tex_filter(int min, int mag){ NGU_PUT(NGU_BLK_TEX, ngu_T.min_filter, min); NGU_PUT(NGU_BLK_TEX, ngu_T.mag_filter, mag); }
void ngu_tex_wrap(int u, int v){ NGU_PUT(NGU_BLK_TEX, ngu_T.wrap_u, u); NGU_PUT(NGU_BLK_TEX, ngu_T.wrap_v, v); }
void ngu_tex_level_mode(int mode, float bias){ NGU_PUT(NGU_BLK_TEX, ngu_T.lod_mode, mode & 3); NGU_PUT(NGU_BLK_TEX, ngu_T.lod_bias, bias); }
void ngu_tex_scale(float u, float v){ NGU_PUT(NGU_BLK_TEX, ngu_T.uv_scale[0], u); NGU_PUT(NGU_BLK_TEX, ngu_T.uv_scale[1], v); }
void ngu_tex_offset(float u, float v){ NGU_PUT(NGU_BLK_TEX, ngu_T.uv_off[0], u); NGU_PUT(NGU_BLK_TEX, ngu_T.uv_off[1], v); }
void ngu_tex_map_mode(int mode, int a, int b){ NGU_PUT(NGU_BLK_TEX, ngu_T.map_mode, mode & 3); NGU_PUT(NGU_BLK_TEX, ngu_T.shade_ls[0], a & 3); NGU_PUT(NGU_BLK_TEX, ngu_T.shade_ls[1], b & 3); }
void ngu_tex_proj_map_mode(int mode){ NGU_PUT(NGU_BLK_TEX, ngu_T.proj_mode, mode & 3); }
void ngu_clut_mode(int fmt, int shift, int mask, int start){ NGU_PUT(NGU_BLK_TEX, ngu_T.clut_format, fmt & 3); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_shift, shift & 0x1F); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_mask, mask & 0xFF); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_start, start & 0x1F); }
void ngu_clut_load(int blocks, uint32_t addr){ NGU_PUT(NGU_BLK_TEX, ngu_T.clut_blocks, blocks); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_addr, addr & 0x0FFFFFFFu); }
/* Texture GE words a native emitter wrote itself (rw189's N1 sampler and
 * raster blocks): the same texture state the libgu calls would have set. */
void ngu_tex_words(const uint32_t *w, unsigned n){
    for (unsigned i = 0; i < n; i++) {
        const uint32_t c = w[i] >> 24, p = w[i] & 0xFFFFFFu;
        if (c >= 0xA0 && c <= 0xA7) NGU_PUT(NGU_BLK_TEX, ngu_T.addr[c - 0xA0], (ngu_T.addr[c - 0xA0] & 0x0F000000u) | p);
        else if (c >= 0xA8 && c <= 0xAF) { NGU_PUT(NGU_BLK_TEX, ngu_T.addr[c - 0xA8], (ngu_T.addr[c - 0xA8] & 0xFFFFFFu) | (p >> 16 & 0xFu) << 24); NGU_PUT(NGU_BLK_TEX, ngu_T.bw[c - 0xA8], p & 0xFFFFu); }
        else if (c >= 0xB8 && c <= 0xBF) { NGU_PUT(NGU_BLK_TEX, ngu_T.w[c - 0xB8], (int)(p & 0xF)); NGU_PUT(NGU_BLK_TEX, ngu_T.h[c - 0xB8], (int)(p >> 8 & 0xF)); }
        else switch (c) {
        case 0xB0: NGU_PUT(NGU_BLK_TEX, ngu_T.clut_addr, (ngu_T.clut_addr & 0x0F000000u) | p); break;
        case 0xB1: NGU_PUT(NGU_BLK_TEX, ngu_T.clut_addr, (ngu_T.clut_addr & 0xFFFFFFu) | (p >> 16 & 0xFu) << 24); break;
        case 0xC4: NGU_PUT(NGU_BLK_TEX, ngu_T.clut_blocks, (int)p); break;
        case 0xC2: NGU_PUT(NGU_BLK_TEX, ngu_T.swizzle, (int)(p & 1)); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_multi, (int)(p >> 8 & 1)); NGU_PUT(NGU_BLK_TEX, ngu_T.levels, (int)(p >> 16 & 7)); break;
        case 0xC3: NGU_PUT(NGU_BLK_TEX, ngu_T.format, (int)(p & 0xF)); break;
        case 0xC6: NGU_PUT(NGU_BLK_TEX, ngu_T.min_filter, (int)(p & 7)); NGU_PUT(NGU_BLK_TEX, ngu_T.mag_filter, (int)(p >> 8 & 7)); break;
        case 0xC7: NGU_PUT(NGU_BLK_TEX, ngu_T.wrap_u, (int)(p & 1)); NGU_PUT(NGU_BLK_TEX, ngu_T.wrap_v, (int)(p >> 8 & 1)); break;
        }
    }
}
/* fix mask: rw189's N1 sampler and raster (n1_words.h fields), what
 * ngu_tex_words makes of their GE words; rw189.c's SHO_FIX_N1_DIRECT chooses.
 * A level of zero width or height keeps its old log2 sizes: the guest's size
 * word for it says nothing (n1_raster_regular), its address and width still go. */
#include "n1_words.h"
void ngu_tex_sampler(const n1_sampler_state *s){
    NGU_PUT(NGU_BLK_TEX, ngu_T.wrap_u, (int)(s->wrap_u & 1u)); NGU_PUT(NGU_BLK_TEX, ngu_T.wrap_v, (int)(s->wrap_v & 1u));
    if (s->filter >> 24) return;   /* m=0: the guest's min wraps over the command byte: no filter word */
    NGU_PUT(NGU_BLK_TEX, ngu_T.min_filter, (int)(s->filter & 7u)); NGU_PUT(NGU_BLK_TEX, ngu_T.mag_filter, (int)(s->filter >> 8 & 7u));
}
void ngu_tex_raster(const n1_raster_state *s){
    const unsigned n = s->levels;
    for (unsigned l = 0; l < n; l++) {
        const uint32_t size = s->size[l], sw = size & 0x3FFu, sh = size >> 10 & 0x3FFu;
        NGU_PUT(NGU_BLK_TEX, ngu_T.addr[l], s->tbp[l] & 0x0FFFFFFFu); NGU_PUT(NGU_BLK_TEX, ngu_T.bw[l], size >> 20 & 0x3FFu);
        if (sw && sh) { NGU_PUT(NGU_BLK_TEX, ngu_T.w[l], 31 - __builtin_clz(sw)); NGU_PUT(NGU_BLK_TEX, ngu_T.h[l], 31 - __builtin_clz(sh)); }
    }
    if (s->clut_on) { NGU_PUT(NGU_BLK_TEX, ngu_T.clut_addr, s->clut_addr & 0x0FFFFFFFu); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_blocks, (int)s->clut_blocks); }
    NGU_PUT(NGU_BLK_TEX, ngu_T.swizzle, (int)(s->swizzle & 1u)); NGU_PUT(NGU_BLK_TEX, ngu_T.clut_multi, 0); NGU_PUT(NGU_BLK_TEX, ngu_T.levels, (int)(n - 1u));
    NGU_PUT(NGU_BLK_TEX, ngu_T.format, (int)(s->format & 0xFu));
}

/* sceGuGetMemory allocates inside this guest command list. Retain its
 * extent so all temporary inputs, including 3D clipping/fan vertices,
 * are owned before the producer reuses the list. Static meshes stay cached. */
void ngu_temporary_memory(uint32_t address,uint32_t bytes){
    ngu_list_ensure();address&=0x0FFFFFFFu;
    if(!address||!bytes||bytes>0x02000000u||(uint64_t)address+bytes>UINT32_MAX)return;
    uint32_t end=address+bytes;
    if(!ngu_F.temporary_hi||address<ngu_F.temporary_lo)ngu_F.temporary_lo=address;
    if(end>ngu_F.temporary_hi)ngu_F.temporary_hi=end;
}
/* P3 (Claude, 2026-10-29): FN82 at the truck (Codex p2cpu): ngu_draw_array
 * 27.5 ms of an 85 ms game iteration, 241 calls, the texture capture 1.6 ms
 * of it; the rest copied every vertex stream into the list every frame
 * (~2.6 MB). A stream whose guest bytes were not written since (write
 * generation) is the same stream: records share one immutable cached copy.
 * A stream is cached at its second sighting with an unchanged generation, so
 * streams rewritten every frame (skinning, particles) keep the list copy and
 * never churn the cache. A writer that bypasses the generation is caught by
 * comparison (the first two hits of every copy, every 32nd hit after); its
 * address keeps the list copy from then on. A replaced copy waits in the
 * grave until no record points at it (as P2's pixels). */
#define NGU_VCACHE 2048u                 /* 4-way sets */
#define NGU_VCACHE_BYTES (6u<<20)
#define NGU_VCACHE_UNTRUSTED 64u
typedef struct { uint32_t vaddr,bytes,hits; uint64_t gen,used,version; uint8_t *data; } ngu_vcached;
static ngu_vcached ngu_vcache[NGU_VCACHE];
static uint32_t ngu_vcache_bytes,ngu_vcache_tick,ngu_vuntrusted[NGU_VCACHE_UNTRUSTED];static unsigned ngu_nvuntrusted;
static uint64_t ngu_vcache_clock,ngu_vcache_version;
uint64_t ngu_vcache_stats[5];   /* hits, KB not copied, promotions, mismatches, evictions */
/* NRW: one version namespace for every shared vertex payload, cached here or
 * owned by a native emitter (nrw.h R5). */
uint64_t ngu_version_next(void){ return ++ngu_vcache_version; }
static void ngu_grave_bury(void *p);
static void ngu_vcache_drop(ngu_vcached *e){
    if(!e->data)return;
    ngu_grave_bury(e->data);ngu_vcache_bytes-=e->bytes;e->data=NULL;
}
static int ngu_vcache_untrusted(uint32_t vaddr){
    for(unsigned i=0;i<ngu_nvuntrusted;i++)if(ngu_vuntrusted[i]==vaddr)return 1;
    return 0;
}
/* Fable N4 (2026-11-02): a cached copy verified at generation G differs
 * from the live bytes, if at all, only in granules stamped after G. When a
 * stream's generation moves (fights: heap neighbours of monster and world
 * meshes are written, the head or tail granule takes the stamp), the copy was
 * dropped, the stream copied into the list until it was promoted again, then
 * compared whole twice (F000000B). Now only the newer granules are compared:
 * equal, the copy stays with its version and the new generation; different,
 * it goes as before. */
#define NGU_SPANS 4u
static int ngu_spans_same(const uint8_t *copy, const uint8_t *live, const uint32_t (*spans)[2], unsigned count){
    for (unsigned i = 0; i < count; i++) if (!ngu_same(copy + spans[i][0], live + spans[i][0], spans[i][1] - spans[i][0])) return 0;
    return 1;
}
uint64_t ngu_vcache_kept;   /* N4: new generation, the newer granules unchanged: copy kept */
/* The shared copy of the vb bytes at vaddr (now vp) and its *version, or NULL: copy them into the list. */
static const void *ngu_vcache_get(uint32_t vaddr,uint32_t vb,const void *vp,uint64_t *version){
    ngu_phase(0xF0000027u);   /* P68: lookup, compare, promotion */
    ngu_vcached *set=&ngu_vcache[(((vaddr>>4)^(vb*2654435761u))&(NGU_VCACHE/4u-1u))*4u],*e=NULL,*victim=set;
    for(unsigned k=0;k<4;k++){
        if(set[k].vaddr==vaddr&&set[k].bytes==vb){e=&set[k];break;}
        if(set[k].used<victim->used)victim=&set[k];
    }
    ngu_phase(0xF0000026u);   /* P68: generation */
    uint32_t spans[NGU_SPANS][2];unsigned nspans=0;
    const uint64_t gen=e&&e->data?psp_mem_range_generation_since(vaddr,vb,e->gen,spans,NGU_SPANS,&nspans):psp_mem_range_generation(vaddr,vb);
    ngu_phase(0xF0000027u);
    if(!e){   /* first sighting */
        ngu_vcache_drop(victim);
        *victim=(ngu_vcached){.vaddr=vaddr,.bytes=vb,.gen=gen,.used=++ngu_vcache_clock};
        return NULL;
    }
    e->used=++ngu_vcache_clock;
    if(e->gen!=gen){
        if(e->data&&nspans){
            ngu_phase(0xF000000Bu);   /* the byte check, newer granules only */
            if(ngu_spans_same(e->data,vp,spans,nspans)){e->gen=gen;ngu_vcache_kept++;*version=e->version;return e->data;}
        }
        ngu_vcache_drop(e);e->gen=gen;e->hits=0;return NULL;
    }
    if(!e->data){   /* second sighting, unchanged: cache it */
        if(vb>NGU_VCACHE_BYTES/8u||ngu_vcache_untrusted(vaddr))return NULL;
        while(ngu_vcache_bytes+vb>NGU_VCACHE_BYTES){
            ngu_vcached *oldest=NULL;
            for(unsigned i=0;i<NGU_VCACHE;i++)if(ngu_vcache[i].data&&(!oldest||ngu_vcache[i].used<oldest->used))oldest=&ngu_vcache[i];
            if(!oldest)return NULL;
            ngu_vcache_drop(oldest);ngu_vcache_stats[4]++;
        }
        ngu_phase(0xF000000Au);   /* Fable N3 (diagnostic): promotion: malloc + copy */
        if(!(e->data=malloc(vb)))return NULL;
        memcpy(e->data,vp,vb);ngu_vcache_bytes+=vb;e->hits=0;ngu_vcache_stats[2]++;
        *version=e->version=ngu_version_next();
        return e->data;
    }
#if SHO_FIX_VCHECK256
#define NGU_VCHECK_MASK 255u
#else
#define NGU_VCHECK_MASK 31u
#endif
    if(e->hits<2||!((ngu_vcache_tick+1u)&NGU_VCHECK_MASK))ngu_phase(0xF000000Bu);   /* Fable N3 (diagnostic): the byte check */
    if((e->hits<2||!(++ngu_vcache_tick&NGU_VCHECK_MASK))&&!ngu_same(e->data,vp,vb)){
        ngu_vcache_stats[3]++;ngu_vcache_drop(e);
        if(ngu_nvuntrusted<NGU_VCACHE_UNTRUSTED)ngu_vuntrusted[ngu_nvuntrusted++]=vaddr;
        fprintf(stderr,"NGU VCACHE mismatch addr=%08X bytes=%u: list copy from now on\n",(unsigned)vaddr,(unsigned)vb);
        return NULL;
    }
    e->hits++;ngu_vcache_stats[0]++;ngu_vcache_stats[1]+=vb>>10;
    *version=e->version;
    return e->data;
}
/* NRW: the entry ngu_vcache_get would look at, without touching it. */
const void *ngu_vcache_peek(uint32_t vaddr,uint32_t vb,uint64_t *version){
    vaddr&=0x0FFFFFFFu;
    const ngu_vcached *set=&ngu_vcache[(((vaddr>>4)^(vb*2654435761u))&(NGU_VCACHE/4u-1u))*4u];
    for(unsigned k=0;k<4;k++)if(set[k].vaddr==vaddr&&set[k].bytes==vb&&set[k].data){if(version)*version=set[k].version;return set[k].data;}
    if(version)*version=0;
    return NULL;
}
/* Draws. */
/* P63 (Claude, 2026-10-31): the profiler (profiler.c) samples sho_prof_fn, the
 * guest function the generated code last published; native code publishes
 * nothing, so its time went to whatever guest function came before it (the
 * truck's 9.7% "088DE724" was native work). Native phases publish a tag
 * 0xF00000xx while they run and restore the caller's value. */
extern volatile uint32_t sho_prof_fn;
/* P67 (Claude, 2026-10-31): the tags also time. P62-P66 showed the sampled
 * shares do not turn into frame time; every tag change now adds the wall
 * microseconds since the last change to the bucket of the tag that was
 * current (bucket = low byte of an F00000xx tag, 0 for guest code and its
 * waits). PERF NGU_PHASE prints ms a frame every 100 published frames. */
uint64_t sho_pool_us(void);
static uint64_t ngu_phase_us[256], ngu_phase_t0, ngu_phase_calls;
/* fab25t: per guest thread. One global let a thread restore another's bucket
 * (a wrapper's saved value from a different thread), and endless thread loops
 * took the main thread's work (fab23t 0xEB, fab24t 0x61). */
static _Thread_local unsigned ngu_phase_cur, ngu_subtree;
/* P77: the clock reads cost a syscall each, ~5400 a frame with the subtree
 * timers; they run only in timer builds (SHO_SUBTREE_TIMER=1 -> SHO_NGU_TIMERS). */
#ifndef SHO_NGU_TIMERS
void ngu_phase(uint32_t tag){ sho_prof_fn = tag; }
unsigned ngu_subtree_swap(unsigned bucket){ (void)bucket; return 0; }
void psp_dispatch(uint32_t target);
void ngu_target_dispatch(uint32_t target){ psp_dispatch(target); }
#else
void ngu_phase(uint32_t tag){
    const uint64_t now = sho_pool_us();
    if (ngu_phase_t0) ngu_phase_us[ngu_phase_cur] += now - ngu_phase_t0;
    ngu_phase_t0 = now; ngu_phase_cur = (tag >> 28) == 0xFu ? (tag & 0xFFu) : ngu_subtree; ngu_phase_calls++;
    sho_prof_fn = tag;
}
/* P68: guest subtrees (prepare_subtree_timer.py). Guest code inside a timed
 * subtree counts to its bucket (exclusive of nested timed subtrees and native
 * phases); returns the enclosing subtree for the wrapper to restore. */
unsigned ngu_subtree_swap(unsigned bucket){
    const unsigned old = ngu_subtree;
    const uint64_t now = sho_pool_us();
    if (ngu_phase_t0) ngu_phase_us[ngu_phase_cur] += now - ngu_phase_t0;
    ngu_phase_t0 = now; ngu_subtree = bucket; ngu_phase_cur = (sho_prof_fn >> 28) == 0xFu ? (sho_prof_fn & 0xFFu) : bucket; ngu_phase_calls++;
    return old;
}
/* P74: indirect calls (message listeners, frame attachment callbacks) get a
 * bucket per target address, 0x80-0xBE in order of first call (0xBF = the rest). */
static uint32_t ngu_target_addr[63];
void psp_dispatch(uint32_t target);
void ngu_target_dispatch(uint32_t target){
    unsigned i = 0;
    while (i < 63 && ngu_target_addr[i] && ngu_target_addr[i] != target) i++;
    if (i < 63 && !ngu_target_addr[i]) ngu_target_addr[i] = target;
    const unsigned s = ngu_subtree_swap(0x80u + i);
    psp_dispatch(target);
    ngu_subtree_swap(s);
}
#endif
static uint64_t ngu_published_frames;
uint64_t sho_ab69_frame(void){ return ngu_published_frames; }   /* P69: the A/B clock */
static void ngu_phase_report(void){
    static unsigned frames;
    ngu_published_frames++;
#ifndef SHO_NGU_TIMERS
    (void)frames; return;
#else
    /* fab23t: which buckets grow in the spikes. Per published frame, the
     * bucket deltas go to a slow (>= 60 ms) or a fast (< 45 ms) sum; every
     * 100 frames PERF NGU_SLOW prints both means where they differ. */
    static uint64_t prev[256], slow[256], fast[256];
    static unsigned nslow, nfast, phys_prev, phys_slow, phys_fast;
    extern unsigned sho_phys_root_calls;
    {
        uint64_t total = 0;
        for (unsigned i = 0; i < 256; i++) total += ngu_phase_us[i] - prev[i];
        uint64_t *acc = total >= 60000u ? slow : total < 45000u ? fast : NULL;   /* timer builds add ~13 ms */
        const unsigned pc = sho_phys_root_calls - phys_prev; phys_prev = sho_phys_root_calls;
        if (acc == slow) { nslow++; phys_slow += pc; } else if (acc == fast) { nfast++; phys_fast += pc; }
        for (unsigned i = 0; i < 256; i++) { if (acc) acc[i] += ngu_phase_us[i] - prev[i]; prev[i] = ngu_phase_us[i]; }
    }
    if (++frames < 100) return;
    if (nslow && nfast) {
        char s[2048]; int m = snprintf(s, sizeof s, "PERF NGU_SLOW slow=%u fast=%u phys_calls=%.2f/%.2f", nslow, nfast, (double)phys_slow / nslow, (double)phys_fast / nfast);
        for (unsigned i = 0; i < 256 && m < (int)sizeof s - 40; i++) {
            const double a = (double)slow[i] / 1000.0 / nslow, b = (double)fast[i] / 1000.0 / nfast;
            if (a - b >= 0.3 || b - a >= 0.3) m += snprintf(s + m, sizeof s - m, " %s%02X=%.1f/%.1f", i ? "F" : "guest", i, a, b);
        }
        fprintf(stderr, "%s\n", s);
    }
    memset(slow, 0, sizeof slow); memset(fast, 0, sizeof fast); memset(prev, 0, sizeof prev); nslow = nfast = phys_slow = phys_fast = 0;
    char line[2048]; int n = snprintf(line, sizeof line, "PERF NGU_PHASE frames=%u at=%llu ticks=%llu", frames, (unsigned long long)ngu_published_frames, (unsigned long long)ngu_phase_calls);
    for (unsigned i = 0; i < 256 && n < (int)sizeof line - 32; i++)
        if (ngu_phase_us[i]) n += snprintf(line + n, sizeof line - n, " %s%02X=%.2f", i ? "F" : "guest", i, (double)ngu_phase_us[i] / 1000.0 / frames);
    fprintf(stderr, "%s\n", line);
    if (ngu_published_frames % 1000 == 0) {   /* P74: which address each 0x80+ bucket is */
        n = snprintf(line, sizeof line, "PERF NGU_TARGET");
        for (unsigned i = 0; i < 63 && ngu_target_addr[i] && n < (int)sizeof line - 24; i++) n += snprintf(line + n, sizeof line - n, " F%02X=%08X", 0x80u + i, (unsigned)ngu_target_addr[i]);
        fprintf(stderr, "%s\n", line);
    }
    memset(ngu_phase_us, 0, sizeof ngu_phase_us); frames = 0; ngu_phase_calls = 0;
#endif
}
#define NGU_PROF(tag, call) do { const uint32_t ngu_prof_saved = sho_prof_fn; ngu_phase(tag); call; ngu_phase(ngu_prof_saved); } while (0)
/* P87 (Claude, 2026-10-31): sceGuClear (08981248) switches the GE to clear
 * mode and draws its rectangle with sceGuDrawArray (08982E6C, native here).
 * In clear mode the GE writes the clear colour to the enabled channels only,
 * no blending, no texture. ngu recorded that rectangle as an ordinary draw
 * with whatever blend state was left: P85 snapshot frame 1656, clear then
 * the rectangle added (blend FIX FFFFFF/FFFFFF), the scene buffer white; the
 * menu, the loading screen and the burning house went white this way. The
 * clear itself is ngu_clear_from_game's record; the rectangle is dropped. */
static int ngu_in_clear; static uint64_t ngu_clear_sprites_skipped;
void ngu_clear_sprites(int on){ ngu_in_clear = on; }
/* fix mask: 08880008 redraws the world into the fog mask (089655D0(cam,0x83),
 * 08965B9C(0xd,3,0)) and ngx swallows every record of it (ngx_vfog_record).
 * world_scene_native.c opens this scope around exactly those two calls, when
 * the native mask runs this frame; the gate alone would not do: the particle
 * phase after 08880008 (08880230) draws into 04170000 too, and those draws are
 * real (prepare_fog_scope.py). State calls and the game's own walk go on as
 * ever; only the record of a draw goes. The record that opens ngx's pass stays:
 * it is the mask's CLEAR (0897ECBC, before the scope); without one, the first
 * draw of the scope is kept. */
static int ngu_mask_scope; static uint32_t ngu_mask_kept = ~0u;   /* the serial a mask record was kept in */
uint64_t ngu_mask_draws_skipped;
void ngu_mask_redraw(int on){ ngu_mask_scope = on; }
/* P63: tagged for the profiler (ngu_prof_tag, see below) */
static void ngu_draw_array_body(int prim, uint32_t vtype, int count, uint32_t indices, uint32_t vertices);
void ngu_draw_array(int prim, uint32_t vtype, int count, uint32_t indices, uint32_t vertices){ NGU_PROF(0xF0000001u, ngu_draw_array_body(prim, vtype, count, indices, vertices)); }
/* NRW: the gates of a draw, shared by ngu_draw_array and ngu_emit_draw: 0 when
 * the draw records nothing. */
static inline __attribute__((always_inline)) int ngu_draw_gate(int prim, uint32_t vtype, int count){
    if (ngu_in_clear) {   /* P87: sceGuClear's own sprites, see ngu_clear_sprites */
        if (ngu_clear_sprites_skipped++ < 3) fprintf(stderr, "NGU CLEAR sprites not drawn prim=%d vtype=%08X count=%d\n", prim, (unsigned)vtype, count);
        return 0;
    }
#if SHO_FIX_MASK_DRAW_SKIP
    if (ngu_mask_scope && !ngu_grab_on) {
        const uint32_t serial = ngu_publication_serial();
        if (ngu_mask_kept == serial) { ngu_mask_draws_skipped++; return 0; }
        ngu_mask_kept = serial;
    }
#endif
    return 1;
}
static inline __attribute__((always_inline)) void ngu_guest_payload(ngu_record *r, int count, uint32_t vtype, uint32_t vertices);
static void ngu_draw_array_body(int prim, uint32_t vtype, int count, uint32_t indices, uint32_t vertices){
    if (!ngu_draw_gate(prim, vtype, count)) return;
    ngu_phase(0xF0000021u);   /* P64: sub-phases of a draw (profiler tags) */
    ngu_record *r = ngu_rec_new(NGU_REC_DRAW);
    if (!r) return;
    r->prim = (uint8_t)(prim & 7); r->vtype = vtype & 0xFFFFFFu; r->count = (uint16_t)count;
    r->vaddr = vertices & 0x0FFFFFFFu; r->iaddr = indices & 0x0FFFFFFFu;
    ngu_guest_payload(r, count, vtype, vertices);
    ngu_phase(0xF0000025u);
    if(r->count&&!ngu_capture_texture(r)){
        ngu_F.overflow=1;ngu_stats[4]++;
        fprintf(stderr,"NGU TEXTURE snapshot rejected addr=%08X\n",
            (unsigned)((const ngu_texture*)r->blk[NGU_BLK_TEX])->addr[0]);
    }
    ngu_stats[0]++;
}
/* The vertices and indices of a draw from guest memory at r->vaddr/r->iaddr
 * (NRW: also ngu_emit_draw's NRW_SRC_GUEST). */
static inline __attribute__((always_inline)) void ngu_guest_payload(ngu_record *r, int count, uint32_t vtype, uint32_t vertices){
    /* Every submitted stream belongs to this recording. Persistent guest
     * meshes can also be animated/reused while GXM consumes the last frame.
     * Compare contents before sharing: an address is not a version. */
    if(r->count&&r->vaddr){
        const unsigned idx=r->vtype>>11&3;
        const void *ip=idx&&idx!=3?psp_mem_ptr(r->iaddr,r->count*(idx==1?1u:2u)):NULL;
        ngu_phase(0xF0000022u);
        const unsigned vb=ngu_payload_vertex_size(r,ip);
        const uint8_t *produced=NULL;volatile const uint32_t *ready=NULL;
        void *vertex_pin=NULL;uint64_t produced_generation=0;
        const void *vp;
        /* Particle producers commit worker output without writing guest RAM.
         * The former front consumed that output before reading the stream.
         * Resolve it here, while the producer owns the guest token, then copy
         * into this list; no worker reference survives publication. Partial
         * overlaps are materialized by lookup before the RAM fallback. */
        if(vb&&sho_defer208_pending&&sho_defer208_lookup(r->vaddr,vb,
                &produced,&ready,&vertex_pin,&produced_generation)){
            sho_defer208_wait(ready);vp=produced;
        }else vp=vb?psp_mem_ptr(r->vaddr,vb):NULL;
        const unsigned ib=idx&&idx!=3?r->count*(idx==1?1u:2u):0;
        uint64_t need=(((uint64_t)vb+15)&~15ull)+((ib+15u)&~15u);
        unsigned slot=(r->vaddr>>4^vb)&2047u;
        uint64_t version=0;
        ngu_phase(0xF0000023u);
        const void *shared=!produced&&vp&&vb?ngu_vcache_get(r->vaddr,vb,vp,&version):NULL;
        ngu_phase(0xF0000024u);
        const ngu_record *same=NULL;
        for(unsigned k=0;k<8&&!shared;k++){
            unsigned s=(slot+k)&2047u,id=ngu_F.payload_slot[s];
            if(!id){slot=s;break;}
            const ngu_record *q=&ngu_F.rec[id-1];
            if(q->vaddr==r->vaddr&&q->vertex_bytes==vb){
                slot=s;
                if(vp&&q->vertex_data&&ngu_same(q->vertex_data,vp,vb))same=q;
                break;
            }
        }
        const int cached=shared!=NULL;
        if(same){shared=same->vertex_data;version=same->vertex_version;}
        if(shared)need=(ib+15u)&~15u;
        int ok=vp&&vb&&(!ib||ip)&&need<=UINT32_MAX&&ngu_image_reserve((uint32_t)need);
        if(ok&&shared){
            r->vertex_data=shared;r->vertex_bytes=vb;r->index_bytes=ib;r->vertex_version=version;
            if(ib){r->index_data=ngu_F.arena+ngu_F.used;memcpy((void*)r->index_data,ip,ib);ngu_F.used+=(ib+15u)&~15u;}
        }else if(ok)ok=ngu_payload_copy_sized(r,ngu_F.arena,ngu_F.arena_cap,&ngu_F.used,vp,ip,vb);   /* N4: vb known, no second index scan */
        if(vertex_pin)sho_defer208_unpin(vertex_pin);
        if(ok&&!cached)ngu_F.payload_slot[slot]=ngu_F.n;
        if(!ok){
            /* An exhausted/invalid snapshot must never become a late read
             * of a recycled GU command list. Keep failure explicit. */
            r->count=0;ngu_F.overflow=1;ngu_stats[4]++;
            fprintf(stderr,"NGU PAYLOAD rejected addr=%08X count=%d vtype=%08X used=%u cap=%u\n",
                (unsigned)vertices,count,(unsigned)vtype,ngu_F.used,ngu_F.arena_cap);
        }
    }
}
void ngu_clear(uint32_t flags, uint32_t colour, uint32_t depth, uint32_t stencil){
    ngu_record *r = ngu_rec_new(NGU_REC_CLEAR);
    if (!r) return;
    r->vtype = flags; r->vaddr = colour; r->iaddr = depth; r->count = (uint16_t)stencil;
    if (ngu_draw_target() == 0x04170000u) ngu_mask_kept = ngu_publication_serial();   /* fix mask: it opens ngx's pass */
    ngu_stats[1]++;
}
void ngu_copy_image(const uint32_t a[11]){
    ngu_record *r = ngu_rec_new(NGU_REC_COPY);
    if (!r) return;
    memcpy(r->copy, a, sizeof r->copy);
    ngu_stats[2]++;
}
void ngu_copy_image_args(uint32_t psm, uint32_t sx, uint32_t sy, uint32_t w, uint32_t h, uint32_t srcw, uint32_t src,
                         uint32_t dx, uint32_t dy, uint32_t dstw, uint32_t dst){
    const uint32_t a[11] = { psm, sx, sy, w, h, srcw, src & 0x0FFFFFFFu, dx, dy, dstw, dst & 0x0FFFFFFFu };
    ngu_copy_image(a);
}
/* Grow only a list which actually receives image pixels. Moving its arena
 * must relocate both frozen blocks and all already recorded owned inputs. */
static int ngu_image_reserve(uint32_t bytes){
    ngu_list_ensure();
    const uint64_t need=(uint64_t)ngu_F.used+bytes;
    if(need<=ngu_F.arena_cap)return 1;
    if(need>(8u<<20))return 0;
    uint32_t cap=ngu_F.arena_cap?ngu_F.arena_cap:32768u;
    while(cap<need)cap*=2;
    uint8_t *next=malloc(cap),*old=ngu_F.arena;
    if(!next)return 0;
    if(ngu_F.used)memcpy(next,old,ngu_F.used);
    for(uint32_t i=0;i<ngu_F.n;i++){
        ngu_record *r=&ngu_F.rec[i];
        r->vertex_data=ngu_payload_relocate(r->vertex_data,old,ngu_F.used,next);
        r->index_data=ngu_payload_relocate(r->index_data,old,ngu_F.used,next);
        r->texture_data=ngu_payload_relocate(r->texture_data,old,ngu_F.used,next);
        for(unsigned b=0;b<NGU_BLKS;b++)r->blk[b]=ngu_payload_relocate(r->blk[b],old,ngu_F.used,next);
    }
    for(unsigned b=0;b<NGU_BLKS;b++)ngu_frozen[b]=ngu_payload_relocate(ngu_frozen[b],old,ngu_F.used,next);
    for(unsigned b=0;b<NGU_BLKS;b++)ngu_emit_last[b]=ngu_payload_relocate(ngu_emit_last[b],old,ngu_F.used,next);   /* NRW */
    ngu_F.arena=next;ngu_F.arena_cap=cap;free(old);   /* the recording arena: no held frame points into it */
    ngu_F.arenas[ngu_F.arena_cur]=next;ngu_F.arena_caps[ngu_F.arena_cur]=cap;return 1;
}
static atomic_flag ngu_texture_decode_lock=ATOMIC_FLAG_INIT;
/* NGU_TEXFAST BEGIN
 * spawn (Fable, 2026-11-04): the texels of a texture seen for the first time.
 * Every zone entry and every monster that comes into view brings 200-740 K new
 * texels; the reference decoder (repo render.c decode_bulk: per texel the
 * swizzle arithmetic, a memcpy and the format switch) took 140 ns a texel on
 * the console (tour1c: phase F0000029 / decoded_kpx of 40 zone entries, 106-159
 * ns, mostly 137-145), 60-100 ms of the spawn frame on the game thread.
 * Same texels, same padded count, in the same cases: the offset of a texel is a
 * row base plus a column offset (both tables), a palette texture reads a
 * 16/256-entry lookup of colour and validity built from the palette once. Any
 * case decode_bulk itself declines goes to the reference decoder, as before.
 * Equality: vita_game/tests/spawn_texfast_test.py (all formats, swizzled and
 * linear, odd strides, partial source and palette spans). */
uint64_t ngu_texfast_stats[4];   /* textures, texels, us, fallbacks (spawn diagnostics) */
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#define NGU_TF_NOW() sceKernelGetProcessTimeWide()
#else
#define NGU_TF_NOW() 0
#endif
static uint32_t ngu_tf_expand16(uint32_t p,int fmt){
    uint32_t r,g,b,a;
    switch(fmt){
    case 0: r=p&0x1F;r=(r<<3)|(r>>2);g=(p>>5)&0x3F;g=(g<<2)|(g>>4);b=(p>>11)&0x1F;b=(b<<3)|(b>>2);a=0xFF;break;
    case 1: r=p&0x1F;r=(r<<3)|(r>>2);g=(p>>5)&0x1F;g=(g<<3)|(g>>2);b=(p>>10)&0x1F;b=(b<<3)|(b>>2);a=(p>>15)?0xFF:0x00;break;
    default: r=p&0xF;r=(r<<4)|r;g=(p>>4)&0xF;g=(g<<4)|g;b=(p>>8)&0xF;b=(b<<4)|b;a=(p>>12)&0xF;a=(a<<4)|a;break;
    }
    return (a<<24)|(b<<16)|(g<<8)|r;
}
static int ngu_tf_halfbytes(int fmt){
    switch(fmt){case 4:return 1;case 5:return 2;case 0:case 1:case 2:case 6:return 4;case 3:case 7:return 8;default:return 0;}
}
/* -1: not handled here (the caller runs the reference decoder) */
static long ngu_texfast_step(const psp_tex_state *t,const psp_clut_state *c,uint32_t *out,size_t cap,int *ow,int *oh,size_t *padded_out,int step){
    static int enabled=-1;
    if(enabled<0){const char *v=getenv("PSPRECOMP_TEX_FAST");enabled=!v||strcmp(v,"0")!=0;}
    if(!enabled||!t||!c||!out)return -1;
    const int w=t->w,h=t->h,fmt=t->fmt,hb=ngu_tf_halfbytes(fmt);
    if(w<=0||h<=0||w>1024||(size_t)(w/step)*(size_t)(h/step)>cap||!hb||!t->stride)return -1;
    if(fmt>=4&&(c->mask<0||c->mask>255||c->shift<0||c->shift>31||c->start<0))return -1;
    const uint32_t pitch=t->stride*(uint32_t)hb/2,bpp=hb>2?(uint32_t)hb/2:1;
    const int swz=t->swizzled&&pitch>=16;const uint32_t rowblocks=pitch/16;
    uint32_t xo[1024];
    for(int x=0;x<w;x++){const uint32_t bx=(uint32_t)x*(uint32_t)hb/2;xo[x]=swz?(bx/16)*128u+bx%16:bx;}
#define NGU_TF_ROW(y) (swz?((uint32_t)(y)/8*rowblocks)*128u+((uint32_t)(y)%8)*16u:(uint32_t)(y)*pitch)
    const uint64_t need=(uint64_t)(uint32_t)(NGU_TF_ROW(h-1)+xo[w-1])+bpp;
    const uint32_t span=psp_mem_mapped_span(t->addr);
    const uint32_t bytes=need<span?(uint32_t)need:span;
    const uint8_t *src=bytes?psp_mem_ptr(t->addr,bytes):NULL;
    uint32_t pal[256];unsigned char valid[256];
    if(fmt>=4){
        const uint32_t cb=c->fmt==3?4:2;
        const uint64_t cn=((uint64_t)(c->start|c->mask)+1)*cb;
        const uint32_t cspan=psp_mem_mapped_span(c->addr);
        const uint32_t count=cn<cspan?(uint32_t)cn:cspan;
        const uint8_t *cp=count?psp_mem_ptr(c->addr,count):NULL;
        for(int k=0;k<=c->mask;++k){
            const uint64_t off=(uint64_t)(k|c->start)*cb;
            valid[k]=cp&&off+cb<=count;
            uint32_t raw=0;if(valid[k])memcpy(&raw,cp+off,cb);
            pal[k]=cb==4?raw:ngu_tf_expand16(raw,c->fmt);
        }
    }
    size_t padded=0;
    const int whole=src&&need<=bytes;   /* the last texel has the largest offset (both tables only grow) */
    if(step>1){   /* fix textures: every step-th texel of every step-th row, from the middle of each block */
        if(!whole)return -1;
        const int pw=w/step,ph=h/step;
        for(int oy=0;oy<ph;oy++){
            const uint8_t *row=src+NGU_TF_ROW(oy*step+step/2);uint32_t *o=out+(size_t)oy*(size_t)pw;
            for(int ox=0;ox<pw;ox++){
                const int x=ox*step+step/2;uint32_t raw=0;memcpy(&raw,row+xo[x],bpp);
                if(fmt==4)raw=(x&1)?raw>>4:raw&15;
                if(fmt>=4){const unsigned i=(raw>>c->shift)&(unsigned)c->mask;o[ox]=valid[i]?pal[i]:0;}
                else o[ox]=fmt==3?raw:ngu_tf_expand16(raw,fmt);
            }
        }
        if(ow)*ow=pw;if(oh)*oh=ph;if(padded_out)*padded_out=0;
        return (long)((size_t)pw*(size_t)ph);
    }
    if(whole&&(fmt==4||fmt==5)){
        /* every raw value a texel can hold, its colour and whether it pads */
        uint32_t lut[256];unsigned char bad[256];const unsigned nraw=fmt==4?16u:256u;
        for(unsigned v=0;v<nraw;v++){const unsigned i=(v>>c->shift)&(unsigned)c->mask;bad[v]=!valid[i];lut[v]=valid[i]?pal[i]:0;}
        for(int y=0;y<h;y++){
            const uint8_t *row=src+NGU_TF_ROW(y);uint32_t *o=out+(size_t)y*(size_t)w;
            if(fmt==4)for(int x=0;x<w;x++){const unsigned b=row[xo[x]],v=(x&1)?b>>4:b&15u;o[x]=lut[v];padded+=bad[v];}
            else for(int x=0;x<w;x++){const unsigned v=row[xo[x]];o[x]=lut[v];padded+=bad[v];}
        }
    }else if(whole){
        for(int y=0;y<h;y++){
            const uint8_t *row=src+NGU_TF_ROW(y);uint32_t *o=out+(size_t)y*(size_t)w;
            for(int x=0;x<w;x++){
                uint32_t raw=0;memcpy(&raw,row+xo[x],bpp);
                if(fmt>=4){const unsigned i=(raw>>c->shift)&(unsigned)c->mask;if(!valid[i]){padded++;o[x]=0;}else o[x]=pal[i];}
                else o[x]=fmt==3?raw:ngu_tf_expand16(raw,fmt);
            }
        }
    }else{   /* the source ends inside the texture: per texel, as decode_bulk */
        for(int y=0;y<h;y++){
            const uint32_t base=NGU_TF_ROW(y);uint32_t *o=out+(size_t)y*(size_t)w;
            for(int x=0;x<w;x++){
                const uint32_t off=base+xo[x];uint32_t color=0,raw=0;
                if(!src||(uint64_t)off+bpp>bytes)padded++;
                else{
                    memcpy(&raw,src+off,bpp);
                    if(fmt>=4){
                        if(fmt==4)raw=(x&1)?raw>>4:raw&15;
                        const unsigned i=(raw>>c->shift)&(unsigned)c->mask;
                        if(!valid[i])padded++;else color=pal[i];
                    }else color=fmt==3?raw:ngu_tf_expand16(raw,fmt);
                }
                o[x]=color;
            }
        }
    }
#undef NGU_TF_ROW
    if(ow)*ow=w;if(oh)*oh=h;if(padded_out)*padded_out=padded;
    return (long)((size_t)w*(size_t)h);
}
static long ngu_texfast(const psp_tex_state *t,const psp_clut_state *c,uint32_t *out,size_t cap,int *ow,int *oh,size_t *padded_out){
    return ngu_texfast_step(t,c,out,cap,ow,oh,padded_out,1);
}
/* NGU_TEXFAST END */
size_t ngu_decode_texture_image(const psp_tex_state *texture,const psp_clut_state *palette,
        uint32_t *out,size_t capacity,int *width,int *height,size_t *padded){
    while(atomic_flag_test_and_set_explicit(&ngu_texture_decode_lock,memory_order_acquire)){}
    const uint64_t at=NGU_TF_NOW();
    const long fast=ngu_texfast(texture,palette,out,capacity,width,height,padded);
    size_t count=fast>=0?(size_t)fast:psp_render_decode_level_padded(texture,0,palette,out,capacity,width,height,padded);
    ngu_texfast_stats[0]++;ngu_texfast_stats[1]+=count;ngu_texfast_stats[2]+=NGU_TF_NOW()-at;ngu_texfast_stats[3]+=fast<0;
    atomic_flag_clear_explicit(&ngu_texture_decode_lock,memory_order_release);
    return count;
}
#define NGU_IMAGE_CACHE_BYTES (8u<<20)
/* P39 (Claude, 2026-10-30): a generation is the newest write stamp of the
 * 256-byte granules a range touches, so a write next to a texture renews it
 * (Codex n8cost: 17-31 ms of decodes a frame in IGC7). Each image keeps a
 * copy of its source and palette bytes; on a new generation equal bytes keep
 * the decoded version and only the stamps move. Copies have their own budget;
 * an image without one decodes again as before. */
#define NGU_IMAGE_SOURCE_BYTES (4u<<20)
/* bug56d: 512 KB, a 512x256 32-bit image (the inventory background 0985AEF0):
 * at 256 KB it had no copy, and every stamp next to it (bug56c: 2 per 10 frames
 * while scrolling, 'unchecked') decoded it again into a new version that ngx
 * uploaded again (NGX TIME tex 24-49 ms), with identical pixels. */
#define NGU_IMAGE_SOURCE_MAX (512u<<10)
typedef struct {
    psp_tex_state texture;psp_clut_state palette;
    uint64_t generation,palette_generation,version,used;
    uint32_t *pixels;uint32_t bytes;
    uint8_t *source;uint32_t source_bytes,palette_bytes;   /* the bytes decoded, palette after the source */
    uint32_t proxy;   /* fix textures: pixels are a stand-in of 1/proxy the size per side; 0 whole. bytes stays the whole image's */
} ngu_cached_image;
static ngu_cached_image ngu_image_cache[256];
/* P65 (Claude, 2026-10-31): the address of each live entry (0: empty). P64's
 * truck profile: texture capture 4.8% of the samples, most of it the lookup
 * walking 256 large entries for every draw; this 1 KB array is walked instead. */
static uint32_t ngu_image_key[256];
/* Fable N3 (2026-11-01): the walk above still cost F0000029 1.9 ms a frame in
 * a 665-draw scene (fab16). Keys are indexed: a 256-bit mask of the entries
 * per address bucket, and one of the used entries. A lookup visits only its
 * bucket's entries, lowest index first, so it finds the walk's entry (at most
 * one entry matches a texture exactly: one is added only when none does) and
 * the walk's free slot (the lowest empty key, or an entry of this address
 * without pixels before the match). */
static uint64_t ngu_ikey_bucket[256][4], ngu_ikey_used[4];
static unsigned ngu_ikey_hash(uint32_t a){ return (a >> 4 ^ a >> 12 ^ a >> 20) & 255u; }
static void ngu_image_set_key(unsigned i, uint32_t addr){
    const uint32_t old = ngu_image_key[i]; const uint64_t bit = 1ull << (i & 63u);
    if (old) { ngu_ikey_bucket[ngu_ikey_hash(old)][i >> 6] &= ~bit; ngu_ikey_used[i >> 6] &= ~bit; }
    ngu_image_key[i] = addr;
    if (addr) { ngu_ikey_bucket[ngu_ikey_hash(addr)][i >> 6] |= bit; ngu_ikey_used[i >> 6] |= bit; }
}
static uint32_t ngu_image_cache_bytes,ngu_image_source_bytes;
uint64_t ngu_image_stats[10];   /* hits, cold, kept (new generation, same bytes), changed, unchecked, evictions,
                                  P40: changed palette only, changed with equal pixels, decoded pixels,
                                  P44: bytes changed under an unchanged generation */
static unsigned ngu_image_tick;
/* P40: the first textures whose bytes change, once per address: what the cutscene rewrites. */
static void ngu_image_note(const psp_tex_state *t,const psp_clut_state *c,int source_changed,int same_pixels){
    static uint32_t seen[48];static unsigned nseen;
    const uint32_t key=t->addr^(source_changed<0?1u:0u);   /* P44: a stale catch (-1) is noted apart */
    for(unsigned i=0;i<nseen;i++)if(seen[i]==key)return;
    if(nseen>=48)return;
    seen[nseen++]=key;
    fprintf(stderr,"NGU IMAGE %s addr=%08X fmt=%d %dx%d stride=%u swizzled=%d clut=%08X clut_fmt=%u source=%d same_pixels=%d\n",source_changed<0?"stale":"changed",
        (unsigned)t->addr,t->fmt,t->w,t->h,(unsigned)t->stride,t->swizzled,(unsigned)c->addr,(unsigned)c->fmt,source_changed,same_pixels);
}
static uint64_t ngu_image_clock,ngu_image_version;
/* P2 (Claude, 2026-10-29): records point at the cache's immutable pixels
 * (one buffer per version) instead of copying them into the list every
 * frame (~1.5 MB a frame at the truck). An evicted buffer waits here until
 * no list record and no held or waiting frame points at it. */
#define NGU_GRAVE 256
static void *ngu_grave[NGU_GRAVE];static unsigned ngu_ngrave;
uint64_t ngu_grave_freed,ngu_grave_full;
static void ngu_grave_bury(void *p){   /* P3: cached vertex copies too */
    if(ngu_ngrave<NGU_GRAVE)ngu_grave[ngu_ngrave++]=p;
    else ngu_grave_full++;   /* never freed rather than freed in use */
}
static void ngu_evict_image(ngu_cached_image *image){
    ngu_image_cache_bytes-=image->bytes;
    ngu_grave_bury(image->pixels);
    if(image->source){ngu_image_source_bytes-=image->source_bytes+image->palette_bytes;free(image->source);}   /* no record sees it */
    ngu_image_set_key((unsigned)(image-ngu_image_cache),0);
    memset(image,0,sizeof *image);
}
static int ngu_grave_refers(const ngu_record *rec,uint32_t n,const void *p){
    for(uint32_t i=0;i<n;i++)if(rec[i].texture_data==p||rec[i].vertex_data==p)return 1;
    return 0;
}
/* After a publication, on the recording thread: free what nothing points at. */
static void ngu_grave_sweep(void){
    if(!ngu_ngrave)return;
    ngu_pub_take();
    const ngu_frame *held=atomic_load_explicit(&ngu_ready,memory_order_acquire),*waiting=ngu_waiting;
    unsigned kept=0;
    for(unsigned g=0;g<ngu_ngrave;g++){
        const void *p=ngu_grave[g];int used=0;
        for(unsigned l=0;l<ngu_nlists&&!used;l++)used=ngu_lists[l].rec&&ngu_grave_refers(ngu_lists[l].rec,ngu_lists[l].n,p);
        if(!used&&held)used=ngu_grave_refers(held->rec,held->n,p);
        if(!used&&waiting)used=ngu_grave_refers(waiting->rec,waiting->n,p);
        if(used)ngu_grave[kept++]=ngu_grave[g];else{free(ngu_grave[g]);ngu_grave_freed++;}
    }
    ngu_ngrave=kept;
    ngu_pub_give();
}
/* N4: entries hold descriptors built here only (memset, then these fields;
 * the level-0 copies follow from them), so equal fields are equal structs. */
static int ngu_tex_key_same(const psp_tex_state *a,const psp_tex_state *b){
    return a->addr==b->addr&&a->stride==b->stride&&a->w==b->w&&a->h==b->h&&a->fmt==b->fmt&&a->swizzled==b->swizzled;
}
/* fix textures (street, 2026-11-05): the first draw of a texture decodes it here
 * and converts it on the render worker in the next frame: 42 + 82 ns a texel in
 * streetd6. Every big batch came with a zone's fade-in (frames 601, 982, 7993,
 * 11220: 700 K-1 M texels, 83-121 textures in one frame, 30-45 ms here and 59-87
 * ms there), and all of it is first needed in that frame: the game names a
 * texture only when it draws it, so there is nothing to load ahead. Waiting would
 * leave the draw without texels. So the budget does not delay a texture, it
 * shortens it: past NGU_TB_TEXELS a texture gets a stand-in from every 4th texel
 * of every 4th row (1/16 of the work; 1/2 per side for a 32-texel side), a real
 * picture of the real texels, and later draws make it whole under the same
 * budget, so no queue and no buffer outlives its record. A million texels take
 * ~16 frames, the first 0.5 s of a ~1 s fade. Never a stand-in: 2D (menus, text,
 * HUD), the grain, sides under 32. One texture alone always fits. */
#define NGU_TB_TEXELS 65536u
uint64_t ngu_tb_stats[3];   /* stand-ins made, made whole, texels put off */
#if SHO_FIX_TEX_BUDGET
static uint64_t ngu_tb_frame;static uint32_t ngu_tb_used;
/* 0: decode the whole image now; else the stand-in's step. */
static unsigned ngu_tb_step(const psp_tex_state *t,uint32_t vtype,uint32_t texels){
    if(ngu_tb_frame!=ngu_stats[5]){ngu_tb_frame=ngu_stats[5];ngu_tb_used=0;}
    if(!ngu_tb_used||ngu_tb_used+texels<=NGU_TB_TEXELS||(vtype>>23&1u)||t->addr==0x08D49240u||t->w<32||t->h<32)return 0;
    return t->w>=64&&t->h>=64?4u:2u;
}
/* The stand-in, or NULL (the caller decodes the whole image). */
static uint32_t *ngu_tb_standin(const psp_tex_state *t,const psp_clut_state *c,unsigned step){
    const size_t n=(size_t)(t->w/(int)step)*(size_t)(t->h/(int)step);
    uint32_t *pixels=malloc(n*4u);
    if(!pixels)return NULL;
    int w=0,h=0;size_t padded=0;
    while(atomic_flag_test_and_set_explicit(&ngu_texture_decode_lock,memory_order_acquire)){}
    const long got=ngu_texfast_step(t,c,pixels,n,&w,&h,&padded,(int)step);
    atomic_flag_clear_explicit(&ngu_texture_decode_lock,memory_order_release);
    if(got!=(long)n){free(pixels);return NULL;}
    ngu_tb_stats[0]++;ngu_tb_stats[2]+=(uint64_t)t->w*(uint64_t)t->h;
    return pixels;
}
#endif
/* NRW: a draw's texture capture is ngu_image_desc (what RAM texture the state
 * names, 0: none) and ngu_image_resolve_in (the cache); ngu_image_peek looks
 * up the same entry without side effects. */
static inline __attribute__((always_inline)) int ngu_image_desc(const ngu_texture *tx,const ngu_raster *r,psp_tex_state *tp,psp_clut_state *cp,
        uint32_t *source_bytes_out,uint32_t *palette_addr_out,uint32_t *palette_bytes_out){
    if(!(r->enable&(1u<<NGU_TEXTURE_2D))||!tx->addr[0])return 0;
    uint32_t address=tx->addr[0]&0x0fffffffu;
    if((address&0x0f000000u)==0x04000000u)return 0;
    /* Preserve the executor's unsupported-descriptor rejection. */
    if(tx->w[0]>9||tx->h[0]>9||!tx->bw[0]||tx->bw[0]>1024||
       tx->format<0||tx->format>7)return 0;
    psp_tex_state t;memset(&t,0,sizeof t);
    static const unsigned alignment[8]={8,8,8,4,32,16,8,4};
    unsigned stride=(tx->bw[0]&0x7ffu)&~(alignment[tx->format]-1u);
    if(!stride)stride=alignment[tx->format];
    t.addr=address;t.stride=stride;t.w=1<<tx->w[0];t.h=1<<tx->h[0];
    t.fmt=tx->format;t.swizzled=tx->swizzle;
    t.lv_addr[0]=address;t.lv_stride[0]=stride;t.lv_w[0]=t.w;t.lv_h[0]=t.h;
    psp_clut_state c={tx->clut_addr,tx->clut_format,tx->clut_shift,tx->clut_mask,tx->clut_start<<4};
    static const unsigned bits[8]={16,16,16,32,4,8,16,32};
    /* Wider-than-stride grids (including grain) read beyond stride*h.
     * A conservative extent also covers swizzled blocks and row overlap. */
    unsigned source_width=stride>(unsigned)t.w?stride:(unsigned)t.w;
    uint32_t source_row=source_width*bits[t.fmt]/8u;
    unsigned source_rows=(unsigned)t.h;
    if(t.swizzled&&stride*bits[t.fmt]/8u>=16u){
        source_row=(source_row+15u)&~15u;source_rows=(source_rows+7u)&~7u;
    }
    uint32_t source_bytes=source_row*source_rows;
    /* P41: the entries the texels can reach, ((raw>>shift)&mask)|start for
     * every raw value: start..(reach&mask)|start. (start|mask)+1 covered 256
     * entries for a 4-bit texture, the game's neighbouring 16-entry palettes
     * (0x40 apart) with them: P40 saw 14232 of 14236 changes palette-only
     * with equal pixels. */
    const unsigned entry=c.fmt==3?4u:2u;
    const uint32_t reach=(unsigned)c.shift>=bits[t.fmt]?0u:(bits[t.fmt]>=32u?0xFFFFFFFFu:(1u<<bits[t.fmt])-1u)>>c.shift;
    const uint32_t palette_first=(uint32_t)c.start,palette_last=(reach&(uint32_t)c.mask)|(uint32_t)c.start;
    const uint32_t palette_addr=c.addr+palette_first*entry;
    uint32_t palette_bytes=t.fmt>=4&&c.addr?(palette_last-palette_first+1u)*entry:0;
    *tp=t;*cp=c;*source_bytes_out=source_bytes;*palette_addr_out=palette_addr;*palette_bytes_out=palette_bytes;
    return 1;
}
static inline __attribute__((always_inline)) int ngu_image_resolve_in(const ngu_texture *tx,const ngu_raster *r,uint32_t vtype,ngu_image_ref *out){
    out->data=NULL;out->bytes=0;out->version=0;
    psp_tex_state t;psp_clut_state c;uint32_t source_bytes,palette_addr,palette_bytes;
    if(!ngu_image_desc(tx,r,&t,&c,&source_bytes,&palette_addr,&palette_bytes))return 1;
    const uint32_t address=t.addr;
    ngu_phase(0xF0000029u);   /* P68: texture lookup and checks */
    ngu_cached_image *image=NULL,*empty=NULL;
    {   /* Fable N3: the bucket of t.addr, lowest index first; the free slot as the walk chose it */
        const uint64_t *bucket=ngu_ikey_bucket[ngu_ikey_hash(t.addr)];unsigned stop=256;
        for(unsigned w=0;w<4&&!image;w++)for(uint64_t m=bucket[w];m&&!image;m&=m-1){
            const unsigned i=w*64u+(unsigned)__builtin_ctzll(m);
            if(ngu_image_key[i]!=t.addr)continue;
            ngu_cached_image *q=ngu_image_cache+i;
            if(!q->pixels){if(!empty)empty=q;continue;}
            if(ngu_tex_key_same(&q->texture,&t)&&(t.fmt<4||!memcmp(&q->palette,&c,sizeof c))){image=q;stop=i;}
        }
        for(unsigned w=0;w<4;w++){const uint64_t f=~ngu_ikey_used[w];
            if(f){const unsigned i=w*64u+(unsigned)__builtin_ctzll(f);
                if(i<stop&&(!empty||ngu_image_cache+i<empty))empty=ngu_image_cache+i;break;}}
    }
    ngu_phase(0xF0000028u);   /* P68: texture generation */
    /* N4: with a verified source copy, the granules written since its
     * generation come with the answer (see ngu_spans_same). */
    uint32_t spans[NGU_SPANS][2];unsigned nspans=0;
    const int since=image&&image->source&&image->generation!=~(uint64_t)0;
    uint64_t generation=since?psp_mem_range_generation_since(address,source_bytes,image->generation,spans,NGU_SPANS,&nspans):
        psp_mem_range_generation(address,source_bytes);
    uint64_t palette_generation=palette_bytes?psp_mem_range_generation(palette_addr,palette_bytes):0;
    ngu_phase(0xF0000029u);   /* P68: texture lookup and checks */
    const uint8_t *source=psp_mem_ptr(address,source_bytes);
    const uint8_t *palette=palette_bytes?psp_mem_ptr(palette_addr,palette_bytes):NULL;
    const int checkable=source&&(!palette_bytes||palette)&&source_bytes+palette_bytes<=NGU_IMAGE_SOURCE_MAX;
    /* P44: every 16th hit compares the bytes as well. In the burning house
     * (DH 2 shrine) the fire stayed still: a writer that bypasses the write
     * stamps would look exactly so. Caught, it goes through the changed path. */
    if(image&&image->source&&checkable&&image->generation==generation&&image->palette_generation==palette_generation&&
       !(++ngu_image_tick&255u)&&   /* P65: every 256th (was 16th) */
       image->source_bytes==source_bytes&&image->palette_bytes==palette_bytes&&
       (!ngu_same(image->source,source,source_bytes)||(palette_bytes&&!ngu_same(image->source+source_bytes,palette,palette_bytes)))){
        ngu_image_stats[9]++;ngu_image_note(&t,&c,-1,-1);image->generation=~(uint64_t)0;
    }
    if(image&&(image->generation!=generation||image->palette_generation!=palette_generation)){
        /* N4: the source compared where it was written since (all of it
         * without a span answer); the palette, a few entries, whole. */
        if(image->source&&checkable&&image->source_bytes==source_bytes&&image->palette_bytes==palette_bytes&&
           (since&&image->generation!=~(uint64_t)0&&(generation==image->generation||nspans)?ngu_spans_same(image->source,source,spans,nspans):ngu_same(image->source,source,source_bytes))&&
           (!palette_bytes||ngu_same(image->source+source_bytes,palette,palette_bytes))){
            image->generation=generation;image->palette_generation=palette_generation;ngu_image_stats[2]++;
        }else if(!image->proxy&&image->source&&checkable&&image->source_bytes==source_bytes&&image->palette_bytes==palette_bytes){   /* a stand-in has no whole pixels to compare: it starts over below */
            /* P40: changed bytes. Decode beside the old version; equal pixels
             * (bytes the texels do not read, an equal palette entry) keep it. */
            const int src=!ngu_same(image->source,source,source_bytes);
            uint32_t *pixels=malloc(image->bytes);if(!pixels)return 0;
            int w=0,h=0;size_t padded=0;
            size_t count=ngu_decode_texture_image(&t,&c,pixels,image->bytes/4u,&w,&h,&padded);
            if(count!=(size_t)t.w*t.h||w!=t.w||h!=t.h){free(pixels);return 0;}
            ngu_image_stats[8]+=count;
            memcpy(image->source,source,source_bytes);if(palette_bytes)memcpy(image->source+source_bytes,palette,palette_bytes);
            image->generation=generation;image->palette_generation=palette_generation;
            const int same=ngu_same(pixels,image->pixels,image->bytes);
            ngu_image_stats[3]++;if(!src)ngu_image_stats[6]++;if(same)ngu_image_stats[7]++;
            if(same)free(pixels);
            else{ngu_grave_bury(image->pixels);image->pixels=pixels;image->version=++ngu_image_version;}
            ngu_image_note(&t,&c,src,same);
        }else{ngu_image_stats[4]++;ngu_evict_image(image);empty=image;image=NULL;}
    }else if(image)ngu_image_stats[0]++;
    else ngu_image_stats[1]++;
#if SHO_FIX_TEX_BUDGET
    if(image&&image->proxy&&!ngu_tb_step(&t,vtype,image->bytes/4u)){   /* this texture's turn: the whole image, a new version */
        uint32_t *pixels=malloc(image->bytes);int w=0,h=0;size_t padded=0;
        const size_t count=pixels?ngu_decode_texture_image(&t,&c,pixels,image->bytes/4u,&w,&h,&padded):0;
        if(count!=(size_t)t.w*t.h||w!=t.w||h!=t.h)free(pixels);   /* it stays a stand-in */
        else{
            ngu_image_stats[8]+=count;ngu_tb_used+=(uint32_t)count;ngu_tb_stats[1]++;
            ngu_grave_bury(image->pixels);image->pixels=pixels;image->proxy=0;image->version=++ngu_image_version;
        }
    }
#endif
    if(!image){
        uint32_t bytes=(uint32_t)t.w*(uint32_t)t.h*4u,kept=checkable?source_bytes+palette_bytes:0;
        while(!empty||ngu_image_cache_bytes+bytes>NGU_IMAGE_CACHE_BYTES||ngu_image_source_bytes+kept>NGU_IMAGE_SOURCE_BYTES){
            ngu_cached_image *oldest=NULL;
            for(unsigned i=0;i<256;i++)if(ngu_image_cache[i].pixels&&
                (!oldest||ngu_image_cache[i].used<oldest->used))oldest=ngu_image_cache+i;
            if(!oldest)return 0;
            ngu_evict_image(oldest);ngu_image_stats[5]++;if(!empty)empty=oldest;
        }
        image=empty;uint32_t *pixels=NULL;unsigned proxy=0;
#if SHO_FIX_TEX_BUDGET
        proxy=ngu_tb_step(&t,vtype,bytes/4u);
        if(proxy&&!(pixels=ngu_tb_standin(&t,&c,proxy)))proxy=0;
#endif
        if(!pixels){
            pixels=malloc(bytes);if(!pixels)return 0;
            int w=0,h=0;size_t padded=0;
            size_t count=ngu_decode_texture_image(&t,&c,pixels,bytes/4u,&w,&h,&padded);
            if(count!=(size_t)t.w*t.h||w!=t.w||h!=t.h){free(pixels);return 0;}
            ngu_image_stats[8]+=count;
#if SHO_FIX_TEX_BUDGET
            ngu_tb_used+=(uint32_t)count;
#endif
        }
        uint8_t *copy=kept?malloc(kept):NULL;
        if(copy){memcpy(copy,source,source_bytes);if(palette_bytes)memcpy(copy+source_bytes,palette,palette_bytes);ngu_image_source_bytes+=kept;}
        *image=(ngu_cached_image){.texture=t,.palette=c,.generation=generation,
            .palette_generation=palette_generation,.version=++ngu_image_version,
            .pixels=pixels,.bytes=bytes,.source=copy,.source_bytes=copy?source_bytes:0,.palette_bytes=copy?palette_bytes:0,.proxy=proxy};
        ngu_image_cache_bytes+=bytes;
    }
    image->used=++ngu_image_clock;
    if(ngu_image_key[image-ngu_image_cache]!=image->texture.addr)ngu_image_set_key((unsigned)(image-ngu_image_cache),image->texture.addr);
    /* P2: the cache's immutable pixels of this version; eviction defers
     * their release (ngu_grave_sweep). */
    out->data=image->pixels;out->bytes=image->proxy?image->bytes/(image->proxy*image->proxy):image->bytes;
    out->version=image->version;
    return 1;
}
static int ngu_capture_texture(ngu_record *record){
    ngu_image_ref im;
    if(!ngu_image_resolve_in(record->blk[NGU_BLK_TEX],record->blk[NGU_BLK_RASTER],record->vtype,&im))return 0;
    if(im.data){record->texture_data=im.data;record->texture_bytes=im.bytes;record->texture_version=im.version;}
    return 1;
}
int ngu_image_resolve(const ngu_texture *t,const ngu_raster *r,uint32_t vtype,ngu_image_ref *out){
    return ngu_image_resolve_in(t,r,vtype,out);
}
int ngu_image_peek(const ngu_texture *tx,const ngu_raster *r,uint32_t vtype,ngu_image_ref *out){
    (void)vtype;out->data=NULL;out->bytes=0;out->version=0;
    psp_tex_state t;psp_clut_state c;uint32_t source_bytes,palette_addr,palette_bytes;
    if(!ngu_image_desc(tx,r,&t,&c,&source_bytes,&palette_addr,&palette_bytes))return 0;
    const uint64_t *bucket=ngu_ikey_bucket[ngu_ikey_hash(t.addr)];
    for(unsigned w=0;w<4;w++)for(uint64_t m=bucket[w];m;m&=m-1){
        const unsigned i=w*64u+(unsigned)__builtin_ctzll(m);
        if(ngu_image_key[i]!=t.addr)continue;
        const ngu_cached_image *q=ngu_image_cache+i;
        if(q->pixels&&ngu_tex_key_same(&q->texture,&t)&&(t.fmt<4||!memcmp(&q->palette,&c,sizeof c))){
            out->data=q->pixels;out->bytes=q->proxy?q->bytes/(q->proxy*q->proxy):q->bytes;out->version=q->version;
            return 1;
        }
    }
    return 1;
}
int ngu_upload_rgba_image(uint32_t src,uint32_t srcw,uint32_t sx,uint32_t sy,
    uint32_t dst,uint32_t dstw,uint32_t dx,uint32_t dy,uint32_t w,uint32_t h,uint32_t mode){
    src&=0x0fffffffu;dst&=0x0fffffffu;
    /* bug56 (B6): the screen grab's transfer of 04170000 into its RAM image.
     * The GE interpreter copied guest VRAM, which ngx never draws into: the
     * status box got no picture. ngx copies the GPU pixels instead
     * (ngx_ram_grab); no GE words. Other VRAM -> RAM transfers (the
     * flashlight's light index, 088EBB54) are not inside this scope. */
    if(ngu_grab_on&&(src&0x0f000000u)==0x04000000u&&dst>=0x08000000u&&mode==1){
        if(!w||!h||w>512||h>272||!srcw||srcw>1024||!dstw||dstw>1024||sx+w>srcw||dx+w>dstw||
           (uint64_t)dst+((uint64_t)(dy+h-1u)*dstw+dx+w)*4u>0x0A000000u){
            fprintf(stderr,"NGU GRAB rejected src=%08X dst=%08X %ux%u srcw=%u dstw=%u\n",(unsigned)src,(unsigned)dst,(unsigned)w,(unsigned)h,(unsigned)srcw,(unsigned)dstw);
            return 0;   /* the old interpreter path */
        }
        ngu_record *r=ngu_rec_new(NGU_REC_COPY);
        if(!r)return 0;
        const uint32_t args[11]={3u|NGU_COPY_TO_RAM,sx,sy,w,h,srcw,src,dx,dy,dstw,dst};
        memcpy(r->copy,args,sizeof args);
        ngu_stats[2]++;return 1;
    }
    /* Do not change the existing fog/readback transfers in this menu fix. */
    if(src<0x08000000u||(dst&0x0f000000u)!=0x04000000u||mode!=1)return 0;
    const uint64_t offset=((uint64_t)sy*srcw+sx)*4u;
    const uint64_t extent=h?((uint64_t)(h-1)*srcw+w)*4u:0;
    const uint64_t bytes=(uint64_t)w*h*4u;
    if(!w||!h||w>1024||h>272||!srcw||srcw>1024||!dstw||dstw>1024||
       sx>srcw||w>srcw-sx||dx>dstw||w>dstw-dx||dy>272||h>272-dy||
       offset+src>UINT32_MAX||extent>UINT32_MAX||bytes>(2u<<20))goto rejected;
    const uint8_t *pixels=psp_mem_ptr(src+(uint32_t)offset,(uint32_t)extent);
    if(!pixels)goto rejected;
    /* State snapshots may need space too, before the pixel payload. */
    uint32_t reserve=((uint32_t)bytes+15u)&~15u;
    for(unsigned b=0;b<NGU_BLKS;b++)reserve+=(NGU_SIZE[b]+15u)&~15u;
    if(!ngu_image_reserve(reserve))goto rejected;
    ngu_record *r=ngu_rec_new(NGU_REC_IMAGE);
    if(!r)goto rejected;
    const uint32_t args[11]={3,0,0,w,h,w,src,dx,dy,dstw,dst};
    memcpy(r->copy,args,sizeof args);
    r->vertex_data=ngu_F.arena+ngu_F.used;r->vertex_bytes=(uint32_t)bytes;
    for(uint32_t y=0;y<h;y++)memcpy((uint8_t*)r->vertex_data+(size_t)y*w*4,
        pixels+(size_t)y*srcw*4,(size_t)w*4);
    ngu_F.used+=((uint32_t)bytes+15u)&~15u;ngu_stats[2]++;return 1;
rejected:
    ngu_stats[4]++;fprintf(stderr,"NGU IMAGE rejected src=%08X dst=%08X size=%ux%u\n",
        (unsigned)src,(unsigned)dst,(unsigned)w,(unsigned)h);
    return 1; /* An invalid native image must not emit command words. */
}
/* Fable s3b: a resident static world model (world_draw.h). The record keeps
 * the state blocks in force (target, view, the uploaded model matrix); the
 * draw itself is the payload, copied into the frame arena. No vertex stream,
 * vtype or texture of the game is recorded. */
#include "world_draw.h"
uint64_t ngu_native_world_records;
int ngu_native_world(const wd_draw *draw, uint32_t vaddr){
    const uint32_t bytes=(sizeof *draw+15u)&~15u;
    uint32_t reserve=bytes;
    for(unsigned b=0;b<NGU_BLKS;b++)reserve+=(NGU_SIZE[b]+15u)&~15u;
    if(!ngu_image_reserve(reserve))return 0;
    ngu_record *r=ngu_rec_new(NGU_REC_NATIVE);
    if(!r)return 0;
    void *p=ngu_F.arena+ngu_F.used;memcpy(p,draw,sizeof *draw);ngu_F.used+=bytes;
    r->vertex_data=p;r->vertex_bytes=sizeof *draw;r->vaddr=vaddr;r->count=1;
    ngu_native_world_records++;
    return 1;
}
/* F1 E5d: a world sector F1 draws (f1/f1_marker.h, ngx_f1_draw.inc). Like the s3b
 * marker: the state blocks in force (target, camera, fog) and the payload copied into
 * the frame arena; prim 1 tells it from an s3b world model. Nothing of the game's
 * sector is recorded: its renderer did not run. */
uint64_t ngu_native_f1_records;
int ngu_native_f1(const void *payload, uint32_t bytes){
    const uint32_t pb=(bytes+15u)&~15u;
    uint32_t reserve=pb;
    for(unsigned b=0;b<NGU_BLKS;b++)reserve+=(NGU_SIZE[b]+15u)&~15u;
    if(!ngu_image_reserve(reserve))return 0;
    ngu_record *r=ngu_rec_new(NGU_REC_NATIVE);
    if(!r)return 0;
    void *p=ngu_F.arena+ngu_F.used;memcpy(p,payload,bytes);ngu_F.used+=pb;
    r->vertex_data=p;r->vertex_bytes=bytes;r->prim=1;r->count=1;
    ngu_native_f1_records++;
    return 1;
}
/* F1 E5d: the GE alpha-test enable in force now (the sector's draws would get it) */
int ngu_alpha_test_on(void){ return (int)(ngu_R.enable>>NGU_ALPHA_TEST&1u); }
/* g2: a light-glare visibility probe (glare_native.c -> ngx_glare.inc). The
 * record keeps the state blocks in force (the depth/stencil the occlusion quad
 * just wrote); no vertex stream, vtype or texture of the game is recorded. */
uint64_t ngu_glare_records;
int ngu_glare_probe(unsigned slot, int x, int y, uint32_t fbp, uint32_t epoch){
    ngu_record *r = ngu_rec_new(NGU_REC_PROBE);
    if (!r) return 0;
    r->count = (uint16_t)slot; r->vaddr = fbp;
    r->copy[0] = (uint32_t)x; r->copy[1] = (uint32_t)y; r->copy[2] = epoch;
    ngu_glare_records++;
    return 1;
}
/* bright: the brightness curve (gamma_native.c -> ngx_gamma.inc). A probe record
 * with count 0xFFFF (NGX_GAMMA_PROBE): every pass that plans around records
 * already steps over probes, and no shared header changes. */
int ngu_gamma_record(uint32_t fbp, uint32_t gamma_bits, int one_pass){
    ngu_record *r = ngu_rec_new(NGU_REC_PROBE);
    if (!r) return 0;
    r->count = 0xFFFFu; r->vaddr = fbp;
    r->copy[0] = gamma_bits; r->copy[1] = (uint32_t)one_pass;
    return 1;
}
/* shadow1: the softening of a foot shadow (shadow_native.c -> ngx_shadow.inc):
 * count 0xFFFE (NGX_SHS_PROBE), the slot in vaddr. */
int ngu_shadow_record(unsigned slot, int ring){
    ngu_record *r = ngu_rec_new(NGU_REC_PROBE);
    if (!r) return 0;
    r->count = 0xFFFEu; r->vaddr = slot;
    r->copy[0] = (uint32_t)ring;
    return 1;
}
/* the palette mode libgu holds now (world_draw_native.c imports 8888 palettes only) */
void ngu_clut_mode_now(int *fmt,int *shift,int *mask,int *start){*fmt=ngu_T.clut_format;*shift=ngu_T.clut_shift;*mask=ngu_T.clut_mask;*start=ngu_T.clut_start;}
/* ---- RenderWare's own state writes (its PSP mesh pipeline) ---------------- */
#define G_RW_FLAGS    0x08CF8298u   /* bit 4: the pipeline leaves material colours alone */
#define G_RW_LIT      0x08D8B4C0u   /* the atomic is lit */
#define G_RW_AMBIENT  0x08D8D3F0u   /* the world's ambient light, RGBA 0..1 */
#define G_RW_TEXTURED 0x08D8B3FCu   /* the last mesh bound a texture */
static uint32_t ngu_r32(uint32_t a){ uint32_t v = 0; const void *p = psp_mem_ptr(a, 4); if (p) memcpy(&v, p, 4); return v; }
static uint32_t ngu_byte(float x){ x *= 255.0f; return x <= 0.0f ? 0u : x >= 255.0f ? 255u : (uint32_t)x; }
/* Mesh start (0896BCC8 static, 089534A8 skinned): the vertex colour drives
 * what `flags` says, ambient and specular material black, ambient light white. */
/* P63: tagged for the profiler (ngu_prof_tag, see below) */
static void ngu_rw_mesh_header_body(uint32_t flags);
void ngu_rw_mesh_header(uint32_t flags){ NGU_PROF(0xF0000002u, ngu_rw_mesh_header_body(flags)); }
static void ngu_rw_mesh_header_body(uint32_t flags){
    if (ngu_r32(G_RW_FLAGS) & 4u) return;
    ngu_material(1, 0); ngu_ambient(0xFFFFFFu, 1); ngu_material(3, 0);
    ngu_color_material((flags & 0xFu) >> 3);
}
/* A material (089671D0). Unlit: the ambient light carries the material colour
 * and the four lights are off. Lit: emissive is the material's ambient
 * coefficient times the world ambient, diffuse its diffuse coefficient, both
 * tinted by the material colour when `flags` has 0x40. */
/* P63: tagged for the profiler (ngu_prof_tag, see below) */
static void ngu_rw_material_body(uint32_t mat, uint32_t flags);
void ngu_rw_material(uint32_t mat, uint32_t flags){ NGU_PROF(0xF0000003u, ngu_rw_material_body(mat, flags)); }
static void ngu_rw_material_body(uint32_t mat, uint32_t flags){
#if SHO_FIX_LOAD1
    /* the material's +4 colour, +12 and +20 coefficients in one mapping, the
     * world ambient in another; a span not given whole reads as the old path */
    const uint8_t *m = psp_mem_ptr(mat + 4, 20);
    uint32_t rgba = 0; float amb = 0, dif = 0;
    if (m) { memcpy(&rgba, m, 4); memcpy(&amb, m + 8, 4); memcpy(&dif, m + 16, 4); }
    else { rgba = ngu_r32(mat + 4); amb = ngu_rf(mat + 12); dif = ngu_rf(mat + 20); }
#else
    const uint32_t rgba = ngu_r32(mat + 4);
#endif
    if (!ngu_r32(G_RW_LIT)) {
#if SHO_FIX_MATERIAL_PUT
        /* the two halves of each word land in one write: same bytes marked, the
         * block edited exactly when the word changes */
        NGU_PUT(NGU_BLK_LIGHT, ngu_L.light_ambient, rgba);
        NGU_PUT(NGU_BLK_LIGHT, ngu_L.emissive, 0u); NGU_PUT(NGU_BLK_LIGHT, ngu_L.ambient, 0xFFFFFFFFu);
#else
        ngu_ambient(rgba, 1); ngu_ambient(rgba >> 24, 2);
        ngu_material(0, 0); ngu_material(1, 0xFFFFFFu); ngu_material(4, 0xFF);
#endif
#if SHO_FIX_MATERIAL_PUT&&SHO_FIX_TOUCH_FAST
        ngu_set_enables(1u << NGU_LIGHTING, 0xFu << NGU_LIGHT0);
#else
        ngu_set_enable(NGU_LIGHTING, 1);
        for (int l = 0; l < 4; l++) ngu_set_enable(NGU_LIGHT0 + l, 0);
#endif
        return;
    }
#if SHO_FIX_LOAD1
    float em[4], df[4] = { dif, dif, dif, 1.0f }, wa[4];
    ngu_v3(G_RW_AMBIENT, wa); wa[3] = ngu_rf(G_RW_AMBIENT + 12u);
    for (int k = 0; k < 4; k++) em[k] = (k < 3 ? amb : 1.0f) * wa[k];
#else
    const float amb = ngu_rf(mat + 12), dif = ngu_rf(mat + 20);
    float em[4], df[4] = { dif, dif, dif, 1.0f };
    for (int k = 0; k < 4; k++) em[k] = (k < 3 ? amb : 1.0f) * ngu_rf(G_RW_AMBIENT + 4u * k);
#endif
    if (flags & 0x40u) for (int k = 0; k < 4; k++) { const float c = (float)(rgba >> (8 * k) & 0xFFu) / 255.0f; em[k] *= c; df[k] *= c; }
#if SHO_FIX_MATERIAL_PUT
    NGU_PUT(NGU_BLK_LIGHT, ngu_L.emissive, ngu_byte(em[0]) | ngu_byte(em[1]) << 8 | ngu_byte(em[2]) << 16);
    NGU_PUT(NGU_BLK_LIGHT, ngu_L.diffuse, ngu_byte(df[0]) | ngu_byte(df[1]) << 8 | ngu_byte(df[2]) << 16);
    NGU_PUT(NGU_BLK_LIGHT, ngu_L.light_ambient, (ngu_L.light_ambient & 0xFFFFFFu) | ngu_byte(em[3]) << 24);
#else
    ngu_material(0, ngu_byte(em[0]) | ngu_byte(em[1]) << 8 | ngu_byte(em[2]) << 16);
    ngu_material(2, ngu_byte(df[0]) | ngu_byte(df[1]) << 8 | ngu_byte(df[2]) << 16);
    ngu_ambient(ngu_byte(em[3]), 2);
#endif
}
/* Mesh end (089676A0): lighting off, texturing as the last mesh left it. */
void ngu_rw_mesh_end(void){
    ngu_set_enable(NGU_LIGHTING, 0);
    ngu_set_enable(NGU_TEXTURE_2D, ngu_r32(G_RW_TEXTURED) != 0);
}
/* P47: MatFX's UV transform (0894DBC8), the burning house's fire (its
 * CDynamicFire runs a UV animation into it every frame): texture-matrix
 * mapping of the UVs (TMAP 0xC0000101) and a TMATRIX of the matrix's first
 * two columns, the third 08CF8030 for x, y, z and 08CF8034 for w. 0894DCB0
 * turns mapping back to UV (0xC0000100). Both wrote only GE words, which the
 * native GU never read: the fire stood still. */
#define G_RW_UV_Z 0x08CF8030u
#define G_RW_UV_W 0x08CF8034u
uint64_t ngu_rw_uv_transforms;
void ngu_rw_uv_transform(uint32_t m){
    NGU_PUT(NGU_BLK_TEX, ngu_T.map_mode, 1); NGU_PUT(NGU_BLK_TEX, ngu_T.proj_mode, 1);
    ngu_m43 t;
    for (int r = 0; r < 4; r++) {
        t.r[r][0] = ngu_rf(m + 16u * r); t.r[r][1] = ngu_rf(m + 16u * r + 4u);
        t.r[r][2] = ngu_rf(r < 3 ? G_RW_UV_Z : G_RW_UV_W);
    }
    NGU_PUTN(NGU_BLK_VIEW, &ngu_V.texmtx, &t, sizeof t);
    ngu_rw_uv_transforms++;
}
void ngu_rw_uv_transform_end(void){ NGU_PUT(NGU_BLK_TEX, ngu_T.map_mode, 0); NGU_PUT(NGU_BLK_TEX, ngu_T.proj_mode, 1); }
/* P49: MatFX's atomic start (0894DF94; skinned 08952074 is the mesh header
 * above). When its first mesh has no prebuilt list it writes the mesh header
 * as GE words: ambient and specular material black, ambient light white,
 * material colours from the vertex colour for prelit geometry. The native GU
 * kept the last mesh's update instead: the burning house's fire sheets,
 * prelit with vertex alpha 0..255, lost their soft edges whenever the mesh
 * before them was not prelit (P48: upd=0, va=0..255), i.e. from some angles. */
/* P63: tagged for the profiler (ngu_prof_tag, see below) */
static void ngu_rw_matfx_header_body(uint32_t atomic, uint32_t flags);
void ngu_rw_matfx_header(uint32_t atomic, uint32_t flags){ NGU_PROF(0xF0000004u, ngu_rw_matfx_header_body(atomic, flags)); }
static void ngu_rw_matfx_header_body(uint32_t atomic, uint32_t flags){
    if (ngu_r32(atomic + 0x20u)) return;
    ngu_material(1, 0); ngu_ambient(0xFFFFFFu, 1); ngu_material(3, 0);
    ngu_color_material((flags & 0xFu) >> 3);
}
/* sceGuClear (08981248): the colour, stencil and depth sceGuClearColor,
 * sceGuClearStencil and sceGuClearDepth left in libgu's context. */
void ngu_clear_from_game(uint32_t flags){
    const uint32_t *g = (const uint32_t *)psp_mem_ptr(0x08D8BAB4u, 12);
    ngu_clear(flags, g ? g[0] : 0, g ? g[2] : 0, g ? g[1] : 0);
}
/* sceGuCallList (08982C74). */
/* A flashlight marker (flash293.c), where the game reached it. */
/* s1c: the cloud subsystem's fog-mask layer (cloud_native.c). The game drew
 * it as Im3D sprites into the mask target with the field's raster bound;
 * ngx's fog pass opens at the first record into the mask (and swallows them)
 * and draws the sprites of the SPRITES marker with the marker's texture,
 * world and view. Without the game's Im3D, ngu_cloud_mask_field records an
 * empty draw into the current target (the mask; it opens the pass and draws
 * nothing otherwise) and gives the next SPRITES marker the field's raster,
 * an identity world and plain uv (as the Im3D node) on a copy of the state. */
static void ngu_tex_words_into(ngu_texture *T, const uint32_t *w, unsigned n);
static uint32_t ngu_mask_words[32]; static unsigned ngu_mask_nwords; static int ngu_mask_pending;
void ngu_cloud_mask_field(const uint32_t *tex_words, unsigned n){
    ngu_record *r = ngu_rec_new(NGU_REC_DRAW);
    if (r) { r->prim = 6; r->vtype = 0x0011FFu; r->count = 0; r->vaddr = r->iaddr = 0; }
    if (n > 32u) n = 32u;
    memcpy(ngu_mask_words, tex_words, n * sizeof *tex_words); ngu_mask_nwords = n; ngu_mask_pending = 1;
}
void ngu_light_mark(unsigned kind, unsigned slot){
    if (ngu_mask_pending && kind == 6u) {   /* SHO_FLASH293_SPRITES */
        ngu_mask_pending = 0;
        const ngu_xform keep_x = ngu_X; const ngu_texture keep_t = ngu_T; const ngu_raster keep_r = ngu_R;
        static const ngu_m43 identity = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        ngu_X.world = identity;
        ngu_tex_words_into(&ngu_T, ngu_mask_words, ngu_mask_nwords);
        ngu_T.func = 0; ngu_T.alpha = 1; ngu_T.min_filter = ngu_T.mag_filter = 1; ngu_T.map_mode = 0;
        ngu_T.uv_scale[0] = ngu_T.uv_scale[1] = 1.0f; ngu_T.uv_off[0] = ngu_T.uv_off[1] = 0.0f;
        if (ngu_mask_nwords) ngu_R.enable |= 1u << NGU_TEXTURE_2D; else ngu_R.enable &= ~(1u << NGU_TEXTURE_2D);
        ngu_edit(NGU_BLK_XFORM); ngu_edit(NGU_BLK_TEX); ngu_edit(NGU_BLK_RASTER);
        ngu_record *r = ngu_rec_new(NGU_REC_LIGHT);
        if (r) { r->vtype = kind; r->vaddr = slot; }
        ngu_X = keep_x; ngu_T = keep_t; ngu_R = keep_r;
        ngu_edit(NGU_BLK_XFORM); ngu_edit(NGU_BLK_TEX); ngu_edit(NGU_BLK_RASTER);
        return;
    }
    ngu_record *r = ngu_rec_new(NGU_REC_LIGHT);
    if (!r) return;
    r->vtype = kind; r->vaddr = slot;
}
/* P63: tagged for the profiler (ngu_prof_tag, see below) */
static void ngu_call_list_body(uint32_t list);
void ngu_call_list(uint32_t list){ NGU_PROF(0xF0000005u, ngu_call_list_body(list)); }
/* fmv2 (KNOWN_BUGS B1, white glyph squares over a movie): the GE runs a
 * called list's state words, so after the CALL it holds what the callee
 * left. ngu kept the state of the CPU's call order instead. The screen copy
 * (built once at boot, called by every swap 08982FCC; REA 08983FF4 builds it:
 * TexFunc(3,0), sprites, TexFunc(0,1), sceGuFinish) leaves TexFunc(0,1) on
 * the GE every frame; the game's 2D (menus, subtitles, the CLUT4 font with
 * its alpha ramp) relies on that and sets no TexFunc. A movie frame sets
 * none of its own, so ngu still held an old (0,0): tcc=0, the glyphs'
 * alpha ignored, white quads (fab49 OVERLAY: tex 0930DA90 fmt=4, 21334 of
 * 21846 texels alpha 0, func=0 tcc=0). Now the bytes the callee set take
 * its exit values here. The list recorded just before this one (the frame
 * list the direct list calls after the screen copy) is skipped: the CPU
 * state already continues from its end, and on the GE the next screen copy
 * runs after it, before the next frame list. */
static uint64_t ngu_exit_calls, ngu_exit_changed; static unsigned ngu_exit_lines;
static void ngu_call_exit(const ngu_list *C){
    ngu_list *L = ngu_Lp;
    const int func0 = ngu_T.func, tcc0 = ngu_T.alpha;
    int any = 0;
    for (int b = 0; b < NGU_BLKS; b++) {
        if (C->touch_hi[b] <= C->touch_lo[b]) continue;
        uint8_t *cur = (uint8_t *)NGU_CUR[b];
        const uint8_t *m = C->touch + NGU_OFF[b], *x = C->exit_state + NGU_OFF[b];
        int changed = 0;
        for (unsigned i = C->touch_lo[b]; i < C->touch_hi[b]; i++) {
            if (!m[i]) continue;
            const uint8_t v = (uint8_t)((cur[i] & ~m[i]) | (x[i] & m[i]));
            if (v != cur[i]) { if (!changed) { ngu_edit(b); changed = 1; } cur[i] = v; }
            if (L && !L->finished) L->touch[NGU_OFF[b] + i] |= m[i];   /* the caller's callers see it too */
        }
        if (L && !L->finished) {
            if (C->touch_lo[b] < L->touch_lo[b]) L->touch_lo[b] = C->touch_lo[b];
            if (C->touch_hi[b] > L->touch_hi[b]) L->touch_hi[b] = C->touch_hi[b];
        }
        any |= changed;
    }
    ngu_exit_calls++; ngu_exit_changed += any != 0;
    if ((ngu_T.func != func0 || ngu_T.alpha != tcc0) && ngu_exit_lines < 12) {
        ngu_exit_lines++;
        fprintf(stderr, "NGU CALL_EXIT list=%08X caller=%08X tex_func=%d tcc=%d -> tex_func=%d tcc=%d calls=%llu changed=%llu\n",
                (unsigned)C->base, L ? (unsigned)L->base : 0u, func0, tcc0, ngu_T.func, ngu_T.alpha,
                (unsigned long long)ngu_exit_calls, (unsigned long long)ngu_exit_changed);
    }
}
static void ngu_call_list_body(uint32_t list){
    ngu_record *r = ngu_rec_new(NGU_REC_CALL);
    if (r) { r->vaddr = list & 0x0FFFFFFFu; ngu_stats[7]++; }
    const ngu_list *C = ngu_list_find(list & 0x0FFFFFFFu);
    if (C && C != ngu_Lp && C != ngu_prev_list && C->has_exit) ngu_call_exit(C);
}
/* Append list L to the frame, its calls expanded. P1: the records keep
 * pointing into L's arena, which the frame pins until the executor is done. */
static int ngu_expand(ngu_frame *P, const ngu_list *L, int depth){
    if (!L->arena) { ngu_stats[4]++; return 0; }
    if (!ngu_frame_pins(P, L->arena)) { if (P->npins == NGU_PINS) { ngu_stats[4]++; return 0; } P->pins[P->npins++] = L->arena; }
#ifdef SHO_BENCH_REC
    if (L->rec_tag > P->tag) P->tag = L->rec_tag;
#endif
    for (uint32_t i = 0; i < L->n; i++) {
        const ngu_record *r = &L->rec[i];
        if (r->kind == NGU_REC_CALL) {
            const ngu_list *C = ngu_list_find(r->vaddr);
            if (C && C != L && depth < 4) { if (!ngu_expand(P, C, depth + 1)) return 0; } else ngu_stats[8]++;
            continue;
        }
        if (P->n >= P->cap) { ngu_stats[4]++; return 0; }
        P->rec[P->n++] = *r;
    }
    return 1;
}
/* At sceGuStart of the direct list, on the game's drawing thread (the only
 * one that records): the direct list it last built, with the frame list and
 * the screen copy it calls, goes to the executor. While the executor still
 * has a frame, this one is dropped. */
static int ngu_frame_extent(const ngu_list *L,int depth,uint64_t *bytes,uint64_t *records){
    if(!L->arena||L->overflow)return 0;
    *bytes+=(L->used+15ull)&~15ull;*records+=L->n;
    for(unsigned i=0;i<L->n;i++)if(L->rec[i].kind==NGU_REC_CALL){
        const ngu_list *C=ngu_list_find(L->rec[i].vaddr);
        if(C&&C!=L&&depth<4&&!ngu_frame_extent(C,depth+1,bytes,records))return 0;
    }
    return *bytes<=(16u<<20)&&*records<=8192;
}
/* P88 (Claude, 2026-10-31): the white screens (menu, loading, the burning
 * house). The loading screen copies the screen into 04170000 once and then,
 * every frame, builds the picture from it (scene minus 04170000 squared, plus
 * grain; 088F469C). When the executor was still busy, a newer frame replaced
 * the waiting one; when the dropped one held that copy, 04170000 stayed
 * empty (P86/P87: TEX_NO_TARGET 04170000 on exactly the white frames, a drop
 * just before each) and the grain added up to white. A waiting frame that
 * writes 04170000 is kept; a newer one that does not is dropped instead. */
/* bug56: 2 when the frame holds a screen grab into a RAM image (it is taken
 * once; a dropped grab leaves the inventory's status box without a picture),
 * 1 when it writes 04170000, else 0. A waiting frame is kept over a newer one
 * that ranks lower. */
static int ngu_frame_writes_417(const ngu_frame *F){
    int writes = 0;
    for (uint32_t i = 0; i < F->n; i++) {
        const ngu_record *r = &F->rec[i];
        if (r->kind == NGU_REC_COPY && (r->copy[0] & NGU_COPY_TO_RAM)) return 2;
        if (writes) continue;
        if (r->kind == NGU_REC_COPY) { if (((r->copy[10] & 0x1FFFFFu) >> 16) == 0x17u) writes = 1; continue; }
        if (r->kind != NGU_REC_DRAW && r->kind != NGU_REC_CLEAR) continue;
        const ngu_raster *ra = r->blk[NGU_BLK_RASTER];
        if (ra && (ra->fbp & 0x1FFFFFu) == 0x170000u) writes = 1;
    }
    return writes;
}
static uint64_t ngu_kept_417;
#if SHO_VRW
/* N2 dev builds: the Vita RenderWare driver draws. What the old libgu hooks still
 * record is never published to the GE executor: the native ShowRaster counts it
 * per record kind and drops it every frame (ngu_vrw_frame_drop). */
static uint64_t ngu_vrw_unpublished;
void ngu_vrw_frame_drop(uint64_t kinds[8]){
    ngu_list_ensure();
#ifdef SHO_NGU_TIMERS
    ngu_phase_report();   /* vrw83d: the subtree timers' report once a driver frame (nothing is published under the driver) */
#endif
    for (uint32_t i = 0; i < ngu_F.n; i++) kinds[ngu_F.rec[i].kind & 7u]++;
    static uint32_t callers_frames;
    if (++callers_frames % 300u == 0u) ngu_vrw_callers_flush("frames300");   /* vrw51: the old path's callers since the last print */
    ngu_F.n = 0; ngu_F.used = 0; ngu_F.overflow = 0;
    for (int b = 0; b < NGU_BLKS; b++) ngu_frozen[b] = NULL;   /* frozen state blocks lived in the dropped arena */
    ngu_grave_sweep();   /* vrw8: images and vertex copies evicted from the caches are freed after a publication; nothing is
                            published here, so without this sweep they were never freed (vrw7f: 60 MB in 26 s, the Vita's heap ran out) */
}
uint64_t ngu_vrw_unpublished_frames(void){ return ngu_vrw_unpublished; }
#endif
static void ngu_frame_publish_root(const ngu_list *root){
    if (!root || !root->n) return;
#if SHO_VRW
    ngu_vrw_unpublished++; return;
#endif
    ngu_phase_report();
    ngu_stats[5]++;
    /* P1: build into the frame neither held by the executor nor waiting. */
    ngu_pub_take();
    ngu_frame *held = atomic_load_explicit(&ngu_ready,memory_order_acquire), *P = NULL;
    for (unsigned i = 0; i < 3 && !P; i++) if (&ngu_pubs[i] != held && &ngu_pubs[i] != ngu_waiting) P = &ngu_pubs[i];
    ngu_pub_give();
    if (!P->rec) {
        P->cap = 8192; P->rec = malloc(P->cap * sizeof *P->rec);
        if (!P->rec) return;
    }
    uint64_t bytes=0,records=0;
    /* Never publish a partial frame, or a state block borrowed after an
     * allocation failure. */
    if(!ngu_frame_extent(root,0,&bytes,&records)){ngu_stats[4]++;return;}
    P->n = 0; P->used = 0; P->npins = 0;
#ifdef SHO_BENCH_REC
    P->tag = 0;
#endif
    if (!ngu_expand(P, root, 0)) return;
    P->mem_serial = psp_mem_write_serial();
    __sync_synchronize();
    ngu_pub_take();
    if (!atomic_load_explicit(&ngu_ready,memory_order_acquire)) atomic_store_explicit(&ngu_ready,P,memory_order_release);
    else if (ngu_waiting && ngu_frame_writes_417(ngu_waiting) > ngu_frame_writes_417(P)) {   /* P88: the newer one is dropped (bug56: a grab outranks a 04170000 write) */
        ngu_stats[6]++;
        if (ngu_kept_417++ < 20) fprintf(stderr, "NGU KEEP417 waiting frame kept (writes 04170000), newer dropped n=%llu\n", (unsigned long long)ngu_kept_417);
    }
    else { if (ngu_waiting) ngu_stats[6]++; else ngu_stats[10]++; ngu_waiting = P; }   /* a newer frame replaces the waiting one */
    ngu_pub_give();
    atomic_fetch_add_explicit(&ngu_published_serial,1,memory_order_release);
#ifdef NGU_PROBE
    NGU_PROBE(P);   /* lockstep: inspects and takes the frame */
#endif
    if (__builtin_expect(ngu_frame_hook != NULL, 0)) ngu_frame_hook();   /* NRW: modes 1-3 only */
}
/* The executor's side. */
const ngu_record *ngu_ready_records(uint32_t *n){ ngu_frame *f = atomic_load_explicit(&ngu_ready,memory_order_acquire); *n = f ? f->n : 0; return f ? f->rec : NULL; }
uint64_t ngu_ready_mem_serial(void){ ngu_frame *f = atomic_load_explicit(&ngu_ready,memory_order_acquire); return f ? f->mem_serial : 0; }
#ifdef SHO_BENCH_REC
/* Bench F1 recorder (sho_bench_rec.c, bench/sho_rec_n2.h): while it records,
 * its hooks note the frame's tag on the list being recorded (game thread, the
 * only recording thread); the published frame carries the newest tag of its
 * lists, so the renderer's N2 capture knows which recorded frame it executes,
 * exactly, also when a frame is dropped. Without a recording nothing calls
 * ngu_rec_note and every tag stays 0. */
void ngu_rec_note(uint32_t tag){ if (ngu_Lp && tag > ngu_Lp->rec_tag) ngu_Lp->rec_tag = tag; }
uint32_t ngu_ready_tag(void){ ngu_frame *f = atomic_load_explicit(&ngu_ready,memory_order_acquire); return f ? f->tag : 0; }
#endif
void ngu_frame_done(void){   /* P1: the waiting frame, if any, becomes the executor's */
    ngu_pub_take();
    atomic_store_explicit(&ngu_ready,ngu_waiting,memory_order_release); ngu_waiting = NULL;
    ngu_pub_give();
}
/* fab44b: 1 while a published frame still waits for the executor (the renderer is behind). */
int ngu_render_behind(void){
    ngu_pub_take();
    const int behind = ngu_waiting != NULL;
    ngu_pub_give();
    return behind;
}
/* sceGuStart (089831CC): recording moves to this list. */
/* P63: tagged for the profiler (ngu_prof_tag, see below) */
static void ngu_start_body(int cid, uint32_t list, int words);
void ngu_start(int cid, uint32_t list, int words){ NGU_PROF(0xF0000006u, ngu_start_body(cid, list, words)); }
/* P91: the direct list is published as soon as the game moves on to the next
 * frame list (sceGuStart with cid 1, 089817CC), while the list it calls is
 * still the one just finished. Publishing only at the next direct list let a
 * second presenting thread (the loading screen, 088F4DAC) re-record that list
 * first: P89 ran two loading frames before the one that copies the menu, the
 * copy came out black and the menu did not fade (sometimes it did). */
static int ngu_direct_open; static uint32_t ngu_direct_base;
static void ngu_start_body(int cid, uint32_t list, int words){
    const uint32_t base = list & 0x0FFFFFFFu;
    if (cid != 0 && ngu_direct_open) { ngu_direct_open = 0; ngu_frame_publish_root(ngu_list_find(ngu_direct_base)); }
    if (cid == 0) { if (ngu_direct_open) ngu_frame_publish_root(ngu_list_find(base)); ngu_direct_open = 0; }
    ngu_list_switch(base, words);
    if (cid != 0) return;
    ngu_direct_open = 1; ngu_direct_base = base;
    ngu_grave_sweep();   /* P2: the re-recorded direct list no longer points at old pixels */
    /* libgu's context draw buffer (sceGuDrawBuffer), restored on every direct list */
    const uint32_t *c = (const uint32_t *)psp_mem_ptr(0x08D8BA58u, 12);
    if (c && c[1]) ngu_draw_buffer((int)c[0], c[2], c[1]);
}

const ngu_record *ngu_records(uint32_t *n){ ngu_list_ensure(); *n = ngu_F.n; return ngu_F.rec; }
const void *ngu_current(int blk){ return NGU_CUR[blk]; }

/* s1b (Fable, 2026-11-02): a particle batch (ptx_batch.h) of the particle
 * subsystem, placed where the game drew the set. The texture descriptor is
 * the raster's words applied to a copy of the current texture state (the CLUT
 * mode is the GU's); the game's state itself is not touched. ngx draws the
 * batch with its own GXM pass (ngx_ptx.inc). */
static void ngu_tex_words_into(ngu_texture *T, const uint32_t *w, unsigned n){
    for (unsigned i = 0; i < n; i++) {
        const uint32_t c = w[i] >> 24, p = w[i] & 0xFFFFFFu;
        if (c >= 0xA0 && c <= 0xA7) T->addr[c - 0xA0] = (T->addr[c - 0xA0] & 0x0F000000u) | p;
        else if (c >= 0xA8 && c <= 0xAF) { T->addr[c - 0xA8] = (T->addr[c - 0xA8] & 0xFFFFFFu) | (p >> 16 & 0xFu) << 24; T->bw[c - 0xA8] = p & 0xFFFFu; }
        else if (c >= 0xB8 && c <= 0xBF) { T->w[c - 0xB8] = (int)(p & 0xF); T->h[c - 0xB8] = (int)(p >> 8 & 0xF); }
        else switch (c) {
        case 0xB0: T->clut_addr = (T->clut_addr & 0x0F000000u) | p; break;
        case 0xB1: T->clut_addr = (T->clut_addr & 0xFFFFFFu) | (p >> 16 & 0xFu) << 24; break;
        case 0xC4: T->clut_blocks = (int)p; break;
        case 0xC2: T->swizzle = (int)(p & 1); T->clut_multi = (int)(p >> 8 & 1); T->levels = (int)(p >> 16 & 7); break;
        case 0xC3: T->format = (int)(p & 0xF); break;
        }
    }
}
uint64_t ngu_ptx_records;
static int ngu_ptx_record_body(const uint32_t *tex_words, unsigned tex_count, const void *payload, uint32_t bytes){
    if (!payload || !bytes) return 0;
    ngu_list_ensure();
    ngu_record *r = ngu_rec_new(NGU_REC_PTX);
    if (!r) return 0;
    const uint32_t tb = (sizeof(ngu_texture) + 15u) & ~15u, need = tb + ((bytes + 15u) & ~15u);
    if (!ngu_image_reserve(need)) { ngu_F.overflow = 1; ngu_stats[4]++; return 0; }
    uint8_t *dst = ngu_F.arena + ngu_F.used;
    ngu_texture T = ngu_T;
    if (tex_count) ngu_tex_words_into(&T, tex_words, tex_count);
    memcpy(dst, &T, sizeof T); memcpy(dst + tb, payload, bytes);
    r->vertex_data = dst; r->vertex_bytes = tb + bytes; ngu_F.used += need;
    r->vaddr = r->iaddr = 0; r->count = 0;
    ngu_ptx_records++;
    return 1;
}
int ngu_ptx_record(const uint32_t *tex_words, unsigned tex_count, const void *payload, uint32_t bytes){
    int ok = 0;
    NGU_PROF(0xF0000001u, ok = ngu_ptx_record_body(tex_words, tex_count, payload, bytes));
    return ok;
}

/* ---- NRW (WP0, 2026-11-07): native emitters (nrw.h) -------------------------
 * A native unit records draws with its own copy of the five blocks instead of
 * calling the libgu setters; the records are the ones ngu_draw_array makes of
 * the same state and streams: same gates, payload rules, texture capture and
 * stats. Nothing below runs unless an NRW unit calls it. */
void (*ngu_frame_hook)(void);
uint64_t ngu_emit_stats[4];   /* emitted, gated, rejected, payload failures */
int ngu_emit_check(const nrw_draw *d,const void **indices,uint32_t *vertex_bytes,uint32_t *index_bytes){
    if(indices)*indices=NULL;
    if(vertex_bytes)*vertex_bytes=0;
    if(index_bytes)*index_bytes=0;
    if(!d||d->prim>7u||!d->count||!(d->vaddr&0x0FFFFFFFu))return 0;
    const uint32_t vt=d->vtype&0xFFFFFFu;const unsigned idx=vt>>11&3u;
    if(idx==3u)return 0;
    const uint32_t ib=idx?(uint32_t)d->count*(idx==1u?1u:2u):0u;
    const unsigned stride=ngu_payload_stride(vt);
    if(!stride)return 0;
    const void *ip=NULL;
    if(ib){
        if(d->isrc==NRW_SRC_HOST){if(!d->indices||d->index_bytes!=ib)return 0;ip=d->indices;}
        else if(d->isrc==NRW_SRC_GUEST&&(ip=psp_mem_ptr(d->iaddr&0x0FFFFFFFu,ib))!=NULL){}
        else return 0;
    }
    const uint64_t nv=ib?(uint64_t)ngu_payload_max_index(ip,d->count,idx)+1u:(uint64_t)d->count;
    const uint64_t vb=nv*stride;
    if(vb>UINT32_MAX)return 0;
    if(d->vsrc==NRW_SRC_GUEST){
        if(ib&&d->isrc!=NRW_SRC_GUEST)return 0;
        if(!psp_mem_ptr(d->vaddr&0x0FFFFFFFu,(uint32_t)vb))return 0;
    }else if(d->vsrc==NRW_SRC_HOST){
        if(!d->vertices||!d->vertex_bytes||d->vertex_bytes%stride||d->vertex_bytes<vb)return 0;   /* whole vertices, every one referenced */
    }else return 0;
    if(indices)*indices=ip;
    if(vertex_bytes)*vertex_bytes=(uint32_t)vb;
    if(index_bytes)*index_bytes=ib;
    return 1;
}
/* A block of an emitted record: the previous emit's copy while clean or equal,
 * the frozen current block when equal to it, else a new arena copy. */
static const void *ngu_emit_block(int b,const void *src,uint32_t dirty){
    const void *last=ngu_emit_last[b];
    if(last&&(!(dirty>>b&1u)||!memcmp(last,src,NGU_SIZE[b])))return last;
    if(!memcmp(NGU_CUR[b],src,NGU_SIZE[b])){
        const void *p=ngu_freeze(b);
        if(p!=NGU_CUR[b])ngu_emit_last[b]=p;   /* a borrowed block (overflow) is never shared */
        return p;
    }
    const uint32_t n=(NGU_SIZE[b]+15u)&~15u;
    if(!ngu_image_reserve(n)){ngu_F.overflow=1;ngu_stats[4]++;return NGU_CUR[b];}
    void *p=ngu_F.arena+ngu_F.used;ngu_F.used+=n;
    memcpy(p,src,NGU_SIZE[b]);ngu_stats[3]++;
    return ngu_emit_last[b]=p;
}
static int ngu_emit_draw_body(const nrw_draw *d,const nrw_state *s,uint32_t dirty){
    const void *ip;uint32_t vb,ib;
    if(!ngu_emit_check(d,&ip,&vb,&ib)){
        if(ngu_emit_stats[2]++<8)fprintf(stderr,"NGU EMIT rejected prim=%u vtype=%08X count=%u vaddr=%08X iaddr=%08X vsrc=%u isrc=%u bytes=%u/%u\n",
            d?(unsigned)d->prim:0u,d?(unsigned)d->vtype:0u,d?(unsigned)d->count:0u,d?(unsigned)d->vaddr:0u,d?(unsigned)d->iaddr:0u,
            d?(unsigned)d->vsrc:0u,d?(unsigned)d->isrc:0u,d?(unsigned)d->vertex_bytes:0u,d?(unsigned)d->index_bytes:0u);
        return NGU_EMIT_FAIL;
    }
    if(!ngu_draw_gate(d->prim,d->vtype,d->count)){ngu_emit_stats[1]++;return NGU_EMIT_GATED;}
    ngu_list_ensure();
    if(ngu_F.n>=ngu_F.cap){ngu_F.overflow=1;ngu_stats[4]++;return NGU_EMIT_FAIL;}
    ngu_record *r=&ngu_F.rec[ngu_F.n++];
    memset(r,0,sizeof *r);r->kind=NGU_REC_DRAW;
    const void *const src[NGU_BLKS]={&s->x,&s->v,&s->l,&s->t,&s->r};
    for(int b=0;b<NGU_BLKS;b++)r->blk[b]=ngu_emit_block(b,src[b],dirty);   /* r is in the list: a growing arena relocates it */
    if(ngu_grab_on)r->copy[0]=NGU_GRAB_MARK;
    r->prim=(uint8_t)(d->prim&7u);r->vtype=d->vtype&0xFFFFFFu;r->count=d->count;
    r->vaddr=d->vaddr&0x0FFFFFFFu;r->iaddr=d->iaddr&0x0FFFFFFFu;
    if(d->vsrc==NRW_SRC_GUEST)ngu_guest_payload(r,d->count,d->vtype,d->vaddr);
    else{
        const int shared=d->vertex_version!=0;
        const uint64_t need=(((uint64_t)ib+15u)&~15ull)+(shared?0u:(((uint64_t)vb+15u)&~15ull));
        if(need>UINT32_MAX||!ngu_image_reserve((uint32_t)need)){
            r->count=0;ngu_F.overflow=1;ngu_stats[4]++;ngu_emit_stats[3]++;
            fprintf(stderr,"NGU EMIT payload rejected vaddr=%08X bytes=%u used=%u cap=%u\n",(unsigned)d->vaddr,(unsigned)vb,ngu_F.used,ngu_F.arena_cap);
        }else{
            if(shared){r->vertex_data=d->vertices;r->vertex_version=d->vertex_version;}
            else{uint8_t *p=ngu_F.arena+ngu_F.used;memcpy(p,d->vertices,vb);ngu_F.used+=(vb+15u)&~15u;r->vertex_data=p;}
            r->vertex_bytes=vb;r->index_bytes=ib;
            if(ib){uint8_t *p=ngu_F.arena+ngu_F.used;memcpy(p,ip,ib);ngu_F.used+=(ib+15u)&~15u;r->index_data=p;}
        }
    }
    if(r->count&&!ngu_capture_texture(r)){
        ngu_F.overflow=1;ngu_stats[4]++;
        fprintf(stderr,"NGU TEXTURE snapshot rejected addr=%08X\n",
            (unsigned)((const ngu_texture*)r->blk[NGU_BLK_TEX])->addr[0]);
    }
    ngu_stats[0]++;
    if(!r->count)return NGU_EMIT_FAIL;
    ngu_emit_stats[0]++;
    return NGU_EMIT_OK;
}
int ngu_emit_draw(const nrw_draw *d,const nrw_state *s,uint32_t dirty){
    int rc=NGU_EMIT_FAIL;
    NGU_PROF(0xF0000001u,rc=ngu_emit_draw_body(d,s,dirty));   /* a draw: the draw's bucket */
    return rc;
}
void ngu_state_snapshot(nrw_state *s,uint8_t *touch,int *touch_live){
    for(int b=0;b<NGU_BLKS;b++)memcpy((uint8_t*)s+NGU_OFF[b],NGU_CUR[b],NGU_SIZE[b]);
    const ngu_list *L=ngu_Lp;const int live=L&&!L->finished;
    if(touch){if(live)memcpy(touch,L->touch,sizeof L->touch);else memset(touch,0,sizeof(nrw_state));}
    if(touch_live)*touch_live=live;
}
void ngu_state_apply(const nrw_state *s,const uint8_t *touch){
    for(int b=0;b<NGU_BLKS;b++){
        const uint8_t *src=(const uint8_t*)s+NGU_OFF[b];
        if(memcmp(NGU_CUR[b],src,NGU_SIZE[b])){ngu_edit(b);memcpy(NGU_CUR[b],src,NGU_SIZE[b]);}
    }
    ngu_list *L=ngu_Lp;
    if(!touch||!L||L->finished)return;   /* after sceGuFinish the GE never sees the words */
    for(int b=0;b<NGU_BLKS;b++){
        const uint8_t *m=touch+NGU_OFF[b];uint8_t *t=L->touch+NGU_OFF[b];
        unsigned lo=0xFFFFu,hi=0;
        for(unsigned i=0;i<NGU_SIZE[b];i++)if(m[i]){t[i]|=m[i];if(i<lo)lo=i;hi=i+1u;}
        if(hi){if(lo<L->touch_lo[b])L->touch_lo[b]=(uint16_t)lo;if(hi>L->touch_hi[b])L->touch_hi[b]=(uint16_t)hi;}
    }
}
ngu_mark ngu_list_mark(void){
    const ngu_list *L=ngu_Lp;
    const ngu_mark m={L,L?L->base:0u,L?L->n:0u,ngu_list_epoch};
    return m;
}
const ngu_record *ngu_list_since(const ngu_mark *m,uint32_t *n){
    *n=0;
    if(!m||!m->list||m->list!=(const void*)ngu_Lp||m->epoch!=ngu_list_epoch||ngu_Lp->n<m->n)return NULL;
    *n=ngu_Lp->n-m->n;
    return ngu_Lp->rec+m->n;
}
void ngu_gates(ngu_gate *g){
    memset(g,0,sizeof *g);
    g->in_clear=ngu_in_clear!=0;g->grab_on=ngu_grab_on!=0;
#if SHO_FIX_MASK_DRAW_SKIP
    g->mask_scope=ngu_mask_scope!=0;g->mask_open=ngu_mask_kept!=ngu_publication_serial();
#endif
}
void ngu_payload_retire(void *p){ if(p)ngu_grave_bury(p); }
