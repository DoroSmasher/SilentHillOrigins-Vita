/* fix/camera (2026-11-05): the start of a RenderWare camera as Vita C
 * (SHO_CAMERA_NATIVE, default on; build.py renames the generated wrappers to
 * native_reference_08980444 / 0898ABE0 / 0897FA28, the fallback of each).
 *
 * The chain (REA): 08974270 calls camera+0x18 = 089740D4, which stores the current
 * camera, walks the dirty frames (08979DAC, not here) and calls the device's
 * 08980444 (a0 unused, a1 = camera), which returns 1.
 *   08980444: GU offset/viewport/scissor from the camera's raster, the projection
 *     (parallel when camera+0x14 == 2) into 08D8A250, its copy 08D85810 with the
 *     flag 08CF8570 (what 0896F900 does) and the top of matrix stack 0, the view on
 *     stack 1 (0898ABE0), identity on stack 2, flush 0898A534, then the clip planes
 *     of the camera's plugin block (camera + word 08D8D478).
 *   0898ABE0 (eye, at, up): sceGumLookAt on the current stack. Its callers are
 *     08980444 and the once-only 0897F440; neither reads f0 or v0 after it.
 *   0897FA28 (state, value): RwRenderStateSet through the device table: remembers
 *     the value in the block at 08D8B3F8 and sets a dirty bit there, only when the
 *     value changed. The early out is the original's own. Table checked against
 *     the ISO's image at 089ECCF0: states 18 and 19 and anything outside 1..30
 *     return 0, the rest 1. The flush 0897E100 (skin_c.inc) reads the block from
 *     guest memory, so nothing here has to be told about a change.
 *
 * Left out on purpose:
 *   - the walk up the raster's parents at 089804E8: a result nobody reads;
 *   - the words the original goes through on the way: stack mode 0 and 1, the
 *     unfloored origin. No guest code runs in between, the last value is stored;
 *   - the VFPU matrices M5..M7 it leaves behind (tests/camera_native_test.py scans
 *     the generated code for a reader of them that has not written them first).
 * identity * P is P with -0 turned into +0, as vmmul gives (cam_settle).
 *
 * Floats: the same operations in the same order, so normal values give the same
 * bits as the generated code. Only 0898ABE0's product sums in double, rounding once
 * per element as vmmul does here. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef SHO_FIX_CAMERA_BEGIN
#if SHO_VRW
#define SHO_FIX_CAMERA_BEGIN    0   /* N2 dev: 08980444 is the Vita RW driver's vrw_camera_begin (vrw_frame.c) */
#else
#define SHO_FIX_CAMERA_BEGIN    1   /* 08980444 */
#endif
#endif
#ifndef SHO_FIX_CAMERA_LOOKAT
#define SHO_FIX_CAMERA_LOOKAT   1   /* 0898ABE0 */
#endif
#ifndef SHO_FIX_RENDERSTATE_SET
#if SHO_VRW
#define SHO_FIX_RENDERSTATE_SET 0   /* N2 step 3: 0897FA28 is the Vita RW driver's vrw_state_set (vrw_draw.c) */
#else
#define SHO_FIX_RENDERSTATE_SET 1   /* 0897FA28 */
#endif
#endif

void native_reference_08980444(void), native_reference_0898ABE0(void), native_reference_0897FA28(void);
void psp_func_08976CA0(void), psp_func_08981F8C(void), psp_func_08981E08(void), psp_func_08981E9C(void);
void psp_func_0898255C(void), psp_func_0898A534(void);
extern volatile uint32_t sho_prof_fn;

#define G_DEVICE     0x08D8D478u   /* the words below, as one block */
#define D_PLUGIN     0x00u         /* offset of the plugin block in a camera */
#define D_CAMERA     0x08u         /* the current camera */
#define D_MODE       0x1Cu         /* the current matrix stack */
#define D_TOPS       0x20u         /* the tops of the 4 stacks */
#define D_DIRTY      0x30u         /* a bit per stack, cleared by 0898A534 */
#define D_SIZE       0x34u
#define G_CAMERA2    0x08D8B570u
#define G_ORIGIN     0x08D8B580u   /* floor of the camera's position: 0898A3F4 subtracts it */
#define G_ENABLE_ID  0x08D8B47Cu   /* the GU state turned on here, and its "is on" word */
#define G_ENABLE_ON  0x08D8B480u
#define G_PROJ       0x08D8A250u
#define G_PROJ_COPY  0x08D85810u
#define G_PROJ_SET   0x08CF8570u
#define G_RS         0x08D8B3F8u   /* word 0 dirty bits, then the values */
#define RS_SIZE      0x74u

