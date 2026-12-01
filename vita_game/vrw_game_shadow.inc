/* The boundary's part for the characters' foot shadows: included at the end of vrw_game.c (inside
 * its SHO_VRW block, after vrw_game_im3d.inc: rd32 / rdf / native and the Im3D layout are those
 * files'). shadow_native.c (0886C8A0 and 0886C814 as Vita C over the game's calls) tells it when a
 * silhouette is drawn; vrw_game_im3d.inc gives it the quad's Im3D call.
 *
 * What the game did (REA 0886C480, 0886C8A0, 0886C814, 088EB674, 088EAE94, 088EAF4C, 0886CB40):
 *  - every character owns a shadow object (0886C480): a parallel camera (+0x24) on the screen's
 *    raster, a simplified model (+0x20), a slot 0..7 (+0x18), a quad atomic whose render callback
 *    0886CEE8 draws 0886CB40 with the object's matrix (+0x34);
 *  - 0886C814 at the start of a frame's list: the camera begins, 0898B390(0x3D) points the GE at
 *    the screen's top-left 128 x 128, cleared to 0, the model drawn into it (the silhouette);
 *  - 088EB674(sets, slot + 1, ring): the corner softened into 64 x 64 at x = 960 of the 16-bit
 *    strip (slot + 1) << 17 by sprites of the corner, summed (the first replaces, the others add;
 *    colour only): ring != 0 six sprites of texels 3 + s .. 124 + s, s = (int)(3 sin a),
 *    (int)(3 cos a), a = 0.123 + k pi / 3 (k = 1..6), colour 0x2A each (088EAF4C: sets +0x3C);
 *    ring 0 four sprites of texels i .. 127 + i, i = 0 / 1 in x and y, colour 0x40 (088EAE94);
 *  - 0886CB40, when the world draws the quad atomic: an Im3D fan of 4 vertices (u, v 0 / 1,
 *    grey g = strength x 255) with the Z test on, Z write off, linear, clamped, the strip's 64 x
 *    64 (565) as texture, blend reverse subtract with fixed factors 1, 1: screen - texture x g.
 *
 * Here (no GE list, no strip, nothing read from a PSP frame buffer):
 *  - vrw_game_shadow_begin(slot, matrix) before the camera begins: a pass into the slot's cell of
 *    an effect target with depth (256 x 256: the corner at twice the size; 4 x 2 cells), cleared
 *    to 0; the model's draws (the driver's meshes, the camera's projection) go into it;
 *  - vrw_game_shadow_soften(slot, ring) in place of 088EB674: the cell noted as drawn, with its
 *    ring and the object's matrix (nothing drawn: the softening is done where the quad samples);
 *  - vrw_game_shadows_done() after 0886C8A0: the picture again, once for all cells;
 *  - the quad (shadow_quad): the cell of the object whose matrix the quad names; the game's four
 *    vertices once for each sprite of the softening, sampling that sprite's texels of the cell,
 *    colour g x the sprite's weight, blend reverse subtract ONE / ONE. screen - sum (sprite x g)
 *    is what the PSP's screen - strip x g gave (each subtraction clamps at 0, so their order and
 *    number do not matter). For the quad only: the cell as the texture raster, source and
 *    destination ONE, reverse subtract, no alpha test (the PSP's 565 texture had alpha 1), the
 *    fog colour / the number of sprites (fog, when on, is then subtracted once); the game's
 *    other render states stay (Z test, Z write off, filter, clamp, fog on / off); put back after
 *    (the equation to add).
 * Read from the game: the quad's vertices (Im3D, read only). The matrix pointer and the slot come
 * from shadow_native.c. Nothing written, no game code run. */

#define SHADOW_SLOTS 8u
/* vrw258 (B23): back to the PSP's size. The silhouette is drawn into 128 x 128 as the PSP's corner
 * (was 256 x 256, twice the size: with the PSP's ring of 3 texels it came out four times sharper than the PSP's
 * softened 64 x 64, every arm movement visible); the quad samples each sprite between texels (+0.5: the 2 x 2 average
 * the PSP's 128 -> 64 sprites made), so the shadow is about as soft as the PSP's. The GPU's VRW GPUT then names its
 * pass target:128x128 (no other target has that size). */
#define SHADOW_CELL 128u                  /* the PSP's 128 x 128 corner */
#define SHADOW_W 512u                     /* 4 x 2 cells */
#define SHADOW_H 256u
#define SHADOW_RASTER 0x00005348u         /* the cells' raster key for the Im3D draws: no game raster (those are PSP addresses) */
enum { SHADOW_RS_RASTER = 1, SHADOW_RS_SRCBLEND = 10, SHADOW_RS_DESTBLEND = 11, SHADOW_RS_FOGCOLOR = 15, SHADOW_RS_ATEST = 29 };   /* RwRenderState */
enum { SHADOW_BLEND_ONE = 2, SHADOW_ATEST_ALWAYS = 8 };                                                  /* rwBLENDONE, rwALPHATESTFUNCTIONALWAYS */

