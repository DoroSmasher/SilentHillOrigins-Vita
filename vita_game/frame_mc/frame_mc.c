/* frame_mc: the end of the frame as plain Vita C (see frame_mc.h). Semantic ports from REA
 * (sho-rea-decomp/seeded/functions/0x<addr>.c); host test tests/frame_mc_test.c runs every function
 * here against the generated code of the originals. */
#include <math.h>
#include <string.h>
#include <psprecomp/mem.h>
#include "frame_mc.h"
#include "frame_mc_guest.h"
#include "../msgbus/msgbus.h"
#include "../physics/g1_api.h"
#include "../native/ease.h"
void pn_matrix_multiply(uint32_t dst, uint32_t a, uint32_t b);   /* 08991D30 (physics/pn_dispatch.c) */

/* the Vita RenderWare driver's camera entries (vrw_game.c; SHO_VRW builds) */
int vrw_game_camera_begin(uint32_t cam) __attribute__((weak));
int vrw_game_camera_end(void) __attribute__((weak));
int vrw_game_camera_clear(uint32_t cam, uint32_t rgba, uint32_t mode) __attribute__((weak));
int vrw_game_show_raster(uint32_t raster, uint32_t flags) __attribute__((weak));

fmc_stats_t fmc_stats;

#define G_RW           0x08CF8634u   /* RenderWare globals: +0 current camera, +0xBC dirty frames, +0x48 + 4i device entries */
#define G_MOD_MATRIX   0x08D8AB60u   /* the matrix module's offset in the globals (+12 its tolerances) */
#define G_MOD_RES      0x08D8D470u   /* the resource arena module's offset (08994268) */
#define DEV_BEGIN      0x4Cu         /* 08980444 */
#define DEV_END        0x70u         /* 0897EAB4 */
#define DEV_SHOW       0x98u         /* 0897ECEC */
#define DEV_CLEAR      0x9Cu         /* 0897EB74 */
#define FN_CAM_BEGIN   0x089740D4u   /* every RwCamera's +0x18 (RwCameraCreate) */
#define FN_SET_ZOOM    0x08812638u   /* every camera class's vtable +0x5C */
#define G_FADES        0x089EEC60u   /* fade zones, next +0x68 (08866160) */
#define G_FADE_OUT     0x089F54F8u   /* 088E7740 */
#define G_PLAYER_STATE 0x089EFEB0u   /* +0x9C == 0x1B: the state 08813978 asks the camera query in */
#define H_CAM_QUERY    0x08D8AFB8u   /* the message 08813978 sends with data 0 (bit 0x400 of the answer) */
#define H_RENDER_SCENE 0x08D8AFA8u   /* iMsgRenderScene */
#define H_RENDER_PREP  0x08D8AFB0u   /* iMsgRenderPrepared */
#define G_RENDER_ON    0x089F0918u   /* byte (088DC4DC) */
#define G_SHOW_ONCE    0x089F0919u   /* byte: the next show with flags 2 */
#define G_READY        0x089F0994u   /* byte (088DCE7C) */
#define G_SOUND        0x08D8C030u   /* the sound listener (088DDE94) */
#define MT_LEFT        0x08CF8060u   /* 0894F9EC: words left */
#define MT_STATE       0x08D7A570u   /* 624 words */
#define MT_NEXT        0x08D7AF34u   /* the next word */

static inline uint32_t r32(uint32_t a) { return psp_read32(a); }
static inline void w32(uint32_t a, uint32_t v) { psp_write32(a, v); }
static inline uint8_t r8(uint32_t a) { return psp_read8(a); }
static inline void w8(uint32_t a, uint8_t v) { psp_write8(a, v); }
static inline float rf(uint32_t a) { return psp_read_f32(a); }
static inline void wf(uint32_t a, float v) { psp_write_f32(a, v); }

/* ==== the shared random generator ====================================================================== */
/* 0894F9EC: MT19937 with the state in guest memory. When the words run out the state is regenerated
 * (seeded first with 0x1105 and x * 69069 when it never was: words left < -1) and the first word is
 * returned, the next pointer at word 1. */
