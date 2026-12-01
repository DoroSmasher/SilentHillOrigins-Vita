/* Group b (fable/native-hot): the RenderWare camera update and the render state
 * read as Vita C. build.py renames the generated wrappers of the addresses below
 * to native_reference_<addr>, the fallback of each and the whole function when its
 * macro is 0.
 *
 * What runs here (REA):
 *   08973FAC / 08974020  camera+0x10, the update of a camera's clip data. Both stay
 *                        generated: a dozen instructions that only call the rest.
 *   08975144  view matrix of a perspective camera (camera+0x14 == 1)
 *   08975884  the same for a parallel camera: no 0.5 in the two shifts
 *   089752E4  frustum of a parallel camera: corners and six planes. The perspective
 *             one is 08974798 (camera_frustum_native.inc).
 *   08972E88  RwBBoxCalculate(box, points, n): five callers, the frustum box among them
 *   0897FF78  the device's render state read, the twin of 0897FA28 (camera_native.c)
 *
 * All the results stay in guest memory, where the generated code reads them: the
 * view matrix, the planes and the corners go on to 08980444 and the culling code.
 * No guest register is working memory here. Registers are read and written only at
 * the entry and the return of each function, and at the one call to 08991BDC.
 *
 * Left behind on purpose: the caller-saved registers and f0..f19 the originals leave
 * (08973FAC and 08974020 reload everything after each call, and neither they nor the
 * other callers of 08972E88 read more than v0).
 *
 * Floats: the same operations in the same order, so the guest memory comes out the
 * same bits as the generated code on normal values (tests/hot_b_native_test.py).
 * A NaN normal counts as >= 0 and a NaN length is inverted, as c.lt.s and c.le.s do.
 * 0 in a macro below: the generated function. */
#ifndef SHO_FIX_BBOX_CALC
#define SHO_FIX_BBOX_CALC               1   /* 08972E88 */
#endif
#ifndef SHO_FIX_RENDERSTATE_GET
#if SHO_VRW
#define SHO_FIX_RENDERSTATE_GET         0   /* N2 step 3: 0897FF78 is the Vita RW driver's vrw_state_get (vrw_draw.c) */
#else
#define SHO_FIX_RENDERSTATE_GET         1   /* 0897FF78 */
#endif
#endif
#ifndef SHO_FIX_CAMERA_VIEW_MATRIX
#define SHO_FIX_CAMERA_VIEW_MATRIX      1   /* 08975144, 08975884 */
#endif
#ifndef SHO_FIX_CAMERA_PARALLEL_FRUSTUM
#define SHO_FIX_CAMERA_PARALLEL_FRUSTUM 1   /* 089752E4 */
#endif

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

void native_reference_08972E88(void), native_reference_0897FF78(void), native_reference_08975144(void),
     native_reference_08975884(void), native_reference_089752E4(void);
void psp_func_08991BDC(void);
extern volatile uint32_t sho_prof_fn;

typedef struct { float x, y, z; } hb_v3;
typedef struct { hb_v3 sup, inf; } hb_bbox;                                   /* RwBBox */
/* RwMatrix without its last pad word: a frame's world matrix is only read this far */
typedef struct { hb_v3 right; uint32_t flags; hb_v3 up; uint32_t pad1; hb_v3 at; uint32_t pad2; hb_v3 pos; } hb_matrix;
typedef struct { hb_v3 normal; float distance; uint8_t closest[3]; uint8_t pad; } hb_plane;   /* RwFrustumPlane */

/* RwCamera */
enum {
    CAM_FRAME = 0x04, CAM_VIEW = 0x20, CAM_VIEW_END = 0x5C, CAM_VIEW_WINDOW = 0x68, CAM_RECIP_WINDOW = 0x70,
    CAM_VIEW_OFFSET = 0x78, CAM_NEAR = 0x80, CAM_FAR = 0x84, CAM_PLANES = 0x94, CAM_CORNERS = 0x124, CAM_END = 0x184,
    FRAME_LTM = 0x50
};
enum { STAT_BBOX, STAT_BBOX_FALLBACK, STAT_STATE, STAT_VIEW, STAT_VIEW_FALLBACK, STAT_FRUSTUM, STAT_FRUSTUM_FALLBACK, STATS };
uint64_t sho_hot_b_stats[STATS];