#define C_FRAME      0x04u
#define C_TYPE       0x14u
#define C_RASTER     0x60u
#define C_NO_RS      0x64u         /* nonzero: leave states 6 and 8 alone */
#define C_VIEW_WIN   0x68u
#define C_PAR_WIN    0x70u
#define C_VIEW_OFF   0x78u
#define C_NEAR       0x80u
#define C_FAR        0x84u
#define C_PLANES     0x94u         /* 10 words copied into the block */
#define C_NEAR_QUAD  0x124u        /* 4 corners, then 4 far ones */
#define C_FAR_QUAD   0x154u
#define C_SIZE       0x184u

#define R_WIDTH      0x0Cu         /* raster */
#define R_HEIGHT     0x10u
#define R_X          0x1Cu
#define R_Y          0x1Eu
#define R_SIZE       0x20u

#define P_FLOATS     54u           /* plugin block: 24 corners, 10 plane words, 4 planes */
#define P_SIZE       215u          /* ... and the three sign bytes of the last plane */

#define FRAME_LTM    0x50u

static uint64_t cam_begins, cam_fallbacks, cam_rs_calls, cam_rs_changes;

static inline uint32_t cam_w(const uint8_t *p, uint32_t o){ uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float cam_f(const uint8_t *p, uint32_t o){ float v; memcpy(&v, p + o, 4); return v; }
static inline void cam_store(uint8_t *p, uint32_t o, uint32_t v){ memcpy(p + o, &v, 4); }
static inline float cam_bits(uint32_t b){ float v; memcpy(&v, &b, 4); return v; }

/* ---- 0897FA28 ---------------------------------------------------------- */
#if SHO_FIX_RENDERSTATE_SET
/* -1 when the block is not mapped (the caller takes the reference) */
static int cam_rs_set(uint32_t state, uint32_t value){
    cam_rs_calls++;
    if (state - 1u >= 30u || state == 18u || state == 19u) return 0;
    const uint32_t *rs = psp_mem_read_ptr(G_RS, RS_SIZE);
    if (!rs) return -1;
    uint32_t word, bit, clear = 0u;
    switch (state) {
    case 2:   /* the source and destination together */
        if (value == rs[3] && value == rs[4]) return 1;
        word = 4u; bit = 2u;
        break;
    case 3: case 4:
        if (value == rs[state]) return 1;
        word = state; bit = 2u; clear = 1u;
        break;
    default:  /* 18 and 19 have no slot in the block */
        word = state < 20u ? state : state - 2u;
        bit = 1u << (state < 20u ? state - 1u : state - 3u);
        if (value == rs[word]) return 1;
        break;
    }
    uint32_t *w = psp_mem_ptr(G_RS, RS_SIZE);
    if (!w) return -1;
    if (state == 2u) w[2] = w[3] = value;
    if (clear) w[2] = 0u;
    w[word] = value;
    w[0] |= bit;
    psp_mem_mark_write(G_RS, (word + 1u) * 4u);
    cam_rs_changes++;
    return 1;
}
void psp_func_0897FA28(void){
    const int r = cam_rs_set(psp_cpu.r[4], psp_cpu.r[5]);
    if (r < 0) { native_reference_0897FA28(); return; }
    psp_cpu.r[2] = (uint32_t)r;
}
#elif !SHO_VRW
void psp_func_0897FA28(void){ native_reference_0897FA28(); }
#endif

/* ---- 0898ABE0 ---------------------------------------------------------- */
#define CAM_EPSILON 0x33D6BF95u   /* 1e-7 */
static inline float cam_dot(const float *a, const float *b){ return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]; }
/* in place when longer than 1e-7, so a NaN is normalised too */
static inline void cam_unit(float *v){
    const float q = cam_dot(v, v);
    if (q <= cam_bits(CAM_EPSILON)) return;
    const float k = 1.0f / sqrtf(q);
    v[0] *= k; v[1] *= k; v[2] *= k;
}
static inline void cam_cross(float *o, const float *a, const float *b){
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}
/* the view matrix, rows as in memory */
static void cam_look_at(float *m, const float *eye, const float *at, const float *up_in){
    float f[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
    float up[3] = { up_in[0], up_in[1], up_in[2] }, r[3], u[3];
    cam_unit(f);
    cam_unit(up);
    cam_cross(r, f, up);
    cam_unit(r);
    cam_cross(u, r, f);
    const float b[3] = { -f[0], -f[1], -f[2] };
    m[0] = r[0]; m[1] = u[0]; m[2] = b[0]; m[3] = 0.0f;
    m[4] = r[1]; m[5] = u[1]; m[6] = b[1]; m[7] = 0.0f;
    m[8] = r[2]; m[9] = u[2]; m[10] = b[2]; m[11] = 0.0f;
    m[12] = -cam_dot(eye, r); m[13] = -cam_dot(eye, u); m[14] = -cam_dot(eye, b); m[15] = 1.0f;
}
#if SHO_FIX_CAMERA_LOOKAT
void psp_func_0898ABE0(void){
    const float *eye_p = psp_mem_read_ptr(psp_cpu.r[4], 12), *at_p = psp_mem_read_ptr(psp_cpu.r[5], 12), *up_p = psp_mem_read_ptr(psp_cpu.r[6], 12);
    uint8_t *d = psp_mem_ptr(G_DEVICE, D_SIZE);
    if (!eye_p || !at_p || !up_p || !d) { native_reference_0898ABE0(); return; }
    const uint32_t mode = cam_w(d, D_MODE);
    const uint32_t top = cam_w(d, D_TOPS + mode * 4u) & ~15u;
    float *t = mode < 4u ? psp_mem_ptr(top, 64) : NULL;
    if (!t) { native_reference_0898ABE0(); return; }
    float eye[3], at[3], up[3], m[16], o[16];
    memcpy(eye, eye_p, 12); memcpy(at, at_p, 12); memcpy(up, up_p, 12);
    cam_look_at(m, eye, at, up);
    for (unsigned c = 0; c < 4u; c++)
        for (unsigned k = 0; k < 4u; k++)
            o[c * 4u + k] = (float)((double)m[c * 4u] * t[k] + (double)m[c * 4u + 1u] * t[4u + k] + (double)m[c * 4u + 2u] * t[8u + k] + (double)m[c * 4u + 3u] * t[12u + k]);
    memcpy(t, o, sizeof o);
    cam_store(d, D_DIRTY, cam_w(d, D_DIRTY) | 1u << (mode & 31u));
    psp_mem_mark_write(top, 64);
    psp_mem_mark_write(G_DEVICE + D_DIRTY, 4);
}
#else
void psp_func_0898ABE0(void){ native_reference_0898ABE0(); }
#endif

/* ---- 08980444 ---------------------------------------------------------- */
#if SHO_FIX_CAMERA_BEGIN
/* The result of vmmul by the identity the stack was just reset to */
static inline void cam_settle(float *dst, const float *m){ for (unsigned i = 0; i < 16u; i++) dst[i] = m[i] + 0.0f; }

static void cam_projection(float *p, const uint8_t *c){
    const float near_ = cam_f(c, C_NEAR), far_ = cam_f(c, C_FAR);
    const float ox = cam_f(c, C_VIEW_OFF), oy = cam_f(c, C_VIEW_OFF + 4u);
    memset(p, 0, 64);
    if (cam_w(c, C_TYPE) == 2u) {
        const float w = cam_f(c, C_PAR_WIN), h = cam_f(c, C_PAR_WIN + 4u);
        p[0] = w; p[5] = h;
        p[8] = w * ox; p[9] = h * oy;
        p[10] = -1.0f / (far_ - near_);
        p[12] = -(w * ox); p[13] = -(h * oy);
        p[14] = -(p[10] * near_);
        p[15] = 1.0f;
    } else {
        const float wx = cam_f(c, C_VIEW_WIN) * near_, wy = cam_f(c, C_VIEW_WIN + 4u) * near_;
        const float cx = -(ox * near_), cy = -(oy * near_);
        const float left = cx - wx, bottom = cy - wy, right = wx + cx, top = wy + cy;
        const float near2 = near_ * 2.0f, width = right - left, height = top - bottom, depth = far_ - near_;
        p[0] = near2 / width; p[5] = near2 / height;
        p[8] = (left + right) / width; p[9] = (bottom + top) / height;
        p[10] = -(far_ + near_) / depth;
        p[11] = -1.0f;
        p[14] = -(far_ * 2.0f * near_) / depth;
    }
}

/* one plane of the block: unit normal, distance from `point`, sign bytes */
static void cam_plane(float *n, uint8_t *signs, const float *point){
    const float q = sqrtf(cam_dot(n, n));
    const float k = q <= 0.0f ? q : 1.0f / q;
    n[0] *= k; n[1] *= k; n[2] *= k;
    n[3] = cam_dot(point, n);
    for (unsigned i = 0; i < 3u; i++) signs[i] = !(n[i] < 0.0f);
}
static inline void cam_sub(float *o, const float *a, const float *b){ o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; }

/* A quad of the frustum (4 corners at q) grown to the guard band: its two edges from
 * corner 2, scaled by se and sg, move each corner out. */
static void cam_grow(float *o, const uint8_t *q, float se, float sg){
    float e[3], g[3], s[3], t[3];
    const float q0[3] = { cam_f(q, 0), cam_f(q, 4), cam_f(q, 8) }, q1[3] = { cam_f(q, 12), cam_f(q, 16), cam_f(q, 20) };
    const float q2[3] = { cam_f(q, 24), cam_f(q, 28), cam_f(q, 32) }, q3[3] = { cam_f(q, 36), cam_f(q, 40), cam_f(q, 44) };
    cam_sub(e, q1, q2); cam_sub(g, q3, q2);
    for (unsigned i = 0; i < 3u; i++) {
        e[i] *= se; g[i] *= sg;
        s[i] = e[i] + g[i]; t[i] = e[i] - g[i];
        o[i] = q0[i] + s[i]; o[3u + i] = q1[i] + t[i];
        o[6u + i] = q2[i] - s[i]; o[9u + i] = q3[i] - t[i];
    }
}

static void cam_clip_block(float *p, uint8_t *signs, const uint8_t *c, const uint8_t *raster){
    const float half_h = (float)((int32_t)cam_w(raster, R_HEIGHT) >> 1), half_w = (float)((int32_t)cam_w(raster, R_WIDTH) >> 1);
    const float band = cam_bits(0x44FFFDFFu);   /* 2047.9374: the PSP's guard band */
    const float sy = ((band - half_h) / half_h - 1.0f) * 0.5f, sx = ((band - half_w) / half_w - 1.0f) * 0.5f;
    cam_grow(p, c + C_NEAR_QUAD, sy, sx);
    cam_grow(p + 12, c + C_FAR_QUAD, sy, sx);
    memcpy(p + 24, c + C_PLANES, 40);
    const float *n1 = p + 3, *n3 = p + 9, *f0 = p + 12, *f1 = p + 15, *f2 = p + 18, *f3 = p + 21;
    float a[3], b[3];
    cam_sub(a, n1, f1);
    cam_sub(b, f2, f1);
    cam_cross(p + 34, a, b); cam_plane(p + 34, signs, n1);
    cam_sub(b, f0, f1);
    cam_cross(p + 39, b, a); cam_plane(p + 39, signs + 20, n1);
    cam_sub(a, n3, f3);
    cam_sub(b, f0, f3);
    cam_cross(p + 44, a, b); cam_plane(p + 44, signs + 40, n3);
    cam_sub(b, f2, f3);
    cam_cross(p + 49, b, a); cam_plane(p + 49, signs + 60, n3);
}

static void cam_view_inputs(float *eye, float *at, float *up, float *origin, const uint8_t *c, const float *m){
    const float vx = cam_f(c, C_VIEW_OFF), vy = cam_f(c, C_VIEW_OFF + 4u);
    for (unsigned i = 0; i < 3u; i++) {
        origin[i] = floorf(m[12u + i]);
        eye[i] = (m[12u + i] + (-(m[i] * vx) + m[4u + i] * vy)) - origin[i];
        at[i] = eye[i] + m[8u + i];
        up[i] = m[4u + i];
    }
}

static inline void cam_guest_w32(uint32_t a, uint32_t v){ uint32_t *p = psp_mem_ptr(a, 4); *p = v; psp_mem_mark_write(a, 4); }

static inline void cam_set_state(uint32_t state, uint32_t value){
#if SHO_FIX_RENDERSTATE_SET
    if (cam_rs_set(state, value) >= 0) return;
#endif
    psp_cpu.r[4] = state; psp_cpu.r[5] = value; native_reference_0897FA28();
}

static void cam_report(void){
    if (++cam_begins & 4095u) return;
    fprintf(stderr, "PERF CAMERA begins=%llu fallbacks=%llu rs_calls=%llu rs_changes=%llu\n", (unsigned long long)cam_begins,
            (unsigned long long)cam_fallbacks, (unsigned long long)cam_rs_calls, (unsigned long long)cam_rs_changes);
}

void psp_func_08980444(void){
    const uint32_t cam = psp_cpu.r[5];
    const uint8_t *c = psp_mem_read_ptr(cam, C_SIZE);
    const uint8_t *d = psp_mem_read_ptr(G_DEVICE, D_SIZE);
    const uint8_t *raster = c ? psp_mem_read_ptr(cam_w(c, C_RASTER), R_SIZE) : NULL;
    /* Everything a later step needs is checked here: past this point there is
     * no way back to the reference. */
    int ok = c && d && raster && psp_mem_read_ptr(cam_w(c, C_FRAME) + FRAME_LTM, 64) && psp_mem_read_ptr(cam + cam_w(d, D_PLUGIN), P_SIZE) &&
             psp_mem_read_ptr(G_PROJ, 64) && psp_mem_read_ptr(G_PROJ_COPY, 64) && psp_mem_read_ptr(G_PROJ_SET, 4) && psp_mem_read_ptr(G_ORIGIN, 12) &&
             psp_mem_read_ptr(G_CAMERA2, 4) && psp_mem_read_ptr(G_ENABLE_ID, 8);
    for (unsigned i = 0; ok && i < 3u; i++) ok = psp_mem_read_ptr(cam_w(d, D_TOPS + i * 4u) & ~15u, 64) != NULL;
    if (!ok) { cam_fallbacks++; native_reference_08980444(); return; }
    sho_prof_fn = 0x08980444u;
    const uint32_t frame = cam_w(c, C_FRAME), plugin = cam + cam_w(d, D_PLUGIN);

    psp_cpu.r[4] = frame; psp_func_08976CA0();
    cam_guest_w32(G_DEVICE + D_CAMERA, cam);
    cam_guest_w32(G_CAMERA2, cam);

    /* the GU: the raster's rectangle in the middle of the 4096 square */
    int16_t x, y; memcpy(&x, raster + R_X, 2); memcpy(&y, raster + R_Y, 2);
    const int32_t w = (int32_t)cam_w(raster, R_WIDTH), h = (int32_t)cam_w(raster, R_HEIGHT);
    psp_cpu.r[4] = (uint32_t)(((0x1000 - (x + w)) >> 1) - (x >> 1));
    psp_cpu.r[5] = (uint32_t)(((0x1000 - (y + h)) >> 1) - (y >> 1));
    psp_func_08981F8C();
    psp_cpu.r[4] = 0x800u; psp_cpu.r[5] = 0x800u; psp_cpu.r[6] = (uint32_t)w; psp_cpu.r[7] = (uint32_t)h;
    psp_func_08981E08();
    psp_cpu.r[4] = (uint32_t)(int32_t)x; psp_cpu.r[5] = (uint32_t)(int32_t)y; psp_cpu.r[6] = (uint32_t)w; psp_cpu.r[7] = (uint32_t)h;
    psp_func_08981E9C();
    sho_prof_fn = 0x08980444u;
    const uint32_t *enable = psp_mem_read_ptr(G_ENABLE_ID, 8);
    if (!enable[1]) {
        psp_cpu.r[4] = enable[0]; psp_func_0898255C();
        sho_prof_fn = 0x08980444u;
        cam_guest_w32(G_ENABLE_ON, 1u);
    }

    /* projection, view and world stacks; the mode ends on world */
    float proj[16], view[16], top[16], eye[3], at[3], up[3], origin[3];
    static const float identity[16] = { 1.0f, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, 1.0f };
    cam_projection(proj, c);
    cam_view_inputs(eye, at, up, origin, c, psp_mem_read_ptr(frame + FRAME_LTM, 64));
    uint8_t *dev = psp_mem_ptr(G_DEVICE, D_SIZE);
    const uint32_t t0 = cam_w(dev, D_TOPS) & ~15u, t1 = cam_w(dev, D_TOPS + 4u) & ~15u, t2 = cam_w(dev, D_TOPS + 8u) & ~15u;
    memcpy(psp_mem_ptr(G_PROJ, 64), proj, 64); psp_mem_mark_write(G_PROJ, 64);
    memcpy(psp_mem_ptr(G_PROJ_COPY, 64), proj, 64); psp_mem_mark_write(G_PROJ_COPY, 64);
    cam_guest_w32(G_PROJ_SET, 1u);
    cam_settle(top, proj);
    memcpy(psp_mem_ptr(t0, 64), top, 64); psp_mem_mark_write(t0, 64);
    memcpy(psp_mem_ptr(G_ORIGIN, 12), origin, 12); psp_mem_mark_write(G_ORIGIN, 12);
#if SHO_FIX_CAMERA_LOOKAT
    cam_look_at(view, eye, at, up);
    cam_settle(top, view);
    memcpy(psp_mem_ptr(t1, 64), top, 64); psp_mem_mark_write(t1, 64);
    cam_store(dev, D_DIRTY, cam_w(dev, D_DIRTY) | 7u);
#else
    /* the reference works on the current stack and takes guest vectors */
    memcpy(psp_mem_ptr(t1, 64), identity, 64); psp_mem_mark_write(t1, 64);
    cam_store(dev, D_MODE, 1u);
    cam_store(dev, D_DIRTY, cam_w(dev, D_DIRTY) | 3u);
    psp_mem_mark_write(G_DEVICE, D_SIZE);
    psp_cpu.r[29] -= 48u;
    const uint32_t sp = psp_cpu.r[29];
    memcpy(psp_mem_ptr(sp, 12), eye, 12); memcpy(psp_mem_ptr(sp + 16u, 12), at, 12); memcpy(psp_mem_ptr(sp + 32u, 12), up, 12);
    psp_mem_mark_write(sp, 48);
    psp_cpu.r[4] = sp; psp_cpu.r[5] = sp + 16u; psp_cpu.r[6] = sp + 32u;
    native_reference_0898ABE0();
    psp_cpu.r[29] += 48u;
    sho_prof_fn = 0x08980444u;
    dev = psp_mem_ptr(G_DEVICE, D_SIZE);
    cam_store(dev, D_DIRTY, cam_w(dev, D_DIRTY) | 4u);
    (void)view;
#endif
    memcpy(psp_mem_ptr(t2, 64), identity, 64); psp_mem_mark_write(t2, 64);
    cam_store(dev, D_MODE, 2u);
    psp_mem_mark_write(G_DEVICE, D_SIZE);
    psp_func_0898A534();
    sho_prof_fn = 0x08980444u;

    c = psp_mem_read_ptr(cam, C_SIZE);
    if (!cam_w(c, C_NO_RS)) { cam_set_state(6u, 0u); cam_set_state(8u, 0u); }

    /* the plugin block */
    float p[P_FLOATS];
    uint8_t signs[63], *block = psp_mem_ptr(plugin, P_SIZE);
    cam_clip_block(p, signs, c, raster);
    memcpy(block, p, 38u * 4u);   /* up to the first sign bytes */
    memcpy(block + 152, signs, 3);
    memcpy(block + 156, p + 39, 16); memcpy(block + 172, signs + 20, 3);
    memcpy(block + 176, p + 44, 16); memcpy(block + 192, signs + 40, 3);
    memcpy(block + 196, p + 49, 16); memcpy(block + 212, signs + 60, 3);
    psp_mem_mark_write(plugin, P_SIZE);
    cam_report();
    psp_cpu.r[2] = 1u;
}
#elif !SHO_VRW
void psp_func_08980444(void){ native_reference_08980444(); }
#endif
