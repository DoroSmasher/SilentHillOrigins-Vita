/* The Vita RenderWare driver: render states and Im2D (N2 step 3). Rules: VRW_RULES_RU.md.
 *
 * Render states are RenderWare's numbers and values, kept here (the driver's C memory).
 * An Im2D call is recorded on the game thread: its vertices are turned into the GPU's
 * vertex (clip-space position from the camera raster's pixels, depth 0..1 from the screen z
 * range the device declares), its indices are copied, and a command keeps the state it was
 * issued under. The render thread (vrw_render.c) replays the commands in the game's order.
 * A camera clear is a command too, in the same order.
 *
 * Three frame buffers in GPU-readable memory, used in turn. Before a buffer is filled again
 * the game thread waits for the GPU to finish the frame that used it (its fence).
 *
 * A screen picture (a movie frame the game puts on the screen as it is) is copied into the
 * frame buffer's picture memory and drawn as a textured quad at its size, in the same order.
 *
 * Not drawn, counted: draws into a raster that is not the displayed one (render to texture
 * is step N5), draws with a camera texture (nothing renders into those yet), draws whose
 * texture raster has no texels (the first ones are logged with what the driver knows of the
 * raster), point lists (no point size in the shaders yet). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_internal.h"
#include "vrw_cpu.h"
#include "vrw_draw_int.h"
/* step 1 blend: the equation, the factor check, an object's own blend */
#include "vrw_blend_int.h"

/* RwRenderState */
enum { RS_TEXTURERASTER = 1, RS_TEXTUREADDRESS = 2, RS_TEXTUREADDRESSU = 3, RS_TEXTUREADDRESSV = 4, RS_TEXTUREPERSPECTIVE = 5,
       RS_ZTESTENABLE = 6, RS_SHADEMODE = 7, RS_ZWRITEENABLE = 8, RS_TEXTUREFILTER = 9, RS_SRCBLEND = 10, RS_DESTBLEND = 11,
       RS_VERTEXALPHAENABLE = 12, RS_BORDERCOLOR = 13, RS_FOGENABLE = 14, RS_FOGCOLOR = 15, RS_FOGTYPE = 16, RS_FOGDENSITY = 17,
       RS_CULLMODE = 20, RS_STENCILENABLE = 21, RS_STENCILFAIL = 22, RS_STENCILZFAIL = 23, RS_STENCILPASS = 24,
       RS_STENCILFUNCTION = 25, RS_STENCILFUNCTIONREF = 26, RS_STENCILFUNCTIONMASK = 27, RS_STENCILFUNCTIONWRITEMASK = 28,
       RS_ALPHATESTFUNCTION = 29, RS_ALPHATESTFUNCTIONREF = 30, RS_COUNT = 31 };
/* RwPrimitiveType */
enum { P_LINELIST = 1, P_POLYLINE = 2, P_TRILIST = 3, P_TRISTRIP = 4, P_TRIFAN = 5, P_POINTLIST = 6 };
/* RwCameraClearMode */
enum { CLEAR_IMAGE = 1, CLEAR_Z = 2, CLEAR_STENCIL = 4 };

/* the states until the game sets them: the values the game's device starts with (its open,
 * 0897F440): vertex alpha on, back faces culled, alpha test "greater than 0", fog type linear
 * with density 1.0 */
/* split (vrw_internal.h): the state a producer draws under. The game thread's is X0 (as before: one copy); the scene
 * builder's is X1, set from a mark's capture at vrw_split_begin. dstate is what a mark captures; the rest of a dctx is
 * the producer's own (caches and counters that must not be shared between two threads). */
typedef struct { int on; float vp[16], k; uint32_t w, h; } lvs;   /* vrw55: an open light view (vrw_light_view_begin) */
typedef struct {
    uint32_t S[RS_COUNT];                                 /* the render states */
    float L[VRW_LSET_FLOATS]; vrw_id L_owner; int L_on;   /* the current object's lights (vrw_lights_set) */
    lvs lv;
} dstate;
#define SAMPLER_KEEP 256u
typedef struct { vrwb_texdesc in, out; uint32_t fa, texk; uint8_t used, wrap, lost, pal; } skeep;
typedef struct {
    dstate d;
    uint64_t L_gen;                                   /* the light set's generation (a frame's lsets[] copy once per set) */
    float fog_s, fog_e, fog_inv; int fog_known;       /* vrw72: vrw_draw_3d's fog range and its inverse */
    uint64_t ab3[VRW_AB_SLOTS];                       /* vrw72: vrw_draw_3d's VRW AB counters (AB3_ADD) */
    skeep SK[SAMPLER_KEEP];                           /* vrw72: the 3D draws' samplers (sampler_3d) */
} dctx;
static dctx X0 = { .d = { .S = {
    [RS_TEXTUREADDRESS] = 1, [RS_TEXTUREADDRESSU] = 1, [RS_TEXTUREADDRESSV] = 1, [RS_TEXTUREPERSPECTIVE] = 1,
    [RS_ZTESTENABLE] = 1, [RS_SHADEMODE] = 2, [RS_ZWRITEENABLE] = 1, [RS_TEXTUREFILTER] = 2,
    [RS_SRCBLEND] = 5, [RS_DESTBLEND] = 6, [RS_VERTEXALPHAENABLE] = 1, [RS_FOGTYPE] = 1, [RS_FOGDENSITY] = 0x3F800000u,
    [RS_CULLMODE] = 2, [RS_STENCILFAIL] = 1, [RS_STENCILZFAIL] = 1, [RS_STENCILPASS] = 1,
    [RS_STENCILFUNCTION] = 8, [RS_STENCILFUNCTIONMASK] = 0xFFFFFFFFu, [RS_STENCILFUNCTIONWRITEMASK] = 0xFFFFFFFFu, [RS_ALPHATESTFUNCTION] = 5,
} } }, X1;
static inline dctx *X(void){ return vrw_sp_here() ? &X1 : &X0; }
/* the states of the calling producer: every function that reads them names them S, as before */
#define S_OF_CALLER uint32_t *const S = X()->d.S
/* the blend equation is vrw_blend.c's (vrw_blend_equation) */

#define FRAMES 3u
#define MAX_VTX 32768u   /* vrw233: 65536 -> 32768 (vrw232 peak 16652 in the menus, 192 in the whole tour) */
#define MAX_IDX 65536u   /* vrw233: 196608 -> 65536 (vrw232 peak 24970 in the menus, 200 in the tour) */
#define MAX_CMD 8192u
#define PICTURE_BYTES (512u * 512u * 4u)
#define MAX_3D 4096u
#define MAX_SKIN 1024u
#define MAX_LSET 1024u
#define MAX_PASS ((uint32_t)VRW_MAX_PASSES)
#define MAX_FX 32u
#define MAX_PROJ 8u   /* vrw32: projected lights a frame */
#define MAX_SPOT 8u   /* spot lights a frame (vrw_spot_light) */
#define MAX_MFX 256u  /* vrw52: material-effect draws a frame (a transformed uv, environment-map passes; vrw51 logs: tens a frame) */
/* vrw127: a shadowed spot light's view, drawn at the frame's end with all its casters (spot_views_flush); split: kept per
 * frame buffer set (a frame's views are drawn when it is finished, maybe after the game thread began the next one) */
typedef struct { unsigned target; uint32_t x, y; float vp[16], row[4][4], depth_k, f, fade_L; int cull; vrw_spot s; } spot_view;
/* split: a place in a frame's command stream whose commands come later: a mark (the scene builder draws them) or a spot
 * light the game thread asked for after a mark (vrw_spot_light: it lights the picture's draws so far, the marks' too, so it
 * is made when the frame is spliced, at its place) */
enum { SLOT_MARK = 1, SLOT_SPOT = 2 };
#define MAX_SLOTS (VRW_SPLIT_MARKS + MAX_SPOT)
typedef struct { uint32_t pos, npass, fpos; uint8_t kind, idx; } split_slot;   /* pos: the frame's own commands before it; npass: its passes before it */
typedef struct {
    dstate ds; vrw_cam_state cam; vrw_blend_state bl; vrw_depth_state dl;   /* the state its draws are made under */
    uint32_t npass, first, n;                                               /* first, n: its commands in SPS */
    uint8_t begun, ended;
} split_mark;
typedef struct { vrw_spot s; float vp[16]; vrwb_texdesc pattern; uint8_t vp_ok, pattern_ok; } split_spot;
/* split: a frame's way through the pipeline (sp_flags); 0 = as before (handed at its show, vrw_frame.c present) */
enum { SPF_QUEUED = 1u, SPF_CLOSED = 2u, SPF_DONE = 4u, SPF_FINAL = 8u, SPF_HANDED = 16u };
typedef struct {
    vrw_vtx *vtx; uint16_t *idx; uint8_t *picture; vrw_fx_param *fx; vrw_cmd cmd[MAX_CMD];
    struct { uint8_t *dst; uint32_t stride; uint16_t w, h; uint8_t target; } read;   /* vrw50: vrw_fx_target_read */
    char shot[96];   /* vrw51: vrw_screen_shot */
    vrw_pass pass[MAX_PASS]; uint32_t npass, nfx; float u3d[MAX_3D][VRW_U3D]; float bones[MAX_SKIN][96];
    float ulit[MAX_3D][16]; float lsets[MAX_LSET][VRW_LSET_FLOATS];
    float bsph[MAX_3D][4];   /* A3: a world-known 3D draw's model-space bounding sphere (radius < 0: unknown), by its u3d slot */
    float proj[MAX_PROJ][VRW_PROJ_FLOATS]; uint32_t nproj;   /* vrw32 */
    float mfx[MAX_MFX][VRW_MFX_FLOATS]; uint32_t nmfx;       /* vrw52 */
    float spot[MAX_SPOT][VRW_SPOT_FLOATS]; vrwb_texdesc spot_pattern[MAX_SPOT]; uint32_t nspot, nspot_shadow, nlb;   /* vrw_spot_light */
    uint8_t lbv_k, lbc_small, lbc_big, lbh_small, lbh_big; uint16_t lbv_w, lbv_h, fx_drop;   /* vrw233, vrw234 (vrw_job.h) */
    uint32_t nv, ni, nc, pictures, n3d, nskin, nlset; uint64_t lset_gen;   /* lset_gen: the light set copied last into lsets[nlset - 1] */
    volatile uint32_t *fence; uint32_t fence_value;
    /* glare: the visibility counters of the frame (VIS below): its block, the counters marked, the
     * vrw_frames_shown() value it was described at */
    uint32_t *vis; uint32_t vis_marked; uint64_t vis_frame;
    spot_view spd[4]; unsigned spd_n;   /* vrw127 (was one set of statics: split keeps them per frame) */
    /* split: cmd_cut / pass_cut: while a deferred spot light is made (split_splice) the frame's later commands and passes
     * wait at the top of the arrays: 1 + the room below them (0 = MAX_CMD / MAX_PASS, as always) */
    uint32_t cmd_cut, pass_cut;
    uint32_t seq;                        /* the game thread's frame serial (vrw_draw_next), the order frames are handed in */
    uint32_t game_frame; uint8_t game_frame_known;   /* vrw_split_close's frame number (vrw_split_frame_done finds it by it) */
    uint32_t nslot, nmark, nspotdef; split_slot slot[MAX_SLOTS]; split_mark mark[VRW_SPLIT_MARKS]; split_spot spotdef[MAX_SPOT];
    uint32_t sp_flags;                   /* SPF_*: atomic (the game thread and the builder) */
    uint8_t lv_open;                     /* a light view was left open at the frame's show (spot_views_flush refuses then, as before) */
    vrw_job job;                         /* the frame's job: its own fields from the show, the rest when finished */
} vset;
static vset B[FRAMES];
/* split: the scene builder's own arrays (one frame at a time: what it drew for the marks of one frame until that frame is
 * spliced). Only 3D draws are recorded here (vrw_draw_3d); no GPU memory (vtx, idx, picture, fx stay NULL). */
static vset SPS;
static uint32_t sps_seq;                 /* the frame whose marks SPS holds (0 = none); atomic */
/* split: the builder's mark being drawn (between vrw_split_begin and vrw_split_end; the builder's thread only) */
static struct { int on; unsigned k, idx; uint32_t npass; } SPW;
static unsigned cur; static int ready, failed;
static uint32_t rec_seq, hand_seq;       /* split: the game thread's frame serial; the next frame to hand over (atomic) */
static inline uint32_t cmd_lim(const vset *b){ return b->cmd_cut ? b->cmd_cut - 1u : MAX_CMD; }
static inline uint32_t pass_lim(const vset *b){ return b->pass_cut ? b->pass_cut - 1u : MAX_PASS; }
/* the frame buffer set the calling producer records into */
static inline vset *XB(void){ return vrw_sp_here() ? &SPS : &B[cur]; }
int vrw_sp_used;
uintptr_t vrw_sp_lo = ~(uintptr_t)0, vrw_sp_hi;
static struct { uint64_t marks, mark_refused, begins, begin_refused, ends, dones, done_unknown, closes, spliced, spot_deferred, spot_def_refused,
                dropped_cmds, dropped_slots, waits_set, wait_set_us, waits_sps, wait_sps_us, outside, refused, frame_mismatch; const char *refused_last; } SPC;
void vrw_sp_refused(const char *who){ SPC.refused++; SPC.refused_last = who; }

static struct {
    uint64_t sets, gets, bad_state, fog_type_refused, shade_flat, calls, by_prim[7], verts, cmds, clears,
             off_target, no_texture, camtex, points, overflow, bad_index, waits, wait_us, wait_timeouts, addr_fallback, border,
             pictures, picture_skipped, no_texture_logged, d3, d3_no_texture, d3_camtex, d3_wrap_shader, d3_cutout, d3_culled, d3_mirror_lost, d3_test_dropped, d3_test_never, d3_blend_dropped, d3_fog,
             lit_draws, lit_sets, lit_full, lights_given, lights_none,
             fx_passes, fx_draws, fx_refused, fx_copies,
             proj_lights, proj_draws, proj_refused, proj_skipped_unlit, proj_full, proj_skipped_cutout, proj_not_receiver,
             mfx_uv, mfx_env, mfx_full;
} C;

/* ---- the current object's lights (vrw_lights_set) ---- */
/* (split: X()->d.L, the calling producer's) */
static void vrw_lights_set_cpu_(vrw_id owner, const vrw_lights *in);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
void vrw_lights_set(vrw_id owner, const vrw_lights *in){ VRW_CPU_T0(VRW_CPU_LIGHTS); if (!rec_ && vq_take()) vq_put_lights(owner, in); else vrw_lights_set_cpu_(owner, in); VRW_CPU_T1(VRW_CPU_LIGHTS); }   /* vrw171 (split: never queued from the builder) */
void vrw_lights_apply(vrw_id owner, const vrw_lights *in){ vrw_lights_set_cpu_(owner, in); }
/* vrw200 (diagnostic, FIGHT TEST 9, debug.c): the sets holding a point light are counted (before anything is
 * dropped); vrw_debug_point_off = 1 drops the point lights from every set (the gun's flash lights the world with one) */
volatile int vrw_debug_point_off;
volatile uint32_t vrw_debug_point_sets;
static void vrw_lights_set_cpu_(vrw_id owner, const vrw_lights *in){
    vrw_lights cut;
    if (in && in->any) {
        uint32_t np = 0;
        for (unsigned i = 0; i < in->count && i < VRW_LIGHTS; i++) np += in->light[i].kind == VRW_LIGHT_POINT;
        if (np) {
            vrw_debug_point_sets++;
            if (vrw_debug_point_off) {
                cut = *in; cut.count = 0;
                for (unsigned i = 0; i < in->count && i < VRW_LIGHTS; i++) if (in->light[i].kind != VRW_LIGHT_POINT) cut.light[cut.count++] = in->light[i];
                in = &cut;
            }
        }
    }
    dctx *const x = X();
    float *const L = x->d.L;
    x->L_gen++; x->d.L_owner = owner; x->d.L_on = 0;
    if (!in || !in->any) { C.lights_none++; return; }
    memset(L, 0, VRW_LSET_FLOATS * sizeof *L);
    for (unsigned i = 0; i < VRW_LIGHTS; i++) {
        float *o = L + 16u * i;
        o[4 + 3] = -2.0f; o[8] = 1.0f;   /* no spot cut, k0 = 1 */
        if (i >= in->count) continue;
        const vrw_light *l = &in->light[i];
        if (l->kind == VRW_LIGHT_DIRECTIONAL) { o[0] = -l->at[0]; o[1] = -l->at[1]; o[2] = -l->at[2]; o[3] = 0.0f; }
        else { o[0] = l->pos[0]; o[1] = l->pos[1]; o[2] = l->pos[2]; o[3] = 1.0f; o[8] = l->att[0]; o[9] = l->att[1]; o[10] = l->att[2]; }
        o[4] = l->colour[0]; o[5] = l->colour[1]; o[6] = l->colour[2];
        if (l->kind == VRW_LIGHT_SPOT) { o[7] = l->cos_cut; o[11] = l->exponent; o[12] = l->at[0]; o[13] = l->at[1]; o[14] = l->at[2]; }
    }
    /* [67]: how many lights the set holds (vrw21: the vertex program stops there; the rest are
     * zero colour and added nothing) */
    L[64] = in->ambient[0]; L[65] = in->ambient[1]; L[66] = in->ambient[2]; L[67] = (float)(in->count < VRW_LIGHTS ? in->count : VRW_LIGHTS);
    x->d.L_on = 1; C.lights_given++;
}
int vrw_lights_for(vrw_id owner){ VQ_SYNC(); const dctx *x = X(); return x->d.L_on && owner && owner == x->d.L_owner; }

static int init(void){
    const uint32_t per = (MAX_VTX * (uint32_t)sizeof(vrw_vtx) + MAX_IDX * 2u + PICTURE_BYTES + MAX_FX * (uint32_t)sizeof(vrw_fx_param) + 4095u) & ~4095u;
    const uint32_t bytes = (per * FRAMES + 0x3FFFFu) & ~0x3FFFFu;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_draws", bytes, VRWB_MEM_GPU_READ) || !m.base) return 0;   /* the backend logs why */
    for (unsigned k = 0; k < FRAMES; k++) {
        uint8_t *p = m.base + per * k;
        B[k].vtx = (vrw_vtx *)p; B[k].idx = (uint16_t *)(p + MAX_VTX * sizeof(vrw_vtx));
        B[k].picture = p + MAX_VTX * sizeof(vrw_vtx) + MAX_IDX * 2u;   /* 16-byte aligned: the sizes above are */
        B[k].fx = (vrw_fx_param *)(void *)(B[k].picture + PICTURE_BYTES);   /* 64-byte aligned: so are the sizes before it */
    }
    _Static_assert((MAX_VTX * sizeof(vrw_vtx) + MAX_IDX * 2u + PICTURE_BYTES) % 64u == 0, "the effect parameters must start 64-byte aligned");
    fprintf(stderr, "VRW DRAW buffers %u x %u KB\n", FRAMES, per >> 10);
    return 1;
}
static int buffers(void){
    if (!ready && !failed) { ready = init(); failed = !ready; if (failed) fprintf(stderr, "VRW DRAW buffers failed\n"); }
    return ready;
}

/* ---- render states ---- */
static int vrw_state_set_cpu_(uint32_t state, uint32_t value);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
static void sf_apply(uint32_t state, uint32_t value);   /* vrw172 */
int vrw_state_set(uint32_t state, uint32_t value){
    VRW_CPU_T0(VRW_CPU_STATE);
    int r_;
    if (!rec_ && vq_take()) { r_ = vrw_state_valid(state, value); vq_put_state(state, value); sf_apply(state, value); }   /* vrw171: the answer now, the change in order (split: never the builder's) */
    else r_ = vrw_state_set_cpu_(state, value);
    VRW_CPU_T1(VRW_CPU_STATE); return r_;
}
int vrw_state_apply(uint32_t state, uint32_t value){ return vrw_state_set_cpu_(state, value); }
/* vrw172: the game thread's copy of S while the queue holds state changes (vrw_state_get answered without waiting; vrw171d:
 * 45 gets a frame waited 1.0 ms). Made from S when the first record after a wait is queued (the queue is empty then and
 * every change since the wait was the game thread's own), then changed as each queued change will change S. The
 * recorder's own changes inside a mesh (vrw_veg.c, vrw_own.c) put back what they changed. */
static uint32_t Sf[RS_COUNT]; static int sf_stale = 1;
void vq_states_stale(void){ sf_stale = 1; }
void vq_states_fresh(void){ if (sf_stale) { memcpy(Sf, X0.d.S, sizeof Sf); sf_stale = 0; } }
static void sf_apply(uint32_t state, uint32_t value){
    if (!vrw_state_valid(state, value)) return;
    if (state == RS_TEXTUREADDRESS) Sf[RS_TEXTUREADDRESSU] = Sf[RS_TEXTUREADDRESSV] = value;
    else if ((state == RS_TEXTUREADDRESSU || state == RS_TEXTUREADDRESSV) && value != Sf[state]) Sf[RS_TEXTUREADDRESS] = 0;
    Sf[state] = value;
}
/* vrw171: vrw_state_set_cpu_'s answer: 0 for the states and values it refuses (its tests below, without their counts) */
int vrw_state_valid(uint32_t state, uint32_t value){
    if (state < 1u || state >= RS_COUNT || state == 18u || state == 19u) return 0;
    if (state == RS_FOGTYPE && value != 1u) return 0;
    if ((state == RS_SRCBLEND || state == RS_DESTBLEND) && !vrw_blend_factor_valid(value)) return 0;
    return 1;
}
static int vrw_state_set_cpu_(uint32_t state, uint32_t value){
    S_OF_CALLER;
    C.sets++;
    if (state < 1u || state >= RS_COUNT || state == 18u || state == 19u) { C.bad_state++; return 0; }
    switch (state) {
    case RS_TEXTUREADDRESS: S[RS_TEXTUREADDRESSU] = S[RS_TEXTUREADDRESSV] = value; break;
    case RS_TEXTUREADDRESSU: case RS_TEXTUREADDRESSV: if (value != S[state]) S[RS_TEXTUREADDRESS] = 0; break;   /* U and V may differ now */
    case RS_SHADEMODE: if (value == 1u) C.shade_flat++; break;
    /* vrw27 (VRW24 audit 2.7): this driver draws linear fog only (RenderWare's rwFOGTYPELINEAR = 1,
     * from the camera's fog plane to its far plane); another type is refused, the state keeps
     * its value and the caller gets 0 (RenderWare's "not supported"), counted */
    case RS_FOGTYPE: if (value != 1u) { C.fog_type_refused++; return 0; } break;
    /* step 1 blend: RenderWare's blend functions are 1..11; another value is refused (the state
     * keeps its value, counted in VRW BLEND factor_refused), not drawn as ONE */
    case RS_SRCBLEND: case RS_DESTBLEND: if (!vrw_blend_factor_ok(value)) return 0; break;
    default: break;
    }
    S[state] = value;
    return 1;
}
static int vrw_state_get_cpu_(uint32_t state, uint32_t *value);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_state_get(uint32_t state, uint32_t *value){
    if (vq_live && !vrwb_backend_thread() && !vrw_sp_here()) {   /* vrw172: records queued: the game's copy (split: the builder has its own) */
        if (state < 1u || state >= RS_COUNT || state == 18u || state == 19u) return 0;
        *value = Sf[state]; return 1;
    }
    VRW_CPU_T0(VRW_CPU_STATE); const int r_ = vrw_state_get_cpu_(state, value); VRW_CPU_T1(VRW_CPU_STATE); return r_; }
