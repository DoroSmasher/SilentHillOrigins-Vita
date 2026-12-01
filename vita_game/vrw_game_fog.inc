/* The boundary of the street fog (2026-11-15): included by vrw_game.c inside its SHO_VRW block
 * (rd32 / rdf / rd8 / native are that file's). The fog itself is fog_native.inc (its own state, no
 * game memory); this file only reads what the game knows and hands it over as plain values.
 *
 * The game's four fog calls go here (prepare_vrw.py TABLE; their PSP bodies never run):
 *   08863E34 (field, context)  -> vrw_game_cloud_update   a field's parameters and a step
 *   088647AC (context)         -> vrw_game_cloud_mask     the mask
 *   08864ED4 (context)         -> vrw_game_cloud_lit      the lamp-lit puffs
 *   088EC20C (list, camera, rgb) -> vrw_game_fog_composite the composite
 *
 * Read only, never written: a field's parameters (+0x48 texture, +0x50..+0x80 its two layers,
 * +0x94..+0xA8 its motion, +0xB0 follow, its frame's height +0x38 -> +0x44), the update's time step
 * (context +8) and the player (context +0x14 -> frame +0x38 -> +0x40..+0x48), the current camera
 * (engine -> camera -> frame matrix +0x10, near plane +0x80), the lamps (+0xE8 next, +0xEE on, +0x38
 * frame), the fog-only flag. No game code is called. What the game's own code still does around
 * the fog (its street function's mask target calls and depth passes, the field object's class)
 * is unchanged by this file. */
#include <stdio.h>
#include "fog_native.inc"

#define FOG_LAMPS 0x089EE8F4u       /* the lamps' list */
#define FOG_ONLY 0x089EE90Du        /* the street: clear the frame, white fog (the frame = the mask) */
#define FOG_FIELDS 0x089EEC48u      /* the game's list of field objects (+0x40 next) */
/* vrw96: the debug menu's FOG modes (debug.c): 0 on, 1 all off, 2 distance fog off, 3 the layer off
 * (mask, lamp-lit puffs, composite), 4 the composite off, 5 the lamp-lit puffs off, 6 auto: 0..5 in
 * turn, 300 frames each. VRW FOGAB: the mean frame interval per mode (the frames this file saw). */
extern volatile int sho_debug_fog_mode;
/* vrw110: 7 on without the depth slices (the one-layer mask), 8 on with the slices and without them in turn, 300 frames each */
/* vrw169: 9 = on, layer A built on the game thread at the mask (fog_native.inc fogk_off) */
static unsigned fog_mode(void){ const unsigned r = (unsigned)sho_debug_fog_mode % 10u, m = r >= 7u ? 0u : r; return m == 6u ? (unsigned)(vrw_frames_shown() / 300u % 6u) : m; }
static int fog_by_depth(void){ const unsigned r = (unsigned)sho_debug_fog_mode % 10u; return r == 7u ? 0 : r == 8u ? (int)(vrw_frames_shown() / 300u % 2u == 0u) : 1; }
#define FOG_DIST_OFF(m) ((m) == 1u || (m) == 2u)
#define FOG_MASK_OFF(m) ((m) == 1u || (m) == 3u)
#define FOG_COMP_OFF(m) ((m) == 1u || (m) == 3u || (m) == 4u)
#define FOG_LIT_OFF(m) ((m) == 1u || (m) == 3u || (m) == 5u)
static struct { uint64_t frame, t, tick, n[7], us[7]; unsigned mode; } FAB_;   /* vrw98: [6] = on with the half-size mask */
/* vrw100 (diagnostic): the debug menu's POSTFX modes (debug.c): 0 on (the baked grain), 1 the old grain (its
 * table read per pixel), 2 all off (bloom, brightness, tone, multiply, grain, vignette), 3 auto: 0..2 in turn,
 * 300 frames each (vrw99d: at the truck only the grain runs; bloom, brightness, tone off alone: no change).
 * VRW PFXAB: the mean frame interval per mode, per 300 frames (with the fog as the FOG mode leaves it). */
extern volatile int sho_debug_pfx_mode;
extern volatile int sho_debug_travis_mode;   /* vrw105 (debug.c): 0 the PS2 model, 1 the game's, 2 A/B */
/* vrw105, PS2 pack (2026-11-30): our own models from the PS2 version. ux0:data/sho_native/ps2/ps2pack.bin: its index
 * read once, then one model's bytes a frame at most, the one the driver asks for (vrw_own_next_load: a draw met it);
 * without it the older travis.bin (Travis only), read whole once; neither: the game's models. No game memory. */