static unsigned shadow_target = VRW_FX_TARGET_COUNT;
static int shadow_tried, shadow_bound, shadow_any_open, shadow_taps_made;
static unsigned shadow_open = SHADOW_SLOTS;          /* the cell the pass now draws, SHADOW_SLOTS none */
static uint32_t shadow_open_matrix;
static struct { uint32_t matrix; uint8_t drawn, ring; } shadow_cell[SHADOW_SLOTS];
static float shadow_tap[6][2];                       /* the ring's sprite offsets (088EAF4C) */
static struct { uint64_t begins, opened, refused, softened, soften_refused, resumed, quads, no_cell, quad_refused, draws; } SHD;

static void shadow_report(void){
    static uint64_t at;
    const uint64_t f = vrw_frames_shown() / 300u;
    if (f == at) return;
    at = f;
    fprintf(stderr, "VRW SHADOW begins=%llu opened=%llu refused=%llu softened=%llu soften_refused=%llu resumed=%llu quads=%llu no_cell=%llu quad_refused=%llu draws=%llu target=%u\n",
            (unsigned long long)SHD.begins, (unsigned long long)SHD.opened, (unsigned long long)SHD.refused, (unsigned long long)SHD.softened,
            (unsigned long long)SHD.soften_refused, (unsigned long long)SHD.resumed, (unsigned long long)SHD.quads, (unsigned long long)SHD.no_cell,
            (unsigned long long)SHD.quad_refused, (unsigned long long)SHD.draws, shadow_target);
}
/* shadow_native.c: the silhouette of `slot` is drawn next (the camera has not begun yet) */
void vrw_game_shadow_begin(uint32_t slot, uint32_t matrix){
    shadow_report();
    SHD.begins++;
    shadow_open = SHADOW_SLOTS;
    if (slot >= SHADOW_SLOTS) { SHD.refused++; return; }
    if (!shadow_tried) {
        shadow_tried = 1; shadow_target = vrw_fx_target_new_depth(SHADOW_W, SHADOW_H);
        fprintf(stderr, "VRW SHADOW target=%u\n", shadow_target);
    }
    static const uint8_t none[4] = { 0, 0, 0, 0 };
    if (shadow_target >= VRW_FX_TARGET_COUNT || vrw_fx_pass_room() < 2u
        || !vrw_fx_begin_region(VRW_FX_TARGET0 + shadow_target, SHADOW_CELL * (slot % 4u), SHADOW_CELL * (slot / 4u), SHADOW_CELL, SHADOW_CELL, 1, none)) { SHD.refused++; return; }
    shadow_open = slot; shadow_open_matrix = matrix; shadow_any_open = 1; SHD.opened++;
}
/* shadow_native.c, in place of 088EB674(sets, slot + 1, ring): the cell is drawn. 1 = noted, 0 = its
 * pass was not open (the model went where the camera's draws go without it) */
int vrw_game_shadow_soften(uint32_t slot, int ring){
    if (slot >= SHADOW_SLOTS || slot != shadow_open) { SHD.soften_refused++; return 0; }
    shadow_cell[slot].matrix = shadow_open_matrix; shadow_cell[slot].ring = ring ? 1u : 0u; shadow_cell[slot].drawn = 1;
    shadow_open = SHADOW_SLOTS; SHD.softened++;
    return 1;
}
/* shadow_native.c: 0886C8A0 has drawn its silhouettes */
void vrw_game_shadows_done(void){
    shadow_open = SHADOW_SLOTS;
    if (!shadow_any_open) return;
    shadow_any_open = 0;
    if (vrw_fx_resume_picture()) SHD.resumed++;
}
static float shadow_clamp(float v, float lo, float hi){ return v < lo ? lo : v > hi ? hi : v; }
/* vrw_game_im3d.inc: RwIm3DTransform(verts, n, matrix) of 0886CB40 (the call returning to 0886CE14);
 * 1 = drawn, 0 = not (counted by the caller as refused) */
