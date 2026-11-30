/* The boundary's part of the room mirror (HO_2_Room205 and its "_D" version), included at the end
 * of vrw_game.c after vrw_game_room.inc (that file's room_on; this file's helpers rd32 / call).
 * BOUNDARY: reads the game's mirror pointer, calls the game's own atomic walk; not native.
 *
 * What the game does (REA 0887FC84, 08849058, 08848DB0 -> 08848030 -> 088460B8):
 *  - 0887FC84, the room function, after render list 3 (on the screen: the light map is closed by
 *    0898B390(0) before): 08849058 = the mirror's stencil mask. If the mirror *089EE914 (made by
 *    08848C98) is 0: returns 0. Else stencil test on, StencilFunc(always, 0xF1, 0xFF), StencilOp
 *    (fail zero, depth fail zero, pass replace), RwRenderStateSet(ZWRITEENABLE, 0), sceGuPixelMask
 *    (0xFFFFFF: no colour written), the mirror's clump (+0x48) walked by 0895AFEC with 08845070
 *    (08965CBC(atomic, 0): the atomic's pipeline, the driver's mesh callbacks), pixel mask 0,
 *    ZWRITEENABLE 1, stencil test off, StencilOp keep; returns 0xF1;
 *  - 0887FC84 then: StencilOp(keep), StencilFunc(equal, 0xF1, 0xFF), stencil test on, render list
 *    0x40 (the reflection: CPlayerReflector's clone of Travis), stencil test off; after it only
 *    FOGENABLE 0 (0887FBDC) and 088EB970 (GE only) before the room function returns;
 *  - later, the transparent list (kind 4, the mirror's method 08848DB0): 08848030 calls, for each
 *    lamp on (+0xEE) with a cookie (+0x158), 088460B8(k = mirror +0x44 in f12, lamp, atomic): the
 *    lamp's glint on the glass (RwRenderStateSet raster = the cookie, ZTESTENABLE 1, ZWRITEENABLE
 *    0; the rest GE only: lighting off, colour doubled, blend source x (k x 50) / 255 +
 *    destination, the cookie projected from the lamp's matrix +0x10C, the atomic drawn with
 *    08965CBC(atomic, 7)).
 * The stencil, pixel mask and the glint's blend and projection are GE only: under the driver the
 * glass was drawn in its own colour (the white), the reflection over it unclipped, and with a lamp
 * on the glass again, opaque.
 *
 * Here (prepare_vrw.py TABLE):
 *  - 08849058 -> vrw_game_mirror_mask: the same with RenderWare's stencil states (21 on, 25
 *    function, 26 reference, 27 mask, 28 write mask, 22 / 23 / 24 operations: 1 keep, 2 zero,
 *    3 replace; functions 3 equal, 8 always) and the driver's own blend DEPTH_ONLY (no colour)
 *    around the game's walk; then the stencil test "equal 0xF1, keep" left on for list 0x40,
 *    taken off (the states as before the mask) when the room function ends (vrw_game_room(0)
 *    -> mirror_room_end). Outside the room function (no such caller known) not left on.
 *  - 088460B8 -> vrw_game_mirror_glint: the three render states the game sets (they stay set for
 *    the draws after it, as in the game); the glint itself is not drawn yet (counted): the driver
 *    has no draw of one object with a texture projected from its positions.
 *
 * Reads: *089EE914 (the mirror), mirror +0x48 (its clump), lamp +0x158 (the cookie raster).
 * Writes: nothing. Game code called: 0895AFEC with the game's callback 08845070 (the walk the
 * game's 08849058 made). */
