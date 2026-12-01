/* cam3p: the third-person free camera (right stick orbit around Travis), plain Vita C.
 * Included by frame_mc.c just above fmc_director_pose (it uses r32 / rf, slot_cam, extra_head).
 *
 * What it does: in fmc_director_pose (08813534's first half) the camera frame normally gets the
 * extra (scripted) camera's matrix, the active zone camera's or the director's blend (088132D4).
 * Here, when the scripted list +0x198 is empty and a player exists, the frame gets our own orbit
 * matrix instead; the zone cameras keep updating in fmc_director_update, only their pose is not
 * shown. Numbers as PS2 Cam Acolyte's "modern controls": 3 rad/s at full stick, pitch -70..30
 * degrees, offsets side 0 / height 1.5 / distance 3.0. Unlike the mod, walls pull the camera in
 * (the level's collision mesh, native monster/world_collision.inc = 0892DA48).
 *
 * Travis' movement reads the camera frame (08822DC4: right +0x10, at +0x30), so it follows this
 * camera by itself; the forward lock of 08836B1C is neutralised in player_mc2/pmc2_tick.c's
 * control_frame through sho_cam3p_free().
 *
 * Switch: the New Game screen's Camera row (native/port_options.c, ux0:data/sho_native/port_options.txt
 * "camera=free"), asked on every pose. Speed: the Camera speed row ("camspeed=1..5", default 3 = factor 1),
 * also asked on every pose, scales the stick's target turn rate (yaw and pitch); the recentres keep theirs. Classic (the default, also without that unit) = this file does
 * nothing and the game's path runs untouched; Free = ours.
 *
 * Guest fields read (REA pseudocode, sho-rea-decomp/seeded/functions):
 *   sUpdateData (FMC_UPD): +8 dt, +0x10 dt valid (088145A8.., fmc_director_update), +0x14 the player
 *     (0x8827a88.c:68-69 FUN_0883e200(*(GetUpdateData()+0x14)) = the player's position)
 *   player +0x38 its frame/matrix, +0x40 of it the position (0x883e200.c)
 *   director +0x198 scripted list (0x8813534.c: **(d+0x198) the extra head), the active slot camera
 *     d + *(d+8)*4 + 0xD8 (0x8813534.c), its matrix *(cam+0x38): +0x30 at, +0x40 position
 *     (0x88132d4.c blend source, 0x883e290.c at)
 *   level 089EF088 +0xC zone, zone +0x78 its collision world (0x887e5b4.c; charsm_mc.c 0886D074 does
 *     the same walk); the world is only handed to sho_wcol_segment_host (host arrays, no guest reads)
 *   recentre (draft 2026-11-30): the player's facing = the at row of its matrix, player +0x38 -> +0x30
 *     (x) / +0x38 (z) (0x883e290.c: FUN_0883e290 = *(p+0x38)+0x30, the "at" the player code turns; the
 *     bench reads the facing the same way, sho_bench_io.c bench_player_read). L: the game's own query, the
 *     one 08813978 sends (0x8813978.c:39-45: only in state *(089EFEB0)+0x9C == 0x1B, message 08D8AFB8,
 *     bit 0x400 of the answer); the pad answers it with its +0x160 (0x88990fc.c:237-238, player_native.c
 *     sho_pad_on_message), where L (PSP 0x100) is bit 0x400 (0x889839c.c:40-41, player_native.c pressed[]).
 *     Uses frame_mc.c's G_PLAYER_STATE / H_CAM_QUERY / sho_msg_query, no new address.
 *   crawl (crawlcam 2026-11-30): the player's current animation state name, read as 088A4F9C reads it:
 *     graph = player +0x2B8, its definition *(graph +0x804) (+0 the state count, +8 the records of 0x98),
 *     the current index *(graph +0x80C), the name at record +4 (player_mc2 pmc2_graph_state_name reads the
 *     same). Crawling = the name begins with "Crawl" ignoring case, exactly the game's own test 08830C10
 *     (0889BE28(name, "Crawl", 5)); Travis' graph has three such states, Crawl_Idle 194, Crawling 195,
 *     Crawling_Back 200, entered only through EG_Shop's CFMAController "setIdleCrawl" (after IGC_Hole).
 * Guest fields written: none here; the camera frame matrix fmc_director_pose already writes.
 *
 * Inertia (draft 2026-11-30, cam_inertia; no new guest reads, all on values read above): the stick sets a
 * target turn speed and the speed eases to it (cam3p_ease_vel: quick up, a bit slower down); the pivot
 * follows Travis on a critically damped spring (cam3p_spring: a small lag, no overshoot, snapped on a
 * (re-)seed, never more than CAM3P_FOLLOW_MAX behind); the distance goes in at once at a wall / the
 * ceiling and eases back out on a spring. Every step is the exact solution for its dt (no per-frame
 * factors), so 30 and 60 FPS move the same; dt is clamped to 0.1 s as before. */

