/* Bench stand: the F2 (effects), F3 (physics) and F4 (player and monsters)
 * data recorder (SHO_BENCH_REC builds). File: run/rec/S<stamp>_<zone>_<part>.shsim,
 * format bench/sho_sim_format.h + bench/SHO_REC_FORMAT.md "Simulation file".
 *
 * Read-only on guest memory; every byte goes through the write ring
 * (sho_rec_io.c), the writer thread on CPU2 writes the file. Hooks (all on
 * the game thread, guest token held; each is a NULL pointer / a single
 * test while no .shsim file is open):
 *   088DAD30 tick begin/end            stage_diag.c
 *   0889DD80 physics step before/after physics/g2_pipeline.c (PHYS_ENTRY)
 *   0889DAA8 contact handler calls    physics/g2_pipeline.c (each node, after its arrays are built)
 *   0899F340 / 0899EFA4 / 0899790C / 08997C40 kinematic poses and bounds   physics/g1_body.c, g1_world.c
 *   0892DA48 world segment query      prepare_monster_native.py (the batch wrapper)
 *   0886A1AC effect manager handler   stage_diag.c
 *   0886B790 effect spawn, 08869CB0 effect release, 088A5A28 timed animation
 *   events, 0883A20C FireGun, 0887E264 object spawn from the queue: wrappers
 *   below (build.py renames the generated ones to native_reference_*).
 *
 * What is recorded when:
 *   F4 every physics substep (and once per tick without one): pad, every
 *      character of the character manager, events; C4_TYPE once per type and
 *      file; the raw character object once a second.
 *   F3 every substep while an enemy is alive or a non-kinematic body is
 *      awake, else one substep a second; kinematic poses, bounds and queries
 *      always.
 *   F2 every effect tick (once per frame: the manager ticks on the last
 *      substep only), spawns and releases as they happen. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#include <psp2/io/stat.h>
#include "bench/sho_bench_io.h"
#include "bench/sho_rec_io.h"
#include "bench/sho_rec_format.h"
#include "bench/sho_sim_format.h"

/* ---- guest addresses (evidence: bench/SHO_REC_FORMAT.md "Simulation file") ------------- */
#define G_SIM          0x089EF858u   /* *: the physics simulation (0889D908) */
#define G_CHARS        0x089EEAA8u   /* *: character manager; used list head +0x27D4, count +0x27D8 (08855008) */
#define G_FX           0x089EECC0u   /* *: effect manager (08869440) */
#define G_MSG_POSTTICK 0x08D8B0D8u   /* the running post-tick event (0886A1AC ticks on it) */
#define G_WORLD        0x08D8BF40u   /* +8 substep dt, +0x1C last substep, +0x24 substeps */
#define G_RUNNING      0x089F7A90u   /* u8: game running (08911CA8) */
#define G_PAD          0x08D8BC24u   /* *: active pad (0x88990fc) */
#define G_INVENTORY    0x089EF6E0u   /* *: inventory, +0x54 equipped */
/* character C (CCharacterBehaviour; an enemy E = C - 0x30) */
#define C_FRAME 0x38u
#define C_VT 0x3Cu
#define C_TAG 0x40u
#define C_ANIMS 0xCCu
#define C_NANIMS 0xD8u
#define C_INTERP 0x168u
#define C_GRAPH 0x2B8u
#define C_HP 0xB6Cu
#define C_PHYS 0xB90u
#define C_LIFE 0xEA4u
#define C_TARGET 0x1478u
#define E_ALERT 0x2764u
#define E_HITKIND 0x2C40u

/* hooks (NULL while no file is open) */
void (*sho_rec_phys_hook)(int after, uint32_t sim, float dt);
void (*sho_rec_dispatch_hook)(uint32_t obj, uint32_t handler, uint32_t arr_a, uint32_t na, uint32_t arr_b, uint32_t nb);
void (*sho_rec_kin_hook)(uint32_t kind, uint32_t inst, uint32_t a, uint32_t b);
void (*sho_rec_query_hook)(uint32_t mesh, uint32_t from, uint32_t to, uint32_t record, uint32_t hit);
void (*sho_rec_fx_hook)(int after, uint32_t manager, uint32_t msg);
void (*sho_rec_tick_hook)(int end);
uint32_t sho_rec_f1_tag(void);                       /* sho_bench_rec.c: the F1 frame tag being captured, 0 none */
void sho_ptx_bench_rng(uint32_t out[4]) __attribute__((weak));   /* ptx_native.c (SHO_BENCH) */
char sho_rec_cov_text[6][100];                       /* debug.c draws these over the game while REC is on */

/* ---- capacities ------------------------------------------------------------------------- */
#define K_OBJ     64u     /* per world (the game's worlds hold 40) */
#define K_SHAPES  4096u   /* shapes written in this file */
#define K_KIN     1024u   /* kinematic objects known in this file */
#define K_PEND    512u    /* kin / query rows waiting for their substep */
#define K_MANI    256u    /* manifolds per solver */
#define K_CHARS   64u
#define K_TYPES   64u
#define K_CLIPS   512u
#define K_STATES  512u
#define K_SLOTS   96u
#define K_PTX     128u
#define K_LABELS  128u
#define TICKS_PER_FILE 3000u

typedef struct {
    char label[32];
    uint32_t def, vt, tag, clips, states, file;      /* file: serial of the file its C4_TYPE went to */
    uint32_t seen_clip[K_CLIPS / 32], seen_state[K_STATES / 32];
    uint32_t n_clip_seen, n_state_seen, chars;
    /* anim4: names already noted for bench_anim_have_take, per clip table / graph
     * (Travis's clip table differs per zone: the bits restart with a new table) */
    uint32_t named_clip[K_CLIPS / 32], named_state[K_STATES / 32], named_table, named_def;
} sim_type;
typedef struct { uint32_t chr, type, life, state, alive_seen; float hp; uint64_t raw_us; } sim_char;
typedef struct { uint32_t chr; char label[32]; } sim_label;

static struct {
    int on, failed;
    char name[96];
    uint32_t file_serial, session;
    /* serials */
    uint32_t tick, step, tick_first_step, tick_steps, in_step, fx_called, tick_f4;
    /* gating */
    uint64_t last_full_us, now_us;
    uint32_t full, dyn_awake, enemies_alive, chars_now, fx_live;
    /* per-file tables (rio memory) */
    uint32_t *shapes; uint32_t nshapes;
    uint32_t *kin; uint32_t nkin;
    shsim_ph_kin *pend_kin; uint32_t npend_kin;
    shsim_ph_query *pend_q; uint32_t npend_q;
    sim_type *types; uint32_t ntypes;
    sim_char *chars; uint32_t nchars;
    shsim_ph_body *bodies;       /* staging for one phase */
    shsim_ph_contact *mani;
    shsim_c4_char *crow;
    shsim_fx_slot *slots;
    shsim_fx_ptx *ptx;
    uint8_t *raw;                /* one raw character object */
    uint8_t *typebuf;            /* one C4_TYPE chunk */
    /* inventory */
    uint32_t inv_item, inv_count, inv_loaded;
    char weapons[16][32]; uint32_t nweapons;
    /* fx spawn / release / anim event / fire wrappers */
    uint32_t sp_m, sp_def, sp_owner, sp_cbs, sp_flags, sp_bounds;
    /* file inventory */
    uint32_t f_ticks, f_steps, f_full, f_bodies_max, f_contacts_max, f_dispatch, f_kin, f_queries, f_fx_spawns, f_fx_ends, f_fx_slots_max;
    uint32_t f_events, f_anim_events, f_fires, f_chars_max, f_raw, f_types, f_shapes;
    uint64_t f_bytes;
    uint32_t cov_tick;
} S;
static sim_label labels[K_LABELS];   /* spawn queue type of each character made by 0887E264; kept while REC is off */
static uint32_t nlabels_next;
static uint32_t sim_session_next;

