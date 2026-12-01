/* Fable A1: native perspective frustum of a RenderWare camera (08974798).
 *
 * 08974798 (camera) is called from the camera's clip-plane update 08973FAC
 * for perspective projection (08975884 / 089752E4 are the other branches).
 * It reads the camera frame's world matrix (frame = camera+4, LTM at
 * frame+0x50: right 0x50, up 0x60, at 0x70, pos 0x80) and the camera's
 * view window (0x68,0x6C), view offset (0x78,0x7C), near (0x80) and far
 * (0x84) planes, and writes
 *   0x124 frustum corners[8] in world space (4 near, then 4 far)
 *   0x094 six planes of 20 bytes: normal, distance, three "closest corner"
 *         flags (component >= 0; NaN counts as >= 0, like the MIPS c.lt.s)
 *         plane 0 far (n = at), 1 near (n = -at), 2..5 the side planes as
 *         normalised cross products of corner edges.
 * The frustum bounding box (0x10C) is not touched here. The function returns
 * nothing the callers read (both callers branch away right after the jal).
 *
 * Host floats, one host pointer per object, no guest stack frame and no
 * guest register results. A camera or matrix that is not mapped or not
 * word aligned runs the generated body instead.
 * prepare_camera_frustum.py pastes this file into the batch before the
 * wrapper of 08974798; SHO_CAMERA_FRUSTUM_NATIVE=0 compiles only the
 * fallback (same-build A/B). */
#include <stdint.h>
#include <math.h>
#include <psprecomp/mem.h>
#ifndef SHO_CAMERA_FRUSTUM_NATIVE
#define SHO_CAMERA_FRUSTUM_NATIVE 1
#endif

typedef struct { float x, y, z; } cfr_v3;
typedef struct { cfr_v3 normal; float distance; uint8_t closest[3]; uint8_t pad; } cfr_plane;   /* RwFrustumPlane, 20 bytes */
typedef struct { cfr_v3 right; float p0; cfr_v3 up; float p1; cfr_v3 at; float p2; cfr_v3 pos; } cfr_matrix;
enum { CFR_PLANES = 0x94, CFR_CORNERS = 0x124, CFR_END = 0x184, CFR_LTM = 0x50 };

static inline cfr_v3 cfr_sub(cfr_v3 a, cfr_v3 b) { cfr_v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static inline cfr_v3 cfr_add(cfr_v3 a, cfr_v3 b) { cfr_v3 r = { a.x + b.x, a.y + b.y, a.z + b.z }; return r; }
static inline cfr_v3 cfr_scale(cfr_v3 a, float s) { cfr_v3 r = { a.x * s, a.y * s, a.z * s }; return r; }
static inline float cfr_dot(cfr_v3 a, cfr_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline cfr_v3 cfr_cross(cfr_v3 a, cfr_v3 b) {
 cfr_v3 r = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; return r;
}
/* RwV3dNormalize as the original inlines it: a zero length leaves zero. */
static inline cfr_v3 cfr_normalize(cfr_v3 v) {
 float s = sqrtf(cfr_dot(v, v));
 if (!(s <= 0.0f)) s = 1.0f / s;
 return cfr_scale(v, s);
}
static inline void cfr_set_plane(cfr_plane *p, cfr_v3 n, float d) {
 p->normal = n; p->distance = d;
 p->closest[0] = !(n.x < 0.0f); p->closest[1] = !(n.y < 0.0f); p->closest[2] = !(n.z < 0.0f);
}

/* camera: host view of camera bytes [0, CFR_END); m: the frame's world matrix. */
static void cfr_build(uint8_t *camera, const cfr_matrix *m) {
 const float wx = *(const float *)(camera + 0x68), wy = *(const float *)(camera + 0x6C);
 const float ox = *(const float *)(camera + 0x78), oy = *(const float *)(camera + 0x7C);
 const float near_clip = *(const float *)(camera + 0x80), far_clip = *(const float *)(camera + 0x84);
 const cfr_v3 right = m->right, up = m->up, at = m->at, pos = m->pos;
 /* Eye offset in world space and the view window's half axes. */
 const cfr_v3 offset = cfr_add(cfr_scale(right, -ox), cfr_scale(up, oy));
 const cfr_v3 r = cfr_scale(right, wx), u = cfr_scale(up, wy);
 cfr_v3 window[4];
 window[0] = cfr_add(cfr_add(at, r), u);
 window[1] = cfr_sub(window[0], cfr_scale(r, 2.0f));
 window[2] = cfr_sub(window[1], cfr_scale(u, 2.0f));
 window[3] = cfr_add(window[2], cfr_scale(r, 2.0f));
 cfr_v3 *corner = (cfr_v3 *)(camera + CFR_CORNERS);
 const cfr_v3 eye = cfr_add(offset, pos);
 for (int i = 0; i < 4; i++) {
  const cfr_v3 d = cfr_sub(window[i], offset);
  corner[i] = cfr_add(eye, cfr_scale(d, near_clip));
  corner[i + 4] = cfr_add(eye, cfr_scale(d, far_clip));
 }
 cfr_plane *plane = (cfr_plane *)(camera + CFR_PLANES);
 const cfr_v3 back = { -at.x, -at.y, -at.z };
 cfr_set_plane(&plane[0], at, cfr_dot(corner[4], at));
 cfr_set_plane(&plane[1], back, cfr_dot(corner[0], back));
 const cfr_v3 a = cfr_sub(corner[1], corner[5]);
 cfr_v3 n = cfr_normalize(cfr_cross(a, cfr_sub(corner[6], corner[5])));
 cfr_set_plane(&plane[2], n, cfr_dot(corner[1], n));
 n = cfr_normalize(cfr_cross(cfr_sub(corner[4], corner[5]), a));
 cfr_set_plane(&plane[3], n, cfr_dot(corner[1], n));
 const cfr_v3 b = cfr_sub(corner[3], corner[7]);
 n = cfr_normalize(cfr_cross(b, cfr_sub(corner[4], corner[7])));
 cfr_set_plane(&plane[4], n, cfr_dot(corner[3], n));
 n = cfr_normalize(cfr_cross(cfr_sub(corner[6], corner[7]), b));
 cfr_set_plane(&plane[5], n, cfr_dot(corner[3], n));
}

uint64_t sho_camera_frustum_stats[2];   /* native, fallback */
/* 1 when the frustum was built natively; 0: run the generated body. */
int sho_camera_frustum_call(uint32_t camera_address) {
#if SHO_CAMERA_FRUSTUM_NATIVE
 camera_address &= PSP_ADDR_MASK;
 if (!(camera_address & 3u)) {
  uint8_t *camera = (uint8_t *)psp_mem_ptr(camera_address, CFR_END);
  if (camera) {
   const uint32_t frame = *(const uint32_t *)(camera + 4);
   const cfr_matrix *m = (frame & 3u) ? 0 : (const cfr_matrix *)psp_mem_read_ptr((frame & PSP_ADDR_MASK) + CFR_LTM, (uint32_t)sizeof(cfr_matrix));
   if (m) {
    cfr_build(camera, m);
    psp_mem_mark_write(camera_address + CFR_PLANES, CFR_END - CFR_PLANES);
    sho_camera_frustum_stats[0]++;
    return 1;
   }
  }
 }
#else
 (void)camera_address;
#endif
 sho_camera_frustum_stats[1]++;
 return 0;
}