#define CAM3P_LEVEL      0x089EF088u   /* the level: +0xC zone, zone +0x78 its collision world */
#define CAM3P_TURN       3.0f          /* rad/s at full stick */
#define CAM3P_PITCH_MIN  (-50.0f * 0.017453292f)   /* hd4: -70 put the camera 4 m up, through ceilings */
#define CAM3P_PITCH_MAX  (30.0f * 0.017453292f)
#define CAM3P_SIDE       0.0f          /* along the screen's right */
#define CAM3P_HEIGHT     1.5f          /* pivot above the player's position */
#define CAM3P_DIST       3.0f
#define CAM3P_DEAD       0.2f          /* stick dead zone (of the full deflection) */
#define CAM3P_WALL_GAP   0.3f          /* kept between the camera and the wall it hit */
#define CAM3P_MIN_DIST   0.4f
#define CAM3P_BLEND_T    0.4f          /* s: slide from the game's camera position after a hand-over */
#define CAM3P_BLEND_MAX  8.0f          /* farther than this: cut, no slide */
#define CAM3P_TELEPORT   4.0f          /* the player moved more in one frame: re-seed (zone change) */
#define CAM3P_CEIL       2.5f          /* hd4: the camera at most this above the player's feet (the collision mesh
                                        * (zone +0x78, CBSP) has the walls but no ceilings: hd3b went up through one) */
/* hd4: the camera classes the game keeps for itself (vtable at camera +0x3C, set by their constructors:
 * 0881CBC8 CPeepholeCamera, 0888A848 CIGCCamera, 0881B184 CFmaCamera, 0881E5E4 CTnfCamera) */
#define CAM3P_VT_PEEP    0x08CF9EA8u
#define CAM3P_VT_IGC     0x08D00D08u
#define CAM3P_VT_FMA     0x08CF9D10u
#define CAM3P_VT_TNF     0x08CFA038u
/* recentre behind Travis (his facing): automatic while he moves and the right stick rests, and on L */
#define CAM3P_AUTO_DELAY 0.5f          /* s after the last right-stick input (cam2: 1.0 -> 0.5, 1 s was too long) */
#define CAM3P_AUTO_SPEED 0.5f          /* units/s on the ground: below this he stands (no auto turn) */
#define CAM3P_SPEED_T    0.15f         /* s: smoothing of that speed (steps of the walk cycle) */
#define CAM3P_AUTO_T     0.6f          /* s: smooth time of the critically damped turn */
#define CAM3P_AUTO_MAX   1.5f          /* rad/s: the auto turn never faster */
#define CAM3P_AUTO_FADE0 (90.0f * 0.017453292f)    /* facing this far from the camera: full auto turn, */
#define CAM3P_AUTO_FADE1 (135.0f * 0.017453292f)   /* this far (he runs toward the camera): none (no spin) */
#define CAM3P_PITCH_REST (-10.0f * 0.017453292f)   /* the pitch both recentres ease to (looking a bit down) */
#define CAM3P_PITCH_T    2.0f          /* s: time constant of the auto pitch ease */
#define CAM3P_L_TIME     0.25f         /* s: the L turn (smoothstep) */
/* inertia / smoothing (cam_inertia) */
#define CAM3P_STICK_UP_T   0.035f      /* s: time constant of the turn speed toward a stronger push (95 % in ~0.1 s) */
#define CAM3P_STICK_DOWN_T 0.06f       /* s: toward a weaker push / the stick let go (95 % stopped in ~0.18 s) */
#define CAM3P_FOLLOW_T     0.12f       /* s: the pivot's lag behind Travis at a steady speed (critically damped, 2 / omega) */
#define CAM3P_FOLLOW_TY    0.18f       /* s: the same vertically (steps, stairs: a softer bob) */
#define CAM3P_FOLLOW_MAX   1.0f        /* units: the pivot never farther than this from Travis (no drag across the level) */
#define CAM3P_OUT_T        0.17f       /* s: the distance back out after a wall / ceiling let go (critically damped,
                                        * 2 / omega: 95 % in ~0.4 s); in is at once */

