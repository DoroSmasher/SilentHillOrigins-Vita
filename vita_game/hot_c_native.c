/* native-hot, group c (2026-11-05): hot game logic as Vita C. build.py renames the
 * generated wrappers to native_reference_<address>; with a macro below at 0 the
 * original runs through the #else wrapper of its part. Where a case is rare or the
 * memory is not what it should be, the native code also runs the original, always
 * before it has changed anything.
 *
 * What each part is (REA + the generated MIPS):
 *   08805708 (SHO_FIX_HOT_NAME_FIND): index of an animation by name in a character's
 *     table (+0xCC, 0x60 bytes per entry: name, hash at +0x20; +0xD8 count). Hash of
 *     the name (0889BD24), then a linear walk on the hash; the name itself is compared
 *     only on a hash hit, by the native strncasecmp 088FDE68.
 *   088E3E80 (SHO_FIX_HOT_KEY_LERP): interpolation of two colour keys, called per key
 *     from the material animation of the effects. It grows in fights.
 *   0885D1DC (SHO_FIX_HOT_QUAD_LIST): one group (at most 32 quads of 80 bytes) of the
 *     list 089EEBC8, into the vertices and indices that 0898B854 / 0898BB50 take. The
 *     buffer stays on the guest stack because those two read it there. This code
 *     knows nothing of GE: it fills the RenderWare immediate-mode arrays.
 *   08817808 (SHO_FIX_HOT_CAM_SLIDE): the camera's move from a to b sliding on the
 *     planes of the collision table (+0x1F8, 60 bytes each, +0x1F4 count), at most 4
 *     bounces, in the horizontal plane. No guest call is left.
 *   0880B9B8 (SHO_FIX_HOT_BONE_BOUNDS): bounding sphere of each part of a character
 *     from the spheres on its bones, into the object's +0x1C. Also runs from the
 *     effect slots (0886982C). 08976CA0 (native), 08991E84 and 089962C8 stay calls:
 *     they are the frame's own code.
 *   08876A2C (SHO_FIX_HOT_TRIGGER): message handler of a trigger. Nearly every message
 *     means nothing to it: answered here. A message it listens to runs the original.
 *   088746DC (SHO_FIX_HOT_PLANE_TRIGGER): handler of a plane trigger. The plane test
 *     on the position in the message is done here; the moment something would fire
 *     (or be armed), the original runs from the untouched state.
 *   088DFA74 (SHO_FIX_HOT_MATERIAL_ANIM): applies an atomic's material animations
 *     through their callbacks (object +0x3C), 1 when a material's value changed.
 *   088E0B3C (SHO_FIX_HOT_ATOMIC_RENDER): render callback of an atomic: transparent
 *     ones go to the sorted list (088E0400), the others draw now with culling state
 *     1. 088E0890, 088E3C14, 088E08C4, 088E03AC and 088E0A20 are folded in; 0883DDBC
 *     and 088E3D44 are an empty jr $ra and are not called.
 *
 * Floats: same operations in the same order as the MIPS, so the same bits for normal
 * values. Comparisons keep the MIPS's sense, so a NaN goes the same way. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include <stdio.h>
#include <string.h>
#include "guest_preemption.h"

#ifndef SHO_FIX_HOT_NAME_FIND
#define SHO_FIX_HOT_NAME_FIND 1       /* 08805708 */
#endif
#ifndef SHO_FIX_HOT_KEY_LERP
#define SHO_FIX_HOT_KEY_LERP 1        /* 088E3E80 */
#endif
#ifndef SHO_FIX_HOT_QUAD_LIST
#define SHO_FIX_HOT_QUAD_LIST 1       /* 0885D1DC */
#endif
#ifndef SHO_FIX_HOT_CAM_SLIDE
#define SHO_FIX_HOT_CAM_SLIDE 1       /* 08817808 */
#endif
#ifndef SHO_FIX_HOT_BONE_BOUNDS
#define SHO_FIX_HOT_BONE_BOUNDS 1     /* 0880B9B8 */
#endif
#ifndef SHO_FIX_HOT_TRIGGER
#define SHO_FIX_HOT_TRIGGER 1         /* 08876A2C */
#endif
#ifndef SHO_FIX_HOT_PLANE_TRIGGER
#define SHO_FIX_HOT_PLANE_TRIGGER 1   /* 088746DC */
#endif
#ifndef SHO_FIX_HOT_MATERIAL_ANIM
#define SHO_FIX_HOT_MATERIAL_ANIM 1   /* 088DFA74 */
#endif
#ifndef SHO_FIX_HOT_ATOMIC_RENDER
#define SHO_FIX_HOT_ATOMIC_RENDER 1   /* 088E0B3C */
#endif
/* effects near monsters, see the end of this file. 0: as commit 9847d3b */
#ifndef SHO_FIX_GAMEFX
#define SHO_FIX_GAMEFX 1
#endif
#if SHO_FIX_GAMEFX
#include <psprecomp/recomp_rt.h>
#ifndef SHO_FIX_GAMEFX_COLOUR
#define SHO_FIX_GAMEFX_COLOUR 1
#endif
#endif

void native_reference_08805708(void), native_reference_088E3E80(void), native_reference_0885D1DC(void);
void native_reference_08817808(void), native_reference_0880B9B8(void), native_reference_08876A2C(void);
void native_reference_088746DC(void), native_reference_088DFA74(void), native_reference_088E0B3C(void);
void psp_func_088FDE68(void), psp_func_0898B854(void), psp_func_0898BB50(void), psp_func_0898B93C(void);
void psp_func_08976CA0(void), psp_func_0895BA38(void), psp_func_08991E84(void), psp_func_089962C8(void);
void psp_func_088E0400(void), psp_func_088DFA74(void);

extern volatile uint32_t sho_prof_fn;
uint32_t sho_r177(uint32_t a);
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;

#define R_V0 2
#define R_A0 4
#define R_A1 5
#define R_A2 6
#define R_A3 7
#define R_T0 8
#define R_SP 29
#define R_RA 31

#define G_RW_DEVICE    0x08CF8634u   /* word: RenderWare's global block */
#define RW_STATE_SET   32u           /* its RwRenderStateSet */
#define RW_STATE_GET   36u
#define RS_CULL_MODE   0x14u
#define G_ATOMIC_EXT   0x089F5440u   /* word: offset of the game's block in an atomic */
#define G_ATOMIC_DRAW  0x089F5448u   /* word: the atomic's default render callback */
#define G_GEOM_EXT     0x089F54A8u   /* word: offset of the "has materials" word in a block */

static uint64_t hc_calls, hc_quad_ref, hc_trigger_ref, hc_plane_ref, hc_find_ref, hc_slide_ref, hc_anim_ref;

/* ---- guest memory: one host pointer per object ---------------------------------- */
static inline const uint8_t *hc_rd(uint32_t a, uint32_t n){
    if (__builtin_expect(sho_spw.span >= n && a - sho_spw.lo <= sho_spw.span + 4u - n, 1)) return sho_spw.base + (a - PSP_RAM_BASE);
    return psp_mem_read_ptr(a, n);
}
static inline uint32_t hc_w(const uint8_t *p, uint32_t o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float hc_f(const uint8_t *p, uint32_t o){ float v; memcpy(&v, p + o, 4); return v; }
static inline void hc_sf(uint8_t *p, uint32_t o, float v){ memcpy(p + o, &v, 4); }
static inline void hc_sw(uint8_t *p, uint32_t o, uint32_t v){ memcpy(p + o, &v, 4); }
/* one word of something that is not worth a pointer of its own */
static inline uint32_t hc_r32(uint32_t a){
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span, 1)) { uint32_t v; memcpy(&v, sho_spw.base + (a - PSP_RAM_BASE), 4); return v; }
    return sho_r177(a);
}
static inline uint32_t hc_r8(uint32_t a){
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span, 1)) return sho_spw.base[a - PSP_RAM_BASE];
    return psp_read8(a);
}

typedef struct { float x, y, z; } hc_v3;
static inline hc_v3 hc_load(const uint8_t *p){ hc_v3 v; memcpy(&v, p, 12); return v; }
/* An object the game has just used: not being mapped means the guest is already lost. */
void psp_unimplemented(uint32_t addr, const char *what);
static inline const uint8_t *hc_map(uint32_t a, uint32_t n){
    const uint8_t *p = hc_rd(a, n);
    if (!p) psp_unimplemented(a, "hot_c_native: object not mapped");
    return p;
}
static inline uint8_t *hc_map_w(uint32_t a, uint32_t n){
    uint8_t *p = psp_mem_ptr(a, n);
    if (!p) psp_unimplemented(a, "hot_c_native: object not mapped");
    return p;
}

/* What PSP_ENTER does, and the caller's tag to give back: a native caller does not set
 * its own again, so without it the caller's time would land on this function. */
static inline uint32_t hc_enter(uint32_t pc){
    const uint32_t owner = sho_prof_fn;
    sho_prof_fn = pc;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
    extern unsigned sho_probe_budget;
    void sho_probe_slow(uint32_t);
    if (__builtin_expect(--sho_probe_budget == 0u, 0)) sho_probe_slow(pc);
#endif
    GUEST_PREEMPT_CHECK(pc);
    return owner;
}
/* A guest function. sp is the original's frame, set by the caller of this. */
static inline void hc_call(void (*fn)(void), uint32_t return_pc, uint32_t tag){
    psp_cpu.r[R_RA] = return_pc; psp_cpu.pc = return_pc - 4u;
    fn();
    sho_prof_fn = tag;
}
static inline void hc_jump(uint32_t target, uint32_t return_pc, uint32_t tag){
    psp_cpu.r[R_RA] = return_pc; psp_cpu.pc = return_pc - 4u;
    psp_dispatch(target);
    sho_prof_fn = tag;
}
static inline void hc_report(void){
    if (!(++hc_calls & 0x3FFFu))
        fprintf(stderr, "PERF HOTC calls=%llu quad_ref=%llu trigger_ref=%llu plane_ref=%llu find_ref=%llu slide_ref=%llu anim_ref=%llu\n",
            (unsigned long long)hc_calls, (unsigned long long)hc_quad_ref, (unsigned long long)hc_trigger_ref, (unsigned long long)hc_plane_ref,
            (unsigned long long)hc_find_ref, (unsigned long long)hc_slide_ref, (unsigned long long)hc_anim_ref);
}

/* ---- 08805708 ------------------------------------------------------------------- */
#if SHO_FIX_HOT_NAME_FIND
#define NF_TABLE  0xCCu
#define NF_COUNT  0xD8u
#define NF_ENTRY  0x60u
#define NF_HASH   0x20u
#define NF_LENGTH 32u
void psp_func_08805708(void){
    const uint32_t self = psp_cpu.r[R_A0], name = psp_cpu.r[R_A1];
    const uint32_t owner = hc_enter(0x08805708u);
    const uint8_t *s = hc_rd(name, NF_LENGTH);
    const uint32_t count = hc_r32(self + NF_COUNT), table = hc_r32(self + NF_TABLE);
    const uint8_t *t = count ? hc_rd(table, count * NF_ENTRY) : NULL;
    if (!s || (count && !t)) {
        hc_find_ref++;
        native_reference_08805708();
        sho_prof_fn = owner;
        return;
    }
    uint32_t hash = 0;
    for (uint32_t i = 0; i < NF_LENGTH && s[i]; i++)
        hash = (hash * 7u) ^ (uint32_t)(int32_t)(int8_t)(s[i] & 0xDFu) ^ (hash >> 29);
    uint32_t found = 0xFFFFFFFFu;
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA];
    for (uint32_t i = 0; i < count; i++, t += NF_ENTRY) {
        if (hc_w(t, NF_HASH) != hash) continue;
        psp_cpu.r[R_SP] = sp - 32u;
        psp_cpu.r[R_A0] = table + i * NF_ENTRY; psp_cpu.r[R_A1] = name; psp_cpu.r[R_A2] = NF_LENGTH;
        hc_call(psp_func_088FDE68, 0x08805774u, 0x08805708u);
        if (!psp_cpu.r[R_V0]) { found = i; break; }
    }
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra;
    psp_cpu.r[R_V0] = found;
    sho_prof_fn = owner;
}
#else
void psp_func_08805708(void){ native_reference_08805708(); }
#endif

