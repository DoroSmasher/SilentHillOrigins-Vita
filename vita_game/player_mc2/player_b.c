/* player_b: PLAYER TICK part B as plain Vita C (see player_b.h). Semantic ports from REA
 * (sho-rea-decomp/seeded/functions/0x<addr>.c), argument order checked against the generated MIPS
 * where REA lost it (08843844, 0880A918, 08822F7C). Guest objects stay in guest memory and are
 * read / written with the runtime's accessors (psp_read* / psp_write*: write stamps included).
 *
 * Class methods: the player's vtable 08CFBA00 resolves every slot these bodies use to a field
 * or a constant (REA of each target):
 *   +0x020/24 08821098 place at matrix     +0x09C 0882D6FC nothing (monsters: navmesh)
 *   +0x114 08831ACC  C+0x1968 (anchor state)   +0x14C 0882D800 C+0xC42 (displacement held)
 *   +0x154 0882D808  0 (teleport allowed)      +0x20C 0882D950 C+0xAF4 & 0x2000 (finisher lock)
 *   +0x22C 08830050  attack window || C+0x1A44 +0x264 08831AD4 C+0x1A10 (speed scale)
 *   +0x2CC 08830DEC  C+0x17C0 (anchor heading) +0x2D4 08830E18 C+0x17A0 (wanted facing)
 *   +0x2E4 08830EC4  C+0x1788 (stick speed)    +0x2EC 08830ECC 0
 *   +0x36C 0882F538  delayed hit -> damage     +0x374 088329DC timed attachment event (boundary)
 *   +0x35C 08832878  scripted contact update (boundary)
 * Enemies seen by the finisher (all four enemy classes of us_boot.elf, ELF scan of every table
 * holding a +0x7C stun getter): main vtables 08CFACC8 / 08CFB360 / 08CFA100 / 08CFBFB8, +0x7C =
 * byte E+0x2AA0 (08829CE4, 0882D204, 0881FAF8, 0883C260), +0x84 = byte E+0x2AA2 (08829CEC,
 * 0882D20C, 0881FB00, 0883C268); character +0x19C "alive" = hp > 0 && life < 3 in every class of
 * the game (08828900, 0882CFC4, 0881F8B8, 0883C020, 0882D880, 088223C4, 0888B558).
 *
 * Not reachable for the player (kept as counted no-ops, player_b_stats.unreachable):
 *   - grab start 08828308 needs graph state "GrabStart": the player's two graph definitions in the
 *     172 F4 recordings have 214 state names and none is GrabStart;
 *   - grab align 088283FC works only with a partner in C+0xB60: written by 08828308 (above), set
 *     to 0 by 08822BC8 / 08822C1C / 08823844 and by no other function of REA. The counter
 *     C+0x13F4 is still counted down as the game does.
 *
 * Boundaries (one guest call each, events only; player_b_stats.boundary):
 *   0890D978 message bus via svc_msg_post (listeners of other subsystems): grab, death word
 *     C+0xB80, weapon-hit / break / piece messages 08D8B298, 08D8B200, 08D8B2A8;
 *   089769E8 RwFrameCreate / 08976AD0 RwFrameDestroy: RenderWare's frame free list and the frame
 *     plugins' constructors / destructors (allocator + other subsystems' plugins), weapon break /
 *     piece removal only;
 *   088823F0 RpWorldRemoveLight: frees the light's sector ties through the free list;
 *   0880A52C material-animation stop (state 3): RpGeometryLock / Unlock re-instancing (render)
 *     and the morph buffer free (allocator), once per finished material animation;
 *   player vtable +0x374 088329DC: the state's timed attachment event (effects manager slots,
 *     088279A8 projectile / trail setup), once per attack clip;
 *   player vtable +0x35C 08832878: only when C+0xC0E (scripted character definition; 0 in every
 *     recording), the character state machine of the characters subsystem.
 * Level mesh queries use the native mesh (sho_wcol_segment_host, world_collision.inc); when it
 * cannot answer (switched off / no mesh) the query counts as no hit (probe_nomesh). */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>   /* only pb_guest_f: the float argument of one boundary call */
#include "player_b.h"
#include "../services_mc/services_mc.h"

player_b_stats_t player_b_stats;

/* other native subsystems (plain C), weak so a host build without them links */
int sho_wcol_segment_host(uint32_t world, const float p0[3], const float p1[3], float hit[3], float n[3]) __attribute__((weak));
uint32_t g1_broadphase_replace_bounds(uint32_t bp, uint32_t obj, uint32_t bounds) __attribute__((weak));   /* 0899EFA4 */
uint32_t psp_sysmem_alloc(uint32_t size, int from_high) __attribute__((weak));
uint32_t psp_call_guest(uint32_t fn, const uint32_t *args, int count) __attribute__((weak));

/* ---- game addresses ------------------------------------------------------------------------ */
#define G_WORLD       0x08D8BF40u   /* +0x14 the player (088DB798) */
#define G_LEVEL       0x089EF088u   /* -> +8 world, +0xC zone; zone +0x78 collision mesh, +0x54 RpWorld */
#define G_ENEMIES     0x089EFDA8u   /* AI director: +8 count, +0xC enemies E */
#define G_RW          0x08CF8634u   /* RwEngineInstance */
#define G_MATRIX_MOD  0x08D8AB60u   /* matrix module offset (tolerances +0xC) */
#define G_CTYPE       0x089E5CA1u   /* the C library's ctype table (bit 0: upper case) */
#define G_LIGHT_WORLD 0x08CF8284u   /* light plugin offset: the world the light is in */
#define G_ALPHA_ATOM  0x089F5440u   /* atomic alpha plugin offset */
#define G_ALPHA_CLUMP 0x089F5450u   /* clump alpha plugin offset */
#define G_MANIM_EXT   0x08CF7FE0u   /* material-animation plugin offset in the animated object */
#define G_MANIM_GEO   0x08CF7FD8u   /* its plugin offset in the geometry (channel count) */
#define G_VOLUMES     0x089EE800u   /* first water / trigger volume, +0x174 next */
#define G_GRAVITY_GND 0x089EE4FCu   /* downward speed while grounded against a wall */
#define G_PIECE_LIGHT 0x08D8B2F0u   /* broken-weapon light: radius, colour bytes +4..+7 */
#define G_MSG_GRAB    0x08D8B078u
#define G_MSG_HIT     0x08D8B298u
#define G_MSG_BREAK   0x08D8B200u
#define G_MSG_PIECES  0x08D8B2A8u
#define F_FRAME_CREATE  0x089769E8u
#define F_FRAME_DESTROY 0x08976AD0u
#define F_WORLD_RMLIGHT 0x088823F0u
#define F_MANIM_STOP    0x0880A52Cu
#define F_ALPHA_RENDER  0x088E0400u   /* render callback installed while an atomic is see-through */
#define F_ATOMIC_RENDER 0x0895A32Cu   /* RenderWare's default atomic render callback */
#define F_MANIM_LOOP_CB 0x0880A918u   /* the only loop callback the game installs (0880A678) */

/* ---- memory -------------------------------------------------------------------------------- */
static inline uint32_t r32(uint32_t a){ return psp_read32(a); }
static inline uint16_t r16(uint32_t a){ return psp_read16(a); }
static inline uint8_t  r8(uint32_t a){ return psp_read8(a); }
static inline float    rf(uint32_t a){ return psp_read_f32(a); }
static inline void w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void w16(uint32_t a, uint16_t v){ psp_write16(a, v); }
static inline void w8(uint32_t a, uint8_t v){ psp_write8(a, v); }
static inline void wf(uint32_t a, float v){ psp_write_f32(a, v); }

