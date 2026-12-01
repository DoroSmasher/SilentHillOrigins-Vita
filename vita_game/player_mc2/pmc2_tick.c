/* player_mc2 tick: 08835CE4 (per-frame messages), 088249E0 (tick part), 08826D94 (player) and the
 * state update 088379D4 with its callees, as plain C over the game's memory. See player_mc2.h.
 * The order of every step, field write and message is the game's (REA pseudocode). */
#include <math.h>
#include "player_mc2.h"
#include "pmc2_mem.h"
#include "pmc2_int.h"
#include "player_b.h"
#include "../msgbus/msgbus.h"
volatile int sho_cam3p_cutscene;   /* cam3p (frame_mc/cam3p.inc): a cutscene runs, set each player tick */

static inline uint32_t frame_of(uint32_t C){ return p2_r32(C + 0x38u); }
static inline uint32_t pos_of(uint32_t C){ return frame_of(C) + 0x40u; }    /* 0883E200 */
static inline p2_v3 at_of(uint32_t C){ return p2_rv(frame_of(C) + 0x30u); } /* 0883E290 */
static inline p2_v3 up_of(uint32_t C){ return p2_rv(frame_of(C) + 0x20u); } /* 0883E254 */
static inline float dot3(p2_v3 a, p2_v3 b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline p2_v3 v3(float x, float y, float z){ p2_v3 r = { x, y, z }; return r; }
static inline void set_entered(uint32_t C){   /* "action released" bookkeeping used after every hand-over */
    if (!p2_r8(C + 0x1785u)) { p2_w8(C + 0x177Du, 1); p2_w8(C + 0x177Cu, 1); }
    p2_w8(C + 0x1785u, 1);
}
static float sin5(void){ return sinf(0.0872664601f); }   /* 088F932C(0x3DB2B8C2), cached by the game in 08D0510C / 08D05114 */

/* ---------------------------------------------------------------- 08836B1C: control frame from the camera */
int sho_cam3p_free(void) __attribute__((weak));   /* frame_mc/cam3p.inc: 1 while the free camera is shown */
static void control_frame(uint32_t C, float dt){
    p2_v3 fwd, right;
    /* 08822DC4: camera axes, or the world's when C+0xB65 is clear */
    if (!p2_r8(C + 0xB65u)) { right = v3(1.0f, 0.0f, 0.0f); fwd = v3(0.0f, 0.0f, 1.0f); }
    else {
        right = v3(1.0f, 0.0f, 0.0f); fwd = v3(0.0f, 0.0f, 1.0f);   /* not written by the game when there is no camera frame */
        const uint32_t cf = p2_r32(p2_r32(G_UPDATE + 0xCu) + 4u);
        if (cf) {
            right = p2_rv(cf + 0x10u); fwd = p2_rv(cf + 0x30u);
            if (fwd.y < -0.7f || 0.7f < fwd.y) fwd = p2_rv(cf + 0x20u);
        }
    }
    float k = sqrtf(fwd.x * fwd.x + 0.0f + fwd.z * fwd.z); if (0.0f < k) k = 1.0f / k;
    fwd = v3(fwd.x * k, k * 0.0f, fwd.z * k);
    k = sqrtf(right.x * right.x + 0.0f + right.z * right.z); if (0.0f < k) k = 1.0f / k;
    right = v3(right.x * k, k * 0.0f, right.z * k);
    const uint32_t cam = pmc2_camera();
    if (!cam) return;
    if (sho_cam3p_free && sho_cam3p_free()) {
        /* the free camera never cuts: the basis follows it every frame (state 1 without the flip
         * freeze, which compares the zone camera's at with ours and would lock the controls) */
        p2_wv(C + 0x1800u, fwd); p2_wv(C + 0x1810u, right);
        p2_w32(C + 0x17ECu, 1);
        p2_w32(C + 0x1834u, cam);
        p2_wv(C + 0x1820u, fwd);
        return;
    }
    int flip = 0;
    p2_v3 a = at_of(cam);
    if (a.y < -0.7f || 0.7f < a.y) a = up_of(cam);
    const p2_v3 prev = p2_rv(C + 0x1820u);
    if (!p2_r32(C + 0x1834u) || cam == p2_r32(C + 0x1834u)) {
        if (dot3(a, prev) < -0.2f) { flip = 1; p2_w8(C + 0x1830u, 1); }
    } else {
        flip = dot3(a, prev) < p2_rf(C + 0x1844u);
        if (flip) p2_w8(C + 0x1830u, 0);
    }
    const int32_t state = (int32_t)p2_r32(C + 0x17ECu);
    const uint32_t cam_hold = p2_r8(C + 0x1830u) ? 0u : p2_r32(cam + 0x74u);
    if (state < 2) {
        if (state == 0) {
            p2_wv(C + 0x1800u, fwd); p2_wv(C + 0x1820u, fwd); p2_wv(C + 0x1810u, right);
            p2_w32(C + 0x1834u, cam); p2_w32(C + 0x17ECu, 1);
        } else if (state == 1) {
            if (flip) {
                p2_w32(C + 0x17F0u, cam_hold);
                p2_w32(C + 0x17F4u, p2_r32(C + 0x1848u)); p2_w32(C + 0x17F8u, p2_r32(C + 0x184Cu));
                p2_w32(C + 0x17ECu, 2);
            } else { p2_wv(C + 0x1800u, fwd); p2_wv(C + 0x1810u, right); }
        }
    } else {
        /* 08830ED4: has the stick turned away from where it was when the camera cut (or let go) */
        float s[2] = { p2_rf(C + 0x1848u), p2_rf(C + 0x184Cu) }, h[2] = { p2_rf(C + 0x17F4u), p2_rf(C + 0x17F8u) };
        int moved = 1;
        if (p2_rf(C + 0x1850u) != 0.0f) {
            for (int q = 0; q < 2; q++) {   /* 08996234: 2D normalise (a zero vector stays zero) */
                float *v = q ? h : s;
                const float l = sqrtf(v[0] * v[0] + v[1] * v[1]);
                const float inv = 0.0f < l ? 1.0f / l : l;
                v[0] *= inv; v[1] *= inv;
            }
            moved = s[0] * h[0] + s[1] * h[1] < p2_rf(C + 0x183Cu);
        }
        if (state == 2) {
            const int cut_hold = cam && !p2_r8(C + 0x1830u) && p2_r8(cam + 0x70u);
            if (moved) p2_w32(C + 0x17ECu, 0);
            else if (flip) {
                p2_w32(C + 0x17F0u, cam_hold);
                p2_w32(C + 0x17F4u, p2_r32(C + 0x1848u)); p2_w32(C + 0x17F8u, p2_r32(C + 0x184Cu));
                p2_w32(C + 0x17ECu, 2);
            } else if (cut_hold) {
                const float t = p2_rf(C + 0x17F0u) - dt;
                p2_wf(C + 0x17F0u, t);
                if (t <= 0.0f) { p2_w32(C + 0x17F0u, 0); p2_w32(C + 0x17ECu, 3); }
            }
        } else if (state == 3) {
            if (moved) p2_w32(C + 0x17ECu, 0);
            else {
                const float w = cam ? p2_rf(cam + 0x78u) : 1.0f;
                const p2_v3 old = p2_rv(C + 0x1800u);
                p2_v3 f = v3(fwd.x * w + old.x * (1.0f - w), fwd.y * w + old.y * (1.0f - w), fwd.z * w + old.z * (1.0f - w));
                if (0.0001f < dot3(f, f)) {
                    float l = sqrtf(f.x * f.x + f.y * f.y + f.z * f.z); if (0.0f < l) l = 1.0f / l;
                    f = v3(f.x * l, f.y * l, f.z * l);
                } else f = fwd;
                p2_wv(C + 0x1800u, f);
                p2_wv(C + 0x1810u, v3(f.z * 1.0f - f.y * 0.0f, f.x * 0.0f - f.z * 0.0f, f.y * 0.0f - f.x * 1.0f));
                if (0.98f < dot3(f, fwd)) p2_w32(C + 0x17ECu, 0);
            }
        }
    }
    p2_w32(C + 0x1834u, cam);
    p2_wv(C + 0x1820u, fwd);
}

/* ---------------------------------------------------------------- 08830F74: the move stick */
static void move_stick(uint32_t C){
    p2_w32(C + 0x184Cu, 0); p2_w32(C + 0x1848u, 0); p2_w32(C + 0x1850u, 0);
    if (p2_r32(C + 0x1A94u)) return;
    const uint32_t fwd = pmc2_query(C + 0x156Cu);
    const uint32_t side = pmc2_query(C + 0x1574u);
    if (fwd) p2_w32(C + 0x184Cu, fwd);          /* the game tests the answer's bits (-0.0 counts) */
    if (side) p2_w32(C + 0x1848u, side);
    float x = p2_rf(C + 0x1848u);
    if (x * x + p2_rf(C + 0x184Cu) * p2_rf(C + 0x184Cu) < 0.122499995f) { p2_w32(C + 0x1848u, 0); p2_w32(C + 0x184Cu, 0); x = 0.0f; }
    const float z = p2_rf(C + 0x184Cu);
    p2_wf(C + 0x1850u, sqrtf(x * x + z * z));
}

/* ---------------------------------------------------------------- 08830AA0 / 08833EE0: hand-overs */
static void interaction_end(uint32_t C){   /* 08830AA0: the object being used (C+0x1938) */
    const uint32_t obj = p2_r32(C + 0x1938u);
    if (!obj) return;
    if (!(sin5() <= dot3(at_of(C), p2_rv(C + 0x1940u))) || !p2_r8(C + 0x1951u)) return;
    pmc2_stat_set(3u, (float)((int32_t)pmc2_stat(3u) + 1));
    pmc2_b_interact_end(obj, C, p2_r8(C + 0x1950u));
    p2_w32(C + 0x1938u, 0);
    p2_w8(C + 0x1951u, 0);
    const uint32_t g = C + 0x2B8u;
    pmc2_graph_bool(g, C + 0x151Cu, 1); pmc2_graph_bool(g, C + 0x1514u, 0);
    pmc2_graph_bool(g, C + 0x150Cu, 0); pmc2_graph_bool(g, C + 0x1524u, 0);
    set_entered(C);
}
static void point_release(uint32_t C){     /* 08833EE0: the point of interest held (C+0x1A68) */
    const uint32_t poi = p2_r32(C + 0x1A68u);
    if (!poi) return;
    if (!(sin5() <= dot3(at_of(C), p2_rv(C + 0x1940u)))) return;
    pmc2_b_poi_release(poi, C);
    p2_w32(C + 0x1A68u, 0);
    set_entered(C);
}

/* ---------------------------------------------------------------- 088372FC: steering while in control */
static void steer(uint32_t C, float dt){
    const uint32_t g = C + 0x2B8u;
    pmc2_graph_bool(g, C + 0x1504u, 0);
    p2_w8(C + 0x17E8u, 0);
    const uint32_t flags = p2_r32(C + 0xAF4u);
    const int lock = (flags & 4u) != 0;
    const uint32_t fin = p2_r32(C + 0x1478u), tgt = p2_r32(C + 0x1474u);
    const int finisher = (flags & 0x2000u) && fin;
    const uint32_t face = finisher ? fin : (lock && tgt ? tgt : 0u);
    if (face) {   /* face the target (or the finishing-move victim), flat */
        const p2_v3 tp = p2_rv(pos_of(face + 0x30u)), mp = p2_rv(pos_of(C));
        p2_v3 d = v3(tp.x - mp.x, 0.0f, tp.z - mp.z);
        float l = sqrtf(d.x * d.x + 0.0f + d.z * d.z); if (0.0f < l) l = 1.0f / l;
        d = v3(d.x * l, d.y * l, d.z * l);
        p2_w8(C + 0x17E8u, 1);
        p2_wv(C + 0x1790u, d);
        p2_wv(C + 0xC50u, d);
        if (!finisher) pmc2_graph_bool(g, C + 0x1504u, 1);
    }
    if (0.0f < p2_rf(C + 0x1850u)) {
        const p2_v3 f = p2_rv(C + 0x1800u), r = p2_rv(C + 0x1810u);   /* vtable +0x2C4 = 08830E44 */
        const float z = p2_rf(C + 0x184Cu), x = p2_rf(C + 0x1848u);
        p2_wf(C + 0x17D0u, -x); p2_wf(C + 0x17D8u, -z); p2_w32(C + 0x17D4u, 0);
        p2_v3 m = v3(f.x * z + r.x * x, f.y * z + r.y * x, f.z * z + r.z * x);
        float l = sqrtf(m.x * m.x + m.y * m.y + m.z * m.z); if (0.0f < l) l = 1.0f / l;
        m = v3(m.x * l, m.y * l, m.z * l);
        p2_wv(C + 0x17B0u, m);
        if (!p2_r8(C + 0x17E8u)) p2_wv(C + 0x1790u, m);
    }
    p2_w32(C + 0x1954u, 0); p2_w32(C + 0x1958u, 0);
    const p2_v3 move = p2_rv(C + 0x17B0u);
    if (!lock || p2_rf(C + 0x1850u) <= 0.1f) {
        pmc2_graph_float(g, C + 0x153Cu, 0.0f); pmc2_graph_float(g, C + 0x1544u, 0.0f);
    } else {
        float ahead = 1.0f, side = 0.0f;
        if (tgt) { const uint32_t fr = frame_of(C); ahead = dot3(move, p2_rv(fr + 0x30u)); side = dot3(move, p2_rv(fr + 0x10u)); }
        if (fabsf(side) < fabsf(ahead)) {
            const float s = 0.0f < ahead ? 1.0f : -1.0f;
            pmc2_graph_float(g, C + 0x153Cu, s); pmc2_graph_float(g, C + 0x1544u, 0.0f);
            p2_wf(C + 0x1954u, s); p2_w32(C + 0x1958u, 0);
        } else {
            const float s = 0.0f < side ? -1.0f : 1.0f;
            pmc2_graph_float(g, C + 0x153Cu, 0.0f); pmc2_graph_float(g, C + 0x1544u, s);
            p2_wf(C + 0x1958u, s); p2_w32(C + 0x1954u, 0);
        }
    }
    float fwdness = dot3(move, at_of(C)) * p2_rf(C + 0x1850u);
    const float held = 0.1f < fwdness ? p2_rf(C + 0x1860u) + dt : 0.0f;
    p2_wf(C + 0x1860u, held);
    if (p2_rf(C + 0x1864u) < held) fwdness = 0.0f;
    pmc2_graph_float(g, C + 0x1554u, fwdness);
    if (flags & 0x100u) {
        pmc2_graph_float(g, C + 0x153Cu, dot3(move, at_of(C)) * p2_rf(C + 0x1850u));
        p2_copy3(C + 0x1790u, C + 0x17A0u);
        const p2_v3 h = p2_rv(C + 0x1790u);
        p2_wv(C + 0x17B0u, 0.0f < dot3(h, move) ? h : v3(-h.x, -h.y, -h.z));
    }
}

/* ---------------------------------------------------------------- 08839BAC / 08839C9C / 08839BF8: gun aim */
static void gun_holster_world(uint32_t C){   /* 08839BAC: the gun model leaves the world */
    const uint32_t atomic = p2_r32(C + 0x19A8u);
    const uint32_t world = p2_r32(atomic + p2_r32(G_ATOMIC_WORLD));
    if (!world) return;
    pmc2_b_world_remove_atomic(world, atomic);   /* 088823F0 -> 08964BB4 */
    pmc2_object_detach(atomic);                  /* 0897C2F0(atomic, 0) */
}
static const char *const aim_clips[4][3] = {
    { "PC_TG_Pistol_CombatStance_L_SUB.anm", "PC_TG_Pistol_CombatStance_Up_SUB.anm", "PC_TG_Pistol_CombatStance_D_SUB.anm" },
    { "PC_TG_Pistol_ShootLevel_SUB.anm", "PC_TG_Pistol_ShootUp_SUB.anm", "PC_TG_Pistol_ShootDown_SUB.anm" },
    { "PC_TG_ShotGun_StanceLevel_SUB.anm", "PC_TG_ShotGun_StanceUp_SUB.anm", "PC_TG_ShotGun_StanceDown_SUB.anm" },
    { "PC_TG_ShotGun_ShotLevel_SUB.anm", "PC_TG_ShotGun_ShotUp_SUB.anm", "PC_TG_ShotGun_ShootDown_SUB.anm" } };
static int gun_aim(uint32_t C){              /* 08839C9C: the up / down clip and blend for the aim height */
    int32_t up = -1, down = -1;
    const int32_t cur = (int32_t)p2_r32(C + 0x178u);
    for (int k = 0; k < 4; k++)
        if (cur == pmc2_clip_index(C, aim_clips[k][0])) { up = pmc2_clip_index(C, aim_clips[k][1]); down = pmc2_clip_index(C, aim_clips[k][2]); break; }
    if (up == -1 || down == -1) return 0;
    p2_v3 eye = p2_rv(pos_of(C)); eye.y += 1.4f;
    p2_v3 aim;
    const uint32_t tgt = p2_r32(C + 0x1474u);
    if (!tgt) { const p2_v3 a = at_of(C); aim = v3(eye.x + a.x, eye.y + a.y, eye.z + a.z); }
    else {   /* 0888ED54: the target's sight point */
        const uint32_t M = p2_r32(tgt);
        aim = v3(p2_rf(tgt + 0x10u) + p2_rf(M + 0x30u), p2_rf(tgt + 0x14u) + p2_rf(M + 0x34u), p2_rf(tgt + 0x18u) + p2_rf(M + 0x38u));
        const float slide = p2_rf(tgt + 0x28u);
        if (0.0f < slide && p2_r32(G_UPDATE + 0x14u)) {
            const p2_v3 pp = p2_rv(pos_of(p2_r32(G_UPDATE + 0x14u))), ax = p2_rv(M);
            float t = (pp.x - aim.x) * ax.x + (pp.y - aim.y) * ax.y + (pp.z - aim.z) * ax.z;
            if (slide < t) t = slide; else if (t < -slide) t = -slide;
            aim = v3(aim.x + ax.x * t, aim.y + ax.y * t, aim.z + ax.z * t);
        }
    }
    if (aim.y < eye.y) up = down;
    p2_w32(C + 0x19A4u, (uint32_t)up);
    const float dx = aim.x - eye.x, dz = aim.z - eye.z, dy = aim.y - eye.y;
    float hf = sqrtf(dx * dx + 0.0f + dz * dz); if (0.0f < hf) hf = 1.0f / hf;
    float full = sqrtf(dx * dx + dy * dy + dz * dz); if (0.0f < full) full = 1.0f / full;
    /* the game's acosf (088F9710): |x| > 1 is a domain error answered with 0, not NaN. Aiming level, the rounded
     * product is a hair above 1: NaN here went into the aim blend weight (+0x19A0) and every bone of the upper body
     * (vrw188j/k: Travis vanished for frames, no shot animation, with PLAYER NATIVE on only) */
    const float c = dx * hf * dx * full + hf * 0.0f * dy * full + dz * hf * dz * full;
    float deg = (c > 1.0f || c < -1.0f) ? 0.0f : acosf(c) * 180.0f / 3.141592f;
    if (50.0f < deg) deg = 50.0f;
    p2_wf(C + 0x19A0u, deg / 50.0f);
    return 1;
}
static void gun_aim_blend(uint32_t C){       /* 08839BF8 */
    pmc2_stats.aim_blends++;
    const uint32_t a = p2_r32(C + 0x1998u), b = p2_r32(C + 0x199Cu), upper = p2_r32(p2_r32(C + 0xE4u) + 0x20u);
    pmc2_b_clip_start(a, pmc2_clip_anim(C, (int32_t)p2_r32(C + 0x178u)));
    pmc2_b_clip_start(b, pmc2_clip_anim(C, (int32_t)p2_r32(C + 0x19A4u)));
    pmc2_interp_copy(a, upper);
    pmc2_b_seek(b, pmc2_upper_time(C));
    pmc2_b_blend(p2_rf(C + 0x19A0u), upper, a, b);
    if (p2_r8(C + 0x255u)) pmc2_b_pose(p2_r32(C + 0xE4u));   /* 08806100 */
}

/* ---------------------------------------------------------------- 0880C1D4: the grab struggle (*08D8ACD8) */
static int struggle_mash(uint32_t S, float dt){   /* 0880BED0 */
    const float left = p2_rf(S + 0x20u) - p2_rf(S + 0x24u) * dt;
    const float mid = p2_rf(S + 0x30u);
    p2_wf(S + 0x20u, left);
    float speed = 1.0f;
    if (left < mid) { speed = 1.0f - ((left - p2_rf(S + 0x34u)) / (mid - p2_rf(S + 0x34u))) * 0.5f; p2_wf(S + 0x18u, speed); }
    else if (mid < left) { speed = ((left - mid) / (p2_rf(S + 0x38u) - mid)) * 0.5f + 1.0f; p2_wf(S + 0x18u, speed); }
    else p2_wf(S + 0x18u, 1.0f);
    const uint32_t a = p2_r32(S + 0x10u), b = p2_r32(S + 0x14u);
    p2_wf(a + 0x190u, speed);
    p2_w32(b + 0x190u, p2_r32(S + 0x18u));
    pmc2_b_seek(p2_r32(b + 0x168u), pmc2_layer_time(a));   /* 08805E40(08805E34(a), b) */
    if (p2_rf(S + 0x20u) < p2_rf(S + 0x38u)) {
        if (!(p2_rf(S + 0x20u) <= p2_rf(S + 0x34u))) return 0;
        pmc2_char_grab_side(a, 0); pmc2_char_grab_side(b, 0);   /* vtable +0x284 */
        const uint32_t m = p2_r32(G_GAME);                      /* 088B68B4(map, 0) */
        p2_w8(m + 0x148u, 0); p2_w32(m + 0x144u, 0);
        return 1;
    }
    pmc2_char_grab_side(a, 1); pmc2_char_grab_side(b, 1);       /* vtable +0x27C */
    const uint32_t m = p2_r32(G_GAME);                          /* 088B68B4(map, 1) */
    p2_w8(m + 0x148u, 1); p2_wf(m + 0x144u, 1.0f);
    return 1;
}
static int struggle_timed(uint32_t S, float dt){  /* 0880C074 */
    p2_wf(S + 0x1Cu, p2_rf(S + 0x1Cu) + dt);
    const uint32_t m = p2_r32(G_GAME);
    if (p2_r32(S + 8u) == 0) {
        if (!p2_r8(S + 0xCu)) {
            if (p2_r8(S + 0xDu)) {
                pmc2_char_grab_side(p2_r32(S + 0x14u), 1); pmc2_char_grab_side(p2_r32(S + 0x10u), 1);
                pmc2_b_actionmap(0x088B5214u, m, 0);
            }
            if (p2_r8(S + 0xEu)) {
                pmc2_char_grab_side(p2_r32(S + 0x14u), 0); pmc2_char_grab_side(p2_r32(S + 0x10u), 0);
                p2_wf(m + 0x144u, 1.2f);                        /* 088B68E8 */
            }
            p2_w8(S + 0xDu, 0); p2_w8(S + 0xEu, 0);
            return 1;
        }
        if (p2_rf(S) < p2_rf(S + 0x1Cu)) { p2_w32(S + 8u, 3u); p2_w8(S + 0xCu, 0); p2_wf(m + 0x144u, 1.2f); }
    } else {
        const uint32_t n = p2_r32(S + 8u) - 1u;   /* the game keeps a count in this word */
        p2_w32(S + 8u, n);
        if (n == 0 && !p2_r8(S + 0xDu) && !p2_r8(S + 0xEu)) { p2_w8(S + 0xEu, 1); p2_w8(S + 0xCu, 0); }
    }
    return 0;
}
static void struggle(uint32_t S, float dt){
    if (!p2_r32(S + 0x14u)) return;
    int done = 0;
    const uint32_t mode = p2_r32(S + 0x3Cu);
    if (mode == 1u && p2_r32(S + 0x10u)) done = struggle_mash(S, dt);
    else if (mode == 2u) done = struggle_timed(S, dt);
    if (done) { pmc2_stats.struggle++; p2_w32(S + 0x3Cu, 0); }
}
static void struggle_press(uint32_t S, uint32_t button){   /* 0880C410 */
    if (p2_r32(S + 8u) == 0) {
        if (p2_r8(S + 0xCu) && !p2_r8(S + 0xEu) && !p2_r8(S + 0xDu)) {
            p2_w8(S + 0xCu, 0);
            if (button == p2_r32(S + 4u)) p2_w8(S + 0xDu, 1); else p2_w8(S + 0xEu, 1);
        }
    } else {
        p2_w32(S + 8u, 0); p2_w8(S + 0xCu, 0);
        const int right = button == p2_r32(S + 4u);
        p2_w8(S + 0xDu, right ? 1 : 0); p2_w8(S + 0xEu, right ? 0 : 1);
    }
}

/* ---------------------------------------------------------------- 08834200 / 08833FC4: weapon switch */
static uint32_t weapon_switch_ask(uint32_t C){   /* 08833FC4 */
    if (p2_r32(G_SWITCH_LOCK) == 1u) return 0;
    if (!(pmc2_state_is(C, "Idle_AllReleased") || pmc2_state_is(C, "Fatigued_AllReleased") ||
          pmc2_state_is(C, "Pained_AllReleased") || pmc2_state_is(C, "WeaponSwitch35"))) return 0;
    const uint32_t inv = p2_r32(G_INV);
    uint32_t r = 0, msg = 0;
    if (p2_r8(C + 0x1A9Du)) { r = pmc2_b_inv_call(0x08896A18u, inv); msg = G_MSG_NEXT_WEAPON; }
    else if (p2_r8(C + 0x1A9Eu)) { r = pmc2_b_inv_call(0x08896B38u, inv); msg = G_MSG_PREV_WEAPON; }
    else if (p2_r8(C + 0x1A9Fu)) { r = pmc2_b_inv_call(0x08896C98u, inv); msg = G_MSG_SWAP_WEAPON; }
    if (msg) pmc2_b_send_ref(msg, r);   /* the game passes &result (a stack word): listeners read it */
    return r & 0xFFu;
}
static void weapon_switch(uint32_t C, float dt){   /* 08834200 */
    const int32_t st = (int32_t)p2_r32(C + 0x1A94u);
    const uint32_t inv = p2_r32(G_INV);
    if (st < 1) {
        if (st >= 0 && weapon_switch_ask(C)) { p2_wf(C + 0x1A98u, 0.35f); p2_w32(C + 0x1A94u, 1); }
    } else if (st < 2) {
        if (weapon_switch_ask(C)) { p2_wf(C + 0x1A98u, 0.35f); return; }
        const float t = p2_rf(C + 0x1A98u) - dt;
        p2_wf(C + 0x1A98u, t);
        if (!(t <= 0.0f)) return;
        p2_w32(C + 0x1A98u, 0);
        if (!p2_r8(inv + 0xC4u) || p2_r32(inv + 0x54u) == pmc2_inv_pending(inv)) {
            p2_w32(inv + 0xC0u, 0); p2_w8(inv + 0xC4u, 0);   /* 08897318 */
            p2_w32(C + 0x1A94u, 0);
        } else {
            pmc2_graph_bool(C + 0x2B8u, C + 0x1AA0u, 1);
            p2_w8(C + 0x1A9Cu, 0); p2_w32(C + 0x1A94u, 2);
        }
    } else if (st < 3 && p2_r8(C + 0x1A9Cu)) {
        pmc2_b_inv_call(0x08897324u, inv);
        pmc2_graph_bool(C + 0x2B8u, C + 0x1AA0u, 0);
        p2_w8(C + 0x1A9Cu, 0); p2_w32(C + 0x1A94u, 0);
    }
}

/* ---------------------------------------------------------------- 08833738: stamina */
static void stamina_drain(uint32_t C, float amount){   /* 088336AC */
    if (0.0f < p2_rf(C + 0x19B4u) && p2_r32(C + 0x1A6Cu) != 10u) {
        const float v = p2_rf(C + 0x19B4u) - amount;
        p2_wf(C + 0x19B4u, v);
        if (v <= 0.0f) { p2_w32(C + 0x19B4u, 0); p2_w32(C + 0x19C4u, p2_r32(C + 0x19C8u)); }
    }
}
static void stamina(uint32_t C, float dt){
    float rate3[3];
    if (!(p2_r32(C + 0xAF4u) & 0x80000u)) pmc2_graph_state_tuning(C + 0x2B8u, p2_r32(C + 0x2B8u + 0x80Cu), rate3);   /* 088A50FC */
    else pmc2_graph_state_tuning(C + 0x2B8u, p2_r32(C + 0x1968u), rate3);                                             /* +0x114 08831ACC, 088A5178 */
    float rate = p2_rf(C + 0x1AA8u);
    int tired = 0;
    if (p2_rf(C + 0x1AB8u) < rate3[2]) { rate = p2_rf(C + 0x1AB0u); tired = 1; }
    else if (p2_rf(C + 0x1AB4u) < rate3[2]) rate = p2_rf(C + 0x1AACu);
    if (p2_r32(C + 0xAF4u) & 0x40u) rate = p2_rf(C + 0x1AB0u);                     /* +0x1FC 0882D938 */
    if (0.0f < p2_rf(C + 0x19C4u)) {
        const float v = p2_rf(C + 0x19C4u) - dt * rate;
        p2_wf(C + 0x19C4u, v);
        if (v <= 0.0f) { p2_w32(C + 0x19C4u, 0); p2_w32(C + 0x19B4u, p2_r32(C + 0x19B8u)); }
    }
    if (0.0f < p2_rf(C + 0x19ACu)) p2_wf(C + 0x19ACu, p2_rf(C + 0x19ACu) - dt);
    p2_wf(G_RECOVER, 1.0f);
    if (!(p2_rf(C + 0x19ACu) <= 0.0f) || p2_r32(C + 0x1A6Cu) == 10u) return;
    if (0.0f < p2_rf(C + 0x19C4u)) { p2_w32(G_RECOVER, p2_r32(C + 0x19D0u)); return; }
    if (tired) stamina_drain(C, dt * p2_rf(C + 0x19BCu));
    else if (0.0f < p2_rf(C + 0x19B4u)) {                                           /* 0883370C */
        const float v = p2_rf(C + 0x19B4u) + dt * p2_rf(C + 0x19C0u);
        p2_wf(C + 0x19B4u, p2_rf(C + 0x19B8u) < v ? p2_rf(C + 0x19B8u) : v);
    }
    if (p2_r32(G_DIFF_ON) && p2_r32(G_DIFF_A) && p2_r32(G_DIFF_B))
        stamina_drain(C, p2_rf(G_DIFF_RATE) * p2_rf(C + 0x19D4u) * dt);
    const int busy = pmc2_vt_busy(C);                                               /* +0x22C */
    if (busy && !p2_r8(C + 0x19B0u)) {
        const uint32_t w = p2_r32(C + 0x1400u);                                     /* 08831ADC: not a gun */
        if (!(w == 1u || w == 2u || w == 3u || w == 9u)) stamina_drain(C, p2_rf(C + 0x19D8u) * pmc2_vt_recover_rate(C));
    }
    p2_w8(C + 0x19B0u, (uint8_t)busy);
}

/* ---------------------------------------------------------------- 088379D4: the alive state update */
static int edge_up(uint32_t C, uint32_t prev, uint8_t now){ return now && !p2_r8(C + prev); }
void pmc2_state_update(uint32_t C, float dt){
    pmc2_stats.updates++;
    const uint32_t g = C + 0x2B8u;
    /* distance walked (statistic 6) */
    const p2_v3 last = p2_rv(C + 0x1430u);
    if (last.x * last.x + last.y * last.y + last.z * last.z != 0.0f) {
        const p2_v3 p = p2_rv(pos_of(C));
        const float dx = p.x - last.x, dz = p.z - last.z;
        float d = sqrtf(dx * dx + 0.0f * 0.0f + dz * dz);
        p2_wf(C + 0x1440u, d);
        if (d < 0.01f) { p2_w32(C + 0x1440u, 0); d = 0.0f; }
        pmc2_stat_set(6u, pmc2_stat(6u) + p2_rf(C + 0x1440u));
    }
    p2_copy3(C + 0x1430u, pos_of(C));
    pmc2_b_body_glow(C);                                     /* 0899C0C0 / 0899D0D4 */
    /* in control: C+0x1785, unless the camera takes it (08813224) or the flags say so */
    uint8_t active = p2_r8(C + 0x1785u);
    if (!p2_r8(pmc2_camera() + 0x7Du)) { p2_w8(C + 0x177Du, 1); active = 0; p2_w8(C + 0x177Cu, 1); }
    const uint32_t flags = p2_r32(C + 0xAF4u);
    if (flags & 0x400000u) active = 0;
    /* the weapon model shown while the 0x100 flag is clear */
    if (!p2_r8(C + 0x1ABCu) && (flags & 0x100u)) pmc2_weapon_visible(C + 0x1600u, 0);
    else if (p2_r8(C + 0x1ABCu) && !(flags & 0x100u)) pmc2_weapon_visible(C + 0x1600u, 1);
    p2_w8(C + 0x1ABCu, (flags & 0x100u) != 0);
    /* guns: aim up / down */
    const uint32_t wk = p2_r32(C + 0x1610u);
    if (wk == 1u || wk == 2u || wk == 3u || wk == 9u) {
        gun_holster_world(C);
        if (gun_aim(C)) gun_aim_blend(C);
    }
    /* low-health loop sound and the second loop (C+0xECC) */
    const uint32_t em = C + 0x2B0u;
    const float health = p2_rf(C + 0xB6Cu) / p2_rf(C + 0xB68u);
    const int low = 0.0f < health && health <= p2_rf(C + 0x1414u);
    if (low && p2_r32(C + 0x141Cu)) pmc2_snd_follow(em, p2_r32(C + 0x1418u), pos_of(C));
    else if (low) { p2_w32(C + 0x141Cu, 1); pmc2_snd_play(em, p2_r32(C + 0x1418u), pos_of(C)); }
    else if (p2_r32(C + 0x141Cu)) { p2_w32(C + 0x141Cu, 0); pmc2_snd_stop(em, p2_r32(C + 0x1418u)); }
    const uint8_t loop2 = p2_r8(C + 0xECCu), playing2 = p2_r8(C + 0x1424u);
    if (loop2 && !playing2) { pmc2_snd_play(em, p2_r32(C + 0x1420u), pos_of(C)); p2_w8(C + 0x1424u, 1); }
    else if (loop2 && playing2) pmc2_snd_follow(em, p2_r32(C + 0x1420u), pos_of(C));
    else if (!loop2 && playing2) { pmc2_snd_stop(em, p2_r32(C + 0x1420u)); p2_w8(C + 0x1424u, 0); }
    /* screen noise: radio closeness (0882EF70) + camera shakes (0886E804) + C+0x1A84 -> 0882EFB4 */
    float radio = 0.0f;
    if (p2_r8(C + 0x1465u) && p2_rf(C + 0x1468u) != 3.4028235e+38f)
        radio = (p2_rf(C + 0x1468u) - p2_rf(C + 0x144Cu)) / -p2_rf(C + 0x144Cu);
    float level = radio * 1.1f; if (level < 0.0f) level = 0.0f;
    float shakes = 0.0f;
    for (uint32_t s = p2_r32(G_SHAKES); s; s = p2_r32(s + 0x50u)) shakes += p2_rf(s + 0x6Cu);
    if (1.0f < shakes) shakes = 1.0f;
    level = level + shakes + p2_rf(C + 0x1A84u);
    if (1.0f < level) level = 1.0f;
    {   /* 0882EFB4 */
        float I = level;
        if (I <= 0.0f) {
            p2_w32(C + 0x189Cu, 0); I = 0.0f; p2_w32(C + 0x1898u, 0); p2_w32(C + 0x1894u, 0);
            p2_w32(C + 0x18A8u, 0); p2_w32(C + 0x18A4u, 0); p2_w32(C + 0x18A0u, 0);
        }
        const float a = dt * I * p2_rf(C + 0x18B0u), b = dt * I * p2_rf(C + 0x18B4u);
        p2_wf(G_NOISE_LVL, I);
        p2_wf(C + 0x1894u, p2_rf(C + 0x1894u) + a); p2_wf(C + 0x1898u, p2_rf(C + 0x1898u) + a * 3.0f);
        p2_wf(C + 0x18A0u, p2_rf(C + 0x18A0u) + b); p2_wf(C + 0x189Cu, p2_rf(C + 0x189Cu) + a * 7.0f);
        p2_wf(C + 0x18A4u, p2_rf(C + 0x18A4u) + b * 3.0f); p2_wf(C + 0x18A8u, p2_rf(C + 0x18A8u) + b * 7.0f);
        float x = 1.0f * cosf(p2_rf(C + 0x1898u)) * cosf(p2_rf(C + 0x189Cu)) * cosf(p2_rf(C + 0x1894u));
        float y = 1.0f * cosf(p2_rf(C + 0x18A4u)) * cosf(p2_rf(C + 0x18A8u)) * cosf(p2_rf(C + 0x18A0u));
        if (x < 0.0f) x = -x;
        if (y < 0.0f) y = -y;
        int32_t dark = (int32_t)(p2_rf(C + 0x18BCu) * powf(y * I, p2_rf(C + 0x18B8u)));
        if (dark < 0) dark = 0;
        if (dark >= 0x100) dark = 0xFF;
        const float mix = p2_rf(C + 0x18ACu);
        int32_t alpha = (int32_t)(p2_rf(C + 0x18C0u) * (I * (1.0f - mix) + x * I * mix) + p2_rf(C + 0x18C4u));
        if (0xFF < alpha) alpha = 0xFF;
        const uint32_t grey = (uint32_t)(0xFF - dark) & 0xFFu;
        pmc2_noise_colour(0xFFu | grey << 8 | grey << 16 | ((uint32_t)alpha & 0xFFu) << 24);   /* 088E7FE8 */
    }
    /* the 18 pad-action questions (C+0x156C + 8 i) */
    uint8_t in[0x12] = { 0 };
    if (active) {
        if (!p2_r32(C + 0x1A94u)) {
            for (uint32_t i = 0; i < 0x12u; i++) { const uint32_t v = pmc2_query(C + 0x156Cu + 8u * i); if (v) in[i] = !(p2_float(v) <= -0.9f); }
        } else {
            static const uint8_t during_switch[3] = { 8u, 0xBu, 0xCu };
            for (int k = 0; k < 3; k++) { const uint32_t i = during_switch[k]; const uint32_t v = pmc2_query(C + 0x156Cu + 8u * i); if (v) in[i] = !(p2_float(v) <= -0.9f); }
        }
    }
    for (uint32_t i = 0xDu; i < 0x12u; i++) { const uint32_t v = pmc2_query(C + 0x156Cu + 8u * i); if (v) in[i] = !(p2_float(v) <= -0.9f); }
    if (p2_r8(G_INVERT)) in[3] = in[3] == 0;
    /* 088308A8: free to act (no object in hand, no held point, no lock, no facing override, no finisher) */
    #define FREE_TO_ACT(C) (!p2_r32((C) + 0x1938u) && !p2_r8((C) + 0x1952u) && !p2_r32((C) + 0x1A68u) && \
                            !(p2_r32((C) + 0xAF4u) & 4u) && !p2_r8((C) + 0x17E8u) && !p2_r32((C) + 0x1478u))
    if (active && FREE_TO_ACT(C) && p2_r8(C + 0x177Cu) && !in[5]) p2_w8(C + 0x177Cu, 0);
    if (!FREE_TO_ACT(C)) { in[5] = 0; in[6] = 0; }
    if (!p2_r8(C + 0x1784u)) in[0xD] = 0;
    p2_w8(C + 0x1A9Fu, 0); p2_w8(C + 0x1A9Eu, 0); p2_w8(C + 0x1A9Du, 0);
    if (edge_up(C, 0x177Au, in[0xB])) p2_w8(C + 0x1A9Du, 1);
    if (edge_up(C, 0x177Bu, in[0xC])) p2_w8(C + 0x1A9Eu, 1);
    if (edge_up(C, 0x1777u, in[8])) p2_w8(C + 0x1A9Fu, 1);
    p2_w8(C + 0x177Au, in[0xB]); p2_w8(C + 0x177Bu, in[0xC]); p2_w8(C + 0x1777u, in[8]);
    if (edge_up(C, 0x1776u, in[7])) p2_w8(C + 0x177Eu, 1);
    pmc2_graph_bool(g, C + 0x147Cu, in[2]);
    pmc2_graph_bool(g, C + 0x1484u, in[3]);
    pmc2_graph_bool(g, C + 0x1494u, in[5] || in[6]);
    pmc2_graph_bool(g, C + 0x149Cu, in[0xD]);
    pmc2_graph_bool(g, C + 0x14A4u, in[7]);
    pmc2_graph_bool(g, C + 0x14ACu, in[9]);
    pmc2_graph_bool(g, C + 0x14B4u, in[10]);
    pmc2_graph_int(g, C + 0x14FCu, p2_r32(C + 0x1400u));
    /* released edges; 0x1771 holds [2] then [3] (the game reuses the byte) */
    pmc2_graph_bool(g, C + 0x14BCu, !in[2] && p2_r8(C + 0x1771u) == 1u);
    p2_w8(C + 0x1771u, in[2]);
    pmc2_graph_bool(g, C + 0x14C4u, !in[3] && p2_r8(C + 0x1771u) == 1u);
    p2_w8(C + 0x1771u, in[3]);
    pmc2_graph_bool(g, C + 0x14D4u, (!in[6] && p2_r8(C + 0x1774u)) || (!in[5] && p2_r8(C + 0x1773u)));
    const uint8_t use_b = !p2_r8(C + 0x1774u) && in[6];
    const int use_a = !p2_r8(C + 0x1773u) && in[5] && !p2_r8(C + 0x177Cu);
    p2_w8(C + 0x1774u, in[6]); p2_w8(C + 0x1773u, in[5]);
    const int pressed_d = in[0xD] && !p2_r8(C + 0x1775u);
    pmc2_graph_bool(g, C + 0x14DCu, !in[0xD] && p2_r8(C + 0x1775u) == 1u);
    p2_w8(C + 0x1775u, in[0xD]);
    pmc2_graph_bool(g, C + 0x14E4u, !in[7] && p2_r8(C + 0x1776u) == 1u);
    p2_w8(C + 0x1776u, in[7]);
    pmc2_graph_bool(g, C + 0x14ECu, !in[9] && p2_r8(C + 0x1778u) == 1u);
    p2_w8(C + 0x1778u, in[9]);
    pmc2_graph_bool(g, C + 0x14F4u, !in[10] && p2_r8(C + 0x1779u) == 1u);
    p2_w8(C + 0x1779u, in[10]);
    /* reloadable gun: magazine not empty, reserve ammo */
    const uint32_t inv = p2_r32(G_INV), item = p2_r32(inv + 0x54u);
    int loaded = 0, reserve = 0;
    if (item && p2_r32(item + 0x50u) == 3u) { loaded = 0 < (int32_t)p2_r32(item + 0x64u); reserve = pmc2_inv_has_ammo(inv, item); }
    pmc2_graph_bool(g, C + 0x155Cu, loaded);
    pmc2_graph_bool(g, C + 0x1564u, reserve);
    /* the grab struggle */
    for (uint32_t i = 0xEu; i < 0x12u; i++) if (in[i]) struggle_press(G_STRUGGLE, i - 0xEu);
    if (pressed_d) {   /* 0880C2A4 */
        p2_wf(G_STRUGGLE + 0x20u, p2_rf(G_STRUGGLE + 0x20u) + p2_rf(G_STRUGGLE + 0x28u) * p2_rf(G_STRUGGLE + 0x2Cu));
        p2_w8(p2_r32(G_GAME) + 0x140u, 1);
    }
    struggle(G_STRUGGLE, dt);
    /* flashlight toggle */
    const int light_ok = p2_r8(G_LIGHT_A) || p2_r8(G_LIGHT_B);
    if (light_ok && in[4] && !p2_r8(C + 0x1772u) && !p2_r8(C + 0x177Du)) {
        if (!p2_r8(C + 0x188Fu)) { pmc2_post(G_MSG_LIGHT_ON); pmc2_post(G_MSG_LIGHT_SND_ON); }
        else { pmc2_post(G_MSG_LIGHT_OFF); pmc2_post(G_MSG_LIGHT_SND_OFF); }
    }
    p2_w8(C + 0x1772u, in[4]);
    if (active && p2_r8(C + 0x177Du) && !in[4]) p2_w8(C + 0x177Du, 0);
    /* movement */
    move_stick(C);
    control_frame(C, dt);
    interaction_end(C);
    point_release(C);
    if (!p2_r8(C + 0x17E0u)) p2_copy3(C + 0x17A0u, frame_of(C) + 0x30u);   /* 0883E29C */
    else p2_w8(C + 0x17E0u, 0);
    if (!active) {
        if (!p2_r32(C + 0x1938u) && !p2_r32(C + 0x1A68u)) p2_copy3(C + 0x1790u, C + 0x17A0u);
        else {
            p2_copy3(C + 0x1790u, C + 0x1940u); p2_copy3(C + 0xC60u, C + 0x1940u);
            p2_copy3(C + 0xC50u, C + 0x1940u); p2_copy3(C + 0xC70u, C + 0x1940u);
            p2_w32(C + 0x17C0u, 0); p2_w32(C + 0x17C4u, 0); p2_w32(C + 0x17C8u, 0);
        }
    } else steer(C, dt);
    float mx = 0.0f, mz = 0.0f;
    if (!active) { p2_w32(C + 0x17C0u, 0); p2_w32(C + 0x17C4u, 0); p2_w32(C + 0x17C8u, 0); }
    if (!p2_r8(C + 0xDB5u) || (p2_r32(C + 0xAF4u) & 0x80000u) || p2_r8(C + 0x17E8u)) {
        if (!p2_r8(C + 0xC0Au) && !p2_r8(C + 0xDB5u)) { mx = p2_rf(C + 0x17C0u) * 0.01f; mz = p2_rf(C + 0x17C8u) * 0.01f; }
        else {
            const float k = pmc2_graph_get(C + 0x1484u) ? 0.4f : 0.2f;
            p2_wf(C + 0x17E4u, k);
            const p2_v3 want = p2_rv(C + 0x1790u), face = p2_rv(C + 0x17A0u);
            p2_v3 f = v3(want.x * k + face.x * (1.0f - k), want.y * k + face.y * (1.0f - k), want.z * k + face.z * (1.0f - k));
            const float c = dot3(face, want);
            p2_wf(C + 0x1A10u, 0.3f < c ? c : 0.3f);
            if (0.0001f < dot3(f, f)) {
                float l = sqrtf(f.x * f.x + f.y * f.y + f.z * f.z); if (0.0f < l) l = 1.0f / l;
                f = v3(f.x * l, f.y * l, f.z * l);
            } else f = want;
            p2_wv(C + 0x17A0u, f);
            if (!active || p2_rf(C + 0x1850u) <= 0.01f) {
                p2_w32(C + 0x17C8u, 0); p2_w32(C + 0x17C4u, 0); p2_w32(C + 0x17C0u, 0);
                p2_copy3(C + 0x1790u, C + 0x17A0u);
            } else {
                const float s = p2_rf(C + 0x1850u);
                const p2_v3 d = p2_r8(C + 0x17E8u) ? p2_rv(C + 0x17B0u) : p2_rv(C + 0x17A0u);
                p2_wv(C + 0x17C0u, v3(d.x * s, d.y * s, d.z * s));
            }
            mx = p2_rf(C + 0x17C0u); mz = p2_rf(C + 0x17C8u);
        }
    } else p2_copy3(C + 0x1790u, C + 0x17A0u);
    const float speed = sqrtf(mx * mx + 0.0f * 0.0f + mz * mz);   /* 089961E8 */
    p2_wf(C + 0x1788u, speed);
    if (0.0f < speed) {
        const p2_v3 v = p2_rv(C + 0x17C0u);
        float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); if (0.0f < l) l = 1.0f / l;
        p2_wv(C + 0x17C0u, v3(v.x * l, v.y * l, v.z * l));
    }
    /* points of interest around the player */
    const p2_v3 p = p2_rv(pos_of(C)), f = p2_rv(C + 0x17A0u);   /* 0883E1D0, vtable +0x2D4 = 08830E18 */
    const float from[3] = { p.x, p.y, p.z }, facing[3] = { f.x, f.y, f.z };
    pmc2_b_poi_choose(p2_r32(G_POI), from, facing);
    if ((use_a || use_b) && !(p2_r32(C + 0xAF4u) & 4u)) {
        p2_w8(C + 0x1950u, use_b);
        pmc2_b_poi_use(p2_r32(G_POI), C, use_b);
    }
    player_b_finisher_target(C);
    player_b_weapon_hit(C + 0x1600u, dt);
    weapon_switch(C, dt);
    stamina(C, dt);
    pmc2_graph_bool(g, C + 0x152Cu, 0.0f < p2_rf(C + 0x19C4u));
    pmc2_graph_bool(g, C + 0x1534u, p2_rf(C + 0xB6Cu) / p2_rf(C + 0xB68u) <= 0.25f);
    player_b_char_step(C, dt);
}