/* ---- 088E3E80 ------------------------------------------------------------------- */
#if SHO_FIX_HOT_KEY_LERP
#define KEY_TIME   4u
#define KEY_VALUE  8u
#define KEY_SIZE   24u
void psp_func_088E3E80(void){
    const uint32_t out = psp_cpu.r[R_A0], from = psp_cpu.r[R_A1], to = psp_cpu.r[R_A2];
    const uint32_t owner = hc_enter(0x088E3E80u);
    const uint8_t *a = hc_rd(from, KEY_SIZE), *b = hc_rd(to, KEY_SIZE);
    uint8_t *o = psp_mem_ptr(out, KEY_SIZE);
    /* the original stores as it goes: a result on top of a key is its own case */
    if (!a || !b || !o || out - from + (KEY_SIZE - 1u) < 2u * KEY_SIZE - 1u || out - to + (KEY_SIZE - 1u) < 2u * KEY_SIZE - 1u) {
        native_reference_088E3E80();
        sho_prof_fn = owner;
        return;
    }
    const float t0 = hc_f(a, KEY_TIME);
    float span = hc_f(b, KEY_TIME) - t0;
    if (span < 0.0f) span = -span;
    const float s = span < 0.02f ? 0.0f : (psp_cpu.f[12] - t0) / span;
    for (uint32_t i = KEY_VALUE; i < KEY_SIZE; i += 4u) {
        const float base = hc_f(a, i);
        hc_sf(o, i, (hc_f(b, i) - base) * s + base);
    }
    psp_mem_mark_write(out + KEY_VALUE, KEY_SIZE - KEY_VALUE);
    sho_prof_fn = owner;
}
#else
void psp_func_088E3E80(void){ native_reference_088E3E80(); }
#endif

/* ---- 0885D1DC ------------------------------------------------------------------- */
#if SHO_FIX_HOT_QUAD_LIST
#define QL_COUNT    4u
#define QL_ITEMS    8u
#define QL_TEXTURE  12u
#define QL_MAX      32
#define QI_SIZE     80u
#define QI_UV       48u        /* u0 v0 u1 v1 */
#define QI_COLOUR   64u
#define QI_ALPHA    67u
#define QV_SIZE     36u        /* u v colour, 3 unused words, x y z */
#define QV_POS      24u
#define QF_INDICES  4608u
#define QF_SIZE     5024u
#define QL_FN       0x0885D1DCu
void psp_func_0885D1DC(void){
    const uint32_t list = psp_cpu.r[R_A0];
    const uint32_t owner = hc_enter(QL_FN);
    hc_report();
    const uint8_t *l = hc_rd(list, 16u);
    const int count = l ? (int32_t)hc_w(l, QL_COUNT) : 0;
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA], frame = sp - QF_SIZE;
    const uint8_t *item = l && count > 0 ? hc_rd(hc_w(l, QL_ITEMS), (uint32_t)count * QI_SIZE) : NULL;
    uint8_t *f = psp_mem_ptr(frame, QF_SIZE);
    if (!l || !f || count > QL_MAX || (count > 0 && !item)) {   /* over 32 the original runs past its arrays */
        hc_quad_ref++;
        native_reference_0885D1DC();
        sho_prof_fn = owner;
        return;
    }
    psp_cpu.r[R_SP] = frame;
    psp_cpu.r[R_A0] = 1u; psp_cpu.r[R_A1] = hc_w(l, QL_TEXTURE);
    hc_jump(hc_r32(hc_r32(G_RW_DEVICE) + RW_STATE_SET), 0x0885D208u, QL_FN);

    uint8_t *v = f;
    uint16_t idx[QL_MAX * 6];
    uint32_t quads = 0;
    for (int i = 0; i < count; i++, item += QI_SIZE) {
        if (!item[QI_ALPHA]) continue;
        const uint32_t colour = hc_w(item, QI_COLOUR);
        const uint32_t u0 = hc_w(item, QI_UV), v0 = hc_w(item, QI_UV + 4u), u1 = hc_w(item, QI_UV + 8u), v1 = hc_w(item, QI_UV + 12u);
        const uint32_t uv[4][2] = { { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v1 } };
        for (uint32_t k = 0; k < 4u; k++, v += QV_SIZE) {
            hc_sw(v, 0u, uv[k][0]); hc_sw(v, 4u, uv[k][1]); hc_sw(v, 8u, colour);
            memcpy(v + QV_POS, item + k * 12u, 12u);
        }
        const uint16_t first = (uint16_t)(quads * 4u);
        uint16_t *q = idx + quads * 6u;
        q[0] = first; q[1] = (uint16_t)(first + 1u); q[2] = (uint16_t)(first + 2u);
        q[3] = (uint16_t)(first + 2u); q[4] = (uint16_t)(first + 3u); q[5] = first;
        quads++;
    }
    if (quads) {
        memcpy(f + QF_INDICES, idx, quads * 12u);
        psp_mem_mark_write(frame, quads * 4u * QV_SIZE);
        psp_mem_mark_write(frame + QF_INDICES, quads * 12u);
        psp_cpu.r[R_A0] = frame; psp_cpu.r[R_A1] = quads * 4u; psp_cpu.r[R_A2] = 0u; psp_cpu.r[R_A3] = 0x19u;
        hc_call(psp_func_0898B854, 0x0885D360u, QL_FN);
        if (psp_cpu.r[R_V0]) {
            psp_cpu.r[R_A0] = 3u; psp_cpu.r[R_A1] = frame + QF_INDICES; psp_cpu.r[R_A2] = quads * 6u;
            hc_call(psp_func_0898BB50, 0x0885D380u, QL_FN);
            hc_call(psp_func_0898B93C, 0x0885D388u, QL_FN);
        }
    }
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra;
    sho_prof_fn = owner;
}
#else
void psp_func_0885D1DC(void){ native_reference_0885D1DC(); }
#endif

/* ---- 08817808 ------------------------------------------------------------------- */
#if SHO_FIX_HOT_CAM_SLIDE
#define CS_NEAR    0x80u     /* the distance to the target must end between these */
#define CS_FAR     0x84u
#define CS_PLANES  0x1F8u
#define CS_COUNT   0x1F4u
#define CP_SIZE    60u       /* normal, d, side axis, its low and high limit */
/* 0899617C: out = v / |v|, the length as result; a zero vector stays zero */
static inline float hc_normalize(hc_v3 *out, hc_v3 v){
    const float length = __builtin_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    const float scale = length <= 0.0f ? length : 1.0f / length;
    out->x = v.x * scale; out->y = v.y * scale; out->z = v.z * scale;
    return length;
}
void psp_func_08817808(void){
    const uint32_t self = psp_cpu.r[R_A0], at = psp_cpu.r[R_A1], target = psp_cpu.r[R_A2], goal = psp_cpu.r[R_A3];
    const int keep_distance = (psp_cpu.r[R_T0] & 0xFFu) != 0u;
    const uint32_t owner = hc_enter(0x08817808u);
    const uint8_t *object = hc_rd(self, CS_PLANES + 4u);
    const int count = object ? (int32_t)hc_w(object, CS_COUNT) : 0;
    const uint8_t *planes = count > 0 ? hc_rd(hc_w(object, CS_PLANES), (uint32_t)count * CP_SIZE) : NULL;
    const uint8_t *goal_p = hc_rd(goal, 12u), *target_p = keep_distance ? hc_rd(target, 12u) : NULL;
    uint8_t *at_p = psp_mem_ptr(at, 12u);
    if (!object || !at_p || !goal_p || (count > 0 && !planes) || (keep_distance && !target_p)) {
        hc_slide_ref++;
        native_reference_08817808();
        sho_prof_fn = owner;
        return;
    }
    hc_v3 p = hc_load(at_p), g = hc_load(goal_p), normal = { 0.0f, 0.0f, 0.0f };
    hc_v3 d = { g.x - p.x, 0.0f, g.z - p.z };
    const hc_v3 first = d;
    float length = 0.0f;
    if (!(d.x * d.x + d.y * d.y + d.z * d.z < 1.17549435e-38f)) length = hc_normalize(&normal, d);
    float last;
    if (length < 0.01f) { length = 0.0f; last = 1.0f; }
    else last = length + 1.0f;
    for (int bounces = 4; ; ) {
        if (length <= 0.0f || !(length < last) || bounces <= 0) break;
        last = length;
        bounces--;
        const uint8_t *hit_plane = NULL;
        hc_v3 hit = { 0.0f, 0.0f, 0.0f };
        float nearest = 1.0000001f;
        const uint8_t *q = planes;
        for (int i = 0; i < count; i++, q += CP_SIZE) {
            const hc_v3 n = hc_load(q);
            const float towards = -(n.x * d.x + n.y * d.y + n.z * d.z);
            if (towards <= 1e-5f) continue;
            const float distance = (n.x * p.x + n.y * p.y + n.z * p.z) + hc_f(q, 12u);
            if (distance <= 0.0f) continue;
            const float t = distance / towards;
            if (nearest <= t) continue;
            const hc_v3 h = { p.x + d.x * t, p.y + d.y * t, p.z + d.z * t };
            const float side = hc_f(q, 16u) * h.x + hc_f(q, 20u) * h.y + hc_f(q, 24u) * h.z;
            if (side < hc_f(q, 28u) || !(side <= hc_f(q, 32u))) continue;
            nearest = t; hit_plane = q; hit = h;
        }
        if (!hit_plane) {
            p.x += d.x; p.y += d.y; p.z += d.z;
        } else {
            const hc_v3 n = hc_load(hit_plane);
            const float off = 0.01f / (normal.x * n.x + normal.y * n.y + normal.z * n.z);
            p.x = hit.x + normal.x * off; p.y = hit.y + normal.y * off; p.z = hit.z + normal.z * off;
            const float into = d.x * n.x + d.y * n.y + d.z * n.z;
            d.x = d.x + -(n.x * into); d.y = d.y + -(n.y * into); d.z = d.z + -(n.z * into);
            length = hc_normalize(&normal, d);
            const float along = first.x * normal.x + first.y * normal.y + first.z * normal.z;
            if (length < 0.0f ? !(along < 0.0f) : along <= 0.0f) break;   /* turned back */
            d.x = normal.x * length; d.y = normal.y * length; d.z = normal.z * length;
        }
        if (keep_distance) {
            const hc_v3 c = hc_load(target_p);
            const float x = c.x - p.x, y = c.y - p.y, z = c.z - p.z;
            const float away = __builtin_sqrtf(x * x + y * y + z * z);
            if (!(away <= hc_f(object, CS_NEAR)) && away < hc_f(object, CS_FAR)) break;
        }
    }
    memcpy(at_p, &p, 12);
    psp_mem_mark_write(at, 12u);
    sho_prof_fn = owner;
}
#else
void psp_func_08817808(void){ native_reference_08817808(); }
#endif

/* ---- 0880B9B8 ------------------------------------------------------------------- */
#if SHO_FIX_HOT_BONE_BOUNDS
#define BB_SCALE    4u
#define BB_NODES    8u
#define BN_NEXT     0u
#define BN_OBJECT   4u
#define BN_FLAGS    8u       /* -> word; bit 0x4000: the sphere is already in world space */
#define BN_BONES    12u
#define BN_COUNT    16u
#define BONE_SIZE   16u      /* matrix, 2 words, radius */
#define BONE_RADIUS 12u
#define MATRIX_POS  48u
#define OBJ_FRAME   4u
#define OBJ_SPHERE  28u
#define OBJ_FLAGS   76u
#define BF_SIZE     192u     /* the original's frame */
#define BF_CENTRE   24u
#define BF_INVERSE  64u
#define BB_FN       0x0880B9B8u
void psp_func_0880B9B8(void){
    const uint32_t self = psp_cpu.r[R_A0];
    const uint32_t owner = hc_enter(BB_FN);
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA], frame = sp - BF_SIZE;
    psp_cpu.r[R_SP] = frame;
    for (uint32_t node = hc_r32(self + BB_NODES); node; node = hc_r32(node + BN_NEXT)) {
        const uint8_t *n = hc_map(node, 20u);
        const uint32_t first_object = hc_w(n, BN_OBJECT);
        psp_cpu.r[R_A0] = hc_r32(first_object + OBJ_FRAME);
        hc_call(psp_func_08976CA0, 0x0880BA2Cu, BB_FN);
        const uint32_t ltm = psp_cpu.r[R_V0];
        if (hc_r32(first_object + OBJ_FLAGS) & 2u) {
            psp_cpu.r[R_A0] = first_object;
            hc_call(psp_func_0895BA38, 0x0880BA48u, BB_FN);
        }
        const uint32_t object = hc_w(n, BN_OBJECT), flags = hc_r32(hc_w(n, BN_FLAGS));
        const int count = (int32_t)hc_w(n, BN_COUNT);
        const uint32_t bones = hc_w(n, BN_BONES);
        const uint8_t *b = hc_map(bones, count > 0 ? (uint32_t)count * BONE_SIZE : 4u);
        const uint8_t *m = hc_map(hc_w(b, 0u) + MATRIX_POS, 12u);
        float min_x = hc_f(m, 0u), min_y = hc_f(m, 4u), min_z = hc_f(m, 8u);
        float max_x = min_x, max_y = min_y, max_z = min_z;
        for (int i = 0; i < count; i++, b += BONE_SIZE) {
            m = hc_map(hc_w(b, 0u) + MATRIX_POS, 12u);
            const float x = hc_f(m, 0u), y = hc_f(m, 4u), z = hc_f(m, 8u), r = hc_f(b, BONE_RADIUS);
            const float lo_x = x - r, lo_y = y - r, lo_z = z - r, hi_x = x + r, hi_y = y + r, hi_z = z + r;
            if (!(min_x <= lo_x)) min_x = lo_x;
            if (!(min_y <= lo_y)) min_y = lo_y;
            if (!(min_z <= lo_z)) min_z = lo_z;
            if (max_x < hi_x) max_x = hi_x;
            if (max_y < hi_y) max_y = hi_y;
            if (max_z < hi_z) max_z = hi_z;
        }
        float c[3] = { (min_x + max_x) * 0.5f, (min_y + max_y) * 0.5f, (min_z + max_z) * 0.5f };
        const float e_x = max_x - c[0], e_y = max_y - c[1], e_z = max_z - c[2];
        const float radius = __builtin_sqrtf(e_x * e_x + e_y * e_y + e_z * e_z);
        if (!(flags & 0x4000u)) {   /* into the frame's space, through a guest buffer: 089962C8 takes it there */
            uint8_t *point = hc_map_w(frame + BF_CENTRE, 12u);
            memcpy(point, c, 12);
            psp_mem_mark_write(frame + BF_CENTRE, 12u);
            psp_cpu.r[R_A0] = frame + BF_INVERSE; psp_cpu.r[R_A1] = ltm;
            hc_call(psp_func_08991E84, 0x0880BBE8u, BB_FN);
            psp_cpu.r[R_A0] = frame + BF_CENTRE; psp_cpu.r[R_A1] = frame + BF_CENTRE; psp_cpu.r[R_A2] = frame + BF_INVERSE;
            hc_call(psp_func_089962C8, 0x0880BBF8u, BB_FN);
            memcpy(c, point, 12);
        }
        const float scale = hc_f(hc_map(self, 8u), BB_SCALE);
        uint8_t *sphere = hc_map_w(object + OBJ_SPHERE, 16u);
        memcpy(sphere, c, 12);
        hc_sf(sphere, 12u, radius * scale);
        psp_mem_mark_write(object + OBJ_SPHERE, 16u);
    }
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra;
    sho_prof_fn = owner;
}
#else
void psp_func_0880B9B8(void){ native_reference_0880B9B8(); }
#endif

