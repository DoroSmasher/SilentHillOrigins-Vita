/* chars_mc: plain enemies' per-frame update on three cores (F4, 2026-11-20).
 *
 * What runs where
 *   The game ticks every character from its iMsgRunningTick handler:
 *   0882BA8C (enemy) -> 088249E0 (character) -> 088048FC (animation advance
 *   08804700, guest; anim_vita.c underneath) -> vtable +0x2F4 = 08826D94 ->
 *   [s4] native monster brain (monster_native.inc) + controller
 *   (charctl_native.inc). This file takes the last step: the wrapper of
 *   08826D94 hands the enemy to sho_chars_mc_defer() instead of running it;
 *   sho_chars_mc_flush() (physics entry, i.e. right after the send of this
 *   substep's iMsgRunningTick) then
 *     1. gather (CPU0): per deferred enemy decide parallel or serial
 *        (cm_precheck: steady "alive" frames whose step needs no answer
 *        from guest code);
 *     2. parallel (sho_jobs_run, CPU0-CPU2): the brain + controller of each
 *        parallel enemy, native C over host pointers; every guest service it
 *        asks for is appended to the item's command queue; services that
 *        answer (positions, frame, animation state/clock, level mesh segment,
 *        navmesh walk, velocity row) are native here;
 *     3. apply (CPU0, in the order the game ticked them): the queue of each
 *        parallel item through the game's adapters (monster_io.inc), its
 *        write spans marked; each serial item runs whole, as today.
 *
 * The brain and controller are NOT re-written here: this file compiles
 * monster_native.inc and charctl_native.inc a second time, with their memory
 * accessors and boundary calls (sho_monster_io.h) bound to this file's
 * versions by macros. Direct mode (cm_phase == 0: the game thread outside the
 * parallel phase) forwards every call to the real psp_read / psp_write accessors and
 * adapters, so a serial item is byte-for-byte today's path. Parallel mode
 * (cm_phase == 1) reads/writes through host pointers and queues.
 * This copy keeps its own monster table (mon_tab): with SHO_CHARS_MC on,
 * every plain enemy goes through here (the s4 table only sees Caliban-class
 * monsters and the rare fallbacks), so one monster never moves between the two.
 *
 * Ordering (see the report): within one enemy the order of its own reads,
 * writes and service calls is today's except that queued services run after
 * the enemy's whole step (none of them is read back by the step: cm_precheck
 * sends the frames where one would be to the serial path). Between enemies,
 * and between an enemy and RunningTick subscribers registered after it, a
 * service one enemy triggers (alert broadcast, messages) is seen by another
 * enemy one substep later than in the game's order.
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <psprecomp/mem.h>
#include <psp2/kernel/processmgr.h>
#include "../monster/sho_monster_io.h"
#include "../jobs/sho_jobs.h"
#include "chars_mc.h"

/* Injected next to ai_director.inc by the integration patch: 1 = the native
 * navmesh answers sho_aidir_nav_move (aid_on() && aid_nav_current()). */
int sho_aidir_nav_ready(void) __attribute__((weak));

#define CM_OBJ   0x2C80u   /* bytes of the enemy object E (C4_RAW enemy size) */
#define CM_QCAP  40u
#define CM_MAX   48u

enum {   /* queued services */
    Q_PARAM_BOOL = 1, Q_PARAM_FLOAT, Q_PARAM_INT, Q_ANIM_EVENT, Q_FRAME_DIRTY, Q_GRAB_ALIGN, Q_DAMAGE,
    Q_CAPS_STEP, Q_CAPS_MASK, Q_ATT_RESTART, Q_ATT_EVENT, Q_MATERIAL, Q_COMBAT, Q_DROP_PROP, Q_RELEASE,
    Q_VISIBLE, Q_POST_STEP, Q_BODY_ENABLE, Q_BODY_GLOW, Q_FX_DEATH, Q_FX_CLASS_DEATH, Q_BODY_ACTIVE,
    Q_LIGHT, Q_AI_REG, Q_AI_UNREG, Q_AI_AWARE_RESET, Q_MSG_POST, Q_MSG_ALERT, Q_PLACE_FRAME
};
enum {   /* serial reasons (sho_chars_mc_stats.why) */
    CM_WHY_FORCED, CM_WHY_LIFE, CM_WHY_CTL_OFF, CM_WHY_GRAB, CM_WHY_ALIGN, CM_WHY_DAMAGE, CM_WHY_SCRIPTED,
    CM_WHY_PLACE, CM_WHY_NAV, CM_WHY_WCOL, CM_WHY_JOBS
};

typedef struct { uint8_t op; uint32_t chr, u[3]; float f[4]; } cm_cmd;
struct mon_s;
typedef struct {
    uint32_t C, E; float dt;
    struct mon_s *m;
    int par;
    uint32_t nq; cm_cmd q[CM_QCAP];
    uint32_t overflow;
} cm_item;

/* Parallel mode is the whole parallel phase: the game thread sets cm_phase
 * before sho_jobs_run and clears it after (the batch publication orders it for
 * the workers); every thread in the phase runs items only. The memory
 * accessors test this plain flag; only a queued service needs the item, from
 * thread-local cm_cur (emutls on the Vita: one lookup per queued service, not
 * per memory access). */
static volatile int cm_phase;
static _Thread_local cm_item *cm_cur;
static volatile uint32_t cm_viol_n;   /* a service with an answer reached in the phase (cm_precheck missed it) or an unmapped address */
static inline void cm_viol(void){ __atomic_add_fetch(&cm_viol_n, 1u, __ATOMIC_RELAXED); }