/* ---- guest reads ----------------------------------------------------------------------- */
static const uint8_t *rd(uint32_t a, uint32_t n){
    if (a < PSP_RAM_BASE || (uint64_t)a + n > (uint64_t)PSP_RAM_BASE + PSP_RAM_SIZE) return NULL;
    return (const uint8_t *)psp_mem_read_ptr(a, n);
}
static uint32_t w32(uint32_t a){ const uint8_t *p = rd(a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static uint32_t u16at(uint32_t a){ const uint8_t *p = rd(a, 2); uint16_t v = 0; if (p) memcpy(&v, p, 2); return v; }
static uint32_t u8at(uint32_t a){ const uint8_t *p = rd(a, 1); return p ? *p : 0u; }
static float f32(uint32_t a){ const uint32_t v = w32(a); float f; memcpy(&f, &v, 4); return f; }
static int copy(uint32_t a, void *dst, uint32_t n){ const uint8_t *p = rd(a, n); if (p) memcpy(dst, p, n); else memset(dst, 0, n); return p != NULL; }
static int ok(uint32_t a, uint32_t n){ return rd(a, n) != NULL; }
static void str(uint32_t a, char *out, uint32_t n){
    uint32_t i = 0;
    for (; i + 1 < n; i++) { const uint8_t *p = rd(a + i, 1); if (!p || *p < 32 || *p > 126) break; out[i] = (char)*p; }
    out[i] = 0;
}
static int bit(uint32_t words, uint32_t i){ return words && (w32(words + (i >> 5) * 4u) >> (i & 31u) & 1u); }

static uint32_t chunk(uint32_t kind, uint32_t tag, const void *a, uint32_t na, const void *b, uint32_t nb){
    if (!S.on) return 0;
    const uint32_t n = rio_chunk(RIO_SIM, kind, tag, a, na, b, nb);
    S.f_bytes += n;
    return n;
}
static uint32_t ev_tag(void){ return S.in_step ? S.step : S.step + 1u; }

/* ---- characters --------------------------------------------------------------------------- */
/* Every character (player, monsters, bosses, cutscene characters) from the
 * character manager's used list: node {+0 obj = C+0x40, +4 next}; type tag
 * *(C+0x40): 1 player, 2 enemy (and boss subclasses), 0 cutscene/base; 4 is a
 * non-character class in the same list. */
static uint32_t chars_list(uint32_t *out, uint32_t max){
    const uint32_t mgr = w32(G_CHARS);
    if (!ok(mgr, 0x27E4)) return 0;
    uint32_t n = 0, node = w32(mgr + 0x27D4u);
    for (unsigned guard = 0; node && guard < 64u && n < max; guard++) {
        const uint32_t obj = w32(node), c = obj - 0x40u, tag = w32(obj);
        if (obj && tag <= 2u && ok(c, 0xEA8) && ok(w32(c + C_VT), 4)) out[n++] = c;
        node = w32(node + 4u);
    }
    return n;
}
static const char *label_of(uint32_t c){
    for (uint32_t i = 0; i < K_LABELS; i++) if (labels[i].chr == c && labels[i].label[0]) return labels[i].label;
    return NULL;
}
static uint32_t type_of(uint32_t c){
    const uint32_t tag = w32(c + C_TAG), def = w32(c + C_GRAPH + 0x804u);
    char label[32];
    const char *l = label_of(c);
    if (l) snprintf(label, sizeof label, "%s", l);
    else if (tag == 1u) snprintf(label, sizeof label, "Player");
    else snprintf(label, sizeof label, "%s_%08X", tag == 2u ? "Enemy" : "IGC", (unsigned)def);
    for (uint32_t i = 0; i < S.ntypes; i++) if (!strcmp(S.types[i].label, label)) {
        sim_type *t = &S.types[i];
        if (t->def != def) { t->def = def; t->file = 0; }   /* reloaded assets: the type row again */
        return i;
    }
    if (S.ntypes >= K_TYPES) return K_TYPES - 1u;
    sim_type *t = &S.types[S.ntypes]; memset(t, 0, sizeof *t);
    snprintf(t->label, sizeof t->label, "%s", label);
    t->def = def; t->vt = w32(c + C_VT); t->tag = tag;
    S.cov_tick = 1000u;   /* the screen lines at this tick's end */
    return S.ntypes++;
}
/* C4_TYPE: the character's clip table (C+0xCC entries of 0x60: name, hash +0x20,
 * clip +0x24, sub layer +0x5C; count C+0xD8), its graph states (def +0 count,
 * +8 -> states of 0x98: name +4, flags +0x24, mode +0x50, speed +0x54, timed
 * events +0x68) and its parameter slots (graph +0: 64 x 0x20: type, value,
 * name[0x14] +8, hash +0x1C). */
static void type_write(uint32_t id, uint32_t c){
    sim_type *t = &S.types[id];
    const uint32_t g = c + C_GRAPH, def = w32(g + 0x804u), table = w32(c + C_ANIMS);
    uint32_t clips = w32(c + C_NANIMS), states = def ? w32(def) : 0u;
    if (clips > K_CLIPS) clips = K_CLIPS;
    if (states > K_STATES) states = K_STATES;
    t->clips = clips; t->states = states; t->vt = w32(c + C_VT); t->tag = w32(c + C_TAG);
    uint8_t *b = S.typebuf; uint32_t o = sizeof(shsim_c4_type);
    shsim_c4_type h; memset(&h, 0, sizeof h);
    h.type = id; h.vtable = t->vt; h.def = def; h.tag = t->tag; h.clips = clips; h.states = states; h.params = SHSIM_PARAMS; h.table = table;
    memcpy(h.label, t->label, sizeof h.label);
    memcpy(b, &h, sizeof h);
    for (uint32_t i = 0; i < clips; i++, o += sizeof(shsim_c4_clip)) {
        shsim_c4_clip r; memset(&r, 0, sizeof r);
        const uint32_t e = table + 0x60u * i;
        str(e, r.name, sizeof r.name); r.hash = w32(e + 0x20u); r.clip = w32(e + 0x24u); r.sub = u8at(e + 0x5Cu);
        memcpy(b + o, &r, sizeof r);
    }
    const uint32_t sb = def ? w32(def + 8u) : 0u;
    for (uint32_t i = 0; i < states; i++, o += sizeof(shsim_c4_state)) {
        shsim_c4_state r; memset(&r, 0, sizeof r);
        const uint32_t st = sb + 0x98u * i;
        str(st + 4u, r.name, sizeof r.name); r.flags = w32(st + 0x24u); r.mode = w32(st + 0x50u); r.speed = f32(st + 0x54u); r.events = w32(st + 0x68u);
        memcpy(b + o, &r, sizeof r);
    }
    for (uint32_t i = 0; i < SHSIM_PARAMS; i++, o += sizeof(shsim_c4_param)) {
        shsim_c4_param r; memset(&r, 0, sizeof r);
        const uint32_t p = g + 0x20u * i;
        r.type = w32(p); str(p + 8u, r.name, sizeof r.name); r.hash = w32(p + 0x1Cu);
        memcpy(b + o, &r, sizeof r);
    }
    chunk(SHSIM_C4_TYPE, ev_tag(), b, o, NULL, 0);
    t->file = S.file_serial; S.f_types++;
}
static void coverage_mark(sim_type *t, int32_t clip, int32_t sub, int32_t state){
    const int32_t v[2] = { clip, sub };
    for (int k = 0; k < 2; k++)
        if (v[k] >= 0 && (uint32_t)v[k] < K_CLIPS && !(t->seen_clip[v[k] >> 5] >> (v[k] & 31) & 1u)) { t->seen_clip[v[k] >> 5] |= 1u << (v[k] & 31); t->n_clip_seen++; S.cov_tick = 1000u; }
    if (state >= 0 && (uint32_t)state < K_STATES && !(t->seen_state[state >> 5] >> (state & 31) & 1u)) { t->seen_state[state >> 5] |= 1u << (state & 31); t->n_state_seen++; S.cov_tick = 1000u; }
}
/* anim4: the names seen for the first time, for the anim stand's coverage file
 * (bench_anim_have_take). Read from the character's own tables at the sample,
 * so a name is right even when its type's table changes with the zone. */
static char have_ring[16384];
static uint32_t have_len, have_drops;
static void have_put(const sim_type *t, char kind, uint32_t name_at){
    char nm[33]; str(name_at, nm, sizeof nm);
    if (!nm[0]) return;
    char line[80];
    const int n = snprintf(line, sizeof line, "%s %c %s\n", t->label, kind, nm);
    if (n <= 0 || (uint32_t)n >= sizeof line) return;
    if (have_len + (uint32_t)n >= sizeof have_ring) { have_drops++; return; }
    memcpy(have_ring + have_len, line, (size_t)n); have_len += (uint32_t)n;
}
static void have_note(sim_type *t, uint32_t c, int32_t clip, int32_t sub, int32_t state){
    const uint32_t table = w32(c + C_ANIMS), def = w32(c + C_GRAPH + 0x804u);
    if (table != t->named_table) { memset(t->named_clip, 0, sizeof t->named_clip); t->named_table = table; }
    if (def != t->named_def) { memset(t->named_state, 0, sizeof t->named_state); t->named_def = def; }
    const uint32_t clips = w32(c + C_NANIMS), states = def ? w32(def) : 0u;
    const int32_t v[2] = { clip, sub };
    for (int k = 0; k < 2; k++)
        if (v[k] >= 0 && (uint32_t)v[k] < K_CLIPS && (uint32_t)v[k] < clips && !(t->named_clip[v[k] >> 5] >> (v[k] & 31) & 1u)) {
            t->named_clip[v[k] >> 5] |= 1u << (v[k] & 31);
            have_put(t, 'c', table + 0x60u * (uint32_t)v[k]);
        }
    if (state >= 0 && (uint32_t)state < K_STATES && (uint32_t)state < states && !(t->named_state[state >> 5] >> (state & 31) & 1u)) {
        t->named_state[state >> 5] |= 1u << (state & 31);
        have_put(t, 's', w32(def + 8u) + 0x98u * (uint32_t)state + 4u);
    }
}
int bench_anim_have_take(char *out, int n){
    if (!out || n <= 0) return -1;
    out[0] = 0;
    if (!S.types) return -1;
    uint32_t k = have_len;
    if (k >= (uint32_t)n) {   /* whole lines only */
        k = (uint32_t)n - 1u;
        while (k && have_ring[k - 1] != '\n') k--;
    }
    memcpy(out, have_ring, k); out[k] = 0;
    memmove(have_ring, have_ring + k, have_len - k); have_len -= k;
    return (int)k;
}
static sim_char *char_slot(uint32_t c, int *fresh){
    *fresh = 0;
    for (uint32_t i = 0; i < S.nchars; i++) if (S.chars[i].chr == c) return &S.chars[i];
    for (uint32_t i = 0; i < S.nchars; i++) if (!S.chars[i].chr) { memset(&S.chars[i], 0, sizeof S.chars[i]); S.chars[i].chr = c; *fresh = 1; return &S.chars[i]; }
    if (S.nchars >= K_CHARS) return NULL;
    sim_char *x = &S.chars[S.nchars++]; memset(x, 0, sizeof *x); x->chr = c; *fresh = 1;
    return x;
}
static void event(uint32_t kind, uint32_t c, uint32_t a, uint32_t b, uint32_t cc, uint32_t d, const float *f, const char *name){
    shsim_c4_event e; memset(&e, 0, sizeof e);
    e.step = ev_tag(); e.kind = kind; e.chr = c; e.a = a; e.b = b; e.c = cc; e.d = d;
    if (f) memcpy(e.f, f, sizeof e.f);
    if (name) snprintf(e.name, sizeof e.name, "%s", name);
    chunk(SHSIM_C4_EVENT, e.step, &e, sizeof e, NULL, 0);
    S.f_events++;
}
static uint32_t char_row(shsim_c4_char *r, uint32_t c){
    memset(r, 0, sizeof *r);
    const uint32_t tag = w32(c + C_TAG), e = tag == 2u ? c - 0x30u : 0u, g = c + C_GRAPH, ip = w32(c + C_INTERP);
    r->chr = c; r->enemy = e; r->vtable = w32(c + C_VT); r->tag = tag;
    r->life = w32(c + C_LIFE); r->hp = f32(c + C_HP); r->physics = w32(c + C_PHYS);
    if (e) { r->alert = w32(e + E_ALERT); r->hit_kind = w32(e + E_HITKIND); }
    if (tag == 1u) r->target = w32(c + C_TARGET);
    const uint32_t fr = w32(c + C_FRAME);
    if (fr) copy(fr + 0x10u, r->m, 64);
    r->clip = ip ? w32(ip) : 0u; r->clip_time = ip ? f32(ip + 4u) : 0.0f; r->clip_length = r->clip ? f32(r->clip + 0xCu) : 0.0f;
    r->main_index = (int32_t)w32(c + 0x170u); r->main_target = (int32_t)w32(c + 0x174u); r->blend_length = f32(c + 0x180u); r->blend_left = f32(c + 0x184u);
    r->speed = f32(c + 0x190u); r->playing = w32(c + 0x198u); r->time_scale = f32(c + 0x2A0u);
    r->sub_index = (int32_t)w32(c + 0x178u); r->sub_target = (int32_t)w32(c + 0x17Cu); r->sub_blend_length = f32(c + 0x188u); r->sub_blend_left = f32(c + 0x18Cu);
    r->sub_speed = f32(c + 0x194u); r->sub_playing = w32(c + 0x19Cu); r->sub_active = u8at(c + 0x255u);
    r->state = (int32_t)w32(g + 0x80Cu); r->state_time = f32(g + 0x810u); r->graph_dt = f32(g + 0x814u); r->graph_blend = f32(g + 0x818u);
    r->clock_main = f32(g + 0x81Cu); r->clock_sub = f32(g + 0x828u);
    for (uint32_t i = 0; i < SHSIM_PARAMS; i++) {
        const uint32_t t = w32(g + 0x20u * i) & 3u;
        r->param_types[i >> 4] |= t << ((i & 15u) * 2u);
        r->params[i] = w32(g + 0x20u * i + 4u);
    }
    return tag;
}
static void state_name(uint32_t c, int32_t state, char *out, uint32_t n){
    out[0] = 0;
    const uint32_t def = w32(c + C_GRAPH + 0x804u);
    if (!def || state < 0 || (uint32_t)state >= w32(def)) return;
    str(w32(def + 8u) + 0x98u * (uint32_t)state + 4u, out, n);
}
/* The equipped item: name item+0, category +0x50 (3 = reloadable gun), count
 * +0x58, magazine capacity +0x60 (999999 = endless), rounds loaded +0x64;
 * reserve = the count of the item "<name>Ammo". */
static void inventory(uint32_t tag){
    const uint32_t inv = w32(G_INVENTORY);
    if (!ok(inv, 0xA4)) return;
    const uint32_t it = w32(inv + 0x54u);
    const uint32_t count = it ? w32(it + 0x58u) : 0u, loaded = it ? w32(it + 0x64u) : 0u;
    if (it == S.inv_item && count == S.inv_count && loaded == S.inv_loaded) return;
    S.inv_item = it; S.inv_count = count; S.inv_loaded = loaded;
    shsim_c4_inv r; memset(&r, 0, sizeof r);
    r.step = tag; r.item = it;
    if (it && ok(it, 0x6C)) {
        str(it, r.name, sizeof r.name);
        r.category = w32(it + 0x50u); r.count = count; r.capacity = w32(it + 0x60u); r.loaded = loaded;
        char ammo[48]; snprintf(ammo, sizeof ammo, "%sAmmo", r.name);
        const int n = r.name[0] ? bench_item_count(ammo) : -1;
        r.reserve = n < 0 ? 0xFFFFFFFFu : (uint32_t)n;
        uint32_t k = 0;
        for (; k < S.nweapons; k++) if (!strcmp(S.weapons[k], r.name)) break;
        if (k == S.nweapons && S.nweapons < 16u && r.name[0]) snprintf(S.weapons[S.nweapons++], 32, "%s", r.name);
    }
    chunk(SHSIM_C4_INV, tag, &r, sizeof r, NULL, 0);
}
/* One F4 sample: pad, inventory, every character, the changes as events. */
static void f4_sample(uint32_t tag){
    shsim_c4_pad pad; memset(&pad, 0, sizeof pad);
    const uint32_t p = w32(G_PAD);
    pad.step = tag; pad.pad = p; pad.polls = bench_input_polls();
    if (ok(p, 0x164)) { pad.buttons = w32(p + 0x4Cu); pad.lx = u8at(p + 0x50u); pad.ly = u8at(p + 0x51u); pad.buttons_game = w32(p + 0xC8u); pad.mask = w32(p + 0x160u); }
    chunk(SHSIM_C4_PAD, tag, &pad, sizeof pad, NULL, 0);
    inventory(tag);
    uint32_t list[K_CHARS];
    const uint32_t n = chars_list(list, K_CHARS);
    uint32_t alive = 0;
    /* characters gone since the last sample */
    for (uint32_t i = 0; i < S.nchars; i++) {
        if (!S.chars[i].chr) continue;
        uint32_t k = 0;
        for (; k < n; k++) if (list[k] == S.chars[i].chr) break;
        if (k == n) { event(SHSIM_EV_GONE, S.chars[i].chr, S.chars[i].type, S.chars[i].life, 0, 0, NULL, S.types[S.chars[i].type].label); S.chars[i].chr = 0; }
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t c = list[i];
        shsim_c4_char *r = &S.crow[i];
        const uint32_t tag2 = char_row(r, c);
        const uint32_t id = type_of(c);
        sim_type *t = &S.types[id];
        r->type = id;
        if (t->file != S.file_serial) type_write(id, c);
        coverage_mark(t, r->main_index, r->sub_index, r->state);
        have_note(t, c, r->main_index, r->sub_index, r->state);   /* anim4 */
        if (tag2 == 2u && r->life == 2u) alive++;
        int fresh; sim_char *x = char_slot(c, &fresh);
        if (!x) continue;
        if (fresh) {
            x->type = id; x->hp = r->hp; x->life = r->life; x->state = (uint32_t)r->state; t->chars++;
            event(SHSIM_EV_SPAWN, c, id, r->life, (uint32_t)r->state, r->vtable, NULL, t->label);
        } else {
            if (r->hp != x->hp) { const float f[4] = { x->hp, r->hp, r->hp - x->hp, 0 }; event(SHSIM_EV_HP, c, id, 0, 0, 0, f, t->label); x->hp = r->hp; }
            if (r->life != x->life) { event(SHSIM_EV_LIFE, c, x->life, r->life, 0, 0, NULL, t->label); x->life = r->life; }
            if ((uint32_t)r->state != x->state) {
                char nm[32]; state_name(c, r->state, nm, sizeof nm);
                event(SHSIM_EV_STATE, c, x->state, (uint32_t)r->state, id, 0, NULL, nm);
                x->state = (uint32_t)r->state;
            }
        }
        /* the whole object once a second: fields not decoded above */
        if (S.now_us - x->raw_us >= 1000000u || !x->raw_us) {
            x->raw_us = S.now_us ? S.now_us : 1u;
            const uint32_t base = tag2 == 2u ? c - 0x30u : c, bytes = tag2 == 2u ? 0x2C80u : tag2 == 1u ? 0x2000u : 0xC00u;
            if (copy(base, S.raw, bytes)) {
                const shsim_c4_raw h = { c, base, bytes, tag2 };
                chunk(SHSIM_C4_RAW, tag, &h, sizeof h, S.raw, bytes);
                S.f_raw++;
            }
        }
    }
    if (n) chunk(SHSIM_C4_CHAR, tag, S.crow, n * (uint32_t)sizeof *S.crow, NULL, 0);
    S.enemies_alive = alive; S.chars_now = n;
    if (n > S.f_chars_max) S.f_chars_max = n;
}

/* ---- physics ------------------------------------------------------------------------------- */
/* sim = *089EF858; wrapper = sim+12: {H0, H1}; handle H: +0 collision world W,
 * +4 solver s. W: +0 broadphase tree, +16 state arrays SR, +68 max objects,
 * +76 active count, +80 object table, +88/+92/+96/+100/+104 bit sets
 * (allocated, awake, active, simulated, in the broadphase). */
static void worlds(uint32_t sim, uint32_t w[2], uint32_t s[2]){
    const uint32_t wrap = sim ? w32(sim + 12u) : 0u;
    for (int k = 0; k < 2; k++) { const uint32_t h = wrap ? w32(wrap + 4u * (uint32_t)k) : 0u; w[k] = h ? w32(h) : 0u; s[k] = h ? w32(h + 4u) : 0u; }
}
static int kin_known(uint32_t obj){ for (uint32_t i = 0; i < S.nkin; i++) if (S.kin[i] == obj) return 1; return 0; }
static void shape_once(uint32_t shape){
    if (!shape) return;
    for (uint32_t i = 0; i < S.nshapes; i++) if (S.shapes[i] == shape) return;
    if (S.nshapes >= K_SHAPES) return;
    S.shapes[S.nshapes++] = shape;
    shsim_ph_shape r; memset(&r, 0, sizeof r);
    r.shape = shape; copy(shape, r.raw, SHSIM_SHAPE_RAW);
    r.table = w32(shape + 92u); r.type = r.table ? u16at(r.table) : 0xFFFFu;
    chunk(SHSIM_PH_SHAPE, S.step, &r, sizeof r, NULL, 0);
    S.f_shapes++;
}
/* Objects of world k into S.bodies; returns the count. */
static uint32_t bodies(uint32_t W, uint32_t k, uint32_t phase, uint32_t n, uint32_t *awake_dyn, uint32_t *objects){
    uint32_t max = w32(W + 68u);
    if (max > K_OBJ) max = K_OBJ;
    const uint32_t table = w32(W + 80u), sets[5] = { w32(W + 88u), w32(W + 92u), w32(W + 96u), w32(W + 100u), w32(W + 104u) };
    const uint32_t tree = w32(W), SR = w32(W + 16u);
    for (uint32_t idx = 0; idx < max; idx++) {
        if (!bit(sets[0], idx)) continue;
        const uint32_t obj = w32(table + 4u * idx);
        if (!obj) continue;
        uint32_t bits = 0;
        for (int b = 0; b < 5; b++) bits |= (uint32_t)bit(sets[b], idx) << b;
        (*objects)++;
        const int kin = kin_known(obj);
        if ((bits & 2u) && !kin) (*awake_dyn)++;
        if (!S.bodies) continue;
        shsim_ph_body *r = &S.bodies[n++];
        memset(r, 0, sizeof *r);
        r->phase = phase; r->world = k; r->index = idx; r->object = obj; r->bits = bits; r->kinematic = (uint32_t)kin;
        copy(obj, r->obj_raw, SHSIM_OBJ_RAW);
        r->flags = w32(obj + 8u); r->parts = u16at(obj + 12u); r->user = w32(obj + 40u);
        r->group = tree ? u16at(tree + 0xB810u + 2u * idx) : 0u;
        const uint32_t pa = w32(obj + 16u);
        if (pa && r->parts) {
            r->shape = w32(pa); r->pref = w32(pa + 4u); r->matrix = w32(pa + 8u);
            shape_once(r->shape);
            if (r->pref) {
                copy(r->pref, r->p_raw, SHSIM_P_RAW);
                const uint32_t body = w32(r->pref + 4u), sr = w32(w32(r->pref)) ? w32(w32(r->pref) + 16u) : SR;
                r->body = body;
                if (sr) {
                    copy(w32(sr) + 64u * body, r->m, 64);
                    copy(w32(sr + 8u) + 32u * body, r->v, 32);
                    copy(w32(sr + 16u) + 16u * body, r->q, 16);
                    r->bflags = w32(w32(sr + 24u) + 4u * body);
                    copy(w32(sr + 32u) + 48u * body, r->mass, 48);
                }
            }
        }
        if (n >= 2u * K_OBJ) break;
    }
    return n;
}
static void flush_pending(uint32_t tag){
    if (S.npend_kin) { chunk(SHSIM_PH_KIN, tag, S.pend_kin, S.npend_kin * (uint32_t)sizeof *S.pend_kin, NULL, 0); S.npend_kin = 0; }
    if (S.npend_q) { chunk(SHSIM_PH_QUERY, tag, S.pend_q, S.npend_q * (uint32_t)sizeof *S.pend_q, NULL, 0); S.npend_q = 0; }
}
static shsim_ph_step step_row;
static uint32_t step_kin_calls, step_queries, step_dispatch;
static void phys(int after, uint32_t sim, float dt){
    if (!S.on) return;
    uint32_t W[2], SV[2]; worlds(sim, W, SV);
    if (!after) {
        S.step++; S.tick_steps++;
        if (!S.tick_first_step) S.tick_first_step = S.step;
        S.in_step = 1;
        step_kin_calls = S.npend_kin; step_queries = S.npend_q; step_dispatch = 0;
        flush_pending(S.step);
        f4_sample(S.step);
        uint32_t reason = 0;
        if (S.enemies_alive) reason |= SHSIM_F3_ENEMIES;
        if (S.dyn_awake) reason |= SHSIM_F3_DYNAMIC;
        if (S.now_us - S.last_full_us >= 1000000u || !S.last_full_us) reason |= SHSIM_F3_SECOND;
        S.full = reason;
        memset(&step_row, 0, sizeof step_row);
        step_row.step = S.step; step_row.tick = S.tick; step_row.sub = S.tick_steps - 1u; step_row.dt = dt; step_row.sim = sim;
        step_row.reason = reason;
        for (int k = 0; k < 2; k++) { step_row.world[k] = W[k]; step_row.solver[k] = SV[k]; }
        if (reason) {
            S.last_full_us = S.now_us ? S.now_us : 1u;
            uint32_t n = 0, ad = 0, obj = 0;
            for (uint32_t k = 0; k < 2; k++) if (W[k]) n = bodies(W[k], k, 0, n, &ad, &obj);
            (void)obj;
            if (n) chunk(SHSIM_PH_BODY, S.step, S.bodies, n * (uint32_t)sizeof *S.bodies, NULL, 0);
            if (n > S.f_bodies_max) S.f_bodies_max = n;
            step_row.recorded |= 1u;
        }
        return;
    }
    /* after the step */
    uint32_t n = 0, ad = 0;
    shsim_ph_body *keep = S.bodies;
    if (!S.full) S.bodies = NULL;   /* count only */
    for (uint32_t k = 0; k < 2; k++) if (W[k]) { uint32_t o = 0; n = bodies(W[k], k, 1, n, &ad, &o); step_row.objects[k] = o; step_row.active[k] = w32(W[k] + 76u); }
    S.bodies = keep;
    S.dyn_awake = ad; step_row.dynamic_awake = ad; step_row.kinematic = S.nkin;
    if (S.full) {
        if (n) chunk(SHSIM_PH_BODY, S.step, S.bodies, n * (uint32_t)sizeof *S.bodies, NULL, 0);
        step_row.recorded |= 2u;
        uint32_t m = 0;
        for (uint32_t k = 0; k < 2; k++) {
            const uint32_t s = SV[k];
            if (!s) continue;
            uint32_t cnt = w32(s + 144u);
            const uint32_t base = w32(s + 140u);
            if (cnt > K_MANI) cnt = K_MANI;
            for (uint32_t i = 0; i < cnt; i++) {
                shsim_ph_contact *c = &S.mani[m++];
                c->world = k; c->index = i; copy(base + 224u * i, c->raw, SHSIM_MANIFOLD_RAW);
            }
        }
        if (m) chunk(SHSIM_PH_CONTACT, S.step, S.mani, m * (uint32_t)sizeof *S.mani, NULL, 0);
        if (m > S.f_contacts_max) S.f_contacts_max = m;
        step_row.recorded |= 4u;
        S.f_full++;
    }
    const uint32_t s0 = SV[0];
    if (s0) {
        step_row.awake = w32(s0 + 120u); step_row.pairs = w32(s0 + 132u); step_row.contacts = w32(s0 + 144u);
        step_row.constraints = w32(s0 + 184u); step_row.islands = w32(s0 + 200u); step_row.links = w32(s0 + 996u);
    }
    step_row.kin_calls = step_kin_calls; step_row.queries = step_queries; step_row.dispatch = step_dispatch;
    chunk(SHSIM_PH_STEP, S.step, &step_row, sizeof step_row, NULL, 0);
    S.in_step = 0; S.f_steps++;
}
/* 0889DAA8: one contact-group node's handler calls; arrays of 44-byte records
 * (sim+48: whole-object contacts, sim+752: part contacts), rebuilt per node. */
static void dispatch(uint32_t obj, uint32_t handler, uint32_t arr_a, uint32_t na, uint32_t arr_b, uint32_t nb){
    if (!S.on || !S.full) return;
    shsim_ph_dispatch rows[32]; uint32_t n = 0;
    for (uint32_t side = 0; side < 2; side++) {
        const uint32_t base = side ? arr_b : arr_a, cnt = side ? nb : na;
        for (uint32_t i = 0; i < cnt && i < 16u && n < 32u; i++) {
            shsim_ph_dispatch *r = &rows[n++];
            r->object = obj; r->handler = handler; r->side = side; r->index = i; copy(base + 44u * i, r->raw, SHSIM_DISPATCH_RAW);
        }
    }
    if (!n) return;
    chunk(SHSIM_PH_DISPATCH, S.step, rows, n * (uint32_t)sizeof rows[0], NULL, 0);
    step_dispatch += n; S.f_dispatch += n;
}
static void kin(uint32_t kind, uint32_t inst, uint32_t a, uint32_t b){
    if (!S.on) return;
    if (kind == SHSIM_KIN_POSE && !kin_known(inst) && S.nkin < K_KIN) S.kin[S.nkin++] = inst;
    if (S.npend_kin >= K_PEND) flush_pending(ev_tag());
    shsim_ph_kin *r = &S.pend_kin[S.npend_kin++];
    memset(r, 0, sizeof *r);
    r->step = ev_tag(); r->kind = kind; r->inst = inst; r->in_step = S.in_step;
    if (kind == SHSIM_KIN_POSE) {   /* 0899F340(inst, part): the part entry {shape, P, matrix} */
        const uint32_t e = w32(inst + 16u) + 12u * (a & 0xFFFFu);
        r->part = a & 0xFFFFu; r->a = w32(e + 4u); r->b = w32(e + 8u);
        copy(r->b, r->m, 64);
    } else if (kind == SHSIM_KIN_BOUNDS) {   /* 0899EFA4(W, inst, box) */
        r->a = a; r->b = b; if (b) copy(b, r->m, 32);
    }
    S.f_kin++;
}
static void query(uint32_t mesh, uint32_t from, uint32_t to, uint32_t record, uint32_t hit){
    if (!S.on) return;
    if (S.npend_q >= K_PEND) flush_pending(ev_tag());
    shsim_ph_query *r = &S.pend_q[S.npend_q++];
    memset(r, 0, sizeof *r);
    r->step = ev_tag(); r->mesh = mesh; r->record = record; r->hit = hit;
    copy(from, r->from, 12); copy(to, r->to, 12);
    if (record && hit) copy(record, r->out, sizeof r->out);
    S.f_queries++;
}

/* ---- effects ------------------------------------------------------------------------------- */
/* Manager m = *089EECC0: 96 slots of 0x6C from +0x3C0C, live count +0x6490.
 * Slot: +0 in use, +4 clone, +8 HAnim hierarchy, +0xC bounds, +0x10 animation,
 * +0x20 particle handle, +0x24 def, +0x28 stage, +0x2C done, +0x30 held, +0x34
 * u16 flags, +0x38 anchor / shape, +0x40.. callbacks, +0x5C user, +0x60 child,
 * +0x64 owner. Def: per-stage entries at def+4+4*stage (byte 0 type, byte 1
 * bone). */
static uint32_t fx_in_tick;
static void slot_fields(uint32_t s, uint32_t *def, uint32_t *type, uint32_t *bone){
    *def = w32(s + 0x24u);
    const uint32_t e = *def ? *def + 4u + 4u * u8at(s + 0x28u) : 0u;
    *type = e ? u8at(e) : 0xFFu; *bone = e ? u8at(e + 1u) : 0xFFu;
}
static void fx(int after, uint32_t m, uint32_t msg){
    if (!after) { fx_in_tick = 1; return; }
    fx_in_tick = 0;
    if (!S.on) return;
    S.fx_called++;
    /* 0886A1AC ticks the slots (08869E70) only on the running post-tick event and
     * when world 08D8BF40 +0x1C is set (the last substep), dt = +8 x +0x24 */
    if (!msg || w32(msg) != w32(G_MSG_POSTTICK) || !w32(G_WORLD + 0x1Cu)) return;
    if (!m) m = w32(G_FX);
    if (!ok(m, 0x6B24)) return;
    shsim_fx_tick t; memset(&t, 0, sizeof t);
    t.tick = S.tick; t.manager = m; t.live = w32(m + 0x6490u); t.called = S.fx_called; t.dt = f32(G_WORLD + 8u) * f32(G_WORLD + 0x24u);
    t.reserved[0] = u8at(G_RUNNING);
    if (sho_ptx_bench_rng) sho_ptx_bench_rng(t.rng);
    chunk(SHSIM_FX_TICK, S.tick, &t, sizeof t, NULL, 0);
    S.fx_live = t.live;
    uint32_t n = 0, np = 0;
    for (uint32_t i = 0; i < K_SLOTS; i++) {
        const uint32_t s = m + 0x3C0Cu + 0x6Cu * i;
        if (!w32(s)) continue;
        shsim_fx_slot *r = &S.slots[n++];
        memset(r, 0, sizeof *r);
        r->index = i; r->slot = s; copy(s, r->raw, SHSIM_SLOT_RAW);
        slot_fields(s, &r->def, &r->type, &r->bone);
        r->stage = u8at(s + 0x28u); r->done = u8at(s + 0x2Cu); r->held = u8at(s + 0x30u); r->flags = u16at(s + 0x34u); r->owner = w32(s + 0x64u);
        const uint32_t h = w32(s + 8u);
        if (h && w32(s + 0x10u)) { const uint32_t ip = w32(h + 0x20u); if (ip) { r->has_clip = 1; r->clip_time = f32(ip + 4u); } }
        r->clone = w32(s + 4u);
        if (r->clone) { r->frame = w32(r->clone + 4u); if (r->frame) copy(r->frame + 0x50u, r->ltm, 64); }
        /* particles: handle +4 count, +8 -> entries of 8 (root item +4); item +0 set, +0x12C time; set +4 start, +8 live, +0x50 emitting */
        const uint32_t ph = w32(s + 0x20u);
        if (ph) {
            uint32_t cnt = w32(ph + 4u); const uint32_t ents = w32(ph + 8u);
            if (cnt > 16u) cnt = 16u;
            for (uint32_t k = 0; k < cnt && np < K_PTX; k++) {
                const uint32_t item = w32(ents + 8u * k + 4u), set = item ? w32(item) : 0u;
                if (!item) continue;
                shsim_fx_ptx *p = &S.ptx[np++];
                p->slot_index = i; p->slot = s; p->set = set; p->item = item; p->item_time = f32(item + 0x12Cu);
                if (set) { p->start_time = f32(set + 4u); p->live = w32(set + 8u); p->emitting = u8at(set + 0x50u); }
            }
        }
    }
    if (n) chunk(SHSIM_FX_SLOT, S.tick, S.slots, n * (uint32_t)sizeof *S.slots, NULL, 0);
    if (np) chunk(SHSIM_FX_PTX, S.tick, S.ptx, np * (uint32_t)sizeof *S.ptx, NULL, 0);
    if (n > S.f_fx_slots_max) S.f_fx_slots_max = n;
}
/* 0886B790(m, def, owner, cbs, u16 flags, byte bounds): the slots it filled are
 * the list m+0x6AFC (8 pointers, count m+0x6B1C). */
void sho_rec_sim_fx_spawn(int after, uint32_t m, uint32_t def, uint32_t owner, uint32_t cbs, uint32_t flags, uint32_t bounds){
    if (!S.on) return;
    if (!after) { S.sp_m = m; S.sp_def = def; S.sp_owner = owner; S.sp_cbs = cbs; S.sp_flags = flags & 0xFFFFu; S.sp_bounds = bounds & 0xFFu; return; }
    shsim_fx_spawn r; memset(&r, 0, sizeof r);
    r.tick = S.tick; r.step = ev_tag(); r.manager = S.sp_m; r.def = S.sp_def; r.owner = S.sp_owner; r.flags = S.sp_flags; r.bounds = S.sp_bounds;
    if (S.sp_cbs) copy(S.sp_cbs, r.cbs, sizeof r.cbs);
    if (S.sp_def) { const uint32_t key = w32(S.sp_def); if (key) copy(key, r.key, sizeof r.key); copy(S.sp_def, r.def_raw, SHSIM_FXDEF_RAW); }
    r.count = w32(S.sp_m + 0x6B1Cu);
    for (uint32_t i = 0; i < 8u && i < r.count; i++) r.slots[i] = w32(S.sp_m + 0x6AFCu + 4u * i);
    chunk(SHSIM_FX_SPAWN, S.tick, &r, sizeof r, NULL, 0);
    S.f_fx_spawns++;
}
/* 08869CB0(m, s): a slot freed (the type-3 fade path leaves it live: no row). */
static shsim_fx_end rel_row[8]; static uint32_t rel_depth;
void sho_rec_sim_fx_release(int after, uint32_t m, uint32_t s){
    (void)m;
    if (!S.on) return;
    if (!after) {
        if (rel_depth < 8u) {
            shsim_fx_end *r = &rel_row[rel_depth]; memset(r, 0, sizeof *r);
            r->slot = s; copy(s, r->raw, SHSIM_SLOT_RAW);
            r->done = w32(s) ? 1u : 0u;   /* live before: kept in `done` until after */
        }
        rel_depth++;
        return;
    }
    if (!rel_depth) return;
    rel_depth--;
    if (rel_depth >= 8u) return;
    shsim_fx_end *r = &rel_row[rel_depth];
    if (!r->done || w32(s)) return;   /* was not live, or still live (fade) */
    r->tick = S.tick; r->step = ev_tag();
    memcpy(&r->def, r->raw + 0x24, 4); memcpy(&r->owner, r->raw + 0x64, 4);   /* from the slot as it was */
    r->type = r->def ? u8at(r->def + 4u + 4u * r->raw[0x28]) : 0xFFu;
    r->done = r->raw[0x2C];
    r->reason = fx_in_tick ? SHSIM_END_TICK : SHSIM_END_OUTSIDE;
    chunk(SHSIM_FX_END, S.tick, r, sizeof *r, NULL, 0);
    S.f_fx_ends++;
}

/* ---- F4 events from the wrappers ------------------------------------------------------------ */
/* 088A5A28(g, C): the current state's timed events (state +0x68 count, +0x80
 * records of 0x28: name[20], +0x14 time, +0x18..+0x20 data, +0x24 flags); a
 * fired one sets its byte g+0x850+i (1 main clock, 2 sub clock). */
static uint8_t ae_before[4][64]; static int32_t ae_state[4]; static uint32_t ae_depth;
void sho_rec_sim_anim_events(int after, uint32_t g, uint32_t c){
    if (!S.on) return;
    if (!after) {
        if (ae_depth < 4u) { ae_state[ae_depth] = (int32_t)w32(g + 0x80Cu); copy(g + 0x850u, ae_before[ae_depth], 64); }
        ae_depth++;
        return;
    }
    if (!ae_depth) return;
    ae_depth--;
    if (ae_depth >= 4u) return;
    const int32_t st = ae_state[ae_depth];
    const uint32_t def = w32(g + 0x804u);
    if (!def || st < 0 || (uint32_t)st >= w32(def)) return;
    const uint32_t state = w32(def + 8u) + 0x98u * (uint32_t)st;
    uint32_t n = w32(state + 0x68u); const uint32_t recs = w32(state + 0x80u);
    if (n > 64u) n = 64u;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t now = u8at(g + 0x850u + i);
        if (ae_before[ae_depth][i] || !now) continue;
        const uint32_t rec = recs + 0x28u * i;
        char name[24]; str(rec, name, 21);
        const float f[4] = { f32(rec + 0x14u), f32(rec + 0x18u), f32(rec + 0x1Cu), f32(rec + 0x20u) };
        event(SHSIM_EV_ANIM, c, (uint32_t)st, i, now, w32(rec + 0x24u), f, name);
        S.f_anim_events++;
    }
}
/* 0883A20C(C, 0): FireGun; the magazine is item +0x64 of the equipped item. */
static uint32_t fire_item, fire_loaded;
void sho_rec_sim_fire(int after, uint32_t c){
    if (!S.on) return;
    const uint32_t inv = w32(G_INVENTORY), it = ok(inv, 0xA4) ? w32(inv + 0x54u) : 0u;
    if (!after) { fire_item = it; fire_loaded = it ? w32(it + 0x64u) : 0u; return; }
    char name[32]; name[0] = 0; if (fire_item) str(fire_item, name, sizeof name);
    event(SHSIM_EV_FIRE, c, fire_item, fire_loaded, it ? w32(it + 0x64u) : 0u, w32(c + C_TARGET), NULL, name);
    S.f_fires++;
}
/* 0887E264(zone, type, ...): one queued spawn; the characters new after it get its type string. */
static uint32_t sp_before[K_CHARS], sp_nbefore; static char sp_type[32];
void sho_rec_sim_spawn_object(int after, uint32_t type){
    if (!after) { sp_nbefore = chars_list(sp_before, K_CHARS); str(type, sp_type, sizeof sp_type); return; }
    if (!sp_type[0]) return;
    uint32_t now[K_CHARS]; const uint32_t n = chars_list(now, K_CHARS);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = 0;
        for (; k < sp_nbefore; k++) if (sp_before[k] == now[i]) break;
        if (k < sp_nbefore) continue;
        uint32_t slot = K_LABELS;
        for (uint32_t j = 0; j < K_LABELS; j++) if (labels[j].chr == now[i]) { slot = j; break; }
        if (slot == K_LABELS) slot = nlabels_next++ % K_LABELS;
        labels[slot].chr = now[i]; snprintf(labels[slot].label, sizeof labels[slot].label, "%s", sp_type);
    }
}