void psp_ctrl_last_look(uint8_t *rx, uint8_t *ry, int *mdx, int *mdy) __attribute__((weak));   /* repo/src/hle/misc.c */
int sho_wcol_segment_host(uint32_t world, const float p0[3], const float p1[3], float hit[3], float n[3]) __attribute__((weak));

static struct {
    int shown;             /* the last pose was ours */
    int seeded;
    uint32_t player;
    float yaw, pitch, dist;
    float last[3];         /* the player's position last frame */
    float from[3];         /* the game's camera position at the hand-over */
    float blend;           /* 0..1 of the slide, 1 = done */
    uint64_t poses, seeds, cuts, wall_hits;
    float speed;           /* smoothed ground speed of the player, units/s */
    float idle;            /* s since the last right-stick input */
    float yaw_v;           /* rad/s of the auto turn (critically damped) */
    int l_held, l_on;      /* L as the last pose saw it; an L turn runs */
    float l_t, l_rem, l_pitch;   /* its time, the yaw still to turn at the press, the pitch at the press */
    unsigned autos, lturns;      /* frames with an auto turn, L turns started */
    float yv, pv;          /* rad/s of the stick's yaw / pitch turn (eased toward the stick's target) */
    float piv[3], piv_v[3], piv_to[3];   /* the smoothed pivot, its velocity, the target it went to last frame */
    float dist_v;          /* units/s of the distance easing back out */
    int crawl;             /* crawlcam: Travis crawled at the last pose (the game's camera was shown) */
    unsigned crawls;       /* crawlcam: crawl spells seen (log) */
} c3;

/* player_mc2/pmc2_tick.c (08836B1C's port) asks this: 1 while our camera is the one shown */
int sho_cam3p_free(void) { return c3.shown; }

#if defined(__vita__) || defined(SHO_CAM3P_TEST)
#include <stdio.h>
int sho_port_camera_free(void) __attribute__((weak));   /* native/port_options.c */
float sho_port_camera_speed(void) __attribute__((weak)); /* native/port_options.c: 0.5 .. 1.75, step 3 = 1 */
static int cam3p_on(void)
{
#ifdef SHO_CAM3P_TEST
    return 1;
#else
    return sho_port_camera_free && sho_port_camera_free();
#endif
}
static float cam3p_speed(void)
{
#ifdef SHO_CAM3P_TEST
    return 1.0f;
#else
    return sho_port_camera_speed ? sho_port_camera_speed() : 1.0f;
#endif
}
static float cam3p_stick(uint8_t v)
{
    float x = ((float)v - 128.0f) / 127.0f;
    if (x > 1.0f) x = 1.0f; else if (x < -1.0f) x = -1.0f;
    const float a = fabsf(x);
    if (a <= CAM3P_DEAD) return 0.0f;
    return copysignf((a - CAM3P_DEAD) / (1.0f - CAM3P_DEAD), x);
}
static float cam3p_clamp_pitch(float p) { return p < CAM3P_PITCH_MIN ? CAM3P_PITCH_MIN : p > CAM3P_PITCH_MAX ? CAM3P_PITCH_MAX : p; }
/* the stick's turn speed *v (rad/s) eased toward target over dt: v = target + (v0 - target) e^(-dt/T), T quick
 * when the push grows (same way), slower when it shrinks, reverses or lets go. Returns the angle turned this
 * frame, the exact integral of that speed; a reversal switches to the quick T where the speed crosses 0, inside
 * the frame, so the frame rate does not change the path. */
static float cam3p_ease_vel(float *v, float target, float dt)
{
    float turned = 0.0f;
    if (target != 0.0f && *v != 0.0f && (target > 0.0f) != (*v > 0.0f)) {   /* reversing: slow down to 0 first */
        const float t0 = CAM3P_STICK_DOWN_T * logf((*v - target) / -target);   /* when the speed crosses 0 */
        if (t0 >= dt) {
            const float e = expf(-dt / CAM3P_STICK_DOWN_T);
            turned = target * dt + (*v - target) * CAM3P_STICK_DOWN_T * (1.0f - e);
            *v = target + (*v - target) * e;
            return turned;
        }
        turned = target * t0 + (*v - target) * CAM3P_STICK_DOWN_T * (1.0f + target / (*v - target));   /* e = -target / (v - target) */
        *v = 0.0f; dt -= t0;
    }
    const int up = target != 0.0f && fabsf(target) > fabsf(*v);   /* the same way here (or from rest) */
    const float t = up ? CAM3P_STICK_UP_T : CAM3P_STICK_DOWN_T, e = expf(-dt / t);
    turned += target * dt + (*v - target) * t * (1.0f - e);
    *v = target + (*v - target) * e;
    if (target == 0.0f && fabsf(*v) < 1.0e-3f) *v = 0.0f;   /* stopped (no endless tail) */
    return turned;
}
/* one exact step of a critically damped spring (omega w), x with velocity *v toward a target that moves in a
 * straight line from t0 to t1 during the frame (so a steadily moving target is followed 2 / w behind at any frame
 * rate). A target at rest is never crossed: a crossing ends at it, at rest. */