/* ---- host view of guest memory (resolved once, on the game thread) ---- */
static uint8_t *cm_ram, *cm_mod;
static uint32_t cm_ram_size, cm_mod_base, cm_mod_size;
static void cm_map_init(void){
    psp_mem_module_region(&cm_mod_base, &cm_mod_size);
    cm_mod = cm_mod_size ? (uint8_t *)psp_mem_ptr(cm_mod_base, 1) : NULL;
    if (!cm_mod) cm_mod_size = 0;
    cm_ram_size = psp_mem_mapped_span(PSP_RAM_BASE);
    cm_ram = cm_ram_size ? (uint8_t *)psp_mem_ptr(PSP_RAM_BASE, 1) : NULL;
    if (!cm_ram) cm_ram_size = 0;
}
/* Same order as the runtime's resolver: the module image first, then RAM. */
static inline uint8_t *cm_host(uint32_t a, uint32_t n){
    a &= PSP_ADDR_MASK;
    {   const uint32_t o = a - cm_mod_base;
        if (o < cm_mod_size) return n <= cm_mod_size - o ? cm_mod + o : NULL; }
    {   const uint32_t o = a - PSP_RAM_BASE;
        if (o < cm_ram_size && n <= cm_ram_size - o) return cm_ram + o; }
    return NULL;
}
#define CM_RD(T, name, real) static inline T name(uint32_t a){ \
    if (!cm_phase) return real(a); \
    const uint8_t *p = cm_host(a, sizeof(T)); \
    if (!p) { cm_viol(); return real(a); } \
    T v; memcpy(&v, p, sizeof v); return v; }
CM_RD(uint32_t, cm_r32, (psp_read32))
CM_RD(uint16_t, cm_r16, (psp_read16))
CM_RD(uint8_t,  cm_r8,  (psp_read8))
CM_RD(float,    cm_rf,  (psp_read_f32))
#define CM_WR(T, name, real) static inline void name(uint32_t a, T v){ \
    if (!cm_phase) { real(a, v); return; } \
    uint8_t *p = cm_host(a, sizeof(T)); \
    if (!p) { cm_viol(); return; } \
    memcpy(p, &v, sizeof v); }   /* stamped at apply: cm_mark_item */
CM_WR(uint32_t, cm_w32, (psp_write32))
CM_WR(uint8_t,  cm_w8,  (psp_write8))
CM_WR(float,    cm_wf,  (psp_write_f32))
static inline sho_v3 cm_rv(uint32_t a){ sho_v3 v = { cm_rf(a), cm_rf(a + 4u), cm_rf(a + 8u) }; return v; }
static inline void cm_wv(uint32_t a, sho_v3 v){ cm_wf(a, v.x); cm_wf(a + 4u, v.y); cm_wf(a + 8u, v.z); }

/* ---- the queue ---- */
static cm_cmd *cm_q(uint8_t op, uint32_t chr){
    cm_item *it = cm_cur;
    if (it->nq >= CM_QCAP) { it->overflow++; return NULL; }
    cm_cmd *c = &it->q[it->nq++];
    memset(c, 0, sizeof *c);
    c->op = op; c->chr = chr;
    return c;
}
static void cm_q0(uint8_t op, uint32_t chr){ (void)cm_q(op, chr); }
static void cm_q1(uint8_t op, uint32_t chr, uint32_t u0){ cm_cmd *c = cm_q(op, chr); if (c) c->u[0] = u0; }
static void cm_q2(uint8_t op, uint32_t chr, uint32_t u0, uint32_t u1){ cm_cmd *c = cm_q(op, chr); if (c) { c->u[0] = u0; c->u[1] = u1; } }
static void cm_qf(uint8_t op, uint32_t chr, float f0){ cm_cmd *c = cm_q(op, chr); if (c) c->f[0] = f0; }
static void cm_qv(uint8_t op, uint32_t chr, uint32_t u0, sho_v3 v, float w){
    cm_cmd *c = cm_q(op, chr);
    if (c) { c->u[0] = u0; c->f[0] = v.x; c->f[1] = v.y; c->f[2] = v.z; c->f[3] = w; }
}

/* ---- this file's side of the boundary (declared before the copy) ---- */
static void cm_anim_param_bool(uint32_t chr, uint32_t param, int value);
static void cm_anim_param_float(uint32_t chr, uint32_t param, float value);
static void cm_anim_param_int(uint32_t chr, uint32_t param, int32_t value);
static void cm_anim_event(uint32_t chr, uint32_t id, sho_v3 at);
static void cm_anim_stop(uint32_t chr);
static void cm_anim_set_playing(uint32_t chr, int playing);
static void cm_anim_settle_dead(uint32_t chr, uint32_t state_name);
static uint32_t cm_anim_bone_matrix(uint32_t chr, int32_t bone_id);
static void cm_anim_frame_dirty(uint32_t chr);
static void cm_anim_state_get(uint32_t chr, int32_t index, sho_anim_state *s);
static void cm_anim_clock_get(uint32_t chr, sho_anim_clock *c);
static int cm_anim_window(uint32_t chr, float time);
static void cm_char_frame_get(uint32_t chr, sho_frame *f);
static void cm_char_frame_put(uint32_t chr, const sho_frame *f);
static void cm_char_place_frame(uint32_t chr, const sho_frame *f);
static uint32_t cm_char_body_instance(uint32_t chr);
static void cm_body_set_velocity(uint32_t inst, sho_v3 v);
static uint32_t cm_world_collision(void);
static int cm_world_segment(uint32_t world, sho_v3 a, sho_v3 b, sho_v3 *hit, sho_v3 *normal);
static void cm_nav_move(uint32_t mon, sho_v3 *pos);
static int cm_char_grab_start(uint32_t chr);
static void cm_char_grab_align(uint32_t chr);
static void cm_char_damage_apply(uint32_t chr, float amount);
static void cm_char_capsules_step(uint32_t chr);
static void cm_char_capsules_mask(uint32_t chr, uint32_t mask);
static void cm_char_scripted_step(uint32_t chr, float dt);
static void cm_char_attachments_restart(uint32_t chr);
static void cm_char_attachment_event(uint32_t chr, uint32_t rec);
static void cm_char_material_anim_step(uint32_t chr, float dt);
static void cm_charctl_step(uint32_t chr, float dt);
static sho_v3 cm_char_pos(uint32_t chr);
static sho_v3 cm_char_fwd(uint32_t chr);
static sho_v3 cm_char_right(uint32_t chr);
static void cm_char_place(uint32_t chr, uint32_t xform);
static float cm_char_radius(uint32_t chr);
static void cm_char_combat(uint32_t chr, int on);
static void cm_char_drop_prop(uint32_t chr);
static void cm_char_release(uint32_t chr, int release_held_prop);
static void cm_char_visible(uint32_t chr, uint32_t clump, int on);
static void cm_char_post_step(uint32_t chr, float dt);
static void cm_char_body_enable(uint32_t chr);
static void cm_char_body_glow(uint32_t chr, int bright);
static void cm_fx_death(sho_v3 at, sho_v3 dir);
static void cm_fx_class_death(uint32_t mon, int which);
static void cm_char_body_active(uint32_t chr, int on);
static void cm_char_light(uint32_t chr, int on);
static void cm_ai_register(uint32_t mon);
static void cm_ai_unregister(uint32_t mon);
static void cm_ai_awareness_reset(uint32_t mon);
static uint32_t cm_player(void);
static int cm_player_busy(uint32_t player);
static void cm_msg_post(uint32_t msg, uint32_t arg);
static void cm_msg_alert(sho_v3 at, float radius);
static int32_t cm_ai_awareness_level(void);

