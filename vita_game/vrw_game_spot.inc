/* The game's lamps (the flashlight among them) lit by the driver's spot light (vrw_spot_light): the
 * spot step of the flashlight's rewrite. Included at the end of vrw_game.c (its rd32 / rd8 / rdf /
 * native; room_on is vrw_game_room.inc's). BOUNDARY: reads the game's lamp objects in PSP memory,
 * writes nothing, runs no game code.
 *
 * What the PSP's technique did (REA) and is no
 * longer done: the room drawn a second time into a quarter-size light map, each lamp's cone volume
 * into the stencil (08847EFC -> 0884723C), its shadow map drawn from the lamp and compared into the
 * stencil (08846984 -> 0884641C, 08847800), the lit spot added into the light map (08847100 ->
 * 08846B74), the shadows smoothed (08848BE8), the picture multiplied by the map (088EB4E4).
 * Here: 08847EFC, 08846984 and 08848BE8 do nothing (prepare_vrw.py TABLE), the room function skips
 * its light map's calls (flash293.c sho_flash293_skip), the room's picture is drawn lit
 * (vrw_mode_unlit), and 08847100 hands each lamp that is on to the driver as one spot light, which
 * lights the picture's receivers per pixel and shadows them from its own view of the scene.
 *
 * Read from the game: the lamp list 089EE8F4 (+E8 next, +EE on, +10C the lamp's matrix: right, up,
 * at, position; +114 the cone's half angle; +158 its pattern raster), the pattern override 089EE8FC
 * (08846984 copied it to 089EE900 for the frame), the flashlight flag 089EE8E8 (off: the lamp
 * still lights, at 0x20 / 0xFF), the zone (089EF088 +C, its +B0 = 2: lamps cast shadows, the game
 * drew its shadow maps only there).
 * Chosen here, not the game's (its light was two vertex lights, clamped, times the pattern
 * doubled): colour 2 (0x20 / 0xFF x 2 off), fading 1 / (1 + 0.05 d^2) as the game's lights,
 * shadows 0.25..30 along the axis (the game's lamp camera starts at 0.25; its beam volume is 20
 * long), bias 0.02 + 1.5 shadow-map texels x slope (vrw81). */
