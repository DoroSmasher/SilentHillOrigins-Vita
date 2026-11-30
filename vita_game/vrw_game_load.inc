/* The boundary's part of the room-load fade (vrw31), included at the end of vrw_game.c (its
 * helpers rd32 / rdf / wr32 / call). BOUNDARY: reads and writes the game's loading-screen object
 * in PSP memory and calls one game function (listed below); not native.
 *
 * The game's loading-screen thread 088F4DAC runs every 5 ms; while a loading screen object
 * *089F5930 exists it calls, by the object's mode +0x10, 088F469C (1) or 088F4460 (2), then the
 * PSP driver's frame flip 089817CC. Under the Vita driver that flip shows nothing (its GE list
 * goes to the sink): the screen went black at once (B27). Both functions here, in place of the
 * game's (prepare_vrw.py TABLE):
 *   - the object o: +0 time t (seconds, +1/60 a call), +4 the time the icon fades from, +8 the
 *     calls so far (a float);
 *   - the first call (+8 == 0) keeps the frame shown last; every call shows it again with its
 *     colour times k = 1 - t x 0.75 (mode 1) or 1 - t x 0.5 (mode 2), at least 0 (vrw_fade_frame);
 *   - mode 2 then sets the grain's strength to t x 0.7 (088E804C, ported here: the grain object
 *     *089F561C +0x18, clamped 0..1);
 *   - both then call the game's 088E7F8C (the grain on this thread: its strength fades; the
 *     driver does not draw it here: counted by the postfx part as grain_syncfx).
 * vrw236: mode 1's loading icon after 2 s (load_icon below; before, only counted as icon_skipped). */
#define LOAD_GRAIN_OBJ 0x089F561Cu   /* 088E804C: the grain object */
#define LOAD_GRAIN_TICK 0x088E7F8Cu  /* the grain on the loading thread (game code) */
static uint64_t load_calls[2], load_shown, load_icon_skipped;
/* vrw236: 088F469C's icon, as the game builds it (t > 2 s), handed to the driver over the held frame (vrw_fade_icon).
 * The game's steps: a 256 x 160 buffer (GE 0x04170000) cleared; the camera of the loading object (088F3F40: view window
 * 0.5294 x 0.3, perspective, at the origin); angles *089F5938 / 593C / 5940 += 0.2 / 0.6 / 1.4 degrees a call, the model
 * matrix = rotate x, y, z (postconcat) then translate (0, 0, 5); 12 vertices at 089F5740 (u16 u, v; colour; float x, y, z:
 * 20 bytes) drawn textured (*089F5934, bilinear, modulate), no blend, no depth test; then the 12 at 089F5840 ten times,
 * the rotation scaled 1.04 .. 1.40, added (FIX colour g = i x (sin((t - 2) x 5) / 2 + 1/2) x 17, i = 10 .. 1); the
 * buffer then added onto the screen at 360, 204 .. 480, 272 (PSP pixels) times a = min((t - 2) x 2, 1), less
 * (t - +4) x 3 once the load ended (088F4398 writes +4). Here the same on the screen directly: the held frame is black by
 * then (k = 1 - t x 0.75 is 0 from 1.33 s), so the opaque draw takes colour x a, the added ones colour x g x a. The
 * texture's raster is the RwTexture's first word. Not known: the GE cull state and colour doubling the game leaves on
 * (taken: none, none). */
