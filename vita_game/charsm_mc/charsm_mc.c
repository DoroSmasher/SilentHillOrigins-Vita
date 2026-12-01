/* charsm_mc block 1: the characters' post-contact updates as one batch after the contact loop (see charsm_mc.h).
 *
 * Sources (REA pseudocode, sho-rea-decomp/seeded/functions; the generated code where REA is unclear):
 *   088276E0 graph update        088A598C clock          088A5A28 timed events    088A5D64 positional cues
 *   088A56FC transitions         088A55C8 parameter by condition (hash + 088FDE68 strncasecmp, game ctype table)
 *   089D8F90 / 089D9038 compare (as physics/g6_misc.c g6_cmp_int / g6_cmp_float: the MIPS compares)
 *   0882257C attack window (088A5220, 08805E34 / 08805E5C clip times)      08823670 hit list clear
 *   088235FC attached shadow (088055C0 + 08949C9C bone matrix, 08991D30 multiply)
 *   0886D074 shadow to floor (0887E5B4 zone world, 0892DA48 level mesh = monster/world_collision.inc's grid,
 *            0899617C normalize, 089961E8 length, 08991D14, 08976C2C). The projector copies the quad in both
 *            branches (generated code 0886D404..0886D4A8: the source-frame branch only fills the +0x38 buffer).
 * Class methods the update reaches for the six plain classes (us_boot.elf):
 *   +0x35C 088276E0, +0x34C one of 08828AA0 / 0881FA58 / 0883C1C0 / 0882D164 / 0888B718 / 08823444 (all
 *   "return 0"), +0x354 one of 08828AA8 / 0881FA60 / 0883C1C8 / 0882D16C / 0888B720 / 0882344C (all empty),
 *   +0x22C 0882257C; every this-adjust 0. A plain update (no event, no cue, no transition, not forced) of these
 *   classes therefore reaches no other class code.
 *
 * Plain update (088276E0 when nothing fires), in the game's order:
 *   clock (G+0x814 = dt, G+0x810 += dt, fired flags of a wrapped clock re-armed); +0x34C / +0x354 do nothing;
 *   hit = C+0xAE8 (= G+0x830, read before the window search rewrites it); attacking = 0882257C (the window search
 *   writes G+0x830 when a window holds); C+0xC14 / hit list C+0xDD8..0xDFB / C+0xC0F; the attached shadow.
 * The game's objects stay in guest memory; this file reads and writes them through host pointers (cs_host).
 * Writes of the parallel part are stamped on CPU0 at the apply (psp_mem_mark_write per written span).
 * No guest call anywhere in this file: the old path is pn_dispatch's (pn_ch_after_contacts_old). */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <psprecomp/mem.h>
#include "charsm_mc.h"
#include "../jobs/sho_jobs.h"
#include "../services_mc/services_mc.h"

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
static inline uint64_t cs_now(void){ return sceKernelGetProcessTimeWide(); }
#else
uint64_t charsm_mc_host_now(void);   /* the host test's clock (microseconds) */
static inline uint64_t cs_now(void){ return charsm_mc_host_now(); }
#endif

/* the native level mesh (monster/world_collision.inc): 1 hit, 0 none, -1 cannot answer (the game would ask 0892DA48) */
int sho_wcol_segment_host(uint32_t world, const float p0[3], const float p1[3], float hit[3], float n[3]) __attribute__((weak));

/* recording builds (SHO_BENCH_REC, sho_bench_io.c): the bench's held character skips its graph update in the
 * recorder's 088276E0 wrapper (sho_rec_sim.c); that character keeps the old path */
extern uint32_t sho_bench_anim_hold __attribute__((weak));

charsm_mc_stats_t charsm_mc_stats;
int charsm_mc_force = -1;
#define S charsm_mc_stats

/* ---- game addresses (us_boot.elf) ------------------------------------------------------------------------- */
#define G_SIM    0x089EF858u   /* the physics simulation 088DAD30 passes to 0889DD80; +0x20 its contact-group list */
#define G_LEVEL  0x089EF088u   /* level: +0xC zone, zone +0x78 its collision world (0887E5B4) */
#define G_CTYPE  0x089E5CA1u   /* the C library's ctype table, bit 0 = upper case (088FDE68) */
/* the classes whose +0x35C is 088276E0 with the plain methods above: enemies (Carrion ... Butcher), Caliban /
 * CarrionMother, SadDaddy, Flauros, IGC characters, the character base class 08CFA798 */
static const uint32_t plain_vt[] = { 0x08CFAFE0u, 0x08CFA418u, 0x08CFC2D0u, 0x08CFB680u, 0x08D00DD8u, 0x08CFA798u };

