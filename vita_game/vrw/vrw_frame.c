/* The Vita RenderWare driver: the frame. Rules: VRW_RULES_RU.md.
 *
 * CameraBeginUpdate makes a camera current; CameraClear records the displayed target's
 * clear as a draw in the game's order (vrw_draw.c); CameraEndUpdate ends it; RasterShowRaster hands the frame to the render thread
 * (vrw_render.c) through the platform's present. The displayed target is the raster
 * RasterShowRaster shows: until the first show, a camera raster counts as displayed. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_internal.h"
#include "vrw_cpu.h"
#include "vrw_draw_int.h"

enum { T_CAMERA = 2 };                       /* RwRasterType */
enum { CLEAR_IMAGE = 1, CLEAR_Z = 2, CLEAR_STENCIL = 4 };   /* RwCameraClearMode */

vrw_job vrw_current_job = { .buffer = -1 };
static vrw_job F;                            /* the frame being described (game thread) */
static vrw_id shown;                         /* the raster the last frame showed */
static uint32_t screen_w, screen_h;
/* the current camera, its view and fog (vrw_camera_begin / view / end) and whether the game draws into another buffer
 * than the screen (vrw23, vrw_draw_buffer). split: the game thread's (CAM0) and the scene builder's (CAM1: a mark's
 * capture, vrw_cam_use); vrw_internal.h vrw_cam_state */
static vrw_cam_state CAM0, CAM1;
static inline vrw_cam_state *cam(void){ return vrw_sp_here() ? &CAM1 : &CAM0; }
void vrw_cam_capture(vrw_cam_state *out){ *out = CAM0; }
void vrw_cam_use(const vrw_cam_state *in){ CAM1 = *in; }
static struct { uint64_t frames, begins, begins_displayed, clears, clears_displayed, old_presents, off_buffer_sets, off_buffer_clears; } S;
void vrw_draw_buffer(int on_screen){ VQ_SYNC(); VRW_CPU0_ONLY(); CAM0.off_buffer = !on_screen; if (!on_screen) S.off_buffer_sets++; }

/* (split: read by the builder too: one 64-bit atomic read, the game thread the only writer) */
uint64_t vrw_frames_shown(void){ return __atomic_load_n(&S.frames, __ATOMIC_RELAXED); }
unsigned vrw_a1_phase(void);   /* A1 (vrw_draw.c) */

/* diagnostic (vrw19): the A/B phases (vrw_internal.h); the time of each slot summed over the
 * phase's frames, the gaps between shown frames */
static uint64_t ab_us[VRW_AB_SLOTS], ab_gap_us, ab_last;
unsigned vrw_ab_phase(void){ VQ_SYNC(); return (unsigned)(S.frames / VRW_AB_FRAMES % VRW_AB_PHASES); }
/* vrw192a: the display thread's totals (VRW_PT_*, vrw_job.h), never reset: read as differences */
static uint64_t pt_tot[VRW_PT_END - VRW_PT_FLIPS];
void vrw_ab_add(unsigned slot, uint64_t us){
    if (slot >= VRW_PT_FLIPS && slot < VRW_PT_END) { __atomic_add_fetch(&pt_tot[slot - VRW_PT_FLIPS], us, __ATOMIC_RELAXED); return; }   /* display thread: no queue sync */
    VQ_SYNC();
    if (slot < VRW_AB_SLOTS) __atomic_add_fetch(&ab_us[slot], us, __ATOMIC_RELAXED);
}
typedef struct { uint64_t flips, us, rows; } pt_snap;
static pt_snap pt_now(void){
    pt_snap s = { __atomic_load_n(&pt_tot[0], __ATOMIC_RELAXED), __atomic_load_n(&pt_tot[1], __ATOMIC_RELAXED), __atomic_load_n(&pt_tot[2], __ATOMIC_RELAXED) };
    return s;
}
static void ab_frame(void){
    const uint64_t now = vrwb_time_us();
    if (ab_last) ab_gap_us += now - ab_last;
    ab_last = now;
    if (S.frames % VRW_AB_FRAMES) return;
    const double n = (double)VRW_AB_FRAMES;
    uint64_t u[VRW_AB_SLOTS];
    for (unsigned i = 0; i < VRW_AB_SLOTS; i++) u[i] = __atomic_exchange_n(&ab_us[i], 0, __ATOMIC_RELAXED);
    /* the cost of one clock read (the split below takes 5 a mesh) */
    const uint64_t c0 = vrwb_time_us();
    for (unsigned i = 0; i < 1000u; i++) (void)vrwb_time_us();
    const double clock_us = (double)(vrwb_time_us() - c0) / 1000.0;
    const unsigned ph = (unsigned)((S.frames - 1u) / VRW_AB_FRAMES % VRW_AB_PHASES);
    fprintf(stderr, "VRW AB phase=%u frames=%u frame_ms=%.2f fps=%.1f game_fence_ms=%.2f game_join_ms=%.2f game_mesh_ms=%.2f render_claim_ms=%.2f render_replay_ms=%.2f render_end_ms=%.2f clock_us=%.3f" "\n",
            ph, VRW_AB_FRAMES, ab_gap_us / 1000.0 / n, ab_gap_us ? n * 1.0e6 / (double)ab_gap_us : 0.0,
            u[VRW_AB_FENCE] / 1000.0 / n, u[VRW_AB_JOIN] / 1000.0 / n, u[VRW_AB_MESH] / 1000.0 / n,
            u[VRW_AB_CLAIM] / 1000.0 / n, u[VRW_AB_REPLAY] / 1000.0 / n, u[VRW_AB_END] / 1000.0 / n, clock_us);
    fprintf(stderr, "VRW AB2 phase=%u gpu_ms=%.2f gpu_samples=%llu d2=%.1f area2d_kpx=%.1f clears=%.2f d3=%.1f idx3=%.0f cut3=%.1f blend3=%.1f texels_k=%.0f pal3=%.1f wrap3=%.1f" "\n",
            ph, u[VRW_AB_GPUN] ? u[VRW_AB_GPU] / 1000.0 / (double)u[VRW_AB_GPUN] : 0.0, (unsigned long long)u[VRW_AB_GPUN],
            u[VRW_AB_D2] / n, u[VRW_AB_AREA2] / 1000.0 / n, u[VRW_AB_CLEARS] / n, u[VRW_AB_D3] / n, u[VRW_AB_IDX3] / n,
            u[VRW_AB_CUT3] / n, u[VRW_AB_BLEND3] / n, u[VRW_AB_TEXK] / n, u[VRW_AB_PAL3] / n, u[VRW_AB_WRAP3] / n);
    fprintf(stderr, "VRW AB3 phase=%u at_redundant=%.1f kept_zwrite=%.1f kept_ref=%.1f kept_func=%.1f kept_blend=%.1f kept_stencil=%.1f lit_draws=%.1f lights_per_lit=%.2f" "\n",
            ph, u[VRW_AB_AT_RED] / n, u[VRW_AB_AT_ZW] / n, u[VRW_AB_AT_REF] / n, u[VRW_AB_AT_FUNC] / n, u[VRW_AB_AT_BLEND] / n, u[VRW_AB_AT_STENCIL] / n,
            u[VRW_AB_LITD] / n, u[VRW_AB_LITD] ? (double)u[VRW_AB_LIGHTS] / (double)u[VRW_AB_LITD] : 0.0);
    ab_gap_us = 0;
}