/* Once in a while: on the console a non-zero fallback count means a path to look at. */
static void hb_count(unsigned stat){
    if ((++sho_hot_b_stats[stat] & 0xFFFFu) || stat != STAT_BBOX) return;
    const uint64_t *s = sho_hot_b_stats;
    fprintf(stderr, "PERF HOT_B bbox=%llu bbox_fallback=%llu state=%llu view=%llu view_fallback=%llu frustum=%llu frustum_fallback=%llu\n",
            (unsigned long long)s[STAT_BBOX], (unsigned long long)s[STAT_BBOX_FALLBACK], (unsigned long long)s[STAT_STATE],
            (unsigned long long)s[STAT_VIEW], (unsigned long long)s[STAT_VIEW_FALLBACK], (unsigned long long)s[STAT_FRUSTUM],
            (unsigned long long)s[STAT_FRUSTUM_FALLBACK]);
}

/* ---- 08972E88 ---------------------------------------------------------- */
#if SHO_FIX_BBOX_CALC
static void hb_bbox_of(hb_bbox *box, const hb_v3 *points, int32_t count){
    hb_v3 lo = points[0], hi = points[0];
    for (int32_t i = 1; i < count; i++) {
        const hb_v3 p = points[i];
        /* c.le.s and bc1t, not REA's "p < lo": a NaN point replaces the lower corner */
        if (!(lo.x <= p.x)) lo.x = p.x;
        if (!(lo.y <= p.y)) lo.y = p.y;
        if (!(lo.z <= p.z)) lo.z = p.z;
        if (hi.x < p.x) hi.x = p.x;
        if (hi.y < p.y) hi.y = p.y;
        if (hi.z < p.z) hi.z = p.z;
    }
    box->sup = hi; box->inf = lo;
}
void psp_func_08972E88(void){
    const uint32_t box_address = psp_cpu.r[4], out = box_address & PSP_ADDR_MASK, in = psp_cpu.r[5] & PSP_ADDR_MASK;
    const int32_t count = (int32_t)psp_cpu.r[6];
    sho_prof_fn = 0x08972E88u;
    /* the original reads the box back: a box inside the points is its business */
    if (count > 0 && count < 0x100000 && !((out | in) & 3u)) {
        const uint32_t bytes = 12u * (uint32_t)count;
        hb_bbox *box = out + sizeof(hb_bbox) <= in || in + bytes <= out ? psp_mem_ptr(out, sizeof(hb_bbox)) : NULL;
        const hb_v3 *points = box ? psp_mem_read_ptr(in, bytes) : NULL;
        if (points) {
            hb_bbox_of(box, points, count);
            psp_mem_mark_write(out, sizeof(hb_bbox));
            psp_cpu.r[2] = box_address;
            hb_count(STAT_BBOX);
            return;
        }
    }
    hb_count(STAT_BBOX_FALLBACK);
    native_reference_08972E88();
}
#else
void psp_func_08972E88(void){ native_reference_08972E88(); }
#endif

/* ---- 0897FF78 ---------------------------------------------------------- */
#if SHO_FIX_RENDERSTATE_GET
#define G_RS    0x08D8B3F8u   /* word 0 dirty bits, then the values (camera_native.c) */
#define RS_SIZE 0x74u
void psp_func_0897FF78(void){
    const uint32_t state = psp_cpu.r[4];
    sho_prof_fn = 0x0897FF78u;
    if (state - 1u >= 30u || state == 18u || state == 19u) { psp_cpu.r[2] = 0; return; }   /* no slot in the block */
    const uint32_t *rs = psp_mem_read_ptr(G_RS, RS_SIZE);
    if (!rs) { native_reference_0897FF78(); return; }
    psp_write32(psp_cpu.r[5], rs[state < 20u ? state : state - 2u]);
    psp_cpu.r[2] = 1;
    sho_hot_b_stats[STAT_STATE]++;
}
#elif !SHO_VRW
void psp_func_0897FF78(void){ native_reference_0897FF78(); }
#endif

static inline hb_v3 hb_scale_add(hb_v3 a, float s, hb_v3 b, float t){
    const hb_v3 r = { a.x * s + b.x * t, a.y * s + b.y * t, a.z * s + b.z * t };
    return r;
}
static inline float hb_dot(hb_v3 a, hb_v3 b){ return (a.x * b.x + a.y * b.y) + a.z * b.z; }
static inline float hb_f(const uint8_t *camera, uint32_t offset){ return *(const float *)(camera + offset); }

/* The camera and its frame's world matrix, or 0: word aligned and mapped. `size`:
 * how much of the camera the caller reaches. */
static uint8_t *hb_camera(uint32_t address, uint32_t size, const hb_matrix **ltm){
    if (address & 3u) return NULL;
    uint8_t *camera = psp_mem_ptr(address, size);
    if (!camera) return NULL;
    const uint32_t frame = *(const uint32_t *)(camera + CAM_FRAME);
    if (frame & 3u) return NULL;
    *ltm = psp_mem_read_ptr((frame & PSP_ADDR_MASK) + FRAME_LTM, (uint32_t)sizeof(hb_matrix));
    return *ltm ? camera : NULL;
}