#define MIRROR_OBJECT 0x089EE914u   /* the room's mirror object (08848C98), 0 = none */
#define MIRROR_WALK 0x0895AFECu     /* the clump's atomics, each through a callback (0 ends) */
#define MIRROR_DRAW 0x08845070u     /* the game's callback: 08965CBC(atomic, 0) */
#define MIRROR_REF 0xF1u            /* the stencil value of the glass */
enum { MR_RASTER = 1u, MR_ZTEST = 6u, MR_ZWRITE = 8u };
static const uint32_t mr_rs[] = { 21u, 22u, 23u, 24u, 25u, 26u, 27u, 28u };   /* the stencil states, 21..28 */
#define MR_NRS (sizeof mr_rs / sizeof mr_rs[0])
static uint32_t mr_saved[MR_NRS];
static int mr_armed;
static struct { uint64_t masks, armed, ended, no_clump, outside, glints; uint64_t last; } MR;
static void mr_report(void){
    const uint64_t f = vrw_frames_shown();
    if (f / 300u == MR.last / 300u) return;
    MR.last = f;
    fprintf(stderr, "VRW MIRROR masks=%llu armed=%llu ended=%llu no_clump=%llu outside=%llu glints_not_drawn=%llu\n",
            (unsigned long long)MR.masks, (unsigned long long)MR.armed, (unsigned long long)MR.ended,
            (unsigned long long)MR.no_clump, (unsigned long long)MR.outside, (unsigned long long)MR.glints);
}
static void mr_stencil(uint32_t func, uint32_t ref, uint32_t mask, uint32_t wmask, uint32_t fail, uint32_t zfail, uint32_t pass){
    (void)vrw_state_set(21u, 1u); (void)vrw_state_set(25u, func); (void)vrw_state_set(26u, ref); (void)vrw_state_set(27u, mask);
    (void)vrw_state_set(28u, wmask); (void)vrw_state_set(22u, fail); (void)vrw_state_set(23u, zfail); (void)vrw_state_set(24u, pass);
}
static void mr_restore(void){ for (unsigned i = 0; i < MR_NRS; i++) (void)vrw_state_set(mr_rs[i], mr_saved[i]); }
/* 08849058(): the glass into the stencil (0xF1), no colour, no depth written; 0xF1, or 0 without a mirror */
int vrw_game_mirror_mask(void){
    mr_report();
    const uint32_t mirror = rd32(MIRROR_OBJECT);
    if (!mirror) return 0;
    MR.masks++;
    if (mr_armed) { mr_restore(); mr_armed = 0; }   /* not ended (a second mask in one room function): the states before the first */
    for (unsigned i = 0; i < MR_NRS; i++) if (!vrw_state_get(mr_rs[i], &mr_saved[i])) mr_saved[i] = 0;
    /* stencil: always, 0xF1, operations fail zero, depth fail zero, pass replace */
    mr_stencil(8u, MIRROR_REF, 0xFFu, 0xFFu, 2u, 2u, 3u);
    (void)vrw_state_set(MR_ZWRITE, 0u);
    (void)vrw_object_blend(VRW_OBJ_BLEND_DEPTH_ONLY, 255u, 0, 0u);
    const uint32_t clump = rd32(mirror + 0x48u);
    if (clump) { const uint32_t a[3] = { clump, MIRROR_DRAW, 0u }; (void)call(MIRROR_WALK, a, 3); }
    else MR.no_clump++;
    (void)vrw_object_blend(VRW_OBJ_BLEND_STATES, 255u, 0, 0u);
    (void)vrw_state_set(MR_ZWRITE, 1u);   /* as the game: 1, not the value before */
    if (room_on) {
        /* list 0x40 next (0887FC84): only on the glass; stencil equal 0xF1, keep */
        mr_stencil(3u, MIRROR_REF, 0xFFu, 0xFFu, 1u, 1u, 1u);
        mr_armed = 1; MR.armed++;
    } else { mr_restore(); MR.outside++; }
    return (int)MIRROR_REF;
}
/* vrw_game_room(0): the room function has ended; the stencil states as before the mask */
static void mirror_room_end(void){
    if (!mr_armed) return;
    mr_restore(); mr_armed = 0; MR.ended++;
}
/* 088460B8(k, lamp, atomic): the lamp's glint on the glass. The render states the game sets (left
 * set, as the game leaves them); the glint is not drawn (counted) */
int vrw_game_mirror_glint(float k, uint32_t lamp, uint32_t atomic){
    (void)k; (void)atomic;
    mr_report();
    const uint32_t cookie = lamp ? rd32(lamp + 0x158u) : 0u;
    if (!cookie) return 0;
    (void)vrw_state_set(MR_RASTER, cookie); (void)vrw_state_set(MR_ZTEST, 1u); (void)vrw_state_set(MR_ZWRITE, 0u);
    MR.glints++;
    return 0;
}
