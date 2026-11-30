/* SH1 (Claude, 2026-10-29): fragment variants with the draw's modes fixed at
 * compile time.
 *
 * AB2 at the truck (d4aaa51): the blended screen layers after the fog
 * composite cost about half the frame (3D glows 27.6 ms, lit sprites 15.6,
 * the composite 10.5, grain 6.9), ~19 ns a pixel. The compiled programs in
 * the console's shader cache: textured 40-42 instructions, textured with the
 * generic alpha test 112-116 (a chain of comparisons on uAlpha.y), with the
 * GREATER form 53-57; all of it ran per pixel on uniform branches.
 *
 * Exact, per draw: alpha test GREATER takes V_ALPHA_GREATER for every draw
 * (floor(x) > r iff x >= r + 1 for an integer r; it was the fog draws' only);
 * wrap u/v, TCC, doubling, the fog lerp (a no-op when the vertex program's
 * fog factor is the constant 1: screen-space draws, fog off) and the FIX
 * colour multiply (a no-op for 0xFFFFFF) become compile-time. A missing
 * variant is compiled at most once a frame (ngx_fv_budget); until then the
 * draw keeps NX.fp, as before.
 *
 * SH2 (2026-10-29, AB3): a full-screen layer at 2x costs 1.8-4.5 ms, the
 * instruction count per pixel (cached programs: textured 40+, all with a
 * dependent texture read). Bits 16 (half colour) and 17 (projected uv). */
static unsigned ngx_sh1_key(unsigned key, const ngu_raster *r, const ngu_texture *tx, int textured, int through){
    if ((key & (16u | 128u)) || ngx_diag_out) return key;   /* shadow-map and fog-solid programs keep theirs */
    if ((key & 8u) && r->alpha_func == 6 && r->alpha_mask == 255 && r->alpha_ref >= 0 && r->alpha_ref <= 255) key |= NGX_ALPHA_GREATER_NO_FLOOR;
    unsigned s = 1u << 15;
    if (textured && !ngx_tex_target && !ngx_tex_hw_repeat && !tx->wrap_u) s |= 1u << 9;   /* Fable W1: frac only without the sampler's repeat */
    if (textured && !ngx_tex_target && !ngx_tex_hw_repeat && !tx->wrap_v) s |= 1u << 10;
    if (tx->alpha) s |= 1u << 11;
    if (tx->dbl) s |= 1u << 12;
    if (!through && (r->enable >> NGU_FOG & 1)) s |= 1u << 13;
    if ((r->enable >> NGU_BLEND & 1) && r->blend_src >= 10 && ngx_blend_force != 1 && (r->blend_fix_src & 0xFFFFFFu) != 0xFFFFFFu) s |= 1u << 14;
    /* SH2: colour math in half, the texture read from the varying itself unless
     * the texture matrix projects it (only GU_TEXTURE_MATRIX sets uvf.w != 1).
     * P11: the lamp's projection and shadow compare stay float. */
    s |= 1u << 16;   /* P11: the lamp's beam and shadow programs too */
    if (textured && !through && tx->map_mode == 1) s |= 1u << 17;
    return key | s;
}
