/* pn_dispatch: the per-substep game side of the physics step as plain C (mc round 2, 2026-11-20).
 *
 * 1. The contact handlers that 0889DAA8 (g2_pipeline.c) calls for every contact-group node.
 *    The node's handler object h has its interface table at h+4: slot (+16 this-adjust, +20 fn)
 *    gets the world contacts (array A, the level and part-less shapes), slot (+24, +28) the
 *    body contacts (array B). Every class the game installs (all handler tables of us_boot.elf
 *    that hold these functions; the 172 F3/F4 recordings show no other):
 *      table     class (character vtable)     A (world)              B (bodies)
 *      08CFAB68  character base 08CFA860      08824F28               08821AA4
 *      08D011A8  character 08D00DD8           08824F28               08821AA4
 *      08CFBDE0  Travis 08CFBA00              0882EAAC (Travis)      0882E9AC (-> 08821AA4)
 *      08CFA2B8 / 08CFAE80 / 08CFB520 / 08CFC170  monsters (char at +0x30 of the monster)
 *                                             0882A6DC (+0x30 -> 08824F28)  0882A6C0 (+0x30 -> 08821AA4)
 *    What they do (REA 0x8824f28, 0x8821aa4, 0x882eaac, 0x882e9c8):
 *    - world contacts (pn_ch_world_contacts): every contact record whose normal points down
 *      (y < -0.6) is ground: the fall timer is reset, the character is on the ground and the
 *      ground height kept; a slope (y > -0.95) is flagged; the "ground" entry of the
 *      character's flag registry (+0x2B8, name at +0xCE4) is set. Other records are walls;
 *      with wall tracking on (+0x139B) the near-vertical ones (|y| < 0.1) are merged into the
 *      character's list of up to 4 wall normals (+0x13A0, heights +0x13E0). Then the frame's
 *      position is reset from the character's kept positions (+0xBD0 or +0xBE0), the height
 *      snapped to the ground (kept height or a downward probe of the level mesh 0892DA48),
 *      the character's own post-contact update runs (vtable +0x35C, see the boundary below)
 *      and the frame is marked dirty (08991D14, 08976C2C).
 *    - body contacts (pn_ch_body_contacts): whether the character is pushed by the first body
 *      it touches (+0xC41): only when pushing is on (+0xD54), the character is not itself
 *      a pusher (+0xC0C), and the other is not a character that is (handler type 2 at
 *      record +28, its character's vtable +0x124 = +0xC0C).
 *    - Travis (0882EAAC) adds: his position and at-vector copied into +0x84/+0x90 (vtable
 *      +0x74, 08832A1C), the player-position message, and the hand matrix (bone 0x1B of his
 *      hierarchy times his frame, orthonormalised) sent to two listeners (0882E9C8).
 *    The character class methods they reach are resolved here to C (vtable +0x14C "contacts
 *    ignored": Travis / 08D00DD8 read +0xC42, monsters (this = the monster) their own +0x7C
 *    (+0x2AA0) or +0xC72; +0x124 all classes +0xC0C; +0x74 Travis only).
 *
 * 2. The physics object's two update methods (vtable 08CF8FD8, the only class of every
 *    physics object in the recordings and in the ELF): +32 08997C5C -> 08997954 the part
 *    matrix = body matrix moved back by the part's offset; +28 08997C40 -> 0899790C the part's
 *    bounds (shape vtable +16: axial 089997E4, box 08997D60, sphere 0899A2F0, mesh 0899AEC0)
 *    into the broadphase (0899EFA4).
 *
 * The boundary calls that stay guest (one call each, outside the physics):
 *  - the character's post-contact update, vtable +0x35C: Travis 08832878, every other class
 *    088276E0 -- the character state machine (state changes, animation, AI messages), the
 *    characters subsystem (F4), not physics. charsm_mc block 1 (vita_game/charsm_mc, weak here):
 *    the plain updates of the plain classes are taken (charsm_mc_defer) and run with this
 *    handler's tail as one batch on CPU0-CPU2 at the end of the contact loop; the batch runs
 *    before any guest call of this file (pn_guest_call, pn_send) so the game's order holds;
 *  - the message bus 0890D978: listeners registered at run time by other subsystems (camera,
 *    HUD, sound, weapons) on the events at 08D8AF28 (player position), 08D8B278 and the
 *    character's +0x1404 (hand matrix).
 * Guest memory is used only as memory: the two messages and the hand matrix live in a guest
 * stack scratch because the listeners read them through guest pointers, and the ground probe's
 * segment and hit record because 0892DA48's C port (g2_seg_query) takes guest addresses. */