/* ---- 08876A2C ------------------------------------------------------------------- */
#if SHO_FIX_HOT_TRIGGER
#define G_MSG_A      0x08D8ADF8u   /* the two messages that set and clear +0xD5 */
#define G_MSG_B      0x08D8B0E0u
#define TR_TARGET    0xC0u
#define TR_ENABLE    0xC4u
#define TR_DISABLE   0xCCu
#define TR_LISTEN    0xD8u         /* -> the message it forwards */
#define TR_SIZE      0xDCu
void sho_trigger_on_message(uint32_t self, uint32_t msg){   /* msgbus native entry */
    const uint32_t owner = hc_enter(0x08876A2Cu);
    const uint8_t *t = hc_rd(self, TR_SIZE), *m = hc_rd(msg, 8u);
    if (t && m) {
        const uint32_t id = hc_w(m, 0u), listen = hc_w(t, TR_LISTEN);
        const int forward = listen && id == hc_r32(listen) && hc_w(t, TR_TARGET) && hc_w(m, 4u);
        if (!forward && id != hc_w(t, TR_ENABLE) && id != hc_w(t, TR_DISABLE) && id != hc_r32(G_MSG_A) && id != hc_r32(G_MSG_B)) {
            sho_prof_fn = owner;
            return;
        }
    }
    hc_trigger_ref++;
    psp_cpu.r[R_A0] = self; psp_cpu.r[R_A1] = msg;
    native_reference_08876A2C();
    sho_prof_fn = owner;
}
void psp_func_08876A2C(void){ sho_trigger_on_message(psp_cpu.r[R_A0], psp_cpu.r[R_A1]); }
#else
void psp_func_08876A2C(void){ native_reference_08876A2C(); }
#endif

/* ---- 088746DC ------------------------------------------------------------------- */
#if SHO_FIX_HOT_PLANE_TRIGGER
#define PT_WORLD     0x38u         /* -> frame-like block, position at +0x40 */
#define PT_LISTEN    0x40u         /* -> the message carrying a position */
#define PT_LAST_A    0x54u         /* last signed distances to the two planes */
#define PT_LAST_B    0x58u
#define PT_READY     0x5Cu
#define PT_ARMED_B   0x5Du
#define PT_ARMED_A   0x5Eu
#define PT_ORIGIN_A  0x60u
#define PT_ORIGIN_B  0x6Cu
#define PT_NORMAL_A  0x78u
#define PT_NORMAL_B  0x84u
#define PT_AXIS_U    0x90u
#define PT_AXIS_V    0x9Cu
#define PT_HALF_U    0xA8u
#define PT_HALF_V    0xACu
#define PT_ENABLE    0xB0u
#define PT_DISABLE   0xB8u
#define PT_ON        0xC0u
#define PT_SIZE      0xC4u
static inline float hc_plane(const uint8_t *t, uint32_t origin, uint32_t normal, hc_v3 p){
    return ((p.x - hc_f(t, origin)) * hc_f(t, normal) + (p.y - hc_f(t, origin + 4u)) * hc_f(t, normal + 4u)) + (p.z - hc_f(t, origin + 8u)) * hc_f(t, normal + 8u);
}
void sho_plane_trigger_on_message(uint32_t self, uint32_t msg){   /* msgbus native entry */
    const uint32_t owner = hc_enter(0x088746DCu);
    const uint8_t *t = hc_rd(self, PT_SIZE), *m = hc_rd(msg, 8u);
    if (!t || !m) goto original;
    const uint32_t id = hc_w(m, 0u), listen = hc_w(t, PT_LISTEN), carried = hc_w(m, 4u);
    if (listen && id == hc_r32(listen) && carried) {
        const uint8_t *pos = hc_rd(carried + 4u, 12u);
        const uint8_t *owner_pos = hc_rd(hc_w(t, PT_WORLD) + 64u, 12u);
        uint8_t *state = psp_mem_ptr(self + PT_LAST_A, PT_READY + 1u - PT_LAST_A);
        if (!pos || !owner_pos || !state) goto original;
        const hc_v3 p = hc_load(pos);
        const float a = hc_plane(t, PT_ORIGIN_A, PT_NORMAL_A, p), b = hc_plane(t, PT_ORIGIN_B, PT_NORMAL_B, p);
        if (t[PT_ON] && t[PT_READY]) {
            const hc_v3 c = hc_load(owner_pos);
            const float x = p.x - c.x, y = p.y - c.y, z = p.z - c.z;
            const float u = (x * hc_f(t, PT_AXIS_U) + y * hc_f(t, PT_AXIS_U + 4u)) + z * hc_f(t, PT_AXIS_U + 8u);
            const float v = (x * hc_f(t, PT_AXIS_V) + y * hc_f(t, PT_AXIS_V + 4u)) + z * hc_f(t, PT_AXIS_V + 8u);
            const float half_u = hc_f(t, PT_HALF_U), half_v = hc_f(t, PT_HALF_V);
            if (v < half_v && !(v <= -half_v) && u < half_u && !(u <= -half_u)) {
                /* inside the box: does this step arm a side, or fire one? */
                const float last_a = hc_f(t, PT_LAST_A), last_b = hc_f(t, PT_LAST_B);
                const int arm = (!(last_a < 0.0f) && a < 0.0f) || (!(last_b < 0.0f) && b < 0.0f);
                const int fire = (t[PT_ARMED_B] && last_a < 0.0f && !(a < 0.0f)) || (t[PT_ARMED_A] && last_b < 0.0f && !(b < 0.0f));
                if (arm || fire) goto original;
            }
        } else {
            state[PT_READY - PT_LAST_A] = 1u;
        }
        hc_sf(state, 0u, a); hc_sf(state, 4u, b);
        psp_mem_mark_write(self + PT_LAST_A, PT_READY + 1u - PT_LAST_A);
    }
    if (id == hc_w(t, PT_ENABLE) || id == hc_w(t, PT_DISABLE)) {
        uint8_t *on = psp_mem_ptr(self + PT_ON, 1u);
        if (on) {
            if (id == hc_w(t, PT_ENABLE)) *on = 1u;
            if (id == hc_w(t, PT_DISABLE)) *on = 0u;
            psp_mem_mark_write(self + PT_ON, 1u);
        }
    }
    sho_prof_fn = owner;
    return;
original:
    hc_plane_ref++;
    psp_cpu.r[R_A0] = self; psp_cpu.r[R_A1] = msg;
    native_reference_088746DC();
    sho_prof_fn = owner;
}
void psp_func_088746DC(void){ sho_plane_trigger_on_message(psp_cpu.r[R_A0], psp_cpu.r[R_A1]); }
#else
void psp_func_088746DC(void){ native_reference_088746DC(); }
#endif

/* ---- 088DFA74 ------------------------------------------------------------------- */
#if SHO_FIX_HOT_MATERIAL_ANIM
/* The animation block, as words: */
#define MA_SINGLE_COUNT  0u     /* animations of one or two values */
#define MA_COUNT         4u     /* material animations */
#define MA_SINGLE_FIXED  8u     /* their objects when +56 is set; otherwise the array */
#define MA_SINGLE_SETS   12u    /* of pointers at +12, selected by +48 */
#define MA_FIXED         20u    /* and the same for the materials: +20, +24, +52 */
#define MA_SETS          24u
#define MA_FIRST         36u    /* the values they write into */
#define MA_SECOND        40u
#define MA_RECORDS       44u
#define MA_SINGLE_SET    48u
#define MA_SET           52u
#define MA_USE_FIXED     56u
#define MA_SIZE          60u
#define AN_VALUES        36u    /* in an animation object */
#define AN_KIND          44u
#define AN_APPLY         60u
#define AN_KEY           76u
#define MA_FN            0x088DFA74u
#if SHO_FIX_GAMEFX && SHO_FIX_GAMEFX_COLOUR
/* trunc.w.s, of which the store keeps the low byte */
static inline uint32_t fx_byte(float v){
    return (v >= 0.0f && v < 2147483648.0f ? (uint32_t)(int32_t)v : psp_f32_to_i32(v, PSP_RM_RZ)) & 0xFFu;
}
/* 088E3DF0: the four values of a colour key (+8) as bytes into the material's colour
 * (+4). It reads all four before the first store. 0: not mapped, the original runs. */