static int displayed(const vrw_target *t){ return t && (shown ? t->raster == shown : t->type == T_CAMERA); }

int vrw_camera_begin(vrw_id camera, const vrw_target *t){ VQ_SYNC(); VRW_CPU0_ONLY(0); vrw_tick(16);
    if (!camera) return 0;
    S.begins++;
    vrw_cam_state *const k = &CAM0;
    k->off_buffer = 0;   /* the PSP driver starts a camera's list on the screen */
    k->camera = camera; k->displayed = displayed(t);
    k->w = t ? t->w : 0u; k->h = t ? t->h : 0u;
    if (k->displayed && k->w && k->h) { screen_w = k->w; screen_h = k->h; }
    if (k->displayed) S.begins_displayed++;
    return 1;
}

int vrw_camera_clear(vrw_id camera, const vrw_target *t, const uint8_t rgba[4], uint32_t mode){ VQ_SYNC(); VRW_CPU0_ONLY(0); vrw_tick(17);
    const int off_buffer = CAM0.off_buffer;
    (void)camera;
    S.clears++;
    if (!displayed(t) || !(mode & (CLEAR_IMAGE | CLEAR_Z | CLEAR_STENCIL))) return 1;
    if (off_buffer && vrw_draw_in_depth_target()) {   /* F2: a clear of the target the game draws into now */
        uint32_t c = 0;
        if ((mode & CLEAR_IMAGE) && rgba) c = (uint32_t)rgba[0] | (uint32_t)rgba[1] << 8 | (uint32_t)rgba[2] << 16 | (uint32_t)rgba[3] << 24;
        vrw_draw_clear(mode & (CLEAR_IMAGE | CLEAR_Z | CLEAR_STENCIL), c);
        return 1;
    }
    if (off_buffer) { S.off_buffer_clears++; return 1; }   /* vrw23: a clear of the fog mask / an effect buffer */
    S.clears_displayed++;
    F.clear_flags |= mode & (CLEAR_IMAGE | CLEAR_Z | CLEAR_STENCIL);
    uint32_t c = 0;
    if ((mode & CLEAR_IMAGE) && rgba) F.clear_rgba = c = (uint32_t)rgba[0] | (uint32_t)rgba[1] << 8 | (uint32_t)rgba[2] << 16 | (uint32_t)rgba[3] << 24;
    vrw_draw_clear(mode & (CLEAR_IMAGE | CLEAR_Z | CLEAR_STENCIL), c);   /* in order with the draws (vrw_draw.c) */
    return 1;
}

/* the camera's view and projection (row vectors: clip = v * view * projection). The camera
 * looks along its frame's at row; the eye is its position moved by the view offset. The
 * projection maps the view window at distance 1 (perspective) or the window itself
 * (parallel) to clip space, depth -1 at near, 1 at far. Checked on the PC against 4382 recorded
 * frames in F1 (f1_view_from_camera). */
/* (split: the calling producer's camera, cam()) */
int vrw_camera_eye(float eye[3]){ VQ_SYNC(); const vrw_cam_state *k = cam(); if (!k->eye_ok || !k->vp_ok || !k->camera) return 0; eye[0] = k->eye[0]; eye[1] = k->eye[1]; eye[2] = k->eye[2]; return 1; }
/* the camera's fog: start (its fog plane) and end (its far plane), perspective cameras only; vrw114: the perspective
 * camera's near and far planes */
