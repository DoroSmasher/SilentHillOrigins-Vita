/* services_mc: the enemy / effect services as plain Vita C (see services_mc.h).
 *
 * Sources (REA pseudocode, sho-rea-decomp/seeded/functions):
 *   08976C2C frame dirty      0899C0C0 shape scalar     0899D0D4 body mass
 *   0899E5BC world membership 0899F340/0899DB40 pose    08972B04 (+08972928/990/A0C/A88) matrix -> quaternion
 *   088087F8 capsules         088235FC follow           0886D074 shadow to floor
 *   088055C0/08949C9C bone matrix  08991D30 RwMatrixMultiply  0899617C normalize  089961E8 length
 *   08991D14 RwMatrixUpdate   0887E5B4 zone world       08843980 force fields   0895D544 RpLightSetColor
 *   0890D978 message send     088A9B74 the AI director's MsgPingAwareness branch, 088DB798/0883E200
 * The matrix arithmetic is host float math (the game's is VFPU): same formulas,
 * results equal to float rounding, not bit for bit. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <psprecomp/mem.h>
#include "services_mc.h"
#include "../monster/sho_monster_io.h"

sho_svc_stats_t sho_svc_stats;

/* other native subsystems (plain C), weak so a build without them stays linkable */
int sho_wcol_segment_host(uint32_t world, const float p0[3], const float p1[3], float hit[3], float n[3]) __attribute__((weak));
uint32_t g1_broadphase_replace_bounds(uint32_t bp, uint32_t obj, uint32_t bounds) __attribute__((weak));   /* physics/g1_world.c 0899EFA4 */
int sho_aidir_set_state(uint32_t mon, int32_t state, const sho_v3 *at) __attribute__((weak));        /* monster/ai_director.inc */
/* the one boundary: a guest call, used only by svc_msg_send for listeners of other subsystems */
uint32_t psp_call_guest(uint32_t fn, const uint32_t *args, int count) __attribute__((weak));
uint32_t psp_sysmem_alloc(uint32_t size, int from_high) __attribute__((weak));

/* ---- game addresses --------------------------------------------------------------------- */
#define G_RW        0x08CF8634u   /* RenderWare globals word; +0xBC dirty frame list head */
#define G_LEVEL     0x089EF088u   /* level; +0xC zone, zone +0x78 collision world (0887E5B4) */
#define G_FIELDS    0x089EE8C4u   /* first force field; +0xB4 next */
#define G_WORLD     0x08D8BF40u   /* 088DB798; +0x14 player */
#define G_MSG_NONE  0x08D8ACC0u   /* the "no message" value */
#define G_MSG_ALERT 0x08D8B118u   /* Characters::MsgPingAwareness */
#define F_MSG_SEND  0x0890D978u
#define F_DIR_MSG   0x088A9B74u   /* the AI director's message handler */

