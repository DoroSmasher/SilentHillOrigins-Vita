/* s4: adapters behind sho_monster_io.h, onto today's game paths.
 *
 * Each adapter is one game service. Where the service is a few field stores
 * it is done here; where it is a guest routine owned by another subsystem
 * (animation graph, character controller, render clump, AI director, message
 * bus, effects) it is called as that routine, arguments in the guest ABI,
 * pointer arguments in a scratch block on the guest stack. These are the
 * points s1 (effects) and s2 (animation) repoint later. */
#include <stdint.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include "services_mc/services_mc.h"   /* round 2: native services */

uint64_t sho_mon_io_calls;   /* guest services called through the boundary */

static inline uint32_t mio_r32(uint32_t a){ return psp_read32(a); }
static inline float mio_rf(uint32_t a){ return psp_read_f32(a); }
static inline void mio_w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void mio_wf(uint32_t a, float v){ psp_write_f32(a, v); }
static inline void mio_wv(uint32_t a, sho_v3 v){ mio_wf(a, v.x); mio_wf(a + 4u, v.y); mio_wf(a + 8u, v.z); }
static inline sho_v3 mio_rv(uint32_t a){ sho_v3 v = { mio_rf(a), mio_rf(a + 4u), mio_rf(a + 8u) }; return v; }

/* Guest routine call. The callee builds its own frame below r_sp; r_sp/r_ra
 * are restored by the caller of the monster tick. */
static inline void mio_call(uint32_t fn){
    sho_mon_io_calls++;
    r_ra = 0x08826FD4u;
    psp_dispatch(fn);
    sho_prof_fn = 0x08826D94u;
}
/* 64-byte scratch block on the guest stack for pointer arguments. */
static inline uint32_t mio_scratch(void){ r_sp = (r_sp - 64u) & ~15u; return r_sp; }

/* ---- animation ---- */
void sho_anim_param_bool(uint32_t chr, uint32_t param, int value){
    const uint32_t slot = mio_r32(param + 4u);
    if (slot) { mio_w32(slot + 4u, (uint32_t)value & 0xFFu); return; }
    const uint32_t sp0 = r_sp;
    r_a0 = chr + 0x2B8u; r_a1 = param; r_a2 = (uint32_t)value; mio_call(0x088A5454u);
    r_sp = sp0;
}
void sho_anim_param_float(uint32_t chr, uint32_t param, float value){
    const uint32_t slot = mio_r32(param + 4u);
    if (slot) { mio_wf(slot + 4u, value); return; }
    const uint32_t sp0 = r_sp;
    psp_cpu.f[12] = value; r_a0 = chr + 0x2B8u; r_a1 = param; mio_call(0x088A553Cu);
    r_sp = sp0;
}
void sho_anim_event(uint32_t chr, uint32_t id, sho_v3 at){
    const uint32_t sp0 = r_sp, b = mio_scratch();
    mio_wv(b, at);
    r_a0 = chr + 0x2B0u; r_a1 = id; r_a2 = b; mio_call(0x088103BCu);
    r_sp = sp0;
}
void sho_anim_stop(uint32_t chr){
    static const uint16_t f[] = { 0x198, 0x1B0, 0x1B4, 0x1B8, 0x1C0, 0x1C4, 0x1C8 };
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) mio_w32(chr + f[i], 0);
}
void sho_anim_set_playing(uint32_t chr, int playing){ mio_w32(chr + 0x198u, (uint32_t)playing); }
void sho_anim_settle_dead(uint32_t chr, uint32_t state_name){
    const uint32_t sp0 = r_sp;
    r_a0 = chr; r_a1 = state_name; mio_call(0x08821520u);
    psp_cpu.f[12] = 0.0f; r_a0 = chr; r_a1 = 1; mio_call(0x088276E0u);
    psp_cpu.f[12] = 0.0f; r_a0 = chr; mio_call(0x08804700u);
    r_sp = sp0;
}
uint32_t sho_anim_bone_matrix(uint32_t chr, int32_t bone_id){
    const uint32_t sp0 = r_sp;
    r_a0 = chr; r_a1 = (uint32_t)bone_id; mio_call(0x08805178u);
    const uint32_t index = r_v0;
    r_a0 = chr; r_a1 = index; mio_call(0x088055C0u);
    const uint32_t m = r_v0;
    r_sp = sp0;
    return m;
}
void sho_anim_frame_dirty(uint32_t chr){ svc_char_frame_dirty(chr); }

