/* The boundary's part for the map screen's picture: included at the end of vrw_game.c (inside its
 * SHO_VRW block: rd32 / rdf / wrf / native are that file's).
 *
 * What the game did (REA 0889B0D8(x, y, zoom), called by the map screen 088C457C; it drew with the
 * GE directly, which the driver never saw):
 *  - the map data (one CMI1 file, loaded at 08D063C0 by 0889B08C): its size +4 / +8 (pixels),
 *    three 16-colour palettes (08D063E0 the 32-pixel tiles, 08D06420 the 16-pixel tiles, 08D06460
 *    the paper), the paper 128 x 128 (08D064A0), the tile tables (08D084A0: 16-pixel tiles, one
 *    word a tile, W / 16 a row; 08D104A0: 32-pixel tiles, W / 32 a row; -1 = none, else the tile's
 *    texel position in the atlas: bits 0-8 u, 9-17 v), the atlas 512 x 512 (08D124A0); the
 *    pictures 4-bit, PSP-swizzled (16 bytes x 8 rows blocks);
 *  - it kept x, y, zoom (089EF838 / 3C / 40), then drew in screen pixels (480 x 272): the paper
 *    twice, repeated, bilinear: at 0.75 of the scroll without blend, at 0.25 blended over it with
 *    fixed factors (255 - k, k), k = (zoom - 0.25) / 0.75 x 255; then the 32-pixel tiles and the
 *    16-pixel tiles of the screen's range (0889AD94: a 16 x 16 texel sprite each, nearest; at zoom
 *    under 0.26 the 16-pixel tiles bilinear and a second sprite one texel further) multiplied
 *    onto it (GE blend: source x destination colour, destination x 0; the palettes' alpha unused).
 *
 * Here: 0889B0D8 -> vrw_game_map_draw. The pictures go into three live effect images (the paper
 * and the atlas twice, one per palette), rewritten when the map data changed (a sampled
 * fingerprint); the same sprites are drawn as effect draws. Written to the game, as it did: x, y,
 * zoom. 0889AD94 / 0889AD0C are not run. */

#define MAP_DATA 0x08D063C0u        /* the CMI1 file */
#define MAP_MAGIC 0x31494D43u       /* "CMI1" */
#define MAP_PAL32 0x08D063E0u
#define MAP_PAL16 0x08D06420u
#define MAP_PALBG 0x08D06460u
#define MAP_PAPER 0x08D064A0u
#define MAP_TAB16 0x08D084A0u
#define MAP_TAB32 0x08D104A0u
#define MAP_ATLAS 0x08D124A0u
#define MAP_VIEW 0x089EF838u        /* x, y, zoom (floats) */
enum { MAP_IMG_PAPER = 4, MAP_IMG_T32 = 5, MAP_IMG_T16 = 6, MAP_BATCH = 16 };

static uint32_t map_print = 0;
static int map_ready;
static struct { uint64_t calls, no_map, rebuilt, rebuild_failed, sprites, draws_refused; uint32_t frames; } MP;