static FILE *own_pack;
static void own_load_once(void){
    static int tried;
    if (!tried) {
        tried = 1;
        own_pack = fopen("ux0:data/sho_native/ps2/ps2pack.bin", "rb");
        if (own_pack) {
            uint8_t h[48], *b = NULL; uint32_t ib = 0; int ok = 0;
            if (fread(h, 1, sizeof h, own_pack) == sizeof h && memcmp(h, "SHP1", 4) == 0)
                ib = (uint32_t)h[40] | (uint32_t)h[41] << 8 | (uint32_t)h[42] << 16 | (uint32_t)h[43] << 24;   /* the index's bytes */
            if (ib >= sizeof h && ib < (1u << 20) && (b = malloc(ib)) != NULL && fseek(own_pack, 0, SEEK_SET) == 0 && fread(b, 1, ib, own_pack) == ib)
                ok = vrw_own_pack_index(b, ib);
            free(b);
            if (!ok) { fprintf(stderr, "VRW OWN ps2pack.bin not read\n"); fclose(own_pack); own_pack = NULL; }
        }
        if (!own_pack) {
            FILE *f = fopen("ux0:data/sho_native/ps2/travis.bin", "rb");
            if (!f) { fprintf(stderr, "VRW OWN no ps2pack.bin, no travis.bin: the game's models\n"); return; }
            fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
            uint8_t *b = n > 0 && n < (8L << 20) ? malloc((size_t)n) : NULL;
            if (b && fread(b, 1, (size_t)n, f) == (size_t)n) vrw_own_model(0u, b, (uint32_t)n);
            else fprintf(stderr, "VRW OWN travis.bin not read (%ld bytes)\n", n);
            free(b); fclose(f);
        }
    }
    if (!own_pack) return;
    uint32_t off = 0, bytes = 0;
    const int m = vrw_own_next_load(&off, &bytes);
    if (m < 0) return;
    uint8_t *b = bytes && bytes < (16u << 20) ? malloc(bytes) : NULL;
    const int ok = b && fseek(own_pack, (long)off, SEEK_SET) == 0 && fread(b, 1, bytes, own_pack) == bytes;
    vrw_own_model_load((unsigned)m, ok ? b : NULL, bytes);
    free(b);
}
/* vrw104: the grain a texel a pixel: menu 0 (the default) 1 byte a texel (rows; vrw103d at the truck 18.27 ms against
 * 20.5 for 4 bytes, 17.2 all off), 1 4 bytes, 2 1 byte swizzled, 3 the shader's noise; 4 all off, 5 auto (0..4) */
static unsigned pfx_mode(void){ const unsigned m = (unsigned)sho_debug_pfx_mode % 8u; return m == 5u ? (unsigned)(vrw_frames_shown() / 300u % 5u) : m; }
#define PFX_OFF_ALL(m) ((m) == 4u)
/* vrw168: menu 6 = the fight film off: the grain's tint multiply (a whole-screen draw while its destination colour
 * +10 is not grey: monsters about) and the static (088EA824, while the strength +18 > 0); the plain grain stays.
 * Menu 7 = every grain off (088EA4D0 / 088EA824 with the dust, scratches, jitter). */