/* ---- ticks ------------------------------------------------------------------------------------ */
static void cov_text(void){
    char line[6][100]; unsigned li = 0; size_t o = 0;
    memset(line, 0, sizeof line);
    for (uint32_t i = 0; i < S.ntypes && li < 6u; i++) {
        const sim_type *t = &S.types[i];
        char item[64];
        snprintf(item, sizeof item, "%.18s C%u/%u S%u/%u", t->label, (unsigned)t->n_clip_seen, (unsigned)t->clips, (unsigned)t->n_state_seen, (unsigned)t->states);
        if (o && o + strlen(item) + 3 > 96) { li++; o = 0; if (li >= 6u) break; }
        o += (size_t)snprintf(line[li] + o, sizeof line[li] - o, "%s%s", o ? "  " : "", item);
    }
    for (unsigned k = 0; k < 6u; k++) { line[k][99] = 0; memcpy(sho_rec_cov_text[k], line[k], 100); }
}
static void tick(int end){
    if (!S.on) return;
    if (!end) {
        S.tick++; S.tick_steps = 0; S.tick_first_step = 0; S.fx_called = 0;
        S.now_us = bench_now_us();
        return;
    }
    S.now_us = bench_now_us();
    flush_pending(ev_tag());
    if (!S.tick_steps) {   /* no physics step in this tick (paused, loading): F4 once */
        S.step++;
        f4_sample(S.step);
    }
    shsim_tick t; memset(&t, 0, sizeof t);
    t.tick = S.tick; t.f1_tag = sho_rec_f1_tag();
    t.time_lo = (uint32_t)S.now_us; t.time_hi = (uint32_t)(S.now_us >> 32);
    t.first_step = S.tick_first_step; t.steps = S.tick_steps; t.chars = S.chars_now; t.enemies_alive = S.enemies_alive; t.fx_live = S.fx_live;
    t.f3_full = S.full != 0;
    chunk(SHSIM_TICK, S.tick, &t, sizeof t, NULL, 0);
    S.f_ticks++;
    if (++S.cov_tick >= 15u) { S.cov_tick = 0; cov_text(); }
}

