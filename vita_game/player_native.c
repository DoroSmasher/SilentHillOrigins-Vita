/* player (2026-11-05): what the street tick spends around the player, as Vita C.
 * build.py renames the generated wrappers to native_reference_<address>, so with a
 * macro below at 0 the original runs through the #else wrapper at the end of each part.
 *
 * Where 08835CE4's 2.2 ms goes (REA call tree + run-streetd6 sampler, ms per frame):
 *   08835CE4 self 0.06 -> 088249E0 -> vtable 0x2F4 = 088379D4, the player's state
 *   update, self 0.21, which calls the animation, the capsules (088087F8, native),
 *   the walls (0892DA48, native) and 0888F15C. Most of the rest is shared
 *   animation and frame code.
 *
 *   0888F15C (SHO_FIX_PLAYER_POI): the choice of the point of interest. The manager
 *     089EF660 holds up to 64 CPointOfInterest pointers (+0x100 their count) and a
 *     list of the ones the player can use now (+0x110 count, +0x114 head, +0x118 tail,
 *     node: +0 point, +4 next, +8 previous; read by 0888F6C4). The original frees
 *     the list and allocates it again every tick. Here the nodes are kept: the
 *     selected points are written over them; only a change of length allocates
 *     or frees. The three virtual calls per point mostly land on one-line methods
 *     returning a constant, or on 08890044/0888FFF4, which ask 0888FC1C: those are
 *     answered here, anything else goes through psp_dispatch. Same choice, same
 *     order of comparisons.
 *   0888FC1C (SHO_FIX_PLAYER_FLAG): "does the point's DataTriggers flag have its
 *     value". The flags live in a dictionary (root 08D8CBC4, node: +4 children,
 *     +0xC name hash, +0x10 type, +0x14/+0x18 value) that scripts and saves change
 *     at any moment, so values are NOT cached: the search itself is done here,
 *     reading the live tree, which is what makes it cheap. A missing SaveData (the
 *     original creates it) or an odd value size runs the original.
 *   0884EE18 (SHO_FIX_PLAYER_TRIG): the DataTriggers object, 12 on the street, with
 *     its tick 0884EBDC. Same flag search, then the distance test around the player.
 *   088990FC (SHO_FIX_PLAYER_INPUT): the pad object. Tick: the buttons, the reset
 *     chord, the action map (08898F14: only the enabled actions reach 088B63C0).
 *     Other messages: a question about one button or stick axis, answered from a table.
 *   088982F8 (SHO_FIX_PLAYER_PAD): the read of the pad. Still calls the firmware
 *     import: sceCtrlReadBufferPositive also paces and feeds the replay, and its
 *     cost (97% of this function's samples) is the runtime's, not this code's.
 *
 * Left generated: 08835CE4 (a dispatcher, 0.06 ms) and 088379D4 (the state update:
 * 1293 instructions of player behaviour and dozens of calls, 0.21 ms of its own:
 * not worth the risk without a console).
 *
 * Results v0 only where the original has one (0888FC1C). The handlers are void. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define SHO_FIX_PLAYER_POI 1     /* 0888F15C */
#define SHO_FIX_PLAYER_FLAG 1    /* 0888FC1C */
#define SHO_FIX_PLAYER_TRIG 1    /* 0884EE18 */
#define SHO_FIX_PLAYER_INPUT 1   /* 088990FC */
#define SHO_FIX_PLAYER_PAD 1     /* 088982F8 */

void native_reference_0888F15C(void), native_reference_0888FC1C(void), native_reference_0884EE18(void);
void native_reference_088990FC(void), native_reference_088982F8(void);
void psp_func_0888FC1C(void), psp_func_088982F8(void), psp_func_0884EBDC(void);
void psp_func_08910788(void), psp_func_089109DC(void), psp_func_0884EB74(void), psp_func_0884EBA4(void);
void psp_func_0890D070(void), psp_func_0890D100(void), psp_func_08881F94(void), psp_func_088B63C0(void);
void psp_func_088F73AC(void), psp_func_08857F80(void), psp_import_089DA6B0(void);

