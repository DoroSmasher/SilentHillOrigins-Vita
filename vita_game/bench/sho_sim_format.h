/* Bench stand, F2/F3/F4 data recorder: the simulation file (run/rec/S<stamp>_<zone>_<part>.shsim).
 *
 * Same container as the F1 file (bench/sho_rec_format.h: 64-byte header 'SHRC',
 * then chunks {kind, bytes, tag} + payload, little-endian, rows multiples of 4),
 * header version 2. Layout and the evidence for every guest offset:
 * bench/SHO_REC_FORMAT.md "Simulation file". Reader: bench/shrec.py.
 *
 * Tags: chunks of one physics substep carry the substep serial (`step`, from 1,
 * never repeats in a run); per-tick chunks (TICK, FX_*) carry the tick serial
 * (`tick`). TICK.f1_tag is the F1 recorder's frame tag captured in that tick
 * (0 none): it pairs a .shsim tick with a .shrec FRAME. */
#ifndef SHO_SIM_FORMAT_H
#define SHO_SIM_FORMAT_H
#include <stdint.h>

#define SHSIM_VERSION 2u
enum {
    SHSIM_SESSION = 1,     /* shsim_session */
    SHSIM_TICK = 39,       /* shsim_tick, tag = tick */
    SHSIM_PH_STEP = 40,    /* shsim_ph_step, tag = step */
    SHSIM_PH_BODY = 41,    /* shsim_ph_body[] */
    SHSIM_PH_KIN = 42,     /* shsim_ph_kin[] */
    SHSIM_PH_CONTACT = 43, /* shsim_ph_contact[]: solver manifolds after the step */
    SHSIM_PH_JOINT = 44,   /* reserved: the game's worlds have no joint capacity (never written) */
    SHSIM_PH_QUERY = 45,   /* shsim_ph_query[] */
    SHSIM_PH_SHAPE = 46,   /* shsim_ph_shape[]: a shape first met in this file */
    SHSIM_PH_DISPATCH = 47,/* shsim_ph_dispatch[]: the 44-byte records each contact handler received */
    SHSIM_FX_SPAWN = 50,   /* shsim_fx_spawn[] */
    SHSIM_FX_SLOT = 51,    /* shsim_fx_slot[], tag = tick */
    SHSIM_FX_PTX = 52,     /* shsim_fx_ptx[], tag = tick */
    SHSIM_FX_END = 53,     /* shsim_fx_end[] */
    SHSIM_FX_TICK = 54,    /* shsim_fx_tick, tag = tick */
    SHSIM_C4_PAD = 60,     /* shsim_c4_pad, tag = step */
    SHSIM_C4_CHAR = 61,    /* shsim_c4_char[] */
    SHSIM_C4_EVENT = 62,   /* shsim_c4_event[] */
    SHSIM_C4_INV = 63,     /* shsim_c4_inv */
    SHSIM_C4_TYPE = 64,    /* shsim_c4_type + clips + states + params (counts in the head) */
    SHSIM_C4_RAW = 65,     /* shsim_c4_raw + the object's bytes, once a second per character */
    SHSIM_END = 15         /* shsim_end + inventory text */
};

typedef struct { uint32_t session, flags, reserved[2]; char build[32]; char zone[48]; } shsim_session;   /* flags: 1 = F3 full rate rule 2026-11-11 */

typedef struct {
    uint32_t tick, f1_tag, time_lo, time_hi;   /* time: sceKernelGetProcessTimeWide at the tick's end */
    uint32_t first_step, steps;                /* substeps (physics steps) of this tick */
    uint32_t chars, enemies_alive, fx_live, f3_full;
    uint32_t reserved[2];
} shsim_tick;