#include "phys_common.h"
#include "g1_api.h"
#include "g2_api.h"
#include "pn_dispatch.h"
#include <math.h>
#include <stdio.h>
uint32_t g1_mesh_bounds(uint32_t shape, uint32_t m, uint32_t box);   /* g1_mesh.c 0899AEC0 */

/* ---- game globals (us_boot.elf) ------------------------------------------------------------ */
#define G_EVENT_NONE      0x08D8ACC0u   /* the "no event" sentinel */
#define G_EVENT_PLAYERPOS 0x08D8AF28u   /* Travis's position message */
#define G_EVENT_HAND      0x08D8B278u   /* Travis's hand matrix message (second listener set) */
#define G_SCENE           0x089EF088u   /* -> { .., +12 level }, level +0x78 its collision mesh */
#define G_RW_GLOBALS      0x08CF8634u   /* RenderWare globals: +0xBC the dirty-frame list head */
#define G_CTYPE           0x089E5CA1u   /* the C library's ctype table (bit 1 upper case) */
#define FN_MSG_BUS        0x0890D978u

/* ---- character fields (REA) ------------------------------------------------------------------- */
#define CH_FRAME          0x38u   /* RwFrame *: modelling matrix at +0x10 (at +0x30, pos +0x40) */
#define CH_VT             0x3Cu
#define CH_REGISTRY       0x2B8u  /* 64 named flags, 32 bytes: { set, -, name[20], hash } */
#define CH_PUSHED         0xC41u
#define CH_IGNORE_A       0xC42u  /* Travis / 08D00DD8: contacts ignored */
#define CH_SNAP_GROUND    0xC43u
#define CH_PUSHER         0xC0Cu
#define CH_POS_KEPT       0xBD0u
#define CH_POS_FREE       0xBE0u
#define CH_GROUND_REF     0xCE4u  /* { name, cached registry entry } */
#define CH_PUSHABLE       0xD54u
#define CH_FALL_TIME      0xD80u
#define CH_ON_GROUND      0xDB0u
#define CH_ON_SLOPE       0xDB1u
#define CH_GROUND_B2      0xDB2u
#define CH_GROUND_B3      0xDB3u
#define CH_GROUND_Y       0xE04u
#define CH_TRACK_WALLS    0x139Bu
#define CH_ON_WALL        0x139Cu
#define CH_WALL_N         0x13A0u /* 4 x 16 bytes */
#define CH_WALL_Y         0x13E0u /* 4 floats */
#define CH_WALL_COUNT     0x13F0u
#define TR_POS_COPY       0x84u   /* Travis: frame pos copy, +0x90 at-vector copy, +0xB5 = 0x83 */
#define TR_HIER           0xE0u
#define TR_HAND_EVENT     0x1404u
#define TR_HAND_BONE      0x140Cu
#define MON_IGNORE        0xC72u  /* monster (this of its +0x14C) */
#define MON_IGNORE2       0x2AA0u

static unsigned pn_unknown_logged;
static void pn_unknown(const char *what, uint32_t fn)
{
    if (pn_unknown_logged++ < 8u) fprintf(stderr, "PN unknown %s %08X (guest boundary call)\n", what, (unsigned)fn);
}
static inline int32_t pn_adj(uint32_t a) { return (int32_t)(int16_t)phys_r16(a); }
static inline void pn_v3_read(uint32_t a, float v[3]) { v[0] = phys_rf(a); v[1] = phys_rf(a + 4u); v[2] = phys_rf(a + 8u); }
static inline void pn_v3_write(uint32_t a, const float v[3]) { phys_wf(a, v[0]); phys_wf(a + 4u, v[1]); phys_wf(a + 8u, v[2]); }
static inline void pn_copy3(uint32_t dst, uint32_t src) { for (uint32_t k = 0; k < 12u; k += 4u) phys_w32(dst + k, phys_r32(src + k)); }