int vrw_camera_near_far(float *n, float *f){ VQ_SYNC(); const vrw_cam_state *k = cam(); *n = k->cam_near; *f = k->cam_far; return k->nf_ok && k->vp_ok; }
int vrw_camera_planes(float *n, float *f){ return vrw_camera_near_far(n, f); }   /* vrw115 (vrw_driver.h) */
int vrw_fog_range(float *start, float *end){ VQ_SYNC(); const vrw_cam_state *k = cam(); *start = k->fog_start; *end = k->fog_end; return k->fog_ok && k->vp_ok; }
static void unit3(float *v){ const float q = v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; if (q > 1e-14f) { const float k = 1.0f / sqrtf(q); v[0] *= k; v[1] *= k; v[2] *= k; } }
static void cross3(float *o, const float *a, const float *b){ o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
/* vrw52: the camera's frame matrix (vrw_camera_ltm) */
const float *vrw_camera_ltm(void){ VQ_SYNC(); const vrw_cam_state *k = cam(); return k->ltm_ok && k->camera ? k->ltm : NULL; }
void vrw_camera_view(const vrw_camera_info *c){ VQ_SYNC();
    vrw_cam_state *const k = cam();
    float *const VP = k->vp;
    k->vp_ok = 0; k->fog_ok = 0; k->eye_ok = 0; k->ltm_ok = 0; k->nf_ok = 0;
    if (c) { memcpy(k->ltm, c->ltm, sizeof k->ltm); k->ltm_ok = 1; }
    if (c && c->projection != 2u && c->far_z > 0.0f) { k->fog_start = c->fog_z; k->fog_end = c->far_z; k->fog_ok = 1; }
    if (!c || !(c->near_z > 0.0f) || !(c->far_z > c->near_z) || !(c->window[0] > 0.0f) || !(c->window[1] > 0.0f)) return;
    const float *m = c->ltm, vx = c->offset[0], vy = c->offset[1];
    float eye[3], f[3], up[3], r[3], u[3];
    for (unsigned i = 0; i < 3u; i++) { eye[i] = m[12 + i] + (m[4 + i] * vy - m[i] * vx); f[i] = m[8 + i]; up[i] = m[4 + i]; }
    if (c->projection != 2u) { k->eye[0] = eye[0]; k->eye[1] = eye[1]; k->eye[2] = eye[2]; k->eye_ok = 1; k->cam_near = c->near_z; k->cam_far = c->far_z; k->nf_ok = 1; }
    unit3(f); unit3(up); cross3(r, f, up); unit3(r); cross3(u, r, f);
    float V[16] = { 0 };
    for (unsigned i = 0; i < 3u; i++) { V[4 * i] = r[i]; V[4 * i + 1] = u[i]; V[4 * i + 2] = -f[i]; }
    V[12] = -(eye[0] * r[0] + eye[1] * r[1] + eye[2] * r[2]); V[13] = -(eye[0] * u[0] + eye[1] * u[1] + eye[2] * u[2]);
    V[14] = eye[0] * f[0] + eye[1] * f[1] + eye[2] * f[2]; V[15] = 1.0f;
    float P[16] = { 0 }; const float n = c->near_z, fa = c->far_z;
    if (c->projection == 2u) {
        const float w = 1.0f / c->window[0], h = 1.0f / c->window[1];
        P[0] = w; P[5] = h; P[8] = w * vx; P[9] = h * vy; P[10] = -2.0f / (fa - n);
        P[12] = -(w * vx); P[13] = -(h * vy); P[14] = -(fa + n) / (fa - n); P[15] = 1.0f;
    } else {
        const float wx = c->window[0] * n, wy = c->window[1] * n, cx = -(vx * n), cy = -(vy * n);
        const float l = cx - wx, bo = cy - wy, ri = wx + cx, t = wy + cy;
        P[0] = 2.0f * n / (ri - l); P[5] = 2.0f * n / (t - bo); P[8] = (l + ri) / (ri - l); P[9] = (bo + t) / (t - bo);
        P[10] = -(fa + n) / (fa - n); P[11] = -1.0f; P[14] = -(2.0f * fa * n) / (fa - n);
    }
    for (unsigned i = 0; i < 4u; i++) for (unsigned j = 0; j < 4u; j++)
        VP[4 * i + j] = V[4 * i] * P[j] + V[4 * i + 1] * P[4 + j] + V[4 * i + 2] * P[8 + j] + V[4 * i + 3] * P[12 + j];
    k->vp_ok = 1;
}
/* vrw55: an open light view's own (vrw_draw_light_view) in place of the camera's */
/* vrw71: the view-projection the next 3D draws take, copied (row vectors: clip = (x, y, z, 1) x vp); 0 = none */
int vrw_view_projection_copy(float out[16]){ const float *p = vrw_view_projection(); if (!p) return 0; memcpy(out, p, 16u * sizeof *out); return 1; }
const float *vrw_view_projection(void){ const float *lv = vrw_draw_light_view(NULL, NULL); const vrw_cam_state *k = cam(); return lv ? lv : k->vp_ok && k->camera ? k->vp : NULL; }

int vrw_camera_end(void){ VQ_SYNC(); VRW_CPU0_ONLY(0); vrw_tick(18); CAM0.camera = 0; CAM0.displayed = 0; CAM0.w = CAM0.h = 0; return 1; }

/* Im2D draws go to the current camera's raster when it is the displayed one */
/* F2: also while the game draws into another buffer that an effect target with depth stands for
 * (vrw_fx_target_new_depth): the draws go into that pass */
/* vrw55: and always while a light view is open (its rectangle's size; vrw_draw.c keeps 2D draws, sprites
 * and clears out of it) */
int vrw_draw_target(uint32_t *w, uint32_t *h){
    if (vrw_draw_light_view(w, h)) return 1;
    const vrw_cam_state *k = cam();   /* split: the builder's is its mark's, as captured */
    *w = k->w; *h = k->h; return k->camera && k->displayed && (!k->off_buffer || vrw_draw_in_depth_target());
}
int vrw_screen_size(uint32_t *w, uint32_t *h){ VQ_SYNC(); *w = screen_w; *h = screen_h; return screen_w && screen_h; }

/* the frame pipeline: the previous frame's render finished (its fence to its buffer set), this
 * frame to the render thread, the game goes on into the next buffer set at once. The render
 * thread reads vrw_current_job only between the hand-over and the wait. */
/* vrw31: one thread at a time hands a frame over (the game's, or a held frame from the loading
 * thread); the game's waits, a held frame is skipped */
static int handing;
static uint64_t fades, fades_skipped, fades_first;
/* vrw155 (diagnostic): a profiler's marks around the parts of the frame's show (1 the frame's job, 2 the wait for the
 * render thread, 3 the fence and the hand-over, 4 the next frame's buffers, 5 the reports every 60 frames, 6 the A/B and
 * CPU frame bookkeeping, 7 the transition note); NULL: no marks */
void (*vrw_section_hook)(unsigned id, int on);
#define VRW_SEC(id, on) do { if (vrw_section_hook) vrw_section_hook((id), (on)); } while (0)
static int hand_claim(int wait){
    for (;;) {
        int expect = 0;
        if (__atomic_compare_exchange_n(&handing, &expect, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
        if (!wait) return 0;
        vrwb_sleep_us(200);
    }
}
static void hand_release(void){ __atomic_store_n(&handing, 0, __ATOMIC_RELEASE); }
/* vrw186 (diagnostic): one handed frame's whole command list (VRW JOBDUMP / JD lines), every 1500th frame, at most 16:
 * split on (way=gpu: hand_gpu) and off (way=old: hand_over) at one spot, diffed offline (draw order, state, textures) */
static uint32_t jd_hash(const void *p, unsigned n){ const uint8_t *b = p; uint32_t h = 2166136261u; for (unsigned i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; } return h; }
static uint64_t jd_frames; static unsigned jd_dumps;
static void job_dump(const vrw_job *j, const char *way){
    if (++jd_frames % 1500u != 0u || jd_dumps >= 16u || !j->cmds) return;
    jd_dumps++;
    fprintf(stderr, "VRW JOBDUMP n=%u way=%s frame=%llu cmds=%u passes=%u buffer=%d\n", jd_dumps, way, (unsigned long long)jd_frames, (unsigned)j->ncmds, (unsigned)j->npasses, j->buffer);
    for (uint32_t p = 0; p < j->npasses; p++) {
        const vrw_pass *q = &j->passes[p];
        fprintf(stderr, "JDP %u %u first=%u t=%u %ux%u clear=%u depth=%u early=%u r=%u,%u,%u,%u\n", jd_dumps, (unsigned)p, (unsigned)q->first_cmd, (unsigned)q->target,
                (unsigned)q->w, (unsigned)q->h, (unsigned)q->clear, (unsigned)q->depth, (unsigned)q->early, (unsigned)q->rx, (unsigned)q->ry, (unsigned)q->rw, (unsigned)q->rh);
    }
    for (uint32_t i = 0; i < j->ncmds; i++) {
        const vrw_cmd *c = &j->cmds[i];
        fprintf(stderr, "JD %u %u 3d=%u pr=%u n=%u tex=%08X tx=%u vb=%08X lit=%u sk=%u w=%u bl=%u%u%u%u cm=%X z=%u%u at=%u%u fog=%u cull=%u st=%u env=%u recv=%u proj=%u src=%u fx=%u clr=%u\n",
                jd_dumps, (unsigned)i, (unsigned)c->is3d, (unsigned)c->prim, (unsigned)c->nidx, (unsigned)jd_hash(&c->tex, sizeof c->tex), (unsigned)c->textured,
                (unsigned)(uintptr_t)c->vbuf, c->lit ? 1u : 0u, c->skin ? 1u : 0u, (unsigned)c->world, (unsigned)c->blend_on, (unsigned)c->src, (unsigned)c->dst, (unsigned)c->eq,
                (unsigned)c->colour_mask, (unsigned)c->ztest, (unsigned)c->zwrite, (unsigned)c->at_on, (unsigned)c->at_redundant, (unsigned)c->fog, (unsigned)c->cull,
                (unsigned)c->st_func, (unsigned)c->env, (unsigned)c->recv, (unsigned)c->proj, (unsigned)c->tsrc, (unsigned)c->fx, (unsigned)c->clear);
    }
}
static uint8_t pt_req; static uint16_t pt_zone;   /* vrw134: the request the next job carries to the backend */
static float pt_cpu[15]; static char pt_label[40];   /* vrw230: carried with pt_req 2 (vrw_job.h point_cpu) */
static uint8_t lv_req;   /* vrw231 (B39): vrw_level_changed, for the next job (vrw_job.h fx_release) */
void vrw_spot_level_reset(void);   /* vrw233: vrw_draw.c */
void vrw_level_changed(void){ VQ_SYNC(); lv_req = 1u; vrw_spot_level_reset(); fprintf(stderr, "VRW LEVEL changed: effect targets to be freed\n"); }
static void hand_over(const vrw_job *job){
    const uint64_t at = vrwb_time_us();
    const int sec = !vrw_sp_here();   /* split: the profiler's marks are the game thread's (the builder may hand over) */
    if (sec) VRW_SEC(2u, 1);
    vrwb_present_wait();
    if (sec) VRW_SEC(2u, 0);
    vrw_ab_add(VRW_AB_JOIN, vrwb_time_us() - at);
    if (sec) VRW_SEC(3u, 1);
    vrw_draw_fence(&vrw_current_job);
    vrw_current_job = *job;
    if (pt_req) { vrw_current_job.point_req = pt_req; vrw_current_job.point_zone = pt_zone; memcpy(vrw_current_job.point_cpu, pt_cpu, sizeof pt_cpu); memcpy(vrw_current_job.point_label, pt_label, sizeof pt_label); pt_req = 0u; }   /* vrw134, vrw230 */
    vrw_current_job.fx_release = lv_req; lv_req = 0u;   /* vrw231 */
    job_dump(job, "old");   /* vrw186 */
    vrwb_present();
    if (sec) VRW_SEC(3u, 0);
}
/* ---- split (vrw_internal.h): frames handed over in their order ----
 * Who hands a finished split frame over: the game thread at its shows (0, the default: vrwb_present / _wait run the
 * platform's present, vrw_present.inc, which reads the pad and writes guest memory: game_input_tick, vrw_oldpath_frame,
 * the HUD; they may not run on the builder, which never touches guest memory), or the builder at vrw_split_frame_done
 * (1: only once that present path is free of guest memory; it hands frame N as soon as it is finished). */
static int sp_builder_hands;
void vrw_split_handover(int builder){ sp_builder_hands = builder != 0; }
int vrw_split_builder_hands(void){ return sp_builder_hands; }
/* vrw185 (builder hands, vrw184d: with the hand-over at the game thread's next show a finished frame waited a whole CPU0
 * frame, one of the 3 buffer sets was always held by it and CPU0 waited for the GPU's fence in vrw_draw_next every third
 * frame, 9 ms each: truck 46.8 FPS split on, 50.0 off). The hand-over in two halves:
 *  - the show side (vrwb_show_side: the frame published last joined, its HUD drawn and queued for the screen, the pad
 *    read; guest memory): the game thread at each show (split_present), and while it waits for a buffer set
 *    (vrw_split_unblock);
 *  - the GPU half (hand_gpu: the fence of the job before, the job, vrwb_publish; no guest memory): the thread that
 *    finished the frame (the builder at vrw_split_frame_done, or the game thread at its show), only when the frame
 *    published before was shown (vrwb_shown): the render thread's next frame takes the next screen slot.
 * Both under hand_claim: one at a time. */
static uint64_t hg_frames, hg_builder, hg_not_shown;
static void hand_gpu(const vrw_job *job){
    const int sec = !vrw_sp_here();
    if (sec) VRW_SEC(3u, 1);
    vrw_draw_fence(&vrw_current_job);   /* the render thread is done with it: vrwb_shown means its frame was joined */
    vrw_current_job = *job;
    if (pt_req) { vrw_current_job.point_req = pt_req; vrw_current_job.point_zone = pt_zone; memcpy(vrw_current_job.point_cpu, pt_cpu, sizeof pt_cpu); memcpy(vrw_current_job.point_label, pt_label, sizeof pt_label); pt_req = 0u; }   /* vrw134, vrw230 */
    vrw_current_job.fx_release = lv_req; lv_req = 0u;   /* vrw231 */
    job_dump(job, "gpu");   /* vrw186 */
    vrwb_publish();
    if (sec) VRW_SEC(3u, 0);
    hg_frames++; hg_builder += !sec;
    if (hg_frames % 600u == 0u) fprintf(stderr, "VRW HANDGPU frames=%llu by_builder=%llu not_shown=%llu\n", (unsigned long long)hg_frames, (unsigned long long)hg_builder, (unsigned long long)hg_not_shown);
}
/* any thread: every finished frame in order. wait: wait for another thread's hand-over (the loading thread's held frame);
 * else, when another thread is handing, it looks again after (below), so a frame finished meanwhile is not left.
 * vrw185: with the builder handing, one frame at a time (the next one needs the game thread's show of this one) */
void vrw_split_pump(int wait){
    for (;;) {
        if (!vrw_draw_split_takeable()) return;
        if (!hand_claim(wait)) return;
        vrw_job job;
        if (sp_builder_hands) {
            const int shown = vrwb_shown();
            if (shown && vrw_draw_split_take(&job)) { hand_gpu(&job); vrw_draw_split_handed(); }
            else if (!shown) hg_not_shown++;
            hand_release();
            if (!shown) return;   /* the game thread's next show side, then its pump */
        } else {
            while (vrw_draw_split_take(&job)) { hand_over(&job); vrw_draw_split_handed(); }
            hand_release();
        }
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        wait = 0;
        if (sp_builder_hands && !vrwb_shown()) return;
    }
}
/* vrw185: the game thread's show side (builder hands): the last published frame to the screen, the pad */
static void show_side(int with_input){
    (void)hand_claim(1);
    if (with_input) vrwb_show_side(); else vrwb_present_wait();
    hand_release();
}
/* vrw_draw.c split_wait_set (game thread): waiting for a set whose frame is not handed: what was published is shown, so
 * the next frame may be handed */
void vrw_split_unblock(void){ if (sp_builder_hands && !vrw_sp_here()) show_side(0); }
/* the game thread's show of a frame that goes the split way (it has marks, or a frame before it is not handed yet):
 * closed (finished now if it has no marks or the builder is done with it), what is finished handed over, and the game
 * thread goes on to its next frame (vrw_draw_next waits only when a set is still needed) */
static void split_present(void){
    VRW_SEC(1u, 1);
    F.ab = vrw_ab_phase() | vrw_a1_phase() << 8;   /* A1: its phase in bits 8-10 */
    vrw_draw_split_close(&F);
    VRW_SEC(1u, 0);
    if (sp_builder_hands) { VRW_SEC(2u, 1); show_side(1); VRW_SEC(2u, 0); }   /* vrw185 */
    vrw_split_pump(!sp_builder_hands);
    VRW_SEC(4u, 1);
    vrw_draw_next();
    VRW_SEC(4u, 0);
    memset(&F, 0, sizeof F);
}
/* vrw115 (vrw_driver.h): the map's memory is the core's (the backend draws into it, job->depth_map); it holds a map
 * once a few frames asked for one (until then far: 0xFF) */
static vrwb_mem DMM; static int dmm_state; static uint32_t dmm_asked;
void vrw_depth_map_request(void){   /* vrw172: no wait (F.depth_map, read at the show only) */
    VRW_CPU0_ONLY();
    if (!dmm_state) { dmm_state = vrwb_mem_alloc(&DMM, "vrw_depth_map", 64u * 40u * 4u, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED) && DMM.base ? 1 : -1; if (dmm_state > 0) memset(DMM.base, 0xFF, 64u * 40u * 4u); }
    if (dmm_state > 0) { F.depth_map = DMM.base; if (dmm_asked < 1000u) dmm_asked++; }
}
const uint8_t *vrw_depth_map(uint32_t *w, uint32_t *h){ *w = 64u; *h = 40u; return dmm_state > 0 && dmm_asked > 3u ? DMM.base : NULL; }
static void present(void){
    if (vrw_draw_split_need()) { split_present(); return; }   /* split: no mark and nothing pending: as before */
    vrw_job job;
    VRW_SEC(1u, 1);
    vrw_draw_job(&F); F.ab = vrw_ab_phase() | vrw_a1_phase() << 8; job = F;   /* A1: its phase in bits 8-10 */
    VRW_SEC(1u, 0);
    (void)hand_claim(1);
    hand_over(&job);
    hand_release();
    VRW_SEC(4u, 1);
    if (job.buffer >= 0) vrw_draw_next();
    VRW_SEC(4u, 0);
    memset(&F, 0, sizeof F);
}
/* vrw32: the fade is recorded (hold 2 = keep the last frame first, 1 = the kept one; k as float
 * bits) and shown by the next vrw_old_present: in vrw31 it was a frame of its own, and the
 * loading screen's own present right after it showed an empty (black) frame: the two alternated,
 * and the loading thread waited for the screen twice a frame */
static uint32_t fade_hold, fade_k;
/* vrw132d (diagnostic, B36): what the screen shows during a transition, on the clock of GAMEMSG t (ms of
 * sceKernelGetProcessTimeWide): VRW SCREEN when the kind of the presented frames changes (0 the game's frames,
 * 1 the loading screen's fade, 2 an empty frame), VRW GAP for a presented frame more than 50 ms after the one
 * before, VRW BLACK when the fade reaches black (k 0) and leaves it; at most 4000 lines */
static uint64_t tl_last; static uint32_t tl_kind = 9u, tl_lines, tl_black;
/* vrw134: the tour point's window on the game thread: shown frames, their wall time (show to show), the show's own time
 * (vrw_show_raster with its wait for the screen) */
static struct { uint64_t frames, wall_us, show_us, last, t0; } PT;
static void tl_note(uint32_t kind, float k){
    const uint64_t now = vrwb_time_us();
    const uint64_t prev = __atomic_exchange_n(&tl_last, now, __ATOMIC_ACQ_REL);
    const uint32_t was = __atomic_exchange_n(&tl_kind, kind, __ATOMIC_ACQ_REL);
    if (tl_lines >= 4000u) return;
    if (was != kind) { tl_lines++; fprintf(stderr, "VRW SCREEN t=%u kind=%u was=%u k=%.2f\n", (unsigned)(now / 1000u), kind, was, (double)k); }
    if (prev && now - prev > 50000u) { tl_lines++; fprintf(stderr, "VRW GAP t=%u ms=%.0f kind=%u\n", (unsigned)(now / 1000u), (double)(now - prev) / 1000.0, kind); }
}
static void ep_note_fade(void);   /* vrw129d */
/* vrw246 (diagnostic, B36: "the game stands still, then the fade starts"): the frames presented over the last ~4 s
 * (time, kind 0 game / 1 fade / 2 empty, the camera scenes the game began since the frame before: 0 = the same picture
 * shown again); at a loading episode's first fade VRW PREFADE sums its last 3 s: presents, those without a new scene,
 * the longest gap, and lists the frames that stand out (ms before the fade / ms since the frame before / scenes). Then
 * VRW FADEK: the episode's first 90 fade calls, 10 a line (ms since the episode's first call, k). At most 80 episodes. */
static struct { uint64_t t; uint32_t kind, begins; } PF[256];
static uint32_t pf_head; static uint64_t pf_begins;
static void pf_note(uint32_t kind){
    const uint64_t b = S.begins;
    PF[pf_head & 255u].t = vrwb_time_us(); PF[pf_head & 255u].kind = kind; PF[pf_head & 255u].begins = (uint32_t)(b - pf_begins);
    pf_begins = b; pf_head++;
}
static unsigned pf_episodes;
static void pf_dump(uint64_t ep){
    if (pf_episodes >= 80u) return;
    pf_episodes++;
    const uint64_t now = vrwb_time_us();
    unsigned presents = 0, still = 0, fades = 0; uint64_t max_gap = 0, prev = 0; int first_still = -1;
    char list[900]; unsigned used = 0, listed = 0; list[0] = 0;
    const unsigned n = pf_head < 256u ? pf_head : 256u;
    for (unsigned i = n; i > 0; i--) {
        const unsigned k = (pf_head - i) & 255u;
        if (now - PF[k].t > 3000000u) { prev = PF[k].t; continue; }
        const uint64_t gap = prev ? PF[k].t - prev : 0u; prev = PF[k].t;
        if (PF[k].kind == 0u) { presents++; if (!PF[k].begins) { still++; if (first_still < 0) first_still = (int)((now - PF[k].t) / 1000u); } }
        else fades++;
        if (gap > max_gap) max_gap = gap;
        if ((gap > 25000u || (PF[k].kind == 0u && !PF[k].begins) || PF[k].kind) && listed < 48u && used + 24u < sizeof list) {
            used += (unsigned)snprintf(list + used, sizeof list - used, " %u/%u/%u%s", (unsigned)((now - PF[k].t) / 1000u), (unsigned)(gap / 1000u),
                                       (unsigned)PF[k].begins, PF[k].kind == 1u ? "F" : PF[k].kind == 2u ? "E" : "");
            listed++;
        }
    }
    fprintf(stderr, "VRW PREFADE n=%llu last_3s presents=%u still=%u fades=%u max_gap_ms=%.0f first_still_ago_ms=%d |%s\n", (unsigned long long)ep, presents, still,
            fades, (double)max_gap / 1000.0, first_still, list);
}
static uint64_t fk_t0, fk_prev; static float fk_k[10], fk_dt[10]; static unsigned fk_i;
/* vrw248 (B36): a game frame shown since the last fade frame; a later fade frame that is not the first of its fade
 * then still holds the old location's picture (the loading thread's last call after the game resumed: one frame of
 * the old place, seen once the faster loads (vrw247) end the fade before black) and is dropped (VRW STALEFADE) */
static int game_since_fade; static uint64_t stale_fades;
/* vrw236: the icon recorded for the next held frame (the loading thread records it and then shows the frame: one thread) */
static struct { uint16_t n, main, clip[4]; vrwb_texdesc tex; vrw_vtx v[144]; int fresh; uint64_t recorded, no_texture, shown; } ICN;
int vrw_fade_icon(const vrw_icon_vertex *v, uint32_t n, uint32_t n_main, vrw_id raster, const uint16_t clip[4]){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (n > 144u) n = 144u;
    if (n_main > n) n_main = n;
    if (!n || !v) { ICN.fresh = 0; return 0; }
    int camtex = 0, has_alpha = 0;
    if (!raster || !vrw_texture_for_draw(raster, &ICN.tex, &camtex, &has_alpha) || camtex) { ICN.fresh = 0; ICN.no_texture++; return 0; }
    for (uint32_t k = 0; k < n; k++) {
        vrw_vtx *q = &ICN.v[k];
        q->x = v[k].x / 480.0f - 1.0f; q->y = 1.0f - v[k].y / 272.0f; q->z = 0.0f; q->u = v[k].u; q->v = v[k].v;
        memcpy(q->rgba, v[k].rgba, 4);
    }
    ICN.n = (uint16_t)n; ICN.main = (uint16_t)n_main; memcpy(ICN.clip, clip, sizeof ICN.clip); ICN.fresh = 1; ICN.recorded++;
    if (ICN.recorded % 120u == 1u) fprintf(stderr, "VRW ICON recorded=%llu shown=%llu no_texture=%llu n=%u main=%u\n", (unsigned long long)ICN.recorded,
                                           (unsigned long long)ICN.shown, (unsigned long long)ICN.no_texture, (unsigned)n, (unsigned)n_main);
    return 1;
}
static uint64_t fades_shown, fades_replaced;
int vrw_fade_frame(float k, int first){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    const float kk = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
    uint32_t bits; memcpy(&bits, &kk, 4);
    __atomic_store_n(&fade_k, bits, __ATOMIC_RELAXED);
    /* a first frame not shown yet stays first */
    const uint32_t was = __atomic_exchange_n(&fade_hold, first ? 2u : 1u, __ATOMIC_ACQ_REL);
    if (was == 2u && !first) __atomic_store_n(&fade_hold, 2u, __ATOMIC_RELEASE);
    if (was) fades_replaced++;
    fades++; fades_first += first != 0;
    {   /* vrw132d */
        const uint32_t black = kk <= 0.001f;
        if (black != tl_black && tl_lines < 4000u) { tl_lines++; fprintf(stderr, "VRW BLACK t=%u %s\n", (unsigned)(vrwb_time_us() / 1000u), black ? "on" : "off"); }
        tl_black = black;
    }
    ep_note_fade();   /* vrw129d */
    if (fades % 60u == 1u) {
        /* vrw192a: the display thread's merge since the last line: ms per flip, rows per flip, us per row */
        static pt_snap fl; const pt_snap n = pt_now();
        const double f = (double)(n.flips - fl.flips), us = (double)(n.us - fl.us), rows = (double)(n.rows - fl.rows);
        fprintf(stderr, "VRW FADE frames=%llu first=%llu shown=%llu replaced=%llu skipped=%llu k=%.3f pt_flips=%.0f pt_merge_ms=%.2f pt_rows=%.0f pt_us_row=%.1f\n", (unsigned long long)fades,
                (unsigned long long)fades_first, (unsigned long long)fades_shown, (unsigned long long)fades_replaced,
                (unsigned long long)fades_skipped, (double)kk, f, f > 0.0 ? us / 1000.0 / f : 0.0, f > 0.0 ? rows / f : 0.0, rows > 0.0 ? us / rows : 0.0);
        fl = n;
    }
    return 1;
}

/* vrw129d (diagnostic, B36): the frames shown by flags (0..3) while loading (a fade within 0.5 s) or not, the time each
 * show took (its wait included); a loading episode = fades less than 1 s apart: its wall time, fades, shows, their time */
static uint32_t sf_flags; static uint64_t sf_n[2][4], sf_us[2][4], last_fade_us, ep_first, ep_last, ep_fades, ep_shows, ep_show_us, ep_n;
static uint64_t ep_fl[4];
void vrw_show_flags(uint32_t flags){ VQ_SYNC(); VRW_CPU0_ONLY(); sf_flags = flags; }
static pt_snap ep_pt0, ep_pt1;   /* vrw192a: the display thread's totals at the episode's first and last fade */
static void ep_note_fade(void){
    const uint64_t now = vrwb_time_us();
    const pt_snap pn = pt_now();
    if (!ep_first || now - ep_last > 1000000u) {
        if (ep_first) {
            const double f = (double)(ep_pt1.flips - ep_pt0.flips), us = (double)(ep_pt1.us - ep_pt0.us), rows = (double)(ep_pt1.rows - ep_pt0.rows);
            fprintf(stderr, "VRW LOADEP n=%llu wall_ms=%.0f fades=%llu shows=%llu show_ms=%.0f flags0=%llu flags1=%llu flags2=%llu flags3=%llu pt_flips=%.0f pt_merge_ms=%.2f pt_rows=%.0f pt_us_row=%.1f\n",
                    (unsigned long long)ep_n, (double)(ep_last - ep_first) / 1000.0, (unsigned long long)ep_fades, (unsigned long long)ep_shows,
                    (double)ep_show_us / 1000.0, (unsigned long long)ep_fl[0], (unsigned long long)ep_fl[1], (unsigned long long)ep_fl[2], (unsigned long long)ep_fl[3],
                    f, f > 0.0 ? us / 1000.0 / f : 0.0, f > 0.0 ? rows / f : 0.0, rows > 0.0 ? us / rows : 0.0);
        }
        ep_first = now; ep_fades = ep_shows = ep_show_us = 0; ep_fl[0] = ep_fl[1] = ep_fl[2] = ep_fl[3] = 0; ep_n++;
        ep_pt0 = pn;
        pf_dump(ep_n);   /* vrw246 */
        fk_t0 = now; fk_prev = now; fk_i = 0;
    }
    ep_last = now; ep_fades++; last_fade_us = now; ep_pt1 = pn;
    if (ep_fades <= 90u && pf_episodes <= 80u) {   /* vrw246: VRW FADEK */
        uint32_t kb = __atomic_load_n(&fade_k, __ATOMIC_RELAXED); float kf; memcpy(&kf, &kb, 4);
        fk_k[fk_i] = kf; fk_dt[fk_i] = (float)(now - fk_prev) / 1000.0f; fk_prev = now; fk_i++;
        if (fk_i == 10u) {
            fprintf(stderr, "VRW FADEK n=%llu calls=%llu-%llu at_ms=%.0f dt_ms=%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f k=%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
                    (unsigned long long)ep_n, (unsigned long long)(ep_fades - 9u), (unsigned long long)ep_fades, (double)(now - fk_t0) / 1000.0,
                    (double)fk_dt[0], (double)fk_dt[1], (double)fk_dt[2], (double)fk_dt[3], (double)fk_dt[4], (double)fk_dt[5], (double)fk_dt[6], (double)fk_dt[7], (double)fk_dt[8], (double)fk_dt[9],
                    (double)fk_k[0], (double)fk_k[1], (double)fk_k[2], (double)fk_k[3], (double)fk_k[4], (double)fk_k[5], (double)fk_k[6], (double)fk_k[7], (double)fk_k[8], (double)fk_k[9]);
            fk_i = 0;
        }
    }
}
static int vrw_show_raster_cpu_(vrw_id raster);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_show_raster(vrw_id raster){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_SHOW); const int r_ = vrw_show_raster_cpu_(raster); VRW_CPU_T1(VRW_CPU_SHOW); return r_; }
static int vrw_show_raster_cpu_(vrw_id raster){ vrw_tick(19);
    shown = raster;
    __atomic_store_n(&S.frames, S.frames + 1u, __ATOMIC_RELAXED);   /* (split: the builder reads it, vrw_frames_shown) */
    VRW_SEC(7u, 1); tl_note(0u, 1.0f); pf_note(0u); VRW_SEC(7u, 0);   /* vrw132d; vrw246 */
    game_since_fade = 1;   /* vrw248 */
    const uint64_t sf_at = vrwb_time_us();   /* vrw129d */
    if (PT.last && sf_at - PT.last < 1000000u) { PT.frames++; PT.wall_us += sf_at - PT.last; } PT.last = sf_at;   /* vrw134 */
    present();
    {
        const uint64_t now = vrwb_time_us(), d = now - sf_at;
        const unsigned ld = last_fade_us && now - last_fade_us < 500000u ? 1u : 0u, fl = sf_flags & 3u;
        sf_n[ld][fl]++; sf_us[ld][fl] += d;
        PT.show_us += d;   /* vrw134 */
        if (ld) { ep_shows++; ep_show_us += d; ep_fl[fl]++; }
    }
    VRW_SEC(6u, 1); ab_frame(); VRW_SEC(6u, 0);
    VRW_SEC(5u, 1);
    if (S.frames % 60u == 0u) {
        fprintf(stderr, "VRW FRAME frames=%llu begins=%llu displayed=%llu clears=%llu clears_displayed=%llu old_presents=%llu shown=%08X off_buffer_sets=%llu off_buffer_clears=%llu\n",
                (unsigned long long)S.frames, (unsigned long long)S.begins, (unsigned long long)S.begins_displayed,
                (unsigned long long)S.clears, (unsigned long long)S.clears_displayed, (unsigned long long)S.old_presents, (unsigned)shown,
                (unsigned long long)S.off_buffer_sets, (unsigned long long)S.off_buffer_clears);
        if (S.frames % 300u == 0u)
            fprintf(stderr, "VRW SHOWFLAGS game f0=%llu/%.1fms f1=%llu/%.1fms f2=%llu/%.1fms f3=%llu/%.1fms | loading f0=%llu/%.1fms f1=%llu/%.1fms f2=%llu/%.1fms f3=%llu/%.1fms (count / avg show incl. wait)\n",
                    (unsigned long long)sf_n[0][0], sf_n[0][0] ? sf_us[0][0] / 1000.0 / sf_n[0][0] : 0.0, (unsigned long long)sf_n[0][1], sf_n[0][1] ? sf_us[0][1] / 1000.0 / sf_n[0][1] : 0.0,
                    (unsigned long long)sf_n[0][2], sf_n[0][2] ? sf_us[0][2] / 1000.0 / sf_n[0][2] : 0.0, (unsigned long long)sf_n[0][3], sf_n[0][3] ? sf_us[0][3] / 1000.0 / sf_n[0][3] : 0.0,
                    (unsigned long long)sf_n[1][0], sf_n[1][0] ? sf_us[1][0] / 1000.0 / sf_n[1][0] : 0.0, (unsigned long long)sf_n[1][1], sf_n[1][1] ? sf_us[1][1] / 1000.0 / sf_n[1][1] : 0.0,
                    (unsigned long long)sf_n[1][2], sf_n[1][2] ? sf_us[1][2] / 1000.0 / sf_n[1][2] : 0.0, (unsigned long long)sf_n[1][3], sf_n[1][3] ? sf_us[1][3] / 1000.0 / sf_n[1][3] : 0.0);
        vrw_texture_report();
        vrwb_report();
        vrw_draw_report();
        vrw_mesh_report();
    }
    VRW_SEC(5u, 0);
    VRW_SEC(6u, 1); vrw_cpu_frame(); VRW_SEC(6u, 0);
    return 1;
}

/* a frame presented outside RenderWare: nothing the driver drew, an empty frame */
/* (split: an empty frame goes as before, between the queued split frames: it shows nothing of them) */
void vrw_old_present(void){ VQ_SYNC(); VRW_CPU0_ONLY();
    S.old_presents++;
    vrw_job empty; memset(&empty, 0, sizeof empty); empty.buffer = -1;   /* no draws: the frame's draws so far stay for its own present */
    const uint32_t hold = __atomic_exchange_n(&fade_hold, 0u, __ATOMIC_ACQ_REL);
    if (hold == 1u && game_since_fade) {   /* vrw248: the old picture after the game's own frame: not shown */
        stale_fades++;
        if (stale_fades <= 50u || stale_fades % 100u == 0u)
            fprintf(stderr, "VRW STALEFADE t=%u dropped=%llu\n", (unsigned)(vrwb_time_us() / 1000u), (unsigned long long)stale_fades);
        return;
    }
    if (hold) game_since_fade = 0;   /* vrw248 */
    if (hold) {   /* vrw32: a recorded fade (vrw_fade_frame) is this frame */
        const uint32_t bits = __atomic_load_n(&fade_k, __ATOMIC_RELAXED);
        empty.hold = (uint8_t)hold; memcpy(&empty.hold_k, &bits, 4);
        if (ICN.fresh) {   /* vrw236 */
            empty.icon_n = ICN.n; empty.icon_main = ICN.main; memcpy(empty.icon_clip, ICN.clip, sizeof ICN.clip); empty.icon_tex = ICN.tex;
            memcpy(empty.icon_v, ICN.v, ICN.n * sizeof ICN.v[0]); ICN.fresh = 0; ICN.shown++;
        }
        fades_shown++;
        float kf; memcpy(&kf, &bits, 4); tl_note(1u, kf); pf_note(1u);   /* vrw132d; vrw246 */
    } else { tl_note(2u, 0.0f); pf_note(2u); }
    (void)hand_claim(1);
    hand_over(&empty);
    hand_release();
}

/* ---- vrw70 (diagnostic): the driver's own time on the game thread, per shown frame ---- */
uint64_t vrw_cpu_win_us[VRW_CPU_N], vrw_cpu_win_calls[VRW_CPU_N];   /* vrw134 */
uint64_t vrw_cpu_us[VRW_CPU_N]; uint32_t vrw_cpu_calls[VRW_CPU_N]; int vrw_cpu_depth;
void vrw_cpu_add(unsigned k, uint64_t us){ if (k < VRW_CPU_N) { vrw_cpu_us[k] += us; vrw_cpu_calls[k]++; } }
uint64_t vrw_cpu_now(void){ return vrwb_time_us(); }
void vq_frame(void);   /* vrw171 */
void vrw_mesh_slow_report(void);   /* vrw215 (vrw_mesh.c) */
void vrw_cpu_frame(void){
    static uint32_t n; static uint64_t first;
    const uint64_t now = vrwb_time_us();
    vq_frame();
    if (!n++) first = now;
    if (n <= 300u) return;   /* 300 frame gaps */
    vq_report();
    const double f = 300.0, wall = (double)(now - first) / 1000.0 / f;
    double sum = 0.0; for (unsigned k = 0; k < VRW_CPU_N; k++) if (k != VRW_CPU_SHOW && k != VRW_CPU_FOG) sum += (double)vrw_cpu_us[k];
    fprintf(stderr, "VRW CPU frames=300 frame_ms=%.2f driver_ms=%.2f mesh=%.2f/%.0f im3d=%.2f/%.0f im2d=%.2f/%.0f state=%.2f/%.0f lights=%.2f/%.0f spot=%.2f/%.0f "
            "fx=%.2f/%.0f texture=%.2f/%.0f fog=%.2f/%.0f show=%.2f (ms/frame / calls/frame; show = the frame's end with its wait; fog = the native fog with the driver calls it makes; neither in driver_ms)\n",
            wall, sum / 1000.0 / f,
            vrw_cpu_us[VRW_CPU_MESH] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_MESH] / f, vrw_cpu_us[VRW_CPU_IM3D] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_IM3D] / f,
            vrw_cpu_us[VRW_CPU_IM2D] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_IM2D] / f, vrw_cpu_us[VRW_CPU_STATE] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_STATE] / f,
            vrw_cpu_us[VRW_CPU_LIGHTS] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_LIGHTS] / f, vrw_cpu_us[VRW_CPU_SPOT] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_SPOT] / f,
            vrw_cpu_us[VRW_CPU_FX] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_FX] / f, vrw_cpu_us[VRW_CPU_TEXTURE] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_TEXTURE] / f,
            vrw_cpu_us[VRW_CPU_FOG] / 1000.0 / f, vrw_cpu_calls[VRW_CPU_FOG] / f, vrw_cpu_us[VRW_CPU_SHOW] / 1000.0 / f);
    vrw_mesh_slow_report();   /* vrw215 */
    memset(vrw_cpu_us, 0, sizeof vrw_cpu_us); memset(vrw_cpu_calls, 0, sizeof vrw_cpu_calls);
    n = 1; first = now;
}