#define MT_N 624u
#define MT_M 397u
static inline uint32_t mt_mix(uint32_t a, uint32_t b, uint32_t c) {
    const uint32_t y = (a & 0x80000000u) | (b & 0x7FFFFFFFu);
    return c ^ (y >> 1) ^ (b & 1u ? 0x9908B0DFu : 0u);
}
static inline uint32_t mt_temper(uint32_t y) {
    y ^= y >> 11; y ^= (y << 7) & 0x9D2C5680u; y ^= (y << 15) & 0xEFC60000u;
    return y ^ (y >> 18);
}
uint32_t fmc_rand(void)
{
    const int32_t left = (int32_t)r32(MT_LEFT) - 1;
    w32(MT_LEFT, (uint32_t)left);
    if (left >= 0) {
        const uint32_t p = r32(MT_NEXT);
        w32(MT_NEXT, p + 4u);
        return mt_temper(r32(p));
    }
    uint32_t *mt = psp_mem_ptr(MT_STATE, 4u * MT_N);
    uint32_t s[MT_N];
    if (mt) memcpy(s, mt, sizeof s); else for (uint32_t i = 0; i < MT_N; i++) s[i] = r32(MT_STATE + 4u * i);
    if (left < -1) { s[0] = 0x1105u; for (uint32_t i = 1; i < MT_N; i++) s[i] = s[i - 1] * 69069u; }
    uint32_t k = 0;
    for (; k < MT_N - MT_M; k++) s[k] = mt_mix(s[k], s[k + 1], s[k + MT_M]);
    for (; k < MT_N - 1u; k++) s[k] = mt_mix(s[k], s[k + 1], s[k + MT_M - MT_N]);
    s[MT_N - 1u] = mt_mix(s[MT_N - 1u], s[0], s[MT_M - 1u]);
    if (mt) { memcpy(mt, s, sizeof s); psp_mem_mark_write(MT_STATE, 4u * MT_N); }
    else for (uint32_t i = 0; i < MT_N; i++) w32(MT_STATE + 4u * i, s[i]);
    w32(MT_LEFT, MT_N - 1u);
    w32(MT_NEXT, MT_STATE + 4u);
    return mt_temper(s[0]);
}