#define SPOT_LAMPS 0x089EE8F4u
#define SPOT_PATTERN_OVR 0x089EE8FCu
#define SPOT_FLASH_ON 0x089EE8E8u
#define SPOT_ZONE 0x089EF088u
#define SPOT_MAP_FULL 0x089EE905u
static struct { uint64_t calls, lamps, lit, no_pattern, refused, draws, shadowed; uint64_t last; } SPL;
static int vrw_mode_unlit(uint32_t mode){ return (mode & 1u) && !(room_on && (mode & 0xFFu) == 0x69u); }
static void spot_report(void){
    const uint64_t f = vrw_frames_shown();
    if (f / 300u == SPL.last / 300u) return;
    SPL.last = f;
    fprintf(stderr, "VRW LAMPSPOT calls=%llu lamps=%llu lit=%llu no_pattern=%llu refused=%llu draws=%llu shadowed=%llu\n",
            (unsigned long long)SPL.calls, (unsigned long long)SPL.lamps, (unsigned long long)SPL.lit, (unsigned long long)SPL.no_pattern,
            (unsigned long long)SPL.refused, (unsigned long long)SPL.draws, (unsigned long long)SPL.shadowed);
}
static int spot_unit(const float *v, float *out){
    const float n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(n > 1e-6f)) return 0;
    for (unsigned i = 0; i < 3u; i++) out[i] = v[i] / n;
    return 1;
}
/* 08847EFC, 08846984 (a0: the frame), 08848BE8: nothing of the PSP's technique is needed */
int vrw_game_lamps_none(void){ return 0; }
/* 08847100: each lamp that is on, a spot light */
int vrw_game_lamps_light(void){
    SPL.calls++; spot_report();
    const uint32_t zm = rd32(SPOT_ZONE), z = zm ? rd32(zm + 0xCu) : 0u;
    const int shadows = z && rd32(z + 0xB0u) == 2u;
    const uint32_t ovr = rd32(SPOT_PATTERN_OVR);
    const float c = rd8(SPOT_FLASH_ON) ? 2.0f : 2.0f * 32.0f / 255.0f;
    unsigned n = 0;
    for (uint32_t l = rd32(SPOT_LAMPS); l && n < 16u; l = rd32(l + 0xE8u), n++) {
        if (!rd8(l + 0xEEu)) continue;
        SPL.lamps++;
        const uint32_t pattern = ovr ? ovr : rd32(l + 0x158u);
        {   /* vrw260 (P2 DIAGNOSTIC): VRW SPOTPAT at each change of a lit lamp's pattern: the override
             * (SPOT_PATTERN_OVR), the lamp's own (+0x158), the one used and its raster size (RwRaster +0xC / +0x10), the cone's
             * half angle. At most 60 lines. Read only. */
            static uint32_t pat_last; static unsigned pat_lines;
            if (pattern != pat_last && pat_lines < 60u) {
                pat_last = pattern; pat_lines++;
                fprintf(stderr, "VRW SPOTPAT frame=%llu lamp=%08X override=%08X own=%08X used=%08X size=%ux%u half_angle=%.4f flash=%u\n",
                        (unsigned long long)vrw_frames_shown(), (unsigned)l, (unsigned)ovr, (unsigned)rd32(l + 0x158u), (unsigned)pattern,
                        pattern ? (unsigned)rd32(pattern + 0xCu) : 0u, pattern ? (unsigned)rd32(pattern + 0x10u) : 0u, (double)rdf(l + 0x114u), (unsigned)rd8(SPOT_FLASH_ON));
            }
        }
        if (!pattern) { SPL.no_pattern++; continue; }   /* the game drew no light without one (08846B74) */
        const float *m = rd32(l + 0x10Cu) ? (const float *)native(rd32(l + 0x10Cu), 64u) : NULL;
        const float ta = tanf(rdf(l + 0x114u));
        vrw_spot s; memset(&s, 0, sizeof s);
        float r[3];
        if (!m || !(ta > 1e-6f) || !spot_unit(m, r) || !spot_unit(m + 4, s.up) || !spot_unit(m + 8, s.at)) { SPL.refused++; continue; }
        for (unsigned i = 0; i < 3u; i++) { s.right[i] = -r[i]; s.pos[i] = m[12u + i]; s.colour[i] = c; }   /* the pattern as the game laid it */
        s.tan_half = ta;
        s.att[0] = 1.0f; s.att[1] = 0.0f; s.att[2] = 0.05f;
        s.pattern = pattern;
        s.shadow = shadows; s.near_z = 0.25f; s.far_z = 30.0f; s.bias[0] = 0.02f; s.bias[1] = 1.5f;
        s.map_full = rd8(SPOT_MAP_FULL) != 0;   /* vrw126: the game's light map 480 x 272 (else 256 x 160; 0887FC84) */
        { static int lbc_read; if (!lbc_read) { lbc_read = 1; FILE *f = fopen("ux0:data/sho_native/vrw_lbcorner.txt", "rb"); int ch = 0; if (f) { ch = fgetc(f); fclose(f); } vrw_spot_lb_corner(ch != '0');
          f = fopen("ux0:data/sho_native/vrw_lbhalf.txt", "rb"); ch = 0; if (f) { ch = fgetc(f); fclose(f); } vrw_spot_lb_half(ch != '0'); } }   /* vrw233, vrw234; vrw235: 480x272 unless the file says 0 */
        const uint32_t drawn = vrw_spot_light(&s);
        SPL.draws += drawn; SPL.lit++;
        if (shadows) SPL.shadowed++;
    }
    return 0;
}