/* ---- RenderWare helpers ------------------------------------------------------------------------ */
/* 08991D14: the matrix changed (identity and orthonormal bits cleared) */
static void pn_matrix_changed(uint32_t m) { phys_w32(m + 12u, phys_r32(m + 12u) & 0xFFFDFFFCu); }
/* 08976C2C: the frame's hierarchy root joins RenderWare's dirty-frame list (once), both dirty */
void pn_frame_dirty(uint32_t frame)
{
    const uint32_t root = phys_r32(frame + 0xA0u);
    const uint8_t fl = phys_r8(root + 3u);
    if (!(fl & 3u)) {
        const uint32_t head = phys_r32(G_RW_GLOBALS) + 0xBCu, first = phys_r32(head);
        phys_w32(root + 8u, first);          /* link { next, prev } at root+8 */
        phys_w32(root + 12u, head);
        phys_w32(first + 4u, root + 8u);
        phys_w32(head, root + 8u);
    }
    phys_w8(root + 3u, (uint8_t)(fl | 3u));
    phys_w8(frame + 3u, (uint8_t)(phys_r8(frame + 3u) | 0x0Cu));
}
/* 08991D30 RwMatrixMultiply: dst = a x b (rows right, up, at, pos; flags a & b, w words 0, 0, 0, 1) */
void pn_matrix_multiply(uint32_t dst, uint32_t a, uint32_t b)
{
    float A[4][3], B[4][3], D[4][3];
    for (uint32_t r = 0; r < 4u; r++) for (uint32_t c = 0; c < 3u; c++) { A[r][c] = phys_rf(a + 16u * r + 4u * c); B[r][c] = phys_rf(b + 16u * r + 4u * c); }
    const uint32_t flags = phys_r32(a + 12u) & phys_r32(b + 12u);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++) D[r][c] = A[r][0] * B[0][c] + A[r][1] * B[1][c] + A[r][2] * B[2][c] + (r == 3 ? B[3][c] : 0.0f);
    for (uint32_t r = 0; r < 4u; r++) for (uint32_t c = 0; c < 3u; c++) phys_wf(dst + 16u * r + 4u * c, D[r][c]);
    phys_w32(dst + 12u, flags); phys_w32(dst + 28u, 0); phys_w32(dst + 44u, 0); phys_w32(dst + 60u, 0x3F800000u);
}

/* ---- the character's named flag registry (088A5454 and its helpers) --------------------------- */
static int pn_upper(int c) { return phys_r8(G_CTYPE + (uint32_t)c) & 1u; }
/* 088FDE68: compare at most n characters, case-insensitive by the game's ctype table */
static int pn_strnicmp(uint32_t a, uint32_t b, int n)
{
    if (!n) return 0;
    for (;; a++, b++, n--) {
        const int ca = (int8_t)phys_r8(a), cb = (int8_t)phys_r8(b);
        const int la = pn_upper(ca) ? ca + 32 : ca, lb = pn_upper(cb) ? cb + 32 : cb;
        if (la != lb || n == 1 || !ca || !cb) break;
    }
    const int ua = phys_r8(a), ub = phys_r8(b);
    return (pn_upper(ua) ? ua + 32 : ua) - (pn_upper(ub) ? ub + 32 : ub);
}
/* 0889BD24: the registry's name hash */
static uint32_t pn_name_hash(uint32_t s, int n)
{
    uint32_t h = 0;
    for (uint8_t c = phys_r8(s); c && n; n--, c = phys_r8(++s)) h = (h * 7u) ^ (uint32_t)(int32_t)(int8_t)(c & 0xDFu) ^ (h >> 29);
    return h;
}
/* 088A5454: entry `ref` (name ref+0, cached entry ref+4) of registry `list` set to v; the entry is
 * looked up by name (088A5314) and made when missing (088A53A4: name copied with zero padding,
 * 088FDFB8, and hashed) */