/* ---- F3 physics ---------------------------------------------------------------- */
enum { SHSIM_F3_ENEMIES = 1, SHSIM_F3_DYNAMIC = 2, SHSIM_F3_SECOND = 4 };   /* why this step is recorded in full */
typedef struct {
    uint32_t step, tick, sub, recorded;        /* recorded: 1 bodies before, 2 bodies after, 4 contacts */
    float dt;
    uint32_t sim, world[2], solver[2];
    uint32_t objects[2], active[2];            /* popcount of the world's allocated set (W+88), W+76 */
    uint32_t awake, pairs, contacts, constraints, islands, links;   /* primary solver after the step: s+120 +132 +144 +184 +200 +996 */
    uint32_t reason, dynamic_awake, kinematic, kin_calls, queries, dispatch;
    uint32_t reserved[2];
} shsim_ph_step;
#define SHSIM_OBJ_RAW 52u
#define SHSIM_P_RAW 44u
typedef struct {
    uint32_t phase, world, index, object;      /* phase 0 before the step, 1 after */
    uint32_t bits;                             /* 1 allocated (W+88), 2 awake (+92), 4 active (+96), 8 simulated (+100), 16 broadphase (+104) */
    uint32_t flags, parts, shape, pref, matrix; /* obj+8, u16 obj+12, part 0 {shape, P, matrix} */
    uint32_t body, user, group, kinematic;     /* P+4, obj+40, u16 broadphase group, 1 = posed by 0899F340 in this file */
    uint8_t obj_raw[SHSIM_OBJ_RAW];
    uint8_t p_raw[SHSIM_P_RAW];
    float m[16];                               /* SR+0 pose: rotation rows 0/16/32, translation +48 */
    float v[8];                                /* SR+8: linear 0..2, angular 4..6 */
    float q[4];                                /* SR+16 */
    uint32_t bflags;                           /* SR+24 */
    float mass[12];                            /* SR+32 record (mass word at +12) */
} shsim_ph_body;
#define SHSIM_SHAPE_RAW 128u
typedef struct { uint32_t shape, table, type, reserved; uint8_t raw[SHSIM_SHAPE_RAW]; } shsim_ph_shape;
enum { SHSIM_KIN_POSE = 1, SHSIM_KIN_BOUNDS = 2, SHSIM_KIN_SUBMIT = 3 };
typedef struct {
    uint32_t step, kind, inst, part;           /* POSE 0899F340(inst, part); BOUNDS 0899EFA4(W, inst, box); SUBMIT 0899790C / 08997C40(inst) */
    uint32_t a, b, in_step, reserved;          /* POSE: P, matrix address; BOUNDS: W, box address */
    float m[16];                               /* POSE: the part matrix; BOUNDS: box max xyz,pad min xyz,pad */
} shsim_ph_kin;
#define SHSIM_MANIFOLD_RAW 224u
typedef struct { uint32_t world, index; uint8_t raw[SHSIM_MANIFOLD_RAW]; } shsim_ph_contact;
#define SHSIM_DISPATCH_RAW 44u
typedef struct { uint32_t object, handler, side, index; uint8_t raw[SHSIM_DISPATCH_RAW]; } shsim_ph_dispatch;   /* side 0 = array A (sim+48), 1 = array B (sim+752) */
typedef struct {
    uint32_t step, mesh, record, hit;          /* 0892DA48(mesh, from, to, record): v0 */
    float from[3], to[3];
    uint8_t out[40];                           /* the hit record (0 when none) */
} shsim_ph_query;

/* ---- F2 effects -------------------------------------------------------------------- */
typedef struct {
    uint32_t tick, manager, live, called;      /* +0x6490; 0886A1AC calls in this tick (the effect tick runs on one) */
    uint32_t rng[4];                           /* ptx_native's global generator */
    float dt;                                  /* world 08D8BF40 +8 x +0x24 (as 0886A1AC passes it) */
    uint32_t reserved[3];                      /* [0] u8 089F7A90 (game running) */
} shsim_fx_tick;
#define SHSIM_FXDEF_RAW 48u
typedef struct {
    uint32_t tick, step, manager, def, owner, flags, bounds, count;   /* 0886B790(m, def, owner, cbs, flags, bounds) */
    uint32_t cbs[8];
    uint32_t key[4];                           /* *(def+0): the 16-byte resource key */
    uint32_t slots[8];                         /* the slots it filled (m+0x6AFC, count m+0x6B1C) */
    uint8_t def_raw[SHSIM_FXDEF_RAW];
} shsim_fx_spawn;
#define SHSIM_SLOT_RAW 0x6Cu
typedef struct {
    uint32_t index, slot, def, stage, type, bone, done, held, flags, owner;
    uint32_t has_clip; float clip_time;
    uint32_t clone, frame;
    float ltm[16];                             /* the clone's root frame +0x50 */
    uint8_t raw[SHSIM_SLOT_RAW];
} shsim_fx_slot;
typedef struct { uint32_t slot_index, slot, set, item; float start_time, item_time; uint32_t live, emitting; } shsim_fx_ptx;
enum { SHSIM_END_TICK = 1, SHSIM_END_OUTSIDE = 2 };
typedef struct { uint32_t tick, step, slot, def, owner, type, done, reason; uint8_t raw[SHSIM_SLOT_RAW]; } shsim_fx_end;