typedef struct { float x, y, z; } v3;
static inline v3 V(float x, float y, float z){ v3 r = { x, y, z }; return r; }
static inline v3 rv(uint32_t a){ return V(rf(a), rf(a + 4u), rf(a + 8u)); }
static inline void wv(uint32_t a, v3 v){ wf(a, v.x); wf(a + 4u, v.y); wf(a + 8u, v.z); }
static inline void cp3(uint32_t d, uint32_t s){ w32(d, r32(s)); w32(d + 4u, r32(s + 4u)); w32(d + 8u, r32(s + 8u)); }
static inline v3 vadd(v3 a, v3 b){ return V(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 vsub(v3 a, v3 b){ return V(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 vscl(v3 a, float s){ return V(a.x * s, a.y * s, a.z * s); }
static inline float vdot(v3 a, v3 b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
/* the game's normalise (0899617C and the inline copies): 1/|v| only when |v| > 0 */
static inline v3 vnorm(v3 a){ float l = sqrtf(vdot(a, a)); if (l > 0.0f) l = 1.0f / l; return vscl(a, l); }

/* character fields */
#define CH_FRAME 0x38u
#define CH_GRAPH 0x2B8u
static inline uint32_t frame_of(uint32_t C){ return r32(C + CH_FRAME); }   /* RwFrame: matrix +0x10 (right, up +0x20, at +0x30, pos +0x40) */
static inline v3 frame_pos(uint32_t C){ return rv(frame_of(C) + 0x40u); }  /* 0883E1D0 / 0883E200 */

/* guest scratch (pointer arguments of boundary calls and the broadphase box) */
static uint32_t pb_scratch_block;
static uint32_t pb_scratch(void){
    if (!pb_scratch_block && &psp_sysmem_alloc) pb_scratch_block = psp_sysmem_alloc(128u, 1);
    return pb_scratch_block;
}
static uint32_t pb_guest(uint32_t fn, const uint32_t *args, int n){
    if (!&psp_call_guest) { player_b_stats.unmapped++; return 0; }
    player_b_stats.boundary++;
    return psp_call_guest(fn, args, n);
}
/* the same with a float argument in f12 (psp_call_guest saves the register file before the call
 * and restores it after, so f12 is set here and nothing else of the file is touched) */
static uint32_t pb_guest_f(uint32_t fn, const uint32_t *args, int n, float f12){
    const float keep = psp_cpu.f[12];
    psp_cpu.f[12] = f12;
    const uint32_t r = pb_guest(fn, args, n);
    psp_cpu.f[12] = keep;
    return r;
}

/* ==== RenderWare services (native) ========================================================== */
/* 08976C2C RwFrameUpdateObjects */
static void frame_dirty(uint32_t frame){ if (frame) svc_frame_dirty(frame); }
/* 08991D14 RwMatrixUpdate */
static void matrix_update(uint32_t m){ w32(m + 0xCu, r32(m + 0xCu) & 0xFFFDFFFCu); }
/* 0897C2F0 RwObjectHasFrameSetFrame (lights, atomics): unlink from the old frame's object list
 * (+8 next, +0xC prev pointer), link at the head of the new frame's list (+0x90), dirty it. */
static void object_set_frame(uint32_t obj, uint32_t frame){
    if (r32(obj + 4u)) {
        const uint32_t next = r32(obj + 8u);
        w32(r32(obj + 0xCu), next);
        w32(next + 4u, r32(obj + 0xCu));
    }
    w32(obj + 4u, frame);
    if (frame) {
        w32(obj + 8u, r32(frame + 0x90u));
        w32(obj + 0xCu, frame + 0x90u);
        w32(r32(frame + 0x90u) + 4u, obj + 8u);
        w32(frame + 0x90u, obj + 8u);
        frame_dirty(frame);
    }
}
/* 0895BA04 RpAtomicSetFrame */
static void atomic_set_frame(uint32_t atomic, uint32_t frame){
    object_set_frame(atomic, frame);
    w8(atomic + 3u, (uint8_t)(r8(atomic + 3u) | 1u));
}
/* 0895AFEC RpClumpForAllAtomics: list at clump+8 (node = atomic + 0x40), next read first */
typedef int (*atomic_cb)(uint32_t atomic, void *ctx);
static void clump_for_atomics(uint32_t clump, atomic_cb cb, void *ctx){
    const uint32_t head = clump + 8u;
    for (uint32_t n = r32(head), guard = 0; n != head && guard < 4096u; guard++) {
        const uint32_t atomic = n - 0x40u;
        n = r32(n);
        if (!cb(atomic, ctx)) break;
    }
}
static int count_cb(uint32_t atomic, void *ctx){ (void)atomic; (*(int32_t *)ctx)++; return 1; }   /* 0895A2D0 */
/* 08991D30 RwMatrixMultiply out = a * b (rows: right, up, at, pos), flags a & b */
static void mat_mul(float out[16], const float a[16], const float b[16]){
    float d[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            d[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (r == 3 ? b[12 + c] : 0.0f);
    uint32_t fa, fb; memcpy(&fa, &a[3], 4); memcpy(&fb, &b[3], 4); fa &= fb; memcpy(&d[3], &fa, 4);
    d[7] = d[11] = 0.0f; d[15] = 1.0f;
    memcpy(out, d, 64);
}
static void mat_get(float m[16], uint32_t a){ for (uint32_t i = 0; i < 16u; i++) m[i] = rf(a + 4u * i); }
static void mat_put(uint32_t a, const float m[16]){ for (uint32_t i = 0; i < 16u; i++) wf(a + 4u * i, m[i]); }
/* 08979E28 / 08979EB8 frame hierarchy sync from root `f`: LTM (+0x50) = modelling (+0x10) for
 * the root when its flags have bit 2, children LTM = modelling * parent LTM; flags &= ~4 / 0xFA. */
static void frame_sync_children(uint32_t f, uint32_t inherited, int depth){
    for (uint32_t guard = 0; f && guard < 1024u && depth < 64; f = r32(f + 0x9Cu), guard++) {
        const uint32_t flags = inherited | r8(f + 3u);
        if (flags & 4u) {
            float l[16], p[16], o[16];
            mat_get(l, f + 0x10u); mat_get(p, r32(f + 4u) + 0x50u);
            mat_mul(o, l, p); mat_put(f + 0x50u, o);
            w8(f + 3u, (uint8_t)(r8(f + 3u) & 0xFBu));
        }
        frame_sync_children(r32(f + 0x98u), flags, depth + 1);
    }
}
static void frame_sync(uint32_t root){
    const uint8_t flags = r8(root + 3u);
    if (flags & 4u) for (uint32_t i = 0; i < 64u; i += 4u) w32(root + 0x50u + i, r32(root + 0x10u + i));
    frame_sync_children(r32(root + 0x98u), flags, 0);
    w8(root + 3u, (uint8_t)(flags & 0xFAu));
}
/* 08976CA0 RwFrameGetLTM */
static uint32_t frame_ltm(uint32_t f){
    const uint32_t root = r32(f + 0xA0u);
    if (r8(root + 3u) & 1u) frame_sync(root);
    return f + 0x50u;
}
/* 08991BDC RwMatrixOptimize(m, 0): flag bits from the normal / orthogonal / identity errors
 * (089918C4, 08991844, 08991958) against the module's tolerances. */
static void matrix_optimize(uint32_t m){
    float a[16]; mat_get(a, m);
    const uint32_t tol = r32(G_RW) + r32(G_MATRIX_MOD) + 0xCu;
    const float n0 = vdot(V(a[0], a[1], a[2]), V(a[0], a[1], a[2])) - 1.0f;
    const float n1 = vdot(V(a[4], a[5], a[6]), V(a[4], a[5], a[6])) - 1.0f;
    const float n2 = vdot(V(a[8], a[9], a[10]), V(a[8], a[9], a[10])) - 1.0f;
    const float en = n0 * n0 + n1 * n1 + n2 * n2;
    const float o0 = a[4] * a[8] + a[5] * a[9] + a[6] * a[10], o1 = a[8] * a[0] + a[9] * a[1] + a[10] * a[2];
    const float o2 = a[0] * a[4] + a[1] * a[5] + a[2] * a[6];
    const float eo = o0 * o0 + o1 * o1 + o2 * o2;
    const int normal = en <= rf(tol), ortho = eo <= rf(tol + 4u);
    int ident = 0;
    if (normal && ortho) {
        const float ei = (a[0] - 1.0f) * (a[0] - 1.0f) + a[1] * a[1] + a[2] * a[2] + a[4] * a[4] + (a[5] - 1.0f) * (a[5] - 1.0f) + a[6] * a[6]
                       + a[8] * a[8] + a[9] * a[9] + (a[10] - 1.0f) * (a[10] - 1.0f) + a[12] * a[12] + a[13] * a[13] + a[14] * a[14];
        ident = ei <= rf(tol + 8u);
    }
    uint32_t fl = r32(m + 0xCu);
    fl = normal ? fl | 1u : fl & ~1u;
    fl = ortho ? fl | 2u : fl & ~2u;
    fl = ident ? fl | 0x20000u : fl & ~0x20000u;
    w32(m + 0xCu, fl);
}
/* 08995EEC RwV3dTransformPoint (089962C8 forwards to it): in * M + pos */
static v3 xform_point(v3 p, uint32_t m){
    return vadd(vadd(vadd(vscl(rv(m), p.x), vscl(rv(m + 0x10u), p.y)), vscl(rv(m + 0x20u), p.z)), rv(m + 0x30u));
}
/* 0895D544 RpLightSetColor: colour, "grey" byte +3 when r == g == b */
static void light_set_color(uint32_t light, const float c[4]){
    for (uint32_t i = 0; i < 4u; i++) wf(light + 0x18u + 4u * i, c[i]);
    w8(light + 3u, (uint8_t)(c[0] == c[1] && c[0] == c[2]));
}

/* ==== level mesh ============================================================================ */
static uint32_t level_mesh(void){
    const uint32_t level = r32(G_LEVEL), zone = level ? r32(level + 0xCu) : 0u;
    return zone ? r32(zone + 0x78u) : 0u;   /* 0887E5B4 */
}
/* 0892DA48 through the native mesh: 1 hit (point, plane normal), 0 none */
static int mesh_segment(uint32_t world, v3 a, v3 b, v3 *hit, v3 *n){
    if (!world) return 0;
    if (!&sho_wcol_segment_host) { player_b_stats.probe_nomesh++; return 0; }
    const float p0[3] = { a.x, a.y, a.z }, p1[3] = { b.x, b.y, b.z };
    float q[3], nn[3];
    const int r = sho_wcol_segment_host(world, p0, p1, q, nn);
    if (r < 0) { player_b_stats.probe_nomesh++; return 0; }
    if (r) { *hit = V(q[0], q[1], q[2]); *n = V(nn[0], nn[1], nn[2]); }
    return r;
}

/* ==== the animation graph's named flag registry (C+0x2B8) ================================== */
/* 088FDE68 strnicmp (the game's ctype table) */
static int lower(int c){ return (r8(G_CTYPE + (uint32_t)(uint8_t)c) & 1u) ? c + 32 : c; }
static int name_cmp(uint32_t a, uint32_t b, int n){
    for (; n > 0; n--, a++, b++) {
        const int ca = r8(a), cb = r8(b);
        if (lower(ca) != lower(cb) || !ca || !cb || n == 1) return lower(ca) - lower(cb);
    }
    return 0;
}
/* 0889BD24 */
static uint32_t name_hash(uint32_t s, int n){
    uint32_t h = 0;
    for (uint8_t c = r8(s); c && n; n--, c = r8(++s)) h = (h * 7u) ^ (uint32_t)(int32_t)(int8_t)(c & 0xDFu) ^ (h >> 29);
    return h;
}
/* 088A5314 find / 088A53A4 make (type 1 bool, 2 int, 3 float); the ref caches the slot (+4). */
static uint32_t reg_slot(uint32_t g, uint32_t ref, uint32_t type){
    uint32_t e = r32(ref + 4u);
    if (e) return e;
    const uint32_t name = r32(ref);
    for (uint32_t k = 0; k < 64u && !e; k++) if (!name_cmp(g + 32u * k + 8u, name, 20)) e = g + 32u * k;
    for (uint32_t k = 0; k < 64u && !e; k++) {
        const uint32_t slot = g + 32u * k;
        if (r32(slot)) continue;
        uint32_t i = 0;                                        /* 088FDFB8 strncpy, zero padded */
        for (uint8_t c = 1; i < 20u && c; i++) { c = r8(name + i); w8(slot + 8u + i, c); }
        for (; i < 20u; i++) w8(slot + 8u + i, 0);
        w32(slot, type);
        w32(slot + 28u, name_hash(slot + 8u, 20));
        e = slot;
    }
    w32(ref + 4u, e);   /* 0 when the registry is full: the game then writes at address 4 */
    return e;
}
static void reg_bool(uint32_t C, uint32_t ref, int v){ const uint32_t e = reg_slot(C + CH_GRAPH, ref, 1u); if (e) w32(e + 4u, (uint32_t)v & 0xFFu); }
static void reg_int(uint32_t C, uint32_t ref, uint32_t v){ const uint32_t e = reg_slot(C + CH_GRAPH, ref, 2u); if (e) w32(e + 4u, v); }
static void reg_float(uint32_t C, uint32_t ref, float v){ const uint32_t e = reg_slot(C + CH_GRAPH, ref, 3u); if (e) wf(e + 4u, v); }

/* ==== animation state / clocks ============================================================== */
static inline uint32_t graph_state(uint32_t C, int32_t index){   /* 088A4F9C - 4 */
    const uint32_t g = C + CH_GRAPH;
    if (index < 0) index = (int32_t)r32(g + 0x80Cu);
    return r32(r32(g + 0x804u) + 8u) + (uint32_t)index * 0x98u;
}
static inline float clip_time(uint32_t C){ return rf(r32(C + 0x168u) + 4u); }                  /* 08805E34 */
static inline float blend_time(uint32_t C){                                                     /* 08805E5C */
    return (r32(C + 0xE4u) && r8(C + 0x255u)) ? rf(r32(C + 0x16Cu) + 4u) : 0.0f;
}
static inline float clip_length(uint32_t C){ const uint32_t clip = r32(r32(C + 0x168u)); return clip ? rf(clip + 0xCu) : 0.0f; }   /* 08805E88 */
/* 088A5220: `t` inside one of the current state's windows (+0x74 count, +0x8C records of 12:
 * start, end); the window index into g+0x830. 1 = inside. */
static int graph_window(uint32_t C, float t){
    const uint32_t g = C + CH_GRAPH, st = graph_state(C, -1);
    const int32_t n = (int32_t)r32(st + 0x74u);
    const uint32_t w = r32(st + 0x8Cu);
    for (int32_t i = 0; i < n; i++)
        if (rf(w + 12u * (uint32_t)i) <= t + rf(g + 0x814u) && t < rf(w + 12u * (uint32_t)i + 4u)) { w32(g + 0x830u, (uint32_t)i); return 1; }
    return 0;
}
/* vtable +0x22C, 08830050 -> 0882257C: in an attack window, or C+0x1A44 */
static int player_attacking(uint32_t C){
    if (r32(C + 0xAF4u) & 0x40u) {
        if (graph_window(C, r8(C + 0x255u) ? blend_time(C) : clip_time(C))) return 1;
    }
    return r8(C + 0x1A44u) != 0;
}

/* ==== body capsule groups (0880864C) ======================================================= */
/* 0899F110(world, obj, group): broadphase group of the object (089BCF7C), its stored box (0899F090
 * / 089BCA84: tree box grown by the margin, only while the object is active) back into the
 * broadphase (0899EFA4). */
static void object_group(uint32_t world, uint32_t obj, uint16_t group){
    const uint32_t bp = r32(world), idx = r16(obj + 0x20u);
    w16(bp + idx * 2u + 0xB810u, group);
    uint32_t box = 0;
    if (r32(r32(world + 0x68u) + (idx >> 5) * 4u) & (1u << (idx & 31u))) {
        box = pb_scratch();
        if (box) {
            const uint32_t src = bp + idx * 0x20u;
            const float m = rf(bp + 0xC014u);
            for (uint32_t i = 0; i < 3u; i++) { wf(box + 4u * i, rf(src + 4u * i) - m); wf(box + 16u + 4u * i, rf(src + 16u + 4u * i) + m); }
        } else player_b_stats.unmapped++;
    }
    if (&g1_broadphase_replace_bounds) g1_broadphase_replace_bounds(world, obj, box);
}
static void capsules_mask(uint32_t owner, uint32_t mask){
    const uint32_t old = r32(owner + 0x18u);
    w32(owner + 0x18u, mask);
    for (uint32_t g = 0; g < r32(owner + 4u) && g < 64u; g++) {
        const uint32_t ga = r32(owner + 8u) + g * 12u;
        const int on = (mask & r32(ga + 4u)) != 0;
        if (((old & r32(ga + 4u)) != 0) == on) continue;
        player_b_stats.caps_mask++;
        for (uint32_t i = 0; i < r32(ga) && i < 64u; i++) {
            const uint32_t cap = r32(ga + 8u) + i * 0xA0u, inst = r32(cap + 0x60u);
            object_group(r32(inst + 0x24u), inst, (uint16_t)(r32(cap + (on ? 0x74u : 0x78u)) & 0xFFFFu));
        }
    }
}

/* ==== delayed hit (vtable +0x36C = 0882F538) ============================================== */
static void player_damage(uint32_t C, float amount){
    if (r8(C + 0x1A60u)) { wf(C + 0x1A64u, rf(C + 0x1A64u) + amount); return; }   /* invulnerable: damage kept */
    if (r8(C + 0x188Du)) w8(C + 0xEB4u, 0);
    /* 08823474 */
    if (!r8(C + 0xEB4u) && rf(C + 0xB6Cu) > 0.0f) {
        amount *= rf(C + 0xEB0u);
        const float hp = rf(C + 0xB6Cu) - amount;
        wf(C + 0xB70u, amount); wf(C + 0xB6Cu, hp);
        if (hp <= 0.0f) {
            wf(C + 0xB6Cu, 0.0f);
            if ((int16_t)r16(C + 0xB86u) > 0) svc_msg_post(r32(C + 0xB80u), C);
        } else if (r8(C + 0xC0Du) && r32(C + 0xEB8u)) {
            wf(r32(C + 0xEB8u) + 0x2Cu, 0.1f);                 /* 08843844: force-field pulse */
        }
    }
    /* 08823100: dying -> next life stage */
    if (rf(C + 0xB6Cu) <= 0.0f) {
        const uint32_t life = r32(C + 0xEA4u);
        if (life < 5u) {
            static const uint32_t next[5] = { 1u, 2u, 3u, 4u, 0u };
            if (life != 4u) w32(C + 0xEA8u, next[life]);
        }
        player_b_stats.deaths++;
    }
}

/* ==== locomotion: 08825FC4 for the player ================================================== */
static void player_move(uint32_t C, float dt){
    const uint32_t g = C + CH_GRAPH, st = graph_state(C, -1);
    /* gravity mode from the state flags (088A51C8): 1 normal, 2 alternative while DB0 */
    {   const uint32_t f = r32(st + 0x24u);
        const int mode = (f & 0x1000u) ? 2 : (f & 1u) ? 1 : 2;
        w32(C + 0xD7Cu, mode == 1 ? r32(C + 0xD74u) : (r8(C + 0xDB0u) ? r32(C + 0xD78u) : r32(C + 0xD74u))); }
    /* state locomotion per second (088A50FC): x side +0x60, y up +0x64, z forward +0x5C */
    v3 loco = V(rf(st + 0x60u), rf(st + 0x64u), rf(st + 0x5Cu));
    const int anchored = (r32(C + 0xAF4u) & 0x80000u) != 0;
    if (anchored) {   /* +0x114 -> C+0x1968: the anchor state's locomotion (088A5178) */
        const uint32_t s2 = graph_state(C, (int32_t)r32(C + 0x1968u));
        loco = V(rf(s2 + 0x60u), rf(s2 + 0x64u), rf(s2 + 0x5Cu));
    }
    w32(C + 0xD98u, 0); w32(C + 0xD94u, 0); w32(C + 0xD90u, 0);
    float speed = rf(C + 0x1788u);                             /* +0x2E4 */
    v3 move = rv(C + 0xC50u);
    if (r8(C + 0xC0Au)) move = rv(C + 0x17A0u);                /* +0x2D4 */
    wv(C + 0xC50u, move);
    v3 fwd, side;
    if ((int32_t)r32(C + 0x40u) == 2 || fabsf(speed) > 0.2f) fwd = vnorm(move);
    else fwd = rv(C + 0xC60u);
    side = vnorm(V(fwd.z, 0.0f, -fwd.x));
    if (anchored) { fwd = rv(C + 0x17C0u); side = V(0, 0, 0); }   /* +0x2CC */
    wv(C + 0xC60u, fwd);
    if (r32(C + 0xB90u) && r8(C + 0xC43u)) {
        player_b_stats.moves++;
        if (fabsf(speed) < 0.1f) speed = 0.0f;
        v3 vel = vadd(vscl(fwd, loco.z), vscl(side, loco.x));
        vel.y += loco.y;
        const float k = rf(C + 0xDD0u) * rf(C + 0x2A0u);
        vel.x *= k; vel.z *= k;
        const float s = rf(C + 0x1A10u);                        /* +0x264: x and y as the game does */
        vel.x *= s; vel.y *= s;
        if (rf(C + 0xD7Cu) != 0.0f) {
            const float fall = rf(C + 0xD80u) + rf(C + 0xD7Cu) * dt;
            wf(C + 0xD80u, fall);
            vel.y += fall;
        }
        wv(C + 0xD90u, vel);
        if (r8(C + 0xDB2u) && vel.y < 0.0f) { w8(C + 0xDB3u, 1); w8(C + 0xDB2u, 0); }
        v3 d = vscl(vel, dt);
        if (r8(C + 0xC42u)) d = V(0, 0, 0);                    /* +0x14C */
        {   /* root motion in the frame's axes (or the clip's own axes while it turns the body) */
            const v3 rm = rv(C + 0x1B0u);
            const uint32_t m = frame_of(C) + 0x10u;
            v3 r = rv(m), u = rv(m + 0x10u), a = rv(m + 0x20u);
            if (r8(r32(C + 0x150u) + 0x2Eu)) { r = rv(C + 0x260u); u = rv(C + 0x270u); a = rv(C + 0x280u); }
            d = vadd(d, vadd(vadd(vscl(r, rm.x), vscl(u, rm.y)), vscl(a, rm.z)));
        }
        if (rf(C + 0xE1Cu) > 0.0f) {                           /* knockback */
            d = vadd(d, vscl(vscl(rv(C + 0xE30u), rf(C + 0xE20u)), dt));
            wf(C + 0xE20u, rf(C + 0xE20u) + rf(C + 0xE18u) * dt);
            wf(C + 0xE1Cu, rf(C + 0xE1Cu) - dt);
        }
        wv(C + 0xDA0u, d);
        const v3 pos = frame_pos(C);
        v3 target = vadd(pos, d);
        if (r8(C + 0xC40u)) {                                  /* combat clamp, horizontal */
            const v3 cl = rv(C + 0xC20u);
            const float dx = target.x - pos.x, dz = target.z - pos.z, cx = cl.x - pos.x, cz = cl.z - pos.z;
            if (cx * cx + cz * cz < dx * dx + dz * dz) { target = cl; w8(C + 0xC40u, 0); }
        }
        wv(C + 0xBE0u, target);
        /* +0x9C: nothing for the player. Body geometry present in the world (0899E5BC). */
        const uint32_t body = r32(C + 0xB90u), obj = r32(body + 0x4Cu);
        if (r32(obj + 0x24u)) svc_world_membership(r32(obj + 0x24u), obj, 1);
        const uint32_t inst = r32(r32(obj + 0x10u) + 4u);
        if (inst) {
            const v3 bpos = rv(C + 0xBD0u);
            const uint32_t level = r32(G_LEVEL);
            const uint32_t world = (r8(C + 0x139Bu) && r8(C + 0xC43u) && r32(level + 0xCu)) ? r32(r32(level + 0xCu) + 0x78u) : 0u;
            if (world) {
                /* wall trail (+0x13A0 normals, +0x13E0 heights, +0x13F0 count): drop the walls a probe
                 * toward them at their height no longer reaches (radius 08820FA8 + 0.08) */
                const float reach = rf(r32(r32(obj + 0x10u)) + 0x4Cu) + 0.08f;
                for (int32_t i = 0; i < (int32_t)r32(C + 0x13F0u) && i < 64; i++) {
                    v3 a = V(bpos.x, rf(C + 0x13E0u + 4u * (uint32_t)i) - 0.05f, bpos.z);
                    if (a.y - rf(C + 0xBD4u) < 0.15f) a.y = rf(C + 0xBD4u) + 0.15f;
                    v3 h, n;
                    if (mesh_segment(world, a, vadd(a, vscl(rv(C + 0x13A0u + 16u * (uint32_t)i), reach)), &h, &n)) continue;
                    const int32_t cnt = (int32_t)r32(C + 0x13F0u) - 1;
                    w32(C + 0x13F0u, (uint32_t)cnt);
                    player_b_stats.trail_drops++;
                    if (i != cnt) {
                        cp3(C + 0x13A0u + 16u * (uint32_t)i, C + 0x13A0u + 16u * (uint32_t)cnt);
                        w32(C + 0x13E0u + 4u * (uint32_t)i, r32(C + 0x13E0u + 4u * (uint32_t)cnt));
                        i--;
                    }
                }
                /* stand on the ground 1 above .. 2 below the body when its normal is up (> 0.6) */
                const float top = rf(C + 0xBD4u) + 1.0f;
                v3 h, n;
                player_b_stats.probes++;
                if (mesh_segment(world, V(target.x, top, target.z), V(target.x, top - 3.0f, target.z), &h, &n) && n.y > 0.6f) {
                    wf(C + 0xBE4u, h.y); target.y = h.y;
                }
            }
            /* slide along the remembered walls */
            target = rv(C + 0xBE0u);
            v3 step = vsub(target, bpos);
            int slid = 0;
            for (int32_t i = 0; i < (int32_t)r32(C + 0x13F0u) && i < 64; i++) {
                const v3 wn = rv(C + 0x13A0u + 16u * (uint32_t)i);
                const float into = vdot(step, wn);
                if (into > 0.0f) { step = vadd(step, vscl(wn, -into)); slid = 1; }
            }
            if (slid) { wv(C + 0xBE0u, vadd(bpos, step)); player_b_stats.slides++; }
            v3 bv = vscl(step, 1.0f / dt);
            if (r8(C + 0xDB1u) && r8(C + 0x139Cu)) bv.y = rf(G_GRAVITY_GND) * dt;
            const uint32_t rows = r32(r32(r32(inst) + 0x10u) + 8u);
            wv(rows + r32(inst + 4u) * 0x20u, bv);
        }
    }
    reg_float(C, C + 0xC94u, speed);
    (void)g;
}
/* 08822F7C: scripted character (definition flag C+0xC0E) */
static void player_scripted(uint32_t C, float dt){
    player_b_stats.scripted++;
    w32(C + 0xD98u, 0); w32(C + 0xD94u, 0); w32(C + 0xD90u, 0);
    reg_float(C, C + 0xC94u, 0.0f);
    /* boundary: vtable +0x35C (08832878, the state machine of the characters subsystem), f12 = dt */
    const uint32_t vt = r32(C + 0x3Cu);
    const uint32_t args[2] = { C + (uint32_t)(int32_t)(int16_t)r16(vt + 0x358u), 0u };
    (void)pb_guest_f(r32(vt + 0x35Cu), args, 2, dt);
    frame_dirty(frame_of(C));
}

/* ==== material (morph) animation: 0880A844 / 089485BC ======================================= */
/* obj: the animated object (+0x18 geometry); its plugin {weights, state, saved}; state {+0 def,
 * +4 time, +8 current key per channel, +0xC time in key per channel, +0x10 loop callback, +0x14
 * its data}; key (0x14): start, end, length, 1/length, next index (-1 end). */
static void manim_advance(uint32_t obj, float dt){
    const uint32_t ext = obj + r32(G_MANIM_EXT), st = r32(ext + 4u);
    const uint32_t keys = r32(st + 8u), times = r32(st + 0xCu);
    wf(st + 4u, rf(st + 4u) + dt);
    int looped = 0;
    for (uint32_t i = 0;; i++) {
        const uint32_t geo = r32(obj + 0x18u), cnt = r32(geo + r32(G_MANIM_GEO));   /* 089478B0 */
        if (i >= (cnt ? r32(cnt) : 0u) || i >= 256u) break;
        uint32_t k = r32(keys + 4u * i);
        if (!k) continue;
        float t = rf(times + 4u * i) + dt;
        wf(times + 4u * i, t);
        while (rf(k + 8u) < t) {
            t -= rf(k + 8u);
            wf(times + 4u * i, t);
            const int32_t next = (int32_t)r32(k + 0x10u);
            if (next == -1) { w32(keys + 4u * i, 0); k = 0; break; }
            const uint32_t nk = r32(r32(r32(st) + 4u) + 8u * i + 4u) + (uint32_t)next * 0x14u;
            looped |= nk < k;
            w32(keys + 4u * i, nk);
            k = nk;
        }
        if (k) wf(r32(ext) + 4u * i, rf(k) + t * rf(k + 0xCu) * (rf(k + 4u) - rf(k)));
    }
    if (looped && r32(st + 0x10u)) {
        player_b_stats.mat_loops++;
        if (r32(st + 0x10u) == F_MANIM_LOOP_CB) {
            const uint32_t p = r32(st + 0x14u);   /* 0880A918 -> 0880A804: a one-shot animation stops */
            if (obj && p && !r32(p + 0x4B4u)) w32(p + 0x4B8u, 3);
        } else player_b_stats.unreachable++;
    }
}
static void material_anim(uint32_t p, float dt){
    const int32_t track = (int32_t)r32(p + 0x4BCu), state = (int32_t)r32(p + 0x4B8u);
    if (track == -1 || !state) return;
    const uint32_t obj = r32(p + (uint32_t)track * 0x78u + 0x70u);
    if (!obj) return;
    player_b_stats.mat_anim++;
    if (state == 1) w32(p + 0x4B8u, 2);
    else if (state == 2) manim_advance(obj, dt * rf(p + 0x4C0u));
    else if (state == 3) { const uint32_t a[1] = { p }; player_b_stats.mat_stop++; (void)pb_guest(F_MANIM_STOP, a, 1); }
    const uint32_t geo = r32(obj + 0x18u);
    if (geo && r32(geo + 0x58u)) w32(geo + 8u, r32(geo + 8u) | 0x10000u);
}

/* ==== 08826FEC for the player ================================================================ */
int player_b_is_player(uint32_t C){ return C && r32(C + 0x3Cu) == PLAYER_B_VTABLE; }

void player_b_char_step(uint32_t C, float dt){
    player_b_stats.steps++;
    /* 1. 08828308: graph state "GrabStart" (not in the player's graph: see the top) */
    {   static const char want[] = "GrabStart";
        const uint32_t name = graph_state(C, -1) + 4u;
        uint32_t i = 0;
        while (i < sizeof want && r8(name + i) == (uint8_t)want[i]) i++;
        if (i == sizeof want) player_b_stats.unreachable++; }
    /* 2. grab align counter (088283FC: no partner for the player) */
    if (r32(C + 0x13F4u)) {
        w32(C + 0x13F4u, r32(C + 0x13F4u) - 1u);
        player_b_stats.align_ticks++;
        if (r32(C + 0xB60u)) player_b_stats.unreachable++;
    }
    /* 3. delayed hit */
    if (rf(C + 0xB5Cu) > 0.0f) {
        const float left = rf(C + 0xB5Cu) - dt;
        wf(C + 0xB5Cu, left);
        if (left <= 0.0f) { w32(C + 0xB5Cu, 0); player_b_stats.delayed_hits++; player_damage(C, rf(C + 0xB58u)); }
    }
    /* 4. body capsules follow the bones (08822CE4 / 088087F8), groups follow the attack window */
    if (r32(C + 0xC00u)) { svc_capsules_step(r32(C + 0xC00u)); player_b_stats.caps++; }
    {   const uint32_t mask = player_attacking(C) ? r32(C + 0xAF0u) : 0u;
        if (r32(C + 0xC00u)) capsules_mask(r32(C + 0xC00u), mask); }
    /* 5. clocks */
    {   const float t = clip_time(C);
        w32(C + 0xAD8u, r32(C + 0xAD4u)); wf(C + 0xAD4u, t);
        const float tb = blend_time(C);
        w32(C + 0xAE4u, r32(C + 0xAE0u)); wf(C + 0xAE0u, tb);
        w8(C + 0xB4Cu, (int32_t)r32(C + 0x174u) != -1);
        wf(C + 0xADCu, clip_length(C)); }
    /* 6. graph inputs */
    reg_bool(C, C + 0xD04u, r8(C + 0xD50u));
    reg_bool(C, C + 0xD0Cu, r8(C + 0xD51u));
    reg_bool(C, C + 0xD14u, r8(C + 0xD52u));
    reg_int(C, C + 0xD1Cu, r32(C + 0xD44u));
    reg_bool(C, C + 0xD24u, r8(C + 0xD53u));
    reg_float(C, C + 0xC8Cu, rf(C + 0xB6Cu));
    reg_float(C, C + 0xD2Cu, rf(C + 0xC84u));
    w8(C + 0xD50u, 0); w8(C + 0xD51u, 0); w8(C + 0xD52u, 0);
    /* 7. locomotion */
    if (!r8(C + 0xC0Eu)) player_move(C, dt); else player_scripted(C, dt);
    /* 8. facing: wanted facing, teleport (08822EF0; +0x154 = 0 for the player) */
    v3 face = rv(C + 0xC70u);
    if (r8(C + 0xC0Au) || r8(C + 0xDB5u)) face = rv(C + 0x17A0u);
    if (r8(C + 0xDB4u)) {
        w8(C + 0xDB4u, 0);
        face = rv(C + 0xDC0u);
        wv(C + 0xC60u, face); wv(C + 0xC50u, face); wv(C + 0xC70u, face);
        for (uint32_t i = 0; i < r32(C + 0x21Cu) && i < 64u; i++) {   /* running attachments restart */
            const uint32_t a = r32(C + 0x1DCu + 4u * i);
            if (r8(r32(a + 0x24u) + (uint32_t)r8(a + 0x28u) * 4u + 4u) == 2u) w16(a + 0x34u, (uint16_t)(r16(a + 0x34u) | 2u));
        }
        player_b_stats.teleports++;
    }
    face = vnorm(face);
    const uint32_t frame = frame_of(C), m = frame + 0x10u;
    wv(m + 0x20u, face);                                       /* at (0883E290) */
    wv(m, V(face.z, 0.0f, -face.x));                           /* right (0883E218): up x at, not normalised */
    wv(C + 0xC70u, face);
    const uint32_t mode = r32(C + 0x150u);
    if (r8(mode + 0x2Eu)) {
        /* 08991DA0(m, y axis, C+0x258 degrees, pre-concat) and the frame dirty */
        player_b_stats.rotate++;
        const float a = rf(C + 0x258u) * 0.017453292f, co = cosf(a), si = sinf(a);
        const v3 r = rv(m), at = rv(m + 0x20u);
        wv(m, vsub(vscl(r, co), vscl(at, si)));
        wv(m + 0x20u, vadd(vscl(r, si), vscl(at, co)));
        w32(m + 0xCu, r32(m + 0xCu) & 3u);
        frame_dirty(frame);
        const v3 nat = rv(m + 0x20u);
        wv(C + 0xC60u, nat); wv(C + 0xC50u, nat); wv(C + 0xC70u, nat);
    } else if (r8(mode + 0x2Du)) {
        /* the clip moves the body: place at the frame moved by C+0x1C0 (vtable +0x24 = 08821098) */
        player_b_stats.place++;
        float pm[16]; mat_get(pm, m);
        pm[12] += rf(C + 0x1C0u); pm[13] += rf(C + 0x1C4u); pm[14] += rf(C + 0x1C8u);
        mat_put(m, pm); matrix_optimize(m); frame_dirty(frame);       /* 0883E358 */
        wv(C + 0xBD0u, V(pm[12], pm[13], pm[14]));
        matrix_update(C + 0xBA0u);
        if (r32(C + 0xB90u)) svc_instance_pose(r32(r32(C + 0xB90u) + 0x4Cu), 0);   /* 0899F340 */
        cp3(C + 0xBE0u, frame + 0x40u);
        const v3 nat = V(pm[8], pm[9], pm[10]);
        wv(C + 0xC60u, nat); wv(C + 0xC50u, nat); wv(C + 0xC70u, nat);
    } else {
        matrix_update(m);
    }
    /* 9. graph inputs from the step */
    reg_bool(C, C + 0xC9Cu, r32(C + 0x198u) == 0u);
    reg_bool(C, C + 0xCA4u, r32(C + 0x19Cu) == 0u);
    reg_bool(C, C + 0xCACu, r8(C + 0x1A2u));
    reg_bool(C, C + 0xCB4u, r8(C + 0x1A3u));
    reg_float(C, C + 0xCBCu, rf(C + 0xAC8u));
    reg_float(C, C + 0xCC4u, clip_time(C));
    reg_float(C, C + 0xCCCu, blend_time(C));
    reg_bool(C, C + 0xCD4u, r8(C + 0xC07u));
    reg_bool(C, C + 0xCDCu, r8(C + 0xC08u));
    reg_int(C, C + 0xCFCu, r32(C + 0xD4Cu));
    /* 10. the state's timed attachment event (08822FEC) */
    {   const uint32_t ev = r32(r32(C + CH_GRAPH + 0x84Cu) + r32(C + CH_GRAPH + 0x80Cu) * 4u);
        if (ev && rf(ev + 4u) >= 0.0f && rf(ev + 4u) <= clip_time(C)) {
            const uint32_t id = r32(r32(C + 0xCCu) + r32(C + 0x170u) * 0x60u + r32(ev) * 4u + 0x28u);   /* 08806910 */
            for (uint32_t i = 0, guard = 0; i < r32(C + 0x21Cu) && guard < 256u; i = (i + 1u) & 0xFFu, guard++) {
                const uint32_t a = r32(C + 0x1DCu + 4u * i);
                if (r32(a + 0x24u) != id) continue;                 /* 0886BCA0 */
                const uint32_t vt = r32(C + 0x3Cu);
                const uint32_t args[3] = { C + (uint32_t)(int32_t)(int16_t)r16(vt + 0x370u), a, ev };
                player_b_stats.att_events++;
                (void)pb_guest(r32(vt + 0x374u), args, 3);
                break;
            }
        } }
    /* 11. material animation */
    material_anim(C + 0xED0u, dt);
}

/* ==== 08831494 finisher target ============================================================== */
void player_b_finisher_target(uint32_t C){
    player_b_stats.finisher++;
    reg_bool(C, C + 0x154Cu, 0);
    if ((r32(C + 0xAF4u) & 0x2000u) && r32(C + 0x1478u)) return;
    float best = 3.4028235e+38f;
    uint32_t pick = 0;
    int keep = 1;
    const uint32_t dir = r32(G_ENEMIES);
    const uint32_t n = dir ? r32(dir + 8u) : 0u;
    const v3 ppos = frame_pos(C), pat = rv(frame_of(C) + 0x30u);
    for (uint32_t i = 0; i < n && i < 64u; i++) {
        const uint32_t E = r32(dir + 0xCu + 4u * i), EC = E + 0x30u;
        if (!(rf(EC + 0xB6Cu) > 0.0f && (int32_t)r32(EC + 0xEA4u) < 3)) continue;   /* +0x19C alive */
        if (!r8(E + 0x2BE3u) || !r8(E + 0x2AA0u) || !r8(E + 0x2AA2u)) continue;       /* targetable, stunned, finishable */
        const v3 d = vsub(frame_pos(EC), ppos);
        const float dist = sqrtf(vdot(d, d));
        if (!(dist < rf(E + 0x2C04u))) continue;
        if (!(rf(E + 0x2C08u) <= vdot(vnorm(d), pat))) continue;
        if (dist < best) { pick = E; best = dist; }
        if (E == r32(C + 0x1478u)) { keep = 0; break; }
    }
    if (keep) w32(C + 0x1478u, pick);
    if (r32(C + 0x1478u)) reg_bool(C, C + 0x154Cu, 1);
}

/* ==== 0884FE78 weapon pieces ================================================================ */
/* W: +8 weapon clump, +0xC..+0x1C its record, +0x14 capsules; +0x20 broken clump (record to
 * +0x34), +0x38..+0x4C the previous one; +0x50 fade time, +0x54 piece count, +0x60 piece
 * velocities (16 each), +0xE0 piece frames, +0x100 the atomics' own frames, +0x120 light,
 * +0x124 its colour, +0x140 flight velocity, +0x150 flying, +0x151 start at the player. */
typedef struct { int32_t i; uint32_t frames; } restore_ctx;
static int restore_cb(uint32_t atomic, void *p){                 /* 08850B68 */
    restore_ctx *c = p;
    if (atomic && c->i < 8) { atomic_set_frame(atomic, r32(c->frames + 4u * (uint32_t)c->i)); c->i++; }
    return atomic != 0;
}
typedef struct { float alpha; int32_t i; float dt; uint32_t vel; } fall_ctx;
static int fall_cb(uint32_t atomic, void *p){                    /* 088508B8 */
    fall_ctx *c = p;
    const uint32_t v = c->vel + (uint32_t)c->i * 16u, f = r32(atomic + 4u);
    wf(v + 4u, rf(v + 4u) - c->dt * 9.8f);
    wv(f + 0x80u, vadd(rv(f + 0x80u), vscl(rv(v), c->dt)));      /* the LTM position */
    c->i++;
    return atomic != 0;
}
static int alpha_cb(uint32_t atomic, void *p){                   /* 088E1A54 -> 088E1830 */
    const int32_t a = *(int32_t *)p;
    if (!atomic) return 0;
    const uint32_t off = r32(G_ALPHA_ATOM), x = atomic + off;
    const int32_t old = (int32_t)r32(x);
    w32(x, (uint32_t)a);
    if (old == a) return 1;
    if (old == 0xFF && a != 0xFF) {
        w32(x + 0x2Cu, r32(atomic + 0x48u));
        w32(atomic + 0x48u, F_ALPHA_RENDER);
        w32(x + 4u, r32(x + 0x10u));
        w32(x + 0x10u, 6);
    } else if (old != 0xFF && a == 0xFF) {
        const uint32_t cb = r32(x + 0x2Cu);
        w32(atomic + 0x48u, cb ? cb : F_ATOMIC_RENDER);
        w32(x + 0x10u, r32(x + 4u));
        w32(x + 4u, 0);
    }
    return 1;
}
static void clump_alpha(uint32_t clump, int32_t a){              /* 088E1A8C */
    if (!clump) return;
    const uint32_t off = r32(G_ALPHA_CLUMP);
    if ((int32_t)r32(clump + off) == a) return;
    clump_for_atomics(clump, alpha_cb, &a);
    w32(clump + off, (uint32_t)(a > 0xFF ? 0xFF : a < 0 ? 0 : a));   /* 088E1940 */
}
typedef struct { int32_t i; uint32_t fresh, own; } split_ctx;
static int split_cb(uint32_t atomic, void *p){                   /* 0885097C */
    split_ctx *c = p;
    if (!atomic || c->i >= 8) return atomic != 0;
    const uint32_t k = 4u * (uint32_t)c->i;
    w32(c->own + k, r32(atomic + 4u));
    atomic_set_frame(atomic, r32(c->fresh + k));
    const uint32_t nf = r32(c->fresh + k), of = r32(c->own + k);
    for (uint32_t o = 0x10u; o < 0x50u; o += 4u) w32(nf + o, r32(of + o));   /* modelling matrix */
    const uint32_t dl = frame_ltm(nf), sl = frame_ltm(of);
    for (uint32_t o = 0; o < 64u; o += 4u) w32(dl + o, r32(sl + o));          /* LTM */
    c->i++;
    return 1;
}
/* 088FD98C rand(): the C library's state (reent *089F5D54 + 0x58), seed * 0x41C64E6D + 12345 */
static uint32_t game_rand(void){
    const uint32_t st = r32(0x089F5D54u), s = r32(st + 0x58u) * 0x41C64E6Du + 12345u;
    w32(st + 0x58u, s);
    return s & 0x7FFFFFFFu;
}
static float rand_unit(void){ return (float)game_rand() * 4.656613e-10f; }   /* rand() / 2^31 */
/* 0884F624: the broken weapon's light (when not in a world yet): colour / radius from the piece
 * light record, on the broken clump's frame, into the level's world (088823BC / 08964B0C). */
static void piece_light(uint32_t W){
    const uint32_t light = r32(W + 0x120u);
    if (!light || r32(light + r32(G_LIGHT_WORLD)) || !r32(W + 0x20u)) return;
    player_b_stats.light_attach++;
    const float col[4] = { r8(G_PIECE_LIGHT + 4u) / 255.0f, r8(G_PIECE_LIGHT + 5u) / 255.0f, r8(G_PIECE_LIGHT + 6u) / 255.0f, r8(G_PIECE_LIGHT + 7u) / 255.0f };
    for (uint32_t i = 0; i < 4u; i++) wf(W + 0x124u + 4u * i, col[i]);
    object_set_frame(light, r32(r32(W + 0x20u) + 4u));
    w32(light + 0x14u, r32(G_PIECE_LIGHT));                       /* 0895D50C radius */
    if (r32(light + 4u)) frame_dirty(r32(light + 4u));
    light_set_color(light, col);
    const uint32_t level = r32(G_LEVEL), zone = r32(level + 0xCu) ? r32(level + 0xCu) : r32(level + 8u);
    const uint32_t world = r32(zone + 0x54u), lk = light + 0x34u;
    w32(light + r32(G_LIGHT_WORLD), world);
    const uint32_t list = r8(light + 1u) < 0x80u ? world + 0x3Cu : world + 0x34u;   /* global / local lights */
    if (list == world + 0x34u && r32(light + 4u)) frame_dirty(r32(light + 4u));
    w32(lk, r32(list)); w32(lk + 4u, list);
    w32(r32(list) + 4u, lk); w32(list, lk);
}
/* 0884F758: the weapon breaks into pieces (n = its atomics), each on its own new frame with a
 * random direction away from the surface `n` (or `n` = 0), upward, of speed 1..3. */
static void weapon_break(uint32_t W, const v3 *n){
    player_b_stats.breaks++;
    for (uint32_t o = 0; o < 0x18u; o += 4u) w32(W + 0x20u + o, r32(W + 8u + o));
    for (uint32_t o = 0; o < 0x18u; o += 4u) w32(W + 8u + o, 0);
    w32(W + 0x50u, 0);
    int32_t cnt = 0;
    clump_for_atomics(r32(W + 0x20u), count_cb, &cnt);              /* 0895AF2C */
    w32(W + 0x54u, (uint32_t)cnt);
    for (int32_t i = 0; i < cnt && i < 64; i++) w32(W + 0xE0u + 4u * (uint32_t)i, pb_guest(F_FRAME_CREATE, NULL, 0));
    split_ctx sc = { 0, W + 0xE0u, W + 0x100u };
    clump_for_atomics(r32(W + 0x20u), split_cb, &sc);
    for (int32_t i = 0; i < (int32_t)r32(W + 0x54u) && i < 64; i++) {
        const uint32_t v = W + 0x60u + 16u * (uint32_t)i;
        const float speed = rand_unit() * 2.0f + 1.0f;
        v3 d;
        do { const float x = rand_unit() * 2.0f - 1.0f, y = rand_unit() * 2.0f - 1.0f, z = rand_unit() * 2.0f - 1.0f; d = V(x, y, z); }
        while (vdot(d, d) == 0.0f);                                   /* 0884F50C */
        d = vnorm(d);
        if (n && vdot(d, *n) < 0.0f) d = vscl(d, -1.0f);
        if (!(d.y > 0.0f)) d.y = 0.0f;
        wv(v, vscl(vnorm(d), speed));
    }
    if (r32(W + 0x28u) != 8u) piece_light(W);
}
/* 0883F448 / 0883F290: the segment a..b crosses one of the active volumes' faces (local axes of
 * the volume matrix +0xF0, half extents squared +0x144 / +0x148 / +0x14C) */
static int volume_crossed(v3 a, v3 b){
    for (uint32_t vol = r32(G_VOLUMES), guard = 0; vol && guard < 4096u; vol = r32(vol + 0x174u), guard++) {
        if (!r8(vol + 0x16Au) || !r8(vol + 0xDCu) || !r8(vol + 0x168u) || r32(vol + 0x130u)) continue;
        const v3 p = xform_point(a, vol + 0xF0u), q = xform_point(b, vol + 0xF0u);
        const float ex = rf(vol + 0x144u), ey = rf(vol + 0x148u), ez = rf(vol + 0x14Cu);
        if (p.x * q.x < 0.0f) {
            const float t = -p.x / (q.x - p.x), y = (q.y - p.y) * t + p.y, z = (q.z - p.z) * t + p.z;
            if (y * y < ey && z * z < ez) return 1;
        }
        if (p.y * q.y < 0.0f) {
            const float t = -p.y / (q.y - p.y), x = (q.x - p.x) * t + p.x, z = (q.z - p.z) * t + p.z;
            if (x * x < ex && z * z < ez) return 1;
        }
        if (p.z * q.z < 0.0f) {
            const float t = -p.z / (q.z - p.z), x = (q.x - p.x) * t + p.x, y = (q.y - p.y) * t + p.y;
            if (x * x < ex && y * y < ey) return 1;
        }
    }
    return 0;
}
static void weapon_messages(uint32_t W){
    svc_msg_post(r32(G_MSG_HIT), r32(W + 0x20u));
    svc_msg_post(r32(G_MSG_BREAK), r32(W + 0x34u));
    w32(W + 0x34u, 0);
}
/* 0884FA48: the thrown weapon flies (gravity 10) until the level mesh or a volume stops it */
static void weapon_flight(uint32_t W, float dt){
    if (!r32(W + 8u) || !r8(W + 0x150u)) return;
    player_b_stats.flights++;
    const uint32_t frame = r32(r32(W + 8u) + 4u);
    v3 from = rv(frame + 0x40u);
    if (r8(W + 0x151u)) {
        const uint32_t P = r32(G_WORLD + 0x14u);
        if (P) { const v3 pp = frame_pos(P); from.x = pp.x; from.z = pp.z; }
        w8(W + 0x151u, 0);
    }
    wf(W + 0x144u, rf(W + 0x144u) + dt * -10.0f);
    const v3 to = vadd(rv(frame + 0x40u), vscl(rv(W + 0x140u), dt));
    wv(frame + 0x40u, to);
    v3 hit, n;
    if (mesh_segment(level_mesh(), from, to, &hit, &n) == 1) {
        wv(frame + 0x40u, hit);
        weapon_break(W, &n);
        weapon_messages(W);
    } else if (volume_crossed(from, to)) {
        wv(frame + 0x40u, from);
        const v3 back = vnorm(vscl(rv(W + 0x140u), -1.0f));
        weapon_break(W, &back);
        weapon_messages(W);
    }
    frame_dirty(frame);
    svc_msg_post(r32(G_MSG_PIECES), r32(W + 8u));
}
void player_b_weapon_hit(uint32_t W, float dt){
    player_b_stats.weapon++;
    if (r32(W + 0x20u)) {
        const float t = rf(W + 0x50u) + dt;
        wf(W + 0x50u, t);
        if (t >= 0.5f) {
            player_b_stats.fade_ends++;
            /* 0884F16C: the light leaves the world and its frame */
            const uint32_t light = r32(W + 0x120u);
            if (light && r32(light + r32(G_LIGHT_WORLD))) {
                const uint32_t a[2] = { r32(G_LEVEL), light };
                (void)pb_guest(F_WORLD_RMLIGHT, a, 2);
                object_set_frame(light, 0);
            }
            restore_ctx rc = { 0, W + 0x100u };
            clump_for_atomics(r32(W + 0x20u), restore_cb, &rc);
            for (int32_t i = 0; i < (int32_t)r32(W + 0x54u) && i < 64; i++) {
                const uint32_t a[1] = { r32(W + 0xE0u + 4u * (uint32_t)i) };
                (void)pb_guest(F_FRAME_DESTROY, a, 1);
                w32(W + 0xE0u + 4u * (uint32_t)i, 0); w32(W + 0x100u + 4u * (uint32_t)i, 0);
            }
            for (uint32_t o = 0; o < 0x18u; o += 4u) w32(W + 0x38u + o, r32(W + 0x20u + o));
            for (uint32_t o = 0; o < 0x18u; o += 4u) w32(W + 0x20u + o, 0);
        } else {
            player_b_stats.fade_ticks++;
            fall_ctx fc = { t > 0.25f ? 1.0f - (t - 0.25f) / 0.25f : 1.0f, 0, dt, W + 0x60u };
            clump_for_atomics(r32(W + 0x20u), fall_cb, &fc);
            clump_alpha(r32(W + 0x20u), (int32_t)(fc.alpha * 255.0f));
            const float col[4] = { rf(W + 0x124u) * fc.alpha, rf(W + 0x128u) * fc.alpha, rf(W + 0x12Cu) * fc.alpha, rf(W + 0x130u) * fc.alpha };
            if (r32(W + 0x120u)) light_set_color(r32(W + 0x120u), col);
        }
    }
    weapon_flight(W, dt);
    if (r32(W + 0x14u)) svc_capsules_step(r32(W + 0x14u));
}
