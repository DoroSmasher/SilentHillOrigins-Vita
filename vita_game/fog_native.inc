/* The street fog, native (2026-11-15). Included by vrw_game_fog.inc, which hands it plain values:
 * each field's parameters, the camera, the player's position, the time step and the lamp. Nothing
 * here touches the game; the fog keeps its own state and draws through the driver's interface
 * (render states, Im3D world triangles, effect passes), so it goes to another platform with it.
 *
 * The effect: around the player float two layers of cloud puffs per field. Layer A builds a grey
 * mask (how much fog each screen point sees); the picture is then mixed towards the fog colour by
 * the mask. Layer B are puffs drawn on the picture where the lamp's cone lights them. The puffs
 * drift on a slowly turning current, bob on a smooth noise, may fall, and wrap around the player.
 *
 * Drawing: every puff is a quad facing the camera (its four corners along the camera's right and up
 * axes), textured with the field's cloud texture, added (one + one). The mask is a small target with
 * its own depth buffer (not tested: the mask counts every puff); layer B is depth tested against the
 * picture. A field without its texture yet is not drawn.
 *
 * On purpose different from the PSP game: the mask is FOGN_MASK_W x FOGN_MASK_H (the game's was
 * 256 x 160), the noise is our own (smooth, mean 0), the composite is one draw. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FOGN_MASK_W 128u
#define FOGN_MASK_H 80u
#define FOGN_FIELDS 16u
#define FOGN_MAX 8192u              /* puffs a layer at most */
#define FOGN_BATCH 1024u            /* puffs an Im3D transform */
#define FOGN_NOISE 64u

typedef struct {
    uint32_t na, nb;                                           /* puffs of layer A, B */
    float radius_a, height, bright_a, band_a, size_a;          /* A: half the square's side, layer height, grey, fade band, puff size */
    float radius_b, height_b, bright_b, band_b, size_b;        /* B (radius_b is also the lamp's reach) */
    float drift_speed, drift_turn, wind_speed, wind_turn, fall, noise;
    int follow;                                                /* the field moves up and down with the player */
    float own_y;                                               /* the field's height when it does not follow */
    vrw_id texture;                                            /* 0: none yet */
} fogn_params;
typedef struct { float m[16]; float near_z; } fogn_view;      /* camera: right, up, at, position rows; near plane */
typedef struct { float dt, player[3]; int has_player; } fogn_step;

typedef struct { float x, y, z; } fogn_puff;
typedef struct {
    int used;
    fogn_params p;
    fogn_puff *a, *b; uint32_t na, nb;   /* as seeded */
    float seeded_ra, seeded_rb, seeded_h;
    float ox, oz, turn, wind;            /* the current's offset, its direction, the wind's direction */
    float ref_y, base_y; int ref_set;
} fogn_field;

static fogn_field FG[FOGN_FIELDS];
static float FNZ[FOGN_NOISE * FOGN_NOISE]; static int fnz_ok;
static uint32_t fogn_rng = 0x2545F491u;
static struct { uint64_t updates, puffs, seeds, mask_calls, mask_puffs, lit_calls, lit_puffs, lit_no_lamp, no_texture, composites, only, refused; } FN;
/* vrw85 (A2) A/B: FOGN_AB 1 = 300 shown frames the old mask build (phase "old"), 300 the new one
 * (phase "new"), each timed on the game thread (VRW FOGAB); 0 = the new build always.
 * FOGN_STATS 1 = every 32nd mask the drawn puffs' sizes on the mask and greys (VRW FOGS; outside
 * the fog's timing, ~0.02 ms a frame on average). */
#ifndef FOGN_AB
#define FOGN_AB 0
#endif
#ifndef FOGN_STATS
#define FOGN_STATS 1
#endif
enum { FAB_UPD, FAB_MASK, FAB_BUILD, FAB_WAIT, FAB_FLUSH, FAB_LIT, FAB_COMP, FAB_N };
static struct { uint64_t us[FAB_N], frames; } FAB[2];
static unsigned fogn_ab_new(void){ return FOGN_AB ? (unsigned)((vrw_frames_shown() / 300u) & 1u) : 1u; }
static void fogn_ab_add(unsigned slot, uint64_t us){ FAB[fogn_ab_new()].us[slot] += us; }

static float fogn_rand(void){ uint32_t x = fogn_rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; fogn_rng = x; return (float)(x >> 8) * (1.0f / 16777216.0f); }
/* value noise: a periodic grid of random values in -1..1, bilinear between them */
static void fogn_noise_init(void){
    for (unsigned i = 0; i < FOGN_NOISE * FOGN_NOISE; i++) FNZ[i] = fogn_rand() * 2.0f - 1.0f;
    fnz_ok = 1;
}
static float fogn_noise(float x, float y){
    const float fx = floorf(x), fy = floorf(y), tx = x - fx, ty = y - fy;
    const unsigned i0 = (unsigned)(int32_t)fx & (FOGN_NOISE - 1u), j0 = (unsigned)(int32_t)fy & (FOGN_NOISE - 1u);
    const unsigned i1 = (i0 + 1u) & (FOGN_NOISE - 1u), j1 = (j0 + 1u) & (FOGN_NOISE - 1u);
    const float a = FNZ[i0 * FOGN_NOISE + j0] + (FNZ[i1 * FOGN_NOISE + j0] - FNZ[i0 * FOGN_NOISE + j0]) * tx;
    const float b = FNZ[i0 * FOGN_NOISE + j1] + (FNZ[i1 * FOGN_NOISE + j1] - FNZ[i0 * FOGN_NOISE + j1]) * tx;
    return a + (b - a) * ty;
}

/* ---- vrw72: the puffs' motion on a worker thread (CPU2) ----
 * fogn_update hands the step over and returns; the worker moves the puffs while the game goes on
 * (the update is in the game's logic, the mask in its drawing, milliseconds later). Everything
 * that reads or changes a field waits for the worker first (fogn_sync). Without the thread the
 * motion runs in fogn_update as before. */
#include <psp2/kernel/threadmgr.h>
static SceUID fogw_kick = -1, fogw_done = -1;
static int fogw_state;                 /* 0 not tried, 1 running, -1 refused (the motion runs inline) */
static int fogw_busy;                  /* a step handed over and not yet waited for (the game thread's) */
static uint8_t fogw_pending[FOGN_FIELDS];
static fogn_step fogw_in[FOGN_FIELDS];
static uint64_t fogw_steps, fogw_waits, fogw_wait_us;
static void fogn_advance(unsigned slot, const fogn_step *in);
static void fogw_job_run(void);   /* vrw85: the mask's second half, when handed over */
static void fogk_worker(void);    /* vrw169: layer A ahead */
static void fogk_quiesce(void);
static void fogk_settle(void);
static SceUID fogw_tid = -1; static int fogw_mask_now;
#include "fog_steal.inc"          /* vrw151: the step is claimed once, by the worker or the game thread */
static void fogw_work(void){
    for (unsigned i = 0; i < FOGN_FIELDS; i++) if (fogw_pending[i]) { fogn_advance(i, &fogw_in[i]); fogw_pending[i] = 0; }
    fogw_job_run();
}
static int fogw_entry(SceSize args, void *argp){
    (void)args; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(fogw_kick, 1, NULL) < 0) return 0;
        fogw_worker_take();
        fogk_worker();   /* vrw169 */
    }
}
static void fogw_start(void){
    fogw_state = -1;
    fogw_kick = sceKernelCreateSema("fogn_kick", 0, 0, 1, NULL);
    fogw_done = sceKernelCreateSema("fogn_done", 0, 0, 1, NULL);
    if (fogw_kick < 0 || fogw_done < 0) { fprintf(stderr, "VRW FOGN worker refused (semaphores %08X %08X)\n", (unsigned)fogw_kick, (unsigned)fogw_done); return; }
    /* vrw210: priority 0x98, above the scene builder sp_scene and vrw_render (A0, both a frame behind the game) and below
     * the effect job worker (0x90) and audio (0x60). At 0x10000102 (A2, the lowest on CPU1/CPU2) it was starved while the
     * game thread waited for the fog mask: vrw209 fight bench VRW FOGK chunks_game 1693 vs chunks_worker 707, game_all
     * 166 of 300 mask frames, mask_ms 1.11 on the game thread. ux0:data/sho_native/fog_prio_old.txt "1" = the old A2. */
    int prio = 0x98;
    { FILE *pf = fopen("ux0:data/sho_native/fog_prio_old.txt", "rb"); if (pf) { if (fgetc(pf) == '1') prio = 0x10000102; fclose(pf); } }
    const SceUID t = sceKernelCreateThread("fogn_worker", fogw_entry, prio, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) { fprintf(stderr, "VRW FOGN worker refused (thread %08X)\n", (unsigned)t); return; }
    fogw_state = 1; fogw_tid = t; fogw_mask_now = SCE_KERNEL_CPU_MASK_USER_2;   /* vrw170: fogk_affinity */
    fprintf(stderr, "VRW FOGN worker on CPU2\n");
    fprintf(stderr, "VRWG THREAD fogn_worker tid=%08X priority=%X mask=%X\n", (unsigned)t, (unsigned)prio, (unsigned)SCE_KERNEL_CPU_MASK_USER_2);   /* vrw151: PERF THREADS */
}
static void fogn_sync(void){
    if (!fogw_busy) return;
    const uint64_t t0 = vrw_cpu_now();
    if (fogw_game_take()) { fogw_busy = 0; fogw_steals++; fogw_steal_us += vrw_cpu_now() - t0; return; }   /* vrw151 */
    sceKernelWaitSema(fogw_done, 1, NULL);
    fogw_busy = 0; fogw_waits++; fogw_wait_us += vrw_cpu_now() - t0;
}

