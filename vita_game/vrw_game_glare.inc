/* The boundary's part of the lamps' glare (lens-flare sprites), included at the end of vrw_game.c.
 * The two functions replace the game's 088EBF08 / 088EC0E0 (prepare_vrw.py TABLE).
 *
 * The game (REA): 08848B18 walks the lamp list 089EE8F4 and calls for each lamp 08848118 (the
 * glare visibility), then 088486A8 (the glare sprites). 08848118: lamp+0x12C = 0; for a lamp
 * with glare (lamp+0x160 = its sprite raster) that is on (+0xEE), faces the camera and projects
 * on screen (x, y into +0x134 / +0x138, 480 x 272), +0x12C = facing x the fade +0x130; then the
 * occlusion quad: render states (z write off, z test on, vertex alpha, blend ONE / ONE, no
 * raster), RwIm3DTransform of 4 vertices (black, alpha 255; a camera-facing square of half side
 * 0.01 x depth at the lamp's position, matrix = the camera's axes + the lamp's position),
 * RwIm3DRenderPrimitive(5 fan), RwIm3DEnd, then 088EBF08(x, y, -, slot = lamp+0xF0): nonzero ->
 * fade +0.33 (at most 1), zero -> +0x12C = +0x130 = 0. A lamp that is off, off screen or turned
 * away: 088EC0E0(-, slot), fade 0. 088486A8 draws the sprites (Im2D, already the driver's) with
 * an intensity of +0x12C: with the fade at 0 nothing is drawn.
 * On the PSP the quad also wrote the stencil (sceGu direct: stencil ALWAYS 0xFF, REPLACE on
 * depth pass); 088EBF08 drew a GE point that sampled the frame's alpha (= stencil) at (x, y)
 * into pixel 480 + slot of an off-screen buffer and returned the red byte the PREVIOUS frame
 * left there (a one-frame-late readback); 088EC0E0 drew 0 into that pixel. Under the driver the
 * quad is drawn (RenderWare Im3D), the stencil words and the points go nowhere, the byte is never
 * written: 088EBF08 returned 0 and the glare never showed.
 *
 * Here, the question "did the lamp's quad pass the depth test" is asked of the Vita's GPU:
 *  - 088EBF08 (slot): the quad 08848118 has just drawn (the driver's last Im3D render) becomes a
 *    visibility test of the driver (vrw_vis_test_im3d: a GPU occlusion count of that draw against
 *    the frame's own depth); the return value is the slot's latest answer, 0xFF = visible
 *    (the PSP's stencil byte), 0 = hidden or no answer since the slot's last clear. The answer
 *    is two to three frames old (the PSP's: one); the fade takes three frames anyway.
 *  - 088EC0E0 (slot): the slot is cleared: answers of tests from this frame or before do not
 *    count any more (the PSP wrote 0 into the pixel); returns 0.
 *  - a test the driver refuses (the quad was not drawn: no camera, off screen buffer, the transform
 *    refused) counts as a clear (the PSP's stencil there stayed 0).
 * Reads no PSP memory (the slot is the a1 argument), runs no game code, makes no GE word, writes
 * nothing but v0. Not done (GE side of the originals): the draw buffer / scissor / texture / blend
 * words and the PSP driver's dirty bits 08D8B3F8 |= 0x601; nothing under the driver reads them
 * for these draws, and 088EBF08 / 088EC0E0 end with the draw buffer on the screen, where the
 * glare quad drew. The x, y arguments (f12, f13) are not needed: the GPU tests the quad itself.
 *
 * Log: VRW GLARE every 300 shown frames. */
static struct { uint64_t cleared_at[VRW_VIS_TESTS]; } GL;
static struct { uint64_t probes, visible, refused, clears, bad_slot, stale; } GLC;
static uint64_t gl_tick_n;
static void glare_tick(void){
    const uint64_t f = vrw_frames_shown() / 300u;
    if (f == gl_tick_n) return;
    gl_tick_n = f;
    vrw_vis_counts v; vrw_vis_counts_get(&v);
    uint32_t bits = 0;
    for (unsigned k = 0; k < VRW_VIS_TESTS; k++) { uint64_t at = 0; if (vrw_vis_result(k, &at) && at > GL.cleared_at[k]) bits |= 1u << k; }
    fprintf(stderr, "VRW GLARE probes=%llu visible=%llu refused=%llu clears=%llu bad_slot=%llu stale=%llu bits=%08X "
            "vis_marked=%llu vis_refused=%llu vis_frames=%llu vis_answered=%llu vis_lost=%llu vis_seen=%llu\n",
            (unsigned long long)GLC.probes, (unsigned long long)GLC.visible, (unsigned long long)GLC.refused, (unsigned long long)GLC.clears,
            (unsigned long long)GLC.bad_slot, (unsigned long long)GLC.stale, (unsigned)bits,
            (unsigned long long)v.marked, (unsigned long long)v.refused, (unsigned long long)v.frames, (unsigned long long)v.answered,
            (unsigned long long)v.lost, (unsigned long long)v.seen);
}

/* 088EBF08 (x f12, y f13, a0 unused, slot a1) -> 0xFF visible / 0 */
int vrw_game_glare_probe(uint32_t slot){
    glare_tick();
    GLC.probes++;
    if (slot >= VRW_VIS_TESTS) { GLC.bad_slot++; return 0; }
    uint64_t at = 0;
    const int seen = vrw_vis_result(slot, &at);
    const int visible = seen && at > GL.cleared_at[slot];   /* an answer to a test after the slot's last clear */
    if (seen && !visible) GLC.stale++;
    if (!vrw_vis_test_im3d(slot)) { GLC.refused++; GL.cleared_at[slot] = vrw_frames_shown(); }
    if (visible) GLC.visible++;
    return visible ? 0xFF : 0;
}

/* 088EC0E0 (a0 unused, slot a1) -> 0 */
int vrw_game_glare_clear(uint32_t slot){
    glare_tick();
    GLC.clears++;
    if (slot >= VRW_VIS_TESTS) { GLC.bad_slot++; return 0; }
    GL.cleared_at[slot] = vrw_frames_shown();
    return 0;
}