/* ==== RenderWare: frames and the camera ================================================================= */
void fmc_frame_dirty(uint32_t frame)
{
    const uint32_t root = r32(frame + 0xA0u);
    const uint8_t rflags = r8(root + 3u);
    if (!(rflags & 3u)) {   /* the root joins the dirty list (at its head) */
        const uint32_t head = r32(G_RW) + 0xBCu, first = r32(head);
        w32(root + 8u, first); w32(root + 0xCu, head);
        w32(first + 4u, root + 8u); w32(head, root + 8u);
    }
    w8(root + 3u, (uint8_t)(rflags | 3u));
    w8(frame + 3u, (uint8_t)(r8(frame + 3u) | 0xCu));
}
/* 08979E28: the children's world matrices where they (or a parent) changed (bit 4) */
static void frame_sync_children(uint32_t f, uint32_t inherited, unsigned depth)
{
    for (unsigned guard = 0; f && guard < 1024u && depth < 64u; f = r32(f + 0x9Cu), guard++) {
        const uint32_t flags = inherited | r8(f + 3u);
        if (flags & 4u) {
            pn_matrix_multiply(f + 0x50u, f + 0x10u, r32(f + 4u) + 0x50u);
            w8(f + 3u, (uint8_t)(r8(f + 3u) & 0xFBu));
        }
        frame_sync_children(r32(f + 0x98u), flags, depth + 1u);
    }
}
uint32_t fmc_frame_ltm(uint32_t frame)
{
    const uint32_t root = r32(frame + 0xA0u);
    const uint8_t flags = r8(root + 3u);
    if (flags & 1u) {   /* 08979EB8 */
        if (flags & 4u) for (uint32_t i = 0; i < 64u; i += 4u) w32(root + 0x50u + i, r32(root + 0x10u + i));
        frame_sync_children(r32(root + 0x98u), flags, 0);
        w8(root + 3u, (uint8_t)(flags & 0xFAu));
    }
    return frame + 0x50u;
}
void fmc_frame_identity(uint32_t frame)
{
    static const uint32_t one = 0x3F800000u;
    w32(frame + 0x20u, 0); w32(frame + 0x38u, one); w32(frame + 0x24u, one); w32(frame + 0x10u, one);
    w32(frame + 0x18u, 0); w32(frame + 0x14u, 0); w32(frame + 0x34u, 0); w32(frame + 0x30u, 0); w32(frame + 0x28u, 0);
    w32(frame + 0x48u, 0); w32(frame + 0x44u, 0); w32(frame + 0x40u, 0);
    w32(frame + 0x1Cu, r32(frame + 0x1Cu) | 0x20003u);
    fmc_frame_dirty(frame);
}
static uint32_t device(uint32_t slot) { return r32(r32(G_RW) + slot); }
uint32_t fmc_camera_begin(uint32_t cam)
{
    if (r32(cam + 0x18u) != FN_CAM_BEGIN) fmc_stats.vt_unexpected++;
    w32(r32(G_RW), cam);   /* the current camera */
    fmc_g_frame_sync();
    const int ok = vrw_game_camera_begin ? vrw_game_camera_begin(cam) : (int)fmc_g_device(device(DEV_BEGIN), 0, cam, 0);
    if (!ok) { fmc_stats.begin_fail++; return 0; }
    return cam;   /* 0898C168 does nothing */
}
uint32_t fmc_camera_end(uint32_t cam)
{
    const int ok = vrw_game_camera_end ? vrw_game_camera_end() : (int)fmc_g_device(device(DEV_END), 0, cam, 0);
    if (!ok) return 0;
    w32(r32(G_RW), 0);
    return cam;
}
uint32_t fmc_camera_clear(uint32_t cam, uint32_t rgba, uint32_t mode)
{
    const int ok = vrw_game_camera_clear ? vrw_game_camera_clear(cam, rgba, mode) : (int)fmc_g_device(device(DEV_CLEAR), cam, rgba, mode);
    return ok ? cam : 0u;
}

/* ==== the camera director ================================================================================ */
/* the director's active camera: its slot +8 in the array at +0xD8 */
static inline uint32_t slot_cam(uint32_t d) { return r32(d + r32(d + 8u) * 4u + 0xD8u); }
/* the head of the extra camera list +0x198 (its +0: the camera), 0 without one */
static inline uint32_t extra_head(uint32_t d) { const uint32_t l = r32(d + 0x198u); return l ? r32(l) : 0u; }
/* a camera's virtual method at vtable +slot (its this-adjust at slot - 4) */
static inline uint32_t vfn(uint32_t cam, uint32_t slot) { return r32(r32(cam + 0x3Cu) + slot); }
static inline uint32_t vself(uint32_t cam, uint32_t slot) { return cam + (uint32_t)(int32_t)(int16_t)psp_read16(r32(cam + 0x3Cu) + slot - 4u); }
static void cam_activate(uint32_t cam) { fmc_stats.cam_calls++; fmc_g_cam_method(vfn(cam, 0x44u), 0.0f, vself(cam, 0x44u), 0); }

int fmc_director_ready(uint32_t d)
{
    return (int32_t)r32(d + 0xCu) >= 1 && (int32_t)r32(d + 8u) >= 0 && r8(G_READY);
}

/* 08865FFC: one fade zone's weight. +0x60 state: 1 fading in at +0x58 per second, 2 in (to 3 when +0x54
 * is set), 3 fading out at +0x5C, 0 off; +0x64 the phase, the weight sin(phase * pi / 2) * +0x40 */