/* ---- fields ---- */
static void fogn_drop_puffs(fogn_field *f){ free(f->a); free(f->b); f->a = f->b = NULL; f->na = f->nb = 0; }
static unsigned fogn_open(void){   /* a free slot (FOGN_FIELDS: none) */
    fogk_quiesce(); fogn_sync();
    for (unsigned i = 0; i < FOGN_FIELDS; i++) if (!FG[i].used) {
        memset(&FG[i], 0, sizeof FG[i]);
        FG[i].used = 1; FG[i].turn = 1.0f;
        return i;
    }
    return FOGN_FIELDS;
}
static void fogn_close(unsigned slot){
    fogk_quiesce(); fogn_sync();
    if (slot >= FOGN_FIELDS || !FG[slot].used) return;
    fogn_drop_puffs(&FG[slot]);
    memset(&FG[slot], 0, sizeof FG[slot]);
}
/* the field's parameters (every frame; a changed count, radius or height seeds the layer again) */
static void fogn_set(unsigned slot, const fogn_params *p){
    fogk_quiesce(); fogn_sync();
    if (slot >= FOGN_FIELDS || !FG[slot].used) return;
    fogn_field *f = &FG[slot];
    if (f->a && (p->na != f->na || p->radius_a != f->seeded_ra || p->height != f->seeded_h)) { free(f->a); f->a = NULL; f->na = 0; }
    if (f->b && (p->nb != f->nb || p->radius_b != f->seeded_rb || p->height != f->seeded_h)) { free(f->b); f->b = NULL; f->nb = 0; }
    f->p = *p;
    if (f->p.na > FOGN_MAX) f->p.na = FOGN_MAX;
    if (f->p.nb > FOGN_MAX) f->p.nb = FOGN_MAX;
}
static fogn_puff *fogn_seed(uint32_t n, float radius, float height, float cx, float cz){
    fogn_puff *p = n ? malloc(n * sizeof *p) : NULL;
    for (uint32_t i = 0; p && i < n; i++) {
        p[i].x = cx + (fogn_rand() * 2.0f - 1.0f) * radius; p[i].y = fogn_rand() * height; p[i].z = cz + (fogn_rand() * 2.0f - 1.0f) * radius;
    }
    return p;
}
/* one layer a step: the current moves on, each puff bobs, drifts with the wind, falls, wraps
 * around the player within +-radius and within 0..height */
static void fogn_move(fogn_field *f, const fogn_step *in, float radius, float height, fogn_puff *p, uint32_t n){
    if (!p) return;
    const float dt = in->dt, px = in->player[0], pz = in->player[2], span = radius * 2.0f;
    f->ox += sinf(f->turn) * dt * f->p.drift_speed;
    f->oz += cosf(f->turn) * dt * f->p.drift_speed;
    f->turn += dt * f->p.drift_turn;
    f->wind -= dt * f->p.wind_turn;
    const float wx = sinf(f->wind) * dt * f->p.wind_speed, wz = cosf(f->wind) * dt * f->p.wind_speed;
    const float lift = f->p.follow && f->ref_set ? in->player[1] - f->ref_y : 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        fogn_puff *q = &p[i];
        float y = q->y + fogn_noise(q->x + f->ox, q->z + f->oz) * dt * f->p.noise + lift + f->p.fall * dt;
        q->x += wx; q->z += wz;
        if (q->x < px - radius) q->x += span;
        if (px + radius < q->x) q->x -= span;
        if (q->z < pz - radius) q->z += span;
        if (pz + radius < q->z) q->z -= span;
        if (y < 0.0f) y += height;
        if (height < y) y -= height;
        q->y = y;
    }
}
static void fogn_update_t_(unsigned slot, const fogn_step *in);   /* vrw70: timed (VRW CPU fog, with the driver calls it makes) */
static void fogn_update(unsigned slot, const fogn_step *in){ const uint64_t t0 = vrw_cpu_now(); fogn_update_t_(slot, in); const uint64_t us = vrw_cpu_now() - t0; vrw_cpu_add(VRW_CPU_FOG, us); fogn_ab_add(FAB_UPD, us); }
static float fogn_pl[3]; static int fogn_pl_ok;   /* vrw110: the player as the last update gave it (the mask's depth slices) */
static void fogn_update_t_(unsigned slot, const fogn_step *in){
    if (slot >= FOGN_FIELDS || !FG[slot].used) return;
    fogk_quiesce(); fogn_sync();
    fogn_field *f = &FG[slot];
    FN.updates++;
    if (!fnz_ok) fogn_noise_init();
    if (!in->has_player) return;
    memcpy(fogn_pl, in->player, sizeof fogn_pl); fogn_pl_ok = 1;   /* vrw110 */
    if (!f->a && f->p.na) {
        f->a = fogn_seed(f->p.na, f->p.radius_a, f->p.height, in->player[0], in->player[2]);
        f->na = f->a ? f->p.na : 0u; f->seeded_ra = f->p.radius_a; f->seeded_h = f->p.height; FN.seeds++;
    }
    if (!f->b && f->p.nb) {
        f->b = fogn_seed(f->p.nb, f->p.radius_b, f->p.height, in->player[0], in->player[2]);
        f->nb = f->b ? f->p.nb : 0u; f->seeded_rb = f->p.radius_b; f->seeded_h = f->p.height; FN.seeds++;
    }
    if (!fogw_state) fogw_start();
    if (fogw_state > 0) {   /* vrw72: to the worker */
        fogw_in[slot] = *in; fogw_pending[slot] = 1; fogw_busy = 1; fogw_steps++;
        fogw_hand_over();   /* vrw151 */
        return;
    }
    fogn_advance(slot, in);
}
/* one step of a field's puffs (the worker's, or inline) */
static void fogn_advance(unsigned slot, const fogn_step *in){
    fogn_field *f = &FG[slot];
    fogn_move(f, in, f->p.radius_a, f->p.height, f->a, f->na);
    fogn_move(f, in, f->p.radius_b, f->p.height_b, f->b, f->nb);
    f->ref_y = in->player[1]; f->ref_set = 1;
    f->base_y = f->p.follow ? in->player[1] : f->p.own_y;
    FN.puffs += f->na + f->nb;
}

/* ---- drawing: camera-facing quads through Im3D ---- */
typedef struct { float pos[3]; float uv[2]; uint8_t rgba[4]; } fogn_vtx;
static fogn_vtx FV[FOGN_BATCH * 4u];
static uint16_t FI[FOGN_BATCH * 6u];
static uint32_t fv_n;
static uint64_t fogn_flush_us;   /* vrw85: the time in the driver's Im3D calls of the fog (VRW FOGAB) */
static void fogn_flush(void){
    if (!fv_n) return;
    const uint64_t t0 = vrw_cpu_now();
    const vrw_im3d_vertices v = { FV[0].pos, FV[0].uv, FV[0].rgba, (uint32_t)sizeof(fogn_vtx) };
    if (vrw_im3d_transform(&v, 4u * fv_n, NULL)) { (void)vrw_im3d_render(3u, FI, 6u * fv_n); (void)vrw_im3d_end(); }   /* 3: a triangle list */
    fv_n = 0;
    fogn_flush_us += vrw_cpu_now() - t0;
}
static void fogn_index_init(void){
    static int done;
    if (done) return;
    for (uint32_t i = 0; i < FOGN_BATCH; i++) {
        const uint16_t b = (uint16_t)(4u * i);
        uint16_t *t = FI + 6u * i;
        t[0] = b; t[1] = (uint16_t)(b + 1u); t[2] = (uint16_t)(b + 2u); t[3] = b; t[4] = (uint16_t)(b + 2u); t[5] = (uint16_t)(b + 3u);
    }
    done = 1;
}
/* vrw110/111: the fog around Travis by depth, without drawing the scene again (vrw90-94: the scene's depth drawn into
 * the mask cost 4 ms, objects only 1.6 ms at the truck, so it was turned off in vrw95 and the mask lay over Travis).
 * The mask keeps two depth slices: red the puffs in front of the player, green those behind; a puff within
 * FOGN_SLICE_W of the player's distance along the view is split between them linearly (their sum stays its grey).
 * The composite is two quads at the boundary (the player's distance + FOGN_SLICE_B), depth tested against the
 * picture's own depth in opposite ways: where the picture is farther, the whole mask (red + green, as the one-layer
 * composite); where it is nearer (Travis, the ground before him), the red alone. Each pixel is drawn by one of them.
 * vrw110 had three slices laid one over another: three full-screen quads, +3.0 ms at the truck (logs110).
 * FOGN_SLICES 0 = the one-layer mask as vrw95-109. */
#ifndef FOGN_SLICES
#define FOGN_SLICES 1   /* vrw115: on again (vrw112's two slices: Travis); vrw114's GPU fade cost 3 ms of the mask */
#endif
/* vrw114: the fog by depth as on the PSP, without drawing the scene again: each puff of the mask fades out where the scene
 * (the last frame's depth, kept by the driver) is nearer than it, over FOGN_SOFT world units (vrw_draw_last_fogsoft). A wall
 * hides the puffs behind it, Travis those behind him; the composite is the one layer. On while fogn_slices_want (the debug
 * menu: FOG 7 off, 8 A/B). vrw113d: the depth reads as a texture (X8U24_SD). */
#define FOGN_SOFT 1.5f
/* vrw115: the occlusion on the CPU, per puff: the driver's 64 x 40 map of the last frame's depth (vrw_depth_map), made
 * linear once a mask (FZM); a puff's grey x the mean of saturate((scene - puff) / FOGN_SOFT) at its centre and four points
 * 0.6 of its half size along the camera's right and up. A wall hides the puffs behind it; no per-pixel GPU cost. */
#define FOGN_OCC_W 64u
#define FOGN_OCC_H 40u
static float FZM[FOGN_OCC_W * FOGN_OCC_H];
#define FOGN_SLICE_W 1.0f   /* the split: from the player's distance - W (all in front) to + W (all behind) */
#define FOGN_SLICE_B 0.5f   /* the boundary of the picture's depth: the player's distance + B */
static struct { int on; float c0, c1, c2, i01, i12, z[3]; uint64_t frame, frames, off, comps, comps_only, old; double dsum; uint64_t last, tn[2], tus[2], soft, occ_frames, occ_us, dimmed, hidden, puffs; int last_want, occ; } FZ;
static int fogn_slices_want = 1;   /* vrw110: the debug menu (vrw_game_fog.inc fog_by_depth); VRW FOGZ: the frame interval with and without */
/* a puff's grey g at distance d into the slices' channels: red in front, green behind (their sum stays g); c0 the
 * split's start (the player's distance - W), i01 1 / 2W */
