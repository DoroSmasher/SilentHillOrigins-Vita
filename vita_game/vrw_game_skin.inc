/* The boundary's part of the indexed skin (vrw32, the boss: B "boss animations"), included at the
 * end of vrw_game.c (its helpers rd32 / rd8 / native / call). BOUNDARY: reads the game's skin
 * data in PSP memory and calls two game functions (listed below); not native.
 *
 * 08952FFC(atomic, resource, mesh) is the game's own branch for a skinned model whose geometry
 * it moves itself (RpSkin on the CPU: more bones than the GE's 8; the bosses): it builds the
 * bone palette (08950F3C), then moved every vertex on the CPU into display-list memory (two
 * buffers, one a frame) and pointed the meshes at it. Under the driver the copies of those
 * vertices were made once per buffer: two old poses in turn (vrw20 on). Here, in place of the
 * game's (prepare_vrw.py TABLE):
 *   - the render hook *08CF80D0 (atomic, resource, mesh) when there is one, its result returned
 *     (1 without one), as the game does; 08950F3C(atomic) builds the palette (0: return 0);
 *   - nothing moved, no display-list memory: the vertices' skin (bind pose, bone numbers and
 *     weights) is noted for the resource, read by the skinned meshes' draw this frame
 *     (vrw_skin_source: the driver moves them on the GPU).
 * The skin record e = resource + 0x20 + 32 x (meshes, u16 at +0x1E): +0x2C the vertices without
 * the skin's part (texture coordinates, colours: the meshes' layout), +0x34 the skin's vertices,
 * +0x38 their stride, +0x3C the weights' place (the table 08CF8340), +0x40 the layout bytes (4
 * the normal, 5 the position, in the meshes' layout). The geometry's flags +8: 0x10 normals.
 * Bones a vertex: the skin data's +0x10 (the skin data at geometry + *08CF8088, +0 its bones);
 * the palette at *08CF808C (64 bytes a bone). As the game's skinners read them (08952808,
 * 0895287C, 089529E4, 08952B68, 08952C8C, 08952E24): with normals, the normal (s8 x3) at 0,
 * the position at 4, the weights at (5) - (4) + the table's, the bone numbers 4 after; 2..4
 * bones weighted, any other count one bone unweighted; without normals the position at 0, the
 * weights at the table's, one bone unweighted when 1, else up to 4 weighted. */
#define SKV_HOOK 0x08CF80D0u
#define SKV_SKIN_OFF 0x08CF8088u
#define SKV_PALETTE 0x08CF808Cu
#define SKV_WT_TABLE 0x08CF8340u
#define SKV_PALETTE_BUILD 0x08950F3Cu
#define SKV_HIER_OFF 0x08CF8084u
#define SKV_SLOTS 32u
/* nsk (vrw141, 2026-11-18): the bone palette built here in plain C instead of the game's 08950F3C.
 * RpSkin's palette for bone i is  inverse bind (skin +0xC, 64 bytes a bone) x the hierarchy's
 * matrix (hierarchy +8, written by the animation, anim_vita.c) x the inverse of the atomic's
 * frame matrix (the same frame +0x50 the driver draws with as the world: the two cancel on
 * the GPU). RW matrices: rows right / up / at / pos, a point is a row vector, w column
 * (0,0,0,1). Hierarchy flags (+0): 0x4000 its matrices are already the model's (no inverse
 * frame), 2 no matrix array (the game's own path is kept for it), no hierarchy: identity.
 * Inputs read once per atomic through one mapping each; the palette lives in the slot (host
 * memory), so a second draw of the atomic in the same frame (shadows) reuses it. A check every
 * NSK_CHECK_EVERY builds runs the game's builder too and compares (dev check, a tolerance, not
 * bit-exact); after NSK_FAIL_MAX mismatches nsk turns itself off and says so. */