static int vrw_state_get_cpu_(uint32_t state, uint32_t *value){
    S_OF_CALLER;
    C.gets++;
    if (state < 1u || state >= RS_COUNT || state == 18u || state == 19u) { C.bad_state++; return 0; }
    *value = S[state];
    return 1;
}

/* ---- RenderWare values -> the driver's (vrw_job.h) ---- */
static uint8_t blend_factor(uint32_t v){
    switch (v) {
    case 1: return VRW_BLEND_ZERO;           case 2: return VRW_BLEND_ONE;
    case 3: return VRW_BLEND_SRC_COLOUR;     case 4: return VRW_BLEND_ONE_MINUS_SRC_COLOUR;
    case 5: return VRW_BLEND_SRC_ALPHA;      case 6: return VRW_BLEND_ONE_MINUS_SRC_ALPHA;
    case 7: return VRW_BLEND_DST_ALPHA;      case 8: return VRW_BLEND_ONE_MINUS_DST_ALPHA;
    case 9: return VRW_BLEND_DST_COLOUR;     case 10: return VRW_BLEND_ONE_MINUS_DST_COLOUR;
    case 11: return VRW_BLEND_SRC_ALPHA_SATURATE;
    default: return VRW_BLEND_ONE;
    }
}
/* the blend equation of a draw: vrw_blend_cmd (vrw_blend.c) */
static uint32_t stencil_func(uint32_t v){
    static const uint32_t f[9] = { VRW_CMP_ALWAYS, VRW_CMP_NEVER, VRW_CMP_LESS, VRW_CMP_EQUAL,
                                  VRW_CMP_LESS_EQUAL, VRW_CMP_GREATER, VRW_CMP_NOT_EQUAL,
                                  VRW_CMP_GREATER_EQUAL, VRW_CMP_ALWAYS };
    return f[v < 9u ? v : 0u];
}
static uint32_t stencil_op(uint32_t v){
    static const uint32_t o[9] = { VRW_STENCIL_KEEP, VRW_STENCIL_KEEP, VRW_STENCIL_ZERO, VRW_STENCIL_REPLACE,
                                  VRW_STENCIL_INCR_SAT, VRW_STENCIL_DECR_SAT, VRW_STENCIL_INVERT,
                                  VRW_STENCIL_INCR_WRAP, VRW_STENCIL_DECR_WRAP };   /* INCRSAT/DECRSAT saturate; INCR/DECR wrap */
    return o[v < 9u ? v : 0u];
}
static unsigned address(uint32_t v){
    switch (v) {
    case 1: return VRW_ADDR_WRAP;
    case 2: return VRW_ADDR_MIRROR;
    case 4: C.border++; return VRW_ADDR_BORDER;   /* border: the border colour is not kept yet (counted) */
    default: return VRW_ADDR_CLAMP;
    }
}
static unsigned filter_of(uint32_t filter){
    return filter == 1u || filter == 3u || filter == 4u ? VRW_FILTER_NEAREST : VRW_FILTER_LINEAR;   /* nearest texel / bilinear; one level */
}
/* the backend's sampler for RenderWare's filter and U / V addressing: returns the axes its
 * sampler cannot repeat (bit 0 U, bit 1 V); *mirror_lost: the mirrored axes neither it nor the
 * shader keeps (the backend's `lost` less the border axes, counted apart in address()) */
static unsigned sampler_set(vrwb_texdesc *t, uint32_t filter, uint32_t au, uint32_t av, unsigned *mirror_lost){
    const unsigned nborder = (au == 4u) + (av == 4u);
    unsigned lost = 0;
    const unsigned wrap = vrwb_texture_sampler(t, filter_of(filter), address(au), address(av), &lost) & 3u;
    *mirror_lost = lost > nborder ? lost - nborder : 0u;
    return wrap;
}
/* the sampler of a texture from a filter mode and U / V addressing (RenderWare's values);
 * returns which axes the GPU cannot repeat by itself (bit 0 U, bit 1 V: the shader does) */
static int sampler_of(vrwb_texdesc *t, uint32_t filter, uint32_t au, uint32_t av){
    unsigned mirror_lost = 0;
    const unsigned wrap = sampler_set(t, filter, au, av, &mirror_lost);
    C.d3_mirror_lost += mirror_lost;
    return (int)wrap;
}
/* vrw72: a 3D draw's sampler, kept per (texture description, RwTexture filterAddressing): the
 * backend's answer (the description it returns, the axes it cannot repeat, the mirrors lost) depends
 * on these alone, and a frame draws a few hundred such pairs (4 backend calls saved a draw); with the
 * description's size and palette for the log (VRW AB2: 3 backend calls more). Counted as before. */
/* (split: SK is the producer's own, dctx: a slot half written by the other thread would give a draw another texture) */
static unsigned sampler_3d(skeep *SK, vrwb_texdesc *t, uint32_t fa, uint32_t *texk, int *pal){
    fa &= 0xFFFFu;   /* filter in bits 0-7, U addressing 8-11, V 12-15 */
    const uint32_t au = fa >> 8 & 0xFu, av = fa >> 12 & 0xFu;
    const uint32_t *o = t->opaque;
    const unsigned k = ((o[0] ^ o[1] * 31u ^ o[2] * 131u ^ o[3] * 1031u ^ fa * 40503u) * 2654435761u) >> 24;   /* 0..255 */
    skeep *s = &SK[k];
    if (s->used && s->fa == fa && !memcmp(&s->in, t, sizeof *t)) {
        *t = s->out;
        C.border += (au == 4u) + (av == 4u);   /* address() counts these */
        C.d3_mirror_lost += s->lost;
        *texk = s->texk; *pal = s->pal;
        return s->wrap;
    }
    s->in = *t;
    unsigned mirror_lost = 0;
    const unsigned wrap = sampler_set(t, fa & 0xFFu, au, av, &mirror_lost);
    C.d3_mirror_lost += mirror_lost;
    uint32_t tw = 0, th = 0; int paletted = 0;
    vrwb_texture_info(t, &tw, &th, &paletted);
    s->out = *t; s->fa = fa; s->wrap = (uint8_t)wrap; s->lost = (uint8_t)mirror_lost; s->pal = (uint8_t)(paletted != 0);
    s->texk = (uint32_t)(((uint64_t)tw * th) >> 10); s->used = 1;
    *texk = s->texk; *pal = s->pal;
    return wrap;
}
/* vrw72: 1 / 255 steps of a colour byte (the same division, made once) */
static float K255[256]; static int k255_ok;
static void k255_make(void){ for (unsigned i = 0; i < 256u; i++) K255[i] = (float)i / 255.0f; k255_ok = 1; }
/* vrw72: vrw_draw_3d's VRW AB counters, added up here and handed to vrw_ab_add once a frame
 * (vrw_draw_job, before the frame's ab_frame): one atomic 64-bit add a slot a frame, not 4-9 a draw
 * (split: the producer's own, dctx.ab3: the builder's are handed over at vrw_split_end) */
#define AB3_ADD(slot, v) (x->ab3[slot] += (v))
static void ab3_flush(dctx *x){ for (unsigned i = 0; i < VRW_AB_SLOTS; i++) if (x->ab3[i]) { vrw_ab_add(i, x->ab3[i]); x->ab3[i] = 0; } }
/* vrw72: bone k's three columns (row vectors: p' = v * bone); bones past nbones or NULL: identity */
static void bones_put(float *s, const float *const *bones, uint32_t nbones){
    for (unsigned k = 0; k < 8u; k++) {
        const float *m = k < nbones ? bones[k] : NULL;
        float *d = s + 12u * k;
        if (m) for (unsigned j = 0; j < 3u; j++) for (unsigned i = 0; i < 4u; i++) d[4u * j + i] = m[4u * i + j];
        else for (unsigned j = 0; j < 3u; j++) for (unsigned i = 0; i < 4u; i++) d[4u * j + i] = i == j ? 1.0f : 0.0f;
    }
}
static void sampler(vrwb_texdesc *t){
    S_OF_CALLER;
    unsigned mirror_lost = 0;
    const unsigned wrap = sampler_set(t, S[RS_TEXTUREFILTER], S[RS_TEXTUREADDRESSU], S[RS_TEXTUREADDRESSV], &mirror_lost);
    C.addr_fallback += (wrap & 1u) + (wrap >> 1 & 1u) + mirror_lost;   /* every axis the sampler could not keep (2D: no shader repeat) */
}

/* the state of a draw from the render states */
static void state_of(vrw_cmd *c, int has_alpha){
    S_OF_CALLER;
    c->blend_on = S[RS_VERTEXALPHAENABLE] || has_alpha;
    c->src = blend_factor(S[RS_SRCBLEND]); c->dst = blend_factor(S[RS_DESTBLEND]);
    vrw_blend_cmd(c);   /* the equation; min / max take no factors: ONE / ONE */
    c->colour_mask = VRW_MASK_ALL;
    c->ztest = S[RS_ZTESTENABLE] != 0; c->zwrite = S[RS_ZWRITEENABLE] != 0;
    const uint32_t af = S[RS_ALPHATESTFUNCTION];   /* RwAlphaTestFunction: 1 never .. 8 always */
    c->at_on = af >= 1u && af <= 7u;
    c->at_lt = af == 2u || af == 4u || af == 6u; c->at_eq = af == 3u || af == 4u || af == 7u; c->at_gt = af == 5u || af == 6u || af == 7u;
    c->at_ref = (float)(S[RS_ALPHATESTFUNCTIONREF] & 0xFFu);
    if (S[RS_STENCILENABLE]) {
        c->st_func = stencil_func(S[RS_STENCILFUNCTION]); c->st_fail = stencil_op(S[RS_STENCILFAIL]);
        c->st_zfail = stencil_op(S[RS_STENCILZFAIL]); c->st_pass = stencil_op(S[RS_STENCILPASS]);
        c->st_ref = (uint8_t)S[RS_STENCILFUNCTIONREF]; c->st_mask = (uint8_t)S[RS_STENCILFUNCTIONMASK]; c->st_wmask = (uint8_t)S[RS_STENCILFUNCTIONWRITEMASK];
    } else {
        c->st_func = VRW_CMP_ALWAYS; c->st_fail = c->st_zfail = c->st_pass = VRW_STENCIL_KEEP;
        c->st_ref = 0; c->st_mask = c->st_wmask = 0xFF;
    }
}

/* ---- screen effects (vrw29, vrw_driver.h) ----
 * The effect targets' sizes (set once, before use); the effect state of the next Im2D draws:
 * where they sample, the program, and its parameters, copied into the frame's parameter slots
 * when a draw uses them after a change. */
static uint16_t FXW[VRW_FX_TARGET_COUNT], FXH[VRW_FX_TARGET_COUNT];
static uint8_t FXD[VRW_FX_TARGET_COUNT];   /* F2: the target has its own depth and stencil */
static struct { unsigned src, kind, dirty; vrw_fx_param p; } FX = { .p = { .k = { 1, 1, 1, 1 } } };
_Static_assert((int)VRW_FX_TARGET_COUNT == (int)VRW_FX_TARGETS_MAX, "vrw_driver.h and vrw_job.h effect targets");
static unsigned fx_given;   /* effect targets given out so far (0..VRW_FX_TARGET_COUNT - 1; the last is the backend's) */
static struct { uint32_t nv, ni, nfx, pic; } DPK;   /* vrw232 (diagnostic): the most a frame held since the last VRW POOLPK */
static unsigned fx_target_new_(uint32_t w, uint32_t h, int depth, const void *ra);
/* vrw55: the light view (vrw_light_view_begin): open, its view x projection, distance factor and
 * rectangle (split: the producer's, dctx.d.lv); its counters (VRW LIGHTVIEW) */
static struct { uint64_t opened, closed, draws, refused, dropped, reset, shadowed, shadow_refused; } LV;
unsigned vrw_fx_target_new(uint32_t w, uint32_t h){ VQ_SYNC(); return fx_target_new_(w, h, 0, __builtin_return_address(0)); }
/* vrw232 (diagnostic): who asked for each target (ra: the caller; base: this function, for the offset in the elf) */
static unsigned fx_target_new_(uint32_t w, uint32_t h, int depth, const void *ra){ VRW_CPU0_ONLY(VRW_FX_TARGET_COUNT);
    fprintf(stderr, "VRW FXOWN k=%u w=%u h=%u depth=%d ra=%p base=%p\n", fx_given, (unsigned)w, (unsigned)h, depth, ra, (const void *)vrw_fx_target_new);
    if (fx_given + 1u >= VRW_FX_TARGET_COUNT || !w || !h || w > 1024u || h > 1024u) { C.fx_refused++; return VRW_FX_TARGET_COUNT; }
    FXW[fx_given] = (uint16_t)w; FXH[fx_given] = (uint16_t)h;
    return fx_given++;
}
unsigned vrw_fx_target_new_depth(uint32_t w, uint32_t h){ VQ_SYNC();
    const unsigned k = fx_target_new_(w, h, 1, __builtin_return_address(0));
    if (k < VRW_FX_TARGET_COUNT) FXD[k] = 1;
    return k;
}
int vrw_fx_begin(unsigned target, int clear, const uint8_t rgba[4]){ VQ_SYNC(); return vrw_fx_begin_region(target, 0, 0, 0, 0, clear, rgba); }
static int fx_begin_region_b(vset *b, unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h, int clear, const uint8_t rgba[4]);
static int resume_picture_b(vset *b);
int vrw_fx_begin_region(unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h, int clear, const uint8_t rgba[4]){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = buffers() ? fx_begin_region_b(&B[cur], target, x, y, w, h, clear, rgba) : 0; VRW_CPU_T1(VRW_CPU_FX); return r_; }
/* (split: of frame set b: the game thread's current one, or a frame being finished, split_splice / spot_views_flush) */
static int fx_begin_region_b(vset *b, unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h, int clear, const uint8_t rgba[4]){
    const int fx = target >= VRW_FX_TARGET0 && target < VRW_FX_TARGET0 + VRW_FX_TARGET_COUNT;
    if ((target != VRW_FX_SCREEN && !fx) || (fx && !FXW[target - VRW_FX_TARGET0]) || b->npass >= pass_lim(b)) { C.fx_refused++; return 0; }
    if (w && (!fx || !h || x + w > FXW[target - VRW_FX_TARGET0] || y + h > FXH[target - VRW_FX_TARGET0])) { C.fx_refused++; return 0; }   /* a rectangle inside an effect target */
    uint32_t sw = 0, sh = 0;
    (void)vrw_screen_size(&sw, &sh);
    vrw_pass *p = &b->pass[b->npass++];
    p->first_cmd = b->nc; p->clear = clear ? 1u : 0u;
    p->clear_rgba = rgba && clear ? (uint32_t)rgba[0] | (uint32_t)rgba[1] << 8 | (uint32_t)rgba[2] << 16 | (uint32_t)rgba[3] << 24 : 0u;
    p->target = fx ? (uint8_t)(VRW_TARGET_FX0 + (target - VRW_FX_TARGET0)) : (uint8_t)VRW_TARGET_SCREEN;
    p->w = fx ? FXW[target - VRW_FX_TARGET0] : (uint16_t)sw; p->h = fx ? FXH[target - VRW_FX_TARGET0] : (uint16_t)sh;
    p->depth = fx ? FXD[target - VRW_FX_TARGET0] : 0u; p->early = 0;
    p->rx = (uint16_t)(w ? x : 0u); p->ry = (uint16_t)(w ? y : 0u); p->rw = (uint16_t)w; p->rh = (uint16_t)(w ? h : 0u);
    C.fx_passes++;
    return 1;
}
static int vrw_fx_source_cpu_(unsigned source, unsigned filter, unsigned addr_u, unsigned addr_v);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_fx_source(unsigned source, unsigned filter, unsigned addr_u, unsigned addr_v){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = vrw_fx_source_cpu_(source, filter, addr_u, addr_v); VRW_CPU_T1(VRW_CPU_FX); return r_; }
static int vrw_fx_source_cpu_(unsigned source, unsigned filter, unsigned addr_u, unsigned addr_v){
    const int fx = source >= VRW_FX_TARGET0 && source < VRW_FX_TARGET0 + VRW_FX_TARGET_COUNT;
    if ((source != VRW_FX_FROM_PICTURE && !fx) || (fx && !FXW[source - VRW_FX_TARGET0]) || filter > VRW_FILTER_LINEAR || addr_u > VRW_ADDR_BORDER || addr_v > VRW_ADDR_BORDER) { C.fx_refused++; return 0; }
    FX.src = source == VRW_FX_FROM_PICTURE ? (unsigned)VRW_SRC_SCENE : (unsigned)VRW_SRC_FX0 + (source - VRW_FX_TARGET0);
    FX.p.filter = (uint8_t)filter; FX.p.addr_u = (uint8_t)addr_u; FX.p.addr_v = (uint8_t)addr_v; FX.dirty = 1;
    return 1;
}
static int vrw_fx_program_cpu_(unsigned kind, const uint8_t lut[256][4], const float k[4], unsigned channel);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_fx_program(unsigned kind, const uint8_t lut[256][4], const float k[4], unsigned channel){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = vrw_fx_program_cpu_(kind, lut, k, channel); VRW_CPU_T1(VRW_CPU_FX); return r_; }
static int vrw_fx_program_cpu_(unsigned kind, const uint8_t lut[256][4], const float k[4], unsigned channel){
    if (kind == VRW_FX_NONE || kind >= VRW_FX_KINDS || ((kind == VRW_FX_LUT_RGB || kind == VRW_FX_LUT_CHANNEL) && !lut) || channel > (kind == VRW_FX_FOG_SLICE ? 3u : 2u)) { C.fx_refused++; return 0; }
    FX.kind = kind;
    if (lut) memcpy(FX.p.lut, lut, sizeof FX.p.lut);
    for (unsigned i = 0; i < 4u; i++) { FX.p.k[i] = k ? k[i] : 1.0f; FX.p.sel[i] = i == channel ? 1.0f : 0.0f; }
    if (kind == VRW_FX_FOG_SLICE) for (unsigned i = 0; i < 4u; i++) {   /* vrw110: the slices up to this one, the ones before it; channel 3: all, none before */
        FX.p.k[i] = i < 3u && (channel == 3u || i <= channel) ? 1.0f : 0.0f; FX.p.sel[i] = channel < 3u && i < channel ? 1.0f : 0.0f;
    }
    FX.dirty = 1;
    return 1;
}
static void vrw_fx_plain_cpu_(void);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
void vrw_fx_plain(void){ VQ_SYNC(); VRW_CPU0_ONLY(); VRW_CPU_T0(VRW_CPU_FX); vrw_fx_plain_cpu_(); VRW_CPU_T1(VRW_CPU_FX); }
static void vrw_fx_plain_cpu_(void){
    FX.src = VRW_SRC_TEXTURE; FX.kind = VRW_FX_NONE; FX.dirty = 1; FX.p.pad = 0;   /* postfx: a target's alpha as sampled */
    for (unsigned i = 0; i < 4u; i++) { FX.p.k[i] = 1.0f; FX.p.sel[i] = 0.0f; }
}
/* the effect fields of a draw: its source, program and parameter slot (a new slot after a
 * change); 0 = no slot left (the draw is dropped, counted) */
static int fx_fields(vrw_cmd *c){
    if (FX.src == VRW_SRC_TEXTURE && FX.kind == VRW_FX_NONE) return 1;
    typeof(B[0]) *b = &B[cur];
    if (FX.dirty || !b->nfx) {
        if (b->nfx >= MAX_FX) { C.fx_refused++; return 0; }
        b->fx[b->nfx++] = FX.p; FX.dirty = 0;
    }
    c->tsrc = (uint8_t)FX.src; c->fx = (uint8_t)FX.kind; c->fx_slot = (uint16_t)(b->nfx - 1u);
    if (FX.kind == VRW_FX_NONE) c->fx = VRW_FX_CONST;   /* a target sampled as it is: k = 1 */
    if (FX.src != VRW_SRC_TEXTURE) c->textured = 1;
    C.fx_draws++;
    return 1;
}
/* the pixels the current pass is drawn in: an effect target's size, else the camera raster's */
static void pass_size(uint32_t *w, uint32_t *h){
    const typeof(B[0]) *b = &B[cur];
    if (!b->npass) return;
    const vrw_pass *p = &b->pass[b->npass - 1u];
    if (p->target >= VRW_TARGET_FX0) { *w = p->w; *h = p->h; }
}

/* postfx (vrw_fx2.h): the next draws sample the picture / an effect target as its colour only,
 * alpha 1 (the parameters' pad byte: bit 0, read by the backend) */
void vrw_fx_alpha_one(int on){ VQ_SYNC(); VRW_CPU0_ONLY(); FX.p.pad = on ? 1u : 0u; FX.dirty = 1; }
/* postfx (vrw_fx2.c): an effect draw as it is given: n clip-space vertices, ni indices into them
 * (a triangle list), `c` its blend / texture state; its source, program and parameters from the
 * effect state (fx_fields). No render state is read. 1 = recorded */
int vrw_draw_fx(const vrw_vtx *v, uint32_t n, const uint16_t *idx, uint32_t ni, vrw_cmd *c){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!v || !n || !idx || !ni || !buffers()) return 0;
    typeof(B[0]) *b = &B[cur];
    if (b->nc >= MAX_CMD || b->nv + n > MAX_VTX || b->ni + ni > MAX_IDX) { C.overflow++; return 0; }
    if (!fx_fields(c)) return 0;
    memcpy(b->vtx + b->nv, v, n * sizeof *v); memcpy(b->idx + b->ni, idx, ni * 2u);
    c->prim = VRW_PRIM_TRIANGLES; c->first_vtx = b->nv; c->first_idx = b->ni; c->nidx = ni;
    b->cmd[b->nc++] = *c; b->nv += n; b->ni += ni; C.cmds++;
    return 1;
}
/* split: the builder sees its mark's frame's passes as they were at the mark (those entries are not changed until the
 * frame is spliced, after the builder is done with it) and its own commands */
vrw_pass *vrw_draw_passes(uint32_t *n){ VQ_SYNC();
    if (vrw_sp_here()) { *n = SPW.on ? SPW.npass : 0u; return SPW.on ? B[SPW.k].pass : NULL; }
    *n = ready ? B[cur].npass : 0u; return ready ? B[cur].pass : NULL;
}
const vrw_cmd *vrw_draw_cmds(uint32_t *n){ VQ_SYNC(); const vset *b = XB(); *n = ready ? b->nc : 0u; return ready ? b->cmd : NULL; }

