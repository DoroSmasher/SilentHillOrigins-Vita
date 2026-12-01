/* NRW WP2: the per-atomic lights (0896E3E0 = hot_a_native.c hot_atomic_lights)
 * as a pure plan plus its application to a native unit (nrw.h).
 *
 * nrw_lights_gather reads guest memory only and computes everything the
 * guest subtree 0896E3E0 -> 08969EE8 / 0896A09C / 0896A2C0 / 0896A1F4 /
 * 0896A25C / 08969D9C / 08969E4C / 0895AB4C / 0895DAD0 decides: which world
 * and sector lights reach the atomic, the GE slot of each, the lamp
 * parameters, the ambient sum and its packing, the slot and lighting enables.
 * nrw_lights_apply computes the same plan again on the unit's view of guest
 * memory (guest bytes overlaid by the exits the unit already declared),
 * checks it against the light set it was given, edits the working LIGHT
 * block and the enable bits as the libgu leaves would (ngu_light,
 * ngu_light_color, ngu_light_att, ngu_light_spot, ngu_set_enable: same
 * fields, same touch marks) and declares every guest and psp_cpu effect:
 *
 *   08D8B3F8+196 .. +0x300  render-state block: lighting / GE light on flags
 *                           (the original marks this whole range; declared
 *                           whole, untouched bytes with their own value)
 *   08D856B0 .. +24         light state: count, used, prev
 *   08D8D3E0 .. +0xA0       ambient: rgba, the r g b w sum (FLOAT), on
 *   engine+10 (u16)         the engine's light stamp, +1
 *   light+60 (u16)          each sector light's stamp
 *   atomic+0x1C/+0x2C/+3/+0x4C  the world sphere 0895AB4C recomputes (when a
 *                           sector light reaches the range test and the
 *                           sphere is stale)
 *   psp_cpu.v[0..6], v[8]   the ambient pack's VFPU leftovers (as hot_a)
 *
 * Not declared (dead by the MIPS ABI, the reference leaves them as well):
 * the light vectors hot_a stores below sp for ngu_light, the stack slot and
 * FPU temporaries of 0895DAD0, caller-saved GPRs. Guest calls the original
 * may make are fallbacks here, decided before anything is touched: a dirty
 * frame hierarchy (08979EB8), GE light / lighting state numbers that are not
 * plain ngu enables (2, >= 20: 0898255C), an ambient sum that needs the
 * original VFPU sequence (non-normal numbers or pending prefixes), more than
 * 16 stamped lights or 64 slots, a light list that does not end. */
#include "nrw.h"
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <math.h>
#include <stddef.h>

/* ---- guest layouts (hot_a_native.c) --------------------------------------- */
typedef struct { uint32_t next, prev; } nl_link;
typedef struct {
    uint8_t tag[4]; uint32_t head[19];
    float right[4], up[4], at[4], pos[4];
    nl_link attachments; uint32_t child, sibling, root;
} nl_frame;
_Static_assert(offsetof(nl_frame, at) == 0x70 && offsetof(nl_frame, pos) == 0x80 && offsetof(nl_frame, root) == 0xa0, "frame");
typedef struct {
    uint8_t kind, subtype, flags, priv; uint32_t frame, head[3];
    float radius, colour[4], cone;
    nl_link ties, world; uint16_t stamp, pad;
} nl_light;
_Static_assert(offsetof(nl_light, radius) == 20 && offsetof(nl_light, cone) == 40 && offsetof(nl_light, world) == 52 && offsetof(nl_light, stamp) == 60, "light");
typedef struct { float exponent, att[3]; } nl_light_plugin;
typedef struct {
    uint8_t kind, subtype, flags, priv; uint32_t frame, head[4], geometry;
    float local[4], world[4]; uint32_t mid[3], render, state, tail[4];
    uint16_t stamp, light_mask; nl_link sectors; uint32_t pipeline;
} nl_atomic;
_Static_assert(offsetof(nl_atomic, light_mask) == 98 && offsetof(nl_atomic, sectors) == 100, "atomic");