static float cam3p_spring(float x, float t0, float t1, float *v, float w, float dt)
{
    if (!(dt > 0.0f)) return x;
    const float u = (t1 - t0) / dt, off = 2.0f * u / w;   /* the target's speed; the steady lag it causes */
    const float z = x - t0 + off, zv = *v - u, e = expf(-w * dt), a = zv + w * z;   /* about the steady lag */
    const float zn = (z + a * dt) * e;
    *v = (zv - w * a * dt) * e + u;
    const float n = zn - off;   /* new x - t1 */
    if (t0 == t1 && n * (x - t1) < 0.0f) { *v = 0.0f; return t1; }
    return t1 + n;
}
/* the pivot (Travis + height) followed by the spring, at most CAM3P_FOLLOW_MAX behind */
static void cam3p_pivot(const float target[3], float dt)
{
    float d2 = 0.0f;
    for (int k = 0; k < 3; k++) {
        c3.piv[k] = cam3p_spring(c3.piv[k], c3.piv_to[k], target[k], &c3.piv_v[k], 2.0f / (k == 1 ? CAM3P_FOLLOW_TY : CAM3P_FOLLOW_T), dt);
        d2 += (c3.piv[k] - target[k]) * (c3.piv[k] - target[k]);
    }
    memcpy(c3.piv_to, target, sizeof c3.piv_to);
    if (d2 > CAM3P_FOLLOW_MAX * CAM3P_FOLLOW_MAX) {
        const float s = CAM3P_FOLLOW_MAX / sqrtf(d2);
        for (int k = 0; k < 3; k++) c3.piv[k] = target[k] + (c3.piv[k] - target[k]) * s;
    }
}
/* yaw / pitch from the game's active camera (its at, +0x30 of its matrix), the slide from its position */
static void cam3p_seed(uint32_t d, const float pivot[3], int slide)
{
    const uint32_t cam = slot_cam(d);
    float at[3] = { 0.0f, 0.0f, 1.0f }, pos[3] = { pivot[0], pivot[1], pivot[2] };
    if (cam && r32(cam + 0x38u)) {
        const uint32_t m = r32(cam + 0x38u);
        for (int k = 0; k < 3; k++) { at[k] = rf(m + 0x30u + 4u * k); pos[k] = rf(m + 0x40u + 4u * k); }
    }
    const float flat = sqrtf(at[0] * at[0] + at[2] * at[2]);
    if (0.0001f < flat) c3.yaw = atan2f(at[2], at[0]);
    c3.pitch = cam3p_clamp_pitch(atan2f(at[1], flat));
    c3.dist = CAM3P_DIST;
    const float dx = pos[0] - pivot[0], dy = pos[1] - pivot[1], dz = pos[2] - pivot[2];
    const int near_enough = dx * dx + dy * dy + dz * dz < CAM3P_BLEND_MAX * CAM3P_BLEND_MAX;
    if (slide && near_enough) { memcpy(c3.from, pos, sizeof pos); c3.blend = 0.0f; }
    else { c3.blend = 1.0f; if (slide) c3.cuts++; }
    c3.seeded = 1; c3.seeds++;
    c3.speed = 0.0f; c3.idle = 0.0f; c3.yaw_v = 0.0f; c3.l_on = 0;   /* recentre: start over after a hand-over */
    memcpy(c3.piv, pivot, sizeof c3.piv); memcpy(c3.piv_to, pivot, sizeof c3.piv_to);   /* inertia: the pivot snaps, nothing carries over */
    memset(c3.piv_v, 0, sizeof c3.piv_v);
    c3.yv = 0.0f; c3.pv = 0.0f; c3.dist_v = 0.0f;
}
/* the distance the walls allow along pivot -> pivot + dir * want (dir unit) */
static float cam3p_wall(const float pivot[3], const float dir[3], float want)
{
    if (!sho_wcol_segment_host) return want;
    const uint32_t level = r32(CAM3P_LEVEL), zone = level ? r32(level + 0xCu) : 0u;
    const uint32_t W = zone ? r32(zone + 0x78u) : 0u;
    if (!W) return want;
    const float reach = want + CAM3P_WALL_GAP;
    const float to[3] = { pivot[0] + dir[0] * reach, pivot[1] + dir[1] * reach, pivot[2] + dir[2] * reach };
    float hit[3], n[3];
    if (sho_wcol_segment_host(W, pivot, to, hit, n) != 1) return want;   /* 0 clear, -1 no mesh: as clear */
    c3.wall_hits++;
    const float hx = hit[0] - pivot[0], hy = hit[1] - pivot[1], hz = hit[2] - pivot[2];
    float d = sqrtf(hx * hx + hy * hy + hz * hz) - CAM3P_WALL_GAP;
    if (d < CAM3P_MIN_DIST) d = CAM3P_MIN_DIST;
    return d < want ? d : want;
}
/* our camera matrix into m (the frame's +0x10..+0x4F: right, up, at, position, as 088132D4 lays them:
 * right = up x at, up = at x right). 1 = filled (show ours), 0 = the game's pose. */