/* ---- memory ----------------------------------------------------------------------------- */
static inline uint8_t *svc_map(uint32_t a, uint32_t n){
    uint8_t *p = a ? (uint8_t *)psp_mem_ptr(a & PSP_ADDR_MASK, n) : 0;
    if (!p) sho_svc_stats.unmapped++;
    return p;
}
static inline void svc_mark(uint32_t a, uint32_t n){ psp_mem_mark_write(a & PSP_ADDR_MASK, n); }
static inline uint32_t ld32(const uint8_t *p, unsigned o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float ldf(const uint8_t *p, unsigned o){ float v; memcpy(&v, p + o, 4); return v; }
static inline void st32(uint8_t *p, unsigned o, uint32_t v){ memcpy(p + o, &v, 4); }
static inline void stf(uint8_t *p, unsigned o, float v){ memcpy(p + o, &v, 4); }
static inline uint32_t r32(uint32_t a){ return psp_read32(a); }
static inline float rf(uint32_t a){ return psp_read_f32(a); }

/* ---- vectors and RwMatrix (16 floats: right 0-2, flags word 3, up 4-6, at 8-10, pos 12-14) */
typedef struct { float x, y, z; } v3;
static inline v3 V(float x, float y, float z){ v3 r = { x, y, z }; return r; }
static inline v3 vadd(v3 a, v3 b){ return V(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 vsub(v3 a, v3 b){ return V(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 vscl(v3 a, float s){ return V(a.x * s, a.y * s, a.z * s); }
static inline float vdot(v3 a, v3 b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline v3 vcross(v3 a, v3 b){ return V(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
/* 0899617C: v / |v| (a zero vector stays zero); returns |v| (the f0 callers test) */
static inline float vnorm(v3 *v){
    const float len = sqrtf(vdot(*v, *v));
    const float k = len <= 0.0f ? len : 1.0f / len;
    *v = vscl(*v, k);
    return len;
}
static inline v3 mrow(const float *m, unsigned row){ return V(m[row * 4], m[row * 4 + 1], m[row * 4 + 2]); }
static inline void mset(float *m, unsigned row, v3 v){ m[row * 4] = v.x; m[row * 4 + 1] = v.y; m[row * 4 + 2] = v.z; }
static inline uint32_t mflags(const float *m){ uint32_t f; memcpy(&f, &m[3], 4); return f; }
static inline void msetflags(float *m, uint32_t f){ memcpy(&m[3], &f, 4); }
/* 08991D30 RwMatrixMultiply: out = l then r (affine rows), flags = l & r */
static void mmul(float *out, const float *l, const float *r){
    float d[16];
    for (unsigned row = 0; row < 4; row++)
        for (unsigned c = 0; c < 3; c++) {
            const float v = l[row * 4] * r[c] + l[row * 4 + 1] * r[4 + c] + l[row * 4 + 2] * r[8 + c];
            d[row * 4 + c] = row == 3 ? v + r[12 + c] : v;
        }
    d[7] = d[11] = 0.0f; d[15] = 1.0f;
    msetflags(d, mflags(l) & mflags(r));
    memcpy(out, d, 64);
}

/* ==== frames ============================================================================= */
void svc_frame_link(uint32_t root){
    const uint32_t head = r32(G_RW) + 0xBCu, first = r32(head);
    psp_write32(root + 8u, first);
    psp_write32(root + 0xCu, head);
    psp_write32(first + 4u, root + 8u);
    psp_write32(head, root + 8u);
    sho_svc_stats.dirty_linked++;
}
void svc_frame_dirty(uint32_t frame){
    if (!frame) return;
    sho_svc_stats.dirty++;
    const uint32_t root = r32(frame + 0xA0u);
    const uint8_t rflags = psp_read8(root + 3u);
    if (!(rflags & 3u)) svc_frame_link(root);
    psp_write8(root + 3u, (uint8_t)(rflags | 3u));
    psp_write8(frame + 3u, (uint8_t)(psp_read8(frame + 3u) | 0xCu));
}

/* ==== physics bodies ===================================================================== */
void svc_shape_tree_scalar(uint32_t shape, float v){
    if (psp_read16(r32(shape + 0x5Cu)) == 8u) {   /* compound: children {array, count} at +0x40, 0x60 each */
        const uint32_t kids = r32(shape + 0x40u);
        for (uint32_t k = 0; k < r32(kids + 4u) && k < 256u; k++) svc_shape_tree_scalar(r32(kids) + 0x60u * k, v);
    }
    psp_write_f32(shape + 0x54u, v);
}
void svc_body_mass(uint32_t ref, float mass){
    const uint32_t state = r32(r32(ref) + 0x10u), i = r32(ref + 4u);
    psp_write_f32(r32(state + 0x20u) + i * 0x30u + 0xCu, mass);
    psp_write_f32(r32(state + 0x28u) + i * 0x30u + 0xCu, 1.0f / sqrtf(mass));
}
void svc_world_membership(uint32_t world, uint32_t obj, int on){
    const uint32_t bit = psp_read16(obj + 0x20u);
    const uint32_t w = r32(world + 0x5Cu) + (bit >> 5) * 4u, m = 1u << (bit & 31u);
    psp_write32(w, on ? r32(w) | m : r32(w) & ~m);
}
/* 08972B04: quaternion (x y z w) of a rotation matrix, the largest-component branch */
static void m2quat(float q[4], const float *m){
    const float tr = m[0] + m[5] + m[10];
    if (tr > 0.0f) {
        const float s = sqrtf(tr + 1.0f), k = 0.5f / s;
        q[3] = s * 0.5f; q[0] = (m[6] - m[9]) * k; q[1] = (m[8] - m[2]) * k; q[2] = (m[1] - m[4]) * k;
    } else if (m[5] < m[0] && m[10] < m[0]) {
        const float s = sqrtf(m[0] - (m[5] + m[10]) + 1.0f), k = 0.5f / s;
        q[0] = s * 0.5f; q[3] = (m[6] - m[9]) * k; q[1] = (m[1] + m[4]) * k; q[2] = (m[2] + m[8]) * k;
    } else if (!(m[5] < m[0]) && m[10] < m[5]) {
        const float s = sqrtf(m[5] - (m[10] + m[0]) + 1.0f), k = 0.5f / s;
        q[1] = s * 0.5f; q[3] = (m[8] - m[2]) * k; q[2] = (m[6] + m[9]) * k; q[0] = (m[4] + m[1]) * k;
    } else {
        const float s = sqrtf(m[10] - (m[0] + m[5]) + 1.0f), k = 0.5f / s;
        q[2] = s * 0.5f; q[3] = (m[1] - m[4]) * k; q[0] = (m[8] + m[2]) * k; q[1] = (m[9] + m[6]) * k;
    }
}
void svc_instance_pose(uint32_t inst, uint32_t part){
    const uint32_t world = r32(inst + 0x24u);
    if (!world) return;
    const uint32_t oi = psp_read16(inst + 0x20u);
    if (!(r32(r32(world + 0x60u) + (oi >> 5) * 4u) & (1u << (oi & 31u)))) return;   /* not active */
    sho_svc_stats.pose++;
    const uint32_t e = r32(inst + 0x10u) + (part & 0xFFFFu) * 12u, ref = r32(e + 4u), src = r32(e + 8u);
    const uint32_t state = r32(r32(ref) + 0x10u), i = r32(ref + 4u);
    const uint32_t ma = r32(state) + i * 0x40u, qa = r32(state + 0x10u) + i * 0x10u;
    uint8_t *mp = svc_map(ma, 64), *qp = svc_map(qa, 16), *sp = svc_map(src, 64), *op = svc_map(ref + 8u, 12);
    if (!mp || !qp || !sp || !op) return;
    float m[16];
    memcpy(m, sp, 64);                                        /* 08991F8C replace */
    const v3 off = V(ldf(op, 0), ldf(op, 4), ldf(op, 8));     /* 0899324C pre-concat: pos += off in the matrix's axes */
    mset(m, 3, vadd(vadd(vadd(vscl(mrow(m, 0), off.x), vscl(mrow(m, 1), off.y)), vscl(mrow(m, 2), off.z)), mrow(m, 3)));
    msetflags(m, mflags(m) & 0xFFFDFFFFu);
    memcpy(mp, m, 64); svc_mark(ma, 64);
    float q[4]; m2quat(q, m);
    memcpy(qp, q, 16); svc_mark(qa, 16);
}

/* ==== 088087F8: collision capsules ======================================================== */
/* owner: +4 group count, +8 groups {count, mask, capsules} (12 bytes), +0xC the character's
 * world matrix, +0x10/+0x14 current group/capsule (written as the walk goes), +0x18 mask of
 * groups that keep their previous position. Capsule (0xA0): +0/+4 bone matrices, +8 radius,
 * +0xC extension, +0x10 RwMatrix, +0x50 local offset (x negated), +0x5C object (+0x40 half
 * length), +0x60 physics instance, +0x64 previous position, +0x80/+0x90 last bone ends. */
static uint32_t svc_scratch_block;   /* 32 guest bytes: the broadphase box (0899EFA4 reads it from guest memory) */
static uint32_t svc_scratch(void){
    if (!svc_scratch_block && &psp_sysmem_alloc) svc_scratch_block = psp_sysmem_alloc(64u, 1);
    return svc_scratch_block;
}
static v3 svc_point(const float *m, v3 p){
    return vadd(vadd(vadd(vscl(mrow(m, 0), p.x), vscl(mrow(m, 1), p.y)), vscl(mrow(m, 2), p.z)), mrow(m, 3));
}
static void svc_capsule(const float *world, uint32_t mask, uint32_t ea){
    uint8_t *e = svc_map(ea, 0xA0);
    if (!e) return;
    if (mask) { memcpy(e + 0x64, e + 0x40, 12); svc_mark(ea + 0x64u, 12); }
    const uint8_t *ba = svc_map(ld32(e, 0) + 0x30u, 12), *bb = svc_map(ld32(e, 4) + 0x30u, 12);
    if (!ba || !bb) return;
    const v3 a = svc_point(world, V(ldf(ba, 0), ldf(ba, 4), ldf(ba, 8)));
    const v3 b = svc_point(world, V(ldf(bb, 0), ldf(bb, 4), ldf(bb, 8)));
    const v3 da = vsub(V(ldf(e, 0x80), ldf(e, 0x84), ldf(e, 0x88)), a), db = vsub(V(ldf(e, 0x90), ldf(e, 0x94), ldf(e, 0x98)), b);
    if (vdot(da, da) < 0.0016f && vdot(db, db) < 0.0016f) return;   /* neither end moved 4 cm (NaN: moved) */
    sho_svc_stats.caps_moved++;
    memcpy(e + 0x80, &a, 12); memcpy(e + 0x90, &b, 12);
    /* the segment stretched by the extension at both ends (+z when shorter than 1 cm) */
    const v3 ab = vsub(b, a);
    const float reach = ldf(e, 0xC), l2 = vdot(ab, ab);
    const v3 ext = l2 < 0.0001f ? V(0.0f, 0.0f, reach) : vscl(ab, reach / sqrtf(l2));
    const v3 lo = vsub(a, ext), half = vscl(vsub(vadd(b, ext), lo), 0.5f), mid = vadd(lo, half);
    const v3 off = V(-ldf(e, 0x50), ldf(e, 0x54), ldf(e, 0x58));
    float hl = sqrtf(vdot(half, half));
    v3 right, up, dir, pos;
    uint32_t flags = ld32(e, 0x1C);
    if (hl < 0.001f) {   /* degenerate: identity frame */
        hl = 0.001f;
        right = V(1, 0, 0); up = V(0, 1, 0); dir = V(0, 0, 1);
        flags |= 0x20003u;
        pos = vadd(mid, off);
    } else {             /* z along the capsule, x from world up (or world z near vertical) */
        dir = vscl(half, 1.0f / hl);
        right = !(fabsf(dir.y) <= 0.7f) ? vcross(dir, V(0, 0, 1)) : vcross(V(0, 1, 0), dir);
        right = vscl(right, 1.0f / sqrtf(vdot(right, right)));
        up = vcross(dir, right);
        pos = vadd(vadd(vadd(mid, vscl(right, off.x)), vscl(up, off.y)), vscl(dir, off.z));
    }
    memcpy(e + 0x10, &right, 12); st32(e, 0x1C, flags); memcpy(e + 0x20, &up, 12); memcpy(e + 0x30, &dir, 12); memcpy(e + 0x40, &pos, 12);
    svc_mark(ea + 0x10u, 0x90);
    psp_write_f32(ld32(e, 0x5C) + 0x40u, hl);   /* 089996F4 */
    /* broadphase box {max, -, min, -} around both ends grown by the radius (0899EFA4) */
    const v3 rv = vscl(dir, hl), p = vadd(pos, rv), q = vsub(pos, rv);
    const float r = ldf(e, 8);
    const float box[8] = { fmaxf(p.x, q.x) + r, fmaxf(p.y, q.y) + r, fmaxf(p.z, q.z) + r, 0.0f,
                           fminf(p.x, q.x) - r, fminf(p.y, q.y) - r, fminf(p.z, q.z) - r, 0.0f };
    const uint32_t inst = ld32(e, 0x60), bx = svc_scratch();
    uint8_t *bp = svc_map(bx, 32);
    if (bp && &g1_broadphase_replace_bounds) {
        memcpy(bp, box, 32); svc_mark(bx, 32);
        g1_broadphase_replace_bounds(r32(inst + 0x24u), inst, bx);
    }
    st32(e, 0x1C, ld32(e, 0x1C) & 0xFFFDFFFCu); svc_mark(ea + 0x1Cu, 4);   /* 08991D14 */
    svc_instance_pose(inst, 0);                                            /* 0899F340(inst, 0) */
}
void svc_capsules_step(uint32_t owner){
    if (!owner) return;
    sho_svc_stats.caps++;
    const uint32_t groups = r32(owner + 4u);
    const uint8_t *wm = svc_map(r32(owner + 0xCu), 64);
    if (!wm) return;
    float world[16];
    for (uint32_t g = 0; g < groups && g < 64u; g++) {
        const uint32_t ga = r32(owner + 8u) + g * 12u;
        psp_write32(owner + 0x10u, ga);
        const uint32_t n = r32(ga), mask = r32(owner + 0x18u) & r32(ga + 4u), caps = r32(ga + 8u);
        for (uint32_t i = 0; i < n && i < 64u; i++) {
            const uint32_t ea = caps + i * 0xA0u;
            psp_write32(owner + 0x14u, ea);
            memcpy(world, wm, 64);   /* re-read: the owner's matrix is the character's (not a capsule) */
            svc_capsule(world, mask, ea);
        }
    }
}

/* ==== character services ================================================================= */
void svc_char_body_enable(uint32_t chr){
    const uint32_t body = r32(chr + 0xB90u);
    if (!body) return;
    const uint32_t obj = r32(body + 0x4Cu), world = r32(obj + 0x24u);
    if (!world) return;
    sho_svc_stats.enable++;
    svc_world_membership(world, obj, 1);
}
void svc_char_body_glow(uint32_t chr, int bright){
    const uint32_t body = r32(chr + 0xB90u);
    if (!body) return;
    const uint32_t obj = r32(body + 0x4Cu);
    if (!obj) return;
    sho_svc_stats.glow++;
    const uint32_t part = r32(obj + 0x10u), shape = r32(part), ref = r32(part + 4u);
    if (shape) svc_shape_tree_scalar(shape, 0.0f);
    if (ref) svc_body_mass(ref, bright ? 1.0f : 0.1f);
}
void svc_char_capsules_step(uint32_t chr){ svc_capsules_step(r32(chr + 0xC00u)); }
void svc_char_frame_dirty(uint32_t chr){ svc_frame_dirty(r32(chr + 0x38u)); }

void svc_force_fields(uint32_t fields, uint32_t posa){
    sho_svc_stats.fields++;
    const v3 pos = V(rf(posa), rf(posa + 4u), rf(posa + 8u));
    v3 col = V(0, 0, 0), push = V(0, 0, 0);
    int n = 0;
    for (uint32_t f = r32(G_FIELDS), guard = 0; f && guard < 256u; f = r32(f + 0xB4u), guard++) {
        if (!psp_read8(f + 0xD0u)) continue;
        const v3 d = vsub(pos, V(rf(f + 0x48u), rf(f + 0x4Cu), rf(f + 0x50u)));
        const float d2 = vdot(d, d);
        if (!(d2 < rf(f + 0x44u))) continue;
        const float k = (1.0f - sqrtf(d2) / rf(f + 0x40u)) * rf(f + 0xB0u);
        push = vadd(push, vscl(d, k * rf(f + 0xACu)));
        col = vadd(col, vscl(V(rf(f + 0xA0u), rf(f + 0xA4u), rf(f + 0xA8u)), k));
        n++;
    }
    const uint32_t light = r32(fields + 0x3Cu);
    if (!n || vnorm(&push) == 0.0f) { psp_write8(light + 2u, 0); return; }
    sho_svc_stats.fields_lit++;
    if (col.x > 1.0f) col.x = 1.0f;
    if (col.y > 1.0f) col.y = 1.0f;
    if (col.z > 1.0f) col.z = 1.0f;
    psp_write8(light + 2u, (uint8_t)(1u << (r32(fields + 4u) & 31u)));
    /* 0895D544 RpLightSetColor {r, g, b, 0}; +3 = grey */
    psp_write_f32(light + 0x18u, col.x); psp_write_f32(light + 0x1Cu, col.y); psp_write_f32(light + 0x20u, col.z); psp_write32(light + 0x24u, 0);
    psp_write8(light + 3u, (uint8_t)(col.x == col.y && col.x == col.z));
    /* the light's matrix: up = world up, at = push, right = up x at (normalized), up = at x right */
    const uint32_t ma = r32(fields + 0x44u);
    uint8_t *mp = svc_map(ma, 64);
    if (!mp) return;
    float m[16]; memcpy(m, mp, 64);
    mset(m, 1, V(0, 1, 0)); mset(m, 2, push);
    v3 right = vcross(mrow(m, 1), mrow(m, 2)); vnorm(&right); mset(m, 0, right);
    mset(m, 1, vcross(mrow(m, 2), mrow(m, 0)));
    memcpy(mp, m, 64); svc_mark(ma, 64);
    svc_frame_dirty(r32(fields + 0x40u));
}

/* 0886D074. att: +0 floor plane (n, d), +0x10 score, +0x20 projector source on/off,
 * +0x28/+0x2C/+0x30 frames of the matrices +0x34 (quad), +0x38 (projector source), +0x3C
 * (projector), +0x44 -> +4 frame whose modelling matrix is the projector source. */
void svc_shadow_follow(uint32_t att, const float *src, float dt){
    sho_svc_stats.follow++;
    const v3 p = V(src[12], src[13], src[14]);
    uint8_t *ap = svc_map(att, 0x48);
    if (!ap) return;
    /* the floor: level mesh segment from 1 above to 2 below (0892DA48); a hit replaces the plane */
    const uint32_t zone = r32(r32(G_LEVEL) + 0xCu);
    if (zone && &sho_wcol_segment_host) {
        const uint32_t W = r32(zone + 0x78u);
        const float a[3] = { p.x, p.y + 1.0f, p.z }, b[3] = { p.x, p.y - 2.0f, p.z };
        float hit[3], n[3];
        if (W && sho_wcol_segment_host(W, a, b, hit, n) == 1) {
            sho_svc_stats.follow_hits++;
            const float d = -(n[0] * hit[0] + n[1] * hit[1] + n[2] * hit[2]);   /* the hit lies on the triangle's plane */
            stf(ap, 0, n[0]); stf(ap, 4, n[1]); stf(ap, 8, n[2]); stf(ap, 12, d); svc_mark(att, 16);
        }
    }
    const v3 nrm = V(ldf(ap, 0), ldf(ap, 4), ldf(ap, 8));
    const float y = p.y - (vdot(p, nrm) + ldf(ap, 12)) / nrm.y + 0.01f;   /* straight down onto the plane, 1 cm above */
    /* quad: up = floor normal, at from the source, right = up x at, at = right x up, both normalized */
    const uint32_t qa = ld32(ap, 0x34);
    uint8_t *qp = svc_map(qa, 64);
    if (!qp) return;
    float q[16]; memcpy(q, qp, 64);
    mset(q, 1, nrm); mset(q, 2, V(src[8], src[9], src[10]));
    mset(q, 0, vcross(mrow(q, 1), mrow(q, 2)));
    mset(q, 2, vcross(mrow(q, 0), mrow(q, 1)));
    { v3 t = mrow(q, 2); vnorm(&t); mset(q, 2, t); t = mrow(q, 0); vnorm(&t); mset(q, 0, t); }
    const v3 at = V(p.x, y, p.z);
    const v3 moved = vsub(mrow(q, 3), at);
    stf(ap, 0x10, (ldf(ap, 0x10) + sqrtf(vdot(moved, moved))) + dt); svc_mark(att + 0x10u, 4);
    mset(q, 3, at);
    msetflags(q, mflags(q) & 0xFFFDFFFCu);   /* 08991D14 */
    memcpy(qp, q, 64); svc_mark(qa, 64);
    svc_frame_dirty(ld32(ap, 0x28));
    /* projector: from the quad, or from the source frame's matrix (copied to +0x38) */
    float pj[16];
    if (ld32(ap, 0x20)) {
        const uint32_t sa = r32(ld32(ap, 0x44) + 4u) + 0x10u, ba = ld32(ap, 0x38);
        uint8_t *sp = svc_map(sa, 64), *bp = svc_map(ba, 64);
        if (!sp || !bp) return;
        memcpy(bp, sp, 64); svc_mark(ba, 64);
        memcpy(pj, bp, 64);
        svc_frame_dirty(ld32(ap, 0x2C));
    } else memcpy(pj, q, 64);
    /* 50 above, looking straight down, up along the quad's at */
    pj[13] += 50.0f;
    mset(pj, 1, mrow(q, 2));
    mset(pj, 2, V(0.0f, -1.0f, 0.0f));
    mset(pj, 0, vcross(mrow(pj, 1), mrow(pj, 2)));
    mset(pj, 1, vcross(mrow(pj, 2), mrow(pj, 0)));
    { v3 t = mrow(pj, 1); vnorm(&t); mset(pj, 1, t); t = mrow(pj, 0); vnorm(&t); mset(pj, 0, t); }
    msetflags(pj, mflags(pj) & 0xFFFDFFFCu);
    const uint32_t ca = ld32(ap, 0x3C);
    uint8_t *cp = svc_map(ca, 64);
    if (!cp) return;
    memcpy(cp, pj, 64); svc_mark(ca, 64);
    svc_frame_dirty(ld32(ap, 0x30));
}

void svc_char_attached_follow(uint32_t chr, float dt){
    const uint32_t att = r32(chr + 0xDFCu);
    if (!att) return;
    /* 088055C0: bone chr+0x1D0's matrix in the hierarchy chr+0xE0 (+4 count, +8 matrices), else 0 */
    const uint32_t hier = r32(chr + 0xE0u), bone = r32(chr + 0x1D0u);
    float bm[16], fm[16], m[16];
    const uint8_t *fp = svc_map(r32(chr + 0x38u) + 0x10u, 64);
    if (!fp) return;
    memcpy(fm, fp, 64);
    if (bone < r32(hier + 4u)) {
        const uint8_t *bp = svc_map(r32(hier + 8u) + bone * 64u, 64);
        if (!bp) return;
        memcpy(bm, bp, 64);
    } else {
        /* the game multiplies the matrix at address 0: never met (attachments bind a valid bone at spawn) */
        sho_svc_stats.unmapped++;
        return;
    }
    mmul(m, bm, fm);   /* 08991D30(bone, character frame) */
    svc_shadow_follow(att, m, dt);
    psp_write8(chr + 0xE00u, 1);
}

void svc_char_post_step(uint32_t chr, float dt){
    sho_svc_stats.post++;
    const uint32_t fields = r32(chr + 0xEB8u);
    if (fields) svc_force_fields(fields, r32(chr + 0x38u) + 0x40u);
    if (!psp_read8(chr + 0xE00u)) svc_char_attached_follow(chr, dt);
    psp_write8(chr + 0xE00u, 0);
}

/* ==== messages =========================================================================== */
uint32_t sho_msg_send_obj(uint32_t message, uint32_t data);   /* msgbus.c */
static uint32_t svc_send_boundary(uint32_t msg, uint32_t arg){ return sho_msg_send_obj(msg, arg); }   /* mc2: msgbus */
void svc_msg_post(uint32_t msg, uint32_t arg){
    if (msg == r32(G_MSG_NONE) || !r32(msg)) return;
    sho_svc_stats.post_boundary++;
    (void)svc_send_boundary(msg, arg);
}
/* 088A9B74, MsgPingAwareness: director dir (+8 count, +0xC enemies) */
static void svc_director_alert(uint32_t dir, v3 at, float radius){
    const uint32_t player = r32(G_WORLD + 0x14u);
    if (!player) return;
    const uint32_t pf = r32(player + 0x38u) + 0x40u;   /* 0883E200 */
    const sho_v3 to = { rf(pf), rf(pf + 4u), rf(pf + 8u) };
    for (uint32_t i = 0, n = r32(dir + 8u); i < n && i < 256u; i++) {
        const uint32_t E = r32(dir + 0xCu + 4u * i);
        if (!E) continue;
        const uint32_t s = r32(E + 0x2764u);
        if (s == 2u || s == 3u) continue;   /* already alerted / attacking */
        const uint32_t ef = r32(E + 0x30u + 0x38u) + 0x40u;
        const v3 d = vsub(V(rf(ef), rf(ef + 4u), rf(ef + 8u)), at);
        if (!(vdot(d, d) <= radius * radius)) continue;
        sho_svc_stats.alert_states++;
        if (&sho_aidir_set_state && sho_aidir_set_state(E, 2, &to)) continue;
        /* a boss in the director's list: its brain is the game's (AI director subsystem): 088A6B90 */
        if (&psp_call_guest) {   /* the game passes the player's position pointer itself */
            const uint32_t args[3] = { E + 0x1440u, 2u, pf };
            sho_svc_stats.alert_boundary++;
            psp_call_guest(0x088A6B90u, args, 3);
        }
    }
}
void svc_msg_alert(float x, float y, float z, float radius){
    const uint32_t msg = r32(G_MSG_ALERT);
    if (msg == r32(G_MSG_NONE) || !r32(msg)) return;
    /* the listeners (0890D978's walk): node {+0 next, +8 listener}; listener {+0 live, +4 vtable};
     * vtable +0x10 this offset (s16), +0x14 handler. Native only when every live one is the director. */
    uint32_t dirs[4]; unsigned nd = 0; int other = r32(msg + 0x30u) != 0;   /* pending unsubscribes: 0890D91C, the bus's */
    for (uint32_t node = r32(msg), guard = 0; node && guard < 64u && !other; node = r32(node), guard++) {
        const uint32_t l = r32(node + 8u);
        if (!l || !r32(l)) continue;
        const uint32_t vt = r32(l + 4u);
        if (r32(vt + 0x14u) != F_DIR_MSG || nd == 4u) { other = 1; break; }
        dirs[nd++] = l + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x10u);
    }
    if (other) {
        sho_svc_stats.alert_boundary++;
        const uint32_t b = svc_scratch();
        if (!b) return;
        psp_write_f32(b, x); psp_write_f32(b + 4u, y); psp_write_f32(b + 8u, z); psp_write32(b + 0xCu, 0); psp_write_f32(b + 0x10u, radius);
        (void)svc_send_boundary(msg, b);
        return;
    }
    sho_svc_stats.alert_native++;
    psp_write32(msg + 0x34u, 1);   /* sending */
    for (unsigned k = 0; k < nd; k++) svc_director_alert(dirs[k], V(x, y, z), radius);
    psp_write32(msg + 0x34u, 0);
}