/* ---- vrw134 (diagnostic): the frame split of a tour point (vrw_driver.h vrw_point_*) ----
 * game thread: frame = game code + the driver (our calls, the native fog) + the show (with its wait for the screen);
 * the driver's slots are timed on every 16th call (vrw_cpu.h), the game code is what remains; clock_ms = the clock
 * reads of the sampled calls (~0.7 us each, 2 per sample). The render worker and the GPU: VRW POINTGPU, printed by the
 * worker on its next frame (vrw_backend.h vrw_point_req). */
/* 0.2.1 (diagnostic, auto-run tour): per point, what the textures, the PS2 models and the memory consumers hold:
 * run/points-texpool.csv, run/points-textop.txt, run/points-ps2.csv, run/points-mem.csv; joined to tour1-run.csv by
 * zone and label (row = this file's own count of points) */
void vrw_texture_point(FILE *csv, FILE *top, int end, const char *row);
const char *vrw_texture_point_header(void);
void vrw_own_point(FILE *f, int end, const char *row);
const char *vrw_own_point_header(void);
static unsigned ptl_rows;
static FILE *ptl_file(const char *leaf, const char *header){
    char path[96]; snprintf(path, sizeof path, "ux0:data/sho_native/run/%s", leaf);
    FILE *t = fopen(path, "rb"); const int fresh = !t; if (t) fclose(t);
    FILE *f = fopen(path, "ab");
    if (f && fresh && header) fprintf(f, "%s\n", header);
    return f;
}
static void ptl_snap(void){ vrw_texture_point(NULL, NULL, 0, NULL); vrw_own_point(NULL, 0, NULL); vrwb_mem_point(NULL, 0, NULL); }
static void ptl_write(const char *label, unsigned zone){
    char row[96]; size_t n = (size_t)snprintf(row, sizeof row, "%u,%u,", ptl_rows++, zone);
    for (const char *l = label ? label : "?"; *l && n + 1u < sizeof row; l++) row[n++] = *l == ',' ? ';' : *l;
    row[n] = 0;
    char h[640];
    snprintf(h, sizeof h, "row,zone,label,%s", vrw_texture_point_header());
    FILE *c = ptl_file("points-texpool.csv", h), *t = ptl_file("points-textop.txt", NULL);
    vrw_texture_point(c, t, 1, row);
    if (c) fclose(c);
    if (t) fclose(t);
    snprintf(h, sizeof h, "row,zone,label,%s", vrw_own_point_header());
    FILE *o = ptl_file("points-ps2.csv", h); vrw_own_point(o, 1, row); if (o) fclose(o);
    FILE *m = ptl_file("points-mem.csv", "row,zone,label,consumer,cdram_mb,ram_mb,allocs,frees"); vrwb_mem_point(m, 1, row); if (m) fclose(m);
}
void vrw_point_begin(void){ VQ_SYNC();
    ptl_snap();
    memset(&PT, 0, sizeof PT); PT.t0 = vrwb_time_us();
    memset(vrw_cpu_win_us, 0, sizeof vrw_cpu_win_us); memset(vrw_cpu_win_calls, 0, sizeof vrw_cpu_win_calls);
    pt_req = 1u;
}
void vrw_point_end(const char *label, unsigned zone){ VQ_SYNC();
    const double f = PT.frames ? (double)PT.frames : 1.0, frame = (double)PT.wall_us / 1000.0 / f;
    double drv = 0.0, calls = 0.0;
    for (unsigned k = 0; k < VRW_CPU_N; k++) if (k != VRW_CPU_SHOW) { drv += (double)vrw_cpu_win_us[k]; calls += (double)vrw_cpu_win_calls[k]; }
    drv = drv / 1000.0 / f;
    const double show = (double)PT.show_us / 1000.0 / f, game = frame - drv - show;
    const double clock = calls / 16.0 * 2.0 * 0.0007 / f;
    fprintf(stderr, "VRW POINT zone=%u %s t0=%u t1=%u frames=%llu frame_ms=%.2f fps=%.1f | game_thread: game_code_ms=%.2f driver_ms=%.2f show_ms=%.2f"
            " (driver: mesh=%.2f im3d=%.2f im2d=%.2f state=%.2f lights=%.2f spot=%.2f fx=%.2f texture=%.2f fog=%.2f) | measuring: clock_ms=%.3f\n",
            zone, label ? label : "?", (unsigned)(PT.t0 / 1000u), (unsigned)(vrwb_time_us() / 1000u), (unsigned long long)PT.frames, frame, frame > 0.0 ? 1000.0 / frame : 0.0,
            game, drv, show,
            vrw_cpu_win_us[VRW_CPU_MESH] / 1000.0 / f, vrw_cpu_win_us[VRW_CPU_IM3D] / 1000.0 / f, vrw_cpu_win_us[VRW_CPU_IM2D] / 1000.0 / f,
            vrw_cpu_win_us[VRW_CPU_STATE] / 1000.0 / f, vrw_cpu_win_us[VRW_CPU_LIGHTS] / 1000.0 / f, vrw_cpu_win_us[VRW_CPU_SPOT] / 1000.0 / f,
            vrw_cpu_win_us[VRW_CPU_FX] / 1000.0 / f, vrw_cpu_win_us[VRW_CPU_TEXTURE] / 1000.0 / f, vrw_cpu_win_us[VRW_CPU_FOG] / 1000.0 / f, clock);
    {   /* vrw230: the same numbers for run/points-cpu.csv */
        const float v[15] = { (float)PT.frames, (float)frame, frame > 0.0 ? (float)(1000.0 / frame) : 0.0f, (float)game, (float)drv, (float)show,
                              (float)(vrw_cpu_win_us[VRW_CPU_MESH] / 1000.0 / f), (float)(vrw_cpu_win_us[VRW_CPU_IM3D] / 1000.0 / f), (float)(vrw_cpu_win_us[VRW_CPU_IM2D] / 1000.0 / f),
                              (float)(vrw_cpu_win_us[VRW_CPU_STATE] / 1000.0 / f), (float)(vrw_cpu_win_us[VRW_CPU_LIGHTS] / 1000.0 / f), (float)(vrw_cpu_win_us[VRW_CPU_SPOT] / 1000.0 / f),
                              (float)(vrw_cpu_win_us[VRW_CPU_FX] / 1000.0 / f), (float)(vrw_cpu_win_us[VRW_CPU_TEXTURE] / 1000.0 / f), (float)(vrw_cpu_win_us[VRW_CPU_FOG] / 1000.0 / f) };
        memcpy(pt_cpu, v, sizeof pt_cpu);
        unsigned i = 0; const char *l = label ? label : "?"; while (i + 1u < sizeof pt_label && l[i]) { pt_label[i] = l[i]; i++; } pt_label[i] = 0;
    }
    pt_zone = (uint16_t)zone; pt_req = 2u;
    ptl_write(label, zone);   /* 0.2.1 */
}