/* the field of view while ours is shown: follows the game's toward it, ~0.35 s time constant (a cut no longer jumps) */
static struct { float fov, dt, last; int ok; unsigned jumps, frames; } c3f;
static float cam3p_fov(float game)
{
    c3f.frames++;
    if (!c3f.ok || !(c3f.fov > 0.0f)) { c3f.fov = game; c3f.ok = 1; return game; }
    if (c3f.last > 0.0f && fabsf(game - c3f.last) > 0.03f * c3f.last) c3f.jumps++;   /* hd4: the game's value cut (> 3 % in one frame; it is tan(fov / 2)) */
    c3f.last = game;
    const float k = c3f.dt > 0.0f ? 1.0f - expf(-c3f.dt / 0.35f) : 0.0f;
    c3f.fov += (game - c3f.fov) * k;
    if (c3f.frames % 1800u == 0u) fprintf(stderr, "CAM3P fov=%.2f game=%.2f jumps=%u auto=%u lturns=%u\n", (double)c3f.fov, (double)game, c3f.jumps, c3.autos, c3.lturns);
    return c3f.fov;
}
extern volatile int sho_cam3p_cutscene __attribute__((weak));   /* player_mc2/pmc2_tick.c */
static int cam3p_cutscene(void) { return &sho_cam3p_cutscene && sho_cam3p_cutscene; }
/* hd4: is the active camera one of the game's own views (door peephole, cutscene, path flight, grab/turn-and-face)?
 * A camera pair (vtable +0xD0 / +0xD4 halves, 08814C4C) counts when either half is one. New classes are logged once. */
static int cam3p_special_vt(uint32_t vt) { return vt == CAM3P_VT_PEEP || vt == CAM3P_VT_IGC || vt == CAM3P_VT_FMA || vt == CAM3P_VT_TNF; }
static int cam3p_game_view(uint32_t d)
{
    const uint32_t cam = slot_cam(d);
    if (!cam) return 0;
    const uint32_t vt = r32(cam + 0x3Cu);
    static uint32_t seen[16]; static unsigned nseen;
    unsigned k = 0; while (k < nseen && seen[k] != vt) k++;
    if (k == nseen && nseen < 16u) { seen[nseen++] = vt; fprintf(stderr, "CAM3P camera class vt=%08X special=%d\n", (unsigned)vt, cam3p_special_vt(vt)); }
    if (cam3p_special_vt(vt)) return 1;
    if (vt == 0x08CF9A38u) {   /* CameraPair */
        const uint32_t a = r32(cam + 0xD0u), b = r32(cam + 0xD4u);
        if ((a && cam3p_special_vt(r32(a + 0x3Cu))) || (b && cam3p_special_vt(r32(b + 0x3Cu)))) return 1;
    }
    return 0;
}
/* crawlcam: Travis is in one of the game's crawl states (08830C10: the current state's name begins with
 * "Crawl", ignoring case). The crawl is a scripted passage (EG_Shop: camCrawl, teleportCrawl, setIdleCrawl):
 * the game's own camera is shown, as for the peephole / IGC / Fma / Tnf views. Returns the name's address
 * (0 = none / not crawling) so the change can be logged. */
