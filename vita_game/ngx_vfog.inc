/* fog2 (Claude, 2026-10-29): native outdoor fog mask (an artistic change).
 *
 * The game's outdoor fog (REA, claude-wt research/fog/GAME_FOG_RU.md): a
 * quarter-size mask 04170000 (256x160 game pixels), drawn as a depth-only
 * redraw of the world plus ~1800 additive cloud sprites, then composited by
 * 088EC20C: scene = lerp(scene, fog colour, mask). The mask costs ~56 ms of
 * GPU on Vita and ~27 ms of CPU submission.
 *
 * fog2 keeps the game's composite, its colour and white-fog flag, and its
 * lamp-lit cloud sprites. Only the mask changes: one pass over the mask
 * rectangle reads the main scene's depth (DF32, sampled as tiled F32, the
 * FOG191 path proven on the device), rebuilds each pixel's world point and
 * writes the fog amount: distance beyond d0, a height falloff over the
 * cloud field's floor, and clouds from a tiling noise at two points of the
 * view ray, moved by the game's own wind. Parameters fitted to the game's
 * mask on frame 312 (research/fog/pass312.py).
 *
 * fog1/fog1b (a fog term in every world fragment) are gone: 1.22M shaded
 * fragments per frame made it cost ~490 ms. */
static struct {
    int seen, done, main_ok;
    float scroll[2], floor_ge, height;
    float origin[3], wind[2], zone;   /* fog3: game world = GE + origin; density of this zone's clouds vs the truck */
    float brightness; unsigned particles;
    /* the main scene's camera, as its last perspective 3D draw set it */
    float view[4][3], proj[4][4], vs[2], vc[2], tz, tw; uint32_t zbp;
    uint64_t marks, passes, skipped, failed, small_fields;
    /* the last read-back of the written mask */
    unsigned rep_n; float rep_mean, rep_half, rep_most;
    /* fab42: the mask from the game's own cloud sprites (ngx_vfog_pass.inc) */
    int open, spr_scenes; void *t, *zd; uint32_t mzbp;
    uint64_t spr_fields, spr_sprites, spr_stale, spr_late, spr_notex, spr_empty;
} NF;
static void ngx_vfog_mark(const sho_flash293_light *l){
    NF.marks++;
    if (!l->field) return;   /* no cloud field: the game's own path */
    /* P44 left fields under 1000 particles (the burning house's smoke, 200)
     * to the game's own mask: the screen went white there (P44 run: the
     * mask's alpha-only depth redraw, mask=00FFFFFF). P45: counted only. */
    if (l->particles && l->particles < 1000u) NF.small_fields++;
    NF.seen = 1;
    NF.scroll[0] = l->origin[0] - l->wind[0]; NF.scroll[1] = l->origin[2] - l->wind[1];
    NF.floor_ge = l->floor_y - l->origin[1];
    NF.height = l->height > 0.1f ? l->height : 3.0f;
    memcpy(NF.origin, l->origin, sizeof NF.origin); NF.wind[0] = l->wind[0]; NF.wind[1] = l->wind[1];
    /* The field's sprite brightness (default 25) and count (default 1500) set
     * how much cloud the zone shows. Frame 312, the fit, is the truck:
     * brightness 30, 2000 particles, height 5.5 (fog3 assumed the defaults
     * 25/1500/3 and fogged the truck 1.6x). */
    NF.brightness = l->brightness; NF.particles = l->particles;
    const float b = l->brightness > 0.0f ? l->brightness / 30.0f : 1.0f, n = l->particles ? (float)l->particles / 2000.0f : 1.0f;
    NF.zone = fminf(fmaxf(b * n, 0.3f), 3.0f);
}
/* The main scene's perspective 3D draws carry the camera the pass inverts. */
static void ngx_vfog_note(const ngu_record *rec, const ngu_raster *r, const ngu_view *v){
    if (!NF.seen || NF.done || (rec->vtype >> 23 & 1) || ngx_vram(r->fbp) != 0x0404C000u) return;
    if (fabsf(v->proj.r[2][3]) < 0.5f || !(r->enable >> NGU_DEPTH_TEST & 1)) return;
    memcpy(NF.view, v->view.r, sizeof NF.view); memcpy(NF.proj, v->proj.r, sizeof NF.proj);
    NF.vs[0] = v->vp_scale[0]; NF.vs[1] = v->vp_scale[1];
    NF.vc[0] = v->vp_centre[0] - v->off[0]; NF.vc[1] = v->vp_centre[1] - v->off[1];
    float zs = (v->depth_range[0] + v->depth_range[1]) * 0.5f - v->depth_range[0], zc = (v->depth_range[0] + v->depth_range[1]) * 0.5f;
    if (zs == 0.0f) { zs = 32767.5f; zc = 32767.5f; }   /* as ngx_vertex_uniforms */
    NF.tz = zs / 65535.0f; NF.tw = zc / 65535.0f; NF.zbp = r->zbp & 0x001FFFFFu; NF.main_ok = 1;
}