static void pn_registry_set(uint32_t list, uint32_t ref, uint8_t v)
{
    uint32_t e = phys_r32(ref + 4u);
    if (!e) {
        const uint32_t name = phys_r32(ref);
        for (uint32_t k = 0; k < 64u && !e; k++) if (!pn_strnicmp(list + 32u * k + 8u, name, 20)) e = list + 32u * k;
        for (uint32_t k = 0; k < 64u && !e; k++) {
            const uint32_t slot = list + 32u * k;
            if (phys_r32(slot)) continue;
            uint32_t i = 0;
            for (uint8_t c = 1; i < 20u && c; i++) { c = phys_r8(name + i); phys_w8(slot + 8u + i, c); }
            for (; i < 20u; i++) phys_w8(slot + 8u + i, 0);
            phys_w32(slot, 1u);
            phys_w32(slot + 28u, pn_name_hash(slot + 8u, 20));
            e = slot;
        }
        phys_w32(ref + 4u, e);
    }
    phys_w32(e + 4u, v);
}

/* ---- the character class methods the handlers reach --------------------------------------------- */
/* charsm_mc block 1 (vita_game/charsm_mc; weak: a build or host test without it keeps the old path) */
int charsm_mc_defer(uint32_t handler, uint32_t C, float dt) __attribute__((weak));
void charsm_mc_old_done(uint32_t C) __attribute__((weak));
void charsm_mc_barrier(void) __attribute__((weak));
static uint32_t pn_cur_handler;   /* the contact-group handler whose world contacts run (pn_contact_handler) */
void pn_ch_contacts_tail(uint32_t frame);
void pn_ch_after_contacts_old(uint32_t C, uint32_t frame, float dt);
static void pn_guest_call(uint32_t fn, uint32_t ret) { if (charsm_mc_barrier) charsm_mc_barrier(); phys_call(fn, ret); }
/* vtable +0x14C: the character ignores its contacts this step */
static int pn_ch_ignores_contacts(uint32_t C)
{
    const uint32_t vt = phys_r32(C + CH_VT), fn = phys_r32(vt + 0x14Cu), self = C + (uint32_t)pn_adj(vt + 0x148u);
    switch (fn) {
    case 0x0882D800u: case 0x0888B4D8u: return phys_r8(self + CH_IGNORE_A) != 0;
    case 0x0881FA98u: case 0x08829C84u: case 0x0882D1A4u: case 0x0883C200u: {   /* monsters: self = the monster */
        const uint32_t mvt = phys_r32(self + 0x2Cu), f2 = phys_r32(mvt + 0x7Cu), s2 = self + (uint32_t)pn_adj(mvt + 0x78u);
        int ig;
        if (f2 == 0x08829CE4u || f2 == 0x0882D204u || f2 == 0x0881FAF8u || f2 == 0x0883C260u) ig = phys_r8(s2 + MON_IGNORE2) != 0;
        else { pn_unknown("monster +0x7C", f2); PA0 = s2; pn_guest_call(f2, 0x0881FAB4u); ig = PV0 != 0; }
        return ig || phys_r8(self + MON_IGNORE) != 0;
    }
    default:
        pn_unknown("character +0x14C", fn); PA0 = self; pn_guest_call(fn, 0x08825160u); return PV0 != 0;
    }
}
/* vtable +0x124 of the other character: it pushes (+0xC0C) */
static int pn_ch_is_pusher(uint32_t C)
{
    const uint32_t vt = phys_r32(C + CH_VT), fn = phys_r32(vt + 0x124u), self = C + (uint32_t)pn_adj(vt + 0x120u);
    switch (fn) {
    case 0x0882D7DCu: case 0x0888B4B4u: case 0x0881F858u: case 0x088288A0u: case 0x0882CF64u: case 0x0883BFC0u:
        return phys_r8(self + CH_PUSHER) != 0;
    default:
        pn_unknown("character +0x124", fn); PA0 = self; pn_guest_call(fn, 0x08821B24u); return PV0 != 0;
    }
}
/* vtable +0x35C: the character's post-contact update (boundary: the characters subsystem) */
static void pn_ch_after_contacts(uint32_t C, float dt)
{
    const uint32_t vt = phys_r32(C + CH_VT);
    PA0 = C + (uint32_t)pn_adj(vt + 0x358u); PA1 = 0; PF(12) = dt;
    pn_guest_call(phys_r32(vt + 0x35Cu), 0x08825384u);
}
/* one message on the bus (boundary): { event, payload } in guest memory at msg */
uint32_t sho_msg_send_obj(uint32_t message, uint32_t data);   /* msgbus.c */
static void pn_send(uint32_t msg, uint32_t event, uint32_t payload, uint32_t ret)
{
    (void)msg; (void)ret;   /* mc2: the pair lives in the bus's own block now */
    if (charsm_mc_barrier) charsm_mc_barrier();   /* listeners are guest code: the pending batch first */
    (void)sho_msg_send_obj(event, payload);
}