static uint32_t cam3p_state_name(uint32_t player)
{
    const uint32_t g = player + 0x2B8u, def = r32(g + 0x804u);
    if (!def) return 0u;
    const uint32_t recs = r32(def + 8u), idx = r32(g + 0x80Cu);
    if (!recs || idx >= r32(def)) return 0u;
    return recs + idx * 0x98u + 4u;
}
static int cam3p_crawling(uint32_t name)
{
    static const char pre[5] = { 'C', 'R', 'A', 'W', 'L' };   /* compared with bit 0x20 cleared, as 0889BE28 */
    if (!name) return 0;
    for (unsigned k = 0; k < 5u; k++) if ((r8(name + k) & 0xDFu) != (uint8_t)pre[k]) return 0;
    return 1;
}
static void cam3p_log_crawl(int crawl, uint32_t name)
{
    char nm[32]; unsigned k = 0;
    if (name) for (; k + 1u < sizeof nm; k++) { const uint8_t ch = r8(name + k); if (!ch || ch < 0x20u || ch > 0x7Eu) break; nm[k] = (char)ch; }
    nm[k] = 0;
    if (crawl) c3.crawls++;
    fprintf(stderr, "CAM3P crawl=%d state=%s spells=%u shown_before=%d\n", crawl, k ? nm : "-", c3.crawls, c3.shown);
}
/* cam11: Daddy's Room 500 is too small for the orbit (the camera ends up inside Travis): the game's
 * view there, as for the crawl. The zone's name comes from debug.c (the one REL ZONE logs), no new read here. */