/* ---- the s4 brain and controller, compiled again onto this boundary ---- */
#define psp_read32(a) cm_r32(a)
#define psp_read16(a) cm_r16(a)
#define psp_read8(a) cm_r8(a)
#define psp_read_f32(a) cm_rf(a)
#define psp_write32(a, v) cm_w32((a), (v))
#define psp_write8(a, v) cm_w8((a), (v))
#define psp_write_f32(a, v) cm_wf((a), (v))
#define sho_anim_param_bool cm_anim_param_bool
#define sho_anim_param_float cm_anim_param_float
#define sho_anim_param_int cm_anim_param_int
#define sho_anim_event cm_anim_event
#define sho_anim_stop cm_anim_stop
#define sho_anim_set_playing cm_anim_set_playing
#define sho_anim_settle_dead cm_anim_settle_dead
#define sho_anim_bone_matrix cm_anim_bone_matrix
#define sho_anim_frame_dirty cm_anim_frame_dirty
#define sho_anim_state_get cm_anim_state_get
#define sho_anim_clock_get cm_anim_clock_get
#define sho_anim_window cm_anim_window
#define sho_char_frame_get cm_char_frame_get
#define sho_char_frame_put cm_char_frame_put
#define sho_char_place_frame cm_char_place_frame
#define sho_char_body_instance cm_char_body_instance
#define sho_body_set_velocity cm_body_set_velocity
#define sho_world_collision cm_world_collision
#define sho_world_segment cm_world_segment
#define sho_nav_move cm_nav_move
#define sho_char_grab_start cm_char_grab_start
#define sho_char_grab_align cm_char_grab_align
#define sho_char_damage_apply cm_char_damage_apply
#define sho_char_capsules_step cm_char_capsules_step
#define sho_char_capsules_mask cm_char_capsules_mask
#define sho_char_scripted_step cm_char_scripted_step
#define sho_char_attachments_restart cm_char_attachments_restart
#define sho_char_attachment_event cm_char_attachment_event
#define sho_char_material_anim_step cm_char_material_anim_step
#define sho_charctl_step cm_charctl_step
#define sho_char_pos cm_char_pos
#define sho_char_fwd cm_char_fwd
#define sho_char_right cm_char_right
#define sho_char_place cm_char_place
#define sho_char_radius cm_char_radius
#define sho_char_combat cm_char_combat
#define sho_char_drop_prop cm_char_drop_prop
#define sho_char_release cm_char_release
#define sho_char_visible cm_char_visible
#define sho_char_post_step cm_char_post_step
#define sho_char_body_enable cm_char_body_enable
#define sho_char_body_glow cm_char_body_glow
#define sho_fx_death cm_fx_death
#define sho_fx_class_death cm_fx_class_death
#define sho_char_body_active cm_char_body_active
#define sho_char_light cm_char_light
#define sho_ai_register cm_ai_register
#define sho_ai_unregister cm_ai_unregister
#define sho_ai_awareness_reset cm_ai_awareness_reset
#define sho_player cm_player
#define sho_player_busy cm_player_busy
#define sho_msg_post cm_msg_post
#define sho_msg_alert cm_msg_alert
#define sho_ai_awareness_level cm_ai_awareness_level
/* the copy's own counters and its (unused) guest-register entry sho_mon_tick */
#define sho_mon_guest_calls cm_copy_mon_guest_calls
#define sho_cc_guest_calls cm_copy_cc_guest_calls
#define sho_mon_io_calls cm_copy_mon_io_calls
static uint64_t cm_copy_mon_io_calls;
static uint32_t cm_reg_a0, cm_reg_sp, cm_reg_ra;
static struct { float f[32]; } cm_fpu;
#define r_a0 cm_reg_a0
#define r_sp cm_reg_sp
#define r_ra cm_reg_ra
#define psp_cpu cm_fpu
#include "../monster/charctl_native.inc"
#include "../monster/monster_native.inc"
#undef psp_read32
#undef psp_read16
#undef psp_read8
#undef psp_read_f32
#undef psp_write32
#undef psp_write8
#undef psp_write_f32
#undef sho_anim_param_bool
#undef sho_anim_param_float
#undef sho_anim_param_int
#undef sho_anim_event
#undef sho_anim_stop
#undef sho_anim_set_playing
#undef sho_anim_settle_dead
#undef sho_anim_bone_matrix
#undef sho_anim_frame_dirty
#undef sho_anim_state_get
#undef sho_anim_clock_get
#undef sho_anim_window
#undef sho_char_frame_get
#undef sho_char_frame_put
#undef sho_char_place_frame
#undef sho_char_body_instance
#undef sho_body_set_velocity
#undef sho_world_collision
#undef sho_world_segment
#undef sho_nav_move
#undef sho_char_grab_start
#undef sho_char_grab_align
#undef sho_char_damage_apply
#undef sho_char_capsules_step
#undef sho_char_capsules_mask
#undef sho_char_scripted_step
#undef sho_char_attachments_restart
#undef sho_char_attachment_event
#undef sho_char_material_anim_step
#undef sho_charctl_step
#undef sho_char_pos
#undef sho_char_fwd
#undef sho_char_right
#undef sho_char_place
#undef sho_char_radius
#undef sho_char_combat
#undef sho_char_drop_prop
#undef sho_char_release
#undef sho_char_visible
#undef sho_char_post_step
#undef sho_char_body_enable
#undef sho_char_body_glow
#undef sho_fx_death
#undef sho_fx_class_death
#undef sho_char_body_active
#undef sho_char_light
#undef sho_ai_register
#undef sho_ai_unregister
#undef sho_ai_awareness_reset
#undef sho_player
#undef sho_player_busy
#undef sho_msg_post
#undef sho_msg_alert
#undef sho_ai_awareness_level
#undef r_a0
#undef r_sp
#undef r_ra
#undef psp_cpu
#undef sho_mon_guest_calls
#undef sho_cc_guest_calls
#undef sho_mon_io_calls