/* ---- character fields (C = the character, G = C + 0x2B8 its animation graph) ----------------------------- */
enum {
    CH_FRAME = 0x38, CH_VT = 0x3C, CH_HIER = 0xE0, CH_UPPER_HIER = 0xE4, CH_MAIN_IP = 0x168, CH_UPPER_IP = 0x16C,
    CH_SHADOW_BONE = 0x1D0, CH_UPPER_ON = 0x255, CH_GRAPH = 0x2B8, CH_HIT_STATE = 0xAE8 /* = G+0x830 */,
    CH_STATE_FLAGS = 0xAF4 /* = G+0x83C */, CH_ATTACKING = 0xC0F, CH_HIT_SEEN = 0xC14, CH_HITS = 0xDD8,
    CH_HIT_COUNT = 0xDF8, CH_SHADOW = 0xDFC, CH_SHADOW_DONE = 0xE00, CH_BYTES = 0xE04
};
enum {   /* graph G */
    G_SLOT_BYTES = 0x20 /* 64 parameter slots {type, value, name[0x14], hash} at G+0 */, G_DEF = 0x804, G_STATE = 0x80C,
    G_TIME = 0x810, G_DT = 0x814, G_MAIN = 0x81C, G_MAIN_PREV = 0x820, G_UP = 0x828, G_UP_PREV = 0x82C,
    G_WINDOW = 0x830, G_TRANS = 0x844, G_FIRED = 0x850
};
enum {   /* state record (0x98) */
    ST_EVENTS_N = 0x68, ST_CUES_N = 0x70, ST_WIN_N = 0x74, ST_EVENTS = 0x80, ST_CUES = 0x88, ST_WINS = 0x8C, ST_BYTES = 0x98
};
#define CS_MAX_EVENTS 0x5B0   /* G+0x850+i must stay inside the character block (CH_BYTES) */
#define CS_SHADOW_BYTES 0x48u