extern volatile uint32_t sho_prof_fn;
uint32_t sho_r177(uint32_t a);
void sho_w177(uint32_t a, uint32_t v);
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;

/* The game's heap, a read window on it: objects need no call per field. */
static inline const uint8_t *pl_span(uint32_t a, uint32_t n){
    if (__builtin_expect(sho_spw.span >= n && a - sho_spw.lo <= sho_spw.span + 4u - n, 1)) return sho_spw.base + (a - PSP_RAM_BASE);
    return psp_mem_read_ptr(a, n);
}
static inline uint32_t pl_u32(const uint8_t *p, uint32_t o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float pl_f32(const uint8_t *p, uint32_t o){ float v; memcpy(&v, p + o, 4); return v; }
static inline uint32_t pl_r32(uint32_t a){
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span, 1)) { uint32_t v; memcpy(&v, sho_spw.base + (a - PSP_RAM_BASE), 4); return v; }
    return sho_r177(a);
}
static inline uint32_t pl_r8(uint32_t a){
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span, 1)) return sho_spw.base[a - PSP_RAM_BASE];
    return psp_read8(a);
}
static inline float pl_rf(uint32_t a){ const uint32_t v = pl_r32(a); float f; memcpy(&f, &v, 4); return f; }
static inline uint32_t pl_bits(float f){ uint32_t v; memcpy(&v, &f, 4); return v; }

#define G_PLAYER      0x08D8BF54u   /* 088DB798()+0x14 */
#define G_DICT_ROOT   0x08D8CBC4u
#define G_NAME_SAVE   0x089F5A64u   /* -> "SaveData" */
#define G_NAME_TRIG_A 0x089EEA60u   /* -> "DataTriggers" (0884EBDC) */
#define G_NAME_TRIG_B 0x089EF668u   /* -> "DataTriggers" (0888FC1C) */
#define MSG_TICK      0x08D8AC88u   /* iMsgRunningTick */
#define MSG_PAUSED    0x08D8ADD8u   /* iMsgPausedTick */

static uint64_t pl_poi_calls, pl_poi_alloc, pl_poi_free, pl_poi_dispatch, pl_flag_calls, pl_flag_reference;

/* ---- the flag dictionary (0889BD24, 088F792C, 088F7D54) ---- */
static inline uint32_t pl_hash_step(uint32_t h, uint8_t c){
    return (h * 7u) ^ (uint32_t)(int32_t)(int8_t)(c & 0xDFu) ^ (h >> 29);
}
static uint32_t pl_hash(uint32_t a){
    uint32_t h = 0;
    for (;;) {
        const uint32_t n = 4096u - (a & 4095u);
        const uint8_t *p = psp_mem_read_ptr(a, n);
        if (!p) {   /* the last page of a region */
            const uint8_t c = psp_read8(a);
            if (!c) return h;
            h = pl_hash_step(h, c); a++;
            continue;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (!p[i]) return h;
            h = pl_hash_step(h, p[i]);
        }
        a += n;
    }
}
/* The node itself or one of its direct children. */
static uint32_t pl_find(uint32_t node, uint32_t hash){
    if (pl_r32(node + 0xCu) == hash) return node;
    for (uint32_t link = pl_r32(node + 4u); link; link = pl_r32(link + 4u)) {
        const uint32_t child = pl_r32(link);
        if (pl_r32(child + 0xCu) == hash) return child;
    }
    return 0;
}
/* First byte of SaveData/DataTriggers/<name>: 1 found, 0 not there,
 * -1 the original has to run (it creates SaveData; a size that is not a plain value). */
