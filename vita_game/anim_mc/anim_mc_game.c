/* anim_mc game side (Vita): the entries that replace the generated ones and the boundaries' bindings.
 *
 * Entries (build.py renames the generated psp_func_<a> to native_reference_<a>; nothing here calls those):
 *   088048FC (a0 C, a1 message)  the character handler's tick part
 *   08804700 (f12 dt, a0 C)      animation advance (also called by 088249E0's cut-scene branch, monster_io)
 *   08945A54 (f12 back, a0 interpolator)   step back (callers: 08945C44 and the game's seeks)
 *   08805EEC / 08805F98 / 0888B2B4 (a0 interpolator, a1 data -> v0)   clip end callbacks, for the engine's
 *     callback call until the anim_vita.c / animation_a1.c patch routes them to amc_callback directly.
 * Boundaries:
 *   animation engine: sho_anim_clock / sho_anim_clip_start / sho_anim_pose / sho_anim_interpolate /
 *     sho_frame_ltm, plain C exports added to animation_a1.c by the integration patch (va_* first, A1 after,
 *     as psp_func_08945DDC / 0894588C / 0894A5E4 do today);
 *   effects manager 0886B790 / 0886BCC0 / 0886BD00 / 08869CB0, character placement 08821098, attached
 *     model 0880B0AC: one guest call each (other subsystems' code; see anim_mc.h). */
#include <stdint.h>
#include <stdio.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psp2/kernel/processmgr.h>
#include "anim_mc.h"

#define r_v0 psp_cpu.r[2]
#define r_a0 psp_cpu.r[4]
#define r_a1 psp_cpu.r[5]
#define r_a2 psp_cpu.r[6]
#define r_a3 psp_cpu.r[7]
#define r_t0 psp_cpu.r[8]
#define r_t1 psp_cpu.r[9]
#define r_sp psp_cpu.r[29]
#define r_ra psp_cpu.r[31]

extern volatile uint32_t sho_prof_fn;
int sho_anim_clock(uint32_t interp, float dt);
void sho_anim_clip_start(uint32_t interp, uint32_t anim);
void sho_anim_pose(uint32_t hierarchy);
void sho_anim_interpolate(uint32_t fn, uint32_t out, uint32_t left, uint32_t right, uint32_t data, float time);
uint32_t sho_frame_ltm(uint32_t frame);
void psp_func_0886B790(void), psp_func_0886BCC0(void), psp_func_0886BD00(void), psp_func_08869CB0(void);
void psp_func_08821098(void), psp_func_0880B0AC(void);

/* ---- engine ---- */
void amc_b_clock(uint32_t ip, float dt){ (void)sho_anim_clock(ip, dt); }
void amc_b_clip_start(uint32_t ip, uint32_t anim){ sho_anim_clip_start(ip, anim); }
void amc_b_pose(uint32_t h){ sho_anim_pose(h); }
void amc_b_interpolate(uint32_t fn, uint32_t out, uint32_t l, uint32_t r, uint32_t data, float t){ sho_anim_interpolate(fn, out, l, r, data, t); }
uint32_t amc_b_frame_ltm(uint32_t frame){ return sho_frame_ltm(frame); }

/* ---- one guest call (other subsystems) ---- */
typedef struct { uint32_t sp, ra, pc; } gsave;
static inline gsave g_enter(uint32_t frame_bytes){ gsave s = { r_sp, r_ra, psp_cpu.pc }; r_sp = (r_sp - frame_bytes) & ~15u; return s; }
static inline void g_leave(gsave s){ r_sp = s.sp; r_ra = s.ra; psp_cpu.pc = s.pc; }
static inline void g_call(void (*fn)(void), uint32_t return_pc){ r_ra = return_pc; psp_cpu.pc = return_pc - 4u; fn(); }

/* 0886B790(manager, def, owner, callbacks, u16 bone, u8 0): the callbacks are what the character's
 * vtable +0xAC (0880687C, every class) fills: hit, done, ..., the character. */