#define PFX_OFF_FIGHTFILM(m) ((m) == 6u)
#define PFX_OFF_GRAIN(m) ((m) == 4u || (m) == 7u)
#define PFX_OFF_BLOOM(m) ((m) == 4u)
#define PFX_OFF_BRIGHT(m) ((m) == 4u)
#define PFX_OFF_TONE(m) ((m) == 4u)
#define PFX_GRAIN_OLD(m) 0
#define PFX_GRAIN_KIND(m) ((m) == 0u ? 1u : (m) == 1u ? 0u : (m) < 4u ? (m) : 1u)
static struct { uint64_t frame, t, n[5], us[5]; unsigned mode; } PAB_;
static void pfx_ab_note(void){
    const uint64_t f = vrw_frames_shown();
    if (f == PAB_.frame) return;
    const unsigned mode = pfx_mode();
    const uint64_t t = vrw_cpu_now();
    if (PAB_.frame && f == PAB_.frame + 1u && PAB_.mode == mode && mode < 5u) { PAB_.n[mode]++; PAB_.us[mode] += t - PAB_.t; }   /* vrw168: modes 6, 7 not in the 5 slots */
    if (PAB_.frame / 300u != f / 300u) {
        static const char *const nm[5] = { "grain_p8", "grain_rgba", "grain_p8swz", "grain_shader", "all_off" };
        char line[300]; unsigned n = (unsigned)snprintf(line, sizeof line, "VRW PFXAB menu=%d fog_menu=%d", sho_debug_pfx_mode, sho_debug_fog_mode);
        for (unsigned k = 0; k < 5u && n < sizeof line - 40u; k++)
            n += (unsigned)snprintf(line + n, sizeof line - n, " %s=%.2fms/%llu", nm[k], PAB_.n[k] ? PAB_.us[k] / 1000.0 / (double)PAB_.n[k] : 0.0, (unsigned long long)PAB_.n[k]);
        fprintf(stderr, "%s\n", line);
        memset(PAB_.n, 0, sizeof PAB_.n); memset(PAB_.us, 0, sizeof PAB_.us);   /* per 300 frames: one place of the camera, not the session's mean */
    }
    PAB_.frame = f; PAB_.t = t; PAB_.mode = mode;
}
static void fog_ab_note(unsigned mode){
    const uint64_t f = vrw_frames_shown();
    if (f == FAB_.frame) return;
    if (mode == 0u && fogn_small_now()) mode = 6u;   /* vrw98 */
    const uint64_t t = vrw_cpu_now();
    if (FAB_.frame && f == FAB_.frame + 1u && FAB_.mode == mode && mode < 7u) { FAB_.n[mode]++; FAB_.us[mode] += t - FAB_.t; }
    FAB_.frame = f; FAB_.t = t; FAB_.mode = mode;
    if (f / 300u != FAB_.tick) {
        FAB_.tick = f / 300u;
        static const char *const nm[7] = { "on", "all_off", "dist_off", "layer_off", "comp_off", "lit_off", "on_small_mask" };
        char line[400]; unsigned n = (unsigned)snprintf(line, sizeof line, "VRW FOGAB menu=%d", sho_debug_fog_mode);
        for (unsigned k = 0; k < 7u && n < sizeof line - 40u; k++)
            n += (unsigned)snprintf(line + n, sizeof line - n, " %s=%.2fms/%llu", nm[k], FAB_.n[k] ? FAB_.us[k] / 1000.0 / (double)FAB_.n[k] : 0.0, (unsigned long long)FAB_.n[k]);
        fprintf(stderr, "%s\n", line);
    }
}
/* vrw95: the scene's depth in the fog mask (vrw90-94): off again (vrw93d/94d at the truck: 4 ms whole
 * world, 1.6 ms objects only); 1 = back on */
#define FOG_DEPTH_PASS 0
/* vrw167: B: the street scene 08880008 draws the world again into the fog mask (REA: 0898B390(0x15),
 * 088E0E88, 089655D0(camera, 0x83) at 08880128, 08965B9C(0xD, 3) at 08880138). Without the depth pass the driver
 * refuses every one of its meshes, so the sectors' pass (08880128) is skipped while the target is closed
 * (flash293.c sho_flash293_skip). The objects' pass (08880138) stays: the transparent list the screen draws after
 * the scene (08880230 -> 088E1034) is filled by it (088E0E88 empties the list just before). Proof that the sectors'
 * pass puts nothing into that list: while it runs (bench "maskskip off") the transparent pushes are counted
 * (hot_c_native.c 088E0B3C -> 088E0400), VRW MASKWALK pushes_while_ran= must stay 0. */
extern volatile int sho_bench_maskskip_off __attribute__((weak));
int vrw_draw_target(uint32_t *w, uint32_t *h);
volatile int sho_vrw_maskwalk_live;
volatile uint64_t sho_vrw_maskwalk_pushes;
static uint64_t maskwalk_skipped, maskwalk_ran;
int sho_vrw_maskwalk_skip(void){
    uint32_t w = 0, h = 0;
    if (FOG_DEPTH_PASS || (&sho_bench_maskskip_off && sho_bench_maskskip_off) || vrw_draw_target(&w, &h)) { maskwalk_ran++; sho_vrw_maskwalk_live = 1; return 0; }
    maskwalk_skipped++; return 1;
}
void sho_vrw_maskwalk_done(void){ sho_vrw_maskwalk_live = 0; }