/* ---- the boundary: direct mode = the game's adapters, parallel = native or queued ---- */
static int cm_player_busy_value;   /* gathered once per flush when an item is stunned */

static void cm_anim_param_bool(uint32_t chr, uint32_t param, int value){
    if (!cm_phase) { sho_anim_param_bool(chr, param, value); return; }
    const uint32_t slot = cm_r32(param + 4u);
    if (slot) { cm_w32(slot + 4u, (uint32_t)value & 0xFFu); return; }
    cm_q2(Q_PARAM_BOOL, chr, param, (uint32_t)value);   /* first write resolves the slot (088A5454) */
}
static void cm_anim_param_float(uint32_t chr, uint32_t param, float value){
    if (!cm_phase) { sho_anim_param_float(chr, param, value); return; }
    const uint32_t slot = cm_r32(param + 4u);
    if (slot) { cm_wf(slot + 4u, value); return; }
    cm_cmd *c = cm_q(Q_PARAM_FLOAT, chr); if (c) { c->u[0] = param; c->f[0] = value; }
}
static void cm_anim_param_int(uint32_t chr, uint32_t param, int32_t value){
    if (!cm_phase) { sho_anim_param_int(chr, param, value); return; }
    const uint32_t slot = cm_r32(param + 4u);
    if (slot) { cm_w32(slot + 4u, (uint32_t)value); return; }
    cm_q2(Q_PARAM_INT, chr, param, (uint32_t)value);
}
static void cm_anim_event(uint32_t chr, uint32_t id, sho_v3 at){
    if (!cm_phase) { sho_anim_event(chr, id, at); return; }
    cm_qv(Q_ANIM_EVENT, chr, id, at, 0.0f);
}
static void cm_anim_stop(uint32_t chr){
    if (!cm_phase) { sho_anim_stop(chr); return; }
    static const uint16_t f[] = { 0x198, 0x1B0, 0x1B4, 0x1B8, 0x1C0, 0x1C4, 0x1C8 };
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) cm_w32(chr + f[i], 0);
}
static void cm_anim_set_playing(uint32_t chr, int playing){
    if (!cm_phase) { sho_anim_set_playing(chr, playing); return; }
    cm_w32(chr + 0x198u, (uint32_t)playing);
}
static void cm_anim_settle_dead(uint32_t chr, uint32_t state_name){
    if (!cm_phase) { sho_anim_settle_dead(chr, state_name); return; }
    cm_viol();   /* spawn frames are serial (cm_precheck) */
}
static uint32_t cm_anim_bone_matrix(uint32_t chr, int32_t bone_id){
    if (!cm_phase) return sho_anim_bone_matrix(chr, bone_id);
    cm_viol();   /* spawn frames are serial */
    return 0;
}
static void cm_anim_frame_dirty(uint32_t chr){
    if (!cm_phase) { sho_anim_frame_dirty(chr); return; }
    cm_q0(Q_FRAME_DIRTY, chr);   /* links the frame into the world's dirty list: shared */
}
static void cm_anim_state_get(uint32_t chr, int32_t index, sho_anim_state *s){
    if (!cm_phase) { sho_anim_state_get(chr, index, s); return; }
    const uint32_t g = chr + 0x2B8u, def = cm_r32(g + 0x804u);
    const int32_t cur = (int32_t)cm_r32(g + 0x80Cu);
    if (index < 0) index = cur;
    const uint32_t st = cm_r32(def + 8u) + (uint32_t)index * 0x98u;
    s->def = def; s->index = index;
    s->flags = cm_r32(st + 0x24u);
    s->loco.x = cm_rf(st + 0x60u); s->loco.y = cm_rf(st + 0x64u); s->loco.z = cm_rf(st + 0x5Cu);
    s->name = st + 4u;
    const uint32_t ev = cm_r32(g + 0x84Cu);
    s->event = ev ? cm_r32(ev + (uint32_t)index * 4u) : 0u;
    s->event_time = s->event ? cm_rf(s->event + 4u) : 0.0f;
}
static void cm_anim_clock_get(uint32_t chr, sho_anim_clock *c){
    if (!cm_phase) { sho_anim_clock_get(chr, c); return; }
    const uint32_t a = cm_r32(chr + 0x168u), clip = cm_r32(a);
    c->time = cm_rf(a + 4u);
    c->length = clip ? cm_rf(clip + 0xCu) : 0.0f;
    c->blend_active = cm_r32(chr + 0xE4u) != 0 && cm_r8(chr + 0x255u) != 0;
    c->time_blend = c->blend_active ? cm_rf(cm_r32(chr + 0x16Cu) + 4u) : 0.0f;
    c->blending = (int32_t)cm_r32(chr + 0x174u) != -1;
}
static int cm_anim_window(uint32_t chr, float time){
    if (!cm_phase) return sho_anim_window(chr, time);
    const uint32_t g = chr + 0x2B8u;
    const uint32_t st = cm_r32(cm_r32(g + 0x804u) + 8u) + cm_r32(g + 0x80Cu) * 0x98u;
    const int32_t n = (int32_t)cm_r32(st + 0x74u);
    const uint32_t w = cm_r32(st + 0x8Cu);
    const float lead = cm_rf(g + 0x814u);
    for (int32_t i = 0; i < n; i++) {
        const uint32_t r = w + 12u * (uint32_t)i;
        if (cm_rf(r) <= time + lead && time < cm_rf(r + 4u)) { cm_w32(g + 0x830u, (uint32_t)i); return 1; }
    }
    return 0;
}
static void cm_char_frame_get(uint32_t chr, sho_frame *f){
    if (!cm_phase) { sho_char_frame_get(chr, f); return; }
    const uint32_t m = cm_r32(chr + 0x38u) + 0x10u;
    f->right = cm_rv(m); f->flags = cm_r32(m + 0xCu);
    f->up = cm_rv(m + 0x10u); f->at = cm_rv(m + 0x20u); f->pos = cm_rv(m + 0x30u);
}
static void cm_char_frame_put(uint32_t chr, const sho_frame *f){
    if (!cm_phase) { sho_char_frame_put(chr, f); return; }
    const uint32_t m = cm_r32(chr + 0x38u) + 0x10u;
    cm_wv(m, f->right); cm_w32(m + 0xCu, f->flags);
    cm_wv(m + 0x10u, f->up); cm_wv(m + 0x20u, f->at);
}
static void cm_char_place_frame(uint32_t chr, const sho_frame *f){
    if (!cm_phase) { sho_char_place_frame(chr, f); return; }
    cm_viol();   /* "clip moves the body" frames are serial: the step reads the result */
    (void)f;
}
static uint32_t cm_char_body_instance(uint32_t chr){
    if (!cm_phase) return sho_char_body_instance(chr);
    const uint32_t body = cm_r32(chr + 0xB90u);
    if (!body) return 0;
    return cm_r32(cm_r32(cm_r32(body + 0x4Cu) + 0x10u) + 4u);
}
static void cm_body_set_velocity(uint32_t inst, sho_v3 v){
    if (!cm_phase) { sho_body_set_velocity(inst, v); return; }
    const uint32_t rows = cm_r32(cm_r32(cm_r32(inst) + 0x10u) + 8u);
    cm_wv(rows + cm_r32(inst + 4u) * 0x20u, v);   /* this body's own row */
}
static uint32_t cm_world_collision(void){
    if (!cm_phase) return sho_world_collision();
    const uint32_t lvl = cm_r32(cm_r32(0x089EF088u) + 0xCu);
    return lvl ? cm_r32(lvl + 0x78u) : 0u;
}
static int cm_world_segment(uint32_t world, sho_v3 a, sho_v3 b, sho_v3 *hit, sho_v3 *normal){
    if (!cm_phase) return sho_world_segment(world, a, b, hit, normal);
    /* the host mesh query holds its own lock (world_collision.inc wcol_lock) */
    float p0[3] = { a.x, a.y, a.z }, p1[3] = { b.x, b.y, b.z }, q[3], n[3];
    const int r = sho_wcol_segment_host ? sho_wcol_segment_host(world, p0, p1, q, n) : -1;
    if (r < 0) { cm_viol(); return 0; }
    if (r) { hit->x = q[0]; hit->y = q[1]; hit->z = q[2]; normal->x = n[0]; normal->y = n[1]; normal->z = n[2]; }
    return r;
}
static volatile int cm_nav_lock;
static void cm_nav_move(uint32_t mon, sho_v3 *pos){
    if (!cm_phase) { sho_nav_move(mon, pos); return; }
    /* The native walk changes this monster's agent and the per-triangle
     * occupancy counters (+0x2E) shared by all: one walker at a time. The
     * counters only add and subtract, so the order between monsters does not
     * change their values; the walk does not read them (navmesh.inc). */
    while (__sync_lock_test_and_set(&cm_nav_lock, 1)) { }
    const int r = sho_aidir_nav_move(mon, pos);
    __sync_lock_release(&cm_nav_lock);
    if (!r) cm_viol();
}
static int cm_char_grab_start(uint32_t chr){
    if (!cm_phase) return sho_char_grab_start(chr);
    cm_viol();   /* GrabStart frames are serial */
    return 0;
}
static void cm_char_grab_align(uint32_t chr){ if (!cm_phase) { sho_char_grab_align(chr); return; } cm_q0(Q_GRAB_ALIGN, chr); }
static void cm_char_damage_apply(uint32_t chr, float amount){ if (!cm_phase) { sho_char_damage_apply(chr, amount); return; } cm_viol(); cm_qf(Q_DAMAGE, chr, amount); }
static void cm_char_capsules_step(uint32_t chr){ if (!cm_phase) { sho_char_capsules_step(chr); return; } cm_q0(Q_CAPS_STEP, chr); }
static void cm_char_capsules_mask(uint32_t chr, uint32_t mask){ if (!cm_phase) { sho_char_capsules_mask(chr, mask); return; } cm_q1(Q_CAPS_MASK, chr, mask); }
static void cm_char_scripted_step(uint32_t chr, float dt){ if (!cm_phase) { sho_char_scripted_step(chr, dt); return; } cm_viol(); (void)dt; }
static void cm_char_attachments_restart(uint32_t chr){ if (!cm_phase) { sho_char_attachments_restart(chr); return; } cm_q0(Q_ATT_RESTART, chr); }
static void cm_char_attachment_event(uint32_t chr, uint32_t rec){ if (!cm_phase) { sho_char_attachment_event(chr, rec); return; } cm_q1(Q_ATT_EVENT, chr, rec); }
static void cm_char_material_anim_step(uint32_t chr, float dt){ if (!cm_phase) { sho_char_material_anim_step(chr, dt); return; } cm_qf(Q_MATERIAL, chr, dt); }
static void cm_charctl_step(uint32_t chr, float dt){ if (!cm_phase) { sho_charctl_step(chr, dt); return; } cm_viol(); (void)dt; }
static sho_v3 cm_char_pos(uint32_t chr){ return cm_phase ? cm_rv(cm_r32(chr + 0x38u) + 0x40u) : sho_char_pos(chr); }
static sho_v3 cm_char_fwd(uint32_t chr){ return cm_phase ? cm_rv(cm_r32(chr + 0x38u) + 0x30u) : sho_char_fwd(chr); }
static sho_v3 cm_char_right(uint32_t chr){ return cm_phase ? cm_rv(cm_r32(chr + 0x38u) + 0x10u) : sho_char_right(chr); }
static void cm_char_place(uint32_t chr, uint32_t xform){ if (!cm_phase) { sho_char_place(chr, xform); return; } cm_viol(); }
static float cm_char_radius(uint32_t chr){
    if (!cm_phase) return sho_char_radius(chr);
    const uint32_t body = cm_r32(chr + 0xB90u);
    if (!body) return 0.0f;
    return cm_rf(cm_r32(cm_r32(cm_r32(body + 0x4Cu) + 0x10u)) + 0x4Cu);
}
static void cm_char_combat(uint32_t chr, int on){ if (!cm_phase) { sho_char_combat(chr, on); return; } cm_q1(Q_COMBAT, chr, (uint32_t)on); }
static void cm_char_drop_prop(uint32_t chr){ if (!cm_phase) { sho_char_drop_prop(chr); return; } cm_q0(Q_DROP_PROP, chr); }
static void cm_char_release(uint32_t chr, int held){ if (!cm_phase) { sho_char_release(chr, held); return; } cm_q1(Q_RELEASE, chr, (uint32_t)held); }
static void cm_char_visible(uint32_t chr, uint32_t clump, int on){ if (!cm_phase) { sho_char_visible(chr, clump, on); return; } cm_q2(Q_VISIBLE, chr, clump, (uint32_t)on); }
static void cm_char_post_step(uint32_t chr, float dt){ if (!cm_phase) { sho_char_post_step(chr, dt); return; } cm_qf(Q_POST_STEP, chr, dt); }
static void cm_char_body_enable(uint32_t chr){ if (!cm_phase) { sho_char_body_enable(chr); return; } cm_q0(Q_BODY_ENABLE, chr); }
static void cm_char_body_glow(uint32_t chr, int bright){ if (!cm_phase) { sho_char_body_glow(chr, bright); return; } cm_q1(Q_BODY_GLOW, chr, (uint32_t)bright); }
static void cm_fx_death(sho_v3 at, sho_v3 dir){
    if (!cm_phase) { sho_fx_death(at, dir); return; }
    cm_cmd *c = cm_q(Q_FX_DEATH, 0);
    if (c) { c->f[0] = at.x; c->f[1] = at.y; c->f[2] = at.z; c->u[0] = 0; memcpy(&c->u[1], &dir.x, 4); memcpy(&c->u[2], &dir.y, 4); c->f[3] = dir.z; }
}
static void cm_fx_class_death(uint32_t mon, int which){ if (!cm_phase) { sho_fx_class_death(mon, which); return; } cm_q1(Q_FX_CLASS_DEATH, mon, (uint32_t)which); }
static void cm_char_body_active(uint32_t chr, int on){ if (!cm_phase) { sho_char_body_active(chr, on); return; } cm_q1(Q_BODY_ACTIVE, chr, (uint32_t)on); }
static void cm_char_light(uint32_t chr, int on){ if (!cm_phase) { sho_char_light(chr, on); return; } cm_q1(Q_LIGHT, chr, (uint32_t)on); }
static void cm_ai_register(uint32_t mon){ if (!cm_phase) { sho_ai_register(mon); return; } cm_q0(Q_AI_REG, mon); }
static void cm_ai_unregister(uint32_t mon){ if (!cm_phase) { sho_ai_unregister(mon); return; } cm_q0(Q_AI_UNREG, mon); }
static void cm_ai_awareness_reset(uint32_t mon){ if (!cm_phase) { sho_ai_awareness_reset(mon); return; } cm_q0(Q_AI_AWARE_RESET, mon); }
static uint32_t cm_player(void){ return cm_phase ? cm_r32(0x08D8BF40u + 0x14u) : sho_player(); }
static int cm_player_busy(uint32_t player){ return cm_phase ? cm_player_busy_value : sho_player_busy(player); }
static void cm_msg_post(uint32_t msg, uint32_t arg){ if (!cm_phase) { sho_msg_post(msg, arg); return; } cm_q2(Q_MSG_POST, 0, msg, arg); }
static void cm_msg_alert(sho_v3 at, float radius){ if (!cm_phase) { sho_msg_alert(at, radius); return; } cm_qv(Q_MSG_ALERT, 0, 0, at, radius); }
static int32_t cm_ai_awareness_level(void){ return cm_phase ? (int32_t)cm_r32(cm_r32(0x089EFDA8u) + 0x474u) : sho_ai_awareness_level(); }