static float fade_zone(float dt, uint32_t z)
{
    const int32_t state = (int32_t)r32(z + 0x60u);
    float f = 1.0f;
    if (state == 0) return 0.0f;
    if (state == 1) {
        f = rf(z + 0x64u) + dt * rf(z + 0x58u);
        wf(z + 0x64u, f);
        if (1.0f <= f || rf(z + 0x58u) == 0.0f) { wf(z + 0x64u, 1.0f); f = 1.0f; w32(z + 0x60u, 2u); }
        f = sinf(f * 3.14159f * 0.5f);
    } else if (state == 2) {
        if (r32(z + 0x54u)) { wf(z + 0x64u, 1.0f); w32(z + 0x60u, 3u); }
    } else if (state == 3) {
        f = rf(z + 0x64u) - dt * rf(z + 0x5Cu);
        wf(z + 0x64u, f);
        if (f <= 0.0f || rf(z + 0x5Cu) == 0.0f) { wf(z + 0x64u, 0.0f); f = 0.0f; w32(z + 0x60u, 0u); }
        f = sinf(f * 3.14159f * 0.5f);
    }
    return f * rf(z + 0x40u);
}
/* 08813B64: a blend {rate, t, eased t}: t += rate * dt, eased (1 at the end) */
static void blend_step(float dt, uint32_t b)
{
    const float t = rf(b + 4u) + rf(b) * dt;
    wf(b + 4u, t);
    if (1.0f <= t) { wf(b + 4u, 1.0f); wf(b + 8u, 1.0f); }
    else wf(b + 8u, native_ease(t, 0.25f, 0.25f));   /* 0886BE24 (native/ease.c) */
}
/* 08813224 / 0882E968: the player (sUpdateData +0x14) asks for its look-around camera (+0x1785) and the
 * director's current camera allows it (+0x7D) */
static int player_look(uint32_t player)
{
    if (!r8(player + 0x1785u)) return 0;
    const uint32_t dir = r32(FMC_DIRECTOR), head = extra_head(dir);
    return r8((head ? head : slot_cam(dir)) + 0x7Du) != 0;
}
/* 08813978: one camera of the director (slot i): its activation when the director's slot is empty, the
 * zoom flag +0x189 / +0x18C, the look-around start (+0x34 once while the query answers 0x400), and its
 * update (+0x2C with the director's control block +0x158) */
static void camera_update(float dt, uint32_t d, uint32_t i, uint32_t upd)
{
    const uint32_t e = d + i * 4u;
    if (!r32(e + 0xD8u) && i == r32(d + 8u)) {
        w32(d + 8u, 0);
        const uint32_t c = r32(d + 0xD8u);
        if (!c) return;
        cam_activate(c);
    }
    if (!r8(d + 0x9Cu)) { w8(d + 0x189u, (uint8_t)(r8(d + 0x189u) & 0xDFu)); w32(d + 0x18Cu, 0); }
    else {
        w8(d + 0x189u, (uint8_t)(r8(d + 0x189u) | 0x20u));
        wf(d + 0x18Cu, rf(d + 0xA0u) == rf(d + 0xA8u) ? 1.0f - rf(d + 0x98u) : 1.0f);
    }
    const uint32_t player = r32(upd + 0x14u);
    if (player && player_look(player) && r32(r32(G_PLAYER_STATE) + 0x9Cu) == 0x1Bu) {
        uint32_t answer = 0;
        (void)sho_msg_query(H_CAM_QUERY, &answer);
        if (!(answer & 0x400u)) w32(d + 0x194u, 0);
        else if (!r32(d + 0x194u)) {
            const uint32_t c = r32(e + 0xD8u);
            fmc_stats.cam_calls++;
            fmc_g_cam_method(vfn(c, 0x34u), dt, vself(c, 0x34u), d + 0x158u);
            w32(d + 0x194u, 1u);
        }
    }
    const uint32_t c = r32(e + 0xD8u);
    fmc_stats.cam_calls++;
    fmc_g_cam_method(vfn(c, 0x2Cu), dt, vself(c, 0x2Cu), d + 0x158u);
}
/* 08813DB0: the shake's base position back into the active camera's matrix while a shake runs */
static void shake_restore(uint32_t d)
{
    const float len = rf(d + 0xBCu);
    if (!(0.0f < len && rf(d + 0xC8u) < len)) return;
    const uint32_t p = r32(slot_cam(d) + 0x38u) + 0x40u;
    w32(p, r32(d + 0xCCu)); w32(p + 4u, r32(d + 0xD0u)); w32(p + 8u, r32(d + 0xD4u));
}
/* 08813E30: the shake: +0xB8 amplitude (fading by the elapsed part when +0xC4), the base position kept
 * at +0xCC, the camera moved along its up and right axes by two draws of the shared generator */