/* ---------------------------------------------------------------- 08826D94 for the player */
void pmc2_char_step(uint32_t C, float dt){
    pmc2_stats.steps++;
    if (p2_r32(C + 0xEA4u) == 0) pmc2_life_next(C);
    if (p2_r32(C + 0xEA8u) != p2_r32(C + 0xEA4u)) {   /* leave the old state, enter the new one (rare) */
        const int32_t old = (int32_t)p2_r32(C + 0xEA4u);
        if (old == 1) pmc2_b_life_hook(C, 0x30Cu, dt); else if (old == 2) pmc2_b_life_hook(C, 0x324u, dt); else if (old == 3) pmc2_b_life_hook(C, 0x33Cu, dt);
        const int32_t now = (int32_t)p2_r32(C + 0xEA8u);
        p2_w32(C + 0xEA4u, (uint32_t)now);
        if (now == 1) pmc2_b_life_hook(C, 0x2FCu, dt); else if (now == 2) pmc2_b_life_hook(C, 0x314u, dt); else if (now == 3) pmc2_b_life_hook(C, 0x32Cu, dt);
    }
    switch (p2_r32(C + 0xEA4u)) {
    case 1u: pmc2_b_life_hook(C, 0x304u, dt); break;   /* spawning update 0882EB24 */
    case 2u: pmc2_state_update(C, dt); break;          /* 088379D4 */
    case 3u: pmc2_b_life_hook(C, 0x334u, dt); break;   /* dying update 0882F1C0 */
    case 4u: break;                                    /* 0882343C: empty */
    }
    if (p2_r32(C + 0xEB8u)) pmc2_b_force_fields(p2_r32(C + 0xEB8u), pos_of(C));
    if (!p2_r8(C + 0xE00u)) pmc2_b_attached_follow(C, dt);
    p2_w8(C + 0xE00u, 0);
}