/* ---- Im2D ---- */
static int vrw_im2d_cpu_(uint32_t prim, const vrw_im2d_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, float near_z, float far_z);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_im2d(uint32_t prim, const vrw_im2d_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, float near_z, float far_z){ VQ_SYNC(); VRW_CPU0_ONLY(1); VRW_CPU_T0(VRW_CPU_IM2D); const int r_ = vrw_im2d_cpu_(prim, v, n, index, ni, near_z, far_z); VRW_CPU_T1(VRW_CPU_IM2D); return r_; }
static int vrw_im2d_cpu_(uint32_t prim, const vrw_im2d_vertex *v, uint32_t n, const uint16_t *index, uint32_t ni, float near_z, float far_z){
    S_OF_CALLER;
    C.calls++; C.by_prim[prim < 7u ? prim : 0u]++;
    if (!v || !n || prim < P_LINELIST || prim > P_POINTLIST || (index && !ni)) return 1;
    if (X0.d.lv.on) { LV.dropped++; return 1; }   /* vrw55: not into a light view */
    uint32_t tw = 0, th = 0;
    if (!vrw_draw_target(&tw, &th) || !tw || !th) { C.off_target++; return 1; }
    if (prim == P_POINTLIST) { C.points++; return 1; }
    if (!buffers()) return 1;
    pass_size(&tw, &th);   /* vrw29: an effect target's pixels */
    vrw_cmd c; memset(&c, 0, sizeof c);
    int has_alpha = 0;
    if (FX.src == VRW_SRC_TEXTURE && S[RS_TEXTURERASTER]) {   /* vrw29: a target source replaces the raster */
        int camtex = 0;
        if (!vrw_texture_for_draw(S[RS_TEXTURERASTER], &c.tex, &camtex, &has_alpha)) {
            C.no_texture++;
            if (C.no_texture_logged < 40u) {   /* which rasters: the driver's own record of them */
                char d[128]; vrw_texture_describe(S[RS_TEXTURERASTER], d, sizeof d); C.no_texture_logged++;
                fprintf(stderr, "VRW DRAW no_texture raster=%08X prim=%u n=%u %s\n", (unsigned)S[RS_TEXTURERASTER], (unsigned)prim, (unsigned)n, d);
            }
            return 1;
        }
        if (camtex) { C.camtex++; return 1; }
        c.textured = 1; sampler(&c.tex);
    }
    /* the indices: the game's, or the vertices in order; a polyline becomes line pairs */
    const uint32_t count = index ? ni : n;
    const uint32_t nidx = prim == P_POLYLINE ? (count >= 2u ? (count - 1u) * 2u : 0u) : count;
    typeof(B[0]) *b = &B[cur];
    if (!nidx) return 1;
    if (b->nc >= MAX_CMD || b->nv + n > MAX_VTX || b->ni + nidx > MAX_IDX) { C.overflow++; return 1; }
    for (uint32_t k = 0; index && k < ni; k++) if (index[k] >= n) { C.bad_index++; return 1; }
    const float sx = 2.0f / (float)tw, sy = 2.0f / (float)th, zr = far_z != near_z ? 1.0f / (far_z - near_z) : 0.0f;
    vrw_vtx *o = b->vtx + b->nv;
    for (uint32_t k = 0; k < n; k++) {
        float z = (v[k].z - near_z) * zr;
        z = z < 0.0f ? 0.0f : z > 1.0f ? 1.0f : z;
        o[k].x = v[k].x * sx - 1.0f; o[k].y = 1.0f - v[k].y * sy; o[k].z = z;
        o[k].u = v[k].u; o[k].v = v[k].v; memcpy(o[k].rgba, v[k].rgba, 4);
    }
    uint16_t *ix = b->idx + b->ni;
    if (prim == P_POLYLINE) for (uint32_t k = 0; k + 1u < count; k++) { ix[2u * k] = index ? index[k] : (uint16_t)k; ix[2u * k + 1u] = index ? index[k + 1u] : (uint16_t)(k + 1u); }
    else if (index) memcpy(ix, index, nidx * 2u);
    else for (uint32_t k = 0; k < nidx; k++) ix[k] = (uint16_t)k;
    state_of(&c, has_alpha);
    if (!fx_fields(&c)) return 1;
    c.first_vtx = b->nv; c.first_idx = b->ni; c.nidx = nidx;
    c.lines = prim == P_LINELIST || prim == P_POLYLINE;
    c.prim = c.lines ? VRW_PRIM_LINES : prim == P_TRISTRIP ? VRW_PRIM_TRIANGLE_STRIP
           : prim == P_TRIFAN ? VRW_PRIM_TRIANGLE_FAN : VRW_PRIM_TRIANGLES;
    b->cmd[b->nc++] = c; b->nv += n; b->ni += nidx;
    C.verts += n; C.cmds++;
    {   /* vrw20b: the draw's screen area (its vertices' bounding box, game pixels) */
        float x0 = v[0].x, x1 = v[0].x, y0 = v[0].y, y1 = v[0].y;
        for (uint32_t k = 1; k < n; k++) { if (v[k].x < x0) x0 = v[k].x; if (v[k].x > x1) x1 = v[k].x; if (v[k].y < y0) y0 = v[k].y; if (v[k].y > y1) y1 = v[k].y; }
        vrw_ab_add(VRW_AB_D2, 1); vrw_ab_add(VRW_AB_AREA2, (uint64_t)((x1 - x0) * (y1 - y0)));
    }
    return 1;
}

/* a camera clear of the displayed target: a full-screen draw in the game's order that writes
 * the colour (image), depth 1.0 (Z) and stencil 0 (stencil) the mode asks for */
void vrw_draw_clear(uint32_t mode, uint32_t rgba){ VQ_SYNC(); VRW_CPU0_ONLY();
    if (!(mode & (CLEAR_IMAGE | CLEAR_Z | CLEAR_STENCIL)) || !buffers()) return;
    if (X0.d.lv.on) { LV.dropped++; return; }   /* vrw55: a light view is cleared when it opens */
    typeof(B[0]) *b = &B[cur];
    if (b->nc >= MAX_CMD || b->nv + 4u > MAX_VTX || b->ni + 6u > MAX_IDX) { C.overflow++; return; }
    static const float q[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    static const uint16_t qi[6] = { 0, 1, 2, 0, 2, 3 };
    vrw_vtx *o = b->vtx + b->nv;
    for (unsigned k = 0; k < 4u; k++) {
        o[k].x = q[k][0]; o[k].y = q[k][1]; o[k].z = 1.0f; o[k].u = o[k].v = 0.0f;
        o[k].rgba[0] = (uint8_t)rgba; o[k].rgba[1] = (uint8_t)(rgba >> 8); o[k].rgba[2] = (uint8_t)(rgba >> 16); o[k].rgba[3] = (uint8_t)(rgba >> 24);
    }
    memcpy(b->idx + b->ni, qi, sizeof qi);
    vrw_cmd c; memset(&c, 0, sizeof c);
    c.prim = VRW_PRIM_TRIANGLES; c.first_vtx = b->nv; c.first_idx = b->ni; c.nidx = 6;
    c.colour_mask = mode & CLEAR_IMAGE ? VRW_MASK_ALL : 0u;
    c.ztest = 0; c.zwrite = (mode & CLEAR_Z) != 0;
    c.st_func = VRW_CMP_ALWAYS; c.st_fail = c.st_zfail = VRW_STENCIL_KEEP;
    c.st_pass = mode & CLEAR_STENCIL ? VRW_STENCIL_REPLACE : VRW_STENCIL_KEEP;
    c.st_ref = 0; c.st_mask = c.st_wmask = 0xFF;
    c.clear = 1;
    b->cmd[b->nc++] = c; b->nv += 4u; b->ni += 6u;
    C.clears++; vrw_ab_add(VRW_AB_CLEARS, 1);
}

/* hd1/hd3 (2026-11-29): a larger picture in place of a screen picture. The hook (set by the movie decoder, NULL = none)
 * gets the game's picture and gives its larger twin: texels the GPU can read (rows of *ow x 4 bytes), kept unchanged by
 * the decoder until this frame is drawn (hd3: drawn from where it was decoded, no copy; vrw_driver.h). 1 = given. */
int (*vrw_picture_hd)(const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t stride_bytes, const uint8_t **texels,
                      uint32_t *ow, uint32_t *oh);
static struct { uint32_t drawn, missed; } HD;
void vrw_picture_hd_counts(uint32_t *drawn, uint32_t *missed){ *drawn = HD.drawn; *missed = HD.missed; }

/* a screen picture: copied into this frame's picture memory, drawn over the screen's top left
 * at its size (in the screen's game pixels), without blend, depth or alpha test */
int vrw_screen_picture(const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t stride_bytes){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    uint32_t sw = 0, sh = 0;
    if (!rgba || !w || !h || w > 512u || h > 512u || stride_bytes < w * 4u || !vrw_screen_size(&sw, &sh) || !buffers()) { C.picture_skipped++; return 0; }
    typeof(B[0]) *b = &B[cur];
    if (b->pictures || b->nc >= MAX_CMD || b->nv + 4u > MAX_VTX || b->ni + 6u > MAX_IDX) { C.picture_skipped++; return 0; }   /* one picture a frame */
    /* hd1: the same picture at a larger size (a movie's PS2 picture, movie_avc.c), drawn over the same screen area */
    const uint8_t *texels = b->picture; uint32_t tw = w, th = h;
    if (vrw_picture_hd) {
        uint32_t ow = 0, oh = 0; const uint8_t *hd = NULL;
        if (vrw_picture_hd(rgba, w, h, stride_bytes, &hd, &ow, &oh) && hd && ow && oh && ow <= VRW_HD_W && oh <= VRW_HD_H) {
            texels = hd; tw = ow; th = oh; HD.drawn++;
        } else HD.missed++;
    }
    if (texels == b->picture) for (uint32_t y = 0; y < h; y++) memcpy(b->picture + y * w * 4u, rgba + y * stride_bytes, w * 4u);
    vrw_cmd c; memset(&c, 0, sizeof c);
    const vrwb_image img = { .texels = texels, .palette = NULL, .w = tw, .h = th, .stride = tw * 4u, .format = VRW_TEX_RGBA8888 };
    if (!vrwb_texture_init(&c.tex, &img)) { C.picture_skipped++; return 0; }
    {   /* bilinear; addressing as a freshly described texture had it (repeat), no shader repeat (c.wrap 0), nothing counted */
        unsigned lost = 0;
        (void)vrwb_texture_sampler(&c.tex, VRW_FILTER_LINEAR, VRW_ADDR_WRAP, VRW_ADDR_WRAP, &lost);
    }
    const float x1 = (float)w * 2.0f / (float)sw - 1.0f, y1 = 1.0f - (float)h * 2.0f / (float)sh;
    const float q[4][4] = { { -1, 1, 0, 0 }, { x1, 1, 1, 0 }, { x1, y1, 1, 1 }, { -1, y1, 0, 1 } };
    static const uint16_t qi[6] = { 0, 1, 2, 0, 2, 3 };
    vrw_vtx *o = b->vtx + b->nv;
    for (unsigned k = 0; k < 4u; k++) { o[k].x = q[k][0]; o[k].y = q[k][1]; o[k].z = 0.0f; o[k].u = q[k][2]; o[k].v = q[k][3]; memset(o[k].rgba, 0xFF, 4); }
    memcpy(b->idx + b->ni, qi, sizeof qi);
    c.prim = VRW_PRIM_TRIANGLES; c.textured = 1; c.first_vtx = b->nv; c.first_idx = b->ni; c.nidx = 6;
    c.colour_mask = VRW_MASK_ALL;
    c.st_func = VRW_CMP_ALWAYS; c.st_fail = c.st_zfail = c.st_pass = VRW_STENCIL_KEEP; c.st_mask = c.st_wmask = 0xFF;
    b->cmd[b->nc++] = c; b->nv += 4u; b->ni += 6u; b->pictures++;
    C.pictures++;
    {   /* gap1 (2026-11-30): time between two movie pictures, in vblanks (16.7 ms): 2 = smooth at the game's 30 a second,
         * 3 = a 50 ms frame (a visible hitch). A gap past 250 ms is a new movie or a pause, not counted. */
        static uint64_t last, sum; static uint32_t n, v[5], max_us;
        const uint64_t t = vrwb_time_us();
        if (last && t - last < 250000u) {
            const uint32_t g = (uint32_t)(t - last);
            v[g < 25000u ? 0 : g < 42000u ? 1 : g < 58000u ? 2 : g < 75000u ? 3 : 4]++;
            n++; sum += g; if (g > max_us) max_us = g;
            if (n % 300u == 0)
                fprintf(stderr, "MOVIE GAPS n=%u v1=%u v2=%u v3=%u v4=%u v5plus=%u avg_us=%llu max_us=%u (v = 16.7 ms vblanks; v2 = smooth 30/s)\n",
                        n, v[0], v[1], v[2], v[3], v[4], (unsigned long long)(sum / n), max_us);
        }
        last = t;
    }
    return 1;
}

/* A1 (A/B, 2026-11-16): five phases of 300 shown frames: 0 all as before; 1 cutouts unblended; 2 the
 * effect images drawn from their swizzled copy (vrw_fx2.c); 3 the fog composite's table computed (the
 * backend); 4 all three. vrw_a1_mask(): the changes of the phase of the frame being described (bit 0
 * cutouts, 1 swizzled effect images, 2 the computed table); vrw_frame.c hands the phase to the backend
 * in job->ab bits 8-10.
 * Change 1: a 3D draw alpha-tested "greater than" and blended SRC_ALPHA / ONE_MINUS_SRC_ALPHA whose only
 * transparency is its texture's (vertex and material alpha 255, no fade, all colours written, depth
 * tested) is drawn without the blend, depth written, the reference at least 127 (alpha 128 and above
 * kept): a cutout. Applied when the frame is handed over (vrw_draw_job), after spot lights and
 * projected lights chose their draws (they see the draw as it was: the same work in every phase). */
#define A1_PHASES 5u
#define A1_MAX 2048u
unsigned vrw_a1_phase(void);
unsigned vrw_a1_mask(void);
static struct { uint32_t idx[A1_MAX], n; unsigned phase; uint64_t frames, cand, patched, zw_forced, ref_raised, full; } A1;
unsigned vrw_a1_phase(void){ VQ_SYNC(); return A1.phase; }
unsigned vrw_a1_mask(void){ VQ_SYNC(); return 6u; }   /* vrw86: fixed: the swizzled effect images and the computed table on, the unblended cutouts off (vrw85: -0.15 ms) */
static void a1_note(uint32_t k){ A1.cand++; if (A1.n < A1_MAX) A1.idx[A1.n++] = k; else A1.full++; }
static void a1_apply(vset *b){
    if (!(vrw_a1_mask() & 1u)) return;
    for (uint32_t i = 0; i < A1.n; i++) {
        if (A1.idx[i] >= b->nc) continue;
        vrw_cmd *c = &b->cmd[A1.idx[i]];
        c->blend_on = 0;
        if (!c->zwrite) { c->zwrite = 1; A1.zw_forced++; }
        if (c->at_ref < 127.0f) { c->at_ref = 127.0f; A1.ref_raised++; }
        A1.patched++;
    }
}
static void a1_next(void){
    A1.n = 0; A1.frames++;
    const unsigned ph = (unsigned)((vrw_frames_shown() + 1u) / 300u % A1_PHASES);   /* the next frame is shown as vrw_frames_shown() + 1 */
    if (ph == A1.phase) return;
    fprintf(stderr, "VRW A1 core phase=%u frames=%llu cutout_cand=%llu patched=%llu zwrite_forced=%llu ref_raised=%llu list_full=%llu\n",
            A1.phase, (unsigned long long)A1.frames, (unsigned long long)A1.cand, (unsigned long long)A1.patched,
            (unsigned long long)A1.zw_forced, (unsigned long long)A1.ref_raised, (unsigned long long)A1.full);
    A1.phase = ph; A1.frames = A1.cand = A1.patched = A1.zw_forced = A1.ref_raised = A1.full = 0;
}

/* a 3D draw (vrw_mesh.c): the mesh copy, its clip transform and colour, the material's
 * texture with the texture's own filter and addressing, the render states in force */
/* vrw95: the distance fog off for every draw (vrw_driver.h vrw_fog_off) */
static int fog_forced_off;
void vrw_fog_off(int off){ VQ_SYNC(); fog_forced_off = off != 0; }
static void b38_note(const vrw_cmd *c, vrw_id raster, const float *mvp, const uint8_t *colour, int translucent, int sp);   /* vrw259 (below) */
int vrw_draw_3d(const void *v, const uint16_t *idx, uint32_t nidx, uint32_t prim, const float mvp[16], const uint8_t colour[4],
                vrw_id raster, uint32_t filter_addressing, int translucent, const float *const *bones, uint32_t nbones, const vrw_draw_lit *lit){ VQ_SYNC();
    if (!buffers()) return 0;
    /* split: the calling producer's state and arrays (the builder: X1 and SPS, only inside a mark) */
    const int sp = vrw_sp_here();
    dctx *const x = sp ? &X1 : &X0;
    uint32_t *const S = x->d.S;
    vset *const b = sp ? &SPS : &B[cur];
    if (sp && !SPW.on) { SPC.outside++; return -1; }   /* the builder outside vrw_split_begin / end: nowhere to go */
    if (b->nc >= MAX_CMD || b->n3d >= MAX_3D || (bones && b->nskin >= MAX_SKIN)) return 0;
    if (x->d.lv.on) {   /* vrw55: a light view's draw: the clip rows, the distance factor, the bones */
        if (prim == VRW_PRIM_LINES) { LV.dropped++; return -1; }
        vrw_cmd c; memset(&c, 0, sizeof c);
        c.is3d = 1; c.caster = 1; c.prim = (uint8_t)prim; c.vbuf = v; c.ibuf = idx; c.nidx = nidx; c.u3d = b->n3d;
        c.ztest = 1; c.zwrite = 1; c.colour_mask = VRW_MASK_ALL; c.st_func = VRW_CMP_ALWAYS; c.st_mask = c.st_wmask = 0xFFu;
        float *u = b->u3d[b->n3d++];
        memset(u, 0, VRW_U3D * sizeof *u);
        for (unsigned j = 0; j < 4u; j++) for (unsigned i = 0; i < 4u; i++) u[4u * j + i] = mvp[4u * i + j];
        u[16] = x->d.lv.k;
        if (bones) {
            bones_put(b->bones[b->nskin], bones, nbones);   /* vrw72 */
            c.skin = 1u + b->nskin++;
        }
        b->cmd[b->nc++] = c;
        LV.draws++;
        return 1;
    }
    /* vrw52: an environment-map pass needs its parameters' slot (a transformed uv without one is
     * drawn untransformed, counted below) */
    if (lit && lit->mfx && lit->env && b->nmfx >= MAX_MFX) { C.mfx_full++; return 0; }
    vrw_cmd *const c = &b->cmd[b->nc]; memset(c, 0, sizeof *c);   /* vrw72: made in its slot (taken at the end), not copied there */
    int has_alpha = 0;
    uint32_t texk = 0; int paletted = 0;   /* vrw72: the texture's size (K texels) and palette, for VRW AB2 */
    if (raster) {
        int camtex = 0;
        if (!vrw_texture_for_draw(raster, &c->tex, &camtex, &has_alpha)) { C.d3_no_texture++; return -1; }   /* counted, not drawn */
        if (camtex) { C.d3_camtex++; return -1; }
        c->textured = 1;
        /* RwTexture filterAddressing: filter in bits 0-7, U addressing 8-11, V 12-15 */
        c->wrap = (uint8_t)sampler_3d(x->SK, &c->tex, filter_addressing, &texk, &paletted);   /* vrw72: kept per texture and word */
        if (c->wrap) C.d3_wrap_shader++;
    }
    state_of(c, 0);
    /* blending: vertex alpha on, the material / vertex colours translucent, or the texture has
     * transparent texels (RenderWare's rule for a raster with alpha); the alpha test is the
     * game's (its device starts with "greater than 0") */
    c->blend_on = S[RS_VERTEXALPHAENABLE] || translucent || has_alpha;
    /* step 1 blend: an object's own blend (vrw_object_blend) over the render states; a fade is
     * translucent whatever its colours and scales the draw's colour alpha by its opacity */
    /* vrw250 (B34, 2026-11-23): a MatFX environment-map pass keeps the blend of its render states (source
     * alpha / one) under an object's own blend. The game's fade 088E16A8 writes the GE blend directly (FIX a / FIX
     * 255 - a, pass 1 FIX 0 / FIX white) and marks the PSP driver's blend clean; the environment pass (0894E588) then
     * sets the source / destination blend render states, which on the PSP driver (0897FA28 cases 10 / 11) mark the
     * blend dirty again: the pass is drawn additive, not faded. Here the fade's SRC_ALPHA / 1 - SRC_ALPHA with the
     * pass's alpha 1 replaced the object by its dark reflection (a black monster with bright specks, the dead ones
     * black until gone) */
    const float alpha_k = lit && lit->mfx && lit->env ? 1.0f : vrw_blend_object(c, &translucent, has_alpha);
    if (has_alpha && c->at_on) C.d3_cutout++;
    /* a mesh whose every fragment has alpha exactly 1 (no transparent texel, vertex and material
     * alpha 255): the alpha test has one answer for all of it, worked out here, and a blend that
     * at alpha 1 writes the source colour is no blend. Same pixels; the GPU keeps its hidden
     * surface removal (a fragment program that may discard, or a blend, costs it that: vrw16 at the
     * truck 27 FPS against 38 with these states on every opaque mesh) */
    if (!translucent && !has_alpha) {
        if (c->at_on) {
            const float a = 255.0f;
            const int pass = (a < c->at_ref && c->at_lt) || (a == c->at_ref && c->at_eq) || (a > c->at_ref && c->at_gt);
            if (!pass) { C.d3_test_never++; return -1; }   /* the test rejects every fragment */
            c->at_on = 0; C.d3_test_dropped++;
        }
        if (c->blend_on && c->eq == VRW_EQ_ADD && (c->src == VRW_BLEND_ONE || c->src == VRW_BLEND_SRC_ALPHA)
            && (c->dst == VRW_BLEND_ZERO || c->dst == VRW_BLEND_ONE_MINUS_SRC_ALPHA)) { c->blend_on = 0; C.d3_blend_dropped++; }
    }
    /* vrw21: an alpha test that changes no pixel is not run (a discard costs the GPU its hidden
     * surface removal: 5.7 ms a frame at the truck, vrw20b). "Greater than 0" with a blend whose
     * result for alpha 0 is the destination (source factor alpha, add), no depth and no stencil
     * written: a fragment it would drop leaves every buffer as it was. */
    if (c->at_on) {
        const int gt0 = c->at_gt && !c->at_lt && !c->at_eq;
        const int ref0 = c->at_ref < 0.5f;
        const int blend_ok = c->blend_on && c->eq == VRW_EQ_ADD && c->src == VRW_BLEND_SRC_ALPHA
                             && (c->dst == VRW_BLEND_ONE_MINUS_SRC_ALPHA || c->dst == VRW_BLEND_ONE);
        const int stencil_w = (c->st_fail != VRW_STENCIL_KEEP || c->st_zfail != VRW_STENCIL_KEEP || c->st_pass != VRW_STENCIL_KEEP) && c->st_wmask;
        if (gt0 && ref0 && blend_ok && !c->zwrite && !stencil_w) { c->at_redundant = 1; AB3_ADD(VRW_AB_AT_RED, 1); }
        else {
            if (c->zwrite) AB3_ADD(VRW_AB_AT_ZW, 1);
            if (!ref0) AB3_ADD(VRW_AB_AT_REF, 1);
            if (!gt0) AB3_ADD(VRW_AB_AT_FUNC, 1);
            if (!blend_ok) AB3_ADD(VRW_AB_AT_BLEND, 1);
            if (stencil_w) AB3_ADD(VRW_AB_AT_STENCIL, 1);
        }
    }
    /* A1 change 1 (vrw_a1_mask bit 0): a cutout whose blend only softens its texture's edges */
    const int a1_cand = c->at_on && !c->at_redundant && c->at_gt && !c->at_lt && !c->at_eq && c->blend_on && c->eq == VRW_EQ_ADD
                        && c->src == VRW_BLEND_SRC_ALPHA && c->dst == VRW_BLEND_ONE_MINUS_SRC_ALPHA && c->colour_mask == VRW_MASK_ALL
                        && c->ztest && c->textured && has_alpha && !translucent && prim != VRW_PRIM_LINES && !(lit && lit->mfx && lit->env);
    /* culling (RwCullMode 2 back, 3 front): the game's device turns "back" into the GE's
     * counter-clockwise front face, which culls clockwise triangles on our screen (same
     * viewport as the old renderer's checked cull) */
    c->cull = S[RS_CULLMODE] == 2u ? 1u : S[RS_CULLMODE] == 3u ? 2u : 0u;
    if (c->cull) C.d3_culled++;
    c->is3d = 1; c->prim = prim; c->vbuf = v; c->ibuf = idx; c->nidx = nidx; c->u3d = b->n3d;
    c->lines = prim == VRW_PRIM_LINES;   /* step 1 D1: Im3D line lists / polylines */
    float *u = b->u3d[b->n3d++];
    for (unsigned j = 0; j < 4u; j++) for (unsigned i = 0; i < 4u; i++) u[4u * j + i] = mvp[4u * i + j];   /* clip row j = column j */
    if (!k255_ok) k255_make();
    for (unsigned k = 0; k < 4u; k++) u[16u + k] = K255[colour[k]];   /* vrw72: colour[k] / 255 */
    u[19] *= alpha_k;   /* step 1 blend: a fade's opacity (1 otherwise) */
    /* RenderWare's linear fog (the only fog type this driver accepts, vrw_state_set): from the
     * camera's fog plane to its far plane; colour 0x00RRGGBB */
    float fs = 0.0f, fe = 0.0f;
    c->fog = !fog_forced_off && S[RS_FOGENABLE] && vrw_fog_range(&fs, &fe);   /* vrw95: the debug menu's FOG switch */
    /* vrw72: the range's inverse, made again when the range changes (split: the producer's, dctx) */
    if (!x->fog_known || fs != x->fog_s || fe != x->fog_e) { x->fog_inv = fe > fs ? 1.0f / (fe - fs) : 1.0e6f; x->fog_s = fs; x->fog_e = fe; x->fog_known = 1; }
    u[20] = fe; u[21] = x->fog_inv; u[22] = c->fog ? 1.0f : 0.0f; u[23] = 0.0f;
    u[24] = K255[S[RS_FOGCOLOR] >> 16 & 0xFFu]; u[25] = K255[S[RS_FOGCOLOR] >> 8 & 0xFFu]; u[26] = K255[S[RS_FOGCOLOR] & 0xFFu]; u[27] = 1.0f;
    if (c->fog) C.d3_fog++;
    if (lit && lit->mfx) {   /* vrw52: the material effect's parameters (vrw_job.h VRW_MFX_FLOATS) */
        if (b->nmfx < MAX_MFX) {
            memcpy(b->mfx[b->nmfx], lit->mfx, sizeof b->mfx[0]);
            c->mfx = (uint16_t)(1u + b->nmfx++); c->env = lit->env ? 1u : 0u;
            if (c->env) C.mfx_env++; else C.mfx_uv++;
        } else C.mfx_full++;
    }
    if (bones) {   /* bone k: its three columns (row vectors: p' = v * bone) */
        bones_put(b->bones[b->nskin], bones, nbones);   /* vrw72: one test a bone, not one a float */
        c->skin = 1u + b->nskin++;
    }
    if (lit) {   /* world columns 0-2 (row vectors: p' = p * world) and the material; the light set once per object */
        float *w = b->ulit[c->u3d];
        for (unsigned j = 0; j < 3u; j++) for (unsigned i = 0; i < 4u; i++) w[4u * j + i] = lit->world ? lit->world[4u * i + j] : (i == j ? 1.0f : 0.0f);
        w[12] = lit->ka; w[13] = lit->kd; w[14] = lit->prelit; w[15] = 0.0f;
        c->world = 1;   /* vrw33b: the world matrix is known (vrw_light_project) */
        c->recv = lit->receiver;
        if (lit->nocast) c->nocast = 1u;   /* vrw251 (B37): not in the game's shadow-map lists (vrw_mesh.nocaster) */
        {   /* A3: its bounding sphere for the spot light's cut (a skinned draw: unknown) */
            float *bs = b->bsph[c->u3d];
            if (lit->bsph && !bones && lit->bsph[3] >= 0.0f) memcpy(bs, lit->bsph, 4u * sizeof *bs);
            else { bs[0] = bs[1] = bs[2] = 0.0f; bs[3] = -1.0f; }
        }
        if (!lit->light) goto unlit;   /* not lit: the world matrix only */
        if (!b->nlset || b->lset_gen != x->L_gen) {
            if (b->nlset >= MAX_LSET) { C.lit_full++; goto unlit; }
            memcpy(b->lsets[b->nlset++], x->d.L, sizeof x->d.L); b->lset_gen = x->L_gen; C.lit_sets++;
        }
        c->lit = b->nlset; C.lit_draws++;
        AB3_ADD(VRW_AB_LITD, 1); AB3_ADD(VRW_AB_LIGHTS, (uint64_t)x->d.L[67]);
    }
unlit:
    b38_note(c, raster, mvp, colour, translucent, sp);   /* vrw259 B38 diagnostic */
    if (a1_cand && !sp) a1_note(b->nc);   /* A1 (split: the game thread's commands only; its change is off, vrw_a1_mask) */
    b->nc++;   /* vrw72: the command is already in its slot */
    C.d3++;
    AB3_ADD(VRW_AB_D3, 1); AB3_ADD(VRW_AB_IDX3, nidx);   /* vrw20b */
    if (c->at_on) AB3_ADD(VRW_AB_CUT3, 1);
    if (c->blend_on) AB3_ADD(VRW_AB_BLEND3, 1);
    if (c->textured) {   /* vrw72: the size and palette from sampler_3d */
        AB3_ADD(VRW_AB_TEXK, texk);
        if (paletted) AB3_ADD(VRW_AB_PAL3, 1);
        if (c->wrap) AB3_ADD(VRW_AB_WRAP3, 1);
    }
    return 1;
}

/* ---- glare: visibility counters (vrw_driver.h vrw_vis_*, vrw_job.h VRW_VIS_*) ----
 * One block of VRW_VIS_BYTES per frame buffer set, in one uncached allocation made at the first
 * test (the CPU reads what the GPU wrote, and its zeroes may not sit in a cache over them). A
 * set's block is zeroed at its frame's first test and read when that frame's fence has passed:
 * at any vrw_vis_result call (not waiting), or at the latest when the set is reused (vrw_draw_next
 * waited for the fence). The answers are kept per test with the frame they belong to. */
_Static_assert((int)VRW_VIS_TESTS == (int)VRW_VIS_COUNTERS, "the driver's visibility tests are the job's counters");
_Static_assert(VRW_VIS_COUNTERS <= 32, "the counters marked in a frame are one 32-bit word");
static vrwb_mem VM; static int vis_ready, vis_failed;
static uint32_t vis_bits; static uint64_t vis_frame_of[VRW_VIS_COUNTERS];
static vrw_vis_counts VC;
static int vis_init(void){
    if (vis_ready || vis_failed) return vis_ready;
    if (!vrwb_mem_alloc(&VM, "vrw_vis", VRW_VIS_BYTES * FRAMES, VRWB_MEM_GPU_RW | VRWB_MEM_UNCACHED) || !VM.base) {   /* the backend logs why */
        vis_failed = 1; fprintf(stderr, "VRW VIS counters failed\n"); return 0;
    }
    for (unsigned k = 0; k < FRAMES; k++) B[k].vis = (uint32_t *)(void *)(VM.base + VRW_VIS_BYTES * k);
    vis_ready = 1;
    return 1;
}
/* set k's frame is done (its fence passed) or its drawing is lost (no fence): its answers */
static void vis_collect(unsigned k){
    typeof(B[0]) *b = &B[k];
    const uint32_t marked = b->vis_marked;
    if (!marked) return;
    b->vis_marked = 0;
    if (!b->fence) { VC.lost++; return; }
    uint32_t seen = 0;
    for (unsigned p = 0; p < VRW_VIS_PARTS; p++)
        for (unsigned c = 0; c < VRW_VIS_COUNTERS; c++) if (b->vis[p * VRW_VIS_COUNTERS + c]) seen |= 1u << c;
    seen &= marked;
    VC.answered++;
    for (unsigned c = 0; c < VRW_VIS_COUNTERS; c++) {
        if (!(marked >> c & 1u) || b->vis_frame < vis_frame_of[c]) continue;   /* a newer frame answered already */
        vis_frame_of[c] = b->vis_frame;
        if (seen >> c & 1u) { vis_bits |= 1u << c; VC.seen++; } else vis_bits &= ~(1u << c);
    }
}
static int vis_passed(unsigned k){ return B[k].fence && (int32_t)(*B[k].fence - B[k].fence_value) >= 0; }
/* vrw_draw_next: the set about to be reused (its fence waited for, or none: lost) */
static void vis_done(unsigned k){ vis_collect(k); }
/* the frames done so far, oldest first (their answers in order) */
static void vis_poll(void){
    for (;;) {
        unsigned best = FRAMES;
        for (unsigned k = 0; k < FRAMES; k++)
            if (k != cur && B[k].vis_marked && vis_passed(k) && (best == FRAMES || B[k].vis_frame < B[best].vis_frame)) best = k;
        if (best == FRAMES) return;
        vis_collect(best);
    }
}
/* vrw119d (vrw_internal.h): the commands so far; mark the ones from `from` on (vrw_cmd.veg) */
/* (split: the calling producer's commands: the builder's are SPS's, numbered there) */
uint32_t vrw_draw_ncmds(void){ VQ_SYNC(); return buffers() ? XB()->nc : 0u; }
void vrw_draw_mark_veg(uint32_t from, unsigned v){ VQ_SYNC();
    if (!buffers()) return;
    vset *const b = XB();
    for (uint32_t k = from; k < b->nc; k++) b->cmd[k].veg = (uint8_t)v;
}
void vrw_draw_mark_nocast(uint32_t from){ VQ_SYNC();   /* vrw128 */
    if (!buffers()) return;
    vset *const b = XB();
    for (uint32_t k = from; k < b->nc; k++) b->cmd[k].nocast = 1u;
}
/* vrw193 (vrw_internal.h): the skinned draws from `from` on use weight slots 0..n-1 only (vrw_cmd.wslots; 1..8) */
void vrw_draw_mark_wslots(uint32_t from, unsigned n){ VQ_SYNC();
    if (!buffers() || n < 1u || n > 8u) return;
    vset *const b = XB();
    for (uint32_t k = from; k < b->nc; k++) if (b->cmd[k].skin) b->cmd[k].wslots = (uint8_t)n;
}
/* vrw114 (vrw_driver.h) */
int vrw_draw_last_fogsoft(float length){ VQ_SYNC();
    if (!buffers() || !(length > 0.0f)) return 0;
    vset *const b = XB();
    if (vrw_sp_here() && (!SPW.on || b->nc <= B[SPW.k].mark[SPW.idx].first)) return 0;   /* split: the builder's mark's own draw only */
    float n = 0.0f, f = 0.0f;
    if (!b->nc || !b->cmd[b->nc - 1u].is3d || b->cmd[b->nc - 1u].caster || !vrw_camera_near_far(&n, &f) || !(f > n) || !(n > 0.0f)) return 0;
    vrw_cmd *c = &b->cmd[b->nc - 1u];
    float *u = b->u3d[c->u3d];
    u[24] = 1.0f / length; u[25] = n; u[26] = f; u[27] = 1.0f;
    c->fogsoft = 1; c->fog = 0;
    return 1;
}
int vrw_draw_vis_mark(uint32_t cmd, unsigned k){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!buffers() || k >= VRW_VIS_COUNTERS || !vis_init()) return 0;
    vset *const b = &B[cur];
    if (cmd >= b->nc || b->cmd[cmd].vis) return 0;
    if (!b->vis_marked) { memset(b->vis, 0, VRW_VIS_BYTES); b->vis_frame = vrw_frames_shown(); VC.frames++; }   /* the GPU is done with this set (vrw_draw_next) */
    b->cmd[cmd].vis = (uint8_t)(1u + k);
    b->vis_marked |= 1u << k;
    VC.marked++;
    return 1;
}
void vrw_draw_vis_refused(void){ VQ_SYNC(); VC.refused++; }
int vrw_vis_result(unsigned k, uint64_t *frame){ VQ_SYNC();
    *frame = 0;
    if (k >= VRW_VIS_COUNTERS) return 0;
    if (ready && vis_ready) vis_poll();
    *frame = vis_frame_of[k];
    return (int)(vis_bits >> k & 1u);
}
void vrw_vis_counts_get(vrw_vis_counts *out){ VQ_SYNC(); *out = VC; }