/* ---- host view of guest memory (resolved once, on the game thread; same order as the runtime's resolver) --- */
static uint8_t *cs_ram, *cs_mod;
static uint32_t cs_ram_size, cs_mod_base, cs_mod_size;
static int cs_mapped;
static void cs_map_init(void){
    psp_mem_module_region(&cs_mod_base, &cs_mod_size);
    cs_mod = cs_mod_size ? (uint8_t *)psp_mem_ptr(cs_mod_base, 1) : NULL;
    if (!cs_mod) cs_mod_size = 0;
    cs_ram_size = psp_mem_mapped_span(PSP_RAM_BASE);
    cs_ram = cs_ram_size ? (uint8_t *)psp_mem_ptr(PSP_RAM_BASE, 1) : NULL;
    if (!cs_ram) cs_ram_size = 0;
    cs_mapped = 1;
}
static inline uint8_t *cs_host(uint32_t a, uint32_t n){
    a &= PSP_ADDR_MASK;
    {   const uint32_t o = a - cs_mod_base;
        if (o < cs_mod_size) return n <= cs_mod_size - o ? cs_mod + o : NULL; }
    {   const uint32_t o = a - PSP_RAM_BASE;
        if (o < cs_ram_size && n <= cs_ram_size - o) return cs_ram + o; }
    return NULL;
}
static inline uint32_t get32(const uint8_t *p, uint32_t o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float getf(const uint8_t *p, uint32_t o){ float v; memcpy(&v, p + o, 4); return v; }
static inline void put32(uint8_t *p, uint32_t o, uint32_t v){ memcpy(p + o, &v, 4); }
static inline void putf(uint8_t *p, uint32_t o, float v){ memcpy(p + o, &v, 4); }
/* a checked read of a word anywhere (*bad counts unmapped addresses) */
static inline uint32_t rd32(uint32_t a, unsigned *bad){ const uint8_t *p = cs_host(a, 4); if (!p) { (*bad)++; return 0; } return get32(p, 0); }
static inline float rdf(uint32_t a, unsigned *bad){ const uint8_t *p = cs_host(a, 4); if (!p) { (*bad)++; return 0.0f; } return getf(p, 0); }

/* ---- the game's string compare (088FDE68 strncasecmp(a, b, n) == 0, by the C library's ctype table) ------- */
static const uint8_t *cs_ctype;   /* G_CTYPE - 128 .. G_CTYPE + 255 (the game indexes it with signed and unsigned chars) */
static inline uint32_t fold_s(uint8_t c){ const int32_t s = (int8_t)c; return (cs_ctype[128 + s] & 1u) ? (uint32_t)(s + 0x20) : (uint32_t)s; }
static inline uint32_t fold_u(uint8_t c){ return (cs_ctype[128 + c] & 1u) ? c + 0x20u : c; }
static int ncase_eq(const uint8_t *a, const uint8_t *b, uint32_t n){
    if (n == 0) return 1;
    uint32_t i = 0;
    for (;; i++) {
        const uint8_t x = a[i], y = b[i];
        if (fold_s(x) != fold_s(y) || n - i - 1u == 0 || x == 0 || y == 0) break;
    }
    return fold_u(a[i]) == fold_u(b[i]);
}

/* ---- 089D8F90 / 089D9038: "value op bound(s)" as the MIPS compares them ------------------------------------ */
static inline int32_t trunc_w(float f){ if (!(f > -2147483648.0f && f < 2147483648.0f)) return 0x7FFFFFFF; return (int32_t)f; }   /* trunc.w.s */
static int cmp_int(uint32_t op, int32_t x, int32_t hi, int32_t y){
    switch (op) {
    case 0x3E3Cu: return !(y < x) && !(hi < y);   /* "<>" */
    case 0x3D3Eu: return !(y < x);                /* ">=" */
    case 0x3D3Du: return x == y;
    case 0x3D3Cu: return !(x < y);                /* "<=" */
    case 0x3D21u: return x != y;
    case 0x003Eu: return x < y;
    case 0x003Cu: return y < x;
    default: return 0;
    }
}
static int cmp_float(uint32_t op, float x, float hi, float y){
    switch (op) {
    case 0x3E3Cu: return (x <= y) && !(hi < y);
    case 0x3D3Eu: return x <= y;
    case 0x3D3Du: return x == y;
    case 0x3D3Cu: return !(x < y);
    case 0x3D21u: return !(x == y);
    case 0x003Eu: return x < y;
    case 0x003Cu: return !(x <= y);
    default: return 0;
    }
}

/* ==== the parameter slot cache (088A55C8) ==================================================================
 * 088A55C8(G, hash, cond) answers the first of G's 64 slots whose hash word equals the condition's and whose
 * name matches the condition's name (strncasecmp, 0x14). The answer is a function of the slots' names and hash
 * words and of the condition's name and hash only (types and values do not take part). So a cached answer is
 * valid while (a) the 64 slots' name + hash bytes are byte-equal to the snapshot taken with it (checked once per
 * update, 64 x 24 bytes) and (b) the condition's name + hash bytes are byte-equal to the ones stored with the
 * answer (checked on every hit). Both checks are exact; a mismatch only costs a fresh scan. REA: slots are only
 * ever filled by 088A53A4 (first empty slot, name + hash), so the snapshot normally stays valid for the life of
 * the character. */
#define CS_GRAPHS 24
#define CS_CONDS 128
typedef struct { uint32_t cond; int32_t slot; uint8_t key[24]; } cs_cond_ent;   /* key: cond name[0x14] + hash */
typedef struct {
    uint32_t G, age;
    uint8_t snap[64][24];
    cs_cond_ent ent[CS_CONDS];
} cs_graph;
static cs_graph cs_cache[CS_GRAPHS];
static uint32_t cs_age;
static cs_graph *cache_graph(uint32_t G, const uint8_t *g){
    cs_graph *e = NULL, *old = &cs_cache[0];
    for (unsigned i = 0; i < CS_GRAPHS; i++) {
        if (cs_cache[i].G == G) { e = &cs_cache[i]; break; }
        if (cs_cache[i].age < old->age) old = &cs_cache[i];
    }
    int fresh = 0;
    if (!e) { e = old; e->G = G; fresh = 1; }
    else for (unsigned k = 0; k < 64u; k++) if (memcmp(e->snap[k], g + k * G_SLOT_BYTES + 8u, 24)) { fresh = 1; S.cache_inval++; break; }
    if (fresh) {
        for (unsigned k = 0; k < 64u; k++) memcpy(e->snap[k], g + k * G_SLOT_BYTES + 8u, 24);
        memset(e->ent, 0, sizeof e->ent);
    }
    e->age = ++cs_age;
    return e;
}
/* the slot index for condition `cond` (its name at +0, hash at +0x14), -1 none; *bad on an unmapped condition */
static int32_t cache_slot(cs_graph *e, const uint8_t *g, uint32_t cond, unsigned *bad){
    const uint8_t *cp = cs_host(cond, 24);
    if (!cp) { (*bad)++; return -1; }
    const uint32_t h0 = (cond >> 2) & (CS_CONDS - 1u);
    cs_cond_ent *slot_for_new = NULL;
    for (uint32_t k = 0; k < 8u; k++) {
        cs_cond_ent *c = &e->ent[(h0 + k) & (CS_CONDS - 1u)];
        if (c->cond == cond && !memcmp(c->key, cp, 24)) { S.cache_hit++; return c->slot; }
        if (!c->cond && !slot_for_new) slot_for_new = c;
    }
    S.cache_miss++;
    const uint32_t hash = get32(cp, 0x14);
    int32_t found = -1;
    for (uint32_t i = 0; i < 64u; i++) {
        const uint8_t *r = g + i * G_SLOT_BYTES;
        if (get32(r, 0x1C) == hash && ncase_eq(r + 8u, cp, 0x14)) { found = (int32_t)i; break; }
    }
    if (!slot_for_new) slot_for_new = &e->ent[h0];
    slot_for_new->cond = cond; slot_for_new->slot = found; memcpy(slot_for_new->key, cp, 24);
    return found;
}

/* ==== the pending batch ===================================================================================== */
#define CS_MAX 48
#define CS_SPANS 8
typedef struct {
    uint32_t C, frame, att; float dt;
    uint32_t mats[3];                   /* the shadow's quad / projector / source-copy matrices (pre-check) */
    uint32_t W;                         /* the zone's collision world for the shadow probe, 0 none */
    int bounce;                         /* the item found its memory unmapped before writing: old path at the apply */
    unsigned bad, wcol_miss;
    uint32_t dirty[3]; unsigned ndirty; /* frames to link (08976C2C), in the game's order */
    struct { uint32_t a, n; } span[CS_SPANS]; unsigned nspan;
} cs_item;
static cs_item cs_items[CS_MAX];
static unsigned cs_n;
static int cs_wcol = -2;                /* this loop: 1 the native mesh answers, -1 it does not, -2 not asked yet */
static uint64_t cs_old_t0;
static uint32_t cs_old_C;

static inline void span(cs_item *it, uint32_t a, uint32_t n){ if (it->nspan < CS_SPANS) { it->span[it->nspan].a = a; it->span[it->nspan].n = n; it->nspan++; } else it->bad++; }


/* ---- the pre-check (CPU0, in the game's order, reads only) -------------------------------------------------- */
#define G_TRAVIS_VT 0x08CFBA00u   /* Travis: +0x35C 08832878 (head look, light, weapon, capsule hits 08809314, messages) */
static int is_plain_class(uint32_t vt){
    for (unsigned i = 0; i < sizeof plain_vt / sizeof plain_vt[0]; i++) if (plain_vt[i] == vt) return 1;
    return 0;
}
static int mapped(uint32_t a, uint32_t n){ return cs_host(a, n) != NULL; }
/* a frame 08976C2C can link: the frame and its root (+0xA0) */
static int frame_ok(uint32_t f){ unsigned bad = 0; return f && mapped(f, 0xA4u) && mapped(rd32(f + 0xA0u, &bad), 16u) && !bad; }

/* two pending items that would write the same memory (the batch runs them at once) */
static int overlaps(const cs_item *a, const cs_item *b){
    if (a->C == b->C) return 1;
    if (!a->att || !b->att) return 0;
    if (a->att == b->att) return 1;
    for (unsigned i = 0; i < 3u; i++) for (unsigned k = 0; k < 3u; k++) if (a->mats[i] && a->mats[i] == b->mats[k]) return 1;
    return 0;
}
/* -1 = plain; else CS_WHY_*. Fills it->att, it->mats and it->W. */
static int precheck(cs_item *it){
    const uint32_t C = it->C, G = C + CH_GRAPH;
    unsigned bad = 0;
    const uint8_t *c = cs_host(C, CH_BYTES);
    if (!c) return CS_WHY_MAP;
    const uint8_t *g = c + CH_GRAPH;
    const uint32_t vt = get32(c, CH_VT);
    if (vt == G_TRAVIS_VT) return CS_WHY_TRAVIS;
    if (!is_plain_class(vt)) return CS_WHY_CLASS;
    if (&sho_bench_anim_hold && sho_bench_anim_hold == C) return CS_WHY_CLASS;
    if (!frame_ok(it->frame) || !mapped(it->frame + 0x10u, 64u)) return CS_WHY_MAP;
    /* the current state's record */
    const uint32_t def = get32(g, G_DEF), state = get32(g, G_STATE);
    const uint32_t st = rd32(def + 8u, &bad) + state * ST_BYTES;
    const uint8_t *sp = cs_host(st, ST_BYTES);
    if (bad || !sp) return CS_WHY_MAP;
    /* 088A598C then 088A5A28: an event whose flag is clear after this step's clock and whose time has come fires */
    {   const int32_t ne = (int32_t)get32(sp, ST_EVENTS_N);
        if (ne > CS_MAX_EVENTS) return CS_WHY_MAP;
        const int wrap_main = getf(g, G_MAIN) < getf(g, G_MAIN_PREV), wrap_up = getf(g, G_UP) < getf(g, G_UP_PREV);
        const float main_t = getf(g, G_MAIN), up_t = getf(g, G_UP);
        const uint8_t *ev = ne > 0 ? cs_host(get32(sp, ST_EVENTS), (uint32_t)ne * 0x28u) : NULL;
        if (ne > 0 && !ev) return CS_WHY_MAP;
        for (int32_t i = 0; i < ne; i++) {
            uint8_t fired = g[G_FIRED + (uint32_t)i];
            if (i < 0x20 && ((fired == 1u && wrap_main) || (fired == 2u && wrap_up))) fired = 0;
            if (fired) continue;
            const uint8_t *e = ev + (uint32_t)i * 0x28u;
            const float at = getf(e, 0x14);
            if ((get32(e, 0x24) & 2u) ? at <= up_t : at <= main_t) return CS_WHY_EVENT;
        }
    }
    /* 088A5D64: a cue passed by the main clock this step (or the clock wrapped) */
    {   const int32_t nc = (int32_t)get32(sp, ST_CUES_N);
        const float now = getf(g, G_MAIN), prev = getf(g, G_MAIN_PREV);
        const uint8_t *cu = nc > 0 ? cs_host(get32(sp, ST_CUES), (uint32_t)nc * 0x40u) : NULL;
        if (nc > 0 && !cu) return CS_WHY_MAP;
        for (int32_t i = 0; i < nc; i++) {
            const float at = getf(cu + (uint32_t)i * 0x40u, 0);
            if (at <= now && (prev < at || now < prev)) return CS_WHY_CUE;
        }
    }
    /* 088A56FC: the first transition of the state whose conditions all hold (an empty condition list holds) */
    {   const uint8_t *gp = cs_host(G, 0x800u);
        if (!gp) return CS_WHY_MAP;
        cs_graph *cg = cache_graph(G, gp);
        uint32_t node = rd32(get32(g, G_TRANS) + state * 4u, &bad);
        for (unsigned guard = 0; node && !bad; guard++) {
            if (guard > 1024u) return CS_WHY_MAP;
            const uint32_t t = rd32(node, &bad);
            if (!t || bad) break;
            const int32_t nk = (int32_t)rd32(t + 0x34u, &bad);
            const uint32_t conds = rd32(t + 0x38u, &bad);
            int ok = 1;
            for (int32_t k = 0; k < nk && ok == 1 && !bad; k++) {
                ok = 0;
                const uint32_t cond = conds + (uint32_t)k * 0x24u;
                const int32_t slot = cache_slot(cg, gp, cond, &bad);
                if (slot < 0) continue;
                const uint8_t *p = gp + (uint32_t)slot * G_SLOT_BYTES, *cp = cs_host(cond, 0x24u);
                if (!cp) { bad++; break; }
                const int32_t type = (int32_t)get32(p, 0);
                const uint32_t op = (uint32_t)cp[0x20] | (uint32_t)cp[0x21] << 8;
                if (type < 3) { if (type > 0) ok = cmp_int(op, trunc_w(getf(cp, 0x18)), trunc_w(getf(cp, 0x1C)), (int32_t)get32(p, 4)); }
                else if (type < 4) ok = cmp_float(op, getf(cp, 0x18), getf(cp, 0x1C), getf(p, 4));
            }
            if (bad) break;
            if (ok) return CS_WHY_TRANS;
            node = rd32(node + 4u, &bad);
        }
        if (bad) return CS_WHY_MAP;
    }
    /* 0882257C reads the clip clock it tests and the state's windows */
    if (get32(c, CH_STATE_FLAGS) & 0x40u) {
        if (!c[CH_UPPER_ON]) { if (!mapped(get32(c, CH_MAIN_IP) + 4u, 4u)) return CS_WHY_MAP; }
        else if (get32(c, CH_UPPER_HIER) && !mapped(get32(c, CH_UPPER_IP) + 4u, 4u)) return CS_WHY_MAP;
        const int32_t nw = (int32_t)get32(sp, ST_WIN_N);
        if (nw > 0 && !mapped(get32(sp, ST_WINS), (uint32_t)nw * 12u)) return CS_WHY_MAP;
    }
    /* 088235FC: the shadow object, the bone matrix, the frames it links, the native mesh for its probe */
    it->att = get32(c, CH_SHADOW); it->W = 0;
    if (it->att) {
        const uint32_t ap = it->att, hier = get32(c, CH_HIER), bone = get32(c, CH_SHADOW_BONE);
        const uint8_t *a = cs_host(ap, CS_SHADOW_BYTES);
        if (!a || !mapped(hier, 12u)) return CS_WHY_MAP;
        if (!(bone < rd32(hier + 4u, &bad))) return CS_WHY_SHADOW;   /* the game multiplies the matrix at address 0 */
        if (!mapped(rd32(hier + 8u, &bad) + bone * 64u, 64u) || bad) return CS_WHY_MAP;
        if (!mapped(get32(a, 0x34), 64u) || !mapped(get32(a, 0x3C), 64u) || !frame_ok(get32(a, 0x28)) || !frame_ok(get32(a, 0x30))) return CS_WHY_MAP;
        it->mats[0] = get32(a, 0x34); it->mats[1] = get32(a, 0x3C); it->mats[2] = get32(a, 0x20) ? get32(a, 0x38) : 0u;
        if (get32(a, 0x20)) {
            const uint32_t src = rd32(get32(a, 0x44) + 4u, &bad) + 0x10u;
            if (bad || !mapped(src, 64u) || !mapped(get32(a, 0x38), 64u) || !frame_ok(get32(a, 0x2C))) return CS_WHY_MAP;
        }
        const uint32_t zone = rd32(rd32(G_LEVEL, &bad) + 0xCu, &bad);
        if (bad) return CS_WHY_MAP;
        if (zone) {
            it->W = rd32(zone + 0x78u, &bad);
            if (bad) return CS_WHY_MAP;
        }
        if (it->W) {
            static uint32_t asked_W;
            if (cs_wcol == -2 || asked_W != it->W) {
                const float p[3] = { 0.0f, 0.0f, 0.0f };
                float q[3], n[3];
                cs_wcol = sho_wcol_segment_host && sho_wcol_segment_host(it->W, p, p, q, n) >= 0 ? 1 : -1;
                asked_W = it->W;
            }
            if (cs_wcol < 0) return CS_WHY_WCOL;
        }
    }
    return -1;
}

/* ==== the plain update (any thread: host pointers, this character's memory only) ============================ */
/* 0899617C: dst = src / |src| (a zero or NaN length multiplies by itself) */
static void normalize3(uint8_t *d, const uint8_t *s){
    const float x = getf(s, 0), y = getf(s, 4), z = getf(s, 8);
    float k = sqrtf(x * x + y * y + z * z);
    if (0.0f < k) k = 1.0f / k;
    putf(d, 0, x * k); putf(d, 4, y * k); putf(d, 8, z * k);
}
/* 08991D30: out = a then b (rows right, up, at, pos; flags a & b; w words 0, 0, 0, 1) */
static void mat_mul(float out[16], const uint8_t *a, const uint8_t *b){
    for (unsigned r = 0; r < 4u; r++)
        for (unsigned k = 0; k < 3u; k++) {
            const float v = getf(a, 16u * r) * getf(b, 4u * k) + getf(a, 16u * r + 4u) * getf(b, 16u + 4u * k) + getf(a, 16u * r + 8u) * getf(b, 32u + 4u * k);
            out[4u * r + k] = r == 3u ? v + getf(b, 48u + 4u * k) : v;
        }
    const uint32_t fl = get32(a, 12) & get32(b, 12);
    memcpy(&out[3], &fl, 4);
    out[7] = 0.0f; out[11] = 0.0f; out[15] = 1.0f;
}
/* 0886D074(dt, att, m): the shadow object att {+0 floor plane n, d; +0x10 score; +0x20 source on; +0x28 / +0x2C /
 * +0x30 frames; +0x34 quad matrix; +0x38 source copy; +0x3C projector matrix; +0x44 source object} under matrix m */
static void shadow_follow(cs_item *it, uint8_t *ap, const float m[16], float dt){
    const float px = m[12], py = m[13], pz = m[14];
    if (it->W) {   /* the level mesh from 1 above to 2 below: a hit replaces the plane (its d through the hit point) */
        const float a[3] = { px, py + 1.0f, pz }, b[3] = { px, py - 2.0f, pz };
        float hit[3], n[3];
        const int r = sho_wcol_segment_host ? sho_wcol_segment_host(it->W, a, b, hit, n) : -1;
        if (r < 0) it->wcol_miss++;
        else if (r == 1) { putf(ap, 0, n[0]); putf(ap, 4, n[1]); putf(ap, 8, n[2]); putf(ap, 12, -(n[0] * hit[0] + n[1] * hit[1] + n[2] * hit[2])); }
    }
    const float dot = px * getf(ap, 0) + py * getf(ap, 4) + pz * getf(ap, 8) + getf(ap, 12);
    const float y = py + -(-dot / -getf(ap, 4)) + 0.01f;
    uint8_t *q = cs_host(get32(ap, 0x34), 64u);
    if (!q) { it->bad++; return; }
    putf(q, 0x10, getf(ap, 0)); putf(q, 0x14, getf(ap, 4)); putf(q, 0x18, getf(ap, 8));      /* up = the floor's normal */
    putf(q, 0x20, m[8]); putf(q, 0x24, m[9]); putf(q, 0x28, m[10]);                       /* at = the source's at */
    putf(q, 0x00, getf(q, 0x14) * getf(q, 0x28) - getf(q, 0x18) * getf(q, 0x24));          /* right = up x at */
    putf(q, 0x04, getf(q, 0x18) * getf(q, 0x20) - getf(q, 0x10) * getf(q, 0x28));
    putf(q, 0x08, getf(q, 0x10) * getf(q, 0x24) - getf(q, 0x14) * getf(q, 0x20));
    putf(q, 0x20, getf(q, 0x04) * getf(q, 0x18) - getf(q, 0x08) * getf(q, 0x14));          /* at = right x up */
    putf(q, 0x24, getf(q, 0x08) * getf(q, 0x10) - getf(q, 0x00) * getf(q, 0x18));
    putf(q, 0x28, getf(q, 0x00) * getf(q, 0x14) - getf(q, 0x04) * getf(q, 0x10));
    normalize3(q + 0x20, q + 0x20);
    normalize3(q, q);
    {   const float dx = getf(q, 0x30) - px, dy = getf(q, 0x34) - y, dz = getf(q, 0x38) - pz;   /* 089961E8: moved */
        const float len = sqrtf(dx * dx + dy * dy + dz * dz);
        putf(ap, 0x10, (getf(ap, 0x10) + len) + dt); }
    putf(q, 0x30, px); putf(q, 0x34, y); putf(q, 0x38, pz);
    put32(q, 12, get32(q, 12) & 0xFFFDFFFCu);                                          /* 08991D14 */
    it->dirty[it->ndirty++] = get32(ap, 0x28);                                         /* 08976C2C at the apply */
    span(it, it->att, 0x14u); span(it, get32(ap, 0x34), 64u);
    if (get32(ap, 0x20)) {   /* the source frame's matrix into the +0x38 buffer */
        unsigned bad = 0;
        const uint8_t *src = cs_host(rd32(get32(ap, 0x44) + 4u, &bad) + 0x10u, 64u);
        uint8_t *buf = cs_host(get32(ap, 0x38), 64u);
        if (bad || !src || !buf) { it->bad++; return; }
        memmove(buf, src, 64u);
        span(it, get32(ap, 0x38), 64u);
        it->dirty[it->ndirty++] = get32(ap, 0x2C);
    }
    uint8_t *pj = cs_host(get32(ap, 0x3C), 64u);
    if (!pj) { it->bad++; return; }
    q = cs_host(get32(ap, 0x34), 64u);
    memmove(pj, q, 64u);                                                              /* the projector starts as the quad */
    putf(pj, 0x34, getf(pj, 0x34) + 50.0f);                                             /* 50 above */
    putf(pj, 0x10, getf(q, 0x20)); putf(pj, 0x14, getf(q, 0x24)); putf(pj, 0x18, getf(q, 0x28));   /* up = the quad's at */
    put32(pj, 0x20, 0); put32(pj, 0x24, 0xBF800000u); put32(pj, 0x28, 0);              /* at = straight down */
    putf(pj, 0x00, getf(pj, 0x14) * getf(pj, 0x28) - getf(pj, 0x18) * getf(pj, 0x24));    /* right = up x at */
    putf(pj, 0x04, getf(pj, 0x18) * getf(pj, 0x20) - getf(pj, 0x10) * getf(pj, 0x28));
    putf(pj, 0x08, getf(pj, 0x10) * getf(pj, 0x24) - getf(pj, 0x14) * getf(pj, 0x20));
    putf(pj, 0x10, getf(pj, 0x24) * getf(pj, 0x08) - getf(pj, 0x28) * getf(pj, 0x04));    /* up = at x right */
    putf(pj, 0x14, getf(pj, 0x28) * getf(pj, 0x00) - getf(pj, 0x20) * getf(pj, 0x08));
    putf(pj, 0x18, getf(pj, 0x20) * getf(pj, 0x04) - getf(pj, 0x24) * getf(pj, 0x00));
    normalize3(pj + 0x10, pj + 0x10);
    normalize3(pj, pj);
    put32(pj, 12, get32(pj, 12) & 0xFFFDFFFCu);                                        /* 08991D14 */
    span(it, get32(ap, 0x3C), 64u);
    it->dirty[it->ndirty++] = get32(ap, 0x30);
}

static void plain_update(cs_item *it){
    const uint32_t C = it->C;
    const float dt = it->dt;
    uint8_t *c = cs_host(C, CH_BYTES);
    unsigned bad = 0;
    if (!c) { it->bounce = 1; return; }
    uint8_t *g = c + CH_GRAPH;
    const uint8_t *sp = cs_host(rd32(get32(g, G_DEF) + 8u, &bad) + get32(g, G_STATE) * ST_BYTES, ST_BYTES);
    if (!sp || bad) { it->bounce = 1; return; }
    /* 088A598C: the clock */
    putf(g, G_DT, dt);
    putf(g, G_TIME, getf(g, G_TIME) + dt);
    if (getf(g, G_MAIN) < getf(g, G_MAIN_PREV)) for (uint32_t i = 0; i < 0x20u; i++) if (g[G_FIRED + i] == 1u) g[G_FIRED + i] = 0;
    if (getf(g, G_UP) < getf(g, G_UP_PREV)) for (uint32_t i = 0; i < 0x20u; i++) if (g[G_FIRED + i] == 2u) g[G_FIRED + i] = 0;
    span(it, C + CH_GRAPH + G_TIME, G_FIRED + 0x20u - G_TIME);
    /* 088A5A28, 088A5D64, 088A56FC: nothing fires (the pre-check); +0x34C answers 0, +0x354 is empty */
    const uint32_t hit = get32(c, CH_HIT_STATE);
    /* 0882257C: inside an attack window of the current state (088A5220 keeps its index in G+0x830) */
    int attacking = 0;
    if (get32(c, CH_STATE_FLAGS) & 0x40u) {
        float t;
        if (!c[CH_UPPER_ON]) t = rdf(get32(c, CH_MAIN_IP) + 4u, &bad);                        /* 08805E34 */
        else t = get32(c, CH_UPPER_HIER) ? rdf(get32(c, CH_UPPER_IP) + 4u, &bad) : 0.0f;      /* 08805E5C */
        const int32_t nw = (int32_t)get32(sp, ST_WIN_N);
        const uint32_t wins = get32(sp, ST_WINS);
        const uint8_t *wp = nw > 0 ? cs_host(wins, (uint32_t)nw * 12u) : NULL;
        for (int32_t i = 0; i < nw && wp; i++) {
            const uint8_t *w = wp + (uint32_t)i * 12u;
            if (getf(w, 0) <= t + getf(g, G_DT) && t < getf(w, 4)) {
                put32(g, G_WINDOW, (uint32_t)i);
                attacking = wins + (uint32_t)i * 12u != 0u;
                break;
            }
        }
        if (nw > 0 && !wp) bad++;
    }
    /* the hit list (08823670 clears it) */
    if (hit != get32(c, CH_HIT_SEEN)) { put32(c, CH_HIT_SEEN, hit); put32(c, CH_HIT_COUNT, 0); memset(c + CH_HITS, 0, 0x20u); }
    if (!attacking) {
        if (c[CH_ATTACKING]) { c[CH_ATTACKING] = 0; put32(c, CH_HIT_COUNT, 0); memset(c + CH_HITS, 0, 0x20u); put32(c, CH_HIT_SEEN, 0xFFFFFFFFu); }
    } else if (!c[CH_ATTACKING]) c[CH_ATTACKING] = 1;
    span(it, C + CH_ATTACKING, CH_HIT_SEEN + 4u - CH_ATTACKING);
    span(it, C + CH_HITS, CH_SHADOW_DONE + 1u - CH_HITS);
    /* 088235FC: the attached shadow under bone C+0x1D0 */
    if (it->att) {
        uint8_t *ap = cs_host(it->att, CS_SHADOW_BYTES);
        const uint32_t hier = get32(c, CH_HIER);
        const uint8_t *bm = cs_host(rd32(hier + 8u, &bad) + get32(c, CH_SHADOW_BONE) * 64u, 64u), *fm = cs_host(get32(c, CH_FRAME) + 0x10u, 64u);
        if (ap && bm && fm) {
            float m[16];
            mat_mul(m, bm, fm);
            shadow_follow(it, ap, m, dt);
            c[CH_SHADOW_DONE] = 1;
        } else bad++;
    }
    it->bad += bad;
}
static void cs_job(void *ctx, unsigned i){ plain_update(&((cs_item *)ctx)[i]); }

/* ==== the batch: parallel part, then the apply on CPU0 in the game's order =================================== */
static void perf(uint64_t now);
static void cs_flush(void){
    const unsigned n = cs_n;
    if (!n) return;
    cs_n = 0;
    cs_wcol = -2;   /* the next loop asks the native mesh again (on CPU0, before any item) */
    S.batches++; S.batch_items += n;
    const uint64_t t0 = cs_now();
    sho_jobs_start();
    sho_jobs_run(cs_job, cs_items, n);
    const uint64_t t1 = cs_now();
    for (unsigned i = 0; i < n; i++) {
        cs_item *it = &cs_items[i];
        S.viol += it->bad + it->wcol_miss;
        if (it->bounce) { S.bounce++; pn_ch_after_contacts_old(it->C, it->frame, it->dt); continue; }
        for (unsigned k = 0; k < it->nspan; k++) psp_mem_mark_write(it->span[k].a, it->span[k].n);
        for (unsigned k = 0; k < it->ndirty; k++) svc_frame_dirty(it->dirty[k]);
        pn_ch_contacts_tail(it->frame);
        S.queued += it->ndirty + 1u;
    }
    const uint64_t t2 = cs_now();
    S.us_batch += t1 - t0; S.us_apply += t2 - t1;
    perf(t2);
}

/* ==== the entries (pn_dispatch, CPU0) ========================================================================= */
static int cs_on(void){
    static int on = -1;
    if (charsm_mc_force >= 0) return charsm_mc_force;
    if (on < 0) {
        FILE *f = fopen("ux0:data/sho_native/charsm_mc.txt", "rb");
        int ch = -1;
        if (f) { ch = fgetc(f); fclose(f); }
        on = ch != '0';
        fprintf(stderr, "CHARSM_MC on=%d (ux0:data/sho_native/charsm_mc.txt \"0\" = the old post-contact path)\n", on);
    }
    return on;
}
void charsm_mc_barrier(void){ if (cs_n) { S.flush_barrier++; cs_flush(); } }
void charsm_mc_old_done(uint32_t C){
    if (C != cs_old_C || !cs_old_t0) return;
    S.us_old += cs_now() - cs_old_t0; S.n_old++;
    cs_old_t0 = 0;
}
static int refuse(int why, uint32_t C, uint64_t t0, int timed){
    S.why[why]++; S.serial++;
    charsm_mc_barrier();   /* the pending plain updates come first, as in the game's order */
    const uint64_t t = cs_now();
    S.us_pre += t - t0;
    cs_old_C = C; cs_old_t0 = timed ? t : 0;   /* the guest update of the same classes, for the PERF estimate */
    return 0;
}
int charsm_mc_defer(uint32_t handler, uint32_t C, float dt){
    if (!cs_on()) return 0;
    const uint64_t t0 = cs_now();
    if (!cs_mapped) cs_map_init();
    if (!cs_ctype) cs_ctype = cs_host(G_CTYPE - 128u, 384u);
    S.updates++;
    if (!cs_ctype) return refuse(CS_WHY_MAP, C, t0, 0);
    /* this character's node in the contact-group list being walked (0889DAA8 reads `next` before the handlers) */
    unsigned bad = 0;
    const uint32_t head = rd32(rd32(G_SIM, &bad) + 0x20u, &bad);
    uint32_t node = head;
    for (unsigned guard = 0; node && !bad && guard < 512u; guard++) {
        if (rd32(node + 4u, &bad) == handler) break;
        node = rd32(node + 8u, &bad);
    }
    if (!node || bad || rd32(node + 4u, &bad) != handler) return refuse(CS_WHY_NONODE, C, t0, 0);
    if (node == head && cs_n) { S.leftover++; cs_flush(); }   /* never met: a batch left by an earlier loop */
    const int last = rd32(node + 8u, &bad) == 0u;
    cs_item *it = &cs_items[cs_n];
    memset(it, 0, sizeof *it);
    it->C = C; it->dt = dt;
    it->frame = rd32(C + CH_FRAME, &bad);
    const int why = bad ? CS_WHY_MAP : precheck(it);
    if (why >= 0) return refuse(why, C, t0, why == CS_WHY_EVENT || why == CS_WHY_CUE || why == CS_WHY_TRANS);
    /* a pending item that shares memory with this one goes first */
    for (unsigned i = 0; i < cs_n; i++) {
        const cs_item *o = &cs_items[i];
        if (overlaps(o, it)) {
            S.flush_early++;
            const cs_item keep = *it;
            cs_flush();
            cs_items[0] = keep; it = &cs_items[0];
            break;
        }
    }
    cs_n++;
    S.plain++;
    S.us_pre += cs_now() - t0;
    if (last || cs_n == CS_MAX) { if (last) S.flush_last++; else S.flush_early++; cs_flush(); }
    return 1;
}
void charsm_mc_reset(void){ cs_n = 0; memset(cs_cache, 0, sizeof cs_cache); cs_age = 0; cs_wcol = -2; cs_old_t0 = 0; }

static void perf(uint64_t now){
    static uint64_t next;
    if (now < next) return;
    next = now + 10000000u;
    const double old_avg = S.n_old ? (double)S.us_old / (double)S.n_old : 0.0;
    const double saved = (double)S.plain * old_avg - (double)(S.us_pre + S.us_batch + S.us_apply);
    fprintf(stderr, "PERF CHARSM_MC updates=%llu plain=%llu serial=%llu batches=%llu items=%llu queued=%llu flush_last=%llu flush_barrier=%llu "
            "flush_early=%llu leftover=%llu bounce=%llu viol=%llu cache=%llu/%llu/%llu us_pre=%llu us_batch=%llu us_apply=%llu "
            "old=%llu/%lluus est_saved_us=%.0f why=travis:%llu,class:%llu,nonode:%llu,map:%llu,event:%llu,cue:%llu,trans:%llu,shadow:%llu,wcol:%llu\n",
            (unsigned long long)S.updates, (unsigned long long)S.plain, (unsigned long long)S.serial, (unsigned long long)S.batches,
            (unsigned long long)S.batch_items, (unsigned long long)S.queued, (unsigned long long)S.flush_last, (unsigned long long)S.flush_barrier,
            (unsigned long long)S.flush_early, (unsigned long long)S.leftover, (unsigned long long)S.bounce, (unsigned long long)S.viol,
            (unsigned long long)S.cache_hit, (unsigned long long)S.cache_miss, (unsigned long long)S.cache_inval,
            (unsigned long long)S.us_pre, (unsigned long long)S.us_batch, (unsigned long long)S.us_apply,
            (unsigned long long)S.n_old, (unsigned long long)S.us_old, saved,
            (unsigned long long)S.why[CS_WHY_TRAVIS], (unsigned long long)S.why[CS_WHY_CLASS], (unsigned long long)S.why[CS_WHY_NONODE],
            (unsigned long long)S.why[CS_WHY_MAP], (unsigned long long)S.why[CS_WHY_EVENT], (unsigned long long)S.why[CS_WHY_CUE],
            (unsigned long long)S.why[CS_WHY_TRANS], (unsigned long long)S.why[CS_WHY_SHADOW], (unsigned long long)S.why[CS_WHY_WCOL]);
}