/* ---- 08824F28: the world contacts of character C (records: 44 bytes, next at +40) ---------------- */
#define PN_CH_FRAME_BYTES 448u   /* scratch: probe segment at +264 / +276, hit record at +224 */
void pn_ch_world_contacts(uint32_t C, uint32_t rec, float dt)
{
    const uint32_t scratch = phys_stack_push(PN_CH_FRAME_BYTES);
    phys_w8(C + CH_ON_GROUND, 0);
    phys_w8(C + CH_ON_WALL, 0);
    int wall = 0, ground = 0, ground_seen = 0, slope = 0;
    for (; rec; rec = phys_r32(rec + 40u)) {
        const float ny = phys_rf(rec + 4u);
        if (ny < -0.6f) {                                   /* ground (the normal points from C to the mesh) */
            phys_wf(C + CH_FALL_TIME, 0.0f);
            phys_w8(C + CH_GROUND_B3, 0); phys_w8(C + CH_ON_GROUND, 1); phys_w8(C + CH_GROUND_B2, 0);
            phys_wf(C + CH_GROUND_Y, phys_rf(rec + 16u));   /* the contact point's height */
            pn_registry_set(C + CH_REGISTRY, C + CH_GROUND_REF, 1);
            if (!(ny <= -0.95f)) slope = 1;
            ground = 1; ground_seen = 1;
            continue;
        }
        phys_w8(C + CH_ON_WALL, 1);
        wall = 1;
        if (!phys_r8(C + CH_TRACK_WALLS) || !(fabsf(ny) < 0.1f)) continue;
        const int32_t n = (int32_t)phys_r32(C + CH_WALL_COUNT);
        if (n >= 4) continue;
        float nv[3]; pn_v3_read(rec, nv);
        int merged = 0;
        for (int32_t i = 0; i < n; i++) {
            const uint32_t w = C + CH_WALL_N + 16u * (uint32_t)i;
            if (!(phys_rf(w) * nv[0] + phys_rf(w + 4u) * nv[1] + phys_rf(w + 8u) * nv[2] <= 0.99f)) {
                pn_v3_write(w, nv); phys_wf(C + CH_WALL_Y + 4u * (uint32_t)i, phys_rf(rec + 16u)); merged = 1; break;
            }
        }
        if (!merged) {
            pn_v3_write(C + CH_WALL_N + 16u * (uint32_t)n, nv); phys_wf(C + CH_WALL_Y + 4u * (uint32_t)n, phys_rf(rec + 16u));
            phys_w32(C + CH_WALL_COUNT, (uint32_t)n + 1u);
        }
    }
    phys_w8(C + CH_ON_SLOPE, (uint8_t)slope);
    if (pn_ch_ignores_contacts(C)) { wall = 0; phys_w8(C + CH_PUSHED, 0); ground = 0; }
    const uint32_t frame = phys_r32(C + CH_FRAME), pos = frame + 0x40u;
    pn_copy3(pos, C + ((wall || phys_r8(C + CH_PUSHED)) ? CH_POS_KEPT : CH_POS_FREE));
    if (phys_r8(C + CH_TRACK_WALLS) && phys_r8(C + CH_SNAP_GROUND) && !(ground_seen && !phys_r8(C + CH_ON_SLOPE))) {
        const uint32_t scene = phys_r32(G_SCENE), level = phys_r32(scene + 12u);
        const uint32_t mesh = level ? phys_r32(level + 0x78u) : 0u;
        if (mesh) {                                        /* probe the level 1 m above to 2 m below */
            float p[3]; pn_v3_read(pos, p);
            const uint32_t from = scratch + 264u, to = scratch + 276u, hit = scratch + 224u;
            phys_wf(from, p[0]); phys_wf(from + 4u, p[1] + 1.0f); phys_wf(from + 8u, p[2]);
            phys_wf(to, p[0]); phys_wf(to + 4u, p[1] - 2.0f); phys_wf(to + 8u, p[2]);
            if (g2_seg_query(mesh, from, to, hit) == 1u && !(phys_rf(hit + 20u) <= 0.6f)) phys_wf(pos + 4u, phys_rf(hit + 4u));
        }
    } else if (ground) phys_wf(pos + 4u, phys_rf(C + CH_POS_KEPT + 4u));
    /* charsm_mc block 1: 1 = the update and the tail below run in the contact loop's batch */
    if (!(charsm_mc_defer && charsm_mc_defer(pn_cur_handler, C, dt))) {
        pn_ch_after_contacts(C, dt);
        if (charsm_mc_old_done) charsm_mc_old_done(C);
        pn_ch_contacts_tail(frame);
    }
    phys_stack_pop(PN_CH_FRAME_BYTES);
}
/* the tail of 08824F28: the frame's matrix changed (08991D14) and the frame dirty (08976C2C) */
void pn_ch_contacts_tail(uint32_t frame)
{
    pn_matrix_changed(frame + 0x10u);
    pn_frame_dirty(frame);
}
/* charsm_mc: an item that could not run in the batch takes the old path at its place in the apply */
void pn_ch_after_contacts_old(uint32_t C, uint32_t frame, float dt)
{
    pn_ch_after_contacts(C, dt);
    pn_ch_contacts_tail(frame);
}