static int pl_flag(uint32_t name, uint32_t group_name, uint8_t *out){
    pl_flag_calls++;
    const uint32_t root = sho_r177(G_DICT_ROOT);
    if (!root) return -1;
    const uint32_t save = pl_find(root, pl_hash(sho_r177(G_NAME_SAVE)));
    if (!save) return -1;
    const uint32_t group = pl_find(save, pl_hash(group_name));
    if (!group) return 0;
    const uint32_t node = pl_find(group, pl_hash(name));
    if (!node) return 0;
    const uint32_t value = pl_r32(node + 0x14u);
    if (pl_r32(node + 0x10u) == 7u) { *out = (uint8_t)value; return 1; }
    const uint32_t size = pl_r32(node + 0x18u);
    if (!size || size > 16u) return -1;
    *out = (uint8_t)pl_r8(value);
    return 1;
}

/* ---- 0888FC1C ---- */
#if SHO_FIX_PLAYER_FLAG
static uint32_t pl_usable(uint32_t poi){
    const uint32_t name = pl_r32(poi + 0x98u);
    if (!name) return 1u;
    uint8_t value = 0;
    const int found = pl_flag(name, sho_r177(G_NAME_TRIG_B), &value);
    if (found < 0) {
        pl_flag_reference++;
        psp_cpu.r[4] = poi; native_reference_0888FC1C();
        return psp_cpu.r[2];
    }
    return found && value == (uint8_t)pl_r8(poi + 0x9Cu);
}
void psp_func_0888FC1C(void){
    const uint32_t owner = sho_prof_fn;
    sho_prof_fn = 0x0888FC1Cu;
    psp_cpu.r[2] = pl_usable(psp_cpu.r[4]);
    sho_prof_fn = owner;
}
#else
static uint32_t pl_usable(uint32_t poi){ psp_cpu.r[4] = poi; psp_func_0888FC1C(); return psp_cpu.r[2]; }
void psp_func_0888FC1C(void){ native_reference_0888FC1C(); }
#endif