static inline int fx_colour(uint32_t material, uint32_t key){
    const uint8_t *k = hc_rd(key + 8u, 16u);
    uint8_t *o = psp_mem_ptr(material + 4u, 4u);
    if (!k || !o) return 0;
    uint8_t c[4];
    for (uint32_t i = 0; i < 4u; i++) c[i] = (uint8_t)fx_byte(hc_f(k, 4u * i) * 255.0f + 0.5f);
    memcpy(o, c, 4);
    psp_mem_mark_write(material + 4u, 4u);
    return 1;
}
#endif
static inline void hc_apply(uint32_t apply, uint32_t a0, uint32_t a1, uint32_t return_pc){
#if SHO_FIX_GAMEFX && SHO_FIX_GAMEFX_COLOUR
    if (apply == 0x088E3DF0u && fx_colour(a0, a1)) return;
#endif
    psp_cpu.r[R_A0] = a0; psp_cpu.r[R_A1] = a1;
    hc_jump(apply, return_pc, MA_FN);
}
/* 088DFA74 on a block already found. sp: the caller's, the frame is taken here. */
static uint32_t hc_material_anim(const uint8_t *p){
    const uint32_t sp = psp_cpu.r[R_SP];
    psp_cpu.r[R_SP] = sp - 32u;
    uint32_t changed = 0;
    for (int32_t i = 0; i < (int32_t)hc_w(p, MA_COUNT); i++) {
        const uint32_t list = hc_w(p, MA_USE_FIXED) ? hc_w(p, MA_FIXED) : hc_w(p, MA_SETS + 4u * hc_w(p, MA_SET));
        const uint32_t anim = hc_r32(list + 4u * (uint32_t)i);
        if (!anim || anim + AN_KEY == 0u) continue;
        const uint32_t record = hc_r32(hc_w(p, MA_RECORDS) + 4u * (uint32_t)i);
        const uint32_t before = hc_r32(record + 4u);
        hc_apply(hc_r32(anim + AN_APPLY), record, anim + AN_KEY, 0x088DFB30u);
        if (hc_r32(record + 4u) != before) changed = 1u;
    }
    for (int32_t i = 0; i < (int32_t)hc_w(p, MA_SINGLE_COUNT); i++) {
        const uint32_t list = hc_w(p, MA_USE_FIXED) ? hc_w(p, MA_SINGLE_FIXED) : hc_w(p, MA_SINGLE_SETS + 4u * hc_w(p, MA_SINGLE_SET));
        const uint32_t anim = hc_r32(list + 4u * (uint32_t)i);
        if (!anim) continue;
        const int32_t kind = (int32_t)hc_r32(anim + AN_KIND);
        if (kind <= 0 || kind >= 3) continue;
        uint32_t key = anim + AN_KEY;
        const uint32_t first = hc_r32(hc_w(p, MA_FIRST) + 4u * (uint32_t)i);
        if (key && first) hc_apply(hc_r32(anim + AN_APPLY), first, key, kind == 1 ? 0x088DFC00u : 0x088DFC34u);
        if (kind == 2) {
            const uint32_t second = hc_r32(hc_w(p, MA_SECOND) + 4u * (uint32_t)i);
            key += hc_r32(anim + AN_VALUES);
            if (key && second) hc_apply(hc_r32(anim + AN_APPLY), second, key, 0x088DFC60u);
        }
    }
    psp_cpu.r[R_SP] = sp;
    return changed;
}
/* 088E03AC, then the block: 0 with *block NULL means "none", -1 that it is not mapped */
static inline int hc_anim_block(uint32_t atomic, const uint8_t **block){
    *block = NULL;
    if (!atomic) return 0;
    const uint32_t b = hc_r32(atomic + hc_r32(G_ATOMIC_EXT) + 20u);
    if (!b) return 0;
    *block = hc_rd(b, MA_SIZE);
    return *block ? 0 : -1;
}
void psp_func_088DFA74(void){
    const uint32_t atomic = psp_cpu.r[R_A0];
    const uint32_t owner = hc_enter(MA_FN);
    const uint8_t *p;
    if (hc_anim_block(atomic, &p) < 0) {
        hc_anim_ref++;
        native_reference_088DFA74();
    } else {
        const uint32_t ra = psp_cpu.r[R_RA];
        psp_cpu.r[R_V0] = p ? hc_material_anim(p) : 0u;
        psp_cpu.r[R_RA] = ra;
    }
    sho_prof_fn = owner;
}
#else
void psp_func_088DFA74(void){ native_reference_088DFA74(); }
#endif

/* ---- 088E0B3C ------------------------------------------------------------------- */
#if SHO_FIX_HOT_ATOMIC_RENDER
#define AT_GEOMETRY     0x18u
#define AT_DRAWN        0x1Cu    /* in the game's block */
#define GE_MATERIALS    0x20u
#define GE_MATERIAL_N   0x24u
#define MT_ALPHA        7u       /* alpha of the material's colour */
#define AR_FN           0x088E0B3Cu
/* 088E0890 + 088E08C4: a transparent material on an atomic with materials */
static inline int hc_transparent(uint32_t atomic){
    const uint32_t g = hc_r32(atomic + AT_GEOMETRY);
    if (!g || !hc_r32(g + hc_r32(G_GEOM_EXT))) return 0;
    const uint8_t *geometry = hc_rd(g + GE_MATERIALS, 8u);
    const int count = geometry ? (int32_t)hc_w(geometry, 4u) : 0;
    if (count <= 0) return 0;
    const uint8_t *m = hc_map(hc_w(geometry, 0u), (uint32_t)count * 4u);
    for (int i = 0; i < count; i++, m += 4)
        if (hc_r8(hc_w(m, 0u) + MT_ALPHA) != 255u) return 1;
    return 0;
}
void psp_func_088E0B3C(void){
    const uint32_t atomic = psp_cpu.r[R_A0];
    const uint32_t owner = hc_enter(AR_FN);
    if (!atomic) {
        native_reference_088E0B3C();
        sho_prof_fn = owner;
        return;
    }
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA], frame = sp - 16u;
    psp_cpu.r[R_SP] = frame;
    if (hc_transparent(atomic)) {
        {   /* vrw167: pushes while the street's fog-mask sectors pass runs (vrw_game_fog.inc, must stay 0) */
            extern volatile int sho_vrw_maskwalk_live __attribute__((weak)); extern volatile uint64_t sho_vrw_maskwalk_pushes __attribute__((weak));
            if (&sho_vrw_maskwalk_live && sho_vrw_maskwalk_live && &sho_vrw_maskwalk_pushes) sho_vrw_maskwalk_pushes++;
        }
        psp_cpu.r[R_A0] = atomic;
        hc_call(psp_func_088E0400, 0x088E0B8Cu, AR_FN);
    } else {
        psp_cpu.r[R_A0] = atomic;
        hc_call(psp_func_088DFA74, 0x088E0B74u, AR_FN);
        const uint32_t device = hc_r32(G_RW_DEVICE);
        psp_cpu.r[R_A0] = RS_CULL_MODE; psp_cpu.r[R_A1] = frame;
        hc_jump(hc_r32(device + RW_STATE_GET), 0x088E0BB4u, AR_FN);
        psp_cpu.r[R_A0] = RS_CULL_MODE; psp_cpu.r[R_A1] = 1u;
        hc_jump(hc_r32(device + RW_STATE_SET), 0x088E0BC8u, AR_FN);
        const uint32_t block = atomic + hc_r32(G_ATOMIC_EXT);
        psp_cpu.r[R_A0] = atomic;
        hc_jump(hc_r32(G_ATOMIC_DRAW), 0x088E0A74u, AR_FN);
        psp_write8(block + AT_DRAWN, 1u);
        psp_cpu.r[R_A0] = RS_CULL_MODE; psp_cpu.r[R_A1] = hc_r32(frame);
        hc_jump(hc_r32(hc_r32(G_RW_DEVICE) + RW_STATE_SET), 0x088E0BE8u, AR_FN);
        psp_cpu.r[R_V0] = atomic;
    }
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra;
    sho_prof_fn = owner;
}
#else
void psp_func_088E0B3C(void){ native_reference_088E0B3C(); }
#endif

/* ---- SHO_FIX_GAMEFX: effects near monsters ------------------------------------------
 * SHO_FIX_GAMEFX (default 0): nothing below exists and the code is commit 9847d3b. It is
 * set per file, the same value in hot_c_native.c, stage_diag.c, static_model_native.c.
 * What it replaces, sampler share of slots 21 + 11 together (run-chain6, town):
 *   SHO_FIX_GAMEFX_TICK      0886A1AC tick branch, 08869E70, 0886982C, 088F1EF4   ~2.2%
 *   SHO_FIX_GAMEFX_ATTACH    088694A0, the effect's matrix (needs TICK)           ~1.8%
 *   SHO_FIX_GAMEFX_MATERIAL  088E0124 with 0895AFEC, 088E00E0, 088E03AC, 088DFFF8:
 *                            advance of an effect's material animations (needs TICK) ~4%
 *   SHO_FIX_GAMEFX_SORT      088E0F1C + 088E0E9C, the sorted transparent list     ~1.7%
 *   SHO_FIX_GAMEFX_DRAW      088E0D2C, one entry of that list                     ~1.4%
 *   SHO_FIX_GAMEFX_COLOUR    088E3DF0, colour key into a material                 ~1.7%
 *   SHO_FIX_GAMEFX_CLIPMAT   0896F998, the clip matrix of a static model          ~2.1%
 * No generated code changes: 0886A1AC and 088E1034 are already renamed for stage_diag.c,
 * whose wrappers call sho_gfx_* here; everything else is reached from these two, and the
 * generated entries stay for their other callers. 0 in a switch calls the generated entry.
 *
 * Fallbacks that run the generated function whole, before anything changed: an effect
 * slot with a scale callback (+0x48: it may rewrite what the slot holds) or without a
 * model (+4: the shape-only effects); any message but the tick. */
#if SHO_FIX_GAMEFX
#ifndef SHO_FIX_GAMEFX_TICK
#define SHO_FIX_GAMEFX_TICK 1
#endif
#ifndef SHO_FIX_GAMEFX_ATTACH
#define SHO_FIX_GAMEFX_ATTACH 1
#endif
#ifndef SHO_FIX_GAMEFX_MATERIAL
#define SHO_FIX_GAMEFX_MATERIAL 1
#endif
#ifndef SHO_FIX_GAMEFX_SORT
#define SHO_FIX_GAMEFX_SORT 1
#endif
#ifndef SHO_FIX_GAMEFX_DRAW
#define SHO_FIX_GAMEFX_DRAW 1
#endif
#ifndef SHO_FIX_GAMEFX_CLIPMAT
#define SHO_FIX_GAMEFX_CLIPMAT 1
#endif
/* SHO_FIX_FXCULL (fxcost, 2026-11-07; default 0: the code is b67eead). Needs GAMEFX_TICK.
 *   SHO_FIX_FXCULL_SCALE  a slot with a scale callback (+0x48) takes the native tick too.
 *     0886982C's start is done as the generated code does it: the prologue's spills and
 *     registers, 1.0 at frame+0, the callback with a0 = frame, a1 = +0x5C, a2 = itself,
 *     then step = scale * dt by psp_fmul. If the callback left the slot without a model,
 *     the generated code goes on from 0886989C (psp_at_0886989C) in that exact state.
 *     Before: 86% of slots (PERF GAMEFX on store1) ran the generated 0886982C, 088694A0,
 *     088E0124 > 0895AFEC > 088E00E0 > 088DFFF8; the shape-only slots (no model) still do.
 *   SHO_FIX_FXCULL_STAT   every 4096 ticks one line, slots by path and the time of the
 *     tick's parts, from every 16th slot (9 clock reads each):
 *     PERF FXCOST ticks= plain= scale= guest= resumed= bones= sampled= us/slot scale= attach=
 *       material= particles= advance= pose= billboards= rest= total= guest_sampled= guest_us=
 *     The game reads none of it. */
#ifndef SHO_FIX_FXCULL
#define SHO_FIX_FXCULL 1
#endif
#if SHO_FIX_FXCULL && SHO_FIX_GAMEFX_TICK
#ifndef SHO_FIX_FXCULL_SCALE
#define SHO_FIX_FXCULL_SCALE 1
#endif
#ifndef SHO_FIX_FXCULL_STAT
#define SHO_FIX_FXCULL_STAT 1
#endif
#else
#undef SHO_FIX_FXCULL_SCALE
#undef SHO_FIX_FXCULL_STAT
#define SHO_FIX_FXCULL_SCALE 0
#define SHO_FIX_FXCULL_STAT 0
#endif
void native_reference_0886A1AC(void), native_reference_088E1034(void);
void psp_func_0886982C(void), psp_func_088694A0(void), psp_func_088E0124(void), psp_func_088DFFF8(void);
void psp_func_08976EFC(void), psp_func_088F1E24(void), psp_func_08945DDC(void), psp_func_0894A5E4(void);
void psp_func_088E31AC(void), psp_func_08945C44(void), psp_func_088DFFCC(void), psp_func_08869CB0(void);
void psp_func_08991F8C(void), psp_func_0899324C(void), psp_func_0880B9B8(void);
void psp_func_088E0F1C(void), psp_func_088E0D2C(void), psp_func_088F3124(void), psp_func_088F31D8(void), psp_func_088610CC(void);
void psp_func_0896F998(void);

static uint64_t fx_ticks, fx_slots_native, fx_slots_guest;
static inline float fx_rf(uint32_t a){ const uint32_t v = hc_r32(a); float f; memcpy(&f, &v, 4); return f; }

#if SHO_FIX_GAMEFX_TICK
/* An effect slot, 0x6C bytes; the manager has 96 of them at +0x3C0C. */
#define FS_MODEL     4u      /* its clump */
#define FS_HIERARCHY 8u
#define FS_BOUNDS    12u
#define FS_ANIMATED  16u
#define FS_PARTICLES 32u
#define FS_MODES     36u     /* array of 4 bytes per mode: +4 how it attaches, +5 the bone */
#define FS_MODE      40u     /* byte */
#define FS_DONE      44u
#define FS_HELD      48u
#define FS_FLAGS     52u     /* halfword */
#define FS_ANCHOR    56u     /* a matrix, or what the frozen attachment holds */
#define FS_FIXED     60u     /* a matrix taken as it is */
#define FS_GET_FRAME 64u     /* callbacks */
#define FS_GET_BONE  68u
#define FS_SCALE     72u
#define FS_ON_END    76u
#define FS_VALID     80u
#define FS_USER      92u
#define FS_SIZE      96u
#define FM_ACTIVE    0x6490u
#define FM_SLOTS     0x3C0Cu
#define FM_STRIDE    0x6Cu
#define G_TICK_MSG   0x08D8B0D8u
#define G_WORLD      0x08D8BF40u   /* 088DB798's answer */
#define G_RUNNING    0x089F7A90u   /* 08911CA8's answer */
#define TK_FN        0x0886A1ACu
#define SL_FN        0x0886982Cu