/* ---- character ---- */
void sho_charctl_step(uint32_t chr, float dt){
    const uint32_t sp0 = r_sp;
    psp_cpu.f[12] = dt; r_a0 = chr; mio_call(0x08826FECu);
    r_sp = sp0;
}
sho_v3 sho_char_pos(uint32_t chr){ return mio_rv(mio_r32(chr + 0x38u) + 0x40u); }
sho_v3 sho_char_fwd(uint32_t chr){ return mio_rv(mio_r32(chr + 0x38u) + 0x30u); }
sho_v3 sho_char_right(uint32_t chr){ return mio_rv(mio_r32(chr + 0x38u) + 0x10u); }
void sho_char_place(uint32_t chr, uint32_t xform){
    const uint32_t sp0 = r_sp, vt = mio_r32(chr + 0x3Cu);
    r_a0 = chr + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x20u); r_a1 = xform; mio_call(mio_r32(vt + 0x24u));
    r_sp = sp0;
}
float sho_char_radius(uint32_t chr){
    const uint32_t body = mio_r32(chr + 0xB90u);
    if (!body) return 0.0f;
    return mio_rf(mio_r32(mio_r32(mio_r32(body + 0x4Cu) + 0x10u)) + 0x4Cu);
}
void sho_char_combat(uint32_t chr, int on){
    const uint32_t sp0 = r_sp;
    r_a0 = chr; r_a1 = (uint32_t)(on != 0); mio_call(0x0882049Cu);
    r_sp = sp0;
}
void sho_char_drop_prop(uint32_t chr){
    const uint32_t sp0 = r_sp;
    r_a0 = chr; mio_call(0x08820508u);
    r_sp = sp0;
}
void sho_char_release(uint32_t chr, int release_held_prop){
    const uint32_t sp0 = r_sp;
    if (release_held_prop) { r_a0 = chr; mio_call(0x08820508u); }
    r_a0 = chr; mio_call(0x08822D74u);
    r_a0 = chr; mio_call(0x08806BD0u);
    r_sp = sp0;
}
void sho_char_visible(uint32_t chr, uint32_t clump, int on){
    const uint32_t sp0 = r_sp;
    r_a0 = chr; r_a1 = clump; r_a2 = (uint32_t)(on != 0); mio_call(0x0883D85Cu);
    r_sp = sp0;
}
void sho_char_post_step(uint32_t chr, float dt){ svc_char_post_step(chr, dt); }
void sho_char_body_enable(uint32_t chr){ svc_char_body_enable(chr); }
void sho_char_body_glow(uint32_t chr, int bright){ svc_char_body_glow(chr, bright); }

/* ---- effects ---- */
void sho_fx_death(sho_v3 at, sho_v3 dir){
    const uint32_t sp0 = r_sp, b = mio_scratch();
    mio_wv(b, at); mio_wv(b + 16u, dir);
    r_a0 = mio_r32(0x089EEBA0u); r_a1 = b; r_a2 = b + 16u; mio_call(0x0885BBB0u);
    r_sp = sp0;
}

/* ---- c1: CCalibanBehaviour services ----
 * Each is once per death / dead spawn, not per frame. The effect is the class's
 * 088200D4 (definition effect started through the effect manager with the
 * class's guest callbacks, s1's); the collision switch is the physics world's
 * 0884A254 (body = chr+0xB90); the light is the attachment at chr+0xDFC
 * (0886D03C walks its render hierarchy). */