static void map_report(void){
    if (++MP.frames % 300u) return;
    fprintf(stderr, "VRW MAP calls=%llu no_map=%llu rebuilt=%llu rebuild_failed=%llu sprites=%llu draws_refused=%llu\n",
            (unsigned long long)MP.calls, (unsigned long long)MP.no_map, (unsigned long long)MP.rebuilt, (unsigned long long)MP.rebuild_failed,
            (unsigned long long)MP.sprites, (unsigned long long)MP.draws_refused);
}
/* a sampled fingerprint of the map data (size, palettes, every 8th word of the paper, every 64th of the atlas) */
static uint32_t map_fingerprint(void){
    uint32_t h = 2166136261u;
    const uint32_t *hd = native(MAP_DATA, 0xE0u);
    const uint32_t *pp = native(MAP_PAPER, 0x2000u), *at = native(MAP_ATLAS, 0x20000u);
    if (!hd || !pp || !at) return 0;
    for (unsigned i = 0; i < 0xE0u / 4u; i++) h = (h ^ hd[i]) * 16777619u;
    for (unsigned i = 0; i < 0x2000u / 4u; i += 8u) h = (h ^ pp[i]) * 16777619u;
    for (unsigned i = 0; i < 0x20000u / 4u; i += 64u) h = (h ^ at[i]) * 16777619u;
    return h | 1u;
}
/* a 4-bit PSP-swizzled picture (16 bytes x 8 rows blocks) into rows */
static void map_unswizzle(uint8_t *dst, const uint8_t *src, uint32_t row_bytes, uint32_t h){
    const uint32_t bw = row_bytes / 16u;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t xb = 0; xb < row_bytes; xb += 16u) memcpy(dst + y * row_bytes + xb, src + ((y / 8u) * bw + xb / 16u) * 128u + (y % 8u) * 16u, 16u);
}
/* one image: the picture, its palette (alpha unused by the game's blends: written opaque) */
static int map_image(unsigned k, uint32_t pic, uint32_t side, uint32_t pal){
    const uint8_t *src = native(pic, side * side / 2u), *ps = native(pal, 64u);
    uint8_t *palette = NULL, *t = src && ps ? vrw_fx_image_lock(k, VRW_FXI_P4, side, side, &palette) : NULL;
    if (!t) return 0;
    map_unswizzle(t, src, side / 2u, side);
    for (unsigned i = 0; i < 16u; i++) { memcpy(palette + 4u * i, ps + 4u * i, 3u); palette[4u * i + 3u] = 255u; }
    return vrw_fx_image_unlock(k);
}
/* sprites in screen pixels (480 x 272) and texels of an image of `side` */
static vrw_fx_vertex map_v[4u * MAP_BATCH]; static uint16_t map_i[6u * MAP_BATCH]; static uint32_t map_n;
static vrw_fx_draw_state map_state;
static void map_flush(void){
    if (!map_n) return;
    if (!vrw_fx_draw(map_v, 4u * map_n, map_i, 6u * map_n, &map_state)) MP.draws_refused++;
    MP.sprites += map_n; map_n = 0;
}
static void map_sprite(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, float side, uint8_t alpha){
    if (map_n == MAP_BATCH) map_flush();
    vrw_fx_vertex *v = map_v + 4u * map_n; uint16_t *ix = map_i + 6u * map_n; const uint16_t b = (uint16_t)(4u * map_n);
    const float X[4] = { x0, x1, x1, x0 }, Y[4] = { y0, y0, y1, y1 }, U[4] = { u0, u1, u1, u0 }, V[4] = { v0, v0, v1, v1 };
    for (unsigned i = 0; i < 4u; i++) {
        v[i].x = X[i] / 480.0f; v[i].y = Y[i] / 272.0f; v[i].u = U[i] / side; v[i].v = V[i] / side;
        v[i].rgba[0] = v[i].rgba[1] = v[i].rgba[2] = 255u; v[i].rgba[3] = alpha;
    }
    ix[0] = b; ix[1] = (uint16_t)(b + 1u); ix[2] = (uint16_t)(b + 2u); ix[3] = b; ix[4] = (uint16_t)(b + 2u); ix[5] = (uint16_t)(b + 3u);
    map_n++;
}
static void map_state_set(unsigned image, unsigned filter, unsigned blend, unsigned src, unsigned dst){
    map_flush();
    memset(&map_state, 0, sizeof map_state);
    map_state.blend = (uint8_t)blend; map_state.src = (uint8_t)src; map_state.dst = (uint8_t)dst; map_state.eq = VRW_FXE_ADD;
    map_state.image = (uint8_t)(image + 1u); map_state.filter = (uint8_t)filter; map_state.addr_u = map_state.addr_v = VRW_FXS_WRAP;
}
/* the tiles of a table in the screen's range, as 0889AD94 placed them */
static void map_tiles(uint32_t table, int size_shift, int extra, float x, float y, float zoom, int smooth){
    const int W = (int)rd32(MAP_DATA + 4u), H = (int)rd32(MAP_DATA + 8u), cols = W >> size_shift, rows = H >> size_shift;
    const float size = (float)(1 << size_shift);
    const int ix = (int)x, iy = (int)y;
    int x0 = ix / (1 << size_shift), y0 = iy / (1 << size_shift);
    int x1 = x0 + (int)((480.0f / zoom) / size) + extra, y1 = y0 + (int)((272.0f / zoom) / size) + extra;
    if (x1 >= cols) x1 = cols - 1;
    if (y1 >= rows) y1 = rows - 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (cols <= 0 || rows <= 0 || x0 > x1 || y0 > y1) return;
    const uint32_t *t = native(table, (uint32_t)(cols * rows) * 4u);
    if (!t) return;
    for (int ty = y0; ty <= y1; ty++) for (int tx = x0; tx <= x1; tx++) {
        const uint32_t e = t[ty * cols + tx];
        if (e == 0xFFFFFFFFu) continue;
        const float u = (float)(e & 0x1FFu), v = (float)(e >> 9 & 0x1FFu);
        const float sx0 = (float)(int16_t)(int)(((float)tx * size - x) * zoom), sy0 = (float)(int16_t)(int)(((float)ty * size - y) * zoom);
        const float sx1 = (float)(int16_t)(int)(((float)(tx + 1) * size - x) * zoom), sy1 = (float)(int16_t)(int)(((float)(ty + 1) * size - y) * zoom);
        map_sprite(sx0, sy0, sx1, sy1, u, v, u + 16.0f, v + 16.0f, 512.0f, 255u);
        if (smooth) map_sprite(sx0, sy0, sx1, sy1, u + 1.0f, v + 1.0f, u + 17.0f, v + 17.0f, 512.0f, 255u);
    }
}
static void wrf(uint32_t a, float v){ uint32_t u; memcpy(&u, &v, 4); wr32(a, u); }   /* was in vrw_game_fog.inc before the native fog; unchanged */
/* 0889B0D8(x, y, zoom) */
int vrw_game_map_draw(float x, float y, float zoom){
    map_report();
    MP.calls++;
    if (rd32(MAP_DATA) != MAP_MAGIC || !(zoom > 0.0f)) { MP.no_map++; return 0; }
    wrf(MAP_VIEW, x); wrf(MAP_VIEW + 4u, y); wrf(MAP_VIEW + 8u, zoom);
    const uint32_t print = map_fingerprint();
    if (print != map_print) {
        map_ready = map_image(MAP_IMG_PAPER, MAP_PAPER, 128u, MAP_PALBG) && map_image(MAP_IMG_T32, MAP_ATLAS, 512u, MAP_PAL32)
                    && map_image(MAP_IMG_T16, MAP_ATLAS, 512u, MAP_PAL16);
        map_print = map_ready ? print : 0u;
        if (map_ready) MP.rebuilt++; else MP.rebuild_failed++;
    }
    if (!map_ready) return 0;
    /* the paper: at 0.75 of the scroll, then at 0.25 over it (texel positions as the game's 16-bit vertices) */
    const float w = 480.0f / zoom, h = 272.0f / zoom;
    const float ua = (float)(uint16_t)(int)(x * 0.75f), va = (float)(uint16_t)(int)(y * 0.75f);
    const float ub = (float)(uint16_t)(int)(x * 0.25f), vb = (float)(uint16_t)(int)(y * 0.25f);
    map_state_set(MAP_IMG_PAPER, VRW_FXS_LINEAR, 0, VRW_FXB_ONE, VRW_FXB_ZERO);
    map_sprite(0, 0, 480, 272, ua, va, (float)(uint16_t)(int)(ua + w * 0.75f), (float)(uint16_t)(int)(va + h * 0.75f), 128.0f, 255u);
    int k = (int)(((zoom - 0.25f) / 0.75f) * 255.0f);
    if (k < 0) k = 0;
    if (k > 255) k = 255;
    map_state_set(MAP_IMG_PAPER, VRW_FXS_LINEAR, 1, VRW_FXB_SRC_ALPHA, VRW_FXB_ONE_MINUS_SRC_ALPHA);
    map_sprite(0, 0, 480, 272, ub, vb, (float)(uint16_t)(int)(ub + w * 0.25f), (float)(uint16_t)(int)(vb + h * 0.25f), 128.0f, (uint8_t)(255 - k));
    /* the tiles, multiplied onto it */
    map_state_set(MAP_IMG_T32, VRW_FXS_NEAREST, 1, VRW_FXB_DST_COLOUR, VRW_FXB_ZERO);
    map_tiles(MAP_TAB32, 5, 1, x, y, zoom, 0);
    const int smooth = zoom < 0.26f;
    map_state_set(MAP_IMG_T16, smooth ? VRW_FXS_LINEAR : VRW_FXS_NEAREST, 1, VRW_FXB_DST_COLOUR, VRW_FXB_ZERO);
    map_tiles(MAP_TAB16, 4, 0, x, y, zoom, smooth);
    map_flush();
    return 0;
}