/* vrw127: the frame's spot light shadow views, drawn at its end with all their casters (spot_views_flush; split: per
 * frame buffer set, vset.spd) */
static uint64_t spd_done, spd_refused;
static void spot_views_flush(vset *b);   /* vrw127: at the end of this file */
/* ---- the frame ---- */
/* frame set k's job: its views drawn (vrw127), then its arrays (split: by the game thread at the show as before, or by the
 * thread that finishes a split frame, split_finish) */
static void job_of_set(unsigned k, vrw_job *job){
    vset *const b = &B[k];
    spot_views_flush(b);   /* vrw127 */
    job->fence = NULL; job->fence_value = 0;
    job->buffer = (int)k;
    job->cmds = b->cmd; job->ncmds = b->nc; job->vtx = b->vtx; job->idx = b->idx; job->u3d = &b->u3d[0][0]; job->bones = &b->bones[0][0];
    job->ulit = &b->ulit[0][0]; job->lsets = &b->lsets[0][0];
    job->passes = b->npass ? b->pass : NULL; job->npasses = b->npass; job->fx = b->fx;   /* vrw29 */
    job->proj = &b->proj[0][0];   /* vrw32 */
    job->mfx = &b->mfx[0][0];     /* vrw52 */
    job->spot = &b->spot[0][0]; job->spot_pattern = b->spot_pattern;   /* vrw_spot_light */
    memcpy(job->shot_path, b->shot, sizeof job->shot_path);   /* vrw51 */
    job->vis = b->vis_marked ? b->vis : NULL;   /* glare */
    job->read_dst = b->read.dst; job->read_stride = b->read.stride; job->read_w = b->read.w; job->read_h = b->read.h; job->read_target = b->read.target;   /* vrw50 */
    job->lbv_k = b->lbv_k; job->lbv_w = b->lbv_w; job->lbv_h = b->lbv_h; job->fx_drop = b->fx_drop; job->lbc_small = b->lbc_small; job->lbc_big = b->lbc_big; job->lbh_small = b->lbh_small; job->lbh_big = b->lbh_big;   /* vrw233, vrw234 */
    if (b->npass) {
        unsigned screen = 0;
        for (uint32_t i = 0; i < b->npass; i++) screen |= b->pass[i].target == VRW_TARGET_SCREEN;
        if (!screen) C.fx_copies++;   /* the backend copies the picture onto the screen */
    }
}
void vrw_draw_job(vrw_job *job){ VQ_SYNC();
    ab3_flush(&X0);   /* vrw72: this frame's vrw_draw_3d counters, before its ab_frame */
    job->fence = NULL; job->fence_value = 0; job->buffer = -1;
    if (!ready) { job->cmds = NULL; job->ncmds = 0; job->vtx = NULL; job->idx = NULL; return; }
    B[cur].lv_open = (uint8_t)(X0.d.lv.on != 0);
    job_of_set(cur, job);
    a1_apply(&B[cur]);   /* A1 change 1, in its phases */
    __atomic_store_n(&hand_seq, B[cur].seq + 1u, __ATOMIC_RELEASE);   /* split: this frame is handed at its show, as before (vrw_frame.c present) */
}
/* the fence of an issued frame goes to its buffer set (the render thread is done with it). split: the thread that hands
 * frames over may be the builder; the game thread reads the fence in vrw_draw_next (the value first, then the pointer) */
void vrw_draw_fence(const vrw_job *job){ VQ_SYNC();
    if (!ready || job->buffer < 0 || job->buffer >= (int)FRAMES) return;
    B[job->buffer].fence_value = job->fence_value;
    __atomic_store_n(&B[job->buffer].fence, job->fence, __ATOMIC_RELEASE);
}
static void split_wait_set(vset *b);   /* split: below */
/* after a frame was handed to the render thread: the next buffer set, emptied once the GPU is
 * done with the frame that used it (two frames ago: its fence is known, see vrw_frame.c) */
void vrw_draw_next(void){ VQ_SYNC(); VRW_CPU0_ONLY();
    if (!ready) return;
    cur = (cur + 1u) % FRAMES;
    vset *const b = &B[cur];
    split_wait_set(b);   /* split: its frame not handed over yet, or its fence not known yet: wait (handing over what is due) */
    if (b->fence) {
        const uint64_t at = vrwb_time_us();
        int waited = 0;
        uint64_t warned = at;
        while ((int32_t)(*b->fence - b->fence_value) < 0) {   /* the buffer is not written while the GPU may read it */
            const uint64_t t = vrwb_time_us();
            if (t - warned > 500000u) { C.wait_timeouts++; warned = t; fprintf(stderr, "VRW DRAW gpu late: waited %llu ms for frame buffer %u\n", (unsigned long long)((t - at) / 1000u), cur); }
            waited = 1; vrwb_sleep_us(100);
        }
        if (waited) { C.waits++; C.wait_us += vrwb_time_us() - at; vrw_ab_add(VRW_AB_FENCE, vrwb_time_us() - at); }
    }
    vis_done(cur);   /* glare: the counters of the frame that used this set (its fence passed above), before it is reused */
    if (b->nv > DPK.nv) DPK.nv = b->nv; if (b->ni > DPK.ni) DPK.ni = b->ni; if (b->nfx > DPK.nfx) DPK.nfx = b->nfx; if (b->pictures > DPK.pic) DPK.pic = b->pictures;   /* vrw232 */
    b->fence = NULL; b->nv = b->ni = b->nc = b->pictures = b->n3d = b->nskin = b->nlset = 0; b->lset_gen = 0;
    b->read.dst = NULL;   /* vrw50 */
    b->shot[0] = 0;   /* vrw51 */
    b->nmfx = 0;   /* vrw52 */
    a1_next();   /* A1: the next frame's phase */
    b->nspot = b->nspot_shadow = b->nlb = 0;   /* vrw_spot_light */
    b->lbv_k = b->lbc_small = b->lbc_big = b->lbh_small = b->lbh_big = 0; b->lbv_w = b->lbv_h = b->fx_drop = 0;   /* vrw233, vrw234 */
    b->spd_n = 0;   /* vrw127 */
    b->npass = b->nfx = 0; b->nproj = 0; vrw_fx_plain();   /* vrw29: a frame starts without passes and effect state */
    if (X0.d.lv.on) { X0.d.lv.on = 0; LV.reset++; }   /* vrw55: a light view left open ends with its frame */
    /* split: a new frame in the set: no marks, not queued, the next serial */
    b->nslot = b->nmark = b->nspotdef = 0; b->game_frame = 0; b->game_frame_known = 0; b->lv_open = 0;
    b->cmd_cut = b->pass_cut = 0;
    __atomic_store_n(&b->sp_flags, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&b->seq, ++rec_seq, __ATOMIC_RELEASE);
    vrw_texture_split_tick();   /* split: raster destroys deferred while their frames were in flight */
    vrw_fx2_next();   /* postfx: its per-frame state, its counters every 300 frames */
    vrw_blend_frame();                       /* step 1 blend: and with the render states' blend */
}

/* ---- a spot light (vrw_driver.h vrw_spot_light) ---- */
static struct { uint64_t lights, draws, casters, shadowed, refused, full, shadow_refused, shadow_full, cast_full, cut_receivers, cut_casters, not_receiver, clipped, off_screen, area_permille, merged, merged_unlit; } SP;
/* is command k of the current frame drawn into the picture (before the first pass, or in a pass whose target is the picture) */
static int spot_in_picture(const typeof(B[0]) *b, uint32_t k){
    if (!b->npass) return 1;
    if (k < b->pass[0].first_cmd) return 1;
    for (uint32_t p = b->npass; p-- > 0;) if (k >= b->pass[p].first_cmd) return b->pass[p].target == VRW_TARGET_SCENE;
    return 0;
}
/* an opaque 3D draw of the picture whose world matrix is known: what a spot light lights and shadows */
static int spot_solid(const vrw_cmd *c){
    /* (a draw a spot light lights in its own pass, vrw_spot_light below, keeps tsrc = the light's shadow) */
    return c->is3d && !c->clear && !c->lines && !c->blend_on && c->zwrite && c->ztest && !c->proj && (c->tsrc == VRW_SRC_TEXTURE || c->spot)
           && !c->caster && !c->env && c->world;
}
/* vrw126: what casts in the light's view, as the game's shadow map (0884641C: its world and objects, cut-outs with
 * their alpha test): an opaque draw as spot_solid, a cut-out too (its alpha test in the caster's program), and a
 * skinned one (a character) whatever its blending or depth writing (vrw55-125d: cut-outs and blended skinned draws
 * were left out: the monsters cast no flashlight shadow) */