uint32_t amc_b_fx_spawn(uint32_t def, uint32_t owner, uint32_t chr, uint32_t bone, uint32_t *slot){
    static const uint32_t cbs[7] = { 0x0880747Cu, 0x088074B0u, 0x0880756Cu, 0x088075A8u, 0x08807650u, 0u, 0x08807610u };
    const gsave s = g_enter(64u);
    for (unsigned i = 0; i < 7u; i++) psp_write32(r_sp + 16u + 4u * i, cbs[i]);
    psp_write32(r_sp + 16u + 28u, chr);
    r_a0 = psp_read32(AMC_G_FXMGR); r_a1 = def; r_a2 = owner; r_a3 = r_sp + 16u; r_t0 = bone & 0xFFFFu; r_t1 = 0;
    g_call(psp_func_0886B790, 0x08807188u);
    const uint32_t res = r_v0;
    g_leave(s);
    *slot = res ? psp_read32(res) : 0u;
    return res ? psp_read32(res + 0x20u) : 0u;
}
int amc_b_fx_finished(uint32_t slot){
    const gsave s = g_enter(16u);
    r_a0 = psp_read32(AMC_G_FXMGR); r_a1 = slot;
    g_call(psp_func_0886BCC0, 0x08806B20u);
    int done = r_v0 != 0;
    if (!done) { r_a0 = psp_read32(AMC_G_FXMGR); r_a1 = slot; g_call(psp_func_0886BD00, 0x08806B34u); done = r_v0 != 0; }
    g_leave(s);
    return done;
}
void amc_b_fx_release(uint32_t slot){
    const gsave s = g_enter(16u);
    r_a0 = psp_read32(AMC_G_FXMGR); r_a1 = slot;
    g_call(psp_func_08869CB0, 0x08806B44u);
    g_leave(s);
}
void amc_b_place(uint32_t chr, const float m[16]){
    const gsave s = g_enter(96u);
    for (unsigned i = 0; i < 16u; i++) psp_write_f32(r_sp + 16u + 4u * i, m[i]);
    r_a0 = chr; r_a1 = r_sp + 16u;
    g_call(psp_func_08821098, 0x08804A5Cu);
    g_leave(s);
}
void amc_b_attached(uint32_t comp, uint32_t payload){
    const gsave s = g_enter(16u);
    r_a0 = comp; r_a1 = payload;
    g_call(psp_func_0880B0AC, 0x0880B2E0u);
    g_leave(s);
}

/* ---- PERF ---- */
static void perf(void){
    static uint64_t next;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now < next) return;
    next = now + 10000000u;
    const amc_stats *a = &amc_stat;
    fprintf(stderr, "PERF ANIM_MC advance=%llu clock=%llu poses=%llu fades=%llu fade_ends=%llu seeks=%llu step_backs=%llu "
            "events=%llu fx_spawned=%llu fx_released=%llu bounds=%llu callbacks=%llu cb_unknown=%llu blend_unknown=%llu places=%llu\n",
            a->advance, a->clock, a->poses, a->fades, a->fade_ends, a->seeks, a->step_backs, a->events_fired, a->fx_spawned,
            a->fx_released, a->bounds, a->callbacks, a->cb_unknown, a->blend_unknown, a->places);
}

/* ---- entries ---- */
void psp_func_088048FC(void){
    const uint32_t C = r_a0, msg = r_a1;
    perf();
    amc_tick(C, msg);
    sho_prof_fn = 0x088048FCu;
}
void psp_func_08804700(void){
    const uint32_t C = r_a0; const float dt = psp_cpu.f[12];
    amc_advance(C, dt);
    sho_prof_fn = 0x08804700u;
}
void psp_func_08945A54(void){
    amc_step_back(r_a0, psp_cpu.f[12]);
    r_v0 = 1;
}
static void cb_entry(uint32_t fn){
    const uint32_t ip = r_a0, data = r_a1;   /* boundary calls inside may use the registers */
    int keep = 1;
    amc_callback(fn, ip, data, &keep);
    r_v0 = keep ? ip : 0u;
}
void psp_func_08805EEC(void){ cb_entry(0x08805EECu); }
void psp_func_08805F98(void){ cb_entry(0x08805F98u); }
void psp_func_0888B2B4(void){ cb_entry(0x0888B2B4u); }