static void shake(float dt, uint32_t d)
{
    const float len = rf(d + 0xBCu);
    if (!(0.0f < len && rf(d + 0xC8u) < len)) return;
    const uint32_t m = r32(slot_cam(d) + 0x38u), p = m + 0x40u;
    float pos[3] = { rf(p), rf(p + 4u), rf(p + 8u) };
    wf(d + 0xCCu, pos[0]); wf(d + 0xD0u, pos[1]); wf(d + 0xD4u, pos[2]);
    float k = 1.0f;
    if (r32(d + 0xC4u)) k = 1.0f - rf(d + 0xC8u) / len;
    const float amp = rf(d + 0xB8u) * k * k;
    const uint32_t ru = fmc_rand(), rr = fmc_rand();
    const float up = (float)((int32_t)(ru & 0x1FFu) - 0x100) * 0.00390625f * amp;
    const float right = (float)((int32_t)(rr & 0x1FFu) - 0x100) * 0.00390625f * amp;
    for (uint32_t a = 0; a < 3u; a++) pos[a] = pos[a] + rf(m + 0x20u + 4u * a) * up;
    for (uint32_t a = 0; a < 3u; a++) pos[a] = pos[a] + rf(m + 0x10u + 4u * a) * right;
    wf(p, pos[0]); wf(p + 4u, pos[1]); wf(p + 8u, pos[2]);
    wf(d + 0xC8u, rf(d + 0xC8u) + dt);
}
/* 08813BD0: the blend toward camera +0x30 (+0x2C on, +0x20 its blend): that camera updated as well */
static void blend(float dt, uint32_t d, uint32_t upd)
{
    if (!r8(d + 0x2Cu)) return;
    const uint32_t to = r32(d + 0x30u);
    if (rf(d + 0x24u) == 1.0f || !r32(d + to * 4u + 0xD8u)) { w8(d + 0x2Cu, 0); return; }
    camera_update(dt, d, to, upd);
    blend_step(dt, d + 0x20u);
}
/* 0881242C: a camera's field of view (degrees) +0x54 and tan(half of it) +0x50 */
static void set_fov(float deg, uint32_t cam)
{
    wf(cam + 0x50u, tanf(deg * 0.5f * 0.017453292f));
    wf(cam + 0x54u, deg);
}
/* the camera classes' vtable +0x5C (the zoom's override flag +0x40 and value +0x44): 08812638 in nine of the
 * ten classes; 088152A0 in 08CF9A38 (08814C4C, a camera made of the two at +0xD0 / +0xD4) passes it to both
 * when both are set */
#define FN_SET_ZOOM_PAIR 0x088152A0u
static void set_zoom(uint32_t cam, float v, int on, unsigned depth)
{
    const uint32_t fn = vfn(cam, 0x5Cu), self = vself(cam, 0x5Cu);
    if (fn == FN_SET_ZOOM) { w8(self + 0x40u, (uint8_t)on); wf(self + 0x44u, v); return; }
    if (fn == FN_SET_ZOOM_PAIR && depth < 8u) {
        const uint32_t a = r32(self + 0xD0u), b = r32(self + 0xD4u);
        if (a && b) { set_zoom(a, v, on, depth + 1u); set_zoom(b, v, on, depth + 1u); }
        return;
    }
    fmc_stats.vt_unexpected++;
}
/* 08813C5C: the zoom (+0x9C on, +0x90 its blend, field of view from +0xA4 to +0xA0, +0xB4 the second
 * value 0.5625x .. 1x along 1 - (1 - t)^2); the end when the blend reached 1 toward the original view */