/* ---- 0888F15C ---- */
#if SHO_FIX_PLAYER_POI
#define POI_SLOTS 64u
/* Virtual call on a point: slot = the adjustment's offset in the table at +0x2C. */
static uint32_t pl_poi_virtual(uint32_t poi, uint32_t table, uint32_t slot, uint32_t return_pc){
    const uint32_t fn = sho_r177(table + slot + 4u);
    switch (fn) {
    case 0x0888ED44u: case 0x0882ADCCu: case 0x088DA62Cu: case 0x0888EC04u: case 0x0888F78Cu: return 0u;
    case 0x0888ED4Cu: case 0x0882ADD4u: case 0x088DA634u: return 1u;
    case 0x08829734u: return 2u;
    case 0x088DA564u: return 3u;
    default: break;
    }
    const uint32_t self = poi + (uint32_t)(int32_t)(int16_t)psp_read16(table + slot);
    if (fn == 0x08890044u) return pl_usable(self);
    if (fn == 0x0888FFF4u) {
        if (!pl_usable(self)) return 0u;
        const uint32_t text = pl_r32(self + 0x90u);
        return text && pl_r8(text) ? 1u : 0u;
    }
    pl_poi_dispatch++;
    psp_cpu.r[4] = self; psp_cpu.r[31] = return_pc;
    psp_dispatch(fn);
    sho_prof_fn = 0x0888F15Cu;
    return psp_cpu.r[2];
}
/* 0888ED54: the point in the world, pulled along its owner's axis towards the player. */
static int pl_poi_position(const uint8_t *p, float out[3]){
    const uint8_t *owner = pl_span(pl_u32(p, 0), 0x40u);
    if (!owner) return 0;
    float x = pl_f32(p, 0x10) + pl_f32(owner, 0x30);
    float y = pl_f32(p, 0x14) + pl_f32(owner, 0x34);
    float z = pl_f32(p, 0x18) + pl_f32(owner, 0x38);
    const float reach = pl_f32(p, 0x28);
    const uint32_t player = sho_r177(G_PLAYER);
    if (!(reach <= 0.0f) && player) {
        const uint32_t at = pl_r32(player + 0x38u) + 0x40u;
        const float ax = pl_f32(owner, 0), ay = pl_f32(owner, 4), az = pl_f32(owner, 8);
        float along = (pl_rf(at) - x) * ax + (pl_rf(at + 4u) - y) * ay + (pl_rf(at + 8u) - z) * az;
        if (!(along <= reach)) along = reach;
        else if (along < -reach) along = -reach;
        x += ax * along; y += ay * along; z += az * along;
    }
    out[0] = x; out[1] = y; out[2] = z;
    return 1;
}
/* The list becomes `selected`; nodes are kept where they are. */
static void pl_poi_commit(uint32_t manager, const uint8_t *m, const uint32_t *selected, uint32_t count){
    uint32_t node = pl_u32(m, 0x114), last = 0, done = 0;
    const uint32_t old_head = node, old_tail = pl_u32(m, 0x118), old_count = pl_u32(m, 0x110);
    uint32_t head = old_head, length = old_count;
    for (; done < count && node; done++) {
        if (pl_r32(node) != selected[done]) sho_w177(node, selected[done]);
        last = node;
        node = pl_r32(node + 4u);
    }
    if (done < count) {
        for (; done < count; done++) {
            psp_cpu.r[4] = 0xCu; psp_cpu.r[31] = 0x0888F484u;
            psp_func_08910788();
            sho_prof_fn = 0x0888F15Cu;
            const uint32_t fresh = psp_cpu.r[2];
            sho_w177(fresh, selected[done]);
            sho_w177(fresh + 4u, 0u);
            sho_w177(fresh + 8u, last);
            if (last) sho_w177(last + 4u, fresh); else head = fresh;
            last = fresh; length++; pl_poi_alloc++;
        }
    } else if (node) {
        if (last) sho_w177(last + 4u, 0u); else head = 0;
        while (node) {
            const uint32_t next = pl_r32(node + 4u);
            psp_cpu.r[4] = node; psp_cpu.r[31] = 0x0888F230u;
            psp_func_089109DC();
            sho_prof_fn = 0x0888F15Cu;
            node = next; length--; pl_poi_free++;
        }
    }
    if (head != old_head) sho_w177(manager + 0x114u, head);
    if (last != old_tail) sho_w177(manager + 0x118u, last);
    if (length != old_count) sho_w177(manager + 0x110u, length);
}
void psp_func_0888F15C(void){
    sho_prof_fn = 0x0888F15Cu;
    const uint32_t manager = psp_cpu.r[4];
    const uint8_t *m = pl_span(manager, 0x130u);
    const uint8_t *from = pl_span(psp_cpu.r[5], 12u), *facing = pl_span(psp_cpu.r[6], 12u);
    if (!m || !from || !facing || pl_u32(m, 0x100) > POI_SLOTS) { native_reference_0888F15C(); return; }
    const float fx = pl_f32(from, 0), fy = pl_f32(from, 4), fz = pl_f32(from, 8);
    const float dx0 = pl_f32(facing, 0), dy0 = pl_f32(facing, 4), dz0 = pl_f32(facing, 8);
    uint32_t selected[POI_SLOTS], picked = 0;
    int nearest = -1, usable = -1, widest = -1;
    float nearest_d = 3.40282347e+38f, usable_d = 3.40282347e+38f, widest_r = 0.0f;
    for (uint32_t i = 0; i < POI_SLOTS && (int32_t)i < (int32_t)pl_u32(m, 0x100); i++) {
        const uint32_t poi = pl_u32(m, i * 4u);
        const uint8_t *p = pl_span(poi, 0x30u);
        if (!p) { native_reference_0888F15C(); return; }   /* nothing is written before the commit */
        const uint32_t table = pl_u32(p, 0x2C);
        if (!pl_poi_virtual(poi, table, 0x40u, 0x0888F288u)) continue;
        float at[3];
        if (!pl_poi_position(p, at)) { native_reference_0888F15C(); return; }
        const float rise = at[1] - fy;
        if (rise < pl_f32(m, 0x120)) continue;
        if (!(rise <= pl_f32(m, 0x11C))) continue;
        const float dx = at[0] - fx, dz = at[2] - fz;
        const float dist = sqrtf(dx * dx + dz * dz);
        const float inv = dist <= 0.0f ? dist : 1.0f / dist;
        const float cosine = ((dx * inv) * dx0 + (0.0f * inv) * dy0) + (dz * inv) * dz0;
        if (p[0x20]) {
            const float radius = pl_f32(p, 8);
            if (dist <= radius && (!(cosine <= pl_f32(m, 0x12C)) || p[0x21]) && !(radius <= widest_r)) {
                widest_r = radius; widest = (int)i;
            }
        }
        if (!(dist < pl_f32(m, 0x124) + pl_f32(p, 0x24))) continue;
        const int ahead = !(cosine <= pl_f32(m, 0x128));
        if (ahead) {
            if (pl_poi_virtual(poi, table, 0x38u, 0x0888F474u)) selected[picked++] = poi;
            if (!(nearest_d <= dist)) { nearest_d = dist; nearest = (int)i; }
        }
        if (pl_poi_virtual(poi, table, 0x10u, 0x0888F4F8u) != 1u) continue;
        if (0.25f <= rise && !ahead) continue;
        if (!(usable_d <= dist)) { usable_d = dist; usable = (int)i; }
    }
    pl_poi_commit(manager, m, selected, picked);
    const uint32_t first = nearest >= 0 ? pl_u32(m, (uint32_t)nearest * 4u) : 0u;
    const uint32_t second = usable >= 0 ? pl_u32(m, (uint32_t)usable * 4u) : 0u;
    sho_w177(manager + 0x108u, first);
    sho_w177(manager + 0x10Cu, second);
    uint32_t chosen;
    if (first && pl_r8(first + 0x20u)) chosen = first;
    else chosen = widest >= 0 ? pl_u32(m, (uint32_t)widest * 4u) : 0u;
    sho_w177(manager + 0x104u, chosen);
    if (!(++pl_poi_calls & 8191u))
        fprintf(stderr, "PERF PLAYER poi=%llu dispatch=%llu alloc=%llu free=%llu flags=%llu flag_reference=%llu\n",
            (unsigned long long)pl_poi_calls, (unsigned long long)pl_poi_dispatch, (unsigned long long)pl_poi_alloc,
            (unsigned long long)pl_poi_free, (unsigned long long)pl_flag_calls, (unsigned long long)pl_flag_reference);
}
#else
void psp_func_0888F15C(void){ native_reference_0888F15C(); }
#endif