static void load_wrf(uint32_t a, float f);   /* below */
#define LOAD_ICON_VA 0x089F5740u
#define LOAD_ICON_VB 0x089F5840u
#define LOAD_ICON_TEX 0x089F5934u
#define LOAD_ICON_ANG 0x089F5938u
static uint64_t load_icon_calls, load_icon_sent, load_icon_bad;
static void load_m3(float r[9], const float a[9], const float b[9]){
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[3 * i + j] = a[3 * i] * b[j] + a[3 * i + 1] * b[3 + j] + a[3 * i + 2] * b[6 + j];
}
static void load_rot(float m[9], int axis, float deg){   /* RwMatrixRotate about x / y / z, row vectors (v' = v M) */
    const float r = deg * 0.017453292f, c = cosf(r), s = sinf(r);
    float q[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (axis == 0) { q[4] = c; q[5] = s; q[7] = -s; q[8] = c; }
    else if (axis == 1) { q[0] = c; q[2] = -s; q[6] = s; q[8] = c; }
    else { q[0] = c; q[1] = s; q[3] = -s; q[4] = c; }
    float t[9]; load_m3(t, m, q); memcpy(m, t, sizeof t);
}
static unsigned load_icon_vtx(vrw_icon_vertex *out, uint32_t base, const float m[9], float scale, float k){
    unsigned n = 0;
    for (unsigned i = 0; i < 12u; i++) {
        const uint32_t a = base + 20u * i, uv = rd32(a), col = rd32(a + 4u);
        const float x = rdf(a + 8u), y = rdf(a + 12u), z = rdf(a + 16u);
        const float cx = (x * m[0] + y * m[3] + z * m[6]) * scale, cy = (x * m[1] + y * m[4] + z * m[7]) * scale;
        const float cz = (x * m[2] + y * m[5] + z * m[8]) * scale + 5.0f;
        if (!(cz > 0.01f)) return 0;   /* behind the camera's near plane: not drawn (never for the game's model) */
        const float nx = cx / (cz * 0.5294118f), ny = cy / (cz * 0.3f);
        const float bx = 128.0f + nx * 128.0f, by = 80.0f - ny * 80.0f;   /* the 256 x 160 buffer's pixels */
        vrw_icon_vertex *v = &out[n++];
        v->x = (360.0f + bx * (120.0f / 256.0f)) * 2.0f; v->y = (204.0f + by * (68.0f / 160.0f)) * 2.0f;
        v->u = (float)(uv & 0xFFFFu) / 32768.0f; v->v = (float)(uv >> 16) / 32768.0f;
        for (unsigned c = 0; c < 3u; c++) { float f = (float)((col >> (8u * c)) & 0xFFu) * k; v->rgba[c] = (uint8_t)(f > 255.0f ? 255.0f : f + 0.5f); }
        v->rgba[3] = (uint8_t)(col >> 24);
    }
    return n;
}
static void load_icon(uint32_t o, float t){
    if (!(t > 2.0f)) return;
    load_icon_calls++;
    float a = (t - 2.0f) * 2.0f; if (a > 1.0f) a = 1.0f;
    const float end = rdf(o + 4u);
    if (end < t) { a -= (t - end) * 3.0f; if (a < 0.0f) a = 0.0f; }
    float ang[3] = { rdf(LOAD_ICON_ANG) + 0.2f, rdf(LOAD_ICON_ANG + 4u) + 0.6f, rdf(LOAD_ICON_ANG + 8u) + 1.4f };
    for (unsigned i = 0; i < 3u; i++) load_wrf(LOAD_ICON_ANG + 4u * i, ang[i]);
    float m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    load_rot(m, 0, ang[0]); load_rot(m, 1, ang[1]); load_rot(m, 2, ang[2]);
    const uint32_t tex = rd32(LOAD_ICON_TEX), raster = tex ? rd32(tex) : 0u;
    static vrw_icon_vertex v[144];
    unsigned n = load_icon_vtx(v, LOAD_ICON_VA, m, 1.0f, a);
    const unsigned main_n = n;
    const float sn = sinf((t - 2.0f) * 5.0f);
    float sc = 1.04f;
    for (int i = 10; i >= 1 && n == main_n + 12u * (unsigned)(10 - i); i--, sc += 0.04f) {
        const float g = (float)(unsigned)((float)i * (sn * 0.5f + 0.5f) * 17.0f) / 255.0f;
        n += load_icon_vtx(v + n, LOAD_ICON_VB, m, sc, g * a);
    }
    static const uint16_t clip[4] = { 720, 408, 960, 544 };
    if (main_n != 12u || n != 132u || !raster) { load_icon_bad++; return; }
    if (vrw_fade_icon(v, n, main_n, raster, clip)) load_icon_sent++;
    if (load_icon_calls % 120u == 1u)
        fprintf(stderr, "VRW LOADICON calls=%llu sent=%llu bad=%llu tex=%08X raster=%08X a=%.2f\n", (unsigned long long)load_icon_calls,
                (unsigned long long)load_icon_sent, (unsigned long long)load_icon_bad, (unsigned)tex, (unsigned)raster, (double)a);
}
static void load_wrf(uint32_t a, float f){ uint32_t v; memcpy(&v, &f, 4); wr32(a, v); }
static void load_fade(uint32_t o, unsigned mode){
    if (!o) return;
    load_calls[mode - 1u]++;
    const float t = rdf(o), calls = rdf(o + 8u);
    float k = 1.0f - t * (mode == 1u ? 0.75f : 0.5f);
    if (k < 0.0f) k = 0.0f;
    if (vrw_fade_frame(k, calls == 0.0f)) load_shown++;
    if (mode == 2u) {   /* 088E804C(t x 0.7) */
        float g = t * 0.7f; if (g <= 0.0f) g = 0.0f; if (g >= 1.0f) g = 1.0f;
        const uint32_t grain = rd32(LOAD_GRAIN_OBJ);
        if (grain) load_wrf(grain + 0x18u, g);
    }
    (void)call(LOAD_GRAIN_TICK, NULL, 0);
    if (mode == 1u) load_icon(o, t);   /* vrw236 */
    load_wrf(o + 8u, (float)((int)calls + 1));
    load_wrf(o, t + 0.016666668f);
    if ((load_calls[0] + load_calls[1]) % 120u == 1u)
        fprintf(stderr, "VRW LOAD fade1=%llu fade2=%llu shown=%llu icon_calls=%llu\n", (unsigned long long)load_calls[0],
                (unsigned long long)load_calls[1], (unsigned long long)load_shown, (unsigned long long)load_icon_calls);
}
/* 088F469C(object): mode 1 */
int vrw_game_load_fade1(uint32_t o){ load_fade(o, 1u); return 0; }
/* 088F4460(object): mode 2 */
int vrw_game_load_fade2(uint32_t o){ load_fade(o, 2u); return 0; }