static int shadow_quad(uint32_t verts, uint32_t n, uint32_t ltm){
    shadow_report();
    SHD.quads++;
    unsigned slot = SHADOW_SLOTS;
    for (unsigned k = 0; k < SHADOW_SLOTS && slot >= SHADOW_SLOTS; k++) if (shadow_cell[k].drawn && ltm && shadow_cell[k].matrix == ltm) slot = k;
    if (slot >= SHADOW_SLOTS) { SHD.no_cell++; return 0; }   /* no silhouette of this object yet */
    const uint8_t *v = n == 4u ? native(verts, 4u * IM3D_STRIDE) : NULL;
    if (!v || shadow_target >= VRW_FX_TARGET_COUNT) { SHD.quad_refused++; return 0; }
    if (!shadow_bound) {   /* the whole target, once: u, v 0..1 over it */
        if (!vrw_texture_show_target(SHADOW_RASTER, VRW_FX_TARGET0 + shadow_target, 0, 0, SHADOW_W, SHADOW_H)) { SHD.quad_refused++; return 0; }
        shadow_bound = 1;
    }
    if (!shadow_taps_made) {   /* 088EAF4C: a += 1.0471975 before each sprite, offsets truncated */
        float a = 0.123f;
        for (unsigned k = 0; k < 6u; k++) { a += 1.0471975f; shadow_tap[k][0] = (float)(int)(sinf(a) * 3.0f); shadow_tap[k][1] = (float)(int)(cosf(a) * 3.0f); }
        shadow_taps_made = 1;
    }
    float world[16]; const float *w = NULL;
    if (native(ltm, 64u) && !(rd32(ltm + 12u) & MAT_IDENTITY)) { for (unsigned k = 0; k < 16u; k++) world[k] = rdf(ltm + 4u * k); w = world; }
    const int ring = shadow_cell[slot].ring;
    const unsigned taps = ring ? 6u : 4u, weight = ring ? 0x2Au : 0x40u;
    const float span = ring ? 121.0f : 127.0f, cx = (float)(SHADOW_CELL * (slot % 4u)), cy = (float)(SHADOW_CELL * (slot / 4u));
    struct { float pos[3], uv[2]; uint8_t rgba[4]; } q[24];
    uint16_t ix[36];
    for (unsigned t = 0; t < taps; t++) {
        const float ax = ring ? 3.0f + shadow_tap[t][0] : (float)(t & 1u), ay = ring ? 3.0f + shadow_tap[t][1] : (float)(t >> 1 & 1u);
        for (unsigned j = 0; j < 4u; j++) {
            const uint8_t *s = v + IM3D_STRIDE * j;
            float uv[2]; memcpy(uv, s + IM3D_UV, sizeof uv);
            memcpy(q[4u * t + j].pos, s + IM3D_POS, sizeof q[0].pos);
            /* the sprite's texel of the corner, between texels (vrw258: the 2 x 2 average of the PSP's 128 -> 64), kept inside the cell */
            q[4u * t + j].uv[0] = (cx + shadow_clamp(ax + uv[0] * span + 0.5f, 0.5f, (float)SHADOW_CELL - 0.5f)) / (float)SHADOW_W;
            q[4u * t + j].uv[1] = (cy + shadow_clamp(ay + uv[1] * span + 0.5f, 0.5f, (float)SHADOW_CELL - 0.5f)) / (float)SHADOW_H;
            for (unsigned c = 0; c < 3u; c++) q[4u * t + j].rgba[c] = (uint8_t)(((unsigned)s[IM3D_RGBA + c] * weight + 127u) / 255u);
            q[4u * t + j].rgba[3] = s[IM3D_RGBA + 3u];
        }
        static const uint16_t fan[6] = { 0, 1, 2, 0, 2, 3 };   /* the game's fan of 4 */
        for (unsigned k = 0; k < 6u; k++) ix[6u * t + k] = (uint16_t)(4u * t + fan[k]);
    }
    uint32_t raster = 0, src = 0, dst = 0, atest = 0, fog = 0;
    (void)vrw_state_get(SHADOW_RS_RASTER, &raster); (void)vrw_state_get(SHADOW_RS_SRCBLEND, &src);
    (void)vrw_state_get(SHADOW_RS_DESTBLEND, &dst); (void)vrw_state_get(SHADOW_RS_ATEST, &atest);
    (void)vrw_state_get(SHADOW_RS_FOGCOLOR, &fog);
    /* fog (when the render states have it on) mixes each sprite towards the fog colour: the fog
     * colour / the sprites, so that their sum subtracts it once, as the PSP's one draw did */
    uint32_t fog_part = fog & 0xFF000000u;
    for (unsigned b = 0; b < 24u; b += 8u) fog_part |= (((fog >> b & 0xFFu) + taps / 2u) / taps) << b;
    (void)vrw_state_set(SHADOW_RS_RASTER, SHADOW_RASTER); (void)vrw_state_set(SHADOW_RS_SRCBLEND, SHADOW_BLEND_ONE);
    (void)vrw_state_set(SHADOW_RS_DESTBLEND, SHADOW_BLEND_ONE); (void)vrw_state_set(SHADOW_RS_ATEST, SHADOW_ATEST_ALWAYS);
    (void)vrw_state_set(SHADOW_RS_FOGCOLOR, fog_part);
    (void)vrw_blend_equation(VRW_BLEND_EQ_REVERSE_SUBTRACT);
    const vrw_im3d_vertices a = { q[0].pos, q[0].uv, q[0].rgba, (uint32_t)sizeof q[0] };
    int ok = vrw_im3d_transform(&a, 4u * taps, w);
    ok = ok && vrw_im3d_render(3u, ix, 6u * taps);   /* a triangle list: the sprites one after another */
    (void)vrw_im3d_end();
    (void)vrw_blend_equation(VRW_BLEND_EQ_ADD);
    (void)vrw_state_set(SHADOW_RS_RASTER, raster); (void)vrw_state_set(SHADOW_RS_SRCBLEND, src);
    (void)vrw_state_set(SHADOW_RS_DESTBLEND, dst); (void)vrw_state_set(SHADOW_RS_ATEST, atest);
    (void)vrw_state_set(SHADOW_RS_FOGCOLOR, fog);
    if (!ok) { SHD.quad_refused++; return 0; }
    SHD.draws++;
    return 1;
}