static int spot_caster(const vrw_cmd *c){
    if (c->spot && !c->lit && !c->spot_unlit) return 0;   /* vrw127: a receiver drawn again by a light (blended, its copy) */
    if (c->nocast) return 0;   /* vrw128: the player (vrw_own) */
    if (spot_solid(c)) return 1;
    return c->is3d && !c->clear && !c->lines && !c->proj && (c->tsrc == VRW_SRC_TEXTURE || c->spot) && !c->caster && !c->env && c->world
           && ((!c->blend_on && c->zwrite && c->ztest) || c->skin);
}
/* vrw75: the light's cone as a volume (as the PSP's and ngx's flashlight at the truck): a pyramid, apex at
 * the light, its far end the square of the cone at the light's reach, drawn without colour into stencil
 * bit 0x80, inverting the bit where a face lies behind the scene's surface (depth test fails). A surface
 * inside the closed volume has one face behind it (odd), one in front of or behind the volume two or
 * none (even); the camera inside the volume or the near plane cutting it changes nothing (only faces in
 * front of the surface are lost, and they never invert). The receivers' light is drawn only where the bit
 * is set; the same volume drawn again after them inverts the same pixels back. The unit pyramid lives in
 * GPU memory once; each light's draw maps it with its own clip rows. */
#define VRW_SPOT_MERGE 1   /* vrw78: the light added in the receivers' own draws again (one pass, PowerVR's forward lighting); the volume only for the receivers drawn again */
#define SPOT_BIT 0x80u
static const vrw_mvtx *cone_vtx; static const uint16_t *cone_idx; static int cone_tried;
/* vrw79: the light map: the light of the receivers lit in their own draw, drawn small (1/16 of the
 * screen's pixels) before the picture; their draw reads it (bilinear) and adds texture x colour x it */
#define SPOT_LB_W 512u   /* vrw126: the game's 256 x 160 x 2 (vrw79-125d: 240 x 136) */
#define SPOT_LB_H 320u
static uint64_t sp_lb_lights, sp_lb_draws, sp_lb_lost;
static uint64_t sp_st_own;   /* vrw82: receivers with a stencil test of their own (the mirror's reflection), lit by their own pass */
static uint64_t sp_volumes, sp_volume_lost, sp_vol_front, sp_vol_back, sp_vol_cut, sp_vol_skip;   /* vrw76: by how the bit was set */
static int cone_init(void){
    if (cone_tried) return cone_vtx != NULL;
    cone_tried = 1;
    vrwb_mem m;
    if (!vrwb_mem_alloc(&m, "vrw_spot_cone", 512u, VRWB_MEM_GPU_READ) || !m.base) { fprintf(stderr, "VRW SPOT cone buffer failed\n"); return 0; }
    vrw_mvtx *v = (vrw_mvtx *)(void *)m.base;
    memset(v, 0, 5u * sizeof *v);
    for (unsigned k = 0; k < 5u; k++) {   /* 0 the apex; 1-4 the far square (-1 -1, 1 -1, 1 1, -1 1) */
        v[k].x = k == 0u ? 0.0f : (k == 2u || k == 3u) ? 1.0f : -1.0f;
        v[k].y = k == 0u ? 0.0f : k >= 3u ? 1.0f : -1.0f;
        v[k].z = k == 0u ? 0.0f : 1.0f;
        v[k].rgba[0] = v[k].rgba[1] = v[k].rgba[2] = v[k].rgba[3] = 255u;
    }
    static const uint16_t I[18] = { 0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1, 1, 2, 3, 1, 3, 4 };
    uint16_t *ix = (uint16_t *)(void *)(m.base + 256u);
    memcpy(ix, I, sizeof I);
    cone_vtx = v; cone_idx = ix;
    return 1;
}
/* A3: receivers (and shadow casters) the light cannot reach are left out: their bounding sphere wholly
 * outside the light's pyramid (the shader's own test: z in (0, reach], |st| <= 1 on both axes), or, for a
 * receiver, wholly off its own draw's screen (left, right, top, bottom, behind the eye). They are drawn as
 * without the light (the light they would get is 0): no copy in the light map, no light-map read. A cut
 * caster could not reach the shadow view either. Skinned draws (no sphere) are kept. */
#define VRW_SPOT_CULL 1   /* 0 off, 1 on, 2 A/B: on in even blocks of VRW_AB_FRAMES shown frames, off in odd ones (VRW SPOT3) */
static uint64_t sp_cut_fade, sp_cut_cone, sp_cut_view, sp_cut_kept, sp_cut_unknown, sp_cut_casters, sp_ab_lights[2], sp_ab_draws[2], sp_ab_lb[2];
static float sp_fade_last;   /* the last light's fade_L (0: none), logged */
/* vrw126: the light map at the game's own size x 2 (the picture is drawn at twice the PSP's): 256 x 160 -> 512 x 320,
 * or 480 x 272 -> 960 x 544 where the game chose that (vrw_spot.map_full). vrw79-125d: 240 x 136 (the light smeared
 * over 4 x 4 pixels: the stepladder in the hospital). */
/* vrw126: the skinned draws of the picture and whether they cast (the monsters' flashlight shadows, VRW SKINCAST) */
static uint64_t sk_seen, sk_cast, sk_was_out, sk_cut, sk_blend, sk_world, sk_env, sk_tsrc, sk_pic, sk_cull, sk_lights;
static int spot_cull_now(void){
    return VRW_SPOT_CULL == 1 || (VRW_SPOT_CULL == 2 && !((vrw_frames_shown() / VRW_AB_FRAMES) & 1u));
}
/* -1 unknown (no sphere), 0 may be lit, 1 outside the pyramid or its reach L, 2 off the draw's own screen (view),
 * 3 wholly farther from the light than Lk (its fading leaves under 0.4 / 255: 0 in 8 bits; Lk <= 0: none) */
static int spot_out(const typeof(B[0]) *b, const vrw_cmd *c, const vrw_spot *s, float L, float Lk, int view){
    const float *bs = b->bsph[c->u3d];
    if (!(bs[3] >= 0.0f)) return -1;
    const float *w = b->ulit[c->u3d];   /* row j: world column j (p' = p . row + row.w) */
    float cw[3], g[3][3];
    for (unsigned j = 0; j < 3u; j++) cw[j] = w[4u * j] * bs[0] + w[4u * j + 1u] * bs[1] + w[4u * j + 2u] * bs[2] + w[4u * j + 3u];
    for (unsigned j = 0; j < 3u; j++) for (unsigned k = 0; k < 3u; k++) g[j][k] = w[4u * j] * w[4u * k] + w[4u * j + 1u] * w[4u * k + 1u] + w[4u * j + 2u] * w[4u * k + 2u];
    float e = 0.0f;   /* the largest stretch squared of the world matrix, at most (Gershgorin on its Gram matrix) */
    for (unsigned j = 0; j < 3u; j++) { const float t = __builtin_fabsf(g[j][0]) + __builtin_fabsf(g[j][1]) + __builtin_fabsf(g[j][2]); if (t > e) e = t; }
    const float r = bs[3] * __builtin_sqrtf(e) * 1.01f + 0.01f;
    if (!(r < 1e15f)) return -1;
    const float d[3] = { cw[0] - s->pos[0], cw[1] - s->pos[1], cw[2] - s->pos[2] };
    const float la = __builtin_sqrtf(s->at[0] * s->at[0] + s->at[1] * s->at[1] + s->at[2] * s->at[2]);
    const float z = d[0] * s->at[0] + d[1] * s->at[1] + d[2] * s->at[2];
    if (z + r * la <= 0.0f || z - r * la > L) return 1;
    if (Lk > 0.0f && __builtin_sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - r > Lk) return 3;
    const float t = s->tan_half;
    for (unsigned a = 0; a < 4u; a++) {   /* the four sides: (+-right or +-up) - tan x at; outside where positive */
        const float *ax = a < 2u ? s->right : s->up; const float sg = (a & 1u) ? -1.0f : 1.0f;
        const float n[3] = { sg * ax[0] - t * s->at[0], sg * ax[1] - t * s->at[1], sg * ax[2] - t * s->at[2] };
        if (d[0] * n[0] + d[1] * n[1] + d[2] * n[2] > r * __builtin_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])) return 1;
    }
    if (view) {   /* the draw's own clip rows (model space): w +- x, w +- y, w */
        const float *u = b->u3d[c->u3d], rr = bs[3] * 1.01f + 0.01f;
        for (unsigned p = 0; p < 5u; p++) {
            float q[4];
            for (unsigned i = 0; i < 4u; i++) q[i] = u[12u + i] + (p == 4u ? 0.0f : (p & 1u ? -1.0f : 1.0f) * u[4u * (p >> 1) + i]);
            if (q[0] * bs[0] + q[1] * bs[1] + q[2] * bs[2] + q[3] < -rr * __builtin_sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2])) return 2;
        }
    }
    return 0;
}
/* the light's shadow view target and its light maps' targets (effect targets: made once, the first time a light needs
 * them; split: made by the game thread only, vrw_fx_target_new is its, so a light the game asked for after a mark has
 * them made when it is asked for, spot_prepare) */
static unsigned spot_target = VRW_FX_TARGET_COUNT; static int spot_target_tried;
static unsigned spot_lbs[2] = { VRW_FX_TARGET_COUNT, VRW_FX_TARGET_COUNT }; static int spot_lb_tried[2];
/* vrw233 (CDRAM): in a zone where the game asked for the full light map (960 x 544), the small one (512 x 320) is drawn
 * into the full one's corner (a pass into a rectangle, as the shadow cells) and read through a view of that corner
 * (vrw_job.h lbv_*): the same pixels, the same sampling; the small target is not made there, or freed when it was
 * (fx_drop, 8 frames after its last use). Zones that never ask for the full map keep the small one alone.
 * The first LBC_CHECKS times the small map is also drawn the old way and the backend compares both (VRW LBC).
 * vrw_spot_lb_corner(0): the old way (ux0:data/sho_native/vrw_lbcorner.txt "0", vrw_game_spot.inc). */
#define LBC_CHECKS 0u   /* vrw235: no checks (vrw234: the corner matched, 0 pixels differ) */
static struct { int on; volatile int big_zone; int small_dropped; uint32_t corner_run; unsigned checks; uint64_t corner_frames, drops; } LBC = { .on = 1 };
void vrw_spot_lb_corner(int on){ VQ_SYNC(); LBC.on = on != 0; fprintf(stderr, "VRW LBC corner=%d (ux0:data/sho_native/vrw_lbcorner.txt 0 = the old way)\n", LBC.on); }
/* vrw259 (B38 DIAGNOSTIC: in a real build): the grey smoky band ~1 s after entering DH_2_SHRINE.
 * VRW B38 once per kind of blended 3D draw (raster, blend, index count) in the first 360 frames after each zone entry
 * (vrw_level_changed): its raster, blend factors, colour alpha, the game's translucent flag, depth test / write, fog,
 * primitive, indices, lit, skinned, split builder, and the model origin on the screen (its mvp row 3: x / w, y / w, w).
 * At most 80 lines an entry. Read only. */
static uint64_t b38_start = ~0ull; static unsigned b38_n; static uint32_t b38_seen[80];
static void b38_note(const vrw_cmd *c, vrw_id raster, const float *mvp, const uint8_t *colour, int translucent, int sp){
    if (b38_start == ~0ull || !c->blend_on) return;
    const uint64_t f = vrw_frames_shown() - b38_start;
    if (f > 360u) return;
    const uint32_t key = raster ^ ((uint32_t)c->src << 8 | (uint32_t)c->dst << 16 | (uint32_t)c->eq << 24) ^ c->nidx * 2654435761u;
    const unsigned n = __atomic_load_n(&b38_n, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < n && i < 80u; i++) if (b38_seen[i] == key) return;
    const unsigned k = __atomic_fetch_add(&b38_n, 1u, __ATOMIC_RELAXED);
    if (k >= 80u) return;
    b38_seen[k] = key;
    const float w = mvp ? mvp[15] : 0.0f;
    fprintf(stderr, "VRW B38 f=%llu raster=%08X blend=%u:%u/%u/%u alpha=%u translucent=%d z=%u/%u fog=%u prim=%u nidx=%u lit=%u skin=%u sp=%d origin=%.3f,%.3f,w=%.3f\n",
            (unsigned long long)f, (unsigned)raster, c->blend_on, c->src, c->dst, c->eq, colour ? (unsigned)colour[3] : 255u, translucent, c->ztest, c->zwrite, c->fog,
            c->prim, (unsigned)c->nidx, c->lit != 0, c->skin != 0, sp, (double)(w != 0.0f ? mvp[12] / w : 0.0f), (double)(w != 0.0f ? mvp[13] / w : 0.0f), (double)w);
}
void vrw_spot_level_reset(void){ LBC.big_zone = 0; LBC.small_dropped = 0; LBC.corner_run = 0;
    b38_start = vrw_frames_shown(); __atomic_store_n(&b38_n, 0u, __ATOMIC_RELAXED); }   /* vrw_frame.c vrw_level_changed (vrw259: B38) */
/* vrw234: the full map at the game's 480 x 272 into the full target's corner, read through the corner view (as above),
 * bilinear like the full one (4x fewer pixels). ux0:data/sho_native/vrw_lbhalf.txt "1"; default the full 960 x 544.
 * Check (LBH_CHECKS times, the first half frame of a run, then every 600): that frame the full map is drawn at
 * 960 x 544 (the picture reads it) and the half one into the small target's corner; the backend compares (VRW LBH). */
#define LBH_W 480u
#define LBH_H 272u
#define LBH_CHECKS 0u   /* vrw235: no checks (each one stalled the frame) */
static struct { int on; uint32_t run; unsigned checks; uint64_t frames; } LBH = { .on = 1 };   /* vrw235: always 480 x 272 */
void vrw_spot_lb_half(int on){ VQ_SYNC(); LBH.on = on != 0; fprintf(stderr, "VRW LBH half=%d (ux0:data/sho_native/vrw_lbhalf.txt 1 = the full light map at 480x272)\n", LBH.on); }
static int lbc_corner(unsigned lq){ return LBC.on && lq == 0u && LBC.big_zone && spot_lbs[1] < VRW_FX_TARGET_COUNT; }
static void spot_prepare(const vrw_spot *s){
    if (s->shadow && !spot_target_tried) { spot_target_tried = 1; spot_target = vrw_fx_target_new_depth(512u, 512u); }
    const unsigned lq = s->map_full ? 1u : 0u;
    if (!spot_lb_tried[lq] && !lbc_corner(lq)) { spot_lb_tried[lq] = 1; spot_lbs[lq] = lq ? vrw_fx_target_new_depth(960u, 544u) : vrw_fx_target_new_depth(SPOT_LB_W, SPOT_LB_H); }
    (void)cone_init();
}
static uint32_t spot_run(vset *b, const vrw_spot *s, const float *cvp, const vrwb_texdesc *pattern, int pattern_known, int may_make);
static uint32_t vrw_spot_light_cpu_(const vrw_spot *s);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
uint32_t vrw_spot_light(const vrw_spot *s){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_SPOT); const uint32_t r_ = vrw_spot_light_cpu_(s); VRW_CPU_T1(VRW_CPU_SPOT); return r_; }
static uint32_t vrw_spot_light_cpu_(const vrw_spot *s){
    if (!buffers() || !s) return 0;
    vset *const b = &B[cur];
    if (X0.d.lv.on) { SP.refused++; return 0; }   /* only while the picture is drawn (not into a light view) */
    if (b->nmark) {
        /* split: the picture's draws so far include the marks' (drawn by the builder later): the light is made when the
         * frame is spliced, at this place (split_splice), with the camera and pattern of now. Its draw count (the caller's
         * statistics, vrw_game_spot.inc) is not known now: 0 */
        if (!(s->tan_half > 0.0f)) { SP.refused++; return 0; }
        if (b->nspotdef >= MAX_SPOT || b->nslot >= MAX_SLOTS) { SP.full++; SPC.spot_def_refused++; return 0; }
        split_spot *d = &b->spotdef[b->nspotdef];
        memset(d, 0, sizeof *d);
        d->s = *s;
        const float *cvp = vrw_view_projection();
        if (cvp) { memcpy(d->vp, cvp, sizeof d->vp); d->vp_ok = 1; }
        if (s->pattern) {
            int camtex = 0, has_alpha = 0;
            if (vrw_texture_for_draw(s->pattern, &d->pattern, &camtex, &has_alpha) && !camtex) { (void)sampler_of(&d->pattern, 2u, 3u, 3u); d->pattern_ok = 1; }   /* linear, clamped */
        }
        spot_prepare(s);
        split_slot *q = &b->slot[b->nslot++];
        q->pos = b->nc; q->npass = b->npass; q->fpos = 0; q->kind = SLOT_SPOT; q->idx = (uint8_t)b->nspotdef++;
        SPC.spot_deferred++;
        return 0;
    }
    return spot_run(b, s, vrw_view_projection(), NULL, 0, 1);
}
/* the light into frame set b (the game thread's current one, or a frame being spliced): pattern_known: its pattern as
 * looked up when it was asked for (pattern NULL: none or not drawable), else looked up here; may_make: its targets may be
 * made here (the game thread) */
