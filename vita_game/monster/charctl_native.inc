/* s4c: Vita character controller for plain enemies.
 *
 * Replaces the game's character step 08826FEC (and its locomotion core
 * 08825FC4) for monsters of the plain enemy class; the player keeps the
 * game's controller. Called once per alive frame by the monster brain
 * (monster_native.inc) through cc_step().
 *
 * What the controller owns (host state, cc_t): the three headings (desired
 * movement heading, body heading, published facing), the cached "is this graph
 * state GrabStart" answer, and the step's outputs (velocity, displacement,
 * target position) which it publishes into the character for the game code
 * that still reads them (physics contact callback, monster brain, director).
 * Headings are re-imported only when another writer changed them (placement,
 * reset, cutscene): the controller compares the character's copy with what it
 * published last.
 *
 * What it reads per frame (inputs other subsystems produce): the animation
 * graph's current state (locomotion vector, flags, timed event) and clip
 * clock; the AI director's speed and heading (monster+0x2988 / +0x2AD0); the
 * physics contact callback's mailbox in the character (gravity accumulator,
 * jump/fall flags, wall-contact trail, last body position, ground flags);
 * knockback impulse and position clamp set by the combat code; the frame.
 *
 * One frame:
 *   1. graph state GrabStart -> grab search (combat service) + message;
 *      grab running -> partner alignment; delayed hit timer -> damage service;
 *   2. body capsules follow the bones; capsule groups follow the state's
 *      active windows;
 *   3. clip clock published (monster brain's turn tracks it), graph inputs;
 *   4. locomotion: state locomotion vector in the body frame scaled by the
 *      character's speed factors, gravity, root motion, knockback; target =
 *      frame position + displacement; navmesh constrains it; ground probe
 *      (3 units down, ground when normal.y > 0.6) and wall-contact trail on
 *      the native level mesh; slide along remembered walls; the physics body
 *      gets velocity = displacement / dt;
 *   5. facing: director heading (or teleport heading) into the frame's at /
 *      right axes, animation-driven yaw or placement when the clip asks;
 *   6. graph inputs from the step, timed attachment event, material anim.
 *
 * Services (combat, physics, navmesh, attachments, material animation) go
 * through sho_monster_io.h. Guest code still behind those services: the
 * navmesh walk 088B0A6C (every moving frame; AI director's map), the grab /
 * damage / scripted / attachment / material routines (only on their events). */
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <psp2/kernel/processmgr.h>

#define CC_VT_ENEMY_CHAR 0x08CFAFE0u

typedef struct {
    int valid;
    sho_v3 move_dir, body_dir, face;      /* C+0xC50 / 0xC60 / 0xC70 as last published */
    uint32_t grab_def; int32_t grab_index; int grab_is;   /* GrabStart cache */
    uint64_t diag_us;                     /* s4d: next CHARCTL MON line */
    /* nurse1: the first steps of this monster, kept in memory and printed in
     * one go afterwards (printing per step would itself lengthen the frames
     * being measured): step length, time since the previous step, heights. */
    uint64_t early_prev;
    uint8_t early_n, early_done;
    struct { float dt, y, body_y, target_y, d80; uint32_t us, gap_us; uint8_t db0, wall; } early[24];
} cc_t;

/* Guest entries of the replaced functions for plain enemies (wrappers count
 * them): 0 = 08826FEC, 1 = 08825FC4. */
uint64_t sho_cc_guest_calls[2];
static int cc_enabled = -1;
static struct {
    uint64_t steps, guest_steps, imports, moves, probes, trail_drops, slides, nav, us;
    uint64_t svc_grab, svc_align, svc_damage, svc_scripted, svc_event, svc_teleport, svc_place;
} cc_st;