static void zoom(float dt, uint32_t d)
{
    if (!r8(d + 0x9Cu)) return;
    const int away = rf(d + 0xA0u) != rf(d + 0xA8u);
    blend_step(dt, d + 0x90u);
    set_fov((rf(d + 0xA0u) - rf(d + 0xA4u)) * rf(d + 0x98u) + rf(d + 0xA4u), slot_cam(d));
    const float full = rf(d + 0xB4u), small = full * 0.75f * 0.75f;
    float t = 1.0f - rf(d + 0x94u);
    t = 1.0f - t * t;
    const float v = away ? (small - full) * t + full : (full - small) * t + small;
    set_zoom(slot_cam(d), v, 1, 0);
    if (rf(d + 0x98u) == 1.0f && !away) {
        w8(d + 0x9Cu, 0);
        set_zoom(slot_cam(d), 0.0f, 0, 0);
    }
}
void fmc_director_update(uint32_t d, uint32_t upd)
{
    fmc_stats.updates++;
    const float dt = r32(upd + 0x10u) ? rf(upd + 8u) : 0.0f;
    float fade = 0.0f;   /* 08866160 */
    for (uint32_t z = r32(G_FADES), guard = 0; z && guard < 4096u; z = r32(z + 0x68u), guard++) fade = fade + fade_zone(dt, z);
    wf(G_FADE_OUT, fade + 0.0f);   /* 088E7740 */
    shake_restore(d);
    camera_update(dt, d, r32(d + 8u), upd);
    shake(dt, d);
    blend(dt, d, upd);
    zoom(dt, d);
    for (uint32_t c = r32(d + 0x198u), guard = 0; c && guard < 256u; c = r32(c + 8u), guard++) camera_update(dt, d, r32(c + 4u), upd);
}

/* ==== the pose ============================================================================================ */
static void lerp3(float t, float *out, uint32_t a, uint32_t b)
{
    for (uint32_t k = 0; k < 3u; k++) { const float x = rf(a + 4u * k); out[k] = (rf(b + 4u * k) - x) * t + x; }
}
static void normalize3(float *v)   /* 0899617C */
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (0.0f < l) l = 1.0f / l;
    v[0] = v[0] * l; v[1] = v[1] * l; v[2] = v[2] * l;
}
/* 088132D4 (blending): the director's matrix between the kept one (+0x50 up, +0x60 at, +0x70 position)
 * and the active camera's by +0x28; right = up x at, then up = at x right (right and at normalised).
 * The flag and pad words are 0 (the original leaves stack words there: the flags are set to 3 right
 * after, the pads are never read). */