/* ---- F4 characters -------------------------------------------------------------------- */
typedef struct { uint32_t step, pad, buttons, lx, ly, buttons_game, mask, polls; } shsim_c4_pad;
#define SHSIM_PARAMS 64u
typedef struct {
    uint32_t chr, enemy, vtable, tag, type;    /* C, E (C-0x30, tag 2) or 0, C+0x3C, *(C+0x40), C4_TYPE id */
    uint32_t life; float hp; uint32_t alert, hit_kind, physics;   /* C+0xEA4, C+0xB6C, E+0x2764, E+0x2C40, C+0xB90 */
    float m[16];                               /* frame (C+0x38) +0x10: right, up, at, pos */
    uint32_t clip; float clip_time, clip_length;   /* *(C+0x168) +0 / +4, clip +0xC */
    int32_t main_index, main_target; float blend_length, blend_left, speed; uint32_t playing; float time_scale;   /* C+0x170 .. */
    int32_t sub_index, sub_target; float sub_blend_length, sub_blend_left, sub_speed; uint32_t sub_playing, sub_active;
    int32_t state; float state_time, graph_dt, graph_blend, clock_main, clock_sub;   /* graph C+0x2B8: +0x80C .. */
    uint32_t param_types[4];                   /* 2 bits per slot (0 empty, 1 bool, 2 int, 3 float) */
    uint32_t params[SHSIM_PARAMS];             /* slot +4 values */
    uint32_t target, reserved[3];              /* C+0x1478 (the player's target) */
} shsim_c4_char;
enum { SHSIM_EV_ANIM = 1, SHSIM_EV_FIRE = 2, SHSIM_EV_HP = 3, SHSIM_EV_SPAWN = 4, SHSIM_EV_GONE = 5, SHSIM_EV_STATE = 6, SHSIM_EV_LIFE = 7 };
typedef struct {
    uint32_t step, kind, chr, a, b, c, d;
    float f[4];
    char name[24];
} shsim_c4_event;
typedef struct {
    uint32_t step, item, category, count, capacity, loaded, reserve, reserved;
    char name[32];
} shsim_c4_inv;
typedef struct {
    uint32_t type, vtable, def, tag, clips, states, params, table;
    char label[32];
} shsim_c4_type;                               /* + clips x shsim_c4_clip + states x shsim_c4_state + params x shsim_c4_param */
typedef struct { char name[32]; uint32_t hash, clip, sub; } shsim_c4_clip;
typedef struct { char name[32]; uint32_t flags, mode; float speed; uint32_t events; } shsim_c4_state;
typedef struct { uint32_t type; char name[20]; uint32_t hash; } shsim_c4_param;
typedef struct { uint32_t chr, base, bytes, tag; } shsim_c4_raw;   /* + bytes */

typedef struct { uint32_t ticks, steps, full_steps, text_bytes; } shsim_end;

_Static_assert(sizeof(shsim_session) == 96, "session");
_Static_assert(sizeof(shsim_tick) == 48, "tick");
_Static_assert(sizeof(shsim_ph_step) == 112, "step");
_Static_assert(sizeof(shsim_ph_body) == 316, "body");
_Static_assert(sizeof(shsim_ph_shape) == 144, "shape");
_Static_assert(sizeof(shsim_ph_kin) == 96, "kin");
_Static_assert(sizeof(shsim_ph_contact) == 232, "contact");
_Static_assert(sizeof(shsim_ph_dispatch) == 60, "dispatch");
_Static_assert(sizeof(shsim_ph_query) == 80, "query");
_Static_assert(sizeof(shsim_fx_tick) == 48, "fx tick");
_Static_assert(sizeof(shsim_fx_spawn) == 160, "spawn");
_Static_assert(sizeof(shsim_fx_slot) == 228, "slot");
_Static_assert(sizeof(shsim_fx_ptx) == 32, "ptx");
_Static_assert(sizeof(shsim_fx_end) == 140, "end");
_Static_assert(sizeof(shsim_c4_pad) == 32, "pad");
_Static_assert(sizeof(shsim_c4_char) == 484, "char");
_Static_assert(sizeof(shsim_c4_event) == 68, "event");
_Static_assert(sizeof(shsim_c4_inv) == 64, "inv");
_Static_assert(sizeof(shsim_c4_type) == 64, "type");
_Static_assert(sizeof(shsim_c4_clip) == 44 && sizeof(shsim_c4_state) == 48 && sizeof(shsim_c4_param) == 28, "type rows");
#endif