extern void sho_zone_name_now(char *out, size_t n);
static int cam3p_small_room(void)
{
    static int was = -1; char z[48];
    sho_zone_name_now(z, sizeof z);
    const int small = !strcmp(z, "MO_1_Room500_D");
    if (small != was) { if (was >= 0 || small) fprintf(stderr, "CAM3P small_room=%d zone=%s\n", small, z[0] ? z : "-"); was = small; }
    return small;
}
static float cam3p_wrap(float a)   /* to -pi..pi (the shortest way around) */
{
    if (!(fabsf(a) <= 1.0e4f)) return 0.0f;
    while (a > 3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}
/* Travis' facing as a camera yaw (the at row of his matrix, flat): 1 = valid */
static int cam3p_facing(uint32_t pm, float *yaw)
{
    const float fx = rf(pm + 0x30u), fz = rf(pm + 0x38u);
    if (!(fx * fx + fz * fz > 1.0e-4f)) return 0;
    *yaw = atan2f(fz, fx);
    return 1;
}
/* L held, asked as 08813978 asks it (state 0x1B, the pad's answer bit 0x400): 0 outside gameplay */
static int cam3p_l_held(void)
{
    const uint32_t g = r32(G_PLAYER_STATE);
    if (!g || r32(g + 0x9Cu) != 0x1Bu) return 0;
    uint32_t answer = 0;
    (void)sho_msg_query(H_CAM_QUERY, &answer);
    return (answer & 0x400u) != 0u;
}
/* critically damped approach of 0 -> want (a relative angle) with a speed limit: the change for this frame.
 * Smooth start and stop (velocity state), no overshoot. Exact exp(-w dt) (cam_inertia; was a closed-form approximation). */
static float cam3p_damp(float want, float *v, float st, float maxv, float dt)
{
    if (!(dt > 0.0f)) return 0.0f;
    const float w = 2.0f / st, e = expf(-w * dt);
    const float lim = maxv * st;
    float c = -want;   /* where we are minus where we go */
    if (c > lim) c = lim; else if (c < -lim) c = -lim;
    const float tmp = (*v + w * c) * dt;
    *v = (*v - w * tmp) * e;
    float out = -c + (c + tmp) * e;
    if (want != 0.0f && (want > 0.0f) == (out > want)) { out = want; *v = 0.0f; }
    return out;
}
/* the recentre: L (a quick smoothstep turn) and the automatic one; the stick always wins */
static void cam3p_follow(uint32_t pm, int stick, float step, float dt)
{
    if (dt > 0.0f) c3.speed += (step / dt - c3.speed) * (1.0f - expf(-dt / CAM3P_SPEED_T));
    float face = 0.0f;
    const int faced = cam3p_facing(pm, &face);
    const int l = cam3p_l_held();
    if (l && !c3.l_held && faced && !stick) {   /* L pressed: cam3: straight behind him at once, as the game's own L
                                                 * (the 0.25 s smoothstep turn looked bad) */
        c3.yaw = face; c3.pitch = cam3p_clamp_pitch(CAM3P_PITCH_REST);
        c3.l_on = 0; c3.yaw_v = 0.0f; c3.lturns++;
        c3.yv = 0.0f; c3.pv = 0.0f;   /* inertia: a coasting stick turn ends */
    }
    c3.l_held = l;
    if (stick) { c3.idle = 0.0f; c3.l_on = 0; c3.yaw_v = 0.0f; return; }   /* never fight the stick */
    c3.idle += dt;
    if (c3.l_on) {
        if (faced) {
            c3.l_t += dt;
            float t = c3.l_t / CAM3P_L_TIME;
            if (t > 1.0f) t = 1.0f;
            const float r = 1.0f - t * t * (3.0f - 2.0f * t);   /* left of the turn: 1 -> 0 */
            c3.yaw = face - c3.l_rem * r;   /* follows him if he turns meanwhile */
            c3.pitch = cam3p_clamp_pitch(CAM3P_PITCH_REST + (c3.l_pitch - CAM3P_PITCH_REST) * r);
            c3.yaw_v = 0.0f;
            if (t < 1.0f) return;
        }
        c3.l_on = 0;
        return;
    }
    float want = 0.0f;   /* 0: hold (a running auto turn runs out smoothly) */
    if (faced && CAM3P_AUTO_DELAY <= c3.idle && CAM3P_AUTO_SPEED < c3.speed) {
        const float diff = cam3p_wrap(face - c3.yaw), a = fabsf(diff);
        const float k = a <= CAM3P_AUTO_FADE0 ? 1.0f : a >= CAM3P_AUTO_FADE1 ? 0.0f
                      : (CAM3P_AUTO_FADE1 - a) / (CAM3P_AUTO_FADE1 - CAM3P_AUTO_FADE0);
        want = diff * k;
        if (0.0f < k) {
            c3.autos++;
            c3.pitch = cam3p_clamp_pitch(c3.pitch + (CAM3P_PITCH_REST - c3.pitch) * (1.0f - expf(-dt / CAM3P_PITCH_T)));
        }
    }
    c3.yaw += cam3p_damp(want, &c3.yaw_v, CAM3P_AUTO_T, CAM3P_AUTO_MAX, dt);
}
static int cam3p_pose(uint32_t d, uint32_t upd, uint32_t head, uint32_t m[16])
{
    if (!cam3p_on()) { c3.shown = 0; c3.seeded = 0; c3f.ok = 0; return 0; }   /* Classic (it can change between two new games) */
    const uint32_t player = r32(upd + 0x14u);
    const uint32_t pm = player ? r32(player + 0x38u) : 0u;
    const uint32_t sname = pm ? cam3p_state_name(player) : 0u;
    const int crawl = cam3p_crawling(sname);
    if (crawl != c3.crawl) { cam3p_log_crawl(crawl, sname); c3.crawl = crawl; }   /* crawlcam: once per change */
    if (head || !pm || crawl || cam3p_small_room() || cam3p_cutscene() || cam3p_game_view(d)) {   /* a scripted camera, a cutscene, a crawl (or no player): the game's, and a re-seed after */
        c3.shown = 0; c3.seeded = 0; c3f.ok = 0;
        return 0;
    }
    float dt = r32(upd + 0x10u) ? rf(upd + 8u) : 0.0f;
    if (!(dt > 0.0f)) dt = 0.0f; else if (dt > 0.1f) dt = 0.1f;
    c3f.dt = dt;
    const float pp[3] = { rf(pm + 0x40u), rf(pm + 0x44u), rf(pm + 0x48u) };
    const float pivot[3] = { pp[0], pp[1] + CAM3P_HEIGHT, pp[2] };
    if (c3.seeded && player == c3.player) {
        const float jx = pp[0] - c3.last[0], jy = pp[1] - c3.last[1], jz = pp[2] - c3.last[2];
        if (jx * jx + jy * jy + jz * jz > CAM3P_TELEPORT * CAM3P_TELEPORT) { c3.seeded = 0; c3.shown = 0; }
    }
    const int cont = c3.seeded && player == c3.player;   /* c3.last is this player's previous frame */
    if (!c3.seeded || player != c3.player) cam3p_seed(d, pivot, !c3.shown);
    float step = 0.0f;   /* ground distance since the last pose (the recentre's "he moves") */
    if (cont) { const float mx = pp[0] - c3.last[0], mz = pp[2] - c3.last[2]; step = sqrtf(mx * mx + mz * mz); }
    c3.player = player;
    memcpy(c3.last, pp, sizeof pp);

    uint8_t rx = 128, ry = 128;
    if (psp_ctrl_last_look) psp_ctrl_last_look(&rx, &ry, NULL, NULL);
    const float sx = cam3p_stick(rx), sy = cam3p_stick(ry);
    const int stick = sx != 0.0f || sy != 0.0f;
    if (stick && c3.yaw_v != 0.0f) c3.yv = c3.yaw_v;   /* a running auto turn hands its speed to the stick (no jolt) */
    const float turn = CAM3P_TURN * cam3p_speed();   /* the Camera speed row; the inertia times stay */
    c3.yaw += cam3p_ease_vel(&c3.yv, sx * turn, dt);
    const float p = c3.pitch + cam3p_ease_vel(&c3.pv, -sy * turn, dt);   /* stick up (ry < 128) looks up */
    c3.pitch = cam3p_clamp_pitch(p);
    if (c3.pitch != p) c3.pv = 0.0f;   /* at a limit: no speed stored into it */
    cam3p_follow(pm, stick, step, dt);
    c3.yaw = cam3p_wrap(c3.yaw);
    cam3p_pivot(pivot, dt);
    const float *piv = c3.piv;   /* from here on the smoothed pivot (the ceiling still from his feet) */

    const float cp = cosf(c3.pitch);
    float at[3] = { cosf(c3.yaw) * cp, sinf(c3.pitch), sinf(c3.yaw) * cp };
    float right[3] = { at[2], 0.0f, -at[0] };   /* (0,1,0) x at */
    normalize3(right);
    float up[3] = { at[1] * right[2] - at[2] * right[1], at[2] * right[0] - at[0] * right[2], at[0] * right[1] - at[1] * right[0] };
    /* the camera behind the pivot: -at * dist, and the side offset along the screen's right (-right) */
    float back[3] = { -at[0] * CAM3P_DIST - right[0] * CAM3P_SIDE, -at[1] * CAM3P_DIST - right[1] * CAM3P_SIDE, -at[2] * CAM3P_DIST - right[2] * CAM3P_SIDE };
    const float want = sqrtf(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
    if (0.0f < want) for (int k = 0; k < 3; k++) back[k] /= want;
    float allowed = cam3p_wall(piv, back, want);
    if (back[1] > 0.01f) {   /* hd4: no higher than CAM3P_CEIL above the feet */
        float ceil = (pp[1] + CAM3P_CEIL - piv[1]) / back[1];
        if (ceil < CAM3P_MIN_DIST) ceil = CAM3P_MIN_DIST;
        if (ceil < allowed) allowed = ceil;
    }
    if (allowed < c3.dist) { c3.dist = allowed; c3.dist_v = 0.0f; }   /* in at once */
    else c3.dist = cam3p_spring(c3.dist, allowed, allowed, &c3.dist_v, 2.0f / CAM3P_OUT_T, dt);   /* out gently, no overshoot */
    float pos[3] = { piv[0] + back[0] * c3.dist, piv[1] + back[1] * c3.dist, piv[2] + back[2] * c3.dist };
    if (c3.blend < 1.0f) {   /* slide from where the game's camera was (smoothstep) */
        const float t = c3.blend, s = t * t * (3.0f - 2.0f * t);
        for (int k = 0; k < 3; k++) pos[k] = c3.from[k] + (pos[k] - c3.from[k]) * s;
        c3.blend += dt / CAM3P_BLEND_T;
        if (c3.blend > 1.0f) c3.blend = 1.0f;
    }
    const float *rows[4] = { right, up, at, pos };
    for (int r = 0; r < 4; r++) { for (int k = 0; k < 3; k++) memcpy(&m[4 * r + k], &rows[r][k], 4); m[4 * r + 3] = 0; }
    c3.shown = 1; c3.poses++;
    return 1;
}
#else
/* host tests of frame_mc (tests/frame_mc_test.c compare against the game's code): the PSP camera */
static int cam3p_pose(uint32_t d, uint32_t upd, uint32_t head, uint32_t m[16]) { (void)d; (void)upd; (void)head; (void)m; return 0; }
static float cam3p_fov(float game) { return game; }
#endif