/* 088694A0: the matrix that places the effect, into out. 1 when there is one. */
#if SHO_FIX_GAMEFX_ATTACH
#define AT_FN        0x088694A0u
#define AT_BONE      0u      /* in the frame: matrices the callbacks fill */
#define AT_BASE      64u
#define AT_COPY      128u
#define AT_AXIS      192u
#define AT_TURN      208u
static inline void fx_cb3(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t return_pc){
    psp_cpu.r[R_A0] = a0; psp_cpu.r[R_A1] = a1; psp_cpu.r[R_A2] = a2;
    hc_jump(fn, return_pc, AT_FN);
}
/* 08991F8C and 0899324C: out, in, how */
static inline void fx_mat(void (*fn)(void), uint32_t a0, uint32_t a1, uint32_t a2, uint32_t return_pc){
    psp_cpu.r[R_A0] = a0; psp_cpu.r[R_A1] = a1; psp_cpu.r[R_A2] = a2;
    hc_call(fn, return_pc, AT_FN);
}
static inline void fx_neg3(uint8_t *p){
    for (uint32_t i = 0; i < 12u; i += 4u) hc_sf(p, i, psp_fneg_cop1(hc_f(p, i)));
}
static uint32_t fx_attach_body(uint32_t slot, uint32_t out, uint32_t frame){
    const uint8_t *s = hc_map(slot, FS_SIZE);
    const uint32_t modes = hc_w(s, FS_MODES);
    const uint32_t how = hc_r8(modes + s[FS_MODE] * 4u + 4u);
    if (how == 3u || how == 4u || !hc_w(s, FS_MODEL)) return 0u;
    const uint32_t fixed = hc_w(s, FS_FIXED);
    if (fixed) {
        memcpy(hc_map_w(out, 64u), hc_map(fixed, 64u), 64u);
        psp_mem_mark_write(out, 64u);
        return 1u;
    }
    if (!hc_w(s, FS_GET_FRAME)) return 0u;
    if (hc_w(s, FS_VALID)) {
        psp_cpu.r[R_A0] = hc_w(s, FS_USER);
        hc_jump(hc_w(s, FS_VALID), 0x088695C4u, AT_FN);
        if (!psp_cpu.r[R_V0]) { psp_write32(slot + FS_DONE, 1u); return 0u; }
    }
    uint32_t bone = hc_r8(modes + s[FS_MODE] * 4u + 5u);
    if (bone == 0xFFu) bone = 9999u;
    psp_cpu.r[R_A0] = frame + AT_BASE; psp_cpu.r[R_A1] = hc_w(s, FS_USER);
    hc_jump(hc_w(s, FS_GET_FRAME), 0x08869614u, AT_FN);
    if (how == 0u) {
        fx_cb3(hc_w(s, FS_GET_BONE), bone, frame + AT_BONE, hc_w(s, FS_USER), 0x08869638u);
        fx_mat(psp_func_08991F8C, out, frame + AT_BONE, 0u, 0x08869648u);
        fx_mat(psp_func_08991F8C, out, frame + AT_BASE, 2u, 0x08869658u);
    } else if (how == 1u) {
        fx_cb3(hc_w(s, FS_GET_BONE), bone, frame + AT_BONE, hc_w(s, FS_USER), 0x0886967Cu);
        /* the bone's matrix turned about its own position */
        uint8_t *f = hc_map_w(frame, 256u);
        memcpy(f + AT_COPY, f + AT_BONE, 64u);
        memcpy(f + AT_AXIS, f + AT_COPY + 48u, 12u);
        fx_neg3(f + AT_AXIS);
        memset(f + AT_COPY + 48u, 0, 12u);
        psp_mem_mark_write(frame + AT_COPY, 96u);
        fx_mat(psp_func_0899324C, frame + AT_TURN, frame + AT_AXIS, 0u, 0x0886974Cu);
        fx_mat(psp_func_08991F8C, frame + AT_TURN, frame + AT_COPY, 2u, 0x0886975Cu);
        f = hc_map_w(frame + AT_AXIS, 12u);
        fx_neg3(f);
        psp_mem_mark_write(frame + AT_AXIS, 12u);
        fx_mat(psp_func_0899324C, frame + AT_TURN, frame + AT_AXIS, 2u, 0x08869790u);
        fx_mat(psp_func_08991F8C, out, frame + AT_TURN, 0u, 0x088697A0u);
        fx_mat(psp_func_08991F8C, out, frame + AT_BASE, 2u, 0x088697B0u);
    } else {
        const uint32_t flags = (uint32_t)psp_read16(slot + FS_FLAGS);
        if (flags & 6u) {
            psp_cpu.r[R_A0] = hc_w(s, FS_ANCHOR); psp_cpu.r[R_A1] = hc_w(s, FS_USER);
            hc_jump(hc_w(s, FS_GET_FRAME), 0x088697E8u, AT_FN);
            psp_write16(slot + FS_FLAGS, (uint16_t)(psp_read16(slot + FS_FLAGS) & 0xFFFDu));
        }
        fx_mat(psp_func_08991F8C, out, hc_w(s, FS_ANCHOR), 0u, 0x08869808u);
    }
    return 1u;
}
static inline uint32_t fx_attach(uint32_t manager, uint32_t slot, uint32_t out){
    (void)manager;
    const uint32_t owner = hc_enter(AT_FN);
    const uint32_t sp = psp_cpu.r[R_SP], frame = sp - 304u;
    psp_cpu.r[R_SP] = frame;
    const uint32_t r = fx_attach_body(slot, out, frame);
    psp_cpu.r[R_SP] = sp;
    psp_cpu.r[R_V0] = r;
    sho_prof_fn = owner;
    return r;
}
#else
static inline uint32_t fx_attach(uint32_t manager, uint32_t slot, uint32_t out){
    psp_cpu.r[R_A0] = manager; psp_cpu.r[R_A1] = slot; psp_cpu.r[R_A2] = out;
    hc_call(psp_func_088694A0, 0x088698D8u, SL_FN);
    return psp_cpu.r[R_V0];
}
#endif

/* 088E0124: one step of the material animations of every atomic of a clump. */
#if SHO_FIX_GAMEFX_MATERIAL
#define MW_FN  0x088E0124u
/* 088DFFF8 on a block already found. The counts are read once, the lists every time:
 * an animation's event is game code. */
static inline void fx_material_block(uint32_t block, const uint8_t *p, float step){
    const int32_t many = (int32_t)hc_w(p, MA_COUNT);
    for (int32_t i = 0; i < many; i++) {
        const uint32_t list = hc_r32(block + 4u * hc_w(p, MA_SET) + MA_SETS);
        const uint32_t anim = hc_r32(list + 4u * (uint32_t)i);
        if (!anim) continue;
        psp_cpu.r[R_A0] = anim; psp_cpu.f[12] = step;
        hc_call(psp_func_08945DDC, 0x088E0064u, MW_FN);
    }
    const int32_t single = (int32_t)hc_w(p, MA_SINGLE_COUNT);
    for (int32_t i = 0; i < single; i++) {
        const uint32_t list = hc_r32(block + 4u * hc_w(p, MA_SINGLE_SET) + MA_SINGLE_SETS);
        const uint32_t anim = hc_r32(list + 4u * (uint32_t)i);
        if (!anim) continue;
        psp_cpu.r[R_A0] = anim; psp_cpu.f[12] = step;
        hc_call(psp_func_08945DDC, 0x088E00B0u, MW_FN);
    }
}
static inline void fx_material(uint32_t clump, float dt){
    if (!clump) return;
    const uint32_t owner = hc_enter(MW_FN);
    const float step = dt < 0.0f ? 0.02f : dt <= 2.0f ? dt : 2.0f;
    const uint32_t sp = psp_cpu.r[R_SP], head = clump + 8u;
    /* the frames of 088E0124, 0895AFEC, 088E00E0, 088DFFF8 */
    psp_cpu.r[R_SP] = sp - 96u;
    for (uint32_t link = hc_r32(head); link != head; ) {
        const uint32_t atomic = link - 64u;
        link = hc_r32(link);
        if (!atomic) break;
        const uint32_t block = hc_r32(atomic + hc_r32(G_ATOMIC_EXT) + 20u);
        if (!block) continue;
        const uint8_t *p = hc_rd(block, MA_SIZE);
        if (p) fx_material_block(block, p, step);
        else {
            psp_cpu.r[R_A0] = atomic; psp_cpu.f[12] = step;
            hc_call(psp_func_088DFFF8, 0x088E0110u, MW_FN);
        }
    }
    psp_cpu.r[R_SP] = sp;
    psp_cpu.r[R_V0] = clump;
    sho_prof_fn = owner;
}
#else
static inline void fx_material(uint32_t clump, float dt){
    psp_cpu.r[R_A0] = clump; psp_cpu.f[12] = dt;
    hc_call(psp_func_088E0124, 0x088698FCu, SL_FN);
}
#endif

static inline void fx_billboards(const uint8_t *s, uint32_t camera, uint32_t return_pc){
    psp_cpu.r[R_A0] = hc_r32(hc_w(s, FS_MODEL) + 4u); psp_cpu.r[R_A1] = camera;
    hc_call(psp_func_088E31AC, return_pc, SL_FN);
}

#if SHO_FIX_FXCULL_STAT
uint64_t sho_pool_us(void);
enum { FC_SCALE, FC_ATTACH, FC_MATERIAL, FC_PARTICLES, FC_ADVANCE, FC_POSE, FC_BILLBOARDS, FC_REST, FC_PARTS };
static uint64_t fc_plain, fc_scale, fc_resumed, fc_bones, fc_samples, fc_us[FC_PARTS], fc_guest_samples, fc_guest_us;
static unsigned fc_pick, fc_guest_pick;
static int fc_on;           /* this slot is timed */
static uint64_t fc_last;
static inline void fc_start(void){ fc_on = !(fc_pick++ & 15u); if (fc_on) { fc_samples++; fc_last = sho_pool_us(); } }
static inline void fc_mark(unsigned part){
    if (!fc_on) return;
    const uint64_t now = sho_pool_us();
    fc_us[part] += now - fc_last; fc_last = now;
}
static void fc_report(uint64_t ticks){
    const double n = fc_samples ? (double)fc_samples : 1.0;
    uint64_t total = 0;
    for (unsigned k = 0; k < FC_PARTS; k++) total += fc_us[k];
    fprintf(stderr, "PERF FXCOST ticks=%llu plain=%llu scale=%llu guest=%llu resumed=%llu bones=%llu sampled=%llu us/slot scale=%.1f attach=%.1f material=%.1f "
        "particles=%.1f advance=%.1f pose=%.1f billboards=%.1f rest=%.1f total=%.1f guest_sampled=%llu guest_us=%.1f\n",
        (unsigned long long)ticks, (unsigned long long)fc_plain, (unsigned long long)fc_scale, (unsigned long long)fx_slots_guest,
        (unsigned long long)fc_resumed, (unsigned long long)fc_bones, (unsigned long long)fc_samples,
        fc_us[FC_SCALE] / n, fc_us[FC_ATTACH] / n, fc_us[FC_MATERIAL] / n, fc_us[FC_PARTICLES] / n, fc_us[FC_ADVANCE] / n,
        fc_us[FC_POSE] / n, fc_us[FC_BILLBOARDS] / n, fc_us[FC_REST] / n, total / n,
        (unsigned long long)fc_guest_samples, fc_guest_samples ? (double)fc_guest_us / (double)fc_guest_samples : 0.0);
}
#define FC_START() fc_start()
#define FC_MARK(part) fc_mark(part)
#else
#define FC_START() ((void)0)
#define FC_MARK(part) ((void)0)
#endif

#if SHO_FIX_FXCULL_SCALE
void psp_at_0886989C(void);
#define SC_RETURN 0x08869F28u   /* 08869E70's jal of 0886982C */
/* 0886982C up to the multiply at 088698A8 for a slot with a scale callback. The prologue's
 * spills (entry values: nothing native ran on them) and its registers, then the callback
 * as the jalr at 08869894 makes it. 1 with *step for the native tick, with the caller's
 * registers back; 0 when the callback took the model away: the generated code then ran
 * from 0886989C to its end, as it would have. */