/* the game's field objects -> the fog's slots; a field no longer in the game's list leaves the fog */
static struct { uint32_t obj; unsigned slot; } FM[FOGN_FIELDS];
static void fog_prune(void){
    for (unsigned i = 0; i < FOGN_FIELDS; i++) {
        if (!FM[i].obj) continue;
        int live = 0;
        for (uint32_t f = rd32(FOG_FIELDS), guard = 0; f && guard < 64u && !live; f = rd32(f + 0x40u), guard++) live = f == FM[i].obj;
        if (!live) { fogn_close(FM[i].slot); FM[i].obj = 0; }
    }
}
static unsigned fog_slot_of(uint32_t obj){
    for (unsigned i = 0; i < FOGN_FIELDS; i++) if (FM[i].obj == obj) return FM[i].slot;
    fog_prune();
    for (unsigned i = 0; i < FOGN_FIELDS; i++) if (!FM[i].obj) {
        const unsigned s = fogn_open();
        if (s >= FOGN_FIELDS) return FOGN_FIELDS;
        FM[i].obj = obj; FM[i].slot = s;
        return s;
    }
    return FOGN_FIELDS;
}
static float fog_player[3]; static int fog_player_ok;   /* vrw91: the player as the last update read it */
static uint64_t fog_tick_n;
static void fog_tick(void){
    const uint64_t f = vrw_frames_shown() / 300u;
    if (f == fog_tick_n) return;
    fog_tick_n = f;
    fogn_report();
    fogk_report();   /* vrw169 */
    { extern uint64_t vrw_game_early_off;
      fprintf(stderr, "VRW MASKWALK early_off=%llu skipped=%llu ran=%llu pushes_while_ran=%llu\n", (unsigned long long)vrw_game_early_off,
              (unsigned long long)maskwalk_skipped, (unsigned long long)maskwalk_ran, (unsigned long long)sho_vrw_maskwalk_pushes); }
}
static int fog_view_now(fogn_view *k){
    const uint32_t engine = rd32(VRW_ENGINE), cam = engine ? rd32(engine) : 0u, frame = cam ? rd32(cam + 4u) : 0u;
    const float *m = frame ? native(frame + 0x10u, 64u) : NULL;
    if (!m) return 0;
    memcpy(k->m, m, sizeof k->m);
    k->near_z = rdf(cam + 0x80u);
    return 1;
}

int vrw_game_cloud_update(uint32_t obj, uint32_t ctx){
    fog_tick();
    if (!obj) return 0;
    const unsigned slot = fog_slot_of(obj);
    if (slot >= FOGN_FIELDS) return 0;
    fogn_params p;
    const uint32_t own = rd32(obj + 0x38u);
    p.texture = (vrw_id)rd32(obj + 0x48u);
    p.na = rd32(obj + 0x50u); p.radius_a = rdf(obj + 0x54u); p.height = rdf(obj + 0x58u); p.bright_a = rdf(obj + 0x5Cu);
    p.band_a = rdf(obj + 0x60u); p.size_a = rdf(obj + 0x64u);
    p.nb = (int32_t)rd32(obj + 0x6Cu) > 0 ? rd32(obj + 0x6Cu) : 0u; p.radius_b = rdf(obj + 0x70u); p.height_b = rdf(obj + 0x74u);
    p.bright_b = rdf(obj + 0x78u); p.band_b = rdf(obj + 0x7Cu); p.size_b = rdf(obj + 0x80u);
    p.fall = rdf(obj + 0x94u); p.drift_speed = rdf(obj + 0x98u); p.noise = rdf(obj + 0x9Cu); p.wind_speed = rdf(obj + 0xA0u);
    p.drift_turn = rdf(obj + 0xA4u); p.wind_turn = rdf(obj + 0xA8u);
    p.follow = rd32(obj + 0xB0u) != 0u;
    p.own_y = own ? rdf(own + 0x44u) : 0.0f;
    fogn_set(slot, &p);
    fogn_step in; memset(&in, 0, sizeof in);
    const uint32_t player = ctx ? rd32(ctx + 0x14u) : 0u, pf = player ? rd32(player + 0x38u) : 0u;
    in.dt = ctx ? rdf(ctx + 8u) : 0.0f;
    in.has_player = pf != 0u;
    if (pf) { in.player[0] = rdf(pf + 0x40u); in.player[1] = rdf(pf + 0x44u); in.player[2] = rdf(pf + 0x48u); }
    if (pf) { memcpy(fog_player, in.player, sizeof fog_player); fog_player_ok = 1; }   /* vrw91 */
    fogn_update(slot, &in);
    return 0;
}
/* vrw169: after the street's world draw (08880008, jal 0888006C: prepare_flash293.py), layer A to the worker */
void sho_fog_kick(void){
    if (FOG_MASK_OFF(fog_mode()) || FOG_DEPTH_PASS || !rd32(FOG_FIELDS)) return;
    fogn_view k;
    if (fog_view_now(&k)) fogk_kick(&k);
}
int vrw_game_cloud_mask(uint32_t ctx){
    (void)ctx;
    fog_tick();
    if (FOG_MASK_OFF(fog_mode())) return 0;   /* vrw96 */
    fog_prune();
    fogn_view k;
    fogn_mask(fog_view_now(&k) ? &k : NULL);
    return 0;
}
int vrw_game_cloud_lit(uint32_t ctx){
    (void)ctx;
    fog_tick();
    if (FOG_LIT_OFF(fog_mode())) return 0;   /* vrw96 */
    /* vrw262 (P2): as the game, only the fields in its list now: a zone without fields (the mirror
     * room HO_2_ROOM205) drew the street's field kept in our slots (fog_prune ran only when a new field came), its lit
     * puffs a milky veil in front of the player (vrw261 log: FOGN updates and mask_calls stopped there, lit_puffs grew) */
    fog_prune();
    if (!rd32(FOG_FIELDS)) return 0;
    uint32_t lamp = rd32(FOG_LAMPS);
    for (unsigned guard = 0; lamp && !rd8(lamp + 0xEEu) && guard < 256u; guard++) lamp = rd32(lamp + 0xE8u);
    float lm[16]; const float *src = lamp ? native(rd32(lamp + 0x38u) + 0x10u, 64u) : NULL;
    if (src) memcpy(lm, src, sizeof lm);
    fogn_view k;
    fogn_lit(fog_view_now(&k) ? &k : NULL, src ? lm : NULL);
    return 0;
}
/* vrw90: the buffer the game draws into now (vrw_game_draw_buffer, through vrw_game_room.inc
 * room_buffer): the fog mask 04170000 (0898B390(0x15)) while the zone has fog fields starts the
 * scene's depth in the mask (fog_native.inc fogn_depth_begin); any other buffer ends it. */