/* ---------------------------------------------------------------- 08835CE4: the per-frame messages */

static void heartbeat_sound(uint32_t C, uint32_t id){
    const uint32_t level = p2_r32(G_LEVEL), mode = p2_r32(p2_r32(G_GAME) + 0x9Cu);
    if (!p2_r8(level + 0x29u) || !(mode == 0x1Bu || mode == 1u)) return;
    const float health = p2_rf(C + 0xB6Cu) / p2_rf(C + 0xB68u), low = p2_rf(C + 0x19E4u);
    if (!(health <= low)) return;
    const uint32_t slot = id == p2_r32(G_MSG_LUB) ? C + 0x19ECu : C + 0x19F0u;
    const float base = p2_rf(C + 0x19E8u);
    const float want = base + (1.0f - base) * ((health - low) / -low);
    float vol = base;
    if (base < want) { vol = want; if (1.0f <= want) vol = 1.0f; }
    pmc2_snd_play(C + 0x2B0u, p2_r32(slot), pos_of(C));
    pmc2_snd_volume(C + 0x2B0u, p2_r32(slot), vol);
}

/* 0882F538 with 1000 (vtable +0x36C): fell out of the world */
static void fall_kill(uint32_t C){
    if (p2_r8(C + 0x1A60u)) { p2_wf(C + 0x1A64u, p2_rf(C + 0x1A64u) + 1000.0f); return; }
    if (p2_r8(C + 0x188Du)) p2_w8(C + 0xEB4u, 0);
    if (!p2_r8(C + 0xEB4u) && 0.0f < p2_rf(C + 0xB6Cu)) {   /* 08823474 */
        const float dmg = 1000.0f * p2_rf(C + 0xEB0u), hp = p2_rf(C + 0xB6Cu) - dmg;
        p2_wf(C + 0xB70u, dmg); p2_wf(C + 0xB6Cu, hp);
        if (hp <= 0.0f) {
            p2_w32(C + 0xB6Cu, 0);
            if (0 < (int16_t)p2_r16(C + 0xB86u)) { pmc2_stats.sends++; (void)sho_msg_send(C + 0xB80u, C); }
        } else if (p2_r8(C + 0xC0Du) && p2_r32(C + 0xEB8u)) p2_wf(p2_r32(C + 0xEB8u) + 0x2Cu, 0.1f);   /* 08843844 */
    }
    if (p2_rf(C + 0xB6Cu) <= 0.0f) pmc2_life_next(C);
}