static void blended_matrix(uint32_t d, uint32_t out[16])
{
    const uint32_t m = r32(slot_cam(d) + 0x38u);
    const float t = rf(d + 0x28u);
    float right[3], up[3], at[3], pos[3];
    lerp3(t, pos, d + 0x70u, m + 0x40u);
    lerp3(t, at, d + 0x60u, m + 0x30u);
    normalize3(at);
    lerp3(t, up, d + 0x50u, m + 0x20u);
    right[0] = up[1] * at[2] - up[2] * at[1];
    right[1] = up[2] * at[0] - up[0] * at[2];
    right[2] = up[0] * at[1] - up[1] * at[0];
    normalize3(right);
    up[0] = at[1] * right[2] - at[2] * right[1];
    up[1] = at[2] * right[0] - at[0] * right[2];
    up[2] = at[0] * right[1] - at[1] * right[0];
    const float *rows[4] = { right, up, at, pos };
    for (int r = 0; r < 4; r++) { for (int k = 0; k < 3; k++) memcpy(&out[4 * r + k], &rows[r][k], 4); out[4 * r + 3] = 0; }
}
/* 088134B0: the field of view: the extra head's, the active camera's, or between the kept one (+0x80) and it */
static float director_fov(uint32_t d)
{
    const uint32_t head = extra_head(d);
    if (head) return rf(head + 0x50u);
    const float f = rf(slot_cam(d) + 0x50u);
    if (!r8(d + 0x2Cu)) return f;
    return (f - rf(d + 0x80u)) * rf(d + 0x28u) + rf(d + 0x80u);
}
/* 088DEBF8 + 08974588: the view window (4:3, or 16:9 with the width 4/3 wider) */
static void set_view_window(float w, int wide, uint32_t cam)
{
    float h;
    if (!wide) h = w / 1.3333334f;
    else { w = w * 1.333333f; h = w / 1.7777778f; }
    if (!(0.0f < w && 0.0f < h)) return;
    wf(cam + 0x68u, w); wf(cam + 0x6Cu, h);
    wf(cam + 0x70u, 1.0f / w); wf(cam + 0x74u, 1.0f / h);
    if (r32(cam + 4u)) fmc_frame_dirty(r32(cam + 4u));
}
/* the matrix module's tolerances (08991B54's source) */
static uint32_t matrix_tolerances(void) { return r32(G_RW) + r32(G_MOD_MATRIX) + 12u; }
/* 089A3D58: 16-aligned with normal axes and orthogonal within the tolerances */
static int matrix_aligned_orthonormal(uint32_t m)
{
    const uint32_t tol = matrix_tolerances();
    int ok = (m & 15u) == 0;
    if (rf(tol) < g1_matrix_normal_error(m)) ok = 0;
    if (rf(tol + 4u) < g1_matrix_ortho_error(m)) ok = 0;
    return ok;
}
/* 08991BDC(m, 0) RwMatrixOptimize: the flags' normal (1), orthogonal (2) and identity (0x20000) bits */
static void matrix_optimize(uint32_t m)
{
    const uint32_t tol = matrix_tolerances();
    const int normal = !(rf(tol) < g1_matrix_normal_error(m));
    const int ortho = !(rf(tol + 4u) < g1_matrix_ortho_error(m));
    const int ident = normal && ortho && !(rf(tol + 8u) < g1_matrix_identity_error(m));
    uint32_t fl = r32(m + 12u);
    fl = normal ? fl | 1u : fl & ~1u;
    fl = ortho ? fl | 2u : fl & ~2u;
    fl = ident ? fl | 0x20000u : fl & ~0x20000u;
    w32(m + 12u, fl);
}
#include "cam3p.inc"   /* the third-person free camera (right stick) */
int fmc_director_pose(uint32_t d, uint32_t upd)
{
    if (!slot_cam(d)) {
        w32(d + 8u, 0);
        if (!r32(d + 0xD8u)) return 0;
        cam_activate(r32(d + 0xD8u));
    }
    const uint32_t cam = r32(upd + 0xCu);
    if (!cam) return 0;
    fmc_stats.poses++;
    /* the camera frame := the extra head's matrix, the active camera's, or the blend (08976EFC replace) */
    const uint32_t frame = r32(cam + 4u), head = extra_head(d);
    uint32_t m[16];
    const int ours = cam3p_pose(d, upd, head, m);
    if (ours) { }   /* cam3p.inc: our orbit while no scripted camera runs */
    else if (head || !r8(d + 0x2Cu)) {
        const uint32_t src = r32((head ? head : slot_cam(d)) + 0x38u) + 0x10u;
        for (uint32_t i = 0; i < 16u; i++) m[i] = r32(src + 4u * i);
    } else blended_matrix(d, m);
    for (uint32_t i = 0; i < 16u; i++) w32(frame + 0x10u + 4u * i, m[i]);
    fmc_frame_dirty(frame);
    /* cam3p: while our orbit is shown the game's field of view is followed smoothly (a zone camera cut changed it at
     * once: the picture jumped in zoom although our position did not) */
    set_view_window(ours ? cam3p_fov(director_fov(d)) : director_fov(d), r8(d + 0x191u) != 0, r32(upd + 0xCu));
    const uint32_t fr = r32(r32(upd + 0xCu) + 4u), fm = fr + 0x10u;
    w32(fr + 0x1Cu, 3u);
    if (!matrix_aligned_orthonormal(fm)) g1_matrix_orthonormalize(fm, fm);   /* 08991D84: works on a copy */
    matrix_optimize(fm);
    return 1;
}
void fmc_director_render(uint32_t d, uint32_t upd)
{
    fmc_stats.renders++;
    fmc_camera_clear(r32(upd + 0xCu), d + 0x10u, r8(d + 0x193u) ? 7u : 6u);   /* the director's colour bytes +0x10..+0x13 */
    (void)sho_msg_send(H_RENDER_SCENE, upd);
    const uint32_t cam = r32(upd + 0xCu), frame = r32(cam + 4u);
    uint32_t keep[16];
    for (uint32_t i = 0; i < 16u; i++) keep[i] = r32(frame + 0x10u + 4u * i);
    fmc_frame_identity(frame);
    fmc_frame_dirty(frame);
    if (fmc_camera_begin(cam)) {
        (void)sho_msg_send(H_RENDER_PREP, upd);
        fmc_g_2d_layer(cam);
        fmc_camera_end(cam);
    }
    for (uint32_t i = 0; i < 16u; i++) w32(frame + 0x10u + 4u * i, keep[i]);
    fmc_frame_dirty(frame);
}