/* ---- the executor's calls (bench/sho_bench_io.h) ------------------------------------------------ */
static void hooks(int on){
    sho_rec_phys_hook = on ? phys : NULL;
    sho_rec_dispatch_hook = on ? dispatch : NULL;
    sho_rec_kin_hook = on ? kin : NULL;
    sho_rec_query_hook = on ? query : NULL;
    sho_rec_fx_hook = on ? fx : NULL;
    sho_rec_tick_hook = on ? tick : NULL;
}
static int tables(void){
    if (S.shapes) return 1;
    S.shapes = rio_alloc(K_SHAPES * 4u); S.kin = rio_alloc(K_KIN * 4u);
    S.pend_kin = rio_alloc(K_PEND * (uint32_t)sizeof *S.pend_kin); S.pend_q = rio_alloc(K_PEND * (uint32_t)sizeof *S.pend_q);
    S.types = rio_alloc(K_TYPES * (uint32_t)sizeof *S.types); S.chars = rio_alloc(K_CHARS * (uint32_t)sizeof *S.chars);
    S.bodies = rio_alloc(2u * K_OBJ * (uint32_t)sizeof *S.bodies); S.mani = rio_alloc(2u * K_MANI * (uint32_t)sizeof *S.mani);
    S.crow = rio_alloc(K_CHARS * (uint32_t)sizeof *S.crow); S.slots = rio_alloc(K_SLOTS * (uint32_t)sizeof *S.slots);
    S.ptx = rio_alloc(K_PTX * (uint32_t)sizeof *S.ptx); S.raw = rio_alloc(0x2C80u);
    S.typebuf = rio_alloc((uint32_t)(sizeof(shsim_c4_type) + K_CLIPS * sizeof(shsim_c4_clip) + K_STATES * sizeof(shsim_c4_state) + SHSIM_PARAMS * sizeof(shsim_c4_param)));
    if (!S.shapes || !S.kin || !S.pend_kin || !S.pend_q || !S.types || !S.chars || !S.bodies || !S.mani || !S.crow || !S.slots || !S.ptx || !S.raw || !S.typebuf) {
        S.shapes = NULL; return 0;
    }
    return 1;
}
/* bytes the F2-F4 tables take from the block (rio_init's `need`) */
uint32_t sho_rec_sim_need(void){
    return K_SHAPES * 4u + K_KIN * 4u + K_PEND * (uint32_t)(sizeof(shsim_ph_kin) + sizeof(shsim_ph_query)) + K_TYPES * (uint32_t)sizeof(sim_type)
         + K_CHARS * (uint32_t)(sizeof(sim_char) + sizeof(shsim_c4_char)) + 2u * K_OBJ * (uint32_t)sizeof(shsim_ph_body) + 2u * K_MANI * (uint32_t)sizeof(shsim_ph_contact)
         + K_SLOTS * (uint32_t)sizeof(shsim_fx_slot) + K_PTX * (uint32_t)sizeof(shsim_fx_ptx) + 0x2C80u
         + (uint32_t)(sizeof(shsim_c4_type) + K_CLIPS * sizeof(shsim_c4_clip) + K_STATES * sizeof(shsim_c4_state) + SHSIM_PARAMS * sizeof(shsim_c4_param)) + 16u * 16u;
}
uint32_t sho_rec_f1_need(void);   /* sho_bench_rec.c */
int bench_rec_memory(void){ return rio_init(sho_rec_f1_need() + sho_rec_sim_need()) && tables(); }
int bench_sim_begin(const char *file, const char *zone){
    if (S.on) { char tmp[8]; bench_sim_end(tmp, sizeof tmp); }
    if (!bench_rec_memory()) return -2;
    char path[320];
    snprintf(path, sizeof path, "%s/rec", bench_out_dir()); sceIoMkdir(path, 0777);
    snprintf(path, sizeof path, "%s/rec/%s.shsim", bench_out_dir(), file);
    /* per-file state; types, coverage, characters and the running serials stay */
    S.nshapes = S.nkin = S.npend_kin = S.npend_q = 0;
    S.f_ticks = S.f_steps = S.f_full = S.f_bodies_max = S.f_contacts_max = S.f_dispatch = S.f_kin = S.f_queries = 0;
    S.f_fx_spawns = S.f_fx_ends = S.f_fx_slots_max = S.f_events = S.f_anim_events = S.f_fires = S.f_chars_max = S.f_raw = S.f_types = S.f_shapes = 0;
    S.f_bytes = 0; S.inv_item = 0xFFFFFFFFu; S.in_step = 0; S.last_full_us = 0;
    for (uint32_t i = 0; i < S.nchars; i++) S.chars[i].raw_us = 0;
    snprintf(S.name, sizeof S.name, "%s", file);
    S.file_serial++; S.session = ++sim_session_next;
    rio_open(RIO_SIM, path);
    shrec_header h; memset(&h, 0, sizeof h);
    h.magic = SHREC_MAGIC; h.version = SHSIM_VERSION; h.header_bytes = sizeof h; h.endian = 0x01020304u;
    snprintf(h.name, sizeof h.name, "%s", file);
    S.on = 1;
    if (!rio_write(RIO_SIM, &h, sizeof h, NULL, 0)) { S.on = 0; rio_close(RIO_SIM); return 0; }
    S.f_bytes = sizeof h;
    shsim_session s; memset(&s, 0, sizeof s);
    s.session = S.session; s.flags = 1; snprintf(s.build, sizeof s.build, "SHO_BENCH_REC sim"); snprintf(s.zone, sizeof s.zone, "%s", zone ? zone : "");
    chunk(SHSIM_SESSION, 0, &s, sizeof s, NULL, 0);
    hooks(1);
    return 1;
}
unsigned bench_sim_ticks(void){ return S.on ? S.f_ticks : 0u; }
void bench_sim_end(char *line, int n){
    if (line && n > 0) line[0] = 0;
    if (!S.on) return;
    hooks(0);
    flush_pending(ev_tag());
    char types[600]; size_t o = 0; types[0] = 0;
    for (uint32_t i = 0; i < S.ntypes && o + 64 < sizeof types; i++)
        o += (size_t)snprintf(types + o, sizeof types - o, "%s%s:%u/%u:%u/%u", i ? "," : "", S.types[i].label, (unsigned)S.types[i].n_clip_seen, (unsigned)S.types[i].clips,
                              (unsigned)S.types[i].n_state_seen, (unsigned)S.types[i].states);
    char weapons[400]; o = 0; weapons[0] = 0;
    for (uint32_t i = 0; i < S.nweapons && o + 40 < sizeof weapons; i++) o += (size_t)snprintf(weapons + o, sizeof weapons - o, "%s%s", i ? "," : "", S.weapons[i]);
    char text[1400];
    int t = snprintf(text, sizeof text,
        "file=%s.shsim ticks=%u steps=%u full_steps=%u bodies_max=%u contacts_max=%u dispatch=%u kin=%u queries=%u shapes=%u "
        "fx_spawns=%u fx_ends=%u fx_slots_max=%u chars_max=%u events=%u anim_events=%u fires=%u raw=%u type_rows=%u types=%s weapons=%s",
        S.name, (unsigned)S.f_ticks, (unsigned)S.f_steps, (unsigned)S.f_full, (unsigned)S.f_bodies_max, (unsigned)S.f_contacts_max, (unsigned)S.f_dispatch,
        (unsigned)S.f_kin, (unsigned)S.f_queries, (unsigned)S.f_shapes, (unsigned)S.f_fx_spawns, (unsigned)S.f_fx_ends, (unsigned)S.f_fx_slots_max,
        (unsigned)S.f_chars_max, (unsigned)S.f_events, (unsigned)S.f_anim_events, (unsigned)S.f_fires, (unsigned)S.f_raw, (unsigned)S.f_types,
        types[0] ? types : "-", weapons[0] ? weapons : "-");
    if (t < 0) t = 0;
    if ((size_t)t >= sizeof text) t = (int)sizeof text - 1;
    const shsim_end e = { S.f_ticks, S.f_steps, S.f_full, (uint32_t)t };
    chunk(SHSIM_END, 0, &e, sizeof e, text, (uint32_t)t);
    rio_close(RIO_SIM);
    S.on = 0;
    if (line && n > 0) snprintf(line, (size_t)n, "%s bytes=%llu failed=%d", text, (unsigned long long)S.f_bytes, rio_failed(RIO_SIM));
}
void bench_rec_stat(char *line, int n){
    rio_stats s; rio_stats_read(&s);
    bench_heap h; bench_heap_read(&h);
    snprintf(line, (size_t)n, "memblock=%u used=%u ring=%u ring_high=%u f1_queued=%llu f1_written=%llu sim_queued=%llu sim_written=%llu "
             "files_f1=%u files_sim=%u drops=%u waits=%u wait_ms=%u write_errors=%u heap_used=%ld free_user=%ld",
             (unsigned)s.block_bytes, (unsigned)s.used_bytes, (unsigned)s.ring_bytes, (unsigned)s.ring_high,
             (unsigned long long)s.queued[RIO_F1], (unsigned long long)s.written[RIO_F1], (unsigned long long)s.queued[RIO_SIM], (unsigned long long)s.written[RIO_SIM],
             (unsigned)s.files_opened[RIO_F1], (unsigned)s.files_opened[RIO_SIM], (unsigned)s.drops, (unsigned)s.waits, (unsigned)s.wait_ms, (unsigned)s.write_errors,
             h.used, h.free_user);
}
void bench_rec_coverage_clear(void){ memset(sho_rec_cov_text, 0, sizeof sho_rec_cov_text); }
/* f1d2: the spawn type of a character without the recorder's tables (bench_char_label) */
int bench_char_label(uint32_t who, char *out, int n){
    if (out && n > 0) out[0] = 0;
    const uint32_t c = who ? who + 0x30u : w32(0x08D8BF54u);
    const char *l = c ? label_of(c) : NULL;
    if (!l || !out || n <= 0) return -1;
    snprintf(out, (size_t)n, "%s", l);
    return 0;
}
/* anim1: the coverage of one character's type for the anim step's log (BENCH
 * ANIM COVER): the same seen bits the C4 rows set, the names from the
 * character's own tables. `who` 0 = the player (*08D8BF54), else enemy E (C = E+0x30). */