int pmc2_message(uint32_t C, uint32_t blk, uint32_t id, uint32_t arg, uint32_t *answer){
    if (p2_r32(C + 0x3Cu) != VT_PLAYER) return 0;
    const uint32_t tick = p2_r32(G_MSG_TICK), paused = p2_r32(G_MSG_PAUSED), post = p2_r32(G_MSG_POST);
    const uint32_t getp = p2_r32(G_MSG_GETPLAYER);
    if (id == p2_r32(G_MSG_LUB) || id == p2_r32(G_MSG_DUB)) {
        /* 088249E0 first: 088048FC (nothing for this message), no branch of the base matches */
        pmc2_stats.heart_msgs++;
        heartbeat_sound(C, id);
        return 1;
    }
    if (id != tick && id != paused && id != post && id != getp) return 0;
    *answer = arg;
    if (id == tick || id == paused) {
        if (id == tick) pmc2_stats.ticks++; else pmc2_stats.paused++;
        /* 08887974: a cutscene is running (0888731C makes its state on first use) */
        if (!p2_r32(G_IGC_ONCE)) pmc2_b_igc_init();
        const uint32_t igc_run = p2_r32(G_IGC + 8u);
        uint32_t igc_busy = 0;
        if (!igc_run) {
            const uint32_t busy = pmc2_query(G_MSG_IGC);
            igc_busy = busy;
            if (!busy) {
                const float dt = p2_rf(arg + 8u);
                pmc_heart_update(C, dt);
                pmc_target_update(C);
                pmc_radio_update(C, dt);
            }
        }
        sho_cam3p_cutscene = igc_run || igc_busy;   /* cam3p: the game's camera while a cutscene runs (08887974 or IGCActive) */
    } else if (id == post) pmc2_stats.post++;
    else pmc2_stats.get_player++;
    /* 088249E0: 088048FC, then the tick's state step or the post tick's capsules */
    pmc2_b_anim_tick(C, blk);
    if (id == tick) pmc2_char_step(C, p2_rf(arg + 8u));   /* vtable +0x2F4 = 08830DC0 -> 08826D94 */
    else if (id == post && p2_r32(C + 0xC00u)) pmc2_b_capsules_post(C);
    /* back in 08835CE4 */
    if (id == getp) { *answer = C; return 1; }
    if (id == tick) {
        pmc2_stat_set(7u, pmc2_stat(7u) + p2_rf(arg + 4u));
        if (p2_r8(C + 0x188Fu) && (p2_r8(G_LIGHT_A) || p2_r8(G_LIGHT_B))) pmc2_stat_set(8u, pmc2_stat(8u) + p2_rf(arg + 4u));
        /* vtable +0x19C 0882D880 alive (hp > 0, life < 3); fell below -750 */
        if (0.0f < p2_rf(C + 0xB6Cu) && (int32_t)p2_r32(C + 0xEA4u) < 3 && p2_rf(frame_of(C) + 0x44u) < -750.0f) fall_kill(C);
    }
    return 1;
}