static void mio_call2(uint32_t fn, uint32_t a0, uint32_t a1){
    const uint32_t sp0 = r_sp;
    r_a0 = a0; r_a1 = a1; mio_call(fn);
    r_sp = sp0;
}
void sho_fx_class_death(uint32_t mon, int which){ mio_call2(0x088200D4u, mon, (uint32_t)which); }
void sho_char_body_active(uint32_t chr, int on){
    const uint32_t body = mio_r32(chr + 0xB90u);
    if (body) mio_call2(0x0884A254u, body, (uint32_t)(on != 0));
}
void sho_char_light(uint32_t chr, int on){
    const uint32_t light = mio_r32(chr + 0xDFCu);
    if (light) mio_call2(0x0886D03Cu, light, (uint32_t)(on != 0));
}

/* ---- AI director ---- */
void sho_ai_register(uint32_t mon){ const uint32_t sp0 = r_sp; r_a0 = mon; mio_call(0x0888EAACu); r_sp = sp0; }
void sho_ai_unregister(uint32_t mon){ const uint32_t sp0 = r_sp; r_a0 = mon; mio_call(0x0888EEE8u); r_sp = sp0; }
void sho_ai_awareness_reset(uint32_t mon){
    if (sho_aidir_set_state(mon, 0, 0)) return;      /* s5: native director */
    const uint32_t sp0 = r_sp;
    r_a0 = mon + 0x1440u; r_a1 = 0; r_a2 = 0; mio_call(0x088A6B90u);
    r_sp = sp0;
}
int32_t sho_ai_awareness_level(void){ return (int32_t)mio_r32(mio_r32(0x089EFDA8u) + 0x474u); }

/* ---- game services ---- */
uint32_t sho_player(void){ return mio_r32(0x08D8BF40u + 0x14u); }
int sho_player_busy(uint32_t player){
    const uint32_t vt = mio_r32(player + 0x3Cu), fn = mio_r32(vt + 0x20Cu);
    if (fn == 0x0882D950u || fn == 0x08822534u) return (mio_r32(player + 0xAF4u) & 0x2000u) != 0;
    const uint32_t sp0 = r_sp;
    r_a0 = player + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x208u); mio_call(fn);
    r_sp = sp0;
    return r_v0 != 0;
}
void sho_msg_post(uint32_t msg, uint32_t arg){ svc_msg_post(msg, arg); }
void sho_msg_alert(sho_v3 at, float radius){ svc_msg_alert(at.x, at.y, at.z, radius); }

/* ---- s5: inputs of the AI director ---- */
int sho_char_attacking(uint32_t chr){
    const uint32_t vt = mio_r32(chr + 0x3Cu), fn = mio_r32(vt + 0x1FCu);
    if (fn == 0x088289B8u || fn == 0x0882D938u) return (mio_r32(chr + 0xAF4u) & 0x40u) != 0;   /* enemy / player: attack flag */
    const uint32_t sp0 = r_sp;
    r_a0 = chr + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x1F8u); mio_call(fn);
    r_sp = sp0;
    return (r_v0 & 0xFFu) != 0;
}
sho_player_info sho_player_read(uint32_t player){
    sho_player_info p;
    p.health = mio_rf(player + 0xB6Cu);
    p.step = mio_rf(player + 0x1440u);
    p.torch = mio_rf(player + 0x1788u);
    p.torch_on = psp_read8(player + 0x188Fu) && !psp_read8(player + 0x1890u);
    return p;
}
int sho_player_grab_lock(void){ return mio_r32(0x08D8ACECu) && mio_r32(0x08D8ACE8u) && mio_r32(0x08D8AD14u); }
int sho_area_lit(void){
    const uint32_t level = mio_r32(0x089EF088u), zone = level ? mio_r32(level + 0xCu) : 0;
    return zone && !psp_read8(zone + 0x7Du);
}
int32_t sho_nav_agent(uint32_t mon, sho_v3 *pos){
    *pos = mio_rv(mon + 0x2660u);
    const int16_t tri = (int16_t)psp_read16(mon + 0x26A4u);
    return psp_read8(mon + 0x26B0u) && tri != -1 ? (int32_t)(uint16_t)tri : -1;
}