static inline uint32_t cc_r32(uint32_t a){ return psp_read32(a); }
static inline int32_t  cc_ri(uint32_t a){ return (int32_t)psp_read32(a); }
static inline float    cc_rf(uint32_t a){ return psp_read_f32(a); }
static inline uint8_t  cc_r8(uint32_t a){ return psp_read8(a); }
static inline void cc_w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void cc_wf(uint32_t a, float v){ psp_write_f32(a, v); }
static inline void cc_w8(uint32_t a, uint8_t v){ psp_write8(a, v); }
static inline sho_v3 cc_rv(uint32_t a){ sho_v3 v = { cc_rf(a), cc_rf(a + 4u), cc_rf(a + 8u) }; return v; }
static inline void cc_wv(uint32_t a, sho_v3 v){ cc_wf(a, v.x); cc_wf(a + 4u, v.y); cc_wf(a + 8u, v.z); }
static inline sho_v3 cc_v(float x, float y, float z){ sho_v3 r = { x, y, z }; return r; }
static inline sho_v3 cc_add(sho_v3 a, sho_v3 b){ return cc_v(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline sho_v3 cc_sub(sho_v3 a, sho_v3 b){ return cc_v(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline sho_v3 cc_scl(sho_v3 a, float s){ return cc_v(a.x * s, a.y * s, a.z * s); }
static inline float  cc_dot(sho_v3 a, sho_v3 b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline int    cc_eq(sho_v3 a, sho_v3 b){ return a.x == b.x && a.y == b.y && a.z == b.z; }
static inline sho_v3 cc_norm(sho_v3 a){
    float l = sqrtf(cc_dot(a, a));
    if (l > 0.0f) l = 1.0f / l;
    return cc_scl(a, l);
}
/* Horizontal right of a heading (heading x up). */
static inline sho_v3 cc_side(sho_v3 f){ return cc_v(f.z, 0.0f, -f.x); }

/* Headings: import when unknown or changed by another writer. */
static void cc_sync(cc_t *c, uint32_t C){
    const sho_v3 m = cc_rv(C + 0xC50u), b = cc_rv(C + 0xC60u), f = cc_rv(C + 0xC70u);
    if (c->valid && cc_eq(m, c->move_dir) && cc_eq(b, c->body_dir) && cc_eq(f, c->face)) return;
    c->move_dir = m; c->body_dir = b; c->face = f;
    if (!c->valid) c->grab_def = 0;
    c->valid = 1;
    cc_st.imports++;
}
static void cc_publish(const cc_t *c, uint32_t C){
    cc_wv(C + 0xC50u, c->move_dir); cc_wv(C + 0xC60u, c->body_dir); cc_wv(C + 0xC70u, c->face);
}

/* Is the graph state "GrabStart"? (state names do not change: cache per state) */
static int cc_grab_state(cc_t *c, const sho_anim_state *s){
    if (c->grab_def == s->def && c->grab_index == s->index) return c->grab_is;
    static const char want[] = "GrabStart";
    int is = 1;
    for (uint32_t i = 0; i < sizeof want; i++) if (cc_r8(s->name + i) != (uint8_t)want[i]) { is = 0; break; }
    c->grab_def = s->def; c->grab_index = s->index; c->grab_is = is;
    return is;
}

/* The character's animation clock into its own fields (the monster brain's
 * turn follows C+0xAD4 / C+0xADC), and the graph inputs that come first. */
static void cc_clock_and_inputs(uint32_t C, const sho_anim_clock *k){
    cc_w32(C + 0xAD8u, cc_r32(C + 0xAD4u)); cc_wf(C + 0xAD4u, k->time);
    cc_w32(C + 0xAE4u, cc_r32(C + 0xAE0u)); cc_wf(C + 0xAE0u, k->time_blend);
    cc_w8(C + 0xB4Cu, (uint8_t)k->blending);
    cc_wf(C + 0xADCu, k->length);
    sho_anim_param_bool(C, C + 0xD04u, cc_r8(C + 0xD50u));
    sho_anim_param_bool(C, C + 0xD0Cu, cc_r8(C + 0xD51u));
    sho_anim_param_bool(C, C + 0xD14u, cc_r8(C + 0xD52u));
    sho_anim_param_int(C, C + 0xD1Cu, cc_ri(C + 0xD44u));
    sho_anim_param_bool(C, C + 0xD24u, cc_r8(C + 0xD53u));
    sho_anim_param_float(C, C + 0xC8Cu, cc_rf(C + 0xB6Cu));
    sho_anim_param_float(C, C + 0xD2Cu, cc_rf(C + 0xC84u));
    cc_w8(C + 0xD50u, 0); cc_w8(C + 0xD51u, 0); cc_w8(C + 0xD52u, 0);
}

/* Wall-contact trail (written by the physics contact callback): normal and
 * contact height, at most four. A contact is forgotten when a probe from the
 * body toward the wall at that height no longer reaches it. */
static void cc_trail_prune(uint32_t C, uint32_t world, sho_v3 body, float reach){
    int32_t n = cc_ri(C + 0x13F0u);
    if (n > 4) n = 4;
    const float floor_y = cc_rf(C + 0xBD4u) + 0.15f;
    for (int32_t i = 0; i < n; i++) {
        const sho_v3 nrm = cc_rv(C + 0x13A0u + 16u * (uint32_t)i);
        sho_v3 a = cc_v(body.x, cc_rf(C + 0x13E0u + 4u * (uint32_t)i) - 0.05f, body.z);
        if (a.y < floor_y) a.y = floor_y;
        sho_v3 hit, hn;
        if (sho_world_segment(world, a, cc_add(a, cc_scl(nrm, reach)), &hit, &hn)) continue;
        n--;
        cc_w32(C + 0x13F0u, (uint32_t)n);
        cc_st.trail_drops++;
        if (i != n) {                       /* last contact takes the slot, test it next */
            cc_wv(C + 0x13A0u + 16u * (uint32_t)i, cc_rv(C + 0x13A0u + 16u * (uint32_t)n));
            cc_w32(C + 0x13E0u + 4u * (uint32_t)i, cc_r32(C + 0x13E0u + 4u * (uint32_t)n));
            i--;
        }
    }
}

/* Locomotion; ends with the speed the graph sees (C+0xC94). */
static void cc_move(cc_t *c, uint32_t C, uint32_t E, const sho_anim_state *st, const sho_frame *fr, float dt){
    /* gravity: the state picks the normal or the alternative (DB0) strength */
    {   const int mode = (st->flags & 0x1001u) == 1u ? 1 : 2;
        cc_w32(C + 0xD7Cu, (mode == 2 && cc_r8(C + 0xDB0u)) ? cc_r32(C + 0xD78u) : cc_r32(C + 0xD74u)); }
    const int anchored = (cc_r32(C + 0xAF4u) & 0x80000u) != 0;
    sho_v3 loco = st->loco;
    if (anchored) { sho_anim_state s0; sho_anim_state_get(C, 0, &s0); loco = s0.loco; }

    const float speed = cc_rf(cc_r32(E + 0x2988u) + 0x48u);   /* director output */
    const sho_v3 dir_ai = cc_rv(E + 0x2AD0u);                  /* director / turn heading */
    if (cc_r8(C + 0xC0Au) && cc_r8(E + 0xCB0u)) c->move_dir = dir_ai;
    sho_v3 fwd, side;
    if (cc_ri(C + 0x40u) == 2 || fabsf(speed) > 0.2f) fwd = cc_norm(c->move_dir);
    else fwd = c->body_dir;
    side = cc_norm(cc_side(fwd));
    if (anchored) { fwd = dir_ai; side = cc_v(0, 0, 0); }
    c->body_dir = fwd;

    sho_v3 vel = cc_v(0, 0, 0);
    float graph_speed = speed;
    if (cc_r32(C + 0xB90u) && cc_r8(C + 0xC43u)) {
        cc_st.moves++;
        if (fabsf(speed) < 0.1f) graph_speed = 0.0f;
        vel = cc_add(cc_scl(fwd, loco.z), cc_scl(side, loco.x));
        vel.y += loco.y;
        const float k = cc_rf(C + 0xDD0u) * cc_rf(C + 0x2A0u);   /* character speed factors (horizontal) */
        vel.x *= k; vel.z *= k;
        const float g = cc_rf(C + 0xD7Cu);
        if (g != 0.0f) { const float fall = cc_rf(C + 0xD80u) + g * dt; cc_wf(C + 0xD80u, fall); vel.y += fall; }
        if (cc_r8(C + 0xDB2u) && vel.y < 0.0f) { cc_w8(C + 0xDB3u, 1); cc_w8(C + 0xDB2u, 0); }

        /* displacement this frame: velocity (none while stunned / held), root motion, knockback */
        sho_v3 d = cc_scl(vel, dt);
        if (cc_r8(E + 0x2AA0u) || cc_r8(E + 0xC72u)) d = cc_v(0, 0, 0);   /* 08829C84 runs on E (vtable adjust -0x30) */
        {   const sho_v3 rm = cc_rv(C + 0x1B0u);
            sho_v3 r = fr->right, u = fr->up, a = fr->at;
            if (cc_r8(cc_r32(C + 0x150u) + 0x2Eu)) { r = cc_rv(C + 0x260u); u = cc_rv(C + 0x270u); a = cc_rv(C + 0x280u); }
            d = cc_add(d, cc_add(cc_scl(r, rm.x), cc_add(cc_scl(u, rm.y), cc_scl(a, rm.z)))); }
        {   const float left = cc_rf(C + 0xE1Cu);
            if (left > 0.0f) {
                const float s = cc_rf(C + 0xE20u);
                d = cc_add(d, cc_scl(cc_rv(C + 0xE30u), s * dt));
                cc_wf(C + 0xE20u, s + cc_rf(C + 0xE18u) * dt);
                cc_wf(C + 0xE1Cu, left - dt);
            } }
        cc_wv(C + 0xD90u, vel);
        cc_wv(C + 0xDA0u, d);

        /* target: frame position + displacement, the combat clamp when nearer */
        sho_v3 target = cc_add(fr->pos, d);
        if (cc_r8(C + 0xC40u)) {
            const sho_v3 clamp = cc_rv(C + 0xC20u);
            const float dx = target.x - fr->pos.x, dz = target.z - fr->pos.z;
            const float cx = clamp.x - fr->pos.x, cz = clamp.z - fr->pos.z;
            if (cx * cx + cz * cz < dx * dx + dz * dz) { target = clamp; cc_w8(C + 0xC40u, 0); }
        }
        /* navmesh agent follows and constrains */
        cc_wv(E + 0x2670u, fr->at); cc_wv(E + 0x2690u, fr->at);
        {   const sho_v3 want = target;
            sho_nav_move(E, &target);
            const sho_v3 dd = cc_sub(want, target);
            cc_w8(E + 0x294Eu, cc_dot(dd, dd) > 0.0f);
            cc_st.nav++; }
        sho_char_body_enable(C);

        const uint32_t inst = sho_char_body_instance(C);
        if (inst) {
            const sho_v3 body = cc_rv(C + 0xBD0u);          /* where physics left the body */
            const uint32_t world = (cc_r8(C + 0x139Bu) && cc_r8(C + 0xC43u)) ? sho_world_collision() : 0u;
            if (world) {
                cc_trail_prune(C, world, body, sho_char_radius(C) + 0.08f);
                const float top = cc_rf(C + 0xBD4u) + 1.0f;
                sho_v3 hit, n;
                cc_st.probes++;
                if (sho_world_segment(world, cc_v(target.x, top, target.z), cc_v(target.x, top - 3.0f, target.z), &hit, &n) && n.y > 0.6f)
                    target.y = hit.y;                        /* stand on the ground below */
            }
            /* slide along remembered walls */
            sho_v3 step = cc_sub(target, body);
            int slid = 0;
            const int32_t nt = cc_ri(C + 0x13F0u) > 4 ? 4 : cc_ri(C + 0x13F0u);
            for (int32_t i = 0; i < nt; i++) {
                const sho_v3 wn = cc_rv(C + 0x13A0u + 16u * (uint32_t)i);
                const float into = cc_dot(step, wn);
                if (into > 0.0f) { step = cc_sub(step, cc_scl(wn, into)); slid = 1; }
            }
            if (slid) { target = cc_add(body, step); cc_st.slides++; }
            sho_v3 bv = dt > 0.0f ? cc_scl(step, 1.0f / dt) : cc_v(0, 0, 0);
            if (cc_r8(C + 0xDB1u) && cc_r8(C + 0x139Cu)) bv.y = cc_rf(0x089EE4FCu) * dt;   /* grounded: press down */
            sho_body_set_velocity(inst, bv);
        }
        cc_wv(C + 0xBE0u, target);
    } else {
        cc_wv(C + 0xD90u, vel);
    }
    cc_wv(C + 0xC50u, c->move_dir);
    cc_wv(C + 0xC60u, c->body_dir);
    sho_anim_param_float(C, C + 0xC94u, graph_speed);
}

/* Facing: the frame's at / right axes. */
static void cc_face(cc_t *c, uint32_t C, uint32_t E){
    sho_v3 face = c->face;
    if ((cc_r8(C + 0xC0Au) || cc_r8(C + 0xDB5u)) && cc_r8(E + 0xCB0u)) face = cc_rv(E + 0x2AD0u);
    if (cc_r8(C + 0xDB4u)) {                                   /* teleport request */
        cc_w8(C + 0xDB4u, 0);
        if (!cc_r8(E + 0x2AA0u)) {
            face = cc_rv(C + 0xDC0u);
            c->move_dir = face; c->body_dir = face;
            sho_char_attachments_restart(C);
            cc_st.svc_teleport++;
        }
    }
    face = cc_norm(face);
    c->face = face;
    sho_frame fr;
    sho_char_frame_get(C, &fr);
    fr.at = face;
    fr.right = cc_side(face);
    const uint32_t mode = cc_r32(C + 0x150u);
    if (cc_r8(mode + 0x2Eu)) {                                 /* clip turns the body (yaw, degrees) */
        const float a = cc_rf(C + 0x258u) * 0.017453292f, co = cosf(a), si = sinf(a);
        const sho_v3 r = fr.right, at = fr.at;
        fr.right = cc_sub(cc_scl(r, co), cc_scl(at, si));
        fr.at = cc_add(cc_scl(r, si), cc_scl(at, co));
        fr.flags &= 3u;
        sho_char_frame_put(C, &fr);
        sho_anim_frame_dirty(C);
        c->move_dir = c->body_dir = c->face = fr.at;
    } else if (cc_r8(mode + 0x2Du)) {                          /* clip moves the body: place */
        sho_char_frame_put(C, &fr);
        fr.pos = cc_add(fr.pos, cc_rv(C + 0x1C0u));
        sho_char_place_frame(C, &fr);
        c->move_dir = c->body_dir = c->face = cc_rv(C + 0xC70u);
        cc_st.svc_place++;
    } else {
        fr.flags &= ~0x20003u;
        sho_char_frame_put(C, &fr);
    }
    cc_publish(c, C);
}

static void cc_perf(uint64_t now){
    static uint64_t next;
    if (now < next) return;
    next = now + 10000000u;
    fprintf(stderr, "PERF CHARCTL on=%d steps=%llu guest_steps=%llu guest_8826FEC=%llu guest_8825FC4=%llu us=%llu imports=%llu moves=%llu "
            "probes=%llu trail_drops=%llu slides=%llu nav=%llu svc grab=%llu align=%llu damage=%llu scripted=%llu event=%llu teleport=%llu place=%llu\n",
            cc_enabled, (unsigned long long)cc_st.steps, (unsigned long long)cc_st.guest_steps,
            (unsigned long long)sho_cc_guest_calls[0], (unsigned long long)sho_cc_guest_calls[1], (unsigned long long)cc_st.us,
            (unsigned long long)cc_st.imports, (unsigned long long)cc_st.moves, (unsigned long long)cc_st.probes,
            (unsigned long long)cc_st.trail_drops, (unsigned long long)cc_st.slides, (unsigned long long)cc_st.nav,
            (unsigned long long)cc_st.svc_grab, (unsigned long long)cc_st.svc_align, (unsigned long long)cc_st.svc_damage,
            (unsigned long long)cc_st.svc_scripted, (unsigned long long)cc_st.svc_event, (unsigned long long)cc_st.svc_teleport,
            (unsigned long long)cc_st.svc_place);
}

/* Native path on? SHO_CHARCTL_NATIVE=0 in the environment or "0" in
 * ux0:data/sho_native/charctl.txt selects the game's controller.
 * nurse1: opening a file that is not there takes ~250 ms on the console
 * (AIDIR's first tick shows the same for aidir.txt). Read lazily inside the
 * first monster's first step, that stall became two 0.1 s frames at the spawn
 * of a nurse placed 0.3 below the floor, which then fell through it. The
 * monster brain therefore reads the setting on its first call (any character,
 * long before the first monster spawns), never inside a monster's step. */
static int cc_on(void){
#ifdef SHO_CHARCTL_BUILD_OFF
    cc_enabled = 0;
#endif
    if (cc_enabled < 0) {
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        const char *e = getenv("SHO_CHARCTL_NATIVE");
        cc_enabled = !(e && e[0] == '0');
        FILE *f = fopen("ux0:data/sho_native/charctl.txt", "r");
        if (f) { const int ch = fgetc(f); if (ch == '0') cc_enabled = 0; fclose(f); }
        fprintf(stderr, "CHARCTL native=%d (ux0:data/sho_native/charctl.txt \"0\" = game controller) read_us=%llu\n",
                cc_enabled, (unsigned long long)(sceKernelGetProcessTimeWide() - t0));
    }
    return cc_enabled;
}

/* nurse1: first steps of a monster (see cc_t.early), recorded per step and
 * printed after the 24th. gap_us = wall time since the previous step began
 * (the frame length the step and the physics saw), us = this step's time. */
static void cc_early(cc_t *c, uint32_t C, uint64_t t0, float dt){
    static unsigned monsters;
    if (c->early_done) return;
    if (c->early_n < 24u) {
        const uint8_t i = c->early_n++;
        sho_frame f;
        sho_char_frame_get(C, &f);
        c->early[i].dt = dt; c->early[i].y = f.pos.y;
        c->early[i].body_y = cc_rf(C + 0xBD4u); c->early[i].target_y = cc_rf(C + 0xBE4u);
        c->early[i].d80 = cc_rf(C + 0xD80u);
        c->early[i].db0 = cc_r8(C + 0xDB0u); c->early[i].wall = cc_r8(C + 0x139Cu);
        c->early[i].us = (uint32_t)(sceKernelGetProcessTimeWide() - t0);
        c->early[i].gap_us = c->early_prev ? (uint32_t)(t0 - c->early_prev) : 0u;
        c->early_prev = t0;
        if (c->early_n < 24u) return;
    }
    c->early_done = 1;
    if (monsters >= 24u) return;
    monsters++;
    for (unsigned i = 0; i < c->early_n; i++)
        fprintf(stderr, "CHARCTL EARLY c=%08X n=%u dt=%.4f gap_us=%u us=%u y=%.3f body_y=%.3f target_y=%.3f d80=%.3f db0=%u wall=%u\n",
                (unsigned)C, i, (double)c->early[i].dt, (unsigned)c->early[i].gap_us, (unsigned)c->early[i].us,
                (double)c->early[i].y, (double)c->early[i].body_y, (double)c->early[i].target_y, (double)c->early[i].d80,
                (unsigned)c->early[i].db0, (unsigned)c->early[i].wall);
}

/* s4d: height bookkeeping per monster, once a second: frame y, physics
     * body y (BD4), controller target y (BE4), gravity in use (D7C) and its
     * accumulator (D80), floor contact last physics step (DB0), wall contact
     * (139C), stun / hold (2AA0 / C72), the state's locomotion y and root
     * motion y, ground-probe flag (139B, player only in the game). */
static void cc_diag(cc_t *c, uint32_t C, uint64_t t0, float dt){
    const uint32_t E = C - 0x30u;
    if (t0 >= c->diag_us) {
        sho_anim_state st;
        sho_anim_state_get(C, -1, &st);
        c->diag_us = t0 + 1000000u;
        sho_frame f;
        sho_char_frame_get(C, &f);
        fprintf(stderr, "CHARCTL MON c=%08X st=%d y=%.3f body_y=%.3f target_y=%.3f d7c=%.2f d74=%.2f d80=%.3f db0=%u wall=%u stun=%u hold=%u c41=%u "
                "loco_y=%.3f rm_y=%.3f dA0_y=%.4f probe=%u inst=%08X dt=%.4f\n",
                (unsigned)C, (int)st.index, (double)f.pos.y, (double)cc_rf(C + 0xBD4u), (double)cc_rf(C + 0xBE4u),
                (double)cc_rf(C + 0xD7Cu), (double)cc_rf(C + 0xD74u), (double)cc_rf(C + 0xD80u), cc_r8(C + 0xDB0u), cc_r8(C + 0x139Cu),
                cc_r8(E + 0x2AA0u), cc_r8(E + 0xC72u), cc_r8(C + 0xC41u), (double)st.loco.y, (double)cc_rf(C + 0x1B4u),
                (double)cc_rf(C + 0xDA4u), cc_r8(C + 0x139Bu), (unsigned)sho_char_body_instance(C), (double)dt);
    }
}

/* One controller step of plain enemy character C. */
static void cc_step(cc_t *c, uint32_t C, float dt){
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    cc_perf(t0);
    if (!cc_on()) { cc_st.guest_steps++; c->valid = 0; sho_charctl_step(C, dt); cc_diag(c, C, t0, dt); cc_early(c, C, t0, dt); return; }
    const uint32_t E = C - 0x30u;
    cc_sync(c, C);

    /* 1. grab and delayed hit */
    sho_anim_state st;
    sho_anim_state_get(C, -1, &st);
    if (cc_grab_state(c, &st)) {
        cc_st.svc_grab++;
        if (sho_char_grab_start(C)) sho_msg_post(cc_r32(0x08D8B078u), C);
    }
    {   const int32_t n = cc_ri(C + 0x13F4u);
        if (n) { cc_w32(C + 0x13F4u, (uint32_t)(n - 1)); sho_char_grab_align(C); cc_st.svc_align++; } }
    {   const float t = cc_rf(C + 0xB5Cu);
        if (t > 0.0f) {
            const float left = t - dt;
            cc_wf(C + 0xB5Cu, left);
            if (left <= 0.0f) { cc_wf(C + 0xB5Cu, 0.0f); sho_char_damage_apply(C, cc_rf(C + 0xB58u)); cc_st.svc_damage++; }
        } }

    /* 2. body capsules; groups follow the state's active windows */
    sho_anim_clock k;
    sho_anim_clock_get(C, &k);
    {   int window = 0;
        if (cc_r32(C + 0xAF4u) & 0x40u) window = sho_anim_window(C, cc_r8(C + 0x255u) ? k.time_blend : k.time);
        if (cc_r32(C + 0xC00u)) {
            sho_char_capsules_step(C);
            sho_char_capsules_mask(C, window ? cc_r32(C + 0xAF0u) : 0u);
        } }

    /* 3. clock and first graph inputs */
    cc_clock_and_inputs(C, &k);

    /* 4. locomotion (scripted characters: the game's step) */
    if (cc_r8(C + 0xC0Eu)) {
        sho_char_scripted_step(C, dt);
        cc_st.svc_scripted++;
        c->valid = 0; cc_sync(c, C);
        sho_anim_state_get(C, -1, &st);
        sho_anim_clock_get(C, &k);
    } else {
        sho_frame fr;
        sho_char_frame_get(C, &fr);
        cc_move(c, C, E, &st, &fr, dt);
    }

    /* 5. facing */
    cc_face(c, C, E);

    /* 6. graph inputs from the step, timed attachment event, material animation */
    sho_anim_param_bool(C, C + 0xC9Cu, cc_r32(C + 0x198u) == 0u);
    sho_anim_param_bool(C, C + 0xCA4u, cc_r32(C + 0x19Cu) == 0u);
    sho_anim_param_bool(C, C + 0xCACu, cc_r8(C + 0x1A2u));
    sho_anim_param_bool(C, C + 0xCB4u, cc_r8(C + 0x1A3u));
    sho_anim_param_float(C, C + 0xCBCu, cc_rf(C + 0xAC8u));
    sho_anim_param_float(C, C + 0xCC4u, k.time);
    sho_anim_param_float(C, C + 0xCCCu, k.time_blend);
    sho_anim_param_bool(C, C + 0xCD4u, cc_r8(C + 0xC07u));
    sho_anim_param_bool(C, C + 0xCDCu, cc_r8(C + 0xC08u));
    sho_anim_param_int(C, C + 0xCFCu, cc_ri(C + 0xD4Cu));
    if (st.event && st.event_time >= 0.0f && st.event_time <= k.time) { sho_char_attachment_event(C, st.event); cc_st.svc_event++; }
    sho_char_material_anim_step(C, dt);

    cc_diag(c, C, t0, dt);
    cc_early(c, C, t0, dt);
    cc_st.steps++;
    cc_st.us += sceKernelGetProcessTimeWide() - t0;
}