/* ---- 08975144, 08975884 ------------------------------------------------ */
#if SHO_FIX_CAMERA_VIEW_MATRIX
/* The view matrix is stored by columns: x, y, z of each of the three rows of the
 * camera's frame, then the translation. */
static inline void hb_view_column(float *view, unsigned column, hb_v3 axis, float w){
    view[column] = axis.x; view[4u + column] = axis.y; view[8u + column] = axis.z; view[12u + column] = w;
}
/* scale_*: half of the inverse window, negative; shift_*: where the view offset moves
 * the centre to. The 0.5 of the two rows is the projection's texture space. */
static void hb_view_matrix(uint8_t *camera, const hb_matrix *m, float scale_x, float shift_x, float scale_y, float shift_y){
    float *view = (float *)(camera + CAM_VIEW);
    const hb_v3 x = hb_scale_add(m->right, scale_x, m->at, shift_x);
    hb_view_column(view, 0, x, 0.5f - (hb_dot(m->pos, x) + shift_x));
    const hb_v3 y = hb_scale_add(m->up, scale_y, m->at, shift_y);
    hb_view_column(view, 1, y, 0.5f - (hb_dot(m->pos, y) + shift_y));
    hb_view_column(view, 2, m->at, -hb_dot(m->pos, m->at));
}
/* RwMatrixOptimize on the new matrix (tolerance 0: the engine's), through the guest
 * ABI: it is native with the physics, generated without. `after_call`: the original's
 * return address, for the generated one. */
static void hb_view_finish(uint32_t address, uint32_t caller, uint32_t after_call){
    const uint32_t ra = psp_cpu.r[31], at = address & PSP_ADDR_MASK;
    psp_mem_mark_write(at + CAM_VIEW, CAM_VIEW_END - CAM_VIEW);
    psp_cpu.r[4] = address + CAM_VIEW; psp_cpu.r[5] = 0; psp_cpu.r[31] = after_call;
    psp_func_08991BDC();
    sho_prof_fn = caller;
    psp_cpu.r[31] = ra; psp_cpu.r[2] = address;
    hb_count(STAT_VIEW);
}
void psp_func_08975144(void){
    const uint32_t address = psp_cpu.r[4];
    const hb_matrix *m = NULL;
    sho_prof_fn = 0x08975144u;
    uint8_t *camera = hb_camera(address & PSP_ADDR_MASK, CAM_VIEW_OFFSET + 8u, &m);
    if (!camera) { hb_count(STAT_VIEW_FALLBACK); native_reference_08975144(); return; }
    const float scale_x = hb_f(camera, CAM_RECIP_WINDOW) * -0.5f, scale_y = hb_f(camera, CAM_RECIP_WINDOW + 4) * -0.5f;
    hb_view_matrix(camera, m, scale_x, 0.5f - scale_x * hb_f(camera, CAM_VIEW_OFFSET), scale_y, scale_y * hb_f(camera, CAM_VIEW_OFFSET + 4) + 0.5f);
    hb_view_finish(address, 0x08975144u, 0x089752D0u);
}
void psp_func_08975884(void){
    const uint32_t address = psp_cpu.r[4];
    const hb_matrix *m = NULL;
    sho_prof_fn = 0x08975884u;
    uint8_t *camera = hb_camera(address & PSP_ADDR_MASK, CAM_VIEW_OFFSET + 8u, &m);
    if (!camera) { hb_count(STAT_VIEW_FALLBACK); native_reference_08975884(); return; }
    const float scale_x = hb_f(camera, CAM_RECIP_WINDOW) * -0.5f, scale_y = hb_f(camera, CAM_RECIP_WINDOW + 4) * -0.5f;
    hb_view_matrix(camera, m, scale_x, -(scale_x * hb_f(camera, CAM_VIEW_OFFSET)), scale_y, scale_y * hb_f(camera, CAM_VIEW_OFFSET + 4));
    hb_view_finish(address, 0x08975884u, 0x08975A0Cu);
}
#else
void psp_func_08975144(void){ native_reference_08975144(); }
void psp_func_08975884(void){ native_reference_08975884(); }
#endif

/* ---- 089752E4 ---------------------------------------------------------- */
#if SHO_FIX_CAMERA_PARALLEL_FRUSTUM
#define G_ENGINE      0x08CF8634u
#define G_EXT_MODULE  0x08D8AC0Cu   /* its offset in the engine; +12 RwV3dTransformPoints */
#define RW_TRANSFORM  0x08995E38u   /* what the game leaves there (only 089963E0 sets it, to the defaults) */