static void fogn_split(float d, uint8_t g, float c0, float c1, float i01, float i12, uint8_t o[3]){
    (void)c1; (void)i12;
    float t = (d - c0) * i01;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    const uint8_t b = (uint8_t)(uint32_t)((float)g * t + 0.5f);
    o[0] = (uint8_t)(g - b); o[1] = b; o[2] = 0u;
}
/* the slices of this frame's mask: on when the player and the camera's view x projection are known */
static void fogn_slices(const fogn_view *k){
    FZ.on = 0;
    {   /* the interval since the last mask, by whether the slices were wanted then and now */
        const uint64_t now = vrw_cpu_now();
        if (FZ.last && now - FZ.last < 200000u && FZ.last_want == fogn_slices_want) { FZ.tn[fogn_slices_want ? 1 : 0]++; FZ.tus[fogn_slices_want ? 1 : 0] += now - FZ.last; }
        FZ.last = now; FZ.last_want = fogn_slices_want;
    }
    float vp[16];
    if (!FOGN_SLICES || !fogn_slices_want || !k || !fogn_pl_ok || !vrw_view_projection_copy(vp)) { FZ.off++; return; }
    const float *e = &k->m[12], *a = &k->m[8];
    const float D = a[0] * (fogn_pl[0] - e[0]) + a[1] * (fogn_pl[1] - e[1]) + a[2] * (fogn_pl[2] - e[2]);
    float c[3] = { D - FOGN_SLICE_W, D + FOGN_SLICE_W, D + FOGN_SLICE_B };   /* vrw111: the split's start and end, the boundary */
    if (c[2] < k->near_z + 0.05f) c[2] = k->near_z + 0.05f;
    for (unsigned j = 0; j < 3u; j++) {   /* the window depth of a point at distance c[j] along the view (3D draws: 0.5 z / w + 0.5) */
        const float x = e[0] + a[0] * c[j], y = e[1] + a[1] * c[j], z = e[2] + a[2] * c[j];
        const float cz = x * vp[2] + y * vp[6] + z * vp[10] + vp[14], cw = x * vp[3] + y * vp[7] + z * vp[11] + vp[15];
        if (!(cw > 1e-6f)) { FZ.off++; return; }
        const float wz = 0.5f * cz / cw + 0.5f;
        FZ.z[j] = wz < 0.0f ? 0.0f : wz > 1.0f ? 1.0f : wz;
    }
    FZ.c0 = c[0]; FZ.c1 = c[1]; FZ.c2 = c[2]; FZ.i01 = 1.0f / (c[1] - c[0]); FZ.i12 = 0.0f;
    FZ.on = 1; FZ.frame = vrw_frames_shown(); FZ.frames++; FZ.dsum += (double)D;
}
/* a quad at (x, y, z), half side s along the camera's right (r) and up (u) axes */
static void fogn_quad_rgb(const fogn_view *k, float s, float x, float y, float z, const uint8_t rgb[3]);
static void fogn_quad(const fogn_view *k, float s, float x, float y, float z, uint8_t grey){ const uint8_t g[3] = { grey, grey, grey }; fogn_quad_rgb(k, s, x, y, z, g); }
static void fogn_quad_rgb(const fogn_view *k, float s, float x, float y, float z, const uint8_t rgb[3]){
    static const float corner[4][2] = { { 1.0f, -1.0f }, { -1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } };   /* (right, up) */
    static const float uv[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
    fogn_vtx *o = FV + 4u * fv_n;
    for (unsigned c = 0; c < 4u; c++) {
        const float a = corner[c][0] * s, b = corner[c][1] * s;
        o[c].pos[0] = x + k->m[0] * a + k->m[4] * b;
        o[c].pos[1] = y + k->m[1] * a + k->m[5] * b;
        o[c].pos[2] = z + k->m[2] * a + k->m[6] * b;
        o[c].uv[0] = uv[c][0]; o[c].uv[1] = uv[c][1];
        o[c].rgba[0] = rgb[0]; o[c].rgba[1] = rgb[1]; o[c].rgba[2] = rgb[2]; o[c].rgba[3] = 255u;
    }
    if (++fv_n == FOGN_BATCH) fogn_flush();
}
static uint8_t fogn_grey(float v){ return v >= 255.0f ? 255u : v > 0.0f ? (uint8_t)(uint32_t)v : 0u; }
/* how far along the view a point is, beyond the near plane */
static float fogn_depth(const fogn_view *k, float x, float y, float z){ return k->m[8] * (x - k->m[12]) + k->m[9] * (y - k->m[13]) + k->m[10] * (z - k->m[14]); }
/* fade of a puff at height h of a layer of height H with bands of width band at its bottom and top */
static float fogn_band(float h, float H, float band){
    if (band <= 0.0f) return 1.0f;
    if (h < band) return h / band;
    if (H - band < h) return (H - h) / band;
    return 1.0f;
}
/* vrw71: a puff's quad that has no pixel on the target: all four corners beyond one side of the
 * view (the corners are the centre +- s along the camera's right and up; clip space is linear in
 * them, so the corner furthest in is the centre's clip plus s x |right's| + s x |up's|) */
typedef struct { float vp[16], r[4], u[4]; int on; } fogn_cull;
static uint64_t fogn_culled;
static void fogn_cull_init(fogn_cull *q, const fogn_view *k){
    q->on = vrw_view_projection_copy(q->vp);
    if (!q->on) return;
    for (unsigned j = 0; j < 4u; j++) {
        q->r[j] = k->m[0] * q->vp[j] + k->m[1] * q->vp[4u + j] + k->m[2] * q->vp[8u + j];
        q->u[j] = k->m[4] * q->vp[j] + k->m[5] * q->vp[4u + j] + k->m[6] * q->vp[8u + j];
    }
}
static int fogn_off_view(const fogn_cull *q, float s, float x, float y, float z){
    if (!q->on) return 0;
    float c[4];
    for (unsigned j = 0; j < 4u; j++) c[j] = x * q->vp[j] + y * q->vp[4u + j] + z * q->vp[8u + j] + q->vp[12u + j];
    for (unsigned a = 0; a < 2u; a++) {
        if (c[a] - c[3] > s * (fabsf(q->r[a] - q->r[3]) + fabsf(q->u[a] - q->u[3]))) { fogn_culled++; return 1; }   /* past +w */
        if (c[a] + c[3] < -s * (fabsf(q->r[a] + q->r[3]) + fabsf(q->u[a] + q->u[3]))) { fogn_culled++; return 1; }   /* past -w */
    }
    return 0;
}
static uint32_t fogn_layer_a(const fogn_field *f, const fogn_view *k){
    uint32_t drawn = 0;
    fogn_cull q; fogn_cull_init(&q, k);
    for (uint32_t i = 0; i < f->na; i++) {
        const fogn_puff *p = &f->a[i];
        const float y = f->base_y + p->y, d = fogn_depth(k, p->x, y, p->z);
        if (!(k->near_z < d)) continue;
        float fade = d < k->near_z + 0.5f ? (d - k->near_z) * 2.0f : 1.0f;   /* puffs fade in over the first half unit */
        fade *= fogn_band(p->y, f->p.height, f->p.band_a);
        const uint8_t g = fogn_grey(fade * f->p.bright_a);
        if (!g || fogn_off_view(&q, f->p.size_a, p->x, y, p->z)) continue;
        uint8_t rgb[3] = { g, g, g };
        if (FZ.on) fogn_split(d, g, FZ.c0, FZ.c1, FZ.i01, FZ.i12, rgb);   /* vrw110 */
        fogn_quad_rgb(k, f->p.size_a, p->x, y, p->z, rgb);
        drawn++;
    }
    return drawn;
}
/* layer B: lit inside the lamp's cone (lm: the lamp's right, up, at, position rows), fading with
 * the distance along the cone up to radius_b and towards the cone's edge */
/* vrw261 (P2): the lamp-lit puffs' colour as the game packs it: the brightness made an integer
 * and put into the three channels as c | c << 8 | c << 16, without a limit (above 255 the higher bits run into the
 * next channels: the PSP's brightest puffs came out dim or tinted, not white). fogn_grey (up to vrw260) held them at
 * white. Below 256 both are the same. VRW LITPUFF: each field's parameters when they change (at most 20 lines) and,
 * every 600 lit calls, the puffs drawn and those above 255. */
static struct { uint64_t calls, drawn, over; float last[5]; unsigned lines; } LPF;
static uint32_t fogn_layer_b(const fogn_field *f, const fogn_view *k, const float *lm){
    {   /* vrw261: VRW LITPUFF parameters */
        const float pv[5] = { f->p.radius_b, f->p.height_b, f->p.bright_b, f->p.band_b, f->p.size_b };
        if (memcmp(pv, LPF.last, sizeof pv) && LPF.lines < 20u) {
            memcpy(LPF.last, pv, sizeof pv); LPF.lines++;
            fprintf(stderr, "VRW LITPUFF field radius=%.3f height=%.3f bright=%.3f band=%.3f size=%.3f puffs=%u frame=%llu\n",
                    (double)pv[0], (double)pv[1], (double)pv[2], (double)pv[3], (double)pv[4], (unsigned)f->nb, (unsigned long long)vrw_frames_shown());
        }
    }
    uint32_t drawn = 0;
    fogn_cull q; fogn_cull_init(&q, k);
    for (uint32_t i = 0; i < f->nb; i++) {
        const fogn_puff *p = &f->b[i];
        const float y = f->base_y + p->y, d = fogn_depth(k, p->x, y, p->z);
        if (!(k->near_z < d)) continue;
        const float lx = p->x - lm[12], ly = y - lm[13], lz = p->z - lm[14], along = lx * lm[8] + ly * lm[9] + lz * lm[10];
        if (along < 0.0f) continue;
        const float r = 1.0f / (along + 0.03f), rx = (lx * lm[0] + ly * lm[1] + lz * lm[2]) * r, ry = (lx * lm[4] + ly * lm[5] + lz * lm[6]) * r;
        const float edge = rx * rx + ry * ry;
        if (edge > 0.5f) continue;
        float fade = (1.0f - along / f->p.radius_b) * (1.0f - edge * 2.0f);
        if (d < k->near_z + 0.5f) fade *= (d - k->near_z) * 2.0f;
        fade *= fogn_band(p->y, f->p.height_b, f->p.band_b);
        if (!(fade > 0.0f)) continue;
        const float v = fade * f->p.bright_b;   /* vrw261: the game's packing (above) */
        const uint32_t u = v < 2147483648.0f ? (uint32_t)v : (uint32_t)(int32_t)(v - 2147483648.0f) + 0x80000000u;
        const uint32_t w = u | u << 8 | u << 16;
        const uint8_t rgb[3] = { (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)(w >> 16) };
        if (!(rgb[0] | rgb[1] | rgb[2]) || fogn_off_view(&q, f->p.size_b, p->x, y, p->z)) continue;
        fogn_quad_rgb(k, f->p.size_b, p->x, y, p->z, rgb);
        drawn++; LPF.drawn++; LPF.over += u > 255u;
    }
    return drawn;
}
/* RenderWare render states (the driver's numbers): raster 1, z test 6, z write 8, vertex alpha 12,
 * src / dst blend 10 / 11 (2: one), fog 14, cull 20 (1: none) */
enum { RS_RASTER = 1, RS_ZTEST = 6, RS_ZWRITE = 8, RS_SRC = 10, RS_DST = 11, RS_VALPHA = 12, RS_FOG = 14, RS_CULL = 20 };
static const unsigned fogn_rs[] = { RS_RASTER, RS_ZTEST, RS_ZWRITE, RS_SRC, RS_DST, RS_VALPHA, RS_FOG, RS_CULL };
#define FOGN_RS (sizeof fogn_rs / sizeof fogn_rs[0])
static void fogn_states_begin(uint32_t saved[FOGN_RS], int ztest){
    for (unsigned i = 0; i < FOGN_RS; i++) (void)vrw_state_get(fogn_rs[i], &saved[i]);
    (void)vrw_state_set(RS_ZTEST, ztest ? 1u : 0u); (void)vrw_state_set(RS_ZWRITE, 0u); (void)vrw_state_set(RS_VALPHA, 1u);
    (void)vrw_state_set(RS_SRC, 2u); (void)vrw_state_set(RS_DST, 2u); (void)vrw_state_set(RS_FOG, 0u); (void)vrw_state_set(RS_CULL, 1u);
}
static void fogn_states_end(const uint32_t saved[FOGN_RS]){ for (unsigned i = 0; i < FOGN_RS; i++) (void)vrw_state_set(fogn_rs[i], saved[i]); }

/* ---- vrw85 (A2): the mask's layer A built cheaper, half of it on the worker ----
 * The same puffs, tests and quads as fogn_layer_a, bit for bit: fogn_off_view's right-hand sides
 * and fogn_quad's corner terms (m x a, m x b) depend only on the layer's size and the camera, so
 * they are made once a layer, not per puff and per corner; u v and alpha never change, so the
 * buffers get them once. The worker (idle by then: the step is waited for first) builds the
 * second half of the puffs into its own buffer while the game thread builds the first; then both
 * go to the driver in FOGN_BATCH chunks. The mask adds (one + one, saturating), so the order and
 * grouping of the draws changes no pixel. Without the worker the game thread builds all. */
typedef struct {
    float m8, m9, m10, m12, m13, m14, near_z;   /* fogn_depth's */
    float vp[16]; int cull;                     /* fogn_cull's */
    float tp[2], tn[2];                         /* fogn_off_view's sides: past +w when c - w > tp, past -w when c + w < tn */
    float oa[4][3], ob[4][3];                   /* fogn_quad's corner terms: m[0..2] x a, m[4..6] x b */
    float base, height, band, bright, s;
    float r0, u1;                               /* VRW FOGS: clip x along the camera's right, clip y along its up, per unit */
    int slice; float c0, c1, i01, i12;          /* vrw110: the depth slices (FZ) */
    const float *zm; float soft_inv;            /* vrw115: the linear depth map (FZM), NULL = no occlusion */
} fogn_lay;
/* vrw97: u v of a quad's corners: the driver's (vrw_im3d_quads_reserve), as fogn_quad's */
static void fogn_lay_make(fogn_lay *L, const fogn_field *f, const fogn_view *k){
    static const float corner[4][2] = { { 1.0f, -1.0f }, { -1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } };   /* fogn_quad's */
    const float s = f->p.size_a;
    memset(L, 0, sizeof *L);
    L->m8 = k->m[8]; L->m9 = k->m[9]; L->m10 = k->m[10]; L->m12 = k->m[12]; L->m13 = k->m[13]; L->m14 = k->m[14]; L->near_z = k->near_z;
    fogn_cull q; memset(&q, 0, sizeof q); fogn_cull_init(&q, k);
    L->cull = q.on;
    if (q.on) {
        memcpy(L->vp, q.vp, sizeof L->vp);
        for (unsigned a = 0; a < 2u; a++) {
            L->tp[a] = s * (fabsf(q.r[a] - q.r[3]) + fabsf(q.u[a] - q.u[3]));
            L->tn[a] = -s * (fabsf(q.r[a] + q.r[3]) + fabsf(q.u[a] + q.u[3]));
        }
        L->r0 = q.r[0]; L->u1 = q.u[1];
    }
    for (unsigned c = 0; c < 4u; c++) {
        const float a = corner[c][0] * s, b = corner[c][1] * s;
        for (unsigned j = 0; j < 3u; j++) { L->oa[c][j] = k->m[j] * a; L->ob[c][j] = k->m[4u + j] * b; }
    }
    L->base = f->base_y; L->height = f->p.height; L->band = f->p.band_a; L->bright = f->p.bright_a; L->s = s;
    L->slice = FZ.on; L->c0 = FZ.c0; L->c1 = FZ.c1; L->i01 = FZ.i01; L->i12 = FZ.i12;   /* vrw110 */
    L->zm = FZ.occ && L->cull ? FZM : NULL; L->soft_inv = 1.0f / FOGN_SOFT;   /* vrw115 */
}
typedef struct { uint32_t drawn, culled, dimmed, hidden; } fogn_built;
/* puffs [i0, i1) of a layer A into o (4 vertices a drawn puff); the game thread's or the worker's */
static fogn_built fogn_build_a(const fogn_lay *Lp, const fogn_puff *pp, uint32_t i0, uint32_t i1, vrw_quad_vtx *o){   /* vrw97: o = the driver's GPU memory (positions and R G B written) */
    const fogn_lay L = *Lp;   /* a local copy: not reloaded after every store into o */
    fogn_built r = { 0, 0, 0, 0 };
    for (uint32_t i = i0; i < i1; i++) {
        const float x = pp[i].x, py = pp[i].y, z = pp[i].z, y = L.base + py;
        const float d = L.m8 * (x - L.m12) + L.m9 * (y - L.m13) + L.m10 * (z - L.m14);
        if (!(L.near_z < d)) continue;
        float fade = d < L.near_z + 0.5f ? (d - L.near_z) * 2.0f : 1.0f;
        fade *= fogn_band(py, L.height, L.band);
        uint8_t g = fogn_grey(fade * L.bright);   /* vrw115: dimmed by the occlusion below */
        if (!g) continue;
        if (L.cull) {
            const float c0 = x * L.vp[0] + y * L.vp[4] + z * L.vp[8] + L.vp[12];
            const float c1 = x * L.vp[1] + y * L.vp[5] + z * L.vp[9] + L.vp[13];
            const float c3 = x * L.vp[3] + y * L.vp[7] + z * L.vp[11] + L.vp[15];
            if (c0 - c3 > L.tp[0] || c0 + c3 < L.tn[0] || c1 - c3 > L.tp[1] || c1 + c3 < L.tn[1]) { r.culled++; continue; }
            if (L.zm && c3 > 0.0f) {   /* vrw115: how much of the puff the scene hides */
                const float iw = 1.0f / c3, ax = 0.6f * L.s * fabsf(L.r0), by = 0.6f * L.s * fabsf(L.u1);
                const float px[5] = { c0, c0 - ax, c0 + ax, c0, c0 }, py[5] = { c1, c1, c1, c1 - by, c1 + by };
                float vis = 0.0f;
                for (unsigned k = 0; k < 5u; k++) {
                    float sx = (px[k] * iw * 0.5f + 0.5f) * (float)FOGN_OCC_W, sy = (0.5f - py[k] * iw * 0.5f) * (float)FOGN_OCC_H;
                    sx = sx < 0.0f ? 0.0f : sx > (float)(FOGN_OCC_W - 1u) ? (float)(FOGN_OCC_W - 1u) : sx;
                    sy = sy < 0.0f ? 0.0f : sy > (float)(FOGN_OCC_H - 1u) ? (float)(FOGN_OCC_H - 1u) : sy;
                    const float v = (L.zm[(uint32_t)sy * FOGN_OCC_W + (uint32_t)sx] - d) * L.soft_inv;
                    vis += v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
                }
                const uint8_t gv = (uint8_t)(uint32_t)((float)g * vis * 0.2f + 0.5f);
                if (gv < g) r.dimmed++;
                if (!gv) { r.hidden++; continue; }
                g = gv;
            }
        }
        uint8_t rgb[3] = { g, g, g };
        if (L.slice) fogn_split(d, g, L.c0, L.c1, L.i01, L.i12, rgb);   /* vrw110 */
        vrw_quad_vtx *v = o + 4u * r.drawn;
        for (unsigned c = 0; c < 4u; c++) {
            v[c].x = x + L.oa[c][0] + L.ob[c][0];
            v[c].y = y + L.oa[c][1] + L.ob[c][1];
            v[c].z = z + L.oa[c][2] + L.ob[c][2];
            v[c].rgba[0] = rgb[0]; v[c].rgba[1] = rgb[1]; v[c].rgba[2] = rgb[2];
        }
        r.drawn++;
    }
    return r;
}
/* vrw97: the worker's job (the mask's second half, vrw85) is no longer handed out: the game thread
 * built its half in ~0.47 ms and then waited 0.6-1.6 ms for the worker's (vrw96d at the truck). The
 * job stays for the worker's loop (fogw_job_run: nothing to do while .on is 0). */
static struct { volatile int on; fogn_lay L; const fogn_puff *p; uint32_t i0, i1; vrw_quad_vtx *o; fogn_built r; } fogw_job;
static void fogw_job_run(void){
    if (!fogw_job.on) return;
    fogw_job.r = fogn_build_a(&fogw_job.L, fogw_job.p, fogw_job.i0, fogw_job.i1, fogw_job.o);
    fogw_job.on = 0;
}
/* vrw97: layer A built straight into the driver's GPU memory (vrw_im3d_quads_reserve) and drawn as one
 * list of quads: no copy through Im3D (vrw96d: 1.6 ms a frame for ~1000 quads), no index list. The same
 * puffs, tests and quads as before; the mask adds (one + one), so one draw instead of several changes no
 * pixel. No room in the driver's memory: the old build (Im3D). */
static uint32_t fogn_layer_a_new(const fogn_field *f, const fogn_view *k){
    const uint32_t n = f->na;
    vrw_quad_vtx *q = vrw_im3d_quads_reserve(n);
    if (!q) { const uint32_t d = fogn_layer_a(f, k); fogn_flush(); return d; }
    fogn_lay L; fogn_lay_make(&L, f, k);
    const uint64_t t0 = vrw_cpu_now();
    const fogn_built a = fogn_build_a(&L, f->a, 0, n, q);
    const uint64_t t1 = vrw_cpu_now();
    fogn_culled += a.culled; FZ.dimmed += a.dimmed; FZ.hidden += a.hidden; FZ.puffs += a.drawn;   /* vrw115 */
    (void)vrw_im3d_quads_draw(q, a.drawn);   /* vrw115: the GPU fade (vrw114) no more */
    const uint64_t t2 = vrw_cpu_now();
    FAB[1].us[FAB_BUILD] += t1 - t0; FAB[1].us[FAB_FLUSH] += t2 - t1;
    return a.drawn;
}
/* ---- vrw169: layer A built ahead, on the worker (CPU2) ----
 * The street scene 08880008 draws the picture first (089655D0(camera, 0x68), jal 0888006C: the world, then
 * the objects, ~5 ms of the game thread) and the mask's puffs only after (088647AC). The camera is the
 * frame's from the start, so right after the world's draw (prepare_flash293.py: sho_fog_kick) the
 * layer's quads are handed to the worker: the occlusion map (vrw115, ~0.4 ms) and the puffs (vrw97, ~1.1 ms)
 * in FOGK_CHUNKS pieces per field, each into its own part of the frame's quad memory (vrw_im3d_quads_reserve:
 * written from any thread before the draw). At the mask the game thread takes what the worker has not
 * started, waits only for a piece in hand, and draws the pieces (one + one: order and grouping change no
 * pixel). vrw85/97 history: the worker given the half at the mask itself started late (0.6-1.6 ms waits);
 * here it has the picture's time, and nothing is waited for that has not started.
 * The same camera, view x projection and frame at the mask, else the job is dropped and the mask built
 * as before (VRW FOGK mismatch=). A change of the fields (fogn_set/open/close/update) drops it first.
 * The debug menu FOG 9 ("ON, LAYER A ON GAME THREAD") and the bench's "fogasync off": the old way. */
#define FOGK_CHUNKS 8u
#define FOGK_MAX (FOGN_FIELDS * FOGK_CHUNKS)
/* vrw170: vrw169d at the theatre street: the game thread still waited 0.93 ms a mask (the worker, last in priority on
 * CPU2 behind the audio 0x60, the present and the render A0, took 2.5 ms for 1.5 ms of work and 12-15% of jobs not at all
 * before the mask). Now (1) nothing is waited for: a piece the worker holds unfinished is built again by the game thread
 * into a spare part of the quad memory (o2) and that copy is drawn; a map not converted yet is converted again into FZM2;
 * the worker's late copy is never drawn. (2) The worker may also run on CPU1 (bench "fogcpu1 on|off", on by default): the
 * render worker there keeps priority over it (A0 before A2), so it only takes CPU1's idle time (unlike fab2-4, where
 * guest threads above the render worker went there). */
typedef struct { uint16_t field; uint32_t i0, i1; vrw_quad_vtx *o, *o2; fogn_built r, rg; int done, mine; } fogk_chunk;
static float FZM2[FOGN_OCC_W * FOGN_OCC_H];   /* the game thread's own conversion, when the worker's is late */
static struct {
    int live;                          /* game thread: a job handed this frame, not yet taken or dropped */
    uint64_t frame; fogn_view k; float vp[16];
    fogn_lay L[FOGN_FIELDS]; vrw_id tex[FOGN_FIELDS]; uint8_t on[FOGN_FIELDS];
    fogk_chunk c[FOGK_MAX]; uint32_t nc;
    const uint8_t *map; float n, f; int occ;
    int claim;                         /* 0 none or the worker finished, 1 handed, 2 the worker has it, 3 the game thread took all */
    int next, map_ready;               /* atomics */
} FK;
static struct { uint64_t kicks, used, mismatch, dropped, no_room, no_spare, game_all, w_chunks, g_chunks, rebuilt, w_maps, g_maps, map_late, settle_n, wait_us, help_us, kick_us, w_us, settle_us, frames; } FKS;
extern volatile int sho_debug_fog_mode;
extern volatile int sho_bench_fogasync_off __attribute__((weak));
extern volatile int sho_bench_fogcpu1_off __attribute__((weak));
static int fogk_off(void){ return (unsigned)sho_debug_fog_mode % 10u == 9u || (&sho_bench_fogasync_off && sho_bench_fogasync_off); }
static void fogk_affinity(void){   /* vrw170: CPU1 + CPU2, or CPU2 alone (the bench's "fogcpu1 off") */
    const int want = (&sho_bench_fogcpu1_off && sho_bench_fogcpu1_off) ? SCE_KERNEL_CPU_MASK_USER_2 : (SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
    if (fogw_tid < 0 || want == fogw_mask_now) return;
    const int r = sceKernelChangeThreadCpuAffinityMask(fogw_tid, want);
    fprintf(stderr, "VRW FOGK worker mask=%X rc=%08X\n", (unsigned)want, (unsigned)r);
    fogw_mask_now = want;
}
static void fogk_map_to(float *out, uint32_t *w32){   /* vrw116's conversion, from the map read at the kick */
    if (!FK.occ) return;
    memcpy(w32, FK.map, FOGN_OCC_W * FOGN_OCC_H * 4u);
    const float nf = FK.n * FK.f, fn = FK.f - FK.n, f = FK.f;
    for (uint32_t i = 0; i < FOGN_OCC_W * FOGN_OCC_H; i++) {
        const uint32_t t = w32[i];
        const float z = ((float)(t & 0xFFu) + (float)(t >> 8 & 0xFFu) * (1.0f / 255.0f)) * (1.0f / 255.0f);
        const float den = f - z * fn;
        out[i] = den > 1e-4f ? nf / den : 1e9f;
    }
}
/* take pieces until none is left; zm: the map these pieces read (FZM, or FZM2 when the worker's is late) */
static uint32_t fogk_chunks(uint64_t *count, const float *zm){
    uint32_t done = 0;
    for (;;) {
        const uint32_t i = (uint32_t)__atomic_fetch_add(&FK.next, 1, __ATOMIC_ACQ_REL);
        if (i >= FK.nc) break;
        fogk_chunk *c = &FK.c[i];
        fogn_lay L = FK.L[c->field];
        if (L.zm) L.zm = zm;
        c->r = fogn_build_a(&L, FG[c->field].a, c->i0, c->i1, c->o);
        __atomic_store_n(&c->done, 1, __ATOMIC_RELEASE);
        done++;
    }
    *count += done;
    return done;
}
/* the worker, after a kick (fogw_entry) */
static void fogk_worker(void){
    int e = 1;
    if (!__atomic_compare_exchange_n(&FK.claim, &e, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    static uint32_t w32[FOGN_OCC_W * FOGN_OCC_H];
    const uint64_t t0 = vrw_cpu_now();
    fogk_map_to(FZM, w32); if (FK.occ) FKS.w_maps++;
    __atomic_store_n(&FK.map_ready, 1, __ATOMIC_RELEASE);
    fogk_chunks(&FKS.w_chunks, FZM);
    FKS.w_us += vrw_cpu_now() - t0;
    __atomic_store_n(&FK.claim, 0, __ATOMIC_RELEASE);   /* finished: nothing of the job touched after this */
}
/* the game thread: the worker out of the last job (it may finish a piece after the mask took the frame's) */
static void fogk_settle(void){
    if (__atomic_load_n(&FK.claim, __ATOMIC_ACQUIRE) != 2) return;
    const uint64_t t0 = vrw_cpu_now();
    __atomic_store_n(&FK.next, (int)FOGK_MAX, __ATOMIC_RELEASE);   /* no more pieces */
    while (__atomic_load_n(&FK.claim, __ATOMIC_ACQUIRE) == 2) { }
    FKS.settle_n++; FKS.settle_us += vrw_cpu_now() - t0;
}
/* the game thread: no job in flight any more (before the fields or FZM change, and before a new kick) */
static void fogk_quiesce(void){
    if (FK.live) {
        FK.live = 0; FKS.dropped++;
        int e = 1;
        (void)__atomic_compare_exchange_n(&FK.claim, &e, 3, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);   /* never started: it stays so */
    }
    fogk_settle();
}
static void fogk_kick(const fogn_view *k){
    if (fogk_off() || fogw_state <= 0) return;
    const uint64_t t0 = vrw_cpu_now();
    fogk_quiesce();
    fogk_affinity();
    fogn_sync();   /* the puffs' step done */
    float vp[16];
    if (!vrw_view_projection_copy(vp)) return;
    fogn_slices(k);   /* FZ: the slices of this frame (the mask does not make them again when it takes the job) */
    FZ.occ = 0; FK.occ = 0;
    if (fogn_slices_want) {
        vrw_depth_map_request();
        uint32_t mw = 0, mh = 0; float n = 0.0f, f = 0.0f;
        const uint8_t *m = vrw_depth_map(&mw, &mh);
        if (m && mw == FOGN_OCC_W && mh == FOGN_OCC_H && vrw_camera_planes(&n, &f) && f > n && n > 0.0f) { FK.map = m; FK.n = n; FK.f = f; FK.occ = 1; FZ.occ = 1; }
    }
    FK.nc = 0;
    for (unsigned i = 0; i < FOGN_FIELDS; i++) {
        const fogn_field *fl = &FG[i];
        FK.on[i] = 0;
        if (!fl->used || !fl->a || !fl->na || !fl->p.texture) continue;
        vrw_quad_vtx *q = vrw_im3d_quads_reserve(2u * fl->na), *q2 = q ? q + 4u * fl->na : NULL;   /* vrw170: the spare half for the game's copies */
        if (!q) { q = vrw_im3d_quads_reserve(fl->na); FKS.no_spare++; }
        if (!q) { FKS.no_room++; FZ.occ = 0; return; }
        fogn_lay_make(&FK.L[i], fl, k);
        FK.tex[i] = fl->p.texture; FK.on[i] = 1;
        const uint32_t n = fl->na, step = (n + FOGK_CHUNKS - 1u) / FOGK_CHUNKS;
        for (uint32_t a = 0; a < n; a += step) {
            fogk_chunk *c = &FK.c[FK.nc++];
            c->field = (uint16_t)i; c->i0 = a; c->i1 = a + step < n ? a + step : n; c->o = q + 4u * a; c->o2 = q2 ? q2 + 4u * a : NULL;
            memset(&c->r, 0, sizeof c->r); memset(&c->rg, 0, sizeof c->rg); c->done = 0; c->mine = 0;
        }
    }
    if (!FK.nc) { FZ.occ = 0; return; }
    FK.frame = vrw_frames_shown(); FK.k = *k; memcpy(FK.vp, vp, sizeof vp);
    __atomic_store_n(&FK.next, 0, __ATOMIC_RELAXED); __atomic_store_n(&FK.map_ready, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&FK.claim, 1, __ATOMIC_RELEASE);
    FK.live = 1; FKS.kicks++;
    sceKernelSignalSema(fogw_kick, 1);
    FKS.kick_us += vrw_cpu_now() - t0;
}
/* the mask: 1 = the job is this frame's and is now complete (drawn by fogk_draw), 0 = build as before */
static int fogk_take(const fogn_view *k){
    if (!FK.live) return 0;
    float vp[16];
    if (FK.frame != vrw_frames_shown() || !vrw_view_projection_copy(vp) || memcmp(&FK.k, k, sizeof *k) || memcmp(FK.vp, vp, sizeof vp)) { FKS.mismatch++; fogk_quiesce(); return 0; }
    FK.live = 0; FKS.used++;
    const uint64_t t0 = vrw_cpu_now();
    static uint32_t w32[FOGN_OCC_W * FOGN_OCC_H];
    int e = 1;
    if (__atomic_compare_exchange_n(&FK.claim, &e, 3, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {   /* the worker never started: all here */
        FKS.game_all++;
        fogk_map_to(FZM, w32); if (FK.occ) FKS.g_maps++;
        fogk_chunks(&FKS.g_chunks, FZM);
    } else {
        const float *zm = FZM;
        if (!__atomic_load_n(&FK.map_ready, __ATOMIC_ACQUIRE)) { fogk_map_to(FZM2, w32); zm = FZM2; FKS.map_late++; if (FK.occ) FKS.g_maps++; }
        const uint64_t t1 = vrw_cpu_now();
        fogk_chunks(&FKS.g_chunks, zm);
        for (uint32_t j = 0; j < FK.nc; j++) {   /* a piece the worker holds: built again here, not waited for */
            fogk_chunk *c = &FK.c[j];
            if (__atomic_load_n(&c->done, __ATOMIC_ACQUIRE)) continue;
            if (!c->o2) { while (!__atomic_load_n(&c->done, __ATOMIC_ACQUIRE)) { } continue; }   /* no spare memory: wait as vrw169 */
            fogn_lay L = FK.L[c->field];
            if (L.zm) L.zm = zm;
            c->rg = fogn_build_a(&L, FG[c->field].a, c->i0, c->i1, c->o2);
            c->mine = 1; FKS.rebuilt++;
        }
        FKS.help_us += vrw_cpu_now() - t1;
    }
    FKS.wait_us += vrw_cpu_now() - t0;
    return 1;
}
static uint32_t fogk_draw(unsigned field){
    uint32_t drawn = 0;
    for (uint32_t j = 0; j < FK.nc; j++) {
        const fogk_chunk *c = &FK.c[j];
        if (c->field != field) continue;
        const fogn_built r = c->mine ? c->rg : c->r;
        fogn_culled += r.culled; FZ.dimmed += r.dimmed; FZ.hidden += r.hidden; FZ.puffs += r.drawn;
        if (r.drawn) (void)vrw_im3d_quads_draw(c->mine ? c->o2 : c->o, r.drawn);
        drawn += r.drawn;
    }
    return drawn;
}
static void fogk_report(void){
    const double fr = FKS.frames ? (double)FKS.frames : 1.0;
    fprintf(stderr, "VRW FOGK off=%d cpu1=%d frames=%llu kicks=%llu used=%llu mismatch=%llu dropped=%llu no_room=%llu no_spare=%llu game_all=%llu chunks_worker=%llu chunks_game=%llu rebuilt=%llu "
            "maps_worker=%llu maps_game=%llu map_late=%llu settles=%llu kick_ms=%.3f mask_ms=%.3f help_ms=%.3f settle_ms=%.3f worker_ms=%.3f "
            "(ms a mask frame; kick + mask + settle = the game thread's part, worker = its own thread's)\n",
            fogk_off(), fogw_mask_now == (SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2), (unsigned long long)FKS.frames, (unsigned long long)FKS.kicks,
            (unsigned long long)FKS.used, (unsigned long long)FKS.mismatch, (unsigned long long)FKS.dropped, (unsigned long long)FKS.no_room, (unsigned long long)FKS.no_spare,
            (unsigned long long)FKS.game_all, (unsigned long long)FKS.w_chunks, (unsigned long long)FKS.g_chunks, (unsigned long long)FKS.rebuilt,
            (unsigned long long)FKS.w_maps, (unsigned long long)FKS.g_maps, (unsigned long long)FKS.map_late, (unsigned long long)FKS.settle_n,
            (double)FKS.kick_us / fr / 1000.0, (double)FKS.wait_us / fr / 1000.0, (double)FKS.help_us / fr / 1000.0, (double)FKS.settle_us / fr / 1000.0, (double)FKS.w_us / fr / 1000.0);
    memset(&FKS, 0, sizeof FKS);
}
/* VRW FOGS (diagnostic): the drawn puffs of layer A by their half size on the mask (pixels, from
 * the camera's right and up in clip space at the puff's w) and by grey, with the fragments each
 * group makes (the quad's box clipped to the mask's size; an estimate) */
static struct { uint64_t samples, drawn; double frags, rfrag[8], gfrag[7]; uint64_t rbin[8], gbin[7]; } FS;
static void fogn_stats(const fogn_view *k){
    if (!k) return;
    static const float redge[7] = { 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f };
    static const unsigned gedge[6] = { 2u, 4u, 8u, 16u, 32u, 64u };
    const float W = (float)FOGN_MASK_W, H = (float)FOGN_MASK_H;
    for (unsigned fi = 0; fi < FOGN_FIELDS; fi++) {
        const fogn_field *f = &FG[fi];
        if (!f->used || !f->a || !f->na || !f->p.texture) continue;
        fogn_lay L; fogn_lay_make(&L, f, k);
        if (!L.cull) continue;
        for (uint32_t i = 0; i < f->na; i++) {
            const float x = f->a[i].x, py = f->a[i].y, z = f->a[i].z, y = L.base + py;
            const float d = L.m8 * (x - L.m12) + L.m9 * (y - L.m13) + L.m10 * (z - L.m14);
            if (!(L.near_z < d)) continue;
            float fade = d < L.near_z + 0.5f ? (d - L.near_z) * 2.0f : 1.0f;
            fade *= fogn_band(py, L.height, L.band);
            const uint8_t g = fogn_grey(fade * L.bright);
            if (!g) continue;
            const float c0 = x * L.vp[0] + y * L.vp[4] + z * L.vp[8] + L.vp[12];
            const float c1 = x * L.vp[1] + y * L.vp[5] + z * L.vp[9] + L.vp[13];
            const float c3 = x * L.vp[3] + y * L.vp[7] + z * L.vp[11] + L.vp[15];
            if (c0 - c3 > L.tp[0] || c0 + c3 < L.tn[0] || c1 - c3 > L.tp[1] || c1 + c3 < L.tn[1]) continue;
            if (!(c3 > 0.0f)) continue;
            const float rx = L.s * fabsf(L.r0) / c3 * W * 0.5f, ry = L.s * fabsf(L.u1) / c3 * H * 0.5f;
            const float fr = fminf(2.0f * rx, W) * fminf(2.0f * ry, H), rm = fmaxf(rx, ry);
            unsigned rb = 0; while (rb < 7u && rm >= redge[rb]) rb++;
            unsigned gb = 0; while (gb < 6u && g > gedge[gb]) gb++;
            FS.drawn++; FS.frags += fr; FS.rbin[rb]++; FS.rfrag[rb] += fr; FS.gbin[gb]++; FS.gfrag[gb] += fr;
        }
    }
    FS.samples++;
}
static void fogn_ab_report(void){
    static const char *const nm[2] = { "old", "new" };
    for (unsigned p = 0; p < 2u; p++) {
        if (!FAB[p].frames) continue;
        const double f = (double)FAB[p].frames * 1000.0;
        const uint64_t *u = FAB[p].us;
        fprintf(stderr, "VRW FOGAB phase=%s frames=%llu fog_ms=%.3f update_ms=%.3f mask_ms=%.3f build_ms=%.3f wait_ms=%.3f flush_ms=%.3f lit_ms=%.3f composite_ms=%.3f "
                "(ms a frame on the game thread; build = layer A's quads (new: the game thread's half), wait = for the worker's half, flush = the Im3D calls)\n",
                nm[p], (unsigned long long)FAB[p].frames, (double)(u[FAB_UPD] + u[FAB_MASK] + u[FAB_LIT] + u[FAB_COMP]) / f, (double)u[FAB_UPD] / f,
                (double)u[FAB_MASK] / f, (double)u[FAB_BUILD] / f, (double)u[FAB_WAIT] / f, (double)u[FAB_FLUSH] / f, (double)u[FAB_LIT] / f, (double)u[FAB_COMP] / f);
        memset(&FAB[p], 0, sizeof FAB[p]);
    }
    if (FS.samples) {
        const double n = (double)FS.samples;
        char rb[256], gb[256]; size_t rl = 0, gl = 0;
        for (unsigned i = 0; i < 8u; i++) rl += (size_t)snprintf(rb + rl, sizeof rb - rl, "%s%.1f/%.0f", i ? "," : "", (double)FS.rbin[i] / n, FS.rfrag[i] / n);
        for (unsigned i = 0; i < 7u; i++) gl += (size_t)snprintf(gb + gl, sizeof gb - gl, "%s%.1f/%.0f", i ? "," : "", (double)FS.gbin[i] / n, FS.gfrag[i] / n);
        fprintf(stderr, "VRW FOGS samples=%llu drawn=%.1f frags=%.0f mask=%ux%u half_px(<0.5,<1,<2,<4,<8,<16,<32,more)=%s grey(<=2,<=4,<=8,<=16,<=32,<=64,more)=%s "
                "(a sampled frame's layer A puffs/fragments per group)\n",
                (unsigned long long)FS.samples, (double)FS.drawn / n, FS.frags / n, FOGN_MASK_W, FOGN_MASK_H, rb, gb);
        memset(&FS, 0, sizeof FS);
    }
}

static unsigned fogn_target = VRW_FX_TARGET_COUNT;
/* vrw98 (diagnostic A/B): the mask drawn at half size (64 x 40, the top-left of the same target) in odd
 * 300-frame phases: a quarter of the puffs' pixels (vrw97d at the truck: the 128 x 80 mask 2.3 ms of
 * GPU for ~375k blended pixels). The composite then reads that rectangle. */
#define FOGN_SMALL_W 64u
#define FOGN_SMALL_H 40u
static int fogn_small_now(void){ return 0; }   /* vrw99: off again (vrw98d: no frame gain at the truck) */
static int fogn_mask_small;   /* the size this frame's mask was drawn at */
static int fogn_target_asked;
static uint64_t fogn_mask_frame = ~0ull;
static void fogn_mask_t_(const fogn_view *k);   /* vrw70: timed (VRW CPU fog, with the driver calls it makes) */
static void fogn_mask(const fogn_view *k){
    const uint64_t t0 = vrw_cpu_now(); fogn_mask_t_(k); const uint64_t us = vrw_cpu_now() - t0;
    vrw_cpu_add(VRW_CPU_FOG, us); fogn_ab_add(FAB_MASK, us); FAB[fogn_ab_new()].frames++;
    if (FOGN_STATS && (FN.mask_calls & 31u) == 0u) fogn_stats(k);
}
/* vrw90: the scene's depth in the mask, as on the PSP. The game's street function (08880008 /
 * 08880834) selects the mask buffer 04170000, which has its own depth 041C0000 (0898B390(0x15)),
 * clears it black, masks the colour (08983C38(0xFFFFFF)) and draws the world's depth there
 * (089655D0(camera, 0x83): sectors untextured and unlit; 08965B9C(0xD, 3)); then 088647AC draws the
 * puffs depth tested, depth not written (render states 6 = 1, 8 = 0). Before vrw90 the depth draws
 * went nowhere (a buffer that is not the screen) and the puffs were not tested: a puff behind
 * Travis or the truck covered them. Now: when the game selects that buffer (vrw_game_fog.inc
 * fog_buffer), the mask target is begun (black, depth far) and the draws that follow write depth
 * only (the driver's DEPTH_ONLY own blend); the mask then tests its puffs against it. */
static struct { int open; uint64_t frame, opened, used, unused, refused; uint64_t fn[2], fus[2], last; float far_sum; uint64_t far_n; } FD;
/* vrw91: how far from the eye a puff of layer A (the mask's) can be: the camera to the player, then
 * the layer's square around the player (half its diagonal), its height and twice a puff's size. The
 * depth draws farther than that cannot hide a puff (vrw_depth_limit). 0: no field. */
static float fogn_reach(const float eye[3], const float player[3]){
    float best = 0.0f;
    const float dx = eye[0] - player[0], dy = eye[1] - player[1], dz = eye[2] - player[2];
    const float cam = __builtin_sqrtf(dx * dx + dy * dy + dz * dz);
    for (unsigned i = 0; i < FOGN_FIELDS; i++) {
        const fogn_field *f = &FG[i];
        if (!f->used || !f->a || !f->na) continue;
        const float r = cam + 1.4143f * fabsf(f->p.radius_a) + fabsf(f->p.height) + 2.0f * fabsf(f->p.size_a);
        if (r > best) best = r;
    }
    return best;
}
static void fogn_target_make(void){
    if (!fogn_target_asked) { fogn_target_asked = 1; fogn_target = vrw_fx_target_new_depth(FOGN_MASK_W, FOGN_MASK_H); }
}
/* vrw91 (diagnostic A/B): the limit on in even 300-frame phases, off in odd ones; VRW FOGD: the frame
 * interval per phase */
static void fogn_depth_begin(const float *eye, const float *player){
    static const uint8_t black[4] = { 0, 0, 0, 0 };
    if (FD.open) return;
    const unsigned ph = (unsigned)(vrw_frames_shown() / 300u % 2u);
    { const uint64_t now = vrw_cpu_now(); if (FD.last && now - FD.last < 200000u) { FD.fn[ph]++; FD.fus[ph] += now - FD.last; } FD.last = now; }
    const float far = eye && player ? fogn_reach(eye, player) : 0.0f;   /* vrw92: always (vrw91d: ~1% cut, no cost) */
    if (far > 0.0f) { FD.far_sum += far; FD.far_n++; }
    fogn_target_make();
    if (fogn_target >= VRW_FX_TARGET_COUNT || vrw_fx_pass_room() < 3u || !vrw_fx_begin(VRW_FX_TARGET0 + fogn_target, 1, black)) { FD.refused++; return; }
    (void)vrw_object_blend(VRW_OBJ_BLEND_DEPTH_ONLY, 255u, 0, 0u);
    vrw_depth_limit(eye, far);   /* only while the mask's depth pass is open (fogn_depth_end clears it) */
    vrw_depth_objects_only(1);   /* vrw94: objects only (vrw93d: the world's sectors in the mask cost ~5 ms of GPU at the truck) */
    FD.open = 1; FD.frame = vrw_frames_shown(); FD.opened++;
}
/* the depth draws are over; 1 = the mask target is still the one drawn into (the puffs go on in it) */
static int fogn_depth_end(int to_picture){
    if (!FD.open) return 0;
    (void)vrw_object_blend(VRW_OBJ_BLEND_STATES, 255u, 0, 0u);
    vrw_depth_limit(NULL, 0.0f);   /* vrw91 */
    vrw_depth_objects_only(0);     /* vrw94 */
    FD.open = 0;
    if (!to_picture && FD.frame == vrw_frames_shown()) { FD.used++; return 1; }
    (void)vrw_fx_resume_picture(); FD.unused++;
    return 0;
}
static void fogn_mask_t_(const fogn_view *k){
    fogn_sync();
    FN.mask_calls++;
    static const uint8_t black[4] = { 0, 0, 0, 0 };
    const int depth = fogn_depth_end(!k);   /* vrw90 */
    if (!k) return;
    if (!depth) {
        fogn_target_make();
        if (fogn_target >= VRW_FX_TARGET_COUNT || vrw_fx_pass_room() < 2u) return;
        fogn_mask_small = fogn_small_now();
        if (!(fogn_mask_small ? vrw_fx_begin_region(VRW_FX_TARGET0 + fogn_target, 0u, 0u, FOGN_SMALL_W, FOGN_SMALL_H, 1, black)
                              : vrw_fx_begin(VRW_FX_TARGET0 + fogn_target, 1, black))) return;
    } else fogn_mask_small = 0;
    const int ahead = !depth && fogn_ab_new() && fogk_take(k);   /* vrw169: FZ, FZM and the quads made from the kick */
    if (!depth) FKS.frames++;
    if (!ahead) {
    if (depth) { FZ.on = 0; FZ.off++; } else fogn_slices(k);   /* vrw110: the old depth pass, when on, keeps the one-layer mask */
    FZ.occ = 0;   /* vrw115: the occlusion map of the last frames' depth */
    }
    if (!ahead) fogk_settle();   /* vrw170: a late worker done with FZM */
    if (!ahead && fogn_slices_want && !depth) {
        const uint64_t t0 = vrw_cpu_now();
        vrw_depth_map_request();
        uint32_t mw = 0, mh = 0; float n = 0.0f, f = 0.0f;
        const uint8_t *m = vrw_depth_map(&mw, &mh);
        if (m && mw == FOGN_OCC_W && mh == FOGN_OCC_H && vrw_camera_planes(&n, &f) && f > n && n > 0.0f) {
            /* vrw116: the map is uncached; one block copy (burst reads) instead of 2560 single reads (vrw115: 0.82 ms a frame) */
            static uint32_t w32[FOGN_OCC_W * FOGN_OCC_H];
            memcpy(w32, m, sizeof w32);
            const float nf = n * f, fn = f - n;
            for (uint32_t i = 0; i < FOGN_OCC_W * FOGN_OCC_H; i++) {
                const uint32_t t = w32[i];
                const float z = ((float)(t & 0xFFu) + (float)(t >> 8 & 0xFFu) * (1.0f / 255.0f)) * (1.0f / 255.0f);
                const float den = f - z * fn;
                FZM[i] = den > 1e-4f ? nf / den : 1e9f;
            }
            FZ.occ = 1; FZ.occ_frames++;
        }
        FZ.occ_us += vrw_cpu_now() - t0;
    }
    fogn_index_init();
    uint32_t saved[FOGN_RS];
    fogn_states_begin(saved, depth);   /* vrw90: depth tested when the scene's depth is in the mask */
    for (unsigned i = 0; i < FOGN_FIELDS; i++) {
        const fogn_field *f = &FG[i];
        if (!f->used || !f->a || !f->na) continue;
        if (!f->p.texture) { FN.no_texture++; continue; }
        (void)vrw_state_set(RS_RASTER, f->p.texture);
        if (ahead) { if (FK.on[i]) FN.mask_puffs += fogk_draw(i); }   /* vrw169; a field new since the kick: none, the next frame */
        else if (fogn_ab_new()) FN.mask_puffs += fogn_layer_a_new(f, k);
        else {
            const uint64_t t0 = vrw_cpu_now(), fl = fogn_flush_us;
            FN.mask_puffs += fogn_layer_a(f, k); fogn_flush();
            const uint64_t all = vrw_cpu_now() - t0, flush = fogn_flush_us - fl;
            FAB[0].us[FAB_BUILD] += all - flush; FAB[0].us[FAB_FLUSH] += flush;
        }
    }
    fogn_states_end(saved);
    if (vrw_fx_resume_picture()) fogn_mask_frame = vrw_frames_shown();
}
static void fogn_lit_t_(const fogn_view *k, const float *lm);   /* vrw70: timed (VRW CPU fog, with the driver calls it makes) */
static void fogn_lit(const fogn_view *k, const float *lm){ const uint64_t t0 = vrw_cpu_now(); fogn_lit_t_(k, lm); const uint64_t us = vrw_cpu_now() - t0; vrw_cpu_add(VRW_CPU_FOG, us); fogn_ab_add(FAB_LIT, us); }
static void fogn_lit_t_(const fogn_view *k, const float *lm){
    fogn_sync();
    FN.lit_calls++;
    if (!k) return;
    int any = 0;
    for (unsigned i = 0; i < FOGN_FIELDS; i++) any |= FG[i].used && FG[i].b && FG[i].nb;
    if (!any) return;
    if (!lm) { FN.lit_no_lamp++; return; }
    fogn_index_init();
    uint32_t saved[FOGN_RS];
    fogn_states_begin(saved, 1);
    for (unsigned i = 0; i < FOGN_FIELDS; i++) {
        const fogn_field *f = &FG[i];
        if (!f->used || !f->b || !f->nb) continue;
        if (!f->p.texture) { FN.no_texture++; continue; }
        (void)vrw_state_set(RS_RASTER, f->p.texture);
        FN.lit_puffs += fogn_layer_b(f, k, lm); fogn_flush();
        if (++LPF.calls % 600u == 0u) { fprintf(stderr, "VRW LITPUFF calls=600 drawn=%llu over255=%llu\n", (unsigned long long)LPF.drawn, (unsigned long long)LPF.over); LPF.drawn = LPF.over = 0; }   /* vrw261 */
    }
    fogn_states_end(saved);
}
/* the picture mixed towards the fog colour by the mask, in one draw: colour = fog, alpha = mask,
 * src x alpha + dst x (1 - alpha). only: the picture = fog colour x mask */
static void fogn_composite_t_(const uint8_t rgb[3], int only);   /* vrw70: timed (VRW CPU fog, with the driver calls it makes) */
static void fogn_composite(const uint8_t rgb[3], int only){ const uint64_t t0 = vrw_cpu_now(); fogn_composite_t_(rgb, only); const uint64_t us = vrw_cpu_now() - t0; vrw_cpu_add(VRW_CPU_FOG, us); fogn_ab_add(FAB_COMP, us); }
static void fogn_composite_t_(const uint8_t rgb[3], int only){
    fogn_sync();
    if (fogn_mask_frame != vrw_frames_shown()) return;
    const uint8_t fog[4] = { rgb[0], rgb[1], rgb[2], 255 };
    const vrw_fx_draw_state put = { 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    const vrw_fx_draw_state mix = { 1, VRW_FXB_SRC_ALPHA, VRW_FXB_ONE_MINUS_SRC_ALPHA, VRW_FXE_ADD, 0, 0, 0, 0, 1 };
    int ok = vrw_fx_source(VRW_FX_TARGET0 + fogn_target, VRW_FXS_LINEAR, VRW_FXS_CLAMP, VRW_FXS_CLAMP);
    /* vrw98: the half-size mask's rectangle (texel centres at its edges: the rest of the target is older) */
    const float u0 = fogn_mask_small ? 0.5f / FOGN_MASK_W : 0.0f, v0 = fogn_mask_small ? 0.5f / FOGN_MASK_H : 0.0f;
    const float u1 = fogn_mask_small ? (FOGN_SMALL_W - 0.5f) / FOGN_MASK_W : 1.0f, v1 = fogn_mask_small ? (FOGN_SMALL_H - 0.5f) / FOGN_MASK_H : 1.0f;
    if (FZ.on && FZ.frame == vrw_frames_shown()) {   /* vrw110: the mask in depth slices */
        if (only) {   /* the picture = the fog colour x all three slices */
            const vrw_fx_draw_state all = { 1, VRW_FXB_SRC_ALPHA, VRW_FXB_ZERO, VRW_FXE_ADD, 0, 0, 0, 0, 1, 0, 0.0f };
            ok = ok && vrw_fx_program(VRW_FXP_FOG_SLICE, NULL, NULL, 3u) && vrw_fx_quad(0, 0, 1, 1, u0, v0, u1, v1, fog, &all);
            FZ.comps_only++;
        } else {   /* vrw111: at the boundary FZ.z[2]: the picture farther = the whole mask, nearer = the red (in front) */
            vrw_fx_draw_state far_st = mix, near_st = mix;
            far_st.ztest = 1u; far_st.z = FZ.z[2]; near_st.ztest = 2u; near_st.z = FZ.z[2];
            ok = ok && vrw_fx_program(VRW_FXP_FOG_SLICE, NULL, NULL, 3u) && vrw_fx_quad(0, 0, 1, 1, u0, v0, u1, v1, fog, &far_st);
            ok = ok && vrw_fx_program(VRW_FXP_FOG_SLICE, NULL, NULL, 0u) && vrw_fx_quad(0, 0, 1, 1, u0, v0, u1, v1, fog, &near_st);
            FZ.comps++;
        }
    } else if (only) ok = ok && vrw_fx_program(VRW_FXP_CONST, NULL, NULL, 0) && vrw_fx_quad(0, 0, 1, 1, u0, v0, u1, v1, fog, &put);
    else {
        FZ.old++;
        static uint8_t lut[256][4]; static int lut_ok;   /* the mask's red as alpha, colour white */
        if (!lut_ok) { for (unsigned i = 0; i < 256u; i++) { lut[i][0] = lut[i][1] = lut[i][2] = 255u; lut[i][3] = (uint8_t)i; } lut_ok = 1; }
        ok = ok && vrw_fx_program(VRW_FXP_LUT_CHANNEL, (const uint8_t (*)[4])lut, NULL, 0) && vrw_fx_quad(0, 0, 1, 1, u0, v0, u1, v1, fog, &mix);
    }
    vrw_fx_plain();
    if (ok) { FN.composites++; FN.only += (unsigned)only; } else FN.refused++;
}
static void fogn_report(void){
    fogn_sync();
    fprintf(stderr, "VRW FOGN worker state=%d steps=%llu waits=%llu wait_ms=%.2f steals=%llu steal_ms=%.2f\n", fogw_state, (unsigned long long)fogw_steps, (unsigned long long)fogw_waits, (double)fogw_wait_us / 1000.0,
            (unsigned long long)fogw_steals, (double)fogw_steal_us / 1000.0);
    unsigned live = 0; for (unsigned i = 0; i < FOGN_FIELDS; i++) live += (unsigned)FG[i].used;
    for (unsigned i = 0; i < FOGN_FIELDS; i++) {   /* the clouds' texture as the driver holds it (the rectangles: vrw68) */
        if (!FG[i].used) continue;
        vrw_texture_desc d;
        const int known = FG[i].p.texture && vrw_texture_query(FG[i].p.texture, &d);
        if (!known) { fprintf(stderr, "VRW FOGN texture slot=%u known=0\n", i); continue; }
        fprintf(stderr, "VRW FOGN texture slot=%u known=1 %ux%u format=%u ready=%u transparent=%u palette_bytes=%u palette_held=%u draw_copy=%u\n",
                i, (unsigned)d.w, (unsigned)d.h, d.format, d.ready, d.transparent, (unsigned)d.palette_bytes, d.palette_held, d.draw_copy);
    }
    fprintf(stderr, "VRW FOGN fields=%u updates=%llu puffs=%llu seeds=%llu mask_calls=%llu mask_puffs=%llu lit_calls=%llu lit_puffs=%llu "
            "lit_no_lamp=%llu no_texture=%llu composites=%llu only=%llu refused=%llu mask=%ux%u off_view=%llu\n",
            live, (unsigned long long)FN.updates, (unsigned long long)FN.puffs, (unsigned long long)FN.seeds, (unsigned long long)FN.mask_calls,
            (unsigned long long)FN.mask_puffs, (unsigned long long)FN.lit_calls, (unsigned long long)FN.lit_puffs, (unsigned long long)FN.lit_no_lamp,
            (unsigned long long)FN.no_texture, (unsigned long long)FN.composites, (unsigned long long)FN.only, (unsigned long long)FN.refused,
            FOGN_MASK_W, FOGN_MASK_H, (unsigned long long)fogn_culled);
    fprintf(stderr, "VRW FOGD depth_opened=%llu used_by_mask=%llu ended_without_mask=%llu refused=%llu limit_on_frame_ms=%.3f frames=%llu limit_off_frame_ms=%.3f frames=%llu mean_far=%.1f\n",   /* vrw90, vrw91 */
            (unsigned long long)FD.opened, (unsigned long long)FD.used, (unsigned long long)FD.unused, (unsigned long long)FD.refused,
            FD.fn[0] ? (double)FD.fus[0] / 1000.0 / (double)FD.fn[0] : 0.0, (unsigned long long)FD.fn[0],
            FD.fn[1] ? (double)FD.fus[1] / 1000.0 / (double)FD.fn[1] : 0.0, (unsigned long long)FD.fn[1], FD.far_n ? (double)(FD.far_sum / (float)FD.far_n) : 0.0);
    FD.fn[0] = FD.fn[1] = FD.fus[0] = FD.fus[1] = 0; FD.far_sum = 0.0f; FD.far_n = 0;
    fprintf(stderr, "VRW FOGZ slices=%d want=%d sliced_masks=%llu not_sliced=%llu composites=%llu only=%llu one_layer=%llu mean_player_depth=%.2f z=%.4f,%.4f,%.4f "
            "by_depth_frame_ms=%.3f/%llu one_layer_frame_ms=%.3f/%llu occ_masks=%llu occ_map_ms=%.3f puffs=%llu dimmed=%llu hidden=%llu\n",   /* vrw110, vrw115 */
            FOGN_SLICES, fogn_slices_want, (unsigned long long)FZ.frames, (unsigned long long)FZ.off, (unsigned long long)FZ.comps, (unsigned long long)FZ.comps_only,
            (unsigned long long)FZ.old, FZ.frames ? FZ.dsum / (double)FZ.frames : 0.0, (double)FZ.z[0], (double)FZ.z[1], (double)FZ.z[2],
            FZ.tn[1] ? (double)FZ.tus[1] / 1000.0 / (double)FZ.tn[1] : 0.0, (unsigned long long)FZ.tn[1], FZ.tn[0] ? (double)FZ.tus[0] / 1000.0 / (double)FZ.tn[0] : 0.0, (unsigned long long)FZ.tn[0], (unsigned long long)FZ.occ_frames,
            FZ.occ_frames ? (double)FZ.occ_us / 1000.0 / (double)FZ.occ_frames : 0.0, (unsigned long long)FZ.puffs, (unsigned long long)FZ.dimmed, (unsigned long long)FZ.hidden);
    FZ.frames = FZ.off = FZ.comps = FZ.comps_only = FZ.old = 0; FZ.dsum = 0.0; FZ.tn[0] = FZ.tn[1] = FZ.tus[0] = FZ.tus[1] = 0; FZ.soft = 0; FZ.occ_frames = FZ.occ_us = FZ.dimmed = FZ.hidden = FZ.puffs = 0;
    fogn_ab_report();   /* vrw85 */
}