/* ---- s4c: character controller services ---- */
void sho_anim_param_int(uint32_t chr, uint32_t param, int32_t value){
    const uint32_t slot = mio_r32(param + 4u);
    if (slot) { mio_w32(slot + 4u, (uint32_t)value); return; }
    const uint32_t sp0 = r_sp;
    r_a0 = chr + 0x2B8u; r_a1 = param; r_a2 = (uint32_t)value; mio_call(0x088A54C8u);
    r_sp = sp0;
}
/* Graph at chr+0x2B8: +0x804 definition (+8 state array, 0x98 per state),
 * +0x80C current state, +0x84C per-state timed event records. */
void sho_anim_state_get(uint32_t chr, int32_t index, sho_anim_state *s){
    const uint32_t g = chr + 0x2B8u, def = mio_r32(g + 0x804u);
    const int32_t cur = (int32_t)mio_r32(g + 0x80Cu);
    if (index < 0) index = cur;
    const uint32_t st = mio_r32(def + 8u) + (uint32_t)index * 0x98u;
    s->def = def; s->index = index;
    s->flags = mio_r32(st + 0x24u);
    s->loco.x = mio_rf(st + 0x60u); s->loco.y = mio_rf(st + 0x64u); s->loco.z = mio_rf(st + 0x5Cu);
    s->name = st + 4u;
    const uint32_t ev = mio_r32(g + 0x84Cu);
    s->event = ev ? mio_r32(ev + (uint32_t)index * 4u) : 0u;
    s->event_time = s->event ? mio_rf(s->event + 4u) : 0.0f;
}
void sho_anim_clock_get(uint32_t chr, sho_anim_clock *c){
    const uint32_t a = mio_r32(chr + 0x168u), clip = mio_r32(a);
    c->time = mio_rf(a + 4u);
    c->length = clip ? mio_rf(clip + 0xCu) : 0.0f;
    c->blend_active = mio_r32(chr + 0xE4u) != 0 && psp_read8(chr + 0x255u) != 0;
    c->time_blend = c->blend_active ? mio_rf(mio_r32(chr + 0x16Cu) + 4u) : 0.0f;
    c->blending = (int32_t)mio_r32(chr + 0x174u) != -1;
}
int sho_anim_window(uint32_t chr, float time){
    const uint32_t g = chr + 0x2B8u;
    const uint32_t st = mio_r32(mio_r32(g + 0x804u) + 8u) + mio_r32(g + 0x80Cu) * 0x98u;
    const int32_t n = (int32_t)mio_r32(st + 0x74u);
    const uint32_t w = mio_r32(st + 0x8Cu);
    const float lead = mio_rf(g + 0x814u);
    for (int32_t i = 0; i < n; i++) {
        const uint32_t r = w + 12u * (uint32_t)i;
        if (mio_rf(r) <= time + lead && time < mio_rf(r + 4u)) { mio_w32(g + 0x830u, (uint32_t)i); return 1; }
    }
    return 0;
}

/* Frame: RwFrame at chr+0x38, modelling matrix at +0x10 (right, flags +0xC,
 * up +0x10, at +0x20, pos +0x30). */