static inline hb_v3 hb_sub(hb_v3 a, hb_v3 b){ const hb_v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static inline hb_v3 hb_neg(hb_v3 a){ const hb_v3 r = { -a.x, -a.y, -a.z }; return r; }
static inline hb_v3 hb_cross(hb_v3 a, hb_v3 b){
    const hb_v3 r = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
    return r;
}
/* a zero length leaves zero */
static inline hb_v3 hb_normalize(hb_v3 v){
    float s = sqrtf(hb_dot(v, v));
    if (!(s <= 0.0f)) s = 1.0f / s;
    const hb_v3 r = { v.x * s, v.y * s, v.z * s };
    return r;
}
static inline hb_v3 hb_to_world(hb_v3 p, const hb_matrix *m){
    const hb_v3 r = { ((p.x * m->right.x + p.y * m->up.x) + p.z * m->at.x) + m->pos.x,
                      ((p.x * m->right.y + p.y * m->up.y) + p.z * m->at.y) + m->pos.y,
                      ((p.x * m->right.z + p.y * m->up.z) + p.z * m->at.z) + m->pos.z };
    return r;
}
static inline void hb_set_plane(hb_plane *p, hb_v3 normal, hb_v3 through){
    p->normal = normal; p->distance = hb_dot(through, normal);
    p->closest[0] = !(normal.x < 0.0f); p->closest[1] = !(normal.y < 0.0f); p->closest[2] = !(normal.z < 0.0f);
}
static void hb_parallel_frustum(uint8_t *camera, const hb_matrix *m){
    const float window_x = hb_f(camera, CAM_VIEW_WINDOW), window_y = hb_f(camera, CAM_VIEW_WINDOW + 4);
    const float offset_x = hb_f(camera, CAM_VIEW_OFFSET), offset_y = hb_f(camera, CAM_VIEW_OFFSET + 4);
    hb_v3 *corner = (hb_v3 *)(camera + CAM_CORNERS);
    /* in the camera's space: the view offset shears the box with the distance */
    for (int side = 0; side < 2; side++) {
        const float z = hb_f(camera, side ? CAM_FAR : CAM_NEAR), left = 1.0f - z;
        const float x = left * -offset_x, y = left * offset_y;
        const float px = x + window_x, nx = x - window_x, py = window_y + y, ny = y - window_y;
        const hb_v3 quad[4] = { { px, py, z }, { nx, py, z }, { nx, ny, z }, { px, ny, z } };
        for (int i = 0; i < 4; i++) corner[side * 4 + i] = hb_to_world(quad[i], m);
    }
    hb_plane *plane = (hb_plane *)(camera + CAM_PLANES);
    hb_set_plane(&plane[0], m->at, corner[4]);
    hb_set_plane(&plane[1], hb_neg(m->at), corner[0]);
    const hb_v3 edge = hb_sub(corner[1], corner[5]);
    const hb_v3 top = hb_normalize(hb_cross(edge, hb_sub(corner[6], corner[5])));
    const hb_v3 side = hb_normalize(hb_cross(hb_sub(corner[4], corner[5]), edge));
    hb_set_plane(&plane[2], top, corner[1]);
    hb_set_plane(&plane[3], side, corner[1]);
    hb_set_plane(&plane[4], hb_neg(top), corner[3]);
    hb_set_plane(&plane[5], hb_neg(side), corner[3]);
}
void psp_func_089752E4(void){
    const uint32_t address = psp_cpu.r[4] & PSP_ADDR_MASK;
    const hb_matrix *m = NULL;
    sho_prof_fn = 0x089752E4u;
    uint8_t *camera = hb_camera(address, CAM_END, &m);
    if (camera && psp_read32(psp_read32(G_ENGINE) + psp_read32(G_EXT_MODULE) + 12u) == RW_TRANSFORM) {
        /* a world matrix inside the corners would change as they are written */
        const uint32_t ltm = (*(const uint32_t *)(camera + CAM_FRAME) & PSP_ADDR_MASK) + FRAME_LTM;
        if (ltm + sizeof(hb_matrix) <= address + CAM_PLANES || address + CAM_END <= ltm) {
            hb_parallel_frustum(camera, m);
            psp_mem_mark_write(address + CAM_PLANES, CAM_END - CAM_PLANES);
            hb_count(STAT_FRUSTUM);
            return;
        }
    }
    hb_count(STAT_FRUSTUM_FALLBACK);
    native_reference_089752E4();
}
#else
void psp_func_089752E4(void){ native_reference_089752E4(); }
#endif