/* ---- 0884EE18, 0884EBDC ---- */
#if SHO_FIX_PLAYER_TRIG
#define TRIG_OPEN 0x089EEA5Cu   /* one trigger open at a time */
static inline float pl_distance2(uint32_t player, const float at[3]){
    const uint32_t p = pl_r32(player + 0x38u) + 0x40u;
    const float x = pl_rf(p) - at[0], y = pl_rf(p + 4u) - at[1], z = pl_rf(p + 8u) - at[2];
    return (x * x + y * y) + z * z;
}
static void pl_trigger_tick(uint32_t t){
    const uint32_t name = pl_r32(t + 0x44u);
    if (name && pl_r8(name)) {
        uint8_t value = 0;
        const int found = pl_flag(name, sho_r177(G_NAME_TRIG_A), &value);
        if (found < 0) {
            pl_flag_reference++;
            psp_cpu.r[4] = t; psp_cpu.r[31] = 0x0884EEACu;
            psp_func_0884EBDC();
            sho_prof_fn = 0x0884EE18u;
            return;
        }
        if (!found || value != (uint8_t)pl_r8(t + 0x48u)) return;
    }
    const float radius = pl_rf(pl_r32(t + 8u) + 0xE8u);
    const uint32_t player = sho_r177(G_PLAYER);
    const uint32_t open = pl_r8(t + 0x60u);
    if (!open && !psp_read8(TRIG_OPEN) && pl_r32(sho_r177(0x089EFDA8u) + 8u) < 3u) {
        if (!player) return;
        const uint32_t p = pl_r32(t + 0x38u) + 0x40u;
        const float at[3] = { pl_rf(p), pl_rf(p + 4u), pl_rf(p + 8u) };
        const float d2 = pl_distance2(player, at);
        const float inner = radius + 2.0f, outer = 6.0f + inner;
        if (!(d2 <= outer * outer) || d2 <= inner * inner) return;
        psp_cpu.r[4] = t; psp_cpu.r[31] = 0x0884ED4Cu;
        psp_func_0884EB74();
        sho_prof_fn = 0x0884EE18u;
        psp_write8(t + 0x60u, 1u);
        psp_write8(TRIG_OPEN, 1u);
        return;
    }
    const uint32_t spawned = pl_r32(t + 0x64u);
    if (!open || !player || !spawned) return;
    const uint32_t p = pl_r32(spawned + 0x30u + 0x38u) + 0x40u;
    const float at[3] = { pl_rf(p), pl_rf(p + 4u), pl_rf(p + 8u) };
    const float far = (radius + 2.0f) + 6.0f;
    if (pl_distance2(player, at) <= far * far) return;
    psp_cpu.r[4] = t; psp_cpu.r[31] = 0x0884EDF4u;
    psp_func_0884EBA4();
    sho_prof_fn = 0x0884EE18u;
    psp_write8(t + 0x60u, 0u);
}
void psp_func_0884EE18(void){
    sho_prof_fn = 0x0884EE18u;
    const uint32_t t = psp_cpu.r[4], message = pl_r32(psp_cpu.r[5]);
    if (message == sho_r177(0x08D8B5B0u)) {
        const uint32_t target = pl_r32(t + 0x50u);
        if (target) { psp_cpu.r[4] = target; psp_cpu.r[5] = 0u; psp_cpu.r[31] = 0x0884EE60u; psp_func_0890D070(); }
    } else if (message == sho_r177(0x08D8B5B8u)) {
        const uint32_t target = pl_r32(t + 0x50u);
        if (target) { psp_cpu.r[4] = target; psp_cpu.r[31] = 0x0884EE8Cu; psp_func_0890D100(); }
    } else if (message == sho_r177(MSG_TICK)) {
        pl_trigger_tick(t);
    } else if (message == sho_r177(0x08D8B0D8u)) {
        psp_write8(TRIG_OPEN, 0u);
    }
}
#else
void psp_func_0884EE18(void){ native_reference_0884EE18(); }
#endif