/* Apply one queued service through the game's adapter (game thread). */
static void cm_apply_cmd(const cm_cmd *c){
    const sho_v3 v = { c->f[0], c->f[1], c->f[2] };
    switch (c->op) {
    case Q_PARAM_BOOL: sho_anim_param_bool(c->chr, c->u[0], (int)c->u[1]); break;
    case Q_PARAM_FLOAT: sho_anim_param_float(c->chr, c->u[0], c->f[0]); break;
    case Q_PARAM_INT: sho_anim_param_int(c->chr, c->u[0], (int32_t)c->u[1]); break;
    case Q_ANIM_EVENT: sho_anim_event(c->chr, c->u[0], v); break;
    case Q_FRAME_DIRTY: sho_anim_frame_dirty(c->chr); break;
    case Q_GRAB_ALIGN: sho_char_grab_align(c->chr); break;
    case Q_DAMAGE: sho_char_damage_apply(c->chr, c->f[0]); break;
    case Q_CAPS_STEP: sho_char_capsules_step(c->chr); break;
    case Q_CAPS_MASK: sho_char_capsules_mask(c->chr, c->u[0]); break;
    case Q_ATT_RESTART: sho_char_attachments_restart(c->chr); break;
    case Q_ATT_EVENT: sho_char_attachment_event(c->chr, c->u[0]); break;
    case Q_MATERIAL: sho_char_material_anim_step(c->chr, c->f[0]); break;
    case Q_COMBAT: sho_char_combat(c->chr, (int)c->u[0]); break;
    case Q_DROP_PROP: sho_char_drop_prop(c->chr); break;
    case Q_RELEASE: sho_char_release(c->chr, (int)c->u[0]); break;
    case Q_VISIBLE: sho_char_visible(c->chr, c->u[0], (int)c->u[1]); break;
    case Q_POST_STEP: sho_char_post_step(c->chr, c->f[0]); break;
    case Q_BODY_ENABLE: sho_char_body_enable(c->chr); break;
    case Q_BODY_GLOW: sho_char_body_glow(c->chr, (int)c->u[0]); break;
    case Q_FX_DEATH: { sho_v3 d; memcpy(&d.x, &c->u[1], 4); memcpy(&d.y, &c->u[2], 4); d.z = c->f[3]; sho_fx_death(v, d); } break;
    case Q_FX_CLASS_DEATH: sho_fx_class_death(c->chr, (int)c->u[0]); break;
    case Q_BODY_ACTIVE: sho_char_body_active(c->chr, (int)c->u[0]); break;
    case Q_LIGHT: sho_char_light(c->chr, (int)c->u[0]); break;
    case Q_AI_REG: sho_ai_register(c->chr); break;
    case Q_AI_UNREG: sho_ai_unregister(c->chr); break;
    case Q_AI_AWARE_RESET: sho_ai_awareness_reset(c->chr); break;
    case Q_MSG_POST: sho_msg_post(c->u[0], c->u[1]); break;
    case Q_MSG_ALERT: sho_msg_alert(v, c->f[3]); break;
    default: break;
    }
}