/* ---- 08821AA4: the body contacts of character C (only the first record is looked at) ------------ */
void pn_ch_body_contacts(uint32_t C, uint32_t rec)
{
    uint8_t pushed = 0;
    if (phys_r8(C + CH_PUSHABLE) && rec && !phys_r8(C + CH_PUSHER)) {
        pushed = 1;
        const uint32_t h2 = phys_r32(rec + 28u);   /* the other side's handler */
        if (h2 && phys_r32(h2) == 2u && pn_ch_is_pusher(h2 - 64u)) pushed = 0;
    }
    phys_w8(C + CH_PUSHED, pushed);
}

/* ---- 0882EAAC: Travis's world contacts --------------------------------------------------------- */
/* 0882E9C8: the hand matrix (bone 0x1B, found once in his hierarchy) to its listeners */
static void pn_travis_hand(uint32_t C)
{
    uint32_t bone = phys_r32(C + TR_HAND_BONE);
    if (!bone) {
        const uint32_t hier = phys_r32(C + TR_HIER), n = phys_r32(hier + 4u), nodes = phys_r32(hier + 16u);
        uint32_t idx = 0xFFFFFFFFu;
        for (uint32_t i = 0; (int32_t)i < (int32_t)n; i++) if (phys_r32(nodes + 16u * i) == 0x1Bu) { idx = i; break; }
        bone = idx < n ? phys_r32(hier + 8u) + idx * 64u : 0u;
        phys_w32(C + TR_HAND_BONE, bone);
    }
    if (!bone) return;
    const uint32_t m = phys_stack_push(96u);   /* matrix at +0, messages at +64 / +72 */
    pn_matrix_multiply(m, bone, phys_r32(C + CH_FRAME) + 0x10u);
    g1_matrix_orthonormalize(m, m);
    pn_send(m + 64u, phys_r32(C + TR_HAND_EVENT), m, 0x0882EA5Cu);
    pn_send(m + 72u, phys_r32(G_EVENT_HAND), m, 0x0882EA9Cu);
    phys_stack_pop(96u);
}
void pn_travis_world_contacts(uint32_t C, uint32_t rec, float dt)
{
    const uint32_t msg = phys_stack_push(16u);
    pn_ch_world_contacts(C, rec, dt);
    /* vtable +0x74 (08832A1C): his frame's position and at-vector kept in +0x84 / +0x90 */
    const uint32_t vt = phys_r32(C + CH_VT), fn = phys_r32(vt + 0x74u), self = C + (uint32_t)pn_adj(vt + 0x70u);
    uint32_t v;
    if (fn == 0x08832A1Cu) {
        const uint32_t frame = phys_r32(self + CH_FRAME);
        pn_copy3(self + TR_POS_COPY, frame + 0x40u);
        pn_copy3(self + TR_POS_COPY + 12u, frame + 0x30u);
        phys_w8(self + 0xB5u, 0x83u);
        v = self + TR_POS_COPY;
    } else { pn_unknown("Travis +0x74", fn); PA0 = self; pn_guest_call(fn, 0x0882EAD8u); v = PV0; }
    pn_send(msg, phys_r32(G_EVENT_PLAYERPOS), v, 0x0882EB0Cu);
    pn_travis_hand(C);
    phys_stack_pop(16u);
}