static int fx_scale(uint32_t manager, uint32_t slot, uint32_t camera, float dt, uint32_t frame, uint32_t fn, float *step){
    uint32_t keep[8]; memcpy(keep, &psp_cpu.r[16], sizeof keep);
    const uint32_t keep_fp = psp_cpu.r[30];
    const float f20 = psp_cpu.f[20], f22 = psp_cpu.f[22], f24 = psp_cpu.f[24];
    uint8_t *f = hc_map_w(frame, 512u);
    for (unsigned i = 0; i < 8u; i++) hc_sw(f, 468u + 4u * i, keep[i]);   /* s0..s7 at 468..496 */
    hc_sw(f, 500u, keep_fp); hc_sw(f, 504u, SC_RETURN); hc_sw(f, 452u, camera);
    hc_sf(f, 456u, f20); hc_sf(f, 460u, f22); hc_sf(f, 464u, f24);
    hc_sf(f, 0u, 1.0f);
    psp_mem_mark_write(frame, 4u); psp_mem_mark_write(frame + 452u, 56u);
    psp_cpu.r[16] = manager; psp_cpu.r[23] = slot;
    psp_cpu.f[20] = dt; psp_cpu.f[22] = 1.0f; psp_cpu.f[24] = 0.0f;
    psp_cpu.r[R_A2] = fn; psp_cpu.r[R_A1] = hc_r32(slot + FS_USER); psp_cpu.r[R_A0] = frame;
    hc_jump(fn, 0x0886989Cu, SL_FN);
    const uint8_t *s = hc_rd(slot, FS_SIZE);
    if (!s || !hc_w(s, FS_MODEL)) {
#if SHO_FIX_FXCULL_STAT
        fc_resumed++;
#endif
        psp_cpu.r[R_SP] = frame;
        psp_cpu.r[R_RA] = 0x0886989Cu; psp_cpu.pc = 0x08869898u;
        psp_at_0886989C();
        return 0;
    }
    const float scale = hc_f(hc_map(frame, 4u), 0u);
    *step = psp_fmul(scale, dt);
    if (psp_fpu_trap_pending()) psp_unimplemented(0x088698A8u, "FPU exception");
    memcpy(&psp_cpu.r[16], keep, sizeof keep); psp_cpu.r[30] = keep_fp;
    psp_cpu.f[20] = f20; psp_cpu.f[22] = f22; psp_cpu.f[24] = f24;
    return 1;
}
#endif

/* 0886982C */
static void fx_slot(uint32_t manager, uint32_t slot, uint32_t camera, float dt){
    const uint8_t *s = hc_rd(slot, FS_SIZE);
#if SHO_FIX_FXCULL_SCALE
    if (!s || !hc_w(s, FS_MODEL)) {
#else
    if (!s || hc_w(s, FS_SCALE) || !hc_w(s, FS_MODEL)) {
#endif
        fx_slots_guest++;
#if SHO_FIX_FXCULL_STAT
        const int timed = !(fc_guest_pick++ & 15u);
        const uint64_t t0 = timed ? sho_pool_us() : 0u;
#endif
        psp_cpu.r[R_A0] = manager; psp_cpu.r[R_A1] = slot; psp_cpu.r[R_A2] = camera; psp_cpu.f[12] = dt;
        hc_call(psp_func_0886982C, 0x08869F28u, 0x08869E70u);
#if SHO_FIX_FXCULL_STAT
        if (timed) { fc_guest_us += sho_pool_us() - t0; fc_guest_samples++; }
#endif
        return;
    }
    fx_slots_native++;
    const uint32_t owner = hc_enter(SL_FN);
#if SHO_FIX_FXCULL_SCALE
    const uint32_t sp = psp_cpu.r[R_SP], frame = sp - 512u;
    psp_cpu.r[R_SP] = frame;
    FC_START();
    float step;
    const uint32_t scale_fn = hc_w(s, FS_SCALE);
    if (scale_fn) {
#if SHO_FIX_FXCULL_STAT
        fc_scale++;
#endif
        if (!fx_scale(manager, slot, camera, dt, frame, scale_fn, &step)) {
            FC_MARK(FC_REST);
            psp_cpu.r[R_SP] = sp;
            sho_prof_fn = owner;
            return;
        }
        s = hc_rd(slot, FS_SIZE);
    } else {
#if SHO_FIX_FXCULL_STAT
        fc_plain++;
#endif
        step = 1.0f * dt;
    }
    FC_MARK(FC_SCALE);
    const uint32_t model = hc_w(s, FS_MODEL);
#else
    const uint32_t sp = psp_cpu.r[R_SP], frame = sp - 512u, model = hc_w(s, FS_MODEL);
    psp_cpu.r[R_SP] = frame;
    const float step = 1.0f * dt;
    FC_START();
#if SHO_FIX_FXCULL_STAT
    fc_plain++;
#endif
#endif
    if (fx_attach(manager, slot, frame + 16u)) {
        psp_cpu.r[R_A0] = hc_r32(model + 4u); psp_cpu.r[R_A1] = frame + 16u; psp_cpu.r[R_A2] = 0u;
        hc_call(psp_func_08976EFC, 0x088698F0u, SL_FN);
    }
    FC_MARK(FC_ATTACH);
    fx_material(model, step);
    FC_MARK(FC_MATERIAL);
    const uint32_t particles = hc_w(s, FS_PARTICLES);
    if (particles) {   /* 088F1EF4: its frame, and the step twice */
        psp_cpu.r[R_SP] = frame - 16u;
        psp_cpu.r[R_A0] = particles; psp_cpu.f[12] = step; psp_cpu.f[13] = step;
        hc_call(psp_func_088F1E24, 0x088F1F04u, SL_FN);
        psp_cpu.r[R_SP] = frame;
    }
    FC_MARK(FC_PARTICLES);
    if (hc_w(s, FS_ANIMATED) && hc_w(s, FS_HIERARCHY)) {
        const uint32_t running = hc_r8(G_RUNNING);
        psp_cpu.r[R_V0] = running;
        if (running) {
            const float before = fx_rf(hc_r32(hc_w(s, FS_HIERARCHY) + 32u) + 4u);
            psp_cpu.r[R_A0] = hc_r32(hc_w(s, FS_HIERARCHY) + 32u); psp_cpu.f[12] = step;
            hc_call(psp_func_08945DDC, 0x08869BB4u, SL_FN);
            FC_MARK(FC_ADVANCE);
#if SHO_FIX_FXCULL_STAT
            fc_bones += hc_r32(hc_w(s, FS_HIERARCHY) + 4u);
#endif
            psp_cpu.r[R_A0] = hc_w(s, FS_HIERARCHY);
            hc_call(psp_func_0894A5E4, 0x08869BBCu, SL_FN);
            FC_MARK(FC_POSE);
            if (camera) fx_billboards(s, camera, 0x08869BD8u);
            FC_MARK(FC_BILLBOARDS);
            const uint32_t flags = (uint32_t)psp_read16(slot + FS_FLAGS), interpolator = hc_r32(hc_w(s, FS_HIERARCHY) + 32u);
            if (!(flags & 1u) && fx_rf(interpolator + 4u) < before) {
                if (flags & 0x10u) {   /* a loop: put the time back */
                    psp_write32(slot + FS_HELD, 1u);
                    psp_cpu.r[R_A0] = model; psp_cpu.f[12] = before;
                    hc_call(psp_func_088DFFCC, 0x08869C1Cu, SL_FN);
                    psp_cpu.r[R_A0] = hc_r32(hc_w(s, FS_HIERARCHY) + 32u); psp_cpu.f[12] = before;
                    hc_call(psp_func_08945C44, 0x08869C2Cu, SL_FN);
                    psp_cpu.r[R_A0] = hc_w(s, FS_HIERARCHY);
                    hc_call(psp_func_0894A5E4, 0x08869C34u, SL_FN);
                    if (camera) fx_billboards(s, camera, 0x08869C4Cu);
                } else {
                    psp_cpu.r[R_A0] = interpolator; psp_cpu.f[12] = 0.0f;
                    hc_call(psp_func_08945C44, 0x08869C5Cu, SL_FN);
                    psp_write32(slot + FS_DONE, 1u);
                }
            }
            const uint32_t bounds = hc_w(s, FS_BOUNDS);
            if (bounds) {
                psp_cpu.r[R_A0] = bounds;
                hc_call(psp_func_0880B9B8, 0x08869C74u, SL_FN);
            }
        }
    }
    FC_MARK(FC_REST);
    psp_cpu.r[R_SP] = sp;
    sho_prof_fn = owner;
}
/* SHO_FIX_FXNATIVE (F2, fx_native.h; default 1): each live slot goes to fx_native.c
 * first (the slot tick as Vita C); 0 there means nothing changed and fx_slot runs.
 * Weak: a build without fx_native.o runs fx_slot as before. */
#include "fx_native.h"
#if SHO_FIX_FXNATIVE
int sho_fxn_slot(uint32_t manager, uint32_t slot, uint32_t camera, float dt) __attribute__((weak));
void sho_fxn_tick_end(void) __attribute__((weak));
#endif
/* F2-MC (fx_mc/fx_mc.h; SHO_FIX_FXMC default 1): the slot loop below in phases, the
 * slot bodies over CPU0..CPU2 (sho_jobs). Every slot fx_mc does not tick itself comes
 * back here, on the game thread in slot order, through fx_serial_slot. Weak: a build
 * without fx_mc.o keeps the loop. */
#include "fx_mc/fx_mc.h"
#if SHO_FIX_FXMC
unsigned sho_fxmc_tick(uint32_t manager, uint32_t camera, float dt, sho_fxmc_serial_fn serial, uint32_t *done, unsigned max_done) __attribute__((weak));
static void fx_serial_slot(uint32_t manager, uint32_t slot, uint32_t camera, float dt){
#if SHO_FIX_FXNATIVE
    if (sho_fxn_slot && sho_fxn_slot(manager, slot, camera, dt)) return;
#endif
    fx_slot(manager, slot, camera, dt);
}
#endif
/* FX-END (fx_end_mc/fx_end_mc.h; SHO_FIX_FXEND default 1): the end callbacks and the release
 * 08869CB0 as Vita C. 0 back (off, or the one-time check failed): the loop below. REC builds
 * keep the loop (sho_rec_sim.c records FX_END in its 08869CB0 wrapper). */
#include "fx_end_mc/fx_end_mc.h"
#if SHO_FIX_FXEND && !defined(SHO_BENCH_REC)
int sho_fxe_end(uint32_t manager, const uint32_t *done, unsigned n) __attribute__((weak));
#define FX_NATIVE_END(m, d, n) (sho_fxe_end && sho_fxe_end((m), (d), (n)))
#else
#define FX_NATIVE_END(m, d, n) 0
#endif
/* 08869E70 */
static void fx_tick(uint32_t manager, float dt){
    const uint32_t owner = hc_enter(0x08869E70u);
    const uint32_t running = hc_r8(G_RUNNING);
    psp_cpu.r[R_V0] = running;
    if (running) {
        const uint32_t sp = psp_cpu.r[R_SP];
        uint32_t left = hc_r32(manager + FM_ACTIVE), done[96], n = 0;
        psp_cpu.r[R_V0] = G_WORLD;
        const uint32_t camera = hc_r32(hc_r32(G_WORLD + 12u) + 4u);
        psp_cpu.r[R_SP] = sp - 432u;
        uint32_t slot = manager + FM_SLOTS;
#if SHO_FIX_FXMC
        if (sho_fxmc_tick) { (void)slot; (void)left; n = sho_fxmc_tick(manager, camera, dt, fx_serial_slot, done, 96u); } else
#endif
        for (unsigned i = 0; i < 96u && left; i++, slot += FM_STRIDE) {
            if (!hc_r32(slot) || hc_r32(slot + FS_HELD)) continue;
            left--;
#if SHO_FIX_FXNATIVE
            if (!sho_fxn_slot || !sho_fxn_slot(manager, slot, camera, dt))
#endif
            fx_slot(manager, slot, camera, dt);
            if (hc_r32(slot + FS_DONE)) done[n++] = slot;
        }
#if SHO_FIX_FXNATIVE
        if (sho_fxn_tick_end) sho_fxn_tick_end();
#endif
        if (!FX_NATIVE_END(manager, done, n)) for (uint32_t k = 0; k < n; k++) {
            const uint32_t on_end = hc_r32(done[k] + FS_ON_END);
            if (on_end) {
                psp_cpu.r[R_A0] = done[k]; psp_cpu.r[R_A1] = hc_r32(done[k] + FS_USER);
                hc_jump(on_end, 0x08869F84u, 0x08869E70u);
            }
            psp_cpu.r[R_A0] = manager; psp_cpu.r[R_A1] = done[k];
            hc_call(psp_func_08869CB0, 0x08869F90u, 0x08869E70u);
        }
        psp_cpu.r[R_SP] = sp;
    }
    sho_prof_fn = owner;
}
/* 0886A1AC: the tick message; the others are rare */
void sho_gfx_0886A1AC(void){
    if (hc_r32(psp_cpu.r[R_A1]) != hc_r32(G_TICK_MSG)) { native_reference_0886A1AC(); return; }
    const uint32_t manager = psp_cpu.r[R_A0], ra = psp_cpu.r[R_RA], sp = psp_cpu.r[R_SP];
    const uint32_t owner = hc_enter(TK_FN);
    psp_cpu.r[R_V0] = G_WORLD;
    if (hc_r32(G_WORLD + 28u)) {
        psp_cpu.r[R_SP] = sp - 16u;
        fx_tick(manager, fx_rf(G_WORLD + 8u) * fx_rf(G_WORLD + 36u));
        psp_cpu.r[R_SP] = sp;
    }
    psp_cpu.r[R_RA] = ra;
    sho_prof_fn = owner;
    if (!(++fx_ticks & 0x3FFFu))
        fprintf(stderr, "PERF GAMEFX ticks=%llu slots_native=%llu slots_guest=%llu\n",
            (unsigned long long)fx_ticks, (unsigned long long)fx_slots_native, (unsigned long long)fx_slots_guest);
#if SHO_FIX_FXCULL_STAT
    if (!(fx_ticks & 0xFFFu)) fc_report(fx_ticks);
#endif
}
#else
void sho_gfx_0886A1AC(void){ native_reference_0886A1AC(); }
#endif

#if SHO_FIX_GAMEFX_SORT || SHO_FIX_GAMEFX_DRAW
#define SD_FN        0x088E1034u
#define G_SORT_ON    0x089F5420u
#define G_DRAW_KINDS 0x089F5424u   /* 7 render functions of the plain atomics */
#define G_DRAW_HEAD  0x089F5444u   /* the list; +0x20 of the game's block links it */
#define RS_ZWRITE       8u
#define RS_SRC_BLEND 10u
#define RS_DST_BLEND 11u
#define AE_LEFT      32u           /* in the game's block: the tree of 088E0F1C */
#define AE_RIGHT     36u
#define AE_DEPTH     40u
#define AE_KIND      8u
#define AE_CULL      12u
#define AE_DRAW      16u
#define AE_OBJECT    24u
static inline void fx_state(uint32_t slot, uint32_t a0, uint32_t a1, uint32_t return_pc, uint32_t tag){
    psp_cpu.r[R_A0] = a0; psp_cpu.r[R_A1] = a1;
    hc_jump(hc_r32(hc_r32(G_RW_DEVICE) + slot), return_pc, tag);
}
#if SHO_FIX_GAMEFX_SORT
/* 088E0E9C: the tree back into a list, in order */
static void fx_tree_to_list(uint32_t node, uint32_t ext, uint32_t *head){
    while (node) {
        uint8_t *e = hc_map_w(node + ext + AE_LEFT, 8u);
        const uint32_t left = hc_w(e, 0u), right = hc_w(e, 4u);
        if (left) fx_tree_to_list(left, ext, head);
        hc_sw(e, 0u, *head);
        psp_mem_mark_write(node + ext + AE_LEFT, 4u);
        *head = node;
        node = right;
    }
}
/* 088E0F1C: the list into a tree by depth along the camera, then 088E0E9C. Nothing else
 * runs in here, so 089F5444 is stored once. An empty list returns with it as it is. */
static inline void fx_sort(void){
    uint32_t atomic = hc_r32(G_DRAW_HEAD);
    if (!atomic) return;
    const uint32_t owner = hc_enter(0x088E0F1Cu);
    const uint8_t *axis = hc_rd(hc_r32(hc_r32(hc_r32(G_RW_DEVICE)) + 4u) + 48u, 12u);
    if (!axis) {   /* no camera frame: the original reads zeros and goes on */
        hc_call(psp_func_088E0F1C, 0x088E10E0u, SD_FN);
        sho_prof_fn = owner;
        return;
    }
    const uint32_t ext = hc_r32(G_ATOMIC_EXT);
    uint32_t root = 0;
    while (atomic) {
        const uint8_t *sphere = hc_map(atomic + 44u, 12u);
        const float x = hc_f(axis, 0u) * hc_f(sphere, 0u), y = hc_f(axis, 4u) * hc_f(sphere, 4u), z = hc_f(axis, 8u) * hc_f(sphere, 8u);
        const float depth = (x + y) + z;
        uint8_t *e = hc_map_w(atomic + ext + AE_LEFT, 12u);
        const uint32_t next = hc_w(e, 0u);
        hc_sw(e, 0u, 0u); hc_sw(e, 4u, 0u); hc_sf(e, 8u, depth);
        psp_mem_mark_write(atomic + ext + AE_LEFT, 12u);
        if (!root) root = atomic;
        else {
            uint32_t at = root, parent = 0, side = 0;
            do {
                parent = at;
                const uint8_t *q = hc_map(at + ext + AE_LEFT, 12u);
                if (depth < hc_f(q, 8u)) { at = hc_w(q, 0u); side = 0u; }
                else { at = hc_w(q, 4u); side = 4u; }
            } while (at);
            hc_sw(hc_map_w(parent + ext + AE_LEFT + side, 4u), 0u, atomic);
            psp_mem_mark_write(parent + ext + AE_LEFT + side, 4u);
            psp_cpu.r[R_V0] = 0u;
        }
        atomic = next;
    }
    uint32_t head = 0;
    fx_tree_to_list(root, ext, &head);
    psp_write32(G_DRAW_HEAD, head);
    sho_prof_fn = owner;
}
#else
static inline void fx_sort(void){ hc_call(psp_func_088E0F1C, 0x088E10E0u, SD_FN); }
#endif
#if SHO_FIX_GAMEFX_DRAW
#define DR_FN 0x088E0D2Cu
/* 088E0D2C: one entry by its kind: 1 particles, 2 and 3 other effects, 4 an object with
 * its own virtual draw, 0 a plain atomic. */
static inline void fx_draw(uint32_t atomic){
    const uint32_t owner = hc_enter(DR_FN);
    const uint32_t sp = psp_cpu.r[R_SP], block = atomic + hc_r32(G_ATOMIC_EXT), kind = hc_r32(block + AE_KIND);
    psp_cpu.r[R_SP] = sp - 16u;
    if (kind == 0u) {
        const uint32_t cull = hc_r32(block + AE_CULL);
        fx_state(RW_STATE_SET, RS_CULL_MODE, cull ? 1u : 2u, cull ? 0x088E0DA4u : 0x088E0DBCu, DR_FN);
        psp_cpu.r[R_A0] = atomic;
        hc_call(psp_func_088DFA74, 0x088E0DC4u, DR_FN);
        /* a change would call 088E3D44: an empty jr $ra */
        int32_t how = (int32_t)hc_r32(atomic + hc_r32(G_ATOMIC_EXT) + AE_DRAW);
        if (how < 0 || how >= 7) how = 0;
        psp_cpu.r[R_A0] = atomic;
        hc_jump(hc_r32(G_DRAW_KINDS + 4u * (uint32_t)how), 0x088E0E10u, DR_FN);
    } else if (kind == 1u) {
        psp_cpu.r[R_A0] = atomic;
        hc_call(psp_func_088F3124, 0x088E0E20u, DR_FN);
    } else if (kind == 2u) {
        psp_cpu.r[R_A0] = hc_r32(block + AE_OBJECT);
        hc_call(psp_func_088F31D8, 0x088E0E30u, DR_FN);
    } else if (kind == 3u) {
        psp_cpu.r[R_A0] = hc_r32(block + AE_OBJECT);
        hc_call(psp_func_088610CC, 0x088E0E40u, DR_FN);
    } else if (kind == 4u) {
        const uint32_t object = hc_r32(block + AE_OBJECT), table = hc_r32(object) + 8u;
        psp_cpu.r[R_A0] = object + (uint32_t)(int32_t)(int16_t)psp_read16(table);
        psp_cpu.r[R_A1] = hc_r32(hc_r32(G_RW_DEVICE));
        psp_cpu.r[R_A2] = atomic;
        hc_jump(hc_r32(table + 4u), 0x088E0E74u, DR_FN);
    }
    psp_cpu.r[R_SP] = sp;
    sho_prof_fn = owner;
}
#else
static inline void fx_draw(uint32_t atomic){
    psp_cpu.r[R_A0] = atomic;
    hc_call(psp_func_088E0D2C, 0x088E10F4u, SD_FN);
}
#endif
/* 088E1034 */
void sho_gfx_088E1034(void){
    const uint32_t sort = psp_cpu.r[R_A0] & 0xFFu;
    const uint32_t owner = hc_enter(SD_FN);
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA], frame = sp - 48u;
    psp_cpu.r[R_SP] = frame;
    fx_state(RW_STATE_GET, RS_ZWRITE, frame, 0x088E1068u, SD_FN);
    fx_state(RW_STATE_GET, RS_SRC_BLEND, frame + 8u, 0x088E107Cu, SD_FN);
    fx_state(RW_STATE_GET, RS_DST_BLEND, frame + 12u, 0x088E1090u, SD_FN);
    fx_state(RW_STATE_GET, RS_CULL_MODE, frame + 4u, 0x088E10A4u, SD_FN);
    fx_state(RW_STATE_SET, RS_ZWRITE, 0u, 0x088E10B8u, SD_FN);
    if (hc_r8(G_SORT_ON) && sort) fx_sort();
    for (uint32_t atomic = hc_r32(G_DRAW_HEAD); atomic; atomic = hc_r32(atomic + hc_r32(G_ATOMIC_EXT) + 32u))
        fx_draw(atomic);
    fx_state(RW_STATE_SET, RS_ZWRITE, hc_r32(frame) ? 1u : 0u, hc_r32(frame) ? 0x088E1128u : 0x088E1148u, SD_FN);
    fx_state(RW_STATE_SET, RS_SRC_BLEND, hc_r32(frame + 8u), 0x088E1164u, SD_FN);
    fx_state(RW_STATE_SET, RS_DST_BLEND, hc_r32(frame + 12u), 0x088E1178u, SD_FN);
    fx_state(RW_STATE_SET, RS_CULL_MODE, hc_r32(frame + 4u), 0x088E118Cu, SD_FN);
    fx_state(RW_STATE_SET, RS_SRC_BLEND, 5u, 0x088E11A0u, SD_FN);
    fx_state(RW_STATE_SET, RS_DST_BLEND, 6u, 0x088E11B4u, SD_FN);
    psp_write32(G_DRAW_HEAD, 0u);
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra;
    sho_prof_fn = owner;
}
#else
void sho_gfx_088E1034(void){ native_reference_088E1034(); }
#endif