static uint32_t spot_run(vset *b, const vrw_spot *s, const float *cvp, const vrwb_texdesc *pattern, int pattern_known, int may_make){
    if (b->npass && b->pass[b->npass - 1u].target != VRW_TARGET_SCENE) { SP.refused++; return 0; }   /* only while the picture is drawn */
    if (b->nspot >= MAX_SPOT) { SP.full++; return 0; }
    if (!(s->tan_half > 0.0f)) { SP.refused++; return 0; }
    const unsigned slot = b->nspot;
    float *u = b->spot[slot];
    memset(u, 0, VRW_SPOT_FLOATS * sizeof *u);
    for (unsigned i = 0; i < 3u; i++) { u[i] = s->pos[i]; u[4u + i] = s->right[i]; u[8u + i] = s->up[i]; u[12u + i] = s->at[i]; u[16u + i] = s->colour[i]; u[20u + i] = s->att[i]; }
    u[3] = 1.0f / s->tan_half;
    if (!(u[20] + u[21] + u[22] > 0.0f)) u[20] = 1.0f;
    memset(&b->spot_pattern[slot], 0, sizeof b->spot_pattern[slot]);
    if (pattern_known) {
        if (pattern) { b->spot_pattern[slot] = *pattern; u[11] = 1.0f; }
    } else if (s->pattern) {
        int camtex = 0, has_alpha = 0;
        if (vrw_texture_for_draw(s->pattern, &b->spot_pattern[slot], &camtex, &has_alpha) && !camtex) {
            (void)sampler_of(&b->spot_pattern[slot], 2u, 3u, 3u);   /* linear, clamped */
            u[11] = 1.0f;
        }
    }
    /* the receivers and casters: the picture's opaque draws so far (before the light's own view, which
     * opens a pass) */
    const uint32_t end = b->nc;
    const int cull = spot_cull_now();   /* A3 */
    /* A3: past fade_L the light, 1 / (k0 + k1 d + k2 d^2) x its brightest colour (at least 1), is under 0.4 / 255:
     * the light map's and the picture's 8 bits get 0 there (0: no such distance) */
    float fade_L = 0.0f;
    {
        const float k0 = u[20], k1 = u[21], k2 = u[22];
        float cm = 1.0f;
        for (unsigned i = 0; i < 3u; i++) if (u[16u + i] > cm) cm = u[16u + i];
        const float q = 637.5f * cm;
        if (k0 >= 0.0f && k1 >= 0.0f && k2 >= 0.0f && k0 < q) {
            float dq = 0.0f;
            if (k2 > 0.0f) dq = (-k1 + __builtin_sqrtf(k1 * k1 + 4.0f * k2 * (q - k0))) / (2.0f * k2);
            else if (k1 > 0.0f) dq = (q - k0) / k1;
            if (dq > 0.0f && dq < 1e15f) fade_L = dq * 1.01f;
        }
    }
    sp_fade_last = fade_L;
    uint8_t shadow = VRW_SRC_TEXTURE;
    if (s->shadow) {
        if (!spot_target_tried && may_make) { spot_target_tried = 1; spot_target = vrw_fx_target_new_depth(512u, 512u); }
        const unsigned target = spot_target;
        const float n = s->near_z, f = s->far_z;
        if (target >= VRW_FX_TARGET_COUNT || !(n > 0.0f && f > n) || !(s->bias[0] >= 0.0f) || !(s->bias[1] >= 0.0f && s->bias[1] < 16.0f)) SP.shadow_refused++;
        else if (b->nspot_shadow >= 4u || b->spd_n >= 4u || pass_lim(b) - b->npass < 4u) SP.shadow_full++;
        else {
            const uint32_t view = b->nspot_shadow, x = (view & 1u) * 256u, y = (view >> 1) * 256u;
            /* the light's view x projection, rows (clip_j = row_j . (p, 1)): x and y over the cone, z -1..1
             * near..far, w the distance along the axis */
            float row[4][4];
            const float t = u[3], A = (f + n) / (f - n), Bz = -2.0f * f * n / (f - n);
            const float *ax[3] = { s->right, s->up, s->at };
            for (unsigned j = 0; j < 3u; j++) {
                const float *a = ax[j];
                row[j][0] = a[0]; row[j][1] = a[1]; row[j][2] = a[2]; row[j][3] = -(a[0] * s->pos[0] + a[1] * s->pos[1] + a[2] * s->pos[2]);
            }
            for (unsigned i = 0; i < 4u; i++) { row[3][i] = row[2][i]; row[0][i] *= t; row[1][i] *= t; row[2][i] = A * row[2][i]; }
            row[2][3] += Bz;
            float vp[16];   /* RwMatrix order: vp[4 i + j] = row j, column i */
            for (unsigned j = 0; j < 4u; j++) for (unsigned i = 0; i < 4u; i++) vp[4u * i + j] = row[j][i];
            const float depth_k = 1.0f / f;
            {   /* vrw127: its casters at the frame's end (spot_views_flush): the characters are drawn after the game's
                 * lamp call (0887FC84: objects 3 / 0x40 after the light map), its shadow map had them (0884641C, 0x18) */
                spot_view *sv = &b->spd[b->spd_n];
                sv->target = target; sv->x = x; sv->y = y; memcpy(sv->vp, vp, sizeof vp);
                memcpy(sv->row, row, sizeof row); sv->depth_k = depth_k; sv->f = f; sv->fade_L = fade_L;
                sv->cull = cull; sv->s = *s; b->spd_n++;
                const float iw = 1.0f / 512.0f;
                u[7] = 1.0f;
                u[24] = depth_k; u[25] = s->bias[0] * depth_k; u[26] = 0.5f * iw; u[27] = 0.5f * iw;
                u[28] = (float)x * iw; u[29] = (float)y * iw; u[30] = 256.0f * iw; u[31] = 256.0f * iw;
                /* vrw81: the slope bias in shadow-map texels (a texel at distance q spans 2 q tan(half angle) / 256):
                 * vrw59-80 took bias[1] as a fraction of the whole distance (0.3 q tan b: 1.5 m at 5 m, 45 degrees),
                 * the shadows came loose from what casts them */
                u[32] = s->bias[1] * (2.0f * s->tan_half / 256.0f) * depth_k;
                shadow = (uint8_t)(VRW_SRC_FX0 + target); b->nspot_shadow++; SP.shadowed++;
            }
        }
    }
    /* where the cone can light on the screen: its apex and its far end's corners through the camera
     * (a corner behind the eye: the whole screen) */
    u[33] = s->shadow && s->far_z > 0.0f ? s->far_z : 30.0f;
    u[36] = 1.0f; u[37] = 1.0f; u[38] = -1.0f; u[39] = -1.0f;
    {
        const float L = u[33], tn = s->tan_half;
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f; int all = !cvp;
        for (unsigned k = 0; k < 5u && !all; k++) {
            float q[3];
            for (unsigned i = 0; i < 3u; i++)
                q[i] = s->pos[i] + (k ? L * (s->at[i] + ((k & 1u) ? tn : -tn) * s->right[i] + ((k & 2u) ? tn : -tn) * s->up[i]) : 0.0f);
            float c[4];
            for (unsigned j = 0; j < 4u; j++) c[j] = q[0] * cvp[j] + q[1] * cvp[4u + j] + q[2] * cvp[8u + j] + cvp[12u + j];
            if (!(c[3] > 0.01f)) { all = 1; break; }
            const float x = c[0] / c[3], y = c[1] / c[3];
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        if (!all) {
            if (x1 < -1.0f || x0 > 1.0f || y1 < -1.0f || y0 > 1.0f) { SP.off_screen++; return 0; }   /* the cone is off the screen */
            /* the share of the screen it covers, counted (VRW SPOT area) */
            u[36] = x0 < -1.0f ? -1.0f : x0; u[37] = y0 < -1.0f ? -1.0f : y0; u[38] = x1 > 1.0f ? 1.0f : x1; u[39] = y1 > 1.0f ? 1.0f : y1;
            SP.clipped++; SP.area_permille += (uint64_t)((u[38] - u[36]) * (u[39] - u[37]) * 250.0f);
        }
    }
    b->nspot++;
    /* vrw78: first the receivers lit in their own draw (a lit one, or an unlit static one); `need` counts
     * the others, drawn again below (skinned unlit, a transformed uv, a repeat in the shader, an alpha
     * test other than "greater than", lit already by another spot light) */
    uint32_t drawn = 0, need = 0, need_st = 0;
    for (uint32_t k = 0; k < end; k++) {
        vrw_cmd *c = &b->cmd[k];
        if (!spot_solid(c) || !spot_in_picture(b, k)) continue;
        if (!c->recv) { SP.not_receiver++; continue; }
        if (cull) {   /* A3: one the light cannot reach: drawn as it is */
            const int o = spot_out(b, c, s, u[33], fade_L, 1);
            if (o == 3) { sp_cut_fade++; continue; }
            if (o == 1) { sp_cut_cone++; continue; }
            if (o == 2) { sp_cut_view++; continue; }
            if (o < 0) sp_cut_unknown++; else sp_cut_kept++;
        }
        const int test_ok = !c->at_on || c->at_redundant || (c->at_gt && !c->at_lt && !c->at_eq);
        /* vrw82: a draw with a stencil test of its own (the mirror's reflection, only inside the glass) stays
         * out of the light map: the map has no such stencil, the draw would light it all over the screen */
        const int st_own = c->st_func != VRW_CMP_ALWAYS;
        if (VRW_SPOT_MERGE && !st_own && c->lit && !c->spot && !c->mfx && !c->wrap && test_ok) { c->spot = (uint8_t)(1u + slot); c->tsrc = shadow; SP.merged++; drawn++; continue; }
        if (VRW_SPOT_MERGE && !st_own && !c->lit && !c->spot && !c->skin && !c->mfx && !c->wrap && test_ok) {   /* an unlit one the same way (vrw68) */
            c->spot = (uint8_t)(1u + slot); c->spot_unlit = 1; c->tsrc = shadow; SP.merged_unlit++; drawn++; continue;
        }
        need++;
        if (st_own) { need_st++; sp_st_own++; }
    }
    /* vrw79: their light into the light map (one a frame: the first light that merged any); each of their
     * draws then reads the map (tsrc) instead of computing the light itself. Without the map they are drawn
     * again below as the others. */
    if (drawn) {
        const unsigned lq = s->map_full ? 1u : 0u;
        if (!spot_lb_tried[lq] && may_make && !lbc_corner(lq)) { spot_lb_tried[lq] = 1; spot_lbs[lq] = lq ? vrw_fx_target_new_depth(960u, 544u) : vrw_fx_target_new_depth(SPOT_LB_W, SPOT_LB_H); }
        if (lq && spot_lbs[1] < VRW_FX_TARGET_COUNT) LBC.big_zone = 1;   /* vrw233 */
        const int corner = lbc_corner(lq);
        const unsigned lbt = corner ? spot_lbs[1] : spot_lbs[lq];
        /* vrw233 (check): the small map also drawn the old way, into its own target, and compared by the backend */
        /* vrw234: at the first corner frame of a run (vrw233: the 30th, never reached); the small target made for it */
        int check = corner && LBC.checks < LBC_CHECKS && (LBC.corner_run % 600u) == 0u;
        /* vrw234: the full map at 480 x 272 (LBH); its check draws it into the small target, the full one at 960 x 544 */
        const int half = LBH.on && lq == 1u && lbt < VRW_FX_TARGET_COUNT;
        int hcheck = half && LBH.checks < LBH_CHECKS && (LBH.run % 600u) == 0u;
        if ((check || hcheck) && !spot_lb_tried[0] && may_make) { spot_lb_tried[0] = 1; spot_lbs[0] = vrw_fx_target_new_depth(SPOT_LB_W, SPOT_LB_H); }
        if (spot_lbs[0] >= VRW_FX_TARGET_COUNT) check = hcheck = 0;
        int checked = 0;
        int lb_on = 0;
        static const uint8_t black[4] = { 0, 0, 0, 0 };
        if (check && pass_lim(b) - b->npass >= 5u && b->nc + 2u * drawn + 4u < cmd_lim(b) && fx_begin_region_b(b, VRW_FX_TARGET0 + spot_lbs[0], 0, 0, 0, 0, 1, black)) {
            const uint32_t cp = b->npass - 1u;
            for (uint32_t k = 0; k < end; k++) {
                const vrw_cmd *c = &b->cmd[k];
                if (c->spot != (uint8_t)(1u + slot) || !(c->lit || c->spot_unlit)) continue;
                vrw_cmd d = *c;
                d.lit = 0; d.spot_unlit = 0; d.spot_lo = 1; d.tsrc = shadow;
                d.blend_on = 0; d.colour_mask = VRW_MASK_ALL; d.zwrite = 1; d.ztest = 1;
                d.st_func = VRW_CMP_ALWAYS; d.st_fail = d.st_zfail = d.st_pass = VRW_STENCIL_KEEP; d.st_ref = 0; d.st_mask = d.st_wmask = 0;
                d.fx = VRW_FX_NONE; d.fx_slot = 0; d.env = 0; d.mfx = 0; d.vis = 0;
                b->cmd[b->nc++] = d;
            }
            b->pass[cp].early = 1;
            b->lbc_small = (uint8_t)(spot_lbs[0] + 1u); b->lbc_big = (uint8_t)(spot_lbs[1] + 1u); LBC.checks++; LBC.small_dropped = 0; LBC.corner_run = 31u; checked = 1;
        }
        if (hcheck && pass_lim(b) - b->npass >= 5u && b->nc + 2u * drawn + 4u < cmd_lim(b) && fx_begin_region_b(b, VRW_FX_TARGET0 + spot_lbs[0], 0, 0, LBH_W, LBH_H, 1, black)) {
            const uint32_t cp = b->npass - 1u;
            for (uint32_t k = 0; k < end; k++) {
                const vrw_cmd *c = &b->cmd[k];
                if (c->spot != (uint8_t)(1u + slot) || !(c->lit || c->spot_unlit)) continue;
                vrw_cmd d = *c;
                d.lit = 0; d.spot_unlit = 0; d.spot_lo = 1; d.tsrc = shadow;
                d.blend_on = 0; d.colour_mask = VRW_MASK_ALL; d.zwrite = 1; d.ztest = 1;
                d.st_func = VRW_CMP_ALWAYS; d.st_fail = d.st_zfail = d.st_pass = VRW_STENCIL_KEEP; d.st_ref = 0; d.st_mask = d.st_wmask = 0;
                d.fx = VRW_FX_NONE; d.fx_slot = 0; d.env = 0; d.mfx = 0; d.vis = 0;
                b->cmd[b->nc++] = d;
            }
            b->pass[cp].early = 1;
            b->lbh_small = (uint8_t)(spot_lbs[0] + 1u); b->lbh_big = (uint8_t)(lbt + 1u); LBH.checks++; LBC.small_dropped = 0; LBC.corner_run = 31u; checked = 2;
        }
        const int hrect = half && checked != 2;   /* the check frame draws the full map whole */
        if (lbt < VRW_FX_TARGET_COUNT && !b->nlb && pass_lim(b) - b->npass >= 3u && b->nc + drawn + 2u < cmd_lim(b) && fx_begin_region_b(b, VRW_FX_TARGET0 + lbt, 0, 0, corner ? SPOT_LB_W : hrect ? LBH_W : 0u, corner ? SPOT_LB_H : hrect ? LBH_H : 0u, 1, black)) {
            const uint32_t mp = b->npass - 1u;   /* vrw234: its own pass (a check pass may come before it) */
            if (half) { LBH.run++; if (hrect) { b->lbv_k = (uint8_t)(lbt + 1u); b->lbv_w = (uint16_t)LBH_W; b->lbv_h = (uint16_t)LBH_H; LBH.frames++; } }   /* vrw234 */
            else LBH.run = 0;
            if (half && !checked && LBC.on && LBC.big_zone && !LBC.small_dropped && spot_lbs[0] < VRW_FX_TARGET_COUNT) { b->fx_drop |= (uint16_t)(1u << spot_lbs[0]); LBC.small_dropped = 1; LBC.drops++; }   /* vrw234: the check's small target let go the next frame */
            if (corner) {   /* vrw233 */
                b->lbv_k = (uint8_t)(lbt + 1u); b->lbv_w = (uint16_t)SPOT_LB_W; b->lbv_h = (uint16_t)SPOT_LB_H; LBC.corner_frames++;
                if (++LBC.corner_run >= 8u && !LBC.small_dropped && !checked && spot_lbs[0] < VRW_FX_TARGET_COUNT) { b->fx_drop |= (uint16_t)(1u << spot_lbs[0]); LBC.small_dropped = 1; LBC.drops++; }
            } else LBC.corner_run = 0;
            for (uint32_t k = 0; k < end; k++) {
                vrw_cmd *c = &b->cmd[k];
                if (c->spot != (uint8_t)(1u + slot) || !(c->lit || c->spot_unlit)) continue;
                vrw_cmd d = *c;
                d.lit = 0; d.spot_unlit = 0; d.spot_lo = 1; d.tsrc = shadow;
                d.blend_on = 0; d.colour_mask = VRW_MASK_ALL; d.zwrite = 1; d.ztest = 1;
                d.st_func = VRW_CMP_ALWAYS; d.st_fail = d.st_zfail = d.st_pass = VRW_STENCIL_KEEP; d.st_ref = 0; d.st_mask = d.st_wmask = 0;
                d.fx = VRW_FX_NONE; d.fx_slot = 0; d.env = 0; d.mfx = 0; d.vis = 0;
                b->cmd[b->nc++] = d; sp_lb_draws++; sp_ab_lb[cull]++;
                c->tsrc = (uint8_t)(VRW_SRC_FX0 + lbt);
            }
            b->pass[mp].early = 1;   /* vrw127: before the picture, after the light's shadow view */
            (void)resume_picture_b(b);
            b->nlb++; lb_on = 1; sp_lb_lights++;
        }
        if (!lb_on) {
            for (uint32_t k = 0; k < end; k++) {
                vrw_cmd *c = &b->cmd[k];
                if (c->spot != (uint8_t)(1u + slot) || !(c->lit || c->spot_unlit)) continue;
                c->spot = 0; c->spot_unlit = 0; c->tsrc = VRW_SRC_TEXTURE; need++; drawn--;
            }
            sp_lb_lost++;
        }
    }
    /* vrw82: those with a stencil test of their own drawn again under that same test (nothing written to the
     * stencil), before the cone's volume changes its bit 0x80 (the glass's value 0xF1 has it) */
    for (uint32_t k = 0; k < end && need_st; k++) {
        vrw_cmd *c = &b->cmd[k];
        if (!spot_solid(c) || !spot_in_picture(b, k) || !c->recv || c->spot == (uint8_t)(1u + slot) || c->st_func == VRW_CMP_ALWAYS) continue;
        if (cull && spot_out(b, c, s, u[33], fade_L, 1) > 0) continue;   /* A3: cut above */
        if (b->nc + 3u >= cmd_lim(b)) { C.overflow++; break; }
        vrw_cmd d = *c;
        d.spot = (uint8_t)(1u + slot); d.tsrc = shadow;
        d.blend_on = 1; d.src = VRW_BLEND_ONE; d.dst = VRW_BLEND_ONE; d.eq = VRW_EQ_ADD;
        d.colour_mask = VRW_MASK_R | VRW_MASK_G | VRW_MASK_B;
        d.zwrite = 0; d.ztest = 1;
        d.st_fail = d.st_zfail = d.st_pass = VRW_STENCIL_KEEP; d.st_wmask = 0;   /* its own test, its own reference and mask */
        d.fx = VRW_FX_NONE; d.fx_slot = 0; d.env = 0; d.mfx = 0; d.lit = 0; d.vis = 0;
        b->cmd[b->nc++] = d; drawn++;
    }
    /* vrw75: the cone's volume into the stencil (above), for the receivers drawn again; kept to draw again after them */
    vrw_cmd vol; int vol_on = 0;
    if (need > need_st) {
        if (cvp && cone_init() && b->n3d < MAX_3D && b->nc + 2u <= cmd_lim(b)) {
            const float L = u[33] * 1.02f, tn = s->tan_half * 1.02f;   /* a little wider and longer than the light's own test */
            float ax[4][3];
            for (unsigned i = 0; i < 3u; i++) { ax[0][i] = s->right[i] * tn * L; ax[1][i] = s->up[i] * tn * L; ax[2][i] = s->at[i] * L; ax[3][i] = s->pos[i]; }
            float *o = b->u3d[b->n3d];
            memset(o, 0, VRW_U3D * sizeof *o);
            for (unsigned j = 0; j < 4u; j++)
                for (unsigned a = 0; a < 4u; a++)
                    o[4u * j + a] = cvp[j] * ax[a][0] + cvp[4u + j] * ax[a][1] + cvp[8u + j] * ax[a][2] + (a == 3u ? cvp[12u + j] : 0.0f);
            o[16] = o[17] = o[18] = o[19] = 1.0f;
            /* vrw76: how the bit is set. Clip z runs -w (near) .. w (far). All five corners past the near
             * plane: the volume lies wholly before the camera, the bit inverts where a face is IN FRONT of
             * the surface (depth test passes; the far plane cannot cut what decides). Otherwise (the camera
             * in or by the volume): where a face is BEHIND it (vrw75), which needs the far end on this side
             * of the far plane: when it is not, the pyramid is shortened to it (the light is lost only past
             * there). vrw75 drew every light the second way: indoors the far end (30) lay past the room
             * camera's far plane, no bit was set, no light. */
            float cz[5], cw[5];
            for (unsigned k = 0; k < 5u; k++) {
                const float lx = k == 0u ? 0.0f : (k == 2u || k == 3u) ? 1.0f : -1.0f, ly = k == 0u ? 0.0f : k >= 3u ? 1.0f : -1.0f, lz = k == 0u ? 0.0f : 1.0f;
                cz[k] = o[8] * lx + o[9] * ly + o[10] * lz + o[11];
                cw[k] = o[12] * lx + o[13] * ly + o[14] * lz + o[15];
            }
            int before = 1, past_far = 0;
            for (unsigned k = 0; k < 5u; k++) {
                if (!(cz[k] > -cw[k] + 0.001f * (cw[k] > 0.0f ? cw[k] : -cw[k]) && cw[k] > 0.0f)) before = 0;
                if (k && cz[k] >= cw[k] * 0.999f) past_far = 1;
            }
            int zfail = !before, skip = 0;
            if (zfail && past_far) {
                /* along each edge from the apex the clip coordinates are linear in t (0 apex, 1 the far end):
                 * the far end moved to the first t where an edge reaches the far plane */
                const float fa = cz[0] - cw[0] * 0.999f;
                float t = 1.0f;
                if (!(fa < 0.0f)) skip = 1;   /* the apex itself past the far plane */
                for (unsigned k = 1; k < 5u && !skip; k++) {
                    const float fk = cz[k] - cw[k] * 0.999f;
                    if (fk > 0.0f) { const float tk = fa / (fa - fk); if (tk < t) t = tk; }
                }
                if (!skip && t > 0.0f) { for (unsigned j = 0; j < 4u; j++) for (unsigned a = 0; a < 3u; a++) o[4u * j + a] *= t; sp_vol_cut++; }
                else skip = 1;
            }
            if (skip) { sp_vol_skip++; goto no_volume; }
            if (zfail) sp_vol_back++; else sp_vol_front++;
            memset(&vol, 0, sizeof vol);
            vol.is3d = 1; vol.prim = VRW_PRIM_TRIANGLES; vol.vbuf = cone_vtx; vol.ibuf = cone_idx; vol.nidx = 18u; vol.u3d = b->n3d++;
            vol.ztest = 1; vol.zwrite = 0; vol.colour_mask = 0; vol.cull = 0;
            vol.st_func = VRW_CMP_ALWAYS; vol.st_fail = VRW_STENCIL_KEEP;
            vol.st_zfail = zfail ? VRW_STENCIL_INVERT : VRW_STENCIL_KEEP; vol.st_pass = zfail ? VRW_STENCIL_KEEP : VRW_STENCIL_INVERT;
            vol.st_ref = 0; vol.st_mask = SPOT_BIT; vol.st_wmask = SPOT_BIT;
            b->cmd[b->nc++] = vol; vol_on = 1; sp_volumes++;
        } else sp_volume_lost++;
    no_volume:;
    }
    /* the others drawn again, adding their own texture x colour x the light (inside the volume) */
    for (uint32_t k = 0; k < end && need > need_st; k++) {
        vrw_cmd *c = &b->cmd[k];
        if (!spot_solid(c) || !spot_in_picture(b, k)) continue;
        if (!c->recv || c->spot == (uint8_t)(1u + slot) || c->st_func != VRW_CMP_ALWAYS) continue;   /* (merged above; vrw82: their own stencil above) */
        if (cull && spot_out(b, c, s, u[33], fade_L, 1) > 0) continue;   /* A3: cut above */
        if (c->at_on && !c->at_redundant) SP.cut_receivers++;   /* drawn with its alpha test */
        if (b->nc + (vol_on ? 1u : 0u) >= cmd_lim(b)) { C.overflow++; break; }   /* (room kept for the volume's second draw) */
        vrw_cmd d = *c;
        d.spot = (uint8_t)(1u + slot); d.tsrc = shadow;
        d.blend_on = 1; d.src = VRW_BLEND_ONE; d.dst = VRW_BLEND_ONE; d.eq = VRW_EQ_ADD;
        d.colour_mask = VRW_MASK_R | VRW_MASK_G | VRW_MASK_B;
        d.zwrite = 0; d.ztest = 1;
        d.st_func = VRW_CMP_ALWAYS; d.st_fail = d.st_zfail = d.st_pass = VRW_STENCIL_KEEP; d.st_ref = 0; d.st_mask = d.st_wmask = 0;
        if (vol_on) { d.st_func = VRW_CMP_EQUAL; d.st_ref = SPOT_BIT; d.st_mask = SPOT_BIT; }   /* vrw75: only inside the volume */
        d.fx = VRW_FX_NONE; d.fx_slot = 0; d.env = 0; d.mfx = 0; d.lit = 0; d.vis = 0;
        b->cmd[b->nc++] = d; drawn++;
    }
    if (vol_on) b->cmd[b->nc++] = vol;   /* vrw75: the bit back as it was */
    SP.lights++; SP.draws += drawn;
    sp_ab_lights[cull]++; sp_ab_draws[cull] += drawn;   /* A3 */
    return drawn;
}

/* ---- vrw32: a projected light (vrw_driver.h) ---- */
/* (split: the game thread's; it lights the draws of the current pass so far that are the game thread's own: a mark's
 * draws in that pass are not lit by it. No caller in the game now: vrw_light_project is used by none of the game's .inc files) */
uint32_t vrw_light_project(const vrw_projected_light *p){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!buffers() || !p) return 0;
    vset *const b = &B[cur];
    if (X0.d.lv.on) { C.proj_refused++; return 0; }   /* vrw55: not into a light view */
    if (b->npass && b->pass[b->npass - 1u].target != VRW_TARGET_SCENE && !b->pass[b->npass - 1u].depth) { C.proj_refused++; return 0; }   /* not in the picture or a target with depth (F2) */
    if (b->nproj >= MAX_PROJ) { C.proj_full++; return 0; }
    vrw_cmd t; memset(&t, 0, sizeof t);
    int camtex = 0, has_alpha = 0;
    if (!p->raster || !vrw_texture_for_draw(p->raster, &t.tex, &camtex, &has_alpha) || camtex) { C.proj_refused++; return 0; }
    const uint8_t wrap = (uint8_t)sampler_of(&t.tex, 2u, 3u, 3u);   /* linear, clamped */
    vrw_cmd st; memset(&st, 0, sizeof st); state_of(&st, 0);       /* the stencil in force */
    float *u = b->proj[b->nproj];
    for (unsigned j = 0; j < 4u; j++) for (unsigned i = 0; i < 4u; i++) u[4u * j + i] = p->tex_from_world[4u * i + j];
    const uint32_t nl = p->nlights < 2u ? p->nlights : 2u;
    for (unsigned l = 0; l < 2u; l++) {
        float *o = u + 16u + 12u * l;
        for (unsigned i = 0; i < 3u; i++) { o[i] = l < nl ? p->light[l].pos[i] : 0.0f; o[4u + i] = l < nl ? p->light[l].colour[i] : 0.0f; o[8u + i] = l < nl ? p->light[l].att[i] : 0.0f; }
        o[3] = 1.0f; o[7] = 0.0f; o[11] = 0.0f;
        if (l >= nl || !(o[8] + o[9] + o[10] > 0.0f)) o[8] = 1.0f;
    }
    u[40] = u[41] = u[42] = p->scale; u[43] = (float)nl;
    /* vrw55: the shadow (vrw_driver.h; vrw_job.h VRW_PROJ_FLOATS): the light view's rectangle in u, v,
     * the distance factor and bias, half a texel, the slope bias */
    uint8_t shadow = VRW_SRC_TEXTURE;
    for (unsigned i = VRW_PROJ_VS_FLOATS; i < VRW_PROJ_FLOATS; i++) u[i] = 0.0f;
    if (p->shadow_target) {
        const unsigned k = p->shadow_target - VRW_FX_TARGET0;
        const uint32_t *r = p->shadow_rect;
        if (p->shadow_target < VRW_FX_TARGET0 || k >= VRW_FX_TARGET_COUNT || !FXW[k] || !FXD[k] || !r[2] || !r[3] || r[0] + r[2] > FXW[k]
            || r[1] + r[3] > FXH[k] || !(p->shadow_depth_k > 0.0f) || !(p->shadow_bias[0] >= 0.0f) || !(p->shadow_bias[1] >= 0.0f && p->shadow_bias[1] < 1.0f)) LV.shadow_refused++;
        else {
            const float iw = 1.0f / (float)FXW[k], ih = 1.0f / (float)FXH[k];
            u[44] = (float)r[0] * iw; u[45] = (float)r[1] * ih; u[46] = (float)r[2] * iw; u[47] = (float)r[3] * ih;
            u[48] = p->shadow_depth_k; u[49] = p->shadow_bias[0] * p->shadow_depth_k; u[50] = 0.5f * iw; u[51] = 0.5f * ih;
            u[52] = p->shadow_bias[1] * p->shadow_depth_k;
            shadow = (uint8_t)(VRW_SRC_FX0 + k); LV.shadowed++;
        }
    }
    const unsigned slot = b->nproj++;
    const uint32_t first = b->npass ? b->pass[b->npass - 1u].first_cmd : 0u, end = b->nc;
    uint32_t n = 0;
    for (uint32_t k = first; k < end; k++) {
        const vrw_cmd *c = &b->cmd[k];
        if (!c->is3d || c->clear || c->lines || c->blend_on || !c->zwrite || !c->ztest || c->proj || c->tsrc || c->caster) continue;
        if (!c->world) { C.proj_skipped_unlit++; continue; }   /* no world matrix (Im3D) */
        /* vrw35: a draw its alpha test cuts (its own texture's alpha; the light's draw samples the
         * projected texture instead): left out, else its cut-away fragments would be lit (the
         * flashlight's beam model: a lit wedge) */
        if (c->at_on && !c->at_redundant) { C.proj_skipped_cutout++; continue; }
        if (!c->recv) { C.proj_not_receiver++; continue; }   /* vrw36: not a receiver (as the game decides) */
        if (b->nc >= MAX_CMD) { C.overflow++; break; }
        vrw_cmd d = *c;
        d.tex = t.tex; d.textured = 1; d.wrap = wrap; d.fx = VRW_FX_NONE; d.fx_slot = 0;
        d.blend_on = 1; d.src = VRW_BLEND_ONE; d.dst = VRW_BLEND_ONE; d.eq = VRW_EQ_ADD;
        d.colour_mask = VRW_MASK_R | VRW_MASK_G | VRW_MASK_B;
        d.zwrite = 0; d.ztest = 1; d.fog = 0; d.at_on = 0; d.at_redundant = 0;
        d.st_func = st.st_func; d.st_fail = st.st_fail; d.st_zfail = st.st_zfail; d.st_pass = st.st_pass;
        d.st_ref = st.st_ref; d.st_mask = st.st_mask; d.st_wmask = st.st_wmask;
        d.proj = (uint8_t)(1u + slot);
        d.tsrc = shadow;   /* vrw55: its shadow's target (VRW_SRC_TEXTURE: none) */
        d.env = 0; d.mfx = 0;   /* vrw52: the light's draw has no material effect */
        b->cmd[b->nc++] = d; n++;
    }
    C.proj_lights++; C.proj_draws += n;
    return n;
}