/* ---- 088982F8 ---- */
#if SHO_FIX_PLAYER_PAD
void psp_func_088982F8(void){
    sho_prof_fn = 0x088982F8u;
    const uint32_t pad = psp_cpu.r[4];
    psp_cpu.r[4] = pad + 0x48u; psp_cpu.r[5] = 8u;
    psp_cpu.r[31] = 0x08898314u; psp_cpu.pc = 0x08898310u;
    psp_import_089DA6B0();
    sho_prof_fn = 0x088982F8u;
    if (!psp_cpu.r[2]) {
        sho_w177(pad + 0x4Cu, 0u);
        psp_write8(pad + 0x50u, 0x80u);
        psp_write8(pad + 0x51u, 0x80u);
    }
    uint32_t buttons = pl_r32(pad + 0x4Cu);
    if (psp_read8(0x089F5A40u) && (buttons & 0x6000u)) {   /* swapped confirm and cancel */
        const uint32_t was = buttons;
        buttons &= ~0x6000u;
        if (was & 0x2000u) buttons |= 0x4000u;
        if (was & 0x4000u) buttons |= 0x2000u;
    }
    sho_w177(pad + 0xC8u, buttons);
}
#else
void psp_func_088982F8(void){ native_reference_088982F8(); }
#endif

/* ---- 088990FC ---- */
#if SHO_FIX_PLAYER_INPUT
#define PAD_TAG 0x088990FCu
static inline float pl_stick(uint8_t raw){
    const float v = (128.0f - (float)raw) * 0.0078125f, s = v * v;
    return v <= 0.0f ? -s : s;
}
static inline void pl_action(uint32_t map, uint32_t action, float value){
    if (!pl_r8(map + action + 0x7Au)) return;   /* 088B63C0's first test */
    psp_cpu.f[12] = value; psp_cpu.r[4] = map; psp_cpu.r[5] = action;
    psp_func_088B63C0();
    sho_prof_fn = PAD_TAG;
}
static inline void pl_ui(uint32_t ui, uint32_t what, float value){
    psp_cpu.f[12] = value; psp_cpu.r[4] = ui; psp_cpu.r[5] = what;
    psp_func_088F73AC();
    sho_prof_fn = PAD_TAG;
}
/* Returns 1 when the handler ends here. */
static int pl_pad_tick(uint32_t pad, const uint8_t *h){
    psp_cpu.r[4] = pad; psp_cpu.r[31] = 0x08899164u;
    psp_func_088982F8();
    sho_prof_fn = PAD_TAG;
    uint32_t buttons = pl_u32(h, 0xC8);
    const uint32_t game = sho_r177(0x089EFEB0u);
    if (pl_r32(game + 0x9Cu) && !sho_r177(0x089EEAB0u) && (buttons & 0x309u) == 0x309u) {   /* the reset chord */
        buttons &= ~0x309u;
        sho_w177(pad + 0xC8u, buttons);
        const uint32_t hold = sho_r177(0x089EF7CCu);
        if (!hold) {
            if (!psp_read8(0x089EF7C8u)) {
                psp_write8(0x089EF7C8u, 1u);
                psp_cpu.r[4] = sho_r177(0x089EF088u); psp_cpu.r[5] = 0u; psp_cpu.r[31] = 0x088991F8u;
                psp_func_08881F94();
                sho_prof_fn = PAD_TAG;
            }
            return 1;
        }
        sho_w177(0x089EF7CCu, hold - 1u);
    } else {
        sho_w177(0x089EF7CCu, 15u);
        psp_write8(0x089EF7C8u, 0u);
    }
    if ((buttons & 0x300u) == 0x300u) { buttons &= ~9u; sho_w177(pad + 0xC8u, buttons); }
    static const uint16_t pressed[12][2] = {
        { 0x10u, 0x1u }, { 0x40u, 0x2u }, { 0x80u, 0x4u }, { 0x20u, 0x8u }, { 0x1000u, 0x10u }, { 0x4000u, 0x20u },
        { 0x8000u, 0x40u }, { 0x2000u, 0x80u }, { 0x8u, 0x100u }, { 0x1u, 0x200u }, { 0x100u, 0x400u }, { 0x200u, 0x800u } };
    uint32_t held = 0;
    for (unsigned i = 0; i < 12u; i++) if (buttons & pressed[i][0]) held |= pressed[i][1];
    sho_w177(pad + 0x160u, held);
    if (!psp_read8(0x089EF768u)) {   /* input off */
        sho_w177(pad + 0x4Cu, 0u);
        psp_write8(pad + 0x50u, 0x80u);
        psp_write8(pad + 0x51u, 0x80u);
        return 1;
    }
    const uint32_t ui = sho_r177(0x089F5A48u);
    if (ui && pl_r8(ui + 0x24u)) {   /* a screen with its own cursor */
        const float sx = pl_stick(h[0x50]), sy = pl_stick(h[0x51]);
        pl_ui(ui, 2u, (float)(int32_t)(pl_u32(h, 0xC8) & 8u));
        pl_ui(ui, 3u, sx);
        pl_ui(ui, 4u, sy);
        static const uint16_t step[5][2] = { { 0x4000u, 5u }, { 0x80u, 7u }, { 0x20u, 8u }, { 0x10u, 9u }, { 0x40u, 10u } };
        for (unsigned i = 0; i < 5u; i++) {
            const uint32_t bit = pl_u32(h, 0xC8) & step[i][0];
            if (bit) { pl_ui(ui, step[i][1], (float)(int32_t)bit); break; }
        }
        return 1;
    }
    const uint32_t map = sho_r177(0x089EFEB0u);
    if (map) {   /* 08898F14 */
        static const uint16_t action[12] = { 0x4000u, 0x1000u, 0x8000u, 0x2000u, 0x10u, 0x40u, 0x80u, 0x20u, 0x8u, 0x1u, 0x100u, 0x200u };
        for (unsigned i = 0; i < 12u; i++) pl_action(map, i, (float)(int32_t)(pl_u32(h, 0xC8) & action[i]));
        const float sx = pl_stick(h[0x50]), sy = pl_stick(h[0x51]);
        pl_action(map, 0xCu, sy);
        pl_action(map, 0xDu, sx);
    }
    if (psp_read8(0x089EEAF8u)) {
        psp_cpu.f[12] = pl_stick(h[0x50]); psp_cpu.r[31] = 0x08899448u;
        psp_func_08857F80();
        sho_prof_fn = PAD_TAG;
    }
    return 0;
}
void sho_pad_on_message(uint32_t pad, uint32_t message){   /* msgbus native entry (msgbus.c) */
    sho_prof_fn = PAD_TAG;
    if (sho_r177(0x08D8BC24u) != pad) return;
    const uint8_t *h = pl_span(pad, 0x168u);
    if (!h) { psp_cpu.r[4] = pad; psp_cpu.r[5] = message; native_reference_088990FC(); return; }
    uint32_t id = pl_r32(message);
    if ((id == sho_r177(MSG_TICK) || id == sho_r177(MSG_PAUSED)) && pl_pad_tick(pad, h)) return;
    id = pl_r32(message);
    const uint32_t buttons = pl_u32(h, 0xC8);
    static const uint16_t button[10][2] = {
        { 0xD0u, 0x8u }, { 0xD8u, 0x1u }, { 0xE0u, 0x1000u }, { 0xE8u, 0x4000u }, { 0xF0u, 0x8000u },
        { 0xF8u, 0x2000u }, { 0x100u, 0x10u }, { 0x108u, 0x40u }, { 0x110u, 0x80u }, { 0x118u, 0x20u } };
    for (unsigned i = 0; i < 10u; i++)
        if (id == pl_u32(h, button[i][0])) { sho_w177(message + 4u, buttons & button[i][1] ? 0x3F800000u : 0xBF800000u); return; }
    static const uint16_t axis[3][3] = { { 0x120u, 0x20u, 0x80u }, { 0x128u, 0x10u, 0x40u }, { 0x130u, 0x100u, 0x200u } };
    for (unsigned i = 0; i < 3u; i++)
        if (id == pl_u32(h, axis[i][0])) {
            float v = buttons & axis[i][1] ? 1.0f : 0.0f;
            if (buttons & axis[i][2]) v = v - 1.0f;
            sho_w177(message + 4u, pl_bits(v));
            return;
        }
    if (id == pl_u32(h, 0x138)) { sho_w177(message + 4u, buttons & 0x100u ? 0x3F800000u : 0xBF800000u); return; }
    if (id == pl_u32(h, 0x140)) { sho_w177(message + 4u, buttons & 0x200u ? 0x3F800000u : 0xBF800000u); return; }
    if (id == pl_u32(h, 0x148)) { sho_w177(message + 4u, pl_bits(pl_stick(h[0x50]))); return; }
    if (id == pl_u32(h, 0x150)) { sho_w177(message + 4u, pl_bits(pl_stick(h[0x51]))); return; }
    if (id == pl_u32(h, 0x158)) { sho_w177(message + 4u, (buttons & 0xF3F9u) != 0u); return; }
    if (id == sho_r177(0x08D8AFB8u)) { sho_w177(message + 4u, pl_u32(h, 0x160)); return; }
    if (id == sho_r177(0x08D8BC10u)) {
        const uint8_t x = h[0x50], y = h[0x51];
        sho_w177(message + 4u, x < 100u || x > 150u || y < 100u || y > 150u ? 1u : pl_u32(h, 0x160));
    }
}
void psp_func_088990FC(void){ sho_pad_on_message(psp_cpu.r[4], psp_cpu.r[5]); }
#else
void psp_func_088990FC(void){ native_reference_088990FC(); }
#endif