#define NSK_BONES_MAX 256u
#define NSK_CHECK_EVERY 512u
#define NSK_CHECK 0   /* vrw212: the game-builder compare off in the measured build */
#define NSK_FAIL_MAX 3u
static struct { uint32_t res, atomic, hier_m; uint64_t frame; vrw_skin_source s; float pal[NSK_BONES_MAX * 16u]; } skv[SKV_SLOTS];
static uint64_t skv_calls, skv_noted, skv_bad, skv_palette_fail, skv_found, skv_stale;
static uint64_t nsk_built, nsk_reused, nsk_game, nsk_checks, nsk_fails, nsk_ident, nsk_local;
static float nsk_worst;
static int nsk_off;
static void skv_report(void){
    fprintf(stderr, "VRW SKINV calls=%llu noted=%llu bad=%llu palette_fail=%llu found=%llu stale=%llu\n", (unsigned long long)skv_calls,
            (unsigned long long)skv_noted, (unsigned long long)skv_bad, (unsigned long long)skv_palette_fail, (unsigned long long)skv_found,
            (unsigned long long)skv_stale);
    fprintf(stderr, "VRW NSK built=%llu reused=%llu game=%llu identity=%llu local=%llu checks=%llu fails=%llu worst=%.6f off=%d\n",
            (unsigned long long)nsk_built, (unsigned long long)nsk_reused, (unsigned long long)nsk_game, (unsigned long long)nsk_ident,
            (unsigned long long)nsk_local, (unsigned long long)nsk_checks, (unsigned long long)nsk_fails, (double)nsk_worst, nsk_off);
}
/* c = a x b, affine (row vectors) */
static void nsk_mul(float *restrict c, const float *restrict a, const float *restrict b){
    for (unsigned r = 0; r < 4u; r++) {
        const float x = a[4u * r], y = a[4u * r + 1u], z = a[4u * r + 2u], w = r == 3u ? 1.0f : 0.0f;
        for (unsigned k = 0; k < 3u; k++) c[4u * r + k] = x * b[k] + y * b[4u + k] + z * b[8u + k] + w * b[12u + k];
        c[4u * r + 3u] = w;
    }
}
/* the inverse of an affine matrix (any scale); 0 when singular */
static int nsk_invert(float *restrict o, const float *restrict m){
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float A = e * i - f * h, B = f * g - d * i, C = d * h - e * g, det = a * A + b * B + c * C;
    if (!(det > 1e-12f || det < -1e-12f)) return 0;
    const float s = 1.0f / det;
    o[0] = A * s; o[1] = (c * h - b * i) * s; o[2] = (b * f - c * e) * s; o[3] = 0.0f;
    o[4] = B * s; o[5] = (a * i - c * g) * s; o[6] = (c * d - a * f) * s; o[7] = 0.0f;
    o[8] = C * s; o[9] = (b * g - a * h) * s; o[10] = (a * e - b * d) * s; o[11] = 0.0f;
    const float x = m[12], y = m[13], z = m[14];
    for (unsigned k = 0; k < 3u; k++) o[12u + k] = -(x * o[k] + y * o[4u + k] + z * o[8u + k]);
    o[15] = 1.0f;
    return 1;
}
/* the palette of `atomic` into pal (bones of the skin); 1 done, 0 not ours (flag 2, bad data) */
static int nsk_build(uint32_t atomic, uint32_t skin, uint32_t bones, float *pal, uint32_t *hier_m){
    const uint32_t h = rd32(atomic + rd32(SKV_HIER_OFF));
    *hier_m = 0;
    if (!h) { for (uint32_t k = 0; k < bones; k++) { float *p = pal + 16u * k; memset(p, 0, 64); p[0] = p[5] = p[10] = p[15] = 1.0f; } nsk_ident++; return 1; }
    const uint32_t flags = rd32(h), n = rd32(h + 4u), mats = rd32(h + 8u);
    if ((flags & 2u) || !n || n > bones || !mats) return 0;
    const float *ib = (const float *)native(rd32(skin + 0xCu), 64u * n), *hm = (const float *)native(mats, 64u * n);
    if (!ib || !hm) return 0;
    *hier_m = mats;
    if (flags & 0x4000u) { for (uint32_t k = 0; k < n; k++) nsk_mul(pal + 16u * k, ib + 16u * k, hm + 16u * k); nsk_local++; return 1; }
    const uint32_t frame = rd32(atomic + 4u);
    float ltm[16], inv[16], t[16];
    if (!frame) return 0;
    ltm_of(frame, ltm);
    if (!nsk_invert(inv, ltm)) return 0;
    for (uint32_t k = 0; k < n; k++) { nsk_mul(t, ib + 16u * k, hm + 16u * k); nsk_mul(pal + 16u * k, t, inv); }
    return 1;
}
/* dev check: the game's palette against ours, the largest difference relative to the value */
static float nsk_compare(const float *ours, const float *game, uint32_t n){
    float worst = 0.0f;
    for (uint32_t k = 0; k < 16u * n; k++) {
        if ((k & 3u) == 3u) continue;   /* the w column: padding in the game's matrices */
        const float g = game[k], d = ours[k] - g, m = g < 0 ? -g : g, r = (d < 0 ? -d : d) / (m > 1.0f ? m : 1.0f);
        if (!(r <= worst)) worst = r;
    }
    return worst;
}
static const vrw_skin_source *skv_find(uint32_t res){
    for (unsigned i = 0; i < SKV_SLOTS; i++) if (skv[i].res == res) {
        if (skv[i].frame != vrw_frames_shown()) { skv_stale++; return NULL; }
        skv_found++; return &skv[i].s;
    }
    return NULL;
}
/* the vertices without the skin's part, for the resource's meshes (0 = none noted this frame) */
static uint32_t skv_plain(uint32_t res){
    const uint8_t *cnt = native(res + 0x1Eu, 2u);
    if (!cnt) return 0;
    return rd32(res + 0x20u + 32u * ((uint32_t)cnt[0] | (uint32_t)cnt[1] << 8) + 0x2Cu);
}
int vrw_game_skin_vertices(uint32_t atomic, uint32_t res, uint32_t mesh){
    if (++skv_calls % 600u == 1u) skv_report();
    uint32_t v = 1u;
    const uint32_t hook = rd32(SKV_HOOK);
    if (hook) { const uint32_t a[3] = { atomic, res, mesh }; v = call(hook, a, 3); }
    const uint32_t geo = rd32(atomic + 0x18u), skin = geo ? rd32(geo + rd32(SKV_SKIN_OFF)) : 0u;
    const uint8_t *cnt = native(res + 0x1Eu, 2u);
    /* the slot of this resource (or the oldest) */
    unsigned slot = SKV_SLOTS, old = 0;
    for (unsigned i = 0; i < SKV_SLOTS && slot == SKV_SLOTS; i++) if (skv[i].res == res) slot = i;
    for (unsigned i = 0; i < SKV_SLOTS && slot == SKV_SLOTS; i++) if (skv[i].frame < skv[old].frame) old = i;
    if (slot == SKV_SLOTS) slot = old;
    const uint64_t now = vrw_frames_shown();
    const uint32_t nb = skin ? rd32(skin) : 0u;
    const float *palette = NULL;
    if (!nsk_off && skin && nb && nb <= NSK_BONES_MAX) {
        const uint32_t h = rd32(atomic + rd32(SKV_HIER_OFF)), m = h ? rd32(h + 8u) : 0u;
        if (skv[slot].res == res && skv[slot].atomic == atomic && skv[slot].frame == now && skv[slot].s.palette == skv[slot].pal
            && skv[slot].hier_m == m && m) { palette = skv[slot].pal; nsk_reused++; }
        else {
            uint32_t hm = 0;
            if (nsk_build(atomic, skin, nb, skv[slot].pal, &hm)) {
                palette = skv[slot].pal; skv[slot].hier_m = hm; nsk_built++;
                if (NSK_CHECK && !(nsk_built % NSK_CHECK_EVERY)) {
                    const uint32_t a[1] = { atomic };
                    const float *g = call(SKV_PALETTE_BUILD, a, 1) ? (const float *)native(rd32(SKV_PALETTE), 64u * nb) : NULL;
                    if (g) {
                        const float w = nsk_compare(palette, g, nb);
                        nsk_checks++; if (w > nsk_worst) nsk_worst = w;
                        if (!(w <= 1e-3f)) {
                            nsk_fails++; palette = NULL;
                            fprintf(stderr, "VRW NSK MISMATCH atomic=%08X bones=%u worst=%.6f fails=%llu\n", (unsigned)atomic, (unsigned)nb, (double)w,
                                    (unsigned long long)nsk_fails);
                            if (nsk_fails >= NSK_FAIL_MAX) { nsk_off = 1; fprintf(stderr, "VRW NSK OFF: the game's palette from now on\n"); }
                        }
                    }
                }
            }
        }
    }
    if (!palette) {   /* the game's builder: flag-2 hierarchies, bad data, a failed check, nsk off */
        const uint32_t a[1] = { atomic };
        if (!call(SKV_PALETTE_BUILD, a, 1)) { skv_palette_fail++; return 0; }
        nsk_game++;
    }
    if (!geo || !skin || !cnt) { skv_bad++; return (int)v; }
    const uint32_t e = res + 0x20u + 32u * ((uint32_t)cnt[0] | (uint32_t)cnt[1] << 8);
    const uint32_t nv = rd32(geo + 0x14u), flags = rd32(geo + 8u), src = rd32(e + 0x34u), stride = rd32(e + 0x38u), desc = rd32(e + 0x40u);
    const uint32_t bones = rd32(skin), per = rd32(skin + 0x10u), pal = rd32(SKV_PALETTE);
    const uint8_t *d = desc ? native(desc, 6u) : NULL, *t = native(SKV_WT_TABLE + (rd32(e + 0x3Cu) & 0xFu), 1u);
    if (!nv || nv > 0x10000u || !src || !stride || stride > 256u || !d || !t || !bones || bones > 256u || !pal) { skv_bad++; return (int)v; }
    vrw_skin_source s; memset(&s, 0, sizeof s);
    s.stride = stride; s.nverts = nv; s.palette_n = bones;
    if (flags & 0x10u) {
        s.has_nrm = 1; s.nrm = 0; s.pos = 4; s.wt = (uint8_t)(d[5] - d[4] + t[0]); s.idx = (uint8_t)(s.wt + 4u);
        if (per >= 2u && per <= 4u) { s.has_wt = 1; s.influences = (uint8_t)per; } else { s.has_wt = 0; s.influences = 1; }
    } else {
        s.has_nrm = 0; s.pos = 0; s.wt = t[0]; s.idx = (uint8_t)(s.wt + 4u);
        if (per == 1u) { s.has_wt = 0; s.influences = 1; } else { s.has_wt = 1; s.influences = 4; }
    }
    if (s.idx + 4u > stride || s.pos + 12u > stride) { skv_bad++; return (int)v; }
    s.vertices = native(src, nv * stride);
    s.palette = palette ? palette : (const float *)native(pal, 64u * bones);
    if (!s.vertices || !s.palette) { skv_bad++; return (int)v; }
    skv[slot].res = res; skv[slot].atomic = atomic; skv[slot].frame = now; skv[slot].s = s;
    if (!palette) skv[slot].hier_m = 0;
    skv_noted++;
    return (int)v;
}