/* 0896F998: the clip matrix for the static model path (static_model_native.c). */
#if SHO_FIX_GAMEFX_CLIPMAT
#define G_CLIP_MATRIX 0x08D85850u
#define G_CLIP_DIRTY  0x08CF8574u
void sho_gfx_0896F998(uint32_t matrix){
    const uint8_t *m = hc_rd(matrix, 64u);
    uint8_t *clip = psp_mem_ptr(G_CLIP_MATRIX, 64u), *dirty = psp_mem_ptr(G_CLIP_DIRTY, 4u);
    if (!m || !clip || !dirty || matrix - G_CLIP_MATRIX + 63u < 127u) {
        psp_cpu.r[R_A0] = matrix;
        psp_func_0896F998();
        return;
    }
    psp_cpu.r[R_A2] = hc_w(m, 52u); psp_cpu.r[R_A3] = hc_w(m, 56u);
    memcpy(clip, m, 64u);
    psp_mem_mark_write(G_CLIP_MATRIX, 64u);
    hc_sw(dirty, 0u, 1u);
    psp_mem_mark_write(G_CLIP_DIRTY, 4u);
    psp_cpu.r[R_A0] = 1u; psp_cpu.r[R_A1] = 0x08D00000u; psp_cpu.r[R_T0] = 0x08D80000u; psp_cpu.r[9] = G_CLIP_MATRIX;   /* what the generated code leaves */
}
#else
void sho_gfx_0896F998(uint32_t matrix){ psp_cpu.r[R_A0] = matrix; psp_func_0896F998(); }
#endif
#endif /* SHO_FIX_GAMEFX */

/* ---- SHO_FIX_FXPOOL: the clump clone of an effect spawn (game/fxpool) ---------------
 * An effect spawn (0886B134, mostly from FireGun's 0883A20C) clones the effect's clump
 * (0889BB8C > 0890F214 > 0895B55C RpClumpClone) and attaches its HAnim hierarchy to the
 * new frames (08949C30 > 08948ECC). The fresh objects are NOT pooled: a reused clump is
 * not provably what a new clone would be (free-list order and addresses, plugin data,
 * animated frames, world links), so every object is still made by the same calls in the
 * same order. Only the glue of two parts becomes C. Both are reached solely through the
 * dispatch table (jalr), so psp_register() takes them over at boot (host.c calls
 * sho_fxpool_register() under the same macro) and no generated code is renamed:
 *   SHO_FIX_FXPOOL_WALK    08948ECC, the callback of the frame walk that stores each
 *     node's frame (08976E54 with it is folded in, 08949CB8 inline); the top call from
 *     08949C30 stays generated, every child frame below it runs here. 08976C2C stays a
 *     call.
 *   SHO_FIX_FXPOOL_ATOMIC  0895A390, RpClumpClone's per-atomic callback, with 0895B440
 *     (atomic clone), 0895B1B8 (atomic create) and the plugin constructor / copy loops
 *     089959AC / 08995AA8 inline. The free-list alloc, every plugin callback, 0895BA04,
 *     0895B2EC, 0895B7AC and the error path stay calls with the arguments the MIPS
 *     passes (a2 / a3 / t0 included).
 * Guest stack frames are the originals' sizes, so callees see the same sp. Caller-saved
 * registers on return are not reproduced (no MIPS caller reads them).
 * SHO_FIX_FXPOOL 0 (default): nothing below exists. It must have the same value here
 * and in host.c. */