void sho_char_frame_get(uint32_t chr, sho_frame *f){
    const uint32_t m = mio_r32(chr + 0x38u) + 0x10u;
    f->right = mio_rv(m); f->flags = mio_r32(m + 0xCu);
    f->up = mio_rv(m + 0x10u); f->at = mio_rv(m + 0x20u); f->pos = mio_rv(m + 0x30u);
}
void sho_char_frame_put(uint32_t chr, const sho_frame *f){
    const uint32_t m = mio_r32(chr + 0x38u) + 0x10u;
    mio_wv(m, f->right); mio_w32(m + 0xCu, f->flags);
    mio_wv(m + 0x10u, f->up); mio_wv(m + 0x20u, f->at);
}
void sho_char_place_frame(uint32_t chr, const sho_frame *f){
    const uint32_t sp0 = r_sp, b = mio_scratch();
    const uint32_t m = mio_r32(chr + 0x38u) + 0x10u;
    for (uint32_t i = 0; i < 64u; i += 4u) mio_w32(b + i, mio_r32(m + i));   /* pad words as the frame has them */
    mio_wv(b, f->right); mio_w32(b + 0xCu, f->flags);
    mio_wv(b + 0x10u, f->up); mio_wv(b + 0x20u, f->at); mio_wv(b + 0x30u, f->pos);
    const uint32_t vt = mio_r32(chr + 0x3Cu);
    r_a0 = chr + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x20u); r_a1 = b; mio_call(mio_r32(vt + 0x24u));
    r_sp = sp0;
}

/* Body (chr+0xB90) -> clump +0x4C -> object list +0x10: [0] collision shape
 * (radius +0x4C), [1] physics instance (+0 world record, +4 index; velocity
 * rows of 32 bytes at *(*(world)+0x10)+8). */
uint32_t sho_char_body_instance(uint32_t chr){
    const uint32_t body = mio_r32(chr + 0xB90u);
    if (!body) return 0;
    return mio_r32(mio_r32(mio_r32(body + 0x4Cu) + 0x10u) + 4u);
}
void sho_body_set_velocity(uint32_t inst, sho_v3 v){
    const uint32_t rows = mio_r32(mio_r32(mio_r32(inst) + 0x10u) + 8u);
    mio_wv(rows + mio_r32(inst + 4u) * 0x20u, v);
}
uint32_t sho_world_collision(void){
    const uint32_t lvl = mio_r32(mio_r32(0x089EF088u) + 0xCu);
    return lvl ? mio_r32(lvl + 0x78u) : 0u;
}
int sho_world_segment(uint32_t world, sho_v3 a, sho_v3 b, sho_v3 *hit, sho_v3 *normal){
    if (sho_wcol_segment_host) {
        float p0[3] = { a.x, a.y, a.z }, p1[3] = { b.x, b.y, b.z }, q[3], n[3];
        const int r = sho_wcol_segment_host(world, p0, p1, q, n);
        if (r >= 0) {
            if (r) { hit->x = q[0]; hit->y = q[1]; hit->z = q[2]; normal->x = n[0]; normal->y = n[1]; normal->z = n[2]; }
            return r;
        }
    }
    const uint32_t sp0 = r_sp;
    r_sp = (r_sp - 128u) & ~15u;
    const uint32_t s = r_sp;
    mio_wv(s, a); mio_wv(s + 16u, b);
    r_a0 = world; r_a1 = s; r_a2 = s + 16u; r_a3 = s + 32u; mio_call(0x0892DA48u);
    const int r = r_v0 != 0;
    if (r) { *hit = mio_rv(s + 32u); *normal = mio_rv(s + 48u); }
    r_sp = sp0;
    return r;
}

/* Navmesh agent at mon+0x2650 (last position +0x10, cell +0x54): the
 * director's walk 088B0A6C moves it and clamps `pos`. */
void sho_nav_move(uint32_t mon, sho_v3 *pos){
    if (sho_aidir_nav_move(mon, pos)) return;          /* s5: host navmesh (ai_director.inc) */
    const uint32_t sp0 = r_sp, b = mio_scratch();
    mio_wv(b, *pos);
    r_a0 = mon + 0x2650u; r_a1 = mon + 0x2660u; r_a2 = b; mio_call(0x088B0A6Cu);
    *pos = mio_rv(b);
    r_sp = sp0;
    mio_wv(mon + 0x2660u, *pos);
}