/* ---- gather / parallel / apply ---- */
sho_chars_mc_stats_t sho_chars_mc_stats;
int sho_chars_mc_force_serial;
static int cm_enabled = -1;
static cm_item cm_items[CM_MAX];
static cm_item *cm_par[CM_MAX];
static unsigned cm_n;

static int cm_on(void){
    if (cm_enabled < 0) {
        const char *e = getenv("SHO_CHARS_MC"), *m = getenv("SHO_MONSTER_NATIVE");
        cm_enabled = !(e && e[0] == '0') && !(m && m[0] == '0');
        cm_map_init();
        fprintf(stderr, "CHARS_MC on=%d ram=%u module=%08X+%u\n", cm_enabled, (unsigned)cm_ram_size, (unsigned)cm_mod_base, (unsigned)cm_mod_size);
        (void)cc_on();   /* the copy's controller switch, read here: never inside a monster's first step (nurse1) */
    }
    return cm_enabled;
}

/* Can enemy C take this frame's step without an answer from guest code?
 * The conditions are the branches of mon_tick / cc_step that call a service
 * whose result (or whose writes) the same step reads afterwards. */
static int cm_wcol_state;   /* per flush: -2 unknown, -1 host mesh unavailable, else ok */
static int cm_precheck(cm_item *it){
    const uint32_t C = it->C, E = it->E;
    if (sho_chars_mc_force_serial) return CM_WHY_FORCED;
    if (psp_read32(C + 0xEA4u) != 2u || psp_read32(C + 0xEA8u) != 2u) return CM_WHY_LIFE;   /* spawn, death, gone, transitions */
    if (!cc_on()) return CM_WHY_CTL_OFF;
    {   sho_anim_state st;
        sho_anim_state_get(C, -1, &st);
        static const char want[] = "GrabStart";
        int is = 1;
        for (uint32_t i = 0; i < sizeof want; i++) if (psp_read8(st.name + i) != (uint8_t)want[i]) { is = 0; break; }
        if (is) return CM_WHY_GRAB; }
    if (psp_read32(C + 0x13F4u)) return CM_WHY_ALIGN;
    {   const float t = psp_read_f32(C + 0xB5Cu);
        if (t > 0.0f && t - it->dt <= 0.0f) return CM_WHY_DAMAGE; }   /* the hit lands this step: health changes mid-step */
    if (psp_read8(C + 0xC0Eu)) return CM_WHY_SCRIPTED;
    {   const uint32_t mode = psp_read32(C + 0x150u);
        if (!psp_read8(mode + 0x2Eu) && psp_read8(mode + 0x2Du)) return CM_WHY_PLACE; }
    const int moving = psp_read32(C + 0xB90u) && psp_read8(C + 0xC43u);
    if (moving && !(sho_aidir_nav_ready && sho_aidir_nav_ready())) return CM_WHY_NAV;
    if (moving && psp_read8(C + 0x139Bu) && sho_char_body_instance(C)) {
        if (cm_wcol_state == -2) {
            const uint32_t W = sho_world_collision();
            float p[3] = { 0, 0, 0 }, q[3], n[3];
            cm_wcol_state = !W ? 0 : (sho_wcol_segment_host && sho_wcol_segment_host(W, p, p, q, n) >= 0) ? 1 : -1;
        }
        if (cm_wcol_state < 0) return CM_WHY_WCOL;
    }
    (void)E;
    return -1;
}