#ifndef SHO_FIX_FXPOOL
#define SHO_FIX_FXPOOL 1
#endif
#if SHO_FIX_FXPOOL
#ifndef SHO_FIX_FXPOOL_WALK
#define SHO_FIX_FXPOOL_WALK 1
#endif
#ifndef SHO_FIX_FXPOOL_ATOMIC
#define SHO_FIX_FXPOOL_ATOMIC 1
#endif
void sho_w177(uint32_t a, uint32_t v);
static uint64_t fxp_calls, fxp_walks, fxp_atomics;
static inline void fxp_report(void){   /* calls: entries from the dispatch table; walk_frames: frames walked here */
    if (!(++fxp_calls & 0x1FFFu))
        fprintf(stderr, "PERF FXPOOL calls=%llu walk_frames=%llu atomics=%llu\n",
            (unsigned long long)fxp_calls, (unsigned long long)fxp_walks, (unsigned long long)fxp_atomics);
}

#if SHO_FIX_FXPOOL_WALK
#define FW_FN          0x08948ECCu
#define G_HANIM_FRAME  0x08D8D3D8u   /* word: offset of the HAnim plugin in a frame */
#define FR_CHILD       152u
#define FR_NEXT        156u
void psp_func_08976C2C(void);
/* one frame; sp is the frame of 08948ECC (its entry sp - 32) */
static void fxp_walk_frame(uint32_t frame, uint32_t hier, uint32_t sp){
    fxp_walks++;
    for (int32_t i = 0; i < (int32_t)hc_r32(hier + 4u); i++) {
        const uint32_t id = hc_r32(frame + hc_r32(G_HANIM_FRAME));
        const uint32_t node = hc_r32(hier + 16u) + 16u * (uint32_t)i;
        if (id == hc_r32(node)) sho_w177(node + 12u, frame);
    }
    psp_cpu.r[R_A0] = frame; psp_cpu.r[R_SP] = sp;
    hc_call(psp_func_08976C2C, 0x08948F44u, FW_FN);
    /* 08976E54(frame, 08948ECC, hier): the next sibling is read before the call; the
     * callback answers its frame, never 0, so the walk does not stop early */
    for (uint32_t c = hc_r32(frame + FR_CHILD); c; ) {
        const uint32_t next = hc_r32(c + FR_NEXT);
        fxp_walk_frame(c, hier, sp - 64u);
        c = next;
    }
}
static void fxp_walk(void){
    const uint32_t frame = psp_cpu.r[R_A0], hier = psp_cpu.r[R_A1];
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA];
    const uint32_t owner = hc_enter(FW_FN);
    fxp_walk_frame(frame, hier, sp - 32u);
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra; psp_cpu.r[R_V0] = frame;
    fxp_report();
    sho_prof_fn = owner;
}
#endif

#if SHO_FIX_FXPOOL_ATOMIC
#define FA_FN          0x0895A390u
#define G_ATOMIC_REG   0x08CF8170u   /* RenderWare's atomic plugin registry */
#define G_ATOMIC_LIST  0x08D7AFA8u   /* word: where RW's block keeps the atomic free list */
#define RW_FREELIST_ALLOC 280u
#define AT_SYNC_CB     0x0895A2E4u   /* what 0895B1B8 stores at +16 */
#define AT_RENDER_CB   0x0895A32Cu   /* and at +72 */
void psp_func_0895BA04(void), psp_func_0895B2EC(void), psp_func_0895B7AC(void), psp_func_0895B3BC(void);
void psp_func_0899129C(void), psp_func_089911E4(void);
static inline void fxp_call(void (*fn)(void), uint32_t a0, uint32_t a1, uint32_t return_pc){
    psp_cpu.r[R_A0] = a0; psp_cpu.r[R_A1] = a1;
    hc_call(fn, return_pc, FA_FN);
}
/* 089959AC(reg, obj): constructors in order; when one fails, the destructors of the ones
 * before it, newest first, and 0. Its frame: sp. */
static void fxp_plugins_construct(uint32_t reg, uint32_t obj, uint32_t sp){
    psp_cpu.r[R_SP] = sp;
    for (uint32_t e = hc_r32(reg + 16u); e; e = hc_r32(e + 48u)) {
        const uint32_t fn = hc_r32(e + 32u);
        psp_cpu.r[R_A0] = obj; psp_cpu.r[R_A1] = hc_r32(e); psp_cpu.r[R_A2] = hc_r32(e + 4u); psp_cpu.r[R_A3] = fn;
        hc_jump(fn, 0x089959E4u, FA_FN);
        if (psp_cpu.r[R_V0]) continue;
        for (uint32_t d = hc_r32(e + 52u); d; d = hc_r32(d + 52u)) {
            const uint32_t dt = hc_r32(d + 36u);
            psp_cpu.r[R_A0] = obj; psp_cpu.r[R_A1] = hc_r32(d); psp_cpu.r[R_A2] = hc_r32(d + 4u); psp_cpu.r[R_A3] = dt;
            hc_jump(dt, 0x08995A0Cu, FA_FN);
        }
        return;
    }
}
/* 08995AA8(reg, dst, src): every copy callback in order. Its frame: sp. */
static void fxp_plugins_copy(uint32_t reg, uint32_t dst, uint32_t src, uint32_t sp){
    psp_cpu.r[R_SP] = sp;
    for (uint32_t e = hc_r32(reg + 16u); e; e = hc_r32(e + 48u)) {
        const uint32_t fn = hc_r32(e + 40u);
        psp_cpu.r[R_A0] = dst; psp_cpu.r[R_A1] = src; psp_cpu.r[R_A2] = hc_r32(e); psp_cpu.r[R_A3] = hc_r32(e + 4u); psp_cpu.r[R_T0] = fn;
        hc_jump(fn, 0x08995AECu, FA_FN);
    }
}
/* 0895B1B8 RpAtomicCreate; sp: its frame */
static uint32_t fxp_atomic_create(uint32_t sp){
    const uint32_t rw = hc_r32(G_RW_DEVICE), fn = hc_r32(rw + RW_FREELIST_ALLOC);
    psp_cpu.r[R_A0] = hc_r32(rw + hc_r32(G_ATOMIC_LIST)); psp_cpu.r[R_A1] = 0x00030014u; psp_cpu.r[R_A2] = fn;
    psp_cpu.r[R_SP] = sp;
    hc_jump(fn, 0x0895B1ECu, FA_FN);
    const uint32_t a = psp_cpu.r[R_V0];
    if (!a) return 0u;
    psp_write8(a, 1u); psp_write8(a + 2u, 0u); psp_write8(a + 1u, 0u); psp_write8(a + 3u, 0u);
    sho_w177(a + 4u, 0u); sho_w177(a + 16u, AT_SYNC_CB); sho_w177(a + 20u, 0u);
    psp_write8(a + 2u, 5u); psp_write8(a + 3u, 1u);
    fxp_call(psp_func_0895BA04, a, 0u, 0x0895B234u);
    sho_w177(a + 24u, 0u);
    static const uint8_t zero[] = { 40, 28, 32, 36, 56, 44, 48, 52 };   /* swc1 of 0.0f */
    for (unsigned i = 0; i < sizeof zero; i++) sho_w177(a + zero[i], 0u);
    sho_w177(a + 72u, AT_RENDER_CB); psp_write16(a + 80u, 0u); psp_write16(a + 82u, 0u);
    sho_w177(a + 92u, 0u); sho_w177(a + 84u, 0x3F800000u); sho_w177(a + 88u, 0x3F800000u);
    sho_w177(a + 76u, 3u); sho_w177(a + 68u, 0u); sho_w177(a + 64u, 0u); sho_w177(a + 60u, 0u); sho_w177(a + 108u, 0u);
    psp_write16(a + 98u, 0x101u); sho_w177(a + 100u, a + 100u); sho_w177(a + 104u, a + 100u);
    fxp_plugins_construct(G_ATOMIC_REG, a, sp - 16u);   /* its answer is not looked at */
    return a;
}
/* 0895B440 RpAtomicClone; sp: its frame */
static uint32_t fxp_atomic_clone(uint32_t src, uint32_t sp){
    const uint32_t a = fxp_atomic_create(sp - 16u);
    if (!a) return 0u;
    psp_write8(a, (uint8_t)hc_r8(src)); psp_write8(a + 1u, (uint8_t)hc_r8(src + 1u)); psp_write8(a + 2u, (uint8_t)hc_r8(src + 2u));
    { const uint32_t b3 = hc_r8(src + 3u); sho_w177(a + 4u, 0u); psp_write8(a + 3u, (uint8_t)b3); }
    psp_write8(a + 2u, (uint8_t)hc_r8(src + 2u));
    psp_cpu.r[R_SP] = sp;
    fxp_call(psp_func_0895BA04, a, 0u, 0x0895B4A0u);
    psp_cpu.r[R_A2] = 0u;
    fxp_call(psp_func_0895B2EC, a, hc_r32(src + 24u), 0x0895B4B0u);
    uint32_t w[5];
    for (unsigned i = 0; i < 4u; i++) w[i] = hc_r32(src + 28u + 4u * i);   /* bounding sphere */
    for (unsigned i = 0; i < 4u; i++) sho_w177(a + 28u + 4u * i, w[i]);
    sho_w177(a + 72u, hc_r32(src + 72u));
    sho_w177(a + 108u, hc_r32(src + 108u));
    for (unsigned i = 0; i < 5u; i++) w[i] = hc_r32(src + 76u + 4u * i);
    for (unsigned i = 0; i < 5u; i++) sho_w177(a + 76u + 4u * i, w[i]);
    psp_write16(a + 98u, 0x101u);
    fxp_plugins_copy(G_ATOMIC_REG, a, src, sp - 32u);
    return a;
}
/* 0895A390(atomic, clone state): state +4 the new clump, +8 cleared on failure */
static void fxp_atomic(void){
    const uint32_t src = psp_cpu.r[R_A0], state = psp_cpu.r[R_A1];
    const uint32_t sp = psp_cpu.r[R_SP], ra = psp_cpu.r[R_RA];
    const uint32_t owner = hc_enter(FA_FN);
    const uint32_t f = sp - 32u;
    fxp_atomics++;
    const uint32_t a = fxp_atomic_clone(src, f - 16u);
    uint32_t r = 0u;
    psp_cpu.r[R_SP] = f;
    if (!a) sho_w177(state + 8u, 0u);
    else {
        const uint32_t frame = hc_r32(src + 4u);
        if (!frame) {   /* an atomic without a frame: destroy the clone, RwError(2, 5) */
            psp_cpu.r[R_A0] = a; hc_call(psp_func_0895B3BC, 0x0895A3D0u, FA_FN);
            sho_w177(f, 2u);
            psp_cpu.r[R_A0] = 5u; hc_call(psp_func_0899129C, 0x0895A414u, FA_FN);
            sho_w177(f + 4u, psp_cpu.r[R_V0]);
            psp_cpu.r[R_A0] = f; hc_call(psp_func_089911E4, 0x0895A420u, FA_FN);
        } else {
            fxp_call(psp_func_0895BA04, a, hc_r32(frame + 160u), 0x0895A3E4u);
            fxp_call(psp_func_0895B7AC, hc_r32(state + 4u), a, 0x0895A3F0u);
            r = src;
        }
    }
    psp_cpu.r[R_SP] = sp; psp_cpu.r[R_RA] = ra; psp_cpu.r[R_V0] = r;
    fxp_report();
    sho_prof_fn = owner;
}
#endif

/* host.c, after psp_recomp_register(): the dispatch table entries become these. */
void sho_fxpool_register(void){
#if SHO_FIX_FXPOOL_WALK
    psp_register(0x08948ECCu, fxp_walk);
#endif
#if SHO_FIX_FXPOOL_ATOMIC
    psp_register(0x0895A390u, fxp_atomic);
#endif
    fprintf(stderr, "FXPOOL walk=%d atomic=%d\n", SHO_FIX_FXPOOL_WALK, SHO_FIX_FXPOOL_ATOMIC);
}
#endif /* SHO_FIX_FXPOOL */