static void split_report(void);
void vrw_im3d_peaks(uint32_t out[8]); void vrw_mesh_pool_peak(uint32_t out[3]);   /* vrw232: vrw_im3d.c, vrw_mesh.c */
void vrw_draw_report(void){ VQ_SYNC();
    {   /* vrw232 (diagnostic): how much of each GPU-read pool a frame really uses (the most since the last report) */
        uint32_t ip[8], mp[3]; vrw_im3d_peaks(ip); vrw_mesh_pool_peak(mp);
        const double vb = (double)sizeof(vrw_vtx);
        fprintf(stderr, "VRW POOLPK draws: vtx=%u/%u (%.2f of %.2f MB) idx=%u/%u (%.2f of %.2f MB) fx=%u/%u pictures=%u (1 MB each) | im3d: vtx=%u/%u split_vtx=%u/%u idx=%u/%u quads=%u/%u | meshes: used_mb=%.2f peak_mb=%.2f of %.2f\n",
                DPK.nv, MAX_VTX, DPK.nv * vb / 1048576.0, MAX_VTX * vb / 1048576.0, DPK.ni, MAX_IDX, DPK.ni * 2.0 / 1048576.0, MAX_IDX * 2.0 / 1048576.0, DPK.nfx, MAX_FX, DPK.pic,
                ip[0], ip[1], ip[2], ip[3], ip[4], ip[5], ip[6], ip[7], mp[0] / 1048576.0, mp[1] / 1048576.0, mp[2] / 1048576.0);
        memset(&DPK, 0, sizeof DPK);
    }
    fprintf(stderr, "VRW DRAW calls=%llu line=%llu poly=%llu tri=%llu strip=%llu fan=%llu point=%llu verts=%llu cmds=%llu clears=%llu off_target=%llu "
            "no_texture=%llu camtex=%llu points=%llu overflow=%llu bad_index=%llu waits=%llu wait_ms=%.1f wait_timeouts=%llu sets=%llu gets=%llu bad_state=%llu fog_type_refused=%llu "
            "shade_flat=%llu addr_fallback=%llu border=%llu pictures=%llu picture_skipped=%llu d3=%llu d3_no_texture=%llu d3_camtex=%llu d3_wrap_shader=%llu d3_cutout=%llu d3_culled=%llu d3_mirror_lost=%llu d3_test_dropped=%llu d3_test_never=%llu d3_blend_dropped=%llu d3_fog=%llu lit_draws=%llu lit_sets=%llu lit_full=%llu lights_given=%llu lights_none=%llu\n",
            (unsigned long long)C.calls, (unsigned long long)C.by_prim[1], (unsigned long long)C.by_prim[2], (unsigned long long)C.by_prim[3],
            (unsigned long long)C.by_prim[4], (unsigned long long)C.by_prim[5], (unsigned long long)C.by_prim[6], (unsigned long long)C.verts,
            (unsigned long long)C.cmds, (unsigned long long)C.clears, (unsigned long long)C.off_target, (unsigned long long)C.no_texture,
            (unsigned long long)C.camtex, (unsigned long long)C.points, (unsigned long long)C.overflow, (unsigned long long)C.bad_index,
            (unsigned long long)C.waits, C.wait_us / 1000.0, (unsigned long long)C.wait_timeouts, (unsigned long long)C.sets, (unsigned long long)C.gets,
            (unsigned long long)C.bad_state, (unsigned long long)C.fog_type_refused, (unsigned long long)C.shade_flat,
            (unsigned long long)C.addr_fallback, (unsigned long long)C.border, (unsigned long long)C.pictures, (unsigned long long)C.picture_skipped,
            (unsigned long long)C.d3, (unsigned long long)C.d3_no_texture, (unsigned long long)C.d3_camtex, (unsigned long long)C.d3_wrap_shader, (unsigned long long)C.d3_cutout, (unsigned long long)C.d3_culled, (unsigned long long)C.d3_mirror_lost,
            (unsigned long long)C.d3_test_dropped, (unsigned long long)C.d3_test_never, (unsigned long long)C.d3_blend_dropped,
            (unsigned long long)C.d3_fog, (unsigned long long)C.lit_draws, (unsigned long long)C.lit_sets, (unsigned long long)C.lit_full, (unsigned long long)C.lights_given, (unsigned long long)C.lights_none);
    fprintf(stderr, "VRW PROJ lights=%llu draws=%llu refused=%llu skipped_unlit=%llu full=%llu skipped_cutout=%llu not_receiver=%llu\n", (unsigned long long)C.proj_lights, (unsigned long long)C.proj_draws,
            (unsigned long long)C.proj_refused, (unsigned long long)C.proj_skipped_unlit, (unsigned long long)C.proj_full, (unsigned long long)C.proj_skipped_cutout,
            (unsigned long long)C.proj_not_receiver);
    fprintf(stderr, "VRW SPOT lights=%llu draws=%llu casters=%llu shadowed=%llu refused=%llu full=%llu shadow_refused=%llu shadow_full=%llu cast_full=%llu cut_receivers=%llu cut_casters=%llu not_receiver=%llu clipped=%llu off_screen=%llu area_permille_avg=%llu merged=%llu merged_unlit=%llu\n",
            (unsigned long long)SP.lights, (unsigned long long)SP.draws, (unsigned long long)SP.casters, (unsigned long long)SP.shadowed, (unsigned long long)SP.refused,
            (unsigned long long)SP.full, (unsigned long long)SP.shadow_refused, (unsigned long long)SP.shadow_full, (unsigned long long)SP.cast_full,
            (unsigned long long)SP.cut_receivers, (unsigned long long)SP.cut_casters, (unsigned long long)SP.not_receiver,
            (unsigned long long)SP.clipped, (unsigned long long)SP.off_screen,
            (unsigned long long)(SP.clipped ? SP.area_permille / SP.clipped : 0u), (unsigned long long)SP.merged, (unsigned long long)SP.merged_unlit);
    fprintf(stderr, "VRW SPOT2 stencil_own=%llu lightmap_lights=%llu lightmap_draws=%llu lightmap_lost=%llu volumes=%llu volume_lost=%llu front=%llu back=%llu shortened=%llu skipped=%llu merge=%d\n", (unsigned long long)sp_st_own, (unsigned long long)sp_lb_lights, (unsigned long long)sp_lb_draws, (unsigned long long)sp_lb_lost, (unsigned long long)sp_volumes, (unsigned long long)sp_volume_lost,
            (unsigned long long)sp_vol_front, (unsigned long long)sp_vol_back, (unsigned long long)sp_vol_cut, (unsigned long long)sp_vol_skip, VRW_SPOT_MERGE);
    fprintf(stderr, "VRW SPOTVIEW deferred=%llu refused=%llu\n", (unsigned long long)spd_done, (unsigned long long)spd_refused);
    fprintf(stderr, "VRW SKINCAST lights=%llu seen=%llu cast=%llu cut_by_cone=%llu (old rule out=%llu: cutout=%llu blend_or_nozwrite=%llu) no_world=%llu env=%llu tsrc=%llu not_picture=%llu\n",
            (unsigned long long)sk_lights, (unsigned long long)sk_seen, (unsigned long long)sk_cast, (unsigned long long)sk_cull, (unsigned long long)sk_was_out,
            (unsigned long long)sk_cut, (unsigned long long)sk_blend, (unsigned long long)sk_world, (unsigned long long)sk_env, (unsigned long long)sk_tsrc, (unsigned long long)sk_pic);
    fprintf(stderr, "VRW SPOT3 cull=%d now=%d fade_last=%.1f cut_fade=%llu cut_cone=%llu cut_view=%llu kept=%llu unknown=%llu cut_casters=%llu on_lights=%llu on_draws=%llu on_lb=%llu off_lights=%llu off_lb=%llu\n",
            VRW_SPOT_CULL, spot_cull_now(), (double)sp_fade_last, (unsigned long long)sp_cut_fade, (unsigned long long)sp_cut_cone, (unsigned long long)sp_cut_view, (unsigned long long)sp_cut_kept, (unsigned long long)sp_cut_unknown,
            (unsigned long long)sp_cut_casters, (unsigned long long)sp_ab_lights[1], (unsigned long long)sp_ab_draws[1], (unsigned long long)sp_ab_lb[1],
            (unsigned long long)sp_ab_lights[0], (unsigned long long)sp_ab_lb[0]);
    fprintf(stderr, "VRW MFX uv=%llu env=%llu full=%llu\n", (unsigned long long)C.mfx_uv, (unsigned long long)C.mfx_env, (unsigned long long)C.mfx_full);
    fprintf(stderr, "VRW LIGHTVIEW opened=%llu closed=%llu draws=%llu refused=%llu dropped=%llu reset=%llu shadowed_lights=%llu shadow_refused=%llu\n",
            (unsigned long long)LV.opened, (unsigned long long)LV.closed, (unsigned long long)LV.draws, (unsigned long long)LV.refused,
            (unsigned long long)LV.dropped, (unsigned long long)LV.reset, (unsigned long long)LV.shadowed, (unsigned long long)LV.shadow_refused);
    fprintf(stderr, "VRW FX passes=%llu draws=%llu refused=%llu picture_copies=%llu\n",
            (unsigned long long)C.fx_passes, (unsigned long long)C.fx_draws, (unsigned long long)C.fx_refused, (unsigned long long)C.fx_copies);
    vrw_blend_report();   /* step 1 blend: VRW BLEND, every 300th frame */
    if (SPC.marks) split_report();   /* split (below): only once a mark was made */
}

/* ---- this frame's buffers for the driver's other parts (vrw_draw_int.h: vrw_sprites.c) ---- */
void vrw_draw_states(vrw_cmd *c, int has_alpha){ VQ_SYNC(); state_of(c, has_alpha); }
int vrw_draw_raster(vrw_cmd *c, int *has_alpha){ VQ_SYNC();
    S_OF_CALLER;
    *has_alpha = 0;
    if (!S[RS_TEXTURERASTER]) return 1;
    int camtex = 0;
    if (!vrw_texture_for_draw(S[RS_TEXTURERASTER], &c->tex, &camtex, has_alpha)) { C.no_texture++; return 0; }
    if (camtex) { C.camtex++; return 0; }
    c->textured = 1; sampler(&c->tex);
    return 1;
}
vrw_vtx *vrw_draw_reserve(uint32_t nv, uint32_t ni, uint16_t **ix){ VQ_SYNC(); VRW_CPU0_ONLY(NULL);
    if (!buffers()) return NULL;
    vset *const b = &B[cur];
    if (b->nc >= MAX_CMD || b->nv + nv > MAX_VTX || b->ni + ni > MAX_IDX) { C.overflow++; return NULL; }
    *ix = b->idx + b->ni;
    return b->vtx + b->nv;
}
int vrw_draw_commit(vrw_cmd *c, uint32_t nv, uint32_t ni){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!ready || !nv || !ni) return 0;
    if (X0.d.lv.on) { LV.dropped++; return 0; }   /* vrw55: sprites not into a light view */
    vset *const b = &B[cur];
    if (b->nc >= MAX_CMD || b->nv + nv > MAX_VTX || b->ni + ni > MAX_IDX) { C.overflow++; return 0; }
    c->first_vtx = b->nv; c->first_idx = b->ni; c->nidx = ni;
    b->cmd[b->nc++] = *c; b->nv += nv; b->ni += ni;
    C.verts += nv; C.cmds++;
    return 1;
}
/* vrw51: a picture of this frame's screen into a file (vrw_driver.h) */
int vrw_screen_shot(const char *path){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!buffers() || !path || !path[0] || strlen(path) >= sizeof B[cur].shot) return 0;
    memcpy(B[cur].shot, path, strlen(path) + 1u);
    return 1;
}
/* vrw50: a read-back of an effect target's top-left w x h into dst after this frame (vrw_driver.h) */
int vrw_fx_target_read(unsigned target, uint32_t w, uint32_t h, uint8_t *dst, uint32_t stride){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    const int fx = target >= VRW_FX_TARGET0 && target < VRW_FX_TARGET0 + VRW_FX_TARGET_COUNT;
    if (!buffers() || !fx || !dst || !w || !h || stride < w * 4u || w > FXW[target - VRW_FX_TARGET0] || h > FXH[target - VRW_FX_TARGET0] || B[cur].read.dst) { C.fx_refused++; return 0; }
    B[cur].read.dst = dst; B[cur].read.stride = stride; B[cur].read.w = (uint16_t)w; B[cur].read.h = (uint16_t)h;
    B[cur].read.target = (uint8_t)(VRW_TARGET_FX0 + (target - VRW_FX_TARGET0));
    return 1;
}
unsigned vrw_draw_pass_room(void){ VQ_SYNC(); return buffers() && !vrw_sp_here() ? MAX_PASS - B[cur].npass : 0u; }
unsigned vrw_fx_pass_room(void){ VQ_SYNC(); return vrw_draw_pass_room(); }
/* (split: the builder's pass is its mark's: the last pass the frame had at the mark) */
int vrw_draw_in_target(void){ VQ_SYNC();
    if (vrw_sp_here()) return SPW.on && SPW.npass && B[SPW.k].pass[SPW.npass - 1u].target >= VRW_TARGET_FX0;
    return ready && B[cur].npass && B[cur].pass[B[cur].npass - 1u].target >= VRW_TARGET_FX0;
}
int vrw_draw_in_depth_target(void){
    if (vrw_sp_here()) return vrw_draw_in_target() && B[SPW.k].pass[SPW.npass - 1u].depth;
    return vrw_draw_in_target() && B[cur].pass[B[cur].npass - 1u].depth;
}
/* the picture again after a pass into an effect target (vrw_driver.h) */
static int resume_picture_b(vset *b);
int vrw_fx_resume_picture(void){ VQ_SYNC(); VRW_CPU0_ONLY(0); VRW_CPU_T0(VRW_CPU_FX); const int r_ = buffers() ? resume_picture_b(&B[cur]) : 0; VRW_CPU_T1(VRW_CPU_FX); return r_; }
/* (split: of frame set b, as fx_begin_region_b) */
static int resume_picture_b(vset *b){
    if (!b->npass || b->npass >= pass_lim(b)) { C.fx_refused++; return 0; }
    uint32_t sw = 0, sh = 0;
    (void)vrw_screen_size(&sw, &sh);
    vrw_pass *p = &b->pass[b->npass++];
    p->first_cmd = b->nc; p->clear = 0; p->clear_rgba = 0; p->target = VRW_TARGET_SCENE; p->w = (uint16_t)sw; p->h = (uint16_t)sh;
    p->depth = 0; p->early = 0; p->rx = p->ry = p->rw = p->rh = 0;
    C.fx_passes++;
    return 1;
}
int vrw_draw_fx_slot(const vrw_fx_param *p, uint16_t *slot){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!buffers()) return 0;
    vset *const b = &B[cur];
    if (b->nfx >= MAX_FX) { C.fx_refused++; return 0; }
    b->fx[b->nfx] = *p; *slot = (uint16_t)b->nfx++;
    FX.dirty = 1;   /* the vrw_fx_* state's next draw takes a slot of its own */
    return 1;
}

/* ---- vrw55: a light's view (vrw_driver.h) ---- */
static const uint8_t lv_far_rgba[4] = { 255, 255, 255, 255 };   /* the farthest distance: R = G = 255 */
int vrw_light_view_begin(unsigned target, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const float view_proj[16], float depth_k){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    const int fx = target >= VRW_FX_TARGET0 && target < VRW_FX_TARGET0 + VRW_FX_TARGET_COUNT;
    lvs *const lv = &X0.d.lv;
    if (lv->on || !view_proj || !fx || !FXD[target - VRW_FX_TARGET0] || !w || !h || !(depth_k > 0.0f)) { LV.refused++; return 0; }
    if (!vrw_fx_begin_region(target, x, y, w, h, 1, lv_far_rgba)) { LV.refused++; return 0; }
    memcpy(lv->vp, view_proj, sizeof lv->vp); lv->k = depth_k; lv->w = w; lv->h = h; lv->on = 1; LV.opened++;
    return 1;
}
int vrw_light_view_end(void){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    if (!X0.d.lv.on) return 0;
    X0.d.lv.on = 0; LV.closed++;
    if (!vrw_fx_resume_picture()) LV.refused++;
    return 1;
}
/* (split: the calling producer's: the builder's is its mark's, X1) */
const float *vrw_draw_light_view(uint32_t *w, uint32_t *h){
    const lvs *const lv = &X()->d.lv;
    if (!lv->on) return NULL;
    if (w) *w = lv->w;
    if (h) *h = lv->h;
    return lv->vp;
}

/* vrw127: each shadowed spot light's view of the frame's opaque draws (spot_caster), drawn first (early). split: of frame
 * set b at its end (the game thread at the show, or the thread that finishes a split frame); the view's pass is opened
 * here as vrw_light_view_begin would (refused while a light view was left open at the show, as it refused then) */
static void spot_views_flush(vset *b){
    if (!b->spd_n || !ready) return;
    const uint32_t end = b->nc;
    for (unsigned q = 0; q < b->spd_n; q++) {
        const spot_view *v = &b->spd[q];
        const uint32_t vpass = b->npass;
        if (b->lv_open || v->target >= VRW_FX_TARGET_COUNT || !FXD[v->target] || !fx_begin_region_b(b, VRW_FX_TARGET0 + v->target, v->x, v->y, 256u, 256u, 1, lv_far_rgba)) {
            LV.refused++; spd_refused++; continue;
        }
        LV.opened++;
        b->pass[vpass].early = 2;   /* a light view: before the early passes that read it */
        sk_lights++;
        for (uint32_t k = 0; k < end; k++) {
            const vrw_cmd *c = &b->cmd[k];
            if (c->skin && c->is3d && !c->clear && !c->lines && !c->caster) {   /* vrw126: why a skinned draw would not cast */
                sk_seen++;
                if (!spot_solid(c)) sk_was_out++;
                if (c->at_on && !c->at_redundant) sk_cut++;
                if (c->blend_on || !c->zwrite || !c->ztest) sk_blend++;
                if (!c->world) sk_world++;
                if (c->env) sk_env++;
                if (c->proj || !(c->tsrc == VRW_SRC_TEXTURE || c->spot)) sk_tsrc++;
                if (!spot_in_picture(b, k)) sk_pic++;
            }
            if (!spot_caster(c) || !spot_in_picture(b, k)) continue;
            if (v->cull) { const int o = spot_out(b, c, &v->s, v->f, v->fade_L, 0); if (o == 1 || o == 3) { sp_cut_casters++; if (c->skin) sk_cull++; continue; } }   /* A3 */
            if (b->nc >= cmd_lim(b) || b->n3d >= MAX_3D) { SP.cast_full++; break; }
            if (c->skin) sk_cast++;
            const float *w = b->ulit[c->u3d];
            vrw_cmd d; memset(&d, 0, sizeof d);
            d.is3d = 1; d.caster = 1; d.prim = c->prim; d.vbuf = c->vbuf; d.ibuf = c->ibuf; d.nidx = c->nidx; d.skin = c->skin; d.wslots = c->wslots; d.u3d = b->n3d;
            d.textured = c->textured; d.tex = c->tex; d.at_on = c->at_on; d.at_redundant = c->at_redundant;   /* vrw126: a cut-out casts its texels only */
            d.at_lt = c->at_lt; d.at_eq = c->at_eq; d.at_gt = c->at_gt; d.at_ref = c->at_ref;
            const float cal = b->u3d[c->u3d][19];
            d.ztest = 1; d.zwrite = 1; d.colour_mask = VRW_MASK_ALL; d.st_func = VRW_CMP_ALWAYS; d.st_mask = d.st_wmask = 0xFFu;
            float *o = b->u3d[b->n3d++];
            memset(o, 0, VRW_U3D * sizeof *o);
            for (unsigned j = 0; j < 4u; j++)
                for (unsigned i = 0; i < 4u; i++)
                    o[4u * j + i] = v->row[j][0] * w[i] + v->row[j][1] * w[4u + i] + v->row[j][2] * w[8u + i] + (i == 3u ? v->row[j][3] : 0.0f);
            o[16] = v->depth_k; o[17] = cal;   /* vrw126: the material's alpha (the cut-out's test) */
            b->cmd[b->nc++] = d; SP.casters++;
        }
        LV.closed++;
        if (!resume_picture_b(b)) LV.refused++;
        spd_done++;
    }
    b->spd_n = 0;
    /* the picture resumed after the last view holds nothing: dropped */
    if (b->npass && b->pass[b->npass - 1u].target == VRW_TARGET_SCENE && b->pass[b->npass - 1u].first_cmd == b->nc) b->npass--;
}