int bench_anim_cover(uint32_t who, unsigned *cs, unsigned *ct, unsigned *ss, unsigned *st, char *line, int n){
    *cs = *ct = *ss = *st = 0;
    if (line && n > 0) line[0] = 0;
    if (!S.types) return -1;   /* the tables are made with the memory block; the seen bits stay between files */
    const uint32_t c = who ? who + 0x30u : w32(0x08D8BF54u);
    if (!ok(c, 0xEA8) || !ok(w32(c + C_GRAPH + 0x804u), 12)) return -1;
    const uint32_t id = type_of(c);
    sim_type *t = &S.types[id];
    if (S.on && t->file != S.file_serial) type_write(id, c);
    uint32_t clips = w32(c + C_NANIMS), states = w32(w32(c + C_GRAPH + 0x804u));
    if (clips > K_CLIPS) clips = K_CLIPS;
    if (states > K_STATES) states = K_STATES;
    *cs = t->n_clip_seen; *ct = clips; *ss = t->n_state_seen; *st = states;
    if (!line || n <= 0) return 0;
    int o = snprintf(line, (size_t)n, "type=%s miss_clips=", t->label);
    const uint32_t table = w32(c + C_ANIMS), def = w32(c + C_GRAPH + 0x804u), sb = w32(def + 8u);
    for (uint32_t i = 0, k = 0; i < clips && o > 0 && o < n - 40; i++) if (!(t->seen_clip[i >> 5] >> (i & 31) & 1u)) {
        char nm[33]; str(table + 0x60u * i, nm, sizeof nm);
        o += snprintf(line + o, (size_t)(n - o), "%s%s", k++ ? "," : "", nm);
    }
    if (o > 0 && o < n - 16) o += snprintf(line + o, (size_t)(n - o), " miss_states=");
    for (uint32_t i = 0, k = 0; i < states && o > 0 && o < n - 40; i++) if (!(t->seen_state[i >> 5] >> (i & 31) & 1u)) {
        char nm[33]; str(sb + 0x98u * i + 4u, nm, sizeof nm);
        o += snprintf(line + o, (size_t)(n - o), "%s%s", k++ ? "," : "", nm);
    }
    return 0;
}