#define NL_RW 0x08CF8634u            /* engine: +0 camera, +4 world, +10 u16 stamp */
#define NL_FLAGS 0x08CF8298u
#define NL_STATE 0x08D856B0u         /* plugin, max, a, count, used, prev */
#define NL_AMBIENT 0x08D8D3E0u       /* rgba, r g b w at +16, on at +0x9C */
#define NL_AMBIENT_BYTES 0xA0u
#define NL_GS 0x08D8B3F8u
#define NL_GS_BYTES 0x300u
#define NL_GS_LIGHTING 196u          /* state number, on flag at +4 */
#define NL_GS_SLOT 204u              /* per GE light: state number, on flag */
#define NL_GS_ORIGIN 392u            /* camera origin */
#define NL_PI 3.14159274f
#define NL_LOOP 4096u                /* list walk cap: a list that does not end falls back */
#define NL_STAMPS 16u
#define NL_MAX_SLOTS 64u
#define NL_ENABLES 160u

/* ---- reads: guest bytes overlaid by the unit's declared writes ------------ */
static int nl_read(const nrw_unit *u, uint32_t addr, void *dst, uint32_t n){
    const void *p = psp_mem_read_ptr(addr, n);
    if (p) memcpy(dst, p, n); else memset(dst, 0, n);
    if (u) for (uint32_t i = 0; i < u->exit.nw; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        const uint64_t lo = addr > w->addr ? addr : w->addr;
        const uint64_t hi = (uint64_t)addr + n < (uint64_t)w->addr + w->bytes ? (uint64_t)addr + n : (uint64_t)w->addr + w->bytes;
        for (uint64_t a = lo; a < hi; a++) ((uint8_t *)dst)[a - addr] = u->exit.data[w->off + (a - w->addr)];
    }
    return p != NULL;
}
static uint32_t nl_word(const nrw_unit *u, uint32_t a){ uint32_t v; nl_read(u, a, &v, 4); return v; }
static uint32_t nl_ld(const uint8_t *p, uint32_t o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static void nl_st(uint8_t *p, uint32_t o, uint32_t v){ memcpy(p + o, &v, 4); }
static float nl_ldf(const uint8_t *p, uint32_t o){ float v; memcpy(&v, p + o, 4); return v; }
static void nl_stf(uint8_t *p, uint32_t o, float v){ memcpy(p + o, &v, 4); }
static uint32_t nl_trunc(float v){   /* trunc.w.s */
    if (v != v || v >= 2147483648.0f) return 0x7FFFFFFFu;
    if (v < -2147483648.0f) return 0x80000000u;
    return (uint32_t)(int32_t)v;
}

/* ---- the plan --------------------------------------------------------------- */
enum { NL_PATH_OFF, NL_PATH_UNLIT, NL_PATH_LIT };
typedef struct {
    int path;
    uint32_t atomic, mask;
    uint8_t gs[NL_GS_BYTES];
    uint32_t st[6];                 /* plugin, max, a, count, used, prev */
    uint8_t amb[NL_AMBIENT_BYTES];
    uint32_t rw; uint16_t stamp;    /* the engine stamp after ++ (lit path) */
    uint32_t nstamp, stamp_at[NL_STAMPS];
    int sphere_done, sphere_local, sphere_world;
    uint8_t obj[0x60];              /* the atomic's first 0x60 bytes after 0895AB4C */
    float sphere[4];
    int packed; uint32_t vq[4], vpacked;
    uint32_t written;               /* lamp slots 0..3 loaded */
    ngu_lamp lamp[4];
    uint32_t nen; uint8_t en_bit[NL_ENABLES], en_on[NL_ENABLES];
    uint32_t any;
} nl_plan;
#define NL_COUNT(p) ((p)->st[3])
#define NL_USED(p) ((p)->st[4])
#define NL_PREV(p) ((p)->st[5])

/* sceGuEnable/Disable of a state number: ngu_set_enable except 2, 20, 21 */
static int nl_enable(nl_plan *p, uint32_t state, int on){
    if (state >= 20u || state == 2u || p->nen >= NL_ENABLES) return 0;
    p->en_bit[p->nen] = (uint8_t)state; p->en_on[p->nen] = (uint8_t)(on != 0); p->nen++;
    return 1;
}
static int nl_flag(nl_plan *p, uint32_t state, int want){
    const uint32_t on = nl_ld(p->gs, state + 4u);
    if (want ? !on : on != 0u) {
        if (!nl_enable(p, nl_ld(p->gs, state), want)) return 0;
        nl_st(p->gs, state + 4u, want ? 1u : 0u);
    }
    return 1;
}
static int nl_slot_on(nl_plan *p, uint32_t i){   /* 0896A1F4 */
    const uint32_t at = NL_GS_SLOT + i * 8u;
    if (i >= NL_MAX_SLOTS || at + 8u > NL_GS_BYTES) return 0;
    NL_USED(p) |= 1u << (i & 31u);
    if (!nl_ld(p->gs, at + 4u) && !nl_enable(p, nl_ld(p->gs, at), 1)) return 0;
    nl_st(p->gs, at + 4u, 1u);
    return 1;
}
static int nl_slot_off(nl_plan *p, uint32_t i){  /* 0896A25C */
    const uint32_t at = NL_GS_SLOT + i * 8u;
    if (i >= NL_MAX_SLOTS || at + 8u > NL_GS_BYTES) return 0;
    NL_USED(p) &= ~(1u << (i & 31u));
    if (nl_ld(p->gs, at + 4u) && !nl_enable(p, nl_ld(p->gs, at), 0)) return 0;
    nl_st(p->gs, at + 4u, 0u);
    return 1;
}
static int nl_lighting(nl_plan *p, uint32_t on, uint32_t mask){   /* 08969E4C */
    nl_st(p->amb, 0x9Cu, nl_ld(p->amb, 0x9Cu) & mask);
    return nl_flag(p, NL_GS_LIGHTING, on && (NL_USED(p) | nl_ld(p->amb, 0x9Cu)));
}
/* 08976CA0 without its sync: 0 when the hierarchy is dirty (guest 08979EB8) */
static int nl_frame_current(const nrw_unit *u, uint32_t frame, nl_frame *f){
    nl_read(u, frame, f, sizeof *f);
    uint8_t r[4]; nl_read(u, f->root, r, 4);
    return !(r[3] & 1u);
}

/* 0895DAD0: acosf(-cone), fdlibm float as the game has it */
static float nl_acos(float x){
    static const float pi = 3.1415925026e+00f, pio2_hi = 1.5707962513e+00f, pio2_lo = 7.5497894159e-08f,
        pS0 = 1.6666667163e-01f, pS1 = -3.2556581497e-01f, pS2 = 2.0121252537e-01f, pS3 = -4.0055535734e-02f,
        pS4 = 7.9153501429e-04f, pS5 = 3.4793309169e-05f, qS1 = -2.4033949375e+00f, qS2 = 2.0209457874e+00f,
        qS3 = -6.8828397989e-01f, qS4 = 7.7038154006e-02f;
    uint32_t hx; memcpy(&hx, &x, 4);
    const uint32_t ix = hx & 0x7FFFFFFFu;
    float r;
    if (ix >= 0x3F800000u) { const uint32_t b = (int32_t)hx < 1 ? 0x40490FDBu : 0u; memcpy(&r, &b, 4); return r; }
    if (ix < 0x3F000000u) {
        if (ix < 0x23000001u) { const uint32_t b = 0x3FC90FDBu; memcpy(&r, &b, 4); return r; }
        const float z = x * x;
        const float p = z * (pS0 + z * (pS1 + z * (pS2 + z * (pS3 + z * (pS4 + z * pS5)))));
        const float q = 1.0f + z * (qS1 + z * (qS2 + z * (qS3 + z * qS4)));
        return pio2_hi - (x - (pio2_lo - x * (p / q)));
    }
    if ((int32_t)hx < 0) {
        const float z = (1.0f + x) * 0.5f;
        const float p = z * (pS0 + z * (pS1 + z * (pS2 + z * (pS3 + z * (pS4 + z * pS5)))));
        const float q = 1.0f + z * (qS1 + z * (qS2 + z * (qS3 + z * qS4)));
        const float s = sqrtf(z), w = (p / q) * s - pio2_lo;
        return pi - 2.0f * (s + w);
    }
    const float z = (1.0f - x) * 0.5f, s = sqrtf(z);
    uint32_t sb; memcpy(&sb, &s, 4); sb &= 0xFFFFF000u;
    float df; memcpy(&df, &sb, 4);
    const float c = (z - df * df) / (s + df);
    const float p = z * (pS0 + z * (pS1 + z * (pS2 + z * (pS3 + z * (pS4 + z * pS5)))));
    const float q = 1.0f + z * (qS1 + z * (qS2 + z * (qS3 + z * qS4)));
    const float w = (p / q) * s + c;
    return 2.0f * (df + w);
}
float nrw_light_cone_angle(float cone){ return nl_acos(-cone); }   /* tests: 0895DAD0 */

/* 0896A2C0: one light into GE light `slot` */
static int nl_to_slot(const nrw_unit *u, nl_plan *p, uint32_t address, uint32_t slot){
    nl_light light; nl_read(u, address, &light, sizeof light);
    float v[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    if (light.frame) {
        nl_frame f; if (!nl_frame_current(u, light.frame, &f)) return 0;
        memcpy(v, f.pos, 12); v[3] = f.at[0]; v[4] = f.at[1]; v[5] = f.at[2];
    }
    v[3] = -v[3]; v[4] = -v[4]; v[5] = -v[5];
    uint32_t c[4];
    for (unsigned i = 0; i < 4; i++) c[i] = nl_trunc(light.colour[i] * 255.0f) & 0xFFu;
    const uint32_t colour = (c[1] << 8 | c[0]) | (c[3] << 24 | c[2] << 16), type = light.subtype;
    uint32_t ambient = 0, diffuse = colour;
    float scale;
    if (type == 2u) { nl_st(p->amb, 0x9Cu, 0u); ambient = colour; diffuse = 0; scale = 0.0f; }
    else if (type == 1u) scale = 0.0f;
    else scale = 1.0f / light.radius;
    for (unsigned i = 0; i < 3; i++) v[i] = v[i] - nl_ldf(p->gs, NL_GS_ORIGIN + 4u * i);
    nl_light_plugin plugin; nl_read(u, address + p->st[0], &plugin, sizeof plugin);
    const float att0 = plugin.att[0], att1 = plugin.att[1] * scale, att2 = (plugin.att[2] * scale) * scale;
    if (slot > 3u) return 1;   /* ngu ignores GE lights past 3 */
    ngu_lamp *l = &p->lamp[slot];
    memset(l, 0, sizeof *l);
    l->ambient = ambient & 0xFFFFFFu; l->diffuse = diffuse & 0xFFFFFFu;
    l->atten[0] = att0; l->atten[1] = att1; l->atten[2] = att2;
    l->comps = 0;   /* ngu_light: comps 2 and 1 are neither 8 nor 6 */
    if (type == 0x80u) {
        l->type = 1; memcpy(l->pos, v, 12);
        l->spot_exp = 0.0f; l->spot_cutoff = cosf(NL_PI); memcpy(l->dir, v, 12);
    } else if (type == 2u) { l->type = 0; memcpy(l->pos, v, 12); }
    else if (type == 1u) { l->type = 0; memcpy(l->pos, v + 3, 12); }
    else {
        l->type = 2; memcpy(l->pos, v, 12);
        l->spot_exp = type == 0x82u ? plugin.exponent : 0.0f;
        l->spot_cutoff = cosf(nl_acos(-light.cone)); memcpy(l->dir, v + 3, 12);
    }
    p->written |= 1u << slot;
    return 1;
}
/* the ambient sum into bytes; 0: only the original VFPU sequence does this */
static int nl_pack(nl_plan *p){
    uint32_t in[4], packed = 0; int plain = 1;
    memcpy(in, p->amb + 16, 16);
    for (unsigned i = 0; i < 4; i++) { const uint32_t e = in[i] & 0x7F800000u; plain &= e != 0x7F800000u && (e || !(in[i] & 0x7FFFFFFFu)); }
    const psp_cpu_state *cpu = &psp_cpu;
    plain &= cpu->vfpu_ctrl[PSP_VFPU_PFXS] == 0xE4u && cpu->vfpu_ctrl[PSP_VFPU_PFXT] == 0xE4u && cpu->vfpu_ctrl[PSP_VFPU_PFXD] == 0u;
    if (!plain) return 0;
    for (unsigned i = 0; i < 3; i++) if (!(nl_ldf(p->amb, 16u + 4u * i) < 1.0f)) nl_stf(p->amb, 16u + 4u * i, 1.0f);
    for (unsigned i = 0; i < 4; i++) {
        const double t = (double)(nl_ldf(p->amb, 16u + 4u * i) * 255.0f) * 8388608.0;   /* vf2iz 23 */
        p->vq[i] = t > 2147483647.0 ? 0x7FFFFFFFu : t <= -2147483648.0 ? 0x80000000u : (uint32_t)(int32_t)t;
        const int32_t s = (int32_t)p->vq[i] < 0 ? 0 : (int32_t)p->vq[i];   /* vi2uc */
        packed |= ((uint32_t)(s >> 23) & 0xFFu) << (8u * i);
    }
    p->vpacked = packed; p->packed = 1;
    nl_st(p->amb, 0u, packed);
    return 1;
}
/* 08969EE8 */
static int nl_world_lights(const nrw_unit *u, nl_plan *p, uint32_t *any){
    const uint32_t world = nl_word(u, p->rw + 4u), head = world + 60u;
    nl_stf(p->amb, 16, 0.0f); nl_stf(p->amb, 20, 0.0f); nl_stf(p->amb, 24, 0.0f); nl_stf(p->amb, 28, 1.0f);
    nl_st(p->amb, 0u, 0u); nl_st(p->amb, 0x9Cu, 0u); NL_COUNT(p) = 0; NL_USED(p) = 0;
    *any = 0;
    uint32_t guard = 0;
    for (uint32_t link = nl_word(u, head); link != head; link = nl_word(u, link)) {
        if (++guard > NL_LOOP) return 0;
        const uint32_t address = link - (uint32_t)offsetof(nl_light, world);
        if (!address) continue;
        nl_light light; nl_read(u, address, &light, sizeof light);
        if (!(light.flags & p->mask)) continue;
        if (light.subtype == 1u) {
            const uint32_t slot = NL_COUNT(p);
            if (!nl_to_slot(u, p, address, slot)) return 0;
            NL_COUNT(p) = slot + 1u;
            if (!nl_slot_on(p, slot)) return 0;
        } else if (light.subtype == 2u) {
            for (unsigned i = 0; i < 3; i++) nl_stf(p->amb, 16u + 4u * i, nl_ldf(p->amb, 16u + 4u * i) + light.colour[i]);
            nl_st(p->amb, 0x9Cu, 1u);
        }
        *any = 1;
    }
    if (nl_ld(p->amb, 0x9Cu) && !nl_pack(p)) return 0;
    return 1;
}
/* 0895AB4C (world_link_native.c wl_world_sphere), computed once: after the
 * first call the object is clean and later calls give the same sphere */
static int nl_sphere(const nrw_unit *u, nl_plan *p){
    if (p->sphere_done) return 1;
    const uint32_t object = p->atomic;
    if (!nl_read(u, object, p->obj, sizeof p->obj)) return 0;   /* a2_span: the original requires it mapped */
    const uint32_t flags = nl_ld(p->obj, 0x4cu), frame = nl_ld(p->obj, 4u);
    if (flags & 2u) {   /* 0895BA38 */
        const uint32_t geometry = nl_ld(p->obj, 0x18u);
        if (geometry) {
            int16_t a, b; memcpy(&a, p->obj + 0x50, 2); memcpy(&b, p->obj + 0x52, 2);
            const int targets = (int)nl_word(u, geometry + 0x18u);
            const uint32_t morph = nl_word(u, geometry + 0x5cu);
            float from[4], to[4], s[4];
            if (a == b || a >= targets || b >= targets) {
                if (!nl_read(u, morph + (a >= targets || b >= targets ? 0u : (uint32_t)a * 0x1cu) + 4u, s, 16)) return 0;
            } else {
                if (!nl_read(u, morph + (uint32_t)a * 0x1cu + 4u, from, 16) || !nl_read(u, morph + (uint32_t)b * 0x1cu + 4u, to, 16)) return 0;
                const float t = nl_ldf(p->obj, 0x58u) * nl_ldf(p->obj, 0x5cu);
                for (unsigned i = 0; i < 4; i++) s[i] = (to[i] - from[i]) * t + from[i];
            }
            memcpy(p->obj + 0x1c, s, 16);
            nl_st(p->obj, 0x4cu, nl_ld(p->obj, 0x4cu) & ~2u);
            p->obj[3] |= 1u;
            p->sphere_local = 1;
        }
    }
    uint8_t f[0xa4];
    if (!nl_read(u, frame, f, sizeof f)) return 0;
    uint8_t root_flags; if (!nl_read(u, nl_ld(f, 0xa0u) + 3u, &root_flags, 1)) return 0;
    if ((root_flags & 3u) || (p->obj[3] & 1u)) {
        if (root_flags & 1u) return 0;   /* 08979EB8 */
        float m[16], local[4], world[4];
        memcpy(m, f + 0x50, 64); memcpy(local, p->obj + 0x1c, 16);
        for (unsigned i = 0; i < 3; i++) world[i] = local[0] * m[i] + local[1] * m[4 + i] + local[2] * m[8 + i] + m[12 + i];
        uint32_t matrix_flags; memcpy(&matrix_flags, m + 3, 4);
        if ((matrix_flags & 3u) == 3u) world[3] = local[3];
        else {
            const float right = m[0] * m[0] + m[1] * m[1] + m[2] * m[2], up = m[4] * m[4] + m[5] * m[5] + m[6] * m[6], at = m[8] * m[8] + m[9] * m[9] + m[10] * m[10];
            world[3] = local[3] * sqrtf(fmaxf(right, fmaxf(up, at)));
        }
        memcpy(p->obj + 0x2c, world, 16);
        p->obj[3] &= 0xfeu;
        p->sphere_world = 1;
    }
    memcpy(p->sphere, p->obj + 0x2c, 16);
    p->sphere_done = 1;
    return 1;
}
/* 0896A09C and the range test of 0896E3E0 */
static int nl_local_light(const nrw_unit *u, nl_plan *p, uint32_t address, uint32_t *hit){
    nl_light light; nl_read(u, address, &light, sizeof light);
    nl_frame f; if (!nl_frame_current(u, light.frame, &f)) return 0;
    if (!nl_sphere(u, p)) return 0;
    const float *s = p->sphere;
    const float dx = s[0] - f.pos[0], dy = s[1] - f.pos[1], dz = s[2] - f.pos[2];
    const float d2 = (dx * dx + dy * dy) + dz * dz, reach = s[3] + light.radius;
    *hit = 0;
    if (!(d2 < reach * reach)) return 1;
    const uint32_t slot = NL_COUNT(p);
    if (slot < p->st[1] && !(light.radius == 0.0f)) {
        if (!nl_to_slot(u, p, address, slot)) return 0;
        const uint32_t c = NL_COUNT(p);
        NL_COUNT(p) = c + 1u;
        if (!nl_slot_on(p, c)) return 0;
    }
    *hit = 1;
    return 1;
}
static int nl_stamped(const nl_plan *p, uint32_t a){
    for (uint32_t i = 0; i < p->nstamp; i++) if (p->stamp_at[i] == a) return 1;
    return 0;
}
/* 0896E3E0 */
static int nl_build(const nrw_unit *u, uint32_t address, nl_plan *p){
    memset(p, 0, sizeof *p);
    p->atomic = address;
    /* a2_span: the three blocks must map, or the original stops */
    if (!nl_read(u, NL_GS, p->gs, NL_GS_BYTES) || !nl_read(u, NL_STATE, p->st, sizeof p->st) || !nl_read(u, NL_AMBIENT, p->amb, NL_AMBIENT_BYTES)) return 0;
    if (nl_word(u, NL_FLAGS) & 1u) { p->path = NL_PATH_OFF; return nl_flag(p, NL_GS_LIGHTING, 0); }
    nl_atomic atomic; nl_read(u, address, &atomic, sizeof atomic);
    uint32_t gflags; nl_read(u, atomic.geometry + 8u, &gflags, 4);
    p->rw = nl_word(u, NL_RW);
    if (!(gflags & 0x20u) || !nl_word(u, p->rw + 4u)) { p->path = NL_PATH_UNLIT; return nl_lighting(p, 0, 1u); }
    p->path = NL_PATH_LIT;
    p->mask = atomic.light_mask & 0xFFu;
    NL_PREV(p) = 0xFFFFFFFFu;   /* 08969ED8 */
    if (p->st[1] > NL_MAX_SLOTS) return 0;
    uint32_t used;
    if (!nl_world_lights(u, p, &used)) return 0;
    uint16_t stamp; nl_read(u, p->rw + 10u, &stamp, 2);
    p->stamp = (uint16_t)(stamp + 1u);
    const uint32_t sectors = address + (uint32_t)offsetof(nl_atomic, sectors);
    uint32_t guard = 0;
    for (uint32_t s = nl_word(u, sectors); s != sectors; s = nl_word(u, s)) {
        if (++guard > NL_LOOP) return 0;
        const uint32_t lights = nl_word(u, s + 8u) + 64u;   /* the tie's sector: its light list */
        for (uint32_t n = nl_word(u, lights); n != lights; n = nl_word(u, n)) {
            if (++guard > NL_LOOP) return 0;
            const uint32_t la = nl_word(u, n + 8u);
            if (!la) continue;
            nl_light light;
            if (!nl_read(u, la, &light, sizeof light)) continue;   /* psp_mem_ptr NULL: skipped */
            const uint16_t now = nl_stamped(p, la) ? p->stamp : light.stamp;
            if (now == p->stamp || !(p->mask & light.flags)) continue;
            if (p->nstamp >= NL_STAMPS) return 0;
            p->stamp_at[p->nstamp++] = la;
            uint32_t hit;
            if (!nl_local_light(u, p, la, &hit)) return 0;
            used |= hit;
        }
    }
    const uint32_t off = ~NL_USED(p) & NL_PREV(p);   /* 08969D9C */
    if (off) for (uint32_t i = 0; i < p->st[1]; i++) if ((1u << (i & 31u)) & off) { if (!nl_slot_off(p, i)) return 0; }
    NL_PREV(p) = NL_USED(p);
    p->any = used;
    return nl_lighting(p, used, 1u);
}
static void nl_fill(const nl_plan *p, nrw_lightset *ls){
    memset(ls, 0, sizeof *ls);
    ls->atomic = p->atomic;
    ls->lit = nl_ld(p->gs, NL_GS_LIGHTING + 4u);
    ls->any = p->any;
    ls->used = NL_USED(p); ls->count = NL_COUNT(p);
    for (unsigned i = 0; i < 4; i++) if (nl_ld(p->gs, NL_GS_SLOT + 8u * i + 4u)) ls->slot_on |= 1u << i;
    for (unsigned i = 0; i < 4; i++) if (p->written >> i & 1u) ls->lamp[i] = p->lamp[i];
    memcpy(ls->ambient, p->amb + 16, 16); memcpy(ls->world_ambient, p->amb + 16, 16);
    ls->ambient_rgba = nl_ld(p->amb, 0u); ls->ambient_on = nl_ld(p->amb, 0x9Cu);
    memcpy(ls->lights, p->stamp_at, sizeof ls->lights); ls->nlights = p->nstamp;
}

/* ---- the package entries ---------------------------------------------------- */
static nl_plan nl_one;   /* R8: one unit at a time */
int nrw_lights_gather(const nrw_unit_info *info, nrw_lightset *out){
    if (!out) return NRW_FALLBACK;
    memset(out, 0, sizeof *out);
    if (!info || !info->atomic) return NRW_FALLBACK;
    if (!nl_build(NULL, info->atomic, &nl_one)) return NRW_FALLBACK;
    nl_fill(&nl_one, out);
    return NRW_DONE;
}
int nrw_lights_apply(nrw_unit *u, const nrw_lightset *ls){
    if (!u || !ls || u->emitted || u->exit.overflow) return NRW_FALLBACK;
    nl_plan *p = &nl_one;
    if (!nl_build(u, ls->atomic, p)) return NRW_FALLBACK;
    nrw_lightset check; nl_fill(p, &check);
    if (memcmp(&check, ls, sizeof check)) return NRW_FALLBACK;   /* guest memory moved since the gather */
    /* the declared exits, in the original's store order where they overlap */
    int ok = nrw_exit_guest(u, NL_GS + NL_GS_LIGHTING, p->gs + NL_GS_LIGHTING, NL_GS_BYTES - NL_GS_LIGHTING, NRW_C_EXACT);
    ok &= nrw_exit_guest(u, NL_STATE, p->st, sizeof p->st, NRW_C_EXACT);
    ok &= nrw_exit_guest(u, NL_AMBIENT, p->amb, 16, NRW_C_EXACT);
    ok &= nrw_exit_guest(u, NL_AMBIENT + 16u, p->amb + 16, 16, NRW_C_FLOAT);
    ok &= nrw_exit_guest(u, NL_AMBIENT + 32u, p->amb + 32, NL_AMBIENT_BYTES - 32u, NRW_C_EXACT);
    if (p->path == NL_PATH_LIT) {
        ok &= nrw_exit_guest(u, p->rw + 10u, &p->stamp, 2, NRW_C_EXACT);
        for (uint32_t i = 0; i < p->nstamp; i++) ok &= nrw_exit_guest(u, p->stamp_at[i] + (uint32_t)offsetof(nl_light, stamp), &p->stamp, 2, NRW_C_EXACT);
        if (p->sphere_local) {
            ok &= nrw_exit_guest(u, p->atomic + 0x1cu, p->obj + 0x1c, 16, NRW_C_FLOAT);
            ok &= nrw_exit_guest(u, p->atomic + 0x4cu, p->obj + 0x4c, 4, NRW_C_EXACT);
        }
        if (p->sphere_world) ok &= nrw_exit_guest(u, p->atomic + 0x2cu, p->obj + 0x2c, 16, NRW_C_FLOAT);
        if (p->sphere_local || p->sphere_world) ok &= nrw_exit_guest(u, p->atomic + 3u, p->obj + 3, 1, NRW_C_EXACT);
        if (p->packed) {   /* vf2iz lanes, vi2uc word, the 1.0 pair and 255 the sequence leaves */
            uint32_t v[7];
            memcpy(v, p->vq, 16); v[4] = p->vpacked;
            const float one = 1.0f, k255 = 255.0f;
            memcpy(&v[5], &one, 4); memcpy(&v[6], &one, 4);
            ok &= nrw_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[0]), v, sizeof v, NRW_C_EXACT);
            ok &= nrw_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[8]), &k255, 4, NRW_C_EXACT);
        }
    }
    if (!ok) return NRW_FALLBACK;
    /* the libgu leaves on the working state */
    for (unsigned l = 0; l < 4; l++) {
        if (!(p->written >> l & 1u)) continue;
        const ngu_lamp *s = &p->lamp[l];
        ngu_lamp *d = &u->s.l.light[l];
        NRW_PUT(u, NGU_BLK_LIGHT, d->ambient, s->ambient);                   /* ngu_light_color 0 */
        NRW_PUT(u, NGU_BLK_LIGHT, d->diffuse, s->diffuse);                   /* ngu_light_color 1 */
        NRW_PUT(u, NGU_BLK_LIGHT, d->atten[0], s->atten[0]);                 /* ngu_light_att */
        NRW_PUT(u, NGU_BLK_LIGHT, d->atten[1], s->atten[1]);
        NRW_PUT(u, NGU_BLK_LIGHT, d->atten[2], s->atten[2]);
        NRW_PUT(u, NGU_BLK_LIGHT, d->type, s->type);                         /* ngu_light */
        NRW_PUT(u, NGU_BLK_LIGHT, d->comps, s->comps);
        NRW_PUTN(u, NGU_BLK_LIGHT, d->pos, s->pos, sizeof d->pos);
        if (s->type != 0) {                                                  /* ngu_light_spot */
            NRW_PUT(u, NGU_BLK_LIGHT, d->spot_exp, s->spot_exp);
            NRW_PUT(u, NGU_BLK_LIGHT, d->spot_cutoff, s->spot_cutoff);
            NRW_PUTN(u, NGU_BLK_LIGHT, d->dir, s->dir, sizeof d->dir);
        }
    }
    for (uint32_t i = 0; i < p->nen; i++) nrw_set_enable(u, p->en_bit[i], p->en_on[i]);
    return NRW_DONE;
}