static void fog_buffer(uint32_t fbp, int on_screen){
    const unsigned mode = fog_mode();   /* vrw96: the distance fog follows the debug modes; the frames timed per mode */
    vrw_fog_off(FOG_DIST_OFF(mode));
    fogn_slices_want = fog_by_depth();   /* vrw110 */
    own_load_once(); vrw_own_mode(sho_debug_travis_mode % 3);   /* vrw105 */
    { extern volatile int sho_debug_other_mode; vrw_own_other_mode(sho_debug_other_mode & 1); }   /* cam11: OTHER MODELS */
    fog_ab_note(mode);
    pfx_ab_note();   /* vrw99 */
    /* vrw94 (diagnostic A/B): no depth pass in even 300-frame phases (the fog as vrw89d, colour fixed);
     * in odd ones the depth pass with objects only (fog_native.inc). vrw93d at the truck: none 21.5 ms,
     * the whole world's depth 25.5 ms. VRW DEPTHPROG / DEPTHTGT per mode. */
    if (FOG_DEPTH_PASS && !on_screen && (fbp & 0x00FFFFFFu) == 0x00170000u && rd32(FOG_FIELDS)) {
        fogn_view k;
        const int view = fog_view_now(&k);
        fogn_depth_begin(view ? &k.m[12] : NULL, fog_player_ok ? fog_player : NULL);
    }
    else (void)fogn_depth_end(1);
}
int vrw_game_fog_composite(uint32_t list, uint32_t camera, uint32_t rgb){
    (void)list; (void)camera;
    fog_tick();
    if (FOG_COMP_OFF(fog_mode())) return 0;   /* vrw96 */
    /* vrw90: the GE's colour order, 0xBBGGRR: 08880008 builds it as field +0xE0 << 16 | +0xE1 << 8 |
     * +0xE2 and 088EC20C gives it to 08981D60 (the GE's fixed blend colour, command 0xE0); red is the
     * low byte. Before vrw90 red and blue were swapped (the house's warm fog came out blue). */
    const uint8_t c[3] = { (uint8_t)rgb, (uint8_t)(rgb >> 8), (uint8_t)(rgb >> 16) };
    fogn_composite(c, (rgb & 0xFFFFFFu) == 0xFFFFFFu && rd8(FOG_ONLY) != 0u);
    return 0;
}