int sho_char_grab_start(uint32_t chr){
    const uint32_t sp0 = r_sp;
    r_a0 = chr; mio_call(0x08828308u);
    r_sp = sp0;
    return r_v0 != 0;
}
void sho_char_grab_align(uint32_t chr){ const uint32_t sp0 = r_sp; r_a0 = chr; mio_call(0x088283FCu); r_sp = sp0; }
void sho_char_damage_apply(uint32_t chr, float amount){
    const uint32_t sp0 = r_sp, vt = mio_r32(chr + 0x3Cu);
    psp_cpu.f[12] = amount; r_a0 = chr + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x368u); mio_call(mio_r32(vt + 0x36Cu));
    r_sp = sp0;
}
void sho_char_capsules_step(uint32_t chr){ svc_char_capsules_step(chr); }
void sho_char_capsules_mask(uint32_t chr, uint32_t mask){
    const uint32_t caps = mio_r32(chr + 0xC00u);
    if (mio_r32(caps + 0x18u) == mask) return;          /* no group changes */
    const uint32_t sp0 = r_sp;
    r_a0 = caps; r_a1 = mask; mio_call(0x0880864Cu);
    r_sp = sp0;
}
void sho_char_scripted_step(uint32_t chr, float dt){
    const uint32_t sp0 = r_sp;
    psp_cpu.f[12] = dt; r_a0 = chr; mio_call(0x08822F7Cu);
    r_sp = sp0;
}
/* Attachments chr+0x1DC[chr+0x21C]: state byte *(+0x24)[+0x28] (2 = playing),
 * flags u16 +0x34 (2 = restart). */
void sho_char_attachments_restart(uint32_t chr){
    const uint32_t n = mio_r32(chr + 0x21Cu);
    for (uint32_t i = 0; i < n && i < 16u; i++) {
        const uint32_t a = mio_r32(chr + 0x1DCu + 4u * i);
        if (psp_read8(mio_r32(a + 0x24u) + (uint32_t)psp_read8(a + 0x28u) * 4u + 4u) == 2u)
            psp_write16(a + 0x34u, (uint16_t)(psp_read16(a + 0x34u) | 2u));
    }
}
void sho_char_attachment_event(uint32_t chr, uint32_t rec){
    const uint32_t id = mio_r32(rec);
    const uint32_t want = mio_r32(mio_r32(chr + 0xCCu) + mio_r32(chr + 0x170u) * 0x60u + id * 4u + 0x28u);
    const uint32_t n = mio_r32(chr + 0x21Cu);
    for (uint32_t i = 0; i < n && i < 16u; i++) {
        const uint32_t a = mio_r32(chr + 0x1DCu + 4u * i);
        if (mio_r32(a + 0x24u) != want) continue;
        const uint32_t sp0 = r_sp, vt = mio_r32(chr + 0x3Cu);
        r_a0 = chr + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x370u); r_a1 = a; r_a2 = rec; mio_call(mio_r32(vt + 0x374u));
        r_sp = sp0;
        return;
    }
}
/* Material animation player at chr+0xED0: +0x4B8 state (1 start, 2 run,
 * 3 stop), +0x4BC track, tracks of 0x78 bytes (+0x70 animated object). */
void sho_char_material_anim_step(uint32_t chr, float dt){
    const uint32_t p = chr + 0xED0u;
    const int32_t track = (int32_t)mio_r32(p + 0x4BCu), state = (int32_t)mio_r32(p + 0x4B8u);
    if (track == -1 || state == 0) return;
    const uint32_t obj = mio_r32(p + (uint32_t)track * 0x78u + 0x70u);
    if (!obj) return;
    if (state == 1) {
        mio_w32(p + 0x4B8u, 2);
        const uint32_t m = mio_r32(obj + 0x18u);
        if (m && mio_r32(m + 0x58u)) mio_w32(m + 8u, mio_r32(m + 8u) | 0x10000u);
        return;
    }
    const uint32_t sp0 = r_sp;
    psp_cpu.f[12] = dt; r_a0 = p; mio_call(0x0880A844u);
    r_sp = sp0;
}