/* ==== the scene, the sound listener ======================================================================== */
void fmc_scene_render(uint32_t scene, uint32_t data)
{
    if (!r8(scene + 0x21u)) {
        fmc_stats.scene_clears++;
        const uint32_t cam = r32(data + 0xCu);
        if (fmc_camera_begin(cam)) { fmc_g_render_state_reset(); fmc_camera_end(r32(data + 0xCu)); }
    } else { fmc_stats.scene_draws++; fmc_g_scene_draw(scene, data); }
}
void fmc_scene_latch(uint32_t scene)
{
    if (!r32(scene + 0x24u)) w8(scene + 0x21u, r8(scene + 0x22u));
    else w32(scene + 0x24u, r32(scene + 0x24u) - 1u);
}
void fmc_sound_listener(uint32_t data)
{
    if (!data) return;
    fmc_stats.sound++;
    const uint32_t ltm = fmc_frame_ltm(r32(r32(data + 0xCu) + 4u)), s = r32(G_SOUND);
    for (uint32_t k = 0; k < 12u; k += 4u) {
        w32(s + k, r32(ltm + 0x30u + k));          /* 0893CB84: position */
        w32(s + 0x18u + k, r32(ltm + 0x10u + k));  /* 0893CB00: up, at, right */
        w32(s + 0x24u + k, r32(ltm + 0x20u + k));
        w32(s + 0x30u + k, r32(ltm + k));
    }
}

/* ==== the show ============================================================================================== */
/* 08994268: the resource arena's frame lists: the list at +0x20 joins the end of +0x24, then the two swap
 * (the emptied +0x20 list becomes +0x24) and +8 := 0 */
static void resources_flip(void)
{
    const uint32_t base = r32(G_RW) + r32(G_MOD_RES);
    const uint32_t a = r32(base + 0x20u), b = r32(base + 0x24u), first = r32(a);
    if (first != a) {
        const uint32_t last = r32(a + 4u);
        if (r32(b) == b) { w32(b, first); w32(first + 4u, b); }
        else { const uint32_t tail = r32(b + 4u); w32(tail, first); w32(first + 4u, tail); }
        w32(last, b); w32(b + 4u, last);
        w32(a, a); w32(a + 4u, a);
    }
    w32(base + 0x24u, a); w32(base + 0x20u, b); w32(base + 8u, 0);
}
void fmc_show(void)
{
    if (!r8(G_RENDER_ON)) return;
    const uint32_t cam = r32(FMC_CAMERA);
    if (!cam) return;
    const uint32_t dir = r32(FMC_DIRECTOR);
    uint32_t flags = dir ? r8(dir + 0x192u) != 0 : 1u;   /* 08814018 */
    if (r8(G_SHOW_ONCE)) { flags = 2; w8(G_SHOW_ONCE, 0); }
    const uint32_t raster = r32(r32(FMC_CAMERA) + 0x60u), show = device(DEV_SHOW);
    resources_flip();
    fmc_stats.shows++;
    const int ok = vrw_game_show_raster ? vrw_game_show_raster(raster, flags) : (int)fmc_g_device(show, raster, 0, flags);
    if (!ok) fmc_stats.show_fail++;
}