/* ---- split: the second producer (vrw_internal.h; split/scene_packet.h, the driver section) ----
 * CPU0 (the game thread) records frame N into B[cur] as before; a mark is a place in that stream (its count of commands
 * and passes so far) and a copy of the state its draws need. The builder (CPU1) records each mark's draws into SPS under
 * that state. When both the show (vrw_draw_split_close, CPU0) and vrw_split_frame_done (the builder) happened, the thread
 * that came second splices SPS into B[k] (split_splice) and makes the frame's job (split_finish); frames are handed over
 * in their order (hand_seq) by vrw_frame.c's vrw_split_pump. B[k] is not reused by CPU0 before its frame was handed and
 * its fence is known (split_wait_set): with 3 sets CPU0 records N+1 while the builder draws N and the GPU draws N-1. */
static void split_finish(unsigned k);
static uint64_t split_us_max, split_us;
static void split_set_done(unsigned k);
static unsigned set_of_seq(uint32_t seq){
    for (unsigned k = 0; k < FRAMES; k++) if (__atomic_load_n(&B[k].seq, __ATOMIC_ACQUIRE) == seq) return k;
    return FRAMES;
}
unsigned vrw_split_mark(void){ VQ_SYNC();
    if (vrw_sp_here() || !buffers()) { SPC.mark_refused++; return ~0u; }
    vset *const b = &B[cur];
    if (b->nmark >= VRW_SPLIT_MARKS || b->nslot >= MAX_SLOTS) { SPC.mark_refused++; return ~0u; }
    if (!k255_ok) k255_make();   /* the builder's vrw_draw_3d reads K255: made before it can draw */
    __atomic_store_n(&vrw_sp_used, 1, __ATOMIC_RELEASE);   /* the shared caches lock from now on (vrw_internal.h) */
    const unsigned idx = b->nmark;
    split_mark *m = &b->mark[idx];
    m->ds = X0.d; vrw_cam_capture(&m->cam); vrw_blend_capture(&m->bl); vrw_depth_capture(&m->dl);
    m->npass = b->npass; m->first = m->n = 0; m->begun = m->ended = 0;
    split_slot *q = &b->slot[b->nslot++];
    q->pos = b->nc; q->npass = b->npass; q->fpos = 0; q->kind = SLOT_MARK; q->idx = (uint8_t)idx;
    __atomic_store_n(&b->nmark, idx + 1u, __ATOMIC_RELEASE);
    SPC.marks++;
    return b->seq << 5 | idx;   /* idx < 24: never ~0u */
}
/* CPU0 (sp_close, at the packet's close): the game's number of the frame whose marks were made last (the current one,
 * or the one shown last when the show came first) */
void vrw_split_close(uint32_t frame){ VRW_CPU0_ONLY();
    if (!ready) return;
    vset *b = &B[cur];
    if (!b->nmark || b->game_frame_known) {
        b = &B[(cur + FRAMES - 1u) % FRAMES];
        if (!b->nmark || b->game_frame_known || (__atomic_load_n(&b->sp_flags, __ATOMIC_ACQUIRE) & SPF_FINAL)) return;
    }
    b->game_frame = frame;
    __atomic_store_n(&b->game_frame_known, 1u, __ATOMIC_RELEASE);
}
/* the builder: SPS holds the marks of one frame at a time; another frame's not spliced yet: that frame is done (the
 * builder went on), wait until it is spliced (by the game thread at its show, if it was not shown yet) */
static void sps_take(uint32_t seq){
    uint32_t o = __atomic_load_n(&sps_seq, __ATOMIC_ACQUIRE);
    if (o == seq) return;
    if (o) {
        const unsigned k = set_of_seq(o);
        if (k < FRAMES && !(__atomic_load_n(&B[k].sp_flags, __ATOMIC_ACQUIRE) & SPF_DONE)) split_set_done(k);
        const uint64_t t0 = vrwb_time_us(); uint64_t warned = t0;
        while ((o = __atomic_load_n(&sps_seq, __ATOMIC_ACQUIRE)) != 0u) {
            const uint64_t t = vrwb_time_us();
            if (t - warned > 500000u) { warned = t; fprintf(stderr, "VRW SPLIT builder waits %llu ms for frame %u to be spliced\n", (unsigned long long)((t - t0) / 1000u), (unsigned)o); }
            vrwb_sleep_us(100);
        }
        SPC.waits_sps++; SPC.wait_sps_us += vrwb_time_us() - t0;
    }
    __atomic_store_n(&sps_seq, seq, __ATOMIC_RELEASE);
}
void vrw_split_begin(uint32_t frame, unsigned mark){
    if (!vrw_sp_here()) {   /* the builder's thread, known by its stack from its first call */
        uintptr_t lo = 0, hi = 0;
        if (vrw_sp_hi || !vrwb_thread_stack(&lo, &hi)) { SPC.begin_refused++; return; }   /* another thread, or no stack known */
        __atomic_store_n(&vrw_sp_hi, hi, __ATOMIC_RELEASE); __atomic_store_n(&vrw_sp_lo, lo, __ATOMIC_RELEASE);   /* either order: vrw_internal.h */
        fprintf(stderr, "VRW SPLIT builder stack=%08X..%08X\n", (unsigned)lo, (unsigned)hi);
    }
    if (SPW.on) vrw_split_end();   /* a mark left open */
    const uint32_t seq = mark >> 5; const unsigned idx = mark & 31u;
    const unsigned k = mark == ~0u ? FRAMES : set_of_seq(seq);
    if (k == FRAMES || idx >= __atomic_load_n(&B[k].nmark, __ATOMIC_ACQUIRE) || (__atomic_load_n(&B[k].sp_flags, __ATOMIC_ACQUIRE) & SPF_DONE)) { SPC.begin_refused++; return; }
    vset *const b = &B[k];
    split_mark *m = &b->mark[idx];
    if (m->begun) { SPC.begin_refused++; return; }
    if (__atomic_load_n(&b->game_frame_known, __ATOMIC_ACQUIRE) && b->game_frame != frame) SPC.frame_mismatch++;
    sps_take(seq);
    m->first = SPS.nc; m->n = 0; m->begun = 1;
    X1.d = m->ds; X1.L_gen++; X1.fog_known = 0;
    vrw_cam_use(&m->cam); vrw_blend_use(&m->bl); vrw_depth_use(&m->dl);
    SPW.k = k; SPW.idx = idx; SPW.npass = m->npass; SPW.on = 1;
    SPC.begins++;
}
/* split (P4 round 2): the frame buffer set and frame serial of the builder's open mark (vrw_im3d.c keys its builder
 * vertex sets by them); 0 = not the builder inside a mark */
int vrw_draw_split_where(unsigned *k, uint32_t *seq){
    if (!vrw_sp_here() || !SPW.on) return 0;
    *k = SPW.k; *seq = B[SPW.k].seq;
    return 1;
}
void vrw_split_end(void){
    if (!vrw_sp_here() || !SPW.on) return;
    split_mark *m = &B[SPW.k].mark[SPW.idx];
    m->n = SPS.nc - m->first; m->ended = 1;
    SPW.on = 0;
    ab3_flush(&X1);
    SPC.ends++;
}
static void split_set_done(unsigned k){
    const uint32_t was = __atomic_fetch_or(&B[k].sp_flags, SPF_DONE, __ATOMIC_ACQ_REL);
    SPC.dones++;
    if ((was & SPF_CLOSED) && !(was & SPF_DONE)) split_finish(k);   /* the show came first: the builder finishes it */
}
void vrw_split_frame_done(uint32_t frame){
    if (!vrw_sp_here()) { SPC.done_unknown++; return; }
    if (SPW.on) vrw_split_end();
    unsigned k = FRAMES;
    for (unsigned i = 0; i < FRAMES; i++)
        if (__atomic_load_n(&B[i].nmark, __ATOMIC_ACQUIRE) && __atomic_load_n(&B[i].game_frame_known, __ATOMIC_ACQUIRE) && B[i].game_frame == frame
            && !(__atomic_load_n(&B[i].sp_flags, __ATOMIC_ACQUIRE) & SPF_DONE)) k = i;
    if (k == FRAMES) {   /* no number known: the frame whose marks SPS holds */
        const uint32_t o = __atomic_load_n(&sps_seq, __ATOMIC_ACQUIRE);
        const unsigned j = o ? set_of_seq(o) : FRAMES;
        if (j < FRAMES && !(__atomic_load_n(&B[j].sp_flags, __ATOMIC_ACQUIRE) & SPF_DONE)) k = j;
    }
    if (k == FRAMES) { SPC.done_unknown++; return; }   /* a frame without marks (its packet had no pass): nothing to do */
    split_set_done(k);
    if (vrw_split_builder_hands()) vrw_split_pump(0);
}

/* frame set b's own commands with the marks' commands (SPS) and the deferred spot lights put in at their places */
static void split_splice(vset *b){
    const int have = __atomic_load_n(&sps_seq, __ATOMIC_ACQUIRE) == b->seq;   /* SPS holds this frame's marks */
    const uint32_t ns = b->nslot;
    uint32_t add[MAX_SLOTS];
    /* 1. the marks' slots after the frame's own: u3d (with ulit, bsph), bones, light sets, material effects */
    const uint32_t o3 = b->n3d, osk = b->nskin, ols = b->nlset, omf = b->nmfx;
    uint32_t n3 = 0, nsk = 0, nls = 0, nmf = 0;
    if (have) {
        n3 = SPS.n3d < MAX_3D - o3 ? SPS.n3d : MAX_3D - o3; nsk = SPS.nskin < MAX_SKIN - osk ? SPS.nskin : MAX_SKIN - osk;
        nls = SPS.nlset < MAX_LSET - ols ? SPS.nlset : MAX_LSET - ols; nmf = SPS.nmfx < MAX_MFX - omf ? SPS.nmfx : MAX_MFX - omf;
        memcpy(b->u3d[o3], SPS.u3d[0], n3 * sizeof b->u3d[0]); memcpy(b->ulit[o3], SPS.ulit[0], n3 * sizeof b->ulit[0]);
        memcpy(b->bsph[o3], SPS.bsph[0], n3 * sizeof b->bsph[0]);
        memcpy(b->bones[osk], SPS.bones[0], nsk * sizeof b->bones[0]);
        memcpy(b->lsets[ols], SPS.lsets[0], nls * sizeof b->lsets[0]);
        memcpy(b->mfx[omf], SPS.mfx[0], nmf * sizeof b->mfx[0]);
        b->n3d += n3; b->nskin += nsk; b->nlset += nls; b->nmfx += nmf;
    }
    /* 2. each mark's commands rebased in SPS (only vrw_draw_3d records there: u3d, skin, lit, mfx are its slots; a 3D
     * draw reads its mesh copy through vbuf / ibuf, no frame vertices), those whose slots did not fit dropped */
    uint32_t total = 0;
    for (uint32_t i = 0; i < ns; i++) {
        add[i] = 0;
        if (b->slot[i].kind != SLOT_MARK || !have) continue;
        split_mark *m = &b->mark[b->slot[i].idx];
        if (!m->begun) continue;
        if (!m->ended) m->n = SPS.nc - m->first;
        vrw_cmd *c = SPS.cmd + m->first;
        uint32_t w = 0;
        for (uint32_t j = 0; j < m->n; j++) {
            vrw_cmd d = c[j];
            if (d.u3d >= n3 || (d.skin && d.skin - 1u >= nsk) || (d.lit && d.lit - 1u >= nls) || (d.mfx && d.mfx - 1u >= nmf)) { SPC.dropped_cmds++; continue; }
            d.u3d += o3; if (d.skin) d.skin += osk; if (d.lit) d.lit += ols; if (d.mfx) d.mfx = (uint16_t)(d.mfx + omf);
            c[w++] = d;
        }
        if (b->nc + total + w > MAX_CMD) { SPC.dropped_cmds += w - (MAX_CMD - b->nc - total); w = MAX_CMD - b->nc - total; }
        add[i] = w; total += w;
    }
    /* 3. into the stream, from its end backwards (a command only moves up): the frame's own commands after a slot move
     * up by the marks' commands before them */
    if (total) {
        uint32_t end = b->nc, w = b->nc + total;
        for (uint32_t i = ns; i-- > 0;) {
            const uint32_t p = b->slot[i].pos, seg = end - p;
            w -= seg;
            if (seg && w != p) memmove(&b->cmd[w], &b->cmd[p], seg * sizeof b->cmd[0]);
            if (add[i]) { w -= add[i]; memcpy(&b->cmd[w], SPS.cmd + b->mark[b->slot[i].idx].first, add[i] * sizeof b->cmd[0]); }
            end = p;
        }
        b->nc += total;
        /* a pass opened after a slot (pass j, j >= the slot's npass) starts after the slot's commands */
        uint32_t acc = 0, i = 0;
        for (uint32_t j = 0; j < b->npass; j++) { while (i < ns && b->slot[i].npass <= j) acc += add[i++]; b->pass[j].first_cmd += acc; }
    }
    /* 4. the deferred spot lights, in order, each at its place: the later commands and passes wait at the arrays' tops
     * while it is made (it lights what came before it and appends its own draws and passes, as it did when asked) */
    uint32_t acc = 0, ex = 0, px = 0;
    for (uint32_t i = 0; i < ns; i++) {
        split_slot *q = &b->slot[i];
        q->fpos = q->pos + acc; acc += add[i];
        if (q->kind != SLOT_SPOT) continue;
        const split_spot *d = &b->spotdef[q->idx];
        const uint32_t P = q->fpos + ex, Pn = q->npass + px;
        if (P > b->nc || Pn > b->npass) { SPC.dropped_slots++; continue; }
        const uint32_t tail = b->nc - P, ptail = b->npass - Pn;
        vrw_pass saved[MAX_PASS];
        if (tail) memmove(&b->cmd[MAX_CMD - tail], &b->cmd[P], tail * sizeof b->cmd[0]);
        if (ptail) memcpy(saved, &b->pass[Pn], ptail * sizeof saved[0]);
        b->nc = P; b->npass = Pn; b->cmd_cut = MAX_CMD - tail + 1u; b->pass_cut = MAX_PASS - ptail + 1u;
        (void)spot_run(b, &d->s, d->vp_ok ? d->vp : NULL, d->pattern_ok ? &d->pattern : NULL, 1, 0);
        const uint32_t out = b->nc - P, pout = b->npass - Pn;
        if (tail) memmove(&b->cmd[b->nc], &b->cmd[MAX_CMD - tail], tail * sizeof b->cmd[0]);
        b->nc += tail;
        for (uint32_t j = 0; j < ptail; j++) { saved[j].first_cmd += out; b->pass[b->npass++] = saved[j]; }
        b->cmd_cut = b->pass_cut = 0;
        ex += out; px += pout;
    }
    /* 5. SPS free for the builder's next frame */
    if (have) {
        SPS.nc = SPS.n3d = SPS.nskin = SPS.nlset = SPS.nmfx = 0; SPS.lset_gen = 0;
        __atomic_store_n(&sps_seq, 0u, __ATOMIC_RELEASE);
    }
}
/* frame set k: both the show and the builder are done with it (or it had no marks): spliced, its job made, ready */
static void split_finish(unsigned k){
    vset *const b = &B[k];
    const uint64_t t0 = vrwb_time_us();
    if (b->nslot) split_splice(b);
    job_of_set(k, &b->job);
    if (!b->nslot && k == cur && !vrw_sp_here()) a1_apply(b);   /* A1 (its list is the game thread's current frame's) */
    __atomic_fetch_or(&b->sp_flags, SPF_FINAL, __ATOMIC_RELEASE);
    const uint64_t d = vrwb_time_us() - t0;
    if (b->nslot) { SPC.spliced++; split_us += d; if (d > split_us_max) split_us_max = d; }
}
/* ---- split: for vrw_frame.c's show and hand-over ---- */
int vrw_draw_split_need(void){ return ready && (B[cur].nmark || __atomic_load_n(&hand_seq, __ATOMIC_ACQUIRE) != B[cur].seq); }
void vrw_draw_split_close(const vrw_job *f){
    vset *const b = &B[cur];
    ab3_flush(&X0);   /* vrw72: this frame's vrw_draw_3d counters, before its ab_frame */
    b->job = *f;
    b->lv_open = (uint8_t)(X0.d.lv.on != 0);
    SPC.closes++;
    const uint32_t bits = SPF_QUEUED | SPF_CLOSED | (b->nmark ? 0u : SPF_DONE);
    const uint32_t was = __atomic_fetch_or(&b->sp_flags, bits, __ATOMIC_ACQ_REL);
    if ((bits | was) & SPF_DONE) split_finish(cur);   /* no marks, or the builder was done first: the game thread finishes it */
}
static int take_k(void){
    const uint32_t hs = __atomic_load_n(&hand_seq, __ATOMIC_ACQUIRE);
    for (unsigned k = 0; k < FRAMES; k++)
        if (__atomic_load_n(&B[k].seq, __ATOMIC_ACQUIRE) == hs && (__atomic_load_n(&B[k].sp_flags, __ATOMIC_ACQUIRE) & SPF_QUEUED)) return (int)k;
    return -1;
}
int vrw_draw_split_takeable(void){ const int k = take_k(); return k >= 0 && (__atomic_load_n(&B[k].sp_flags, __ATOMIC_ACQUIRE) & SPF_FINAL); }
int vrw_draw_split_take(vrw_job *job){
    const int k = take_k();
    if (k < 0 || !(__atomic_load_n(&B[k].sp_flags, __ATOMIC_ACQUIRE) & SPF_FINAL)) return 0;
    *job = B[k].job;
    return 1;
}
void vrw_draw_split_handed(void){
    const int k = take_k();
    if (k < 0) return;
    __atomic_fetch_or(&B[k].sp_flags, SPF_HANDED, __ATOMIC_ACQ_REL);
    __atomic_store_n(&hand_seq, B[k].seq + 1u, __ATOMIC_RELEASE);
}
/* vrw_texture.c (deferred raster destroys): the game thread's frame serial now; the next frame to hand over */
uint32_t vrw_draw_split_rec_seq(void){ return ready ? B[cur].seq : 0u; }
uint32_t vrw_draw_split_hand_seq(void){ return __atomic_load_n(&hand_seq, __ATOMIC_ACQUIRE); }
/* CPU0 (vrw_draw_next): set b's last frame went the split way: wait until it is handed over and its fence known (the
 * next hand-over gives it), handing over what is due meanwhile. Only when the builder is a whole frame late. */
static void split_wait_set(vset *b){
    if (!(__atomic_load_n(&b->sp_flags, __ATOMIC_ACQUIRE) & SPF_QUEUED)) return;   /* its frame went the old way: as before */
    const uint64_t t0 = vrwb_time_us(); uint64_t warned = t0; int waited = 0;
    for (;;) {
        if ((__atomic_load_n(&b->sp_flags, __ATOMIC_ACQUIRE) & SPF_HANDED) && __atomic_load_n(&b->fence, __ATOMIC_ACQUIRE)) break;
        vrw_split_unblock();   /* vrw185 (builder hands): the published frame shown, so the next can be handed */
        vrw_split_pump(!vrw_split_builder_hands());
        if ((__atomic_load_n(&b->sp_flags, __ATOMIC_ACQUIRE) & SPF_HANDED) && __atomic_load_n(&b->fence, __ATOMIC_ACQUIRE)) break;
        const uint64_t t = vrwb_time_us();
        if (t - warned > 500000u) { warned = t; fprintf(stderr, "VRW SPLIT game thread waits %llu ms for frame buffer %u (flags %X)\n", (unsigned long long)((t - t0) / 1000u), (unsigned)(b - B), (unsigned)b->sp_flags); }
        waited = 1; vrwb_sleep_us(100);
    }
    if (waited) { SPC.waits_set++; SPC.wait_set_us += vrwb_time_us() - t0; }
}
static void split_report(void){
    fprintf(stderr, "VRW SPLIT marks=%llu mark_refused=%llu begins=%llu begin_refused=%llu frame_mismatch=%llu ends=%llu dones=%llu done_unknown=%llu closes=%llu spliced=%llu splice_ms_avg=%.3f splice_ms_max=%.3f"
            " spot_deferred=%llu spot_def_refused=%llu dropped_cmds=%llu dropped_slots=%llu cpu0_waits=%llu cpu0_wait_ms=%.1f builder_waits=%llu builder_wait_ms=%.1f outside=%llu refused=%llu last_refused=%s\n",
            (unsigned long long)SPC.marks, (unsigned long long)SPC.mark_refused, (unsigned long long)SPC.begins, (unsigned long long)SPC.begin_refused,
            (unsigned long long)SPC.frame_mismatch, (unsigned long long)SPC.ends,
            (unsigned long long)SPC.dones, (unsigned long long)SPC.done_unknown, (unsigned long long)SPC.closes, (unsigned long long)SPC.spliced,
            SPC.spliced ? split_us / 1000.0 / (double)SPC.spliced : 0.0, split_us_max / 1000.0,
            (unsigned long long)SPC.spot_deferred, (unsigned long long)SPC.spot_def_refused, (unsigned long long)SPC.dropped_cmds, (unsigned long long)SPC.dropped_slots,
            (unsigned long long)SPC.waits_set, SPC.wait_set_us / 1000.0, (unsigned long long)SPC.waits_sps, SPC.wait_sps_us / 1000.0,
            (unsigned long long)SPC.outside, (unsigned long long)SPC.refused, SPC.refused_last ? SPC.refused_last : "-");
}