/* ---- the handler slot of a contact-group node ------------------------------------------------- */
int pn_contact_handler(uint32_t h, int bodies, uint32_t x, uint32_t arr, float dt, uint32_t ret)
{
    const uint32_t vt = phys_r32(h + 4u);
    const uint32_t fn = phys_r32(vt + (bodies ? 28u : 20u)), self = h + (uint32_t)pn_adj(vt + (bodies ? 24u : 16u));
    pn_cur_handler = h;
    switch (fn) {
    case 0x08824F28u: pn_ch_world_contacts(self, arr, dt); return 1;
    case 0x0882A6DCu: pn_ch_world_contacts(self + 0x30u, arr, dt); return 1;
    case 0x0882EAACu: pn_travis_world_contacts(self, arr, dt); return 1;
    case 0x08821AA4u: case 0x0882E9ACu: pn_ch_body_contacts(self, arr); return 1;
    case 0x0882A6C0u: pn_ch_body_contacts(self + 0x30u, arr); return 1;
    default:
        pn_unknown(bodies ? "handler B" : "handler A", fn);
        PA0 = self; PA1 = x; PA2 = arr; PF(12) = dt;
        pn_guest_call(fn, ret);
        return 0;
    }
}

/* ---- the physics object's update methods (vtable 08CF8FD8) ---------------------------------------- */
#define PN_OBJ_VTABLE 0x08CF8FD8u
/* 08997954: the part's matrix = its body's matrix, moved back by the part's centre-of-mass offset
 * (0899324C mode 1: pos -= offset x rotation), then marked changed */