/* The write stamps of what a parallel step can have written (the runtime's
 * psp_write* stamp every store; the phase stores through host pointers):
 * the enemy object (its controller fields, graph inputs and slots, AI and
 * brain fields all lie in E .. E+0x2C80), the frame's matrix (axes and flags;
 * the position is the physics' and the placement's) and the body's velocity
 * row. Conservative: whole windows. The navmesh walk stamps its own stores. */
static void cm_mark_item(const cm_item *it){
    const uint32_t C = it->C;
    psp_mem_mark_write(it->E, CM_OBJ);
    const uint32_t frame = psp_read32(C + 0x38u);
    if (frame) psp_mem_mark_write(frame + 0x10u, 0x40u);
    const uint32_t inst = sho_char_body_instance(C);
    if (inst) {
        const uint32_t rows = psp_read32(psp_read32(psp_read32(inst) + 0x10u) + 8u);
        psp_mem_mark_write(rows + psp_read32(inst + 4u) * 0x20u, 12u);
    }
    sho_chars_mc_stats.spans_marked += 3;
}

static void cm_job(void *ctx, unsigned i){
    cm_item *it = ((cm_item **)ctx)[i];
    cm_cur = it;
    mon_tick((mon_t *)it->m, it->E, it->dt);
    cm_cur = NULL;
}