/* ---- guest-ABI wrappers (Vita; build.py renames the generated functions) ------------------------ */
#ifndef SHO_REC_HOST_TEST
#include <psprecomp/cpu.h>
void native_reference_0886B790(void), native_reference_08869CB0(void), native_reference_088A5A28(void);
void native_reference_0883A20C(void), native_reference_0887E264(void);
void psp_func_0886B790(void){
    const uint32_t a0 = psp_cpu.r[4], a1 = psp_cpu.r[5], a2 = psp_cpu.r[6], a3 = psp_cpu.r[7], t0 = psp_cpu.r[8], t1 = psp_cpu.r[9];
    sho_rec_sim_fx_spawn(0, a0, a1, a2, a3, t0, t1);
    native_reference_0886B790();
    sho_rec_sim_fx_spawn(1, a0, 0, 0, 0, 0, 0);
}
void psp_func_08869CB0(void){
    const uint32_t a0 = psp_cpu.r[4], a1 = psp_cpu.r[5];
    sho_rec_sim_fx_release(0, a0, a1);
    native_reference_08869CB0();
    sho_rec_sim_fx_release(1, a0, a1);
}
void psp_func_088A5A28(void){
    const uint32_t a0 = psp_cpu.r[4], a1 = psp_cpu.r[5];
    sho_rec_sim_anim_events(0, a0, a1);
    native_reference_088A5A28();
    sho_rec_sim_anim_events(1, a0, a1);
}
void psp_func_0883A20C(void){
    const uint32_t a0 = psp_cpu.r[4];
    sho_rec_sim_fire(0, a0);
    native_reference_0883A20C();
    sho_rec_sim_fire(1, a0);
}
void psp_func_0887E264(void){
    const uint32_t a1 = psp_cpu.r[5];
    sho_rec_sim_spawn_object(0, a1);
    native_reference_0887E264();
    sho_rec_sim_spawn_object(1, a1);
}
/* anim1: 088276E0 (f12 dt, a0 C, a1 force) is a character's graph update:
 * time, timed events (088A5A28), transitions (088A56FC) and the clip each new
 * state plays (08820928). While the anim step plays one clip on C
 * (bench_anim_play_clip, sho_bench_io.c) the update is skipped for that C
 * only, so nothing replaces the clip; the clip itself still advances
 * (08804700 is a separate call). */
extern uint32_t sho_bench_anim_hold;
void native_reference_088276E0(void);
void psp_func_088276E0(void){
    if (sho_bench_anim_hold && psp_cpu.r[4] == sho_bench_anim_hold) return;
    native_reference_088276E0();
}
#endif