void pn_part_matrix_from_body(uint32_t o)
{
    const uint32_t part = phys_r32(o + 16u), ref = phys_r32(part + 4u);
    const uint32_t src = phys_r32(phys_r32(phys_r32(ref) + 16u)) + (phys_r32(ref + 4u) << 6), dst = phys_r32(part + 8u);
    const float off[3] = { -phys_rf(ref + 8u), -phys_rf(ref + 12u), -phys_rf(ref + 16u) };
    uint32_t w[16];
    for (uint32_t k = 0; k < 16u; k++) w[k] = phys_r32(src + 4u * k);
    for (uint32_t k = 0; k < 16u; k++) phys_w32(dst + 4u * k, w[k]);
    for (uint32_t c = 0; c < 3u; c++)
        phys_wf(dst + 48u + 4u * c, off[0] * phys_rf(dst + 4u * c) + off[1] * phys_rf(dst + 16u + 4u * c) + off[2] * phys_rf(dst + 32u + 4u * c)
                                     + phys_rf(dst + 48u + 4u * c));
    phys_w32(dst + 12u, phys_r32(dst + 12u) & 0xFFFDFFFFu);   /* translated */
    pn_matrix_changed(dst);
}
/* shape vtable +16: the shape's box (max at +0, min at +16) under matrix m (0: the shape's own frame) */
static uint32_t pn_shape_bounds(uint32_t shape, uint32_t m, uint32_t box)
{
    const uint32_t fn = phys_r32(phys_r32(shape + 92u) + 16u);
    float hi[3], lo[3];
    if (fn == 0x089997E4u) {                     /* axial (capsule): half length +64 along at, radius +76 */
        const float len = phys_rf(shape + 64u), r = phys_rf(shape + 76u);
        if (!m) { hi[0] = r; hi[1] = r; hi[2] = len + r; for (int k = 0; k < 3; k++) lo[k] = -hi[k]; }
        else for (uint32_t k = 0; k < 3u; k++) {
            const float e = fabsf(phys_rf(m + 32u + 4u * k)) * len + r, p = phys_rf(m + 48u + 4u * k);
            hi[k] = p + e; lo[k] = p - e;
        }
    } else if (fn == 0x08997D60u) {              /* box: half extents +64.., margin +76 */
        const float h[3] = { phys_rf(shape + 64u), phys_rf(shape + 68u), phys_rf(shape + 72u) }, mg = phys_rf(shape + 76u);
        if (!m) for (int k = 0; k < 3; k++) { hi[k] = h[k] + mg; lo[k] = -(h[k] + mg); }
        else for (uint32_t k = 0; k < 3u; k++) {
            const float e = h[0] * fabsf(phys_rf(m + 4u * k)) + h[1] * fabsf(phys_rf(m + 16u + 4u * k)) + h[2] * fabsf(phys_rf(m + 32u + 4u * k)) + mg;
            const float p = phys_rf(m + 48u + 4u * k);
            hi[k] = p + e; lo[k] = p - e;
        }
    } else if (fn == 0x0899A2F0u) {              /* sphere: radius +76 */
        const float r = phys_rf(shape + 76u);
        for (uint32_t k = 0; k < 3u; k++) { const float p = m ? phys_rf(m + 48u + 4u * k) : 0.0f; hi[k] = p + r; lo[k] = p - r; }
        if (!m) for (int k = 0; k < 3; k++) { hi[k] = r; lo[k] = -r; }
    } else if (fn == 0x0899AEC0u) {
        return g1_mesh_bounds(shape, m, box);
    } else {
        pn_unknown("shape +16", fn); PA0 = shape; PA1 = m; PA2 = 1; PA3 = box; PT0 = fn; pn_guest_call(fn, 0x0899B6D4u); return PV0;
    }
    pn_v3_write(box, hi); pn_v3_write(box + 16u, lo);
    return box;
}
/* 0899790C: the part's bounds (0899B6E0: the shape's own matrix combined with the part's unless the
 * shape type says not to (+64 bit 2) or the shape's matrix is the identity) into the broadphase */
void pn_part_bounds_to_broadphase(uint32_t o)
{
    const uint32_t scratch = phys_stack_push(160u);   /* box at +0, combined matrix at +64 */
    const uint32_t part = phys_r32(o + 16u), shape = phys_r32(part), mat = phys_r32(part + 8u);
    uint32_t m = mat;
    if (!((phys_r32(phys_r32(shape + 92u) + 64u) & 2u) || (phys_r32(shape + 12u) & 0x00020000u))) {
        if (!mat) m = shape;
        else { m = scratch + 64u; pn_matrix_multiply(m, shape, mat); }
    }
    const uint32_t b = pn_shape_bounds(shape, m, scratch);
    g1_broadphase_replace_bounds(phys_r32(o + 36u), o, b);
    phys_stack_pop(160u);
}
void pn_object_moved(uint32_t o)
{
    const uint32_t vt = phys_r32(o);
    if (vt == PN_OBJ_VTABLE) { pn_part_matrix_from_body(o); pn_part_bounds_to_broadphase(o); return; }
    pn_unknown("physics object", vt);
    PA0 = o; pn_guest_call(phys_r32(vt + 32u), 0x089A2E4Cu);
    PA0 = o; pn_guest_call(phys_r32(vt + 28u), 0x089A2E5Cu);
}