void sho_chars_mc_flush(void){
    if (!cm_n) return;
    sho_chars_mc_stats_t *S = &sho_chars_mc_stats;
    const unsigned n = cm_n;
    cm_n = 0;
    S->flushes++;
    cm_wcol_state = -2;
    /* 1. gather */
    unsigned np = 0;
    int need_busy = 0;
    for (unsigned i = 0; i < n; i++) {
        cm_item *it = &cm_items[i];
        it->nq = 0; it->overflow = 0;
        const int why = cm_precheck(it);
        it->par = why < 0;
        if (it->par) { cm_par[np++] = it; if (psp_read8(it->E + 0x2AA0u)) need_busy = 1; }
        else S->why[why]++;
    }
    if (need_busy) { const uint32_t p = sho_player(); cm_player_busy_value = p ? sho_player_busy(p) : 0; }
    /* 2. parallel */
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    const uint32_t viol0 = cm_viol_n;
    if (np) { sho_jobs_start(); cm_phase = 1; sho_jobs_run(cm_job, cm_par, np); cm_phase = 0; }
    S->violations += cm_viol_n - viol0;
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    /* 3. apply, in the game's order */
    for (unsigned i = 0; i < n; i++) {
        cm_item *it = &cm_items[i];
        S->items++;
        if (!it->par) { S->serial++; mon_tick((mon_t *)it->m, it->E, it->dt); continue; }
        S->par++;
        cm_mark_item(it);
        for (uint32_t k = 0; k < it->nq; k++) cm_apply_cmd(&it->q[k]);
        S->cmds += it->nq; S->overflow += it->overflow;
    }
    S->us_par += t1 - t0;
    S->us_apply += sceKernelGetProcessTimeWide() - t1;
    {   static uint64_t next;
        if (t0 >= next) {
            next = t0 + 10000000u;
            fprintf(stderr, "PERF CHARSMC on=%d flushes=%llu items=%llu par=%llu serial=%llu cmds=%llu viol=%llu ovf=%llu us_par=%llu us_apply=%llu "
                    "why=forced:%llu,life:%llu,ctl:%llu,grab:%llu,align:%llu,damage:%llu,script:%llu,place:%llu,nav:%llu,wcol:%llu\n",
                    cm_enabled, (unsigned long long)S->flushes, (unsigned long long)S->items, (unsigned long long)S->par,
                    (unsigned long long)S->serial, (unsigned long long)S->cmds, (unsigned long long)S->violations,
                    (unsigned long long)S->overflow, (unsigned long long)S->us_par,
                    (unsigned long long)S->us_apply, (unsigned long long)S->why[0], (unsigned long long)S->why[1],
                    (unsigned long long)S->why[2], (unsigned long long)S->why[3], (unsigned long long)S->why[4],
                    (unsigned long long)S->why[5], (unsigned long long)S->why[6], (unsigned long long)S->why[7],
                    (unsigned long long)S->why[8], (unsigned long long)S->why[9]);
        } }
}

void sho_chars_mc_reset(void){ memset(mon_tab, 0, sizeof mon_tab); cm_n = 0; }

int sho_chars_mc_defer(uint32_t C, float dt){
    if (!cm_on()) return 0;
    const uint32_t E = C - 0x30u;
    if (psp_read32(C + 0x3Cu) != MON_VT_ENEMY_CHAR || psp_read32(E + 0x2Cu) != MON_VT_ENEMY_MAIN || psp_read32(E + 0x74u) != MON_VT_ENEMY_AUX)
        return 0;   /* only CEnemyBehaviour; Caliban class keeps s4 (its fade in 08820018 follows the update in the same handler) */
    {   /* the debug / bench freezes of sho_mon_tick: the update is skipped */
        extern volatile int sho_debug_fight_mode __attribute__((weak));
        if (&sho_debug_fight_mode && (sho_debug_fight_mode == 3 || sho_debug_fight_mode == 5)) return 1;
        extern volatile int sho_bench_freeze __attribute__((weak));
        if (&sho_bench_freeze && sho_bench_freeze) return 1;
        extern volatile uint32_t sho_bench_frozen[4] __attribute__((weak));
        if (&sho_bench_frozen) for (int q = 0; q < 4; q++) if (sho_bench_frozen[q] == E) return 1;
    }
    for (unsigned i = 0; i < cm_n; i++) if (cm_items[i].C == C) { sho_chars_mc_flush(); break; }   /* a second tick before a flush */
    if (cm_n == CM_MAX) sho_chars_mc_flush();
    mon_t *m = mon_get(E, sceKernelGetProcessTimeWide());
    if (!m) return 0;
    m->cls = MON_CLASS_ENEMY;
    cm_item *it = &cm_items[cm_n++];
    it->C = C; it->E = E; it->dt = dt; it->m = (struct mon_s *)m;
    return 1;
}
