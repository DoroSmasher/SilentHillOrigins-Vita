#ifdef PN_DEBUG
#include <stdio.h>
#define PN_DBG(T) T          /* host tests: the switches are variables */
#else
#define PN_DBG(T) static const T   /* the game: the calibrated values, constants */
#endif
/* pn: the characters' physics as plain C (pn_core.h). */
#include "pn_core.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

PN_DBG(float) pn_dbg_par = 0.1f, pn_dbg_epar = 0.02f, pn_dbg_clipdup = 0.01f, pn_dbg_nmerge = 0.995f; PN_DBG(int) pn_dbg_clip = 2, pn_dbg_red = 0;
#define PN_PAR_UNUSED 0.02f         /* a segment within this (sine) of a face or an edge counts as parallel */
#define PN_NMERGE 0.995f     /* contacts with normals closer than this share one manifold */
#define PN_PMERGE 1e-4f      /* points closer than this are one point */
#define PN_EDGE_CONE 0.9f    /* an edge contact inside a face contact's cone is an inner edge */
#define PN_CELL 2.0f         /* grid cell (metres) */

static inline float dot3(const float *a, const float *b){ return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline void sub3(float *o, const float *a, const float *b){ o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; }
static inline void add3(float *o, const float *a, const float *b){ o[0] = a[0] + b[0]; o[1] = a[1] + b[1]; o[2] = a[2] + b[2]; }
static inline void mad3(float *o, const float *a, const float *b, float s){ o[0] = a[0] + b[0] * s; o[1] = a[1] + b[1] * s; o[2] = a[2] + b[2] * s; }
static inline void cross3(float *o, const float *a, const float *b){
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
static inline float len3(const float *a){ return sqrtf(dot3(a, a)); }
static inline float clampf(float x, float lo, float hi){ return x < lo ? lo : x > hi ? hi : x; }

/* ---- the mesh --------------------------------------------------------------------------- */
void pn_mesh_free(pn_mesh *m){
    free(m->tri); free(m->cell_start); free(m->cell_list); free(m->mark);
    memset(m, 0, sizeof *m);
}
static void cell_range(const pn_mesh *m, const float *lo, const float *hi, int *x0, int *x1, int *z0, int *z1){
    *x0 = (int)floorf((lo[0] - m->x0) / m->cell); *x1 = (int)floorf((hi[0] - m->x0) / m->cell);
    *z0 = (int)floorf((lo[2] - m->z0) / m->cell); *z1 = (int)floorf((hi[2] - m->z0) / m->cell);
    if (*x0 < 0) *x0 = 0;
    if (*z0 < 0) *z0 = 0;
    if (*x1 >= m->gx) *x1 = m->gx - 1;
    if (*z1 >= m->gz) *z1 = m->gz - 1;
}
int pn_mesh_build(pn_mesh *m, const float *vert, uint32_t nvert, const uint16_t *tri3, uint32_t ntri){
    memset(m, 0, sizeof *m);
    m->tri = (pn_tri *)malloc(sizeof(pn_tri) * (ntri ? ntri : 1u));
    if (!m->tri) return 0;
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t i = 0; i < ntri; i++) {
        pn_tri *o = &m->tri[m->ntri];
        if (tri3) {
            const uint16_t *t = tri3 + 3u * i;
            if (t[0] >= nvert || t[1] >= nvert || t[2] >= nvert) continue;
            memcpy(o->a, vert + 3u * t[0], 12); memcpy(o->b, vert + 3u * t[1], 12); memcpy(o->c, vert + 3u * t[2], 12);
        } else {   /* a triangle soup: three corners per triangle */
            memcpy(o->a, vert + 9u * i, 12); memcpy(o->b, vert + 9u * i + 3u, 12); memcpy(o->c, vert + 9u * i + 6u, 12);
        }
        float e1[3], e2[3], n[3]; sub3(e1, o->b, o->a); sub3(e2, o->c, o->a); cross3(n, e1, e2);
        const float l = len3(n);
        if (!(l > 1e-9f)) continue;   /* degenerate: no normal */
        for (int k = 0; k < 3; k++) {
            o->n[k] = n[k] / l;
            o->lo[k] = fminf(o->a[k], fminf(o->b[k], o->c[k])); o->hi[k] = fmaxf(o->a[k], fmaxf(o->b[k], o->c[k]));
            lo[k] = fminf(lo[k], o->lo[k]); hi[k] = fmaxf(hi[k], o->hi[k]);
        }
        m->ntri++;
    }
    if (!m->ntri) { lo[0] = lo[2] = 0.0f; hi[0] = hi[2] = 1.0f; }
    m->cell = PN_CELL; m->x0 = lo[0]; m->z0 = lo[2];
    m->gx = (int)((hi[0] - lo[0]) / m->cell) + 1; m->gz = (int)((hi[2] - lo[2]) / m->cell) + 1;
    if (m->gx > 1024) m->gx = 1024;
    if (m->gz > 1024) m->gz = 1024;
    const uint32_t nc = (uint32_t)(m->gx * m->gz);
    m->cell_start = (uint32_t *)calloc(nc + 1u, sizeof(uint32_t));
    m->mark = (uint32_t *)calloc(m->ntri ? m->ntri : 1u, sizeof(uint32_t));
    if (!m->cell_start || !m->mark) { pn_mesh_free(m); return 0; }
    uint32_t total = 0;
    for (int pass = 0; pass < 2; pass++) {
        if (pass) {
            for (uint32_t c = 0, s = 0; c <= nc; c++) { const uint32_t k = m->cell_start[c]; m->cell_start[c] = s; s += k; }
            m->cell_list = (uint32_t *)malloc(sizeof(uint32_t) * (total ? total : 1u));
            if (!m->cell_list) { pn_mesh_free(m); return 0; }
        }
        uint32_t *fill = NULL;
        if (pass) { fill = (uint32_t *)calloc(nc, sizeof(uint32_t)); if (!fill) { pn_mesh_free(m); return 0; } }
        for (uint32_t i = 0; i < m->ntri; i++) {
            int x0, x1, z0, z1; cell_range(m, m->tri[i].lo, m->tri[i].hi, &x0, &x1, &z0, &z1);
            for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
                const uint32_t c = (uint32_t)(z * m->gx + x);
                if (!pass) { m->cell_start[c]++; total++; }
                else m->cell_list[m->cell_start[c] + fill[c]++] = i;
            }
        }
        free(fill);
    }
    return 1;
}
int pn_mesh_build_soup(pn_mesh *m, const float *xyz9, uint32_t ntri){ return pn_mesh_build(m, xyz9, 3u * ntri, NULL, ntri); }

/* ---- capsule against a triangle ---------------------------------------------------------- */
typedef struct { float pt[3], n[3], sep; int kind; } pn_raw;   /* kind 0 face, 1 edge */

static int inside(const float *p, const pn_tri *t, float eps){
    float e[3], d[3], c[3];
    sub3(e, t->b, t->a); sub3(d, p, t->a); cross3(c, e, d); if (dot3(c, t->n) < -eps) return 0;
    sub3(e, t->c, t->b); sub3(d, p, t->b); cross3(c, e, d); if (dot3(c, t->n) < -eps) return 0;
    sub3(e, t->a, t->c); sub3(d, p, t->c); cross3(c, e, d); if (dot3(c, t->n) < -eps) return 0;
    return 1;
}
/* closest points of segments p1q1 and p2q2 */
static void seg_seg(const float *p1, const float *q1, const float *p2, const float *q2, float *c1, float *c2){
    float d1[3], d2[3], r[3]; sub3(d1, q1, p1); sub3(d2, q2, p2); sub3(r, p1, p2);
    const float a = dot3(d1, d1), e = dot3(d2, d2), f = dot3(d2, r);
    float s, t;
    if (a < 1e-12f && e < 1e-12f) { s = t = 0.0f; }
    else if (a < 1e-12f) { s = 0.0f; t = clampf(f / e, 0.0f, 1.0f); }
    else {
        const float c = dot3(d1, r);
        if (e < 1e-12f) { t = 0.0f; s = clampf(-c / a, 0.0f, 1.0f); }
        else {
            const float b = dot3(d1, d2), den = a * e - b * b;
            s = den > 1e-12f ? clampf((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = clampf(-c / a, 0.0f, 1.0f); }
            else if (t > 1.0f) { t = 1.0f; s = clampf((b - c) / a, 0.0f, 1.0f); }
        }
    }
    mad3(c1, p1, d1, s); mad3(c2, p2, d2, t);
}
static int capsule_tri(const float *P0, const float *P1, float r, const pn_tri *t, pn_raw *out){
    float ax[3]; sub3(ax, P1, P0);
    const float L = len3(ax), d0 = dot3(P0, t->n) - dot3(t->a, t->n), d1 = dot3(P1, t->n) - dot3(t->a, t->n);
    float negn[3] = { -t->n[0], -t->n[1], -t->n[2] };
    if (pn_dbg_clip && (pn_dbg_clip == 1 || fabsf(dot3(ax, t->n)) < pn_dbg_par * L) && d0 > -r && d1 > -r && d0 * d1 >= 0.0f) {   /* the game's way: the segment over the face, clipped where the gap passes the threshold */
        float t0 = 0.0f, t1 = 1.0f;
        const float *E[3][2] = { { t->a, t->b }, { t->b, t->c }, { t->c, t->a } };
        for (int k = 0; k < 3 && t1 >= 0.0f; k++) {
            float ed[3], inn[3], q0[3], q1[3]; sub3(ed, E[k][1], E[k][0]); cross3(inn, t->n, ed);
            sub3(q0, P0, E[k][0]); sub3(q1, P1, E[k][0]);
            const float f0 = dot3(q0, inn), f1 = dot3(q1, inn);
            if (f0 < 0.0f && f1 < 0.0f) { t1 = -1.0f; break; }
            if (f0 < 0.0f) t0 = fmaxf(t0, f0 / (f0 - f1));
            else if (f1 < 0.0f) t1 = fminf(t1, f0 / (f0 - f1));
        }
        if (t1 - t0 > 1e-6f) {
            /* the separation along the piece: s(t) = d0 + (d1 - d0) t - r; keep s <= PN_SPEC */
            const float sa = d0 + (d1 - d0) * t0 - r, sb = d0 + (d1 - d0) * t1 - r;
            if (sa <= PN_SPEC || sb <= PN_SPEC) {
                float u0 = t0, u1 = t1;
                if (sa > PN_SPEC) u0 = t0 + (t1 - t0) * (sa - PN_SPEC) / (sa - sb);
                if (sb > PN_SPEC) u1 = t0 + (t1 - t0) * (PN_SPEC - sa) / (sb - sa);
                const float ts[2] = { u0, u1 }; int no = 0;
                for (int k = 0; k < 2; k++) {
                    if (k == 1 && (u1 - u0) * L < pn_dbg_clipdup) break;
                    float P[3]; mad3(P, P0, ax, ts[k]);
                    const float d = dot3(P, t->n) - dot3(t->a, t->n);
                    mad3(out[no].pt, P, t->n, -r); memcpy(out[no].n, negn, 12); out[no].sep = fminf(d - r, PN_SPEC); out[no].kind = 0; no++;
                }
                return no;
            }
        }
    }
    if (fabsf(dot3(ax, t->n)) < pn_dbg_par * L && d0 > -r && d1 > -r && d0 * d1 >= 0.0f) {   /* parallel to the face: both clipped ends */
        float t0 = 0.0f, t1 = 1.0f;
        const float *E[3][2] = { { t->a, t->b }, { t->b, t->c }, { t->c, t->a } };
        for (int k = 0; k < 3 && t1 >= 0.0f; k++) {
            float ed[3], inn[3], q0[3], q1[3]; sub3(ed, E[k][1], E[k][0]); cross3(inn, t->n, ed);
            sub3(q0, P0, E[k][0]); sub3(q1, P1, E[k][0]);
            const float f0 = dot3(q0, inn), f1 = dot3(q1, inn);
            if (f0 < 0.0f && f1 < 0.0f) { t1 = -1.0f; break; }
            if (f0 < 0.0f) t0 = fmaxf(t0, f0 / (f0 - f1));
            else if (f1 < 0.0f) t1 = fminf(t1, f0 / (f0 - f1));
        }
        if (t1 - t0 > 1e-6f) {
            const float ts[2] = { t0, t1 };
            for (int k = 0; k < 2; k++) {
                float P[3]; mad3(P, P0, ax, ts[k]);
                const float d = dot3(P, t->n) - dot3(t->a, t->n);
                mad3(out[k].pt, P, t->n, -r); memcpy(out[k].n, negn, 12); out[k].sep = d - r; out[k].kind = 0;
            }
            return 2;
        }
    }
    /* the closest feature: an end over the face, the segment through the face, or an edge */
    float best = 1e30f, bp[3] = { 0 }, bq[3] = { 0 }; int bedge = -1;
    const float *Pe[2] = { P0, P1 }; const float de[2] = { d0, d1 };
    for (int k = 0; k < 2; k++) {
        float q[3]; mad3(q, Pe[k], t->n, -de[k]);
        if (inside(q, t, 1e-6f) && fabsf(de[k]) < best) { best = fabsf(de[k]); memcpy(bp, Pe[k], 12); memcpy(bq, q, 12); bedge = -1; }
    }
    if (d0 * d1 < 0.0f) {
        float X[3]; mad3(X, P0, ax, d0 / (d0 - d1));
        if (inside(X, t, 1e-6f) && 0.0f < best) { best = 0.0f; memcpy(bp, X, 12); memcpy(bq, X, 12); bedge = -1; }
    }
    const float *E[3][2] = { { t->a, t->b }, { t->b, t->c }, { t->c, t->a } };
    for (int k = 0; k < 3; k++) {
        float p[3], q[3], d[3]; seg_seg(P0, P1, E[k][0], E[k][1], p, q); sub3(d, p, q);
        const float l = len3(d);
        if (l < best) { best = l; memcpy(bp, p, 12); memcpy(bq, q, 12); bedge = k; }
    }
    float pq[3], cr[3]; sub3(pq, bq, bp); cross3(cr, pq, t->n);
    const int face = best < 1e-6f || (inside(bq, t, 1e-5f) && len3(cr) < 1e-4f * fmaxf(best, 1e-3f));
    if (face) {
        const float sd = dot3(bp, t->n) - dot3(t->a, t->n);
        mad3(out[0].pt, bp, t->n, -r); memcpy(out[0].n, negn, 12); out[0].sep = sd - r; out[0].kind = 0;
        return 1;
    }
    float n[3] = { pq[0] / best, pq[1] / best, pq[2] / best };
    if (bedge >= 0 && L > 1e-9f) {   /* the segment parallel to the edge: both ends of the overlap */
        float ed[3]; sub3(ed, E[bedge][1], E[bedge][0]);
        const float el = len3(ed); float eu[3] = { ed[0] / el, ed[1] / el, ed[2] / el }, au[3] = { ax[0] / L, ax[1] / L, ax[2] / L }, c[3];
        cross3(c, au, eu);
        if (len3(c) < pn_dbg_epar) {
            float q0[3], q1[3]; sub3(q0, P0, E[bedge][0]); sub3(q1, P1, E[bedge][0]);
            float s0 = dot3(q0, eu), s1 = dot3(q1, eu);
            if (s0 > s1) { const float x = s0; s0 = s1; s1 = x; }
            s0 = fmaxf(s0, 0.0f); s1 = fminf(s1, el);
            if (s1 - s0 > 1e-6f) {
                const float sv[2] = { s0, s1 };
                for (int k = 0; k < 2; k++) {
                    float Q[3], QP[3], Pp[3], dv[3]; mad3(Q, E[bedge][0], eu, sv[k]); sub3(QP, Q, P0);
                    mad3(Pp, P0, ax, dot3(QP, ax) / (L * L)); sub3(dv, Q, Pp);
                    mad3(out[k].pt, Pp, n, r); memcpy(out[k].n, n, 12); out[k].sep = len3(dv) - r; out[k].kind = 1;
                }
                return 2;
            }
        }
    }
    mad3(out[0].pt, bp, n, r); memcpy(out[0].n, n, 12); out[0].sep = best - r; out[0].kind = 1;
    return 1;
}

/* ---- capsule against the mesh: raw contacts, inner edges dropped, merged into manifolds --- */
#define PN_RAW_MAX 256
PN_DBG(float) pn_dbg_margin = 0.0f; PN_DBG(int) pn_dbg_navg = 1, pn_dbg_ptman = 0;
/* experiment: old points (pt, depth, n) carried over from the last step, merged after the fresh ones */
#ifdef PN_DEBUG
const float (*pn_dbg_old)[7] = 0;
#else
static const float (*const pn_dbg_old)[7] = 0;
#endif
PN_DBG(int) pn_dbg_nold = 0; PN_DBG(float) pn_dbg_olddup = 0.01f;
int pn_contacts_mesh(pn_mesh *m, const float p0[3], const float p1[3], float r, pn_manifold *out, int max){
    if (!m->ntri || max <= 0) return 0;
    float lo[3], hi[3];
    for (int k = 0; k < 3; k++) { lo[k] = fminf(p0[k], p1[k]) - r - PN_SPEC; hi[k] = fmaxf(p0[k], p1[k]) + r + PN_SPEC; }
    int x0, x1, z0, z1; cell_range(m, lo, hi, &x0, &x1, &z0, &z1);
    if (++m->mark_gen == 0u) { memset(m->mark, 0, sizeof(uint32_t) * m->ntri); m->mark_gen = 1u; }
    static pn_raw raw[PN_RAW_MAX]; int nr = 0;   /* static: one physics thread, the Vita thread stack stays small */
    for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
        const uint32_t c = (uint32_t)(z * m->gx + x);
        for (uint32_t k = m->cell_start[c]; k < m->cell_start[c + 1u]; k++) {
            const uint32_t i = m->cell_list[k];
            if (m->mark[i] == m->mark_gen) continue;
            m->mark[i] = m->mark_gen;
            const pn_tri *t = &m->tri[i];
            if (t->hi[0] < lo[0] || t->lo[0] > hi[0] || t->hi[1] < lo[1] || t->lo[1] > hi[1] || t->hi[2] < lo[2] || t->lo[2] > hi[2]) continue;
            const float s0 = dot3(p0, t->n) - dot3(t->a, t->n), s1 = dot3(p1, t->n) - dot3(t->a, t->n);
            if (s0 < 0.0f && s1 < 0.0f) continue;   /* one-sided: behind the face */
            pn_raw tmp[2]; const int n = capsule_tri(p0, p1, r, t, tmp);
            for (int j = 0; j < n && nr < PN_RAW_MAX; j++)
                if (tmp[j].sep <= PN_SPEC + pn_dbg_margin) {
                    raw[nr] = tmp[j];
                    mad3(raw[nr].pt, tmp[j].pt, tmp[j].n, (tmp[j].sep - PN_SKIN) * 0.5f);   /* the game's point: midway to the skin */
                    nr++;
                }
        }
    }
    /* inner edges: an edge contact inside a face contact's cone */
    int keep[PN_RAW_MAX];
    for (int i = 0; i < nr; i++) {
        keep[i] = 1;
        if (raw[i].kind != 1) continue;
        for (int j = 0; j < nr; j++) if (raw[j].kind == 0 && dot3(raw[i].n, raw[j].n) > PN_EDGE_CONE) { keep[i] = 0; break; }
    }
    /* by separation, shallowest first, into manifolds */
    int order[PN_RAW_MAX], no = 0;
    for (int i = 0; i < nr; i++) if (keep[i]) order[no++] = i;
    for (int i = 1; i < no; i++) { const int x = order[i]; int j = i - 1; while (j >= 0 && raw[order[j]].sep > raw[x].sep) { order[j + 1] = order[j]; j--; } order[j + 1] = x; }
    int nm = 0;
    static float all[16][PN_RAW_MAX > 64 ? 64 : PN_RAW_MAX][4]; int nall[16]; float nsum[16][3]; static float allP[16][64][3];   /* every point of a manifold before the reduction */
    for (int oi = 0; oi < no; oi++) {
        const pn_raw *c = &raw[order[oi]];
        const float depth = fminf(c->sep, PN_SPEC) - PN_SKIN;
        int mi = -1;
        for (int j = 0; j < nm && j < 16; j++) if (dot3(out[j].n, c->n) > pn_dbg_nmerge) { mi = j; break; }
        if (mi < 0) {
            if (nm >= max || nm >= 16) continue;
            mi = nm++; memcpy(out[mi].n, c->n, 12); memcpy(nsum[mi], c->n, 12); out[mi].np = 0; out[mi].a = -1; out[mi].b = -1; nall[mi] = 0;
        }
        if (pn_dbg_navg && nall[mi] > 0) { float sm[3]; add3(sm, nsum[mi], c->n); memcpy(nsum[mi], sm, 12); const float l = len3(sm); for (int k = 0; k < 3; k++) out[mi].n[k] = sm[k] / l; }
        int dup = 0;
        for (int k = 0; k < nall[mi]; k++) { float d[3]; sub3(d, all[mi][k], c->pt); if (len3(d) <= PN_PMERGE) { dup = 1; break; } }
        if (!dup && nall[mi] < 64) { memcpy(all[mi][nall[mi]], c->pt, 12); all[mi][nall[mi]][3] = depth; for (int k = 0; k < 3; k++) allP[mi][nall[mi]][k] = c->pt[k] - c->n[k] * (r + (c->sep - PN_SKIN) * 0.5f); nall[mi]++; }
    }
    for (int oi = 0; oi < pn_dbg_nold; oi++) {
        const float *o = pn_dbg_old[oi];
        int mi = -1;
        for (int j = 0; j < nm && j < 16; j++) if (dot3(out[j].n, o + 4) > PN_NMERGE) { mi = j; break; }
        if (mi < 0) continue;
        int dup = 0;
        for (int k = 0; k < nall[mi]; k++) { float d[3]; sub3(d, all[mi][k], o); if (len3(d) <= pn_dbg_olddup) { dup = 1; break; } }
        if (!dup && nall[mi] < 64) { memcpy(all[mi][nall[mi]], o, 16); memcpy(allP[mi][nall[mi]], o, 12); nall[mi]++; }
    }
    if (pn_dbg_ptman) for (int j = 0; j < nm; j++) for (int k = 0; k < nall[j]; k++)   /* the point on the capsule along the manifold's normal */
        for (int a = 0; a < 3; a++) all[j][k][a] = allP[j][k][a] + out[j].n[a] * (r + all[j][k][3] * 0.5f);
    if (pn_dbg_red) for (int j = 0; j < nm; j++) if (nall[j] > PN_MAN_POINTS) {   /* the game's pick: deepest, then the extremes along d and n x d */
        int dp = 0; float cen[3] = { 0, 0, 0 };
        for (int k = 0; k < nall[j]; k++) { if (all[j][k][3] < all[j][dp][3]) dp = k; for (int a = 0; a < 3; a++) cen[a] += all[j][k][a] / (float)nall[j]; }
        float d[3]; sub3(d, cen, all[j][dp]); if (len3(d) < 1e-9f) { d[0] = 1; d[1] = 0; d[2] = 0; }
        float e[3]; cross3(e, out[j].n, d);
        int pick[5], np = 0; pick[np++] = dp;
        const float *dirs[2] = { d, e };
        for (int q = 0; q < 4; q++) {
            const float *dv = dirs[q & 1]; const float sg = q < 2 ? 1.0f : -1.0f;
            int bi = -1; float bv = -1e30f;
            for (int k = 0; k < nall[j]; k++) { const float v = sg * dot3(dv, all[j][k]); if (v > bv) { bv = v; bi = k; } }
            int rep = 0; for (int z = 0; z < np; z++) { float dd[3]; sub3(dd, all[j][pick[z]], all[j][bi]); if (pick[z] == bi || fabsf(dd[0]) + fabsf(dd[1]) + fabsf(dd[2]) < 0.001f) rep = 1; }
            if (!rep && np < PN_MAN_POINTS) pick[np++] = bi;
        }
        float tmpp[PN_MAN_POINTS][4]; for (int k = 0; k < np; k++) memcpy(tmpp[k], all[j][pick[k]], 16);
        for (int k = 0; k < np; k++) memcpy(all[j][k], tmpp[k], 16);
        nall[j] = np;
    }
    for (int j = 0; j < nm; j++) {   /* at most 4: the first (deepest), then the farthest from those kept */
        int kept[PN_MAN_POINTS], nk = 0; kept[nk++] = 0;
        while (nk < PN_MAN_POINTS && nk < nall[j]) {
            int bi = -1; float bd = -1.0f;
            for (int k = 0; k < nall[j]; k++) {
                int used = 0; for (int q = 0; q < nk; q++) if (kept[q] == k) used = 1;
                if (used) continue;
                float md = 1e30f;
                for (int q = 0; q < nk; q++) { float d[3]; sub3(d, all[j][k], all[j][kept[q]]); md = fminf(md, len3(d)); }
                if (md > bd) { bd = md; bi = k; }
            }
            if (bi < 0) break;
            kept[nk++] = bi;
        }
        out[j].np = nk;
        for (int k = 0; k < nk; k++) { memcpy(out[j].pt[k], all[j][kept[k]], 12); out[j].depth[k] = all[j][kept[k]][3]; }
    }
    return nm;
}

/* ---- two capsules: normal from B's axis towards A's; points midway (as against the mesh) --- */
int pn_contacts_capsules(const float a0[3], const float a1[3], float ra, const float b0[3], const float b1[3], float rb, pn_manifold *out){
    float ca[3], cb[3], d[3]; seg_seg(a0, a1, b0, b1, ca, cb); sub3(d, ca, cb);
    const float dist = len3(d), sep = dist - ra - rb;
    if (sep > PN_SKIN || dist < 1e-9f) return 0;   /* between bodies: kept up to 0.01 apart (recorded) */
    float n[3] = { d[0] / dist, d[1] / dist, d[2] / dist };
    memcpy(out->n, n, 12); out->np = 0;
    /* parallel axes: the two ends of the overlap */
    float ua[3], ub[3], c[3]; sub3(ua, a1, a0); sub3(ub, b1, b0);
    const float la = len3(ua), lb = len3(ub);
    if (la > 1e-9f && lb > 1e-9f) {
        for (int k = 0; k < 3; k++) { ua[k] /= la; ub[k] /= lb; }
        cross3(c, ua, ub);
        if (len3(c) < 0.02f) {
            float q0[3], q1[3]; sub3(q0, b0, a0); sub3(q1, b1, a0);
            float s0 = dot3(q0, ua), s1 = dot3(q1, ua);
            if (s0 > s1) { const float x = s0; s0 = s1; s1 = x; }
            s0 = fmaxf(s0, 0.0f); s1 = fminf(s1, la);
            if (s1 - s0 > 1e-6f) {
                const float sv[2] = { s0, s1 };
                for (int k = 0; k < 2; k++) {
                    float pa[3]; mad3(pa, a0, ua, sv[k]);
                    float pb[3]; mad3(pb, pa, n, -dist);   /* the matching point on B's axis */
                    mad3(out->pt[k], pb, n, rb + sep * 0.5f); out->depth[k] = sep;
                }
                out->np = 2;
                return 1;
            }
        }
    }
    mad3(out->pt[0], cb, n, rb + sep * 0.5f); out->depth[0] = sep; out->np = 1;   /* between bodies: no skin (recorded) */
    return 1;
}

void pn_capsule_world(const pn_body *b, float p0[3], float p1[3], float *r){
    float c[3], ax[3];
    for (int k = 0; k < 3; k++) {
        c[k] = b->pos[k] + b->cap_c[0] * b->R[k] + b->cap_c[1] * b->R[3 + k] + b->cap_c[2] * b->R[6 + k];
        ax[k] = b->cap_axis[0] * b->R[k] + b->cap_axis[1] * b->R[3 + k] + b->cap_axis[2] * b->R[6 + k];
    }
    const float l = len3(ax);
    if (l > 1e-9f) for (int k = 0; k < 3; k++) ax[k] /= l;
    mad3(p0, c, ax, -b->half); mad3(p1, c, ax, b->half); *r = b->radius;
}

/* ---- the solve ---------------------------------------------------------------------------- */
/* world inverse inertia x v: sum over the body axes of invI_j (r_j . v) r_j */
static void inv_inertia_mul(const pn_body *b, const float *v, float *o){
    o[0] = o[1] = o[2] = 0.0f;
    for (int j = 0; j < 3; j++) { const float s = b->inv_inertia[j] * dot3(b->R + 3 * j, v); mad3(o, o, b->R + 3 * j, s); }
}
PN_DBG(float) pn_dbg_cfm_pair = 0.0f, pn_dbg_cfm_level = 0.0f;   /* pn_row, PN_ROWS, PN_BODIES: pn_core.h */

/* projected Gauss-Seidel over the rows on the velocities V / W (the real ones, or the pseudo
 * velocities of the position correction: pseudo = 1 takes ptarget) */
static void pgs(pn_body *B, pn_row *rows, int nrow, int iters, float (*V)[3], float (*W)[3], int pseudo){
    for (int i = 0; i < nrow; i++) rows[i].acc = 0.0f;
    for (int it = 0; it < iters; it++) for (int i = 0; i < nrow; i++) {
        pn_row *r = &rows[i];
        float va[3] = { 0, 0, 0 }, vb[3] = { 0, 0, 0 }, t[3];
        if (r->a >= 0) { cross3(t, W[r->a], r->ra); add3(va, V[r->a], t); }
        if (r->b >= 0) { cross3(t, W[r->b], r->rb); add3(vb, V[r->b], t); }
        float rel[3]; sub3(rel, vb, va);
        const float vrel = -dot3(rel, r->n);
        float lam = ((pseudo ? r->ptarget : r->target) - vrel - r->cfm * r->acc) * r->k;
        const float na = fmaxf(0.0f, r->acc + lam); lam = na - r->acc; r->acc = na;
        if (lam == 0.0f) continue;
        float J[3], dw[3];
        if (r->b >= 0) { for (int k = 0; k < 3; k++) J[k] = -lam * r->n[k];
            mad3(V[r->b], V[r->b], J, B[r->b].inv_mass); cross3(t, r->rb, J); inv_inertia_mul(&B[r->b], t, dw); add3(W[r->b], W[r->b], dw); }
        if (r->a >= 0) { for (int k = 0; k < 3; k++) J[k] = lam * r->n[k];
            mad3(V[r->a], V[r->a], J, B[r->a].inv_mass); cross3(t, r->ra, J); inv_inertia_mul(&B[r->a], t, dw); add3(W[r->a], W[r->a], dw); }
    }
}

/* the game's way (read off its solver's behaviour): not sweeps over all rows, but one row at a
 * time - the row with the largest violation in impulse units gets its impulse set exactly
 * (clamped >= 0) - until no row is violated by more than tol or the budget of single updates
 * is spent. Per island (bodies joined by body-body rows). */
PN_DBG(int) pn_dbg_spec = 0, pn_dbg_split = 0, pn_dbg_isl_rev = 0; PN_DBG(float) pn_dbg_selp = 1.0f;
PN_DBG(int) pn_dbg_greedy = 1, pn_dbg_budget_v = 64, pn_dbg_budget_p = 300; PN_DBG(float) pn_dbg_tol = 1e-5f;
#ifdef PN_DEBUG
int pn_dbg_trace = 0;
#else
#define pn_dbg_trace 0
#endif
static float row_vrel(const pn_row *r, float (*V)[3], float (*W)[3]){
    float va[3] = { 0, 0, 0 }, vb[3] = { 0, 0, 0 }, t[3], rel[3];
    if (r->a >= 0) { cross3(t, W[r->a], r->ra); add3(va, V[r->a], t); }
    if (r->b >= 0) { cross3(t, W[r->b], r->rb); add3(vb, V[r->b], t); }
    sub3(rel, vb, va); return -dot3(rel, r->n);
}
/* not inlined: the mc replay (pn_mc_commit) must repeat these operations exactly as the solve did them */
__attribute__((noinline)) static void row_apply(const pn_body *B, const pn_row *r, float lam, float (*V)[3], float (*W)[3]){
    float J[3], dw[3], t[3];
    if (r->b >= 0) { for (int k = 0; k < 3; k++) J[k] = -lam * r->n[k];
        mad3(V[r->b], V[r->b], J, B[r->b].inv_mass); cross3(t, r->rb, J); inv_inertia_mul(&B[r->b], t, dw); add3(W[r->b], W[r->b], dw); }
    if (r->a >= 0) { for (int k = 0; k < 3; k++) J[k] = lam * r->n[k];
        mad3(V[r->a], V[r->a], J, B[r->a].inv_mass); cross3(t, r->ra, J); inv_inertia_mul(&B[r->a], t, dw); add3(W[r->a], W[r->a], dw); }
}
/* log (mc items): every update's row and impulse change, NULL in pn_step */
__attribute__((noinline)) static int greedy(const pn_body *B, pn_row *rows, const int *idx, int n, int budget, float tol, float (*V)[3], float (*W)[3], int pseudo,
                                              short *log_row, float *log_d){
    for (int i = 0; i < n; i++) rows[idx[i]].acc = 0.0f;
    int used = 0;
    while (used < budget) {
        int best = -1; float bs = tol, br = 0.0f;
        for (int i = 0; i < n; i++) {
            const pn_row *r = &rows[idx[i]];
            const float res = (row_vrel(r, V, W) - (pseudo ? r->ptarget : r->target)) * r->k;
            const float scl = pn_dbg_selp == 1.0f ? 1.0f : powf(r->k, pn_dbg_selp - 1.0f);
            const float sc = (res < 0.0f ? -res : (r->acc > 0.0f ? res : 0.0f)) * scl;
            if (bs < sc) { bs = fabsf(res) * scl; best = idx[i]; br = res; }
        }
        if (best < 0) break;
        pn_row *r = &rows[best];
        const float na = fmaxf(0.0f, r->acc - br), d = na - r->acc; r->acc = na;
#ifdef PN_DEBUG
        if (pn_dbg_trace) printf("      upd %d row %d (a%d b%d n %.3f %.3f %.3f) res %.5f lam %.5f\n", used, best, r->a, r->b, r->n[0], r->n[1], r->n[2], br, na);
#endif
        row_apply(B, r, d, V, W);
        if (log_row) { log_row[used] = (short)best; log_d[used] = d; }
        used++;
    }
    return used;
}
static void greedy_islands(const pn_body *B, int nb, pn_row *rows, int nrow, int budget, float tol, float (*V)[3], float (*W)[3], int pseudo){
    int par[PN_BODIES];
    for (int i = 0; i < nb; i++) par[i] = i;
    #define PN_ROOT(x) ({ int _x = (x); while (par[_x] != _x) _x = par[_x] = par[par[_x]]; _x; })
    #define PN_ROWROOT(r) PN_ROOT((r).a >= 0 ? (r).a : (r).b)
    for (int i = 0; i < nrow; i++) if (rows[i].a >= 0 && rows[i].b >= 0) { const int ra = PN_ROOT(rows[i].a), rb = PN_ROOT(rows[i].b); if (ra != rb) par[ra] = rb; }
    /* the islands: in mode >= 3 every moving body belongs to one (also without rows), ordered by body */
    int isl_root[PN_BODIES], isl_w[PN_BODIES], nisl = 0, total_w = 0, idx[PN_ROWS];
    if (pn_dbg_split >= 3 && pn_dbg_split != 5) {
        for (int i = 0; i < nb; i++) { if (!(B[i].inv_mass > 0.0f)) continue; const int r = PN_ROOT(i); int k = 0; while (k < nisl && isl_root[k] != r) k++; if (k == nisl) { isl_root[nisl] = r; isl_w[nisl++] = 0; } if (pn_dbg_split == 4) isl_w[k]++; }
    } else {
        for (int i = 0; i < nrow; i++) { const int r = PN_ROWROOT(rows[i]); int k = 0; while (k < nisl && isl_root[k] != r) k++; if (k == nisl) { isl_root[nisl] = r; isl_w[nisl++] = 0; } }
    }
    if (pn_dbg_split != 4) for (int i = 0; i < nrow; i++) { const int r = PN_ROWROOT(rows[i]); for (int k = 0; k < nisl; k++) if (isl_root[k] == r) { isl_w[k]++; break; } }
    for (int k = 0; k < nisl; k++) total_w += isl_w[k];
    if (pn_dbg_isl_rev) for (int k = 0; k < nisl / 2; k++) { int t = isl_root[k]; isl_root[k] = isl_root[nisl - 1 - k]; isl_root[nisl - 1 - k] = t; t = isl_w[k]; isl_w[k] = isl_w[nisl - 1 - k]; isl_w[nisl - 1 - k] = t; }
    if (!nisl) return;
    int base = budget / nisl < 3 ? budget / nisl : 3, left = budget - base * nisl, wleft = total_w;
    for (int k = 0; k < nisl; k++) {
        int n = 0;
        for (int j = 0; j < nrow; j++) if (PN_ROWROOT(rows[j]) == isl_root[k]) idx[n++] = j;
        left += base;
        int mine = wleft ? base + (left - base) * isl_w[k] / wleft : left;
        if (pn_dbg_split == 1) mine = budget;
        if (pn_dbg_split == 2) mine = budget / nisl;
        if (pn_dbg_split == 5 || pn_dbg_split == 6) mine = left;   /* everything left but the later islands' reserve */
        if (n) { left -= greedy(B, rows, idx, n, mine, tol, V, W, pseudo, NULL, NULL); if (left < 0) left = 0; }
        wleft -= isl_w[k];
    }
    #undef PN_ROWROOT
    #undef PN_ROOT
}

/* the contact rows of a step (pn_step and pn_mc_begin); the order matters when a body is
 * squeezed: as the game's solver, body pairs first, then the level */
__attribute__((noinline)) static int build_rows(const pn_body *B, int nb, const pn_manifold *M, int nm, float dt, pn_row *rows){
    int nrow = 0;
    for (int pass = 0; pass < 2; pass++)
    for (int j = 0; j < nm; j++) for (int p = 0; p < M[j].np && nrow < PN_ROWS; p++) {
        if ((pass == 0) != (M[j].a >= 0 && M[j].b >= 0)) continue;
        pn_row *r = &rows[nrow];
        r->a = M[j].a >= 0 && M[j].a < nb && B[M[j].a].inv_mass > 0.0f ? M[j].a : -1;
        r->b = M[j].b >= 0 && M[j].b < nb && B[M[j].b].inv_mass > 0.0f ? M[j].b : -1;
        if (r->a < 0 && r->b < 0) continue;
        memcpy(r->n, M[j].n, 12);
        float k = 0.0f, c[3], ic[3];
        if (r->a >= 0) { sub3(r->ra, M[j].pt[p], B[r->a].pos); cross3(c, r->ra, r->n); inv_inertia_mul(&B[r->a], c, ic); k += B[r->a].inv_mass + dot3(c, ic); }
        if (r->b >= 0) { sub3(r->rb, M[j].pt[p], B[r->b].pos); cross3(c, r->rb, r->n); inv_inertia_mul(&B[r->b], c, ic); k += B[r->b].inv_mass + dot3(c, ic); }
        if (!(k > 0.0f)) continue;
        r->cfm = (r->a >= 0 && r->b >= 0) ? pn_dbg_cfm_pair : pn_dbg_cfm_level;
        r->k = 1.0f / (k + r->cfm);
        const float depth = M[j].depth[p] < 0.0f ? M[j].depth[p] : 0.0f;
        r->target = 0.0f;                          /* the velocity: only the closing speed removed */
        { const float gap = M[j].depth[p] > 0.0f ? M[j].depth[p] : 0.0f; const int pair = r->a >= 0 && r->b >= 0;
          if ((pn_dbg_spec & 1) && pair) r->target = -gap / dt;
          if ((pn_dbg_spec & 2) && !pair) r->target = -gap / dt; }
        r->ptarget = -PN_ERP_POS * depth / dt;     /* the position: penetration x 0.8 pushed out, the velocity untouched */
        r->acc = 0.0f;
        nrow++;
    }
    return nrow;
}
/* position += (v + pseudo v) dt, the axes rotated about w + pseudo w (Rodrigues) */
__attribute__((noinline)) static void integrate_body(pn_body *b, const float *pv, const float *pw, float dt){
    if (!(b->inv_mass > 0.0f)) return;
    float v[3], w[3]; add3(v, b->v, pv); add3(w, b->w, pw);   /* the position moves with the pseudo velocity too */
    mad3(b->pos, b->pos, v, dt);
    const float wl = len3(w), ang = wl * dt;
    if (ang > 1e-9f) {
        const float u[3] = { w[0] / wl, w[1] / wl, w[2] / wl }, cs = cosf(ang), sn = sinf(ang);
        for (int j = 0; j < 3; j++) {
            float *r = b->R + 3 * j, x[3], o[3]; cross3(x, u, r);
            const float ud = dot3(u, r);
            for (int k = 0; k < 3; k++) o[k] = r[k] * cs + x[k] * sn + u[k] * ud * (1.0f - cs);
            memcpy(r, o, 12);
        }
    }
}

void pn_step(pn_body *B, int nb, const pn_manifold *M, int nm, float dt, int iters, int integrate){
    if (!(dt > 0.0f) || nb > PN_BODIES) return;
    for (int i = 0; i < nb; i++) if (B[i].inv_mass > 0.0f) B[i].v[1] += PN_GRAVITY * dt;
    static pn_row rows[PN_ROWS];
    const int nrow = build_rows(B, nb, M, nm, dt, rows);
#ifdef PN_SEQ
    int npair = 0; while (npair < nrow && rows[npair].a >= 0 && rows[npair].b >= 0) npair++;
#endif
    float V[PN_BODIES][3], W[PN_BODIES][3];
    for (int i = 0; i < nb; i++) { memcpy(V[i], B[i].v, 12); memcpy(W[i], B[i].w, 12); }
#ifdef PN_SEQ
    pgs(B, rows, npair, iters, V, W, 0); pgs(B, rows + npair, nrow - npair, iters, V, W, 0);
#else
    if (pn_dbg_greedy) greedy_islands(B, nb, rows, nrow, pn_dbg_budget_v, pn_dbg_tol, V, W, 0);
    else pgs(B, rows, nrow, iters, V, W, 0);
#endif
    for (int i = 0; i < nb; i++) { memcpy(B[i].v, V[i], 12); memcpy(B[i].w, W[i], 12); }
    float PV[PN_BODIES][3], PW[PN_BODIES][3];
    memset(PV, 0, sizeof(float) * 3u * (unsigned)nb); memset(PW, 0, sizeof(float) * 3u * (unsigned)nb);
#ifdef PN_SEQ
    pgs(B, rows, npair, iters, PV, PW, 1); pgs(B, rows + npair, nrow - npair, iters, PV, PW, 1);
#else
    if (pn_dbg_greedy) greedy_islands(B, nb, rows, nrow, pn_dbg_budget_p, pn_dbg_tol, PV, PW, 1);
    else pgs(B, rows, nrow, iters, PV, PW, 1);
#endif
    if (!integrate) return;
    for (int i = 0; i < nb; i++) integrate_body(&B[i], PV[i], PW[i], dt);
}

/* ---- the step as items (pn_core.h "mc") ----------------------------------------------------- */
static int mc_budget(int phase){ return phase ? pn_dbg_budget_p : pn_dbg_budget_v; }
static void mc_phase_start(pn_mc *c, int phase){
    float (*V)[3] = phase ? c->PV : c->V, (*W)[3] = phase ? c->PW : c->W;
    memcpy(c->S, V, sizeof(float) * 3u * (unsigned)c->nb); memcpy(c->SW, W, sizeof(float) * 3u * (unsigned)c->nb);
    c->log_room = mc_budget(phase);   /* an island may use up to the whole budget: its log room */
    c->serial_phase = c->nisl * c->log_room > PN_MC_LOG;
    for (int k = 0; k < c->nisl; k++) { c->isl_log[k] = c->serial_phase ? 0 : k * c->log_room; c->isl_ran[k] = 0; }
    c->phase = phase;
}
int pn_mc_begin(pn_mc *c, pn_body *B, int nb, const pn_manifold *M, int nm, float dt){
#ifdef PN_SEQ
    return -1;
#endif
    /* the islands below are greedy_islands' default way; the experiments' other ways go to pn_step */
    if (!pn_dbg_greedy || pn_dbg_split != 0 || pn_dbg_isl_rev) return -1;
    c->B = B; c->nb = nb; c->dt = dt; c->nisl = 0; c->nrow = 0;
    if (!(dt > 0.0f) || nb > PN_BODIES || nb < 0) { c->nb = 0; c->phase = 2; return 0; }   /* as pn_step: nothing changes */
    for (int i = 0; i < nb; i++) if (B[i].inv_mass > 0.0f) B[i].v[1] += PN_GRAVITY * dt;
    c->nrow = build_rows(B, nb, M, nm, dt, c->rows);
    /* islands: the bodies joined by body-body rows; one island per root in the order of its
     * first row, its rows in row order, its weight = its rows (greedy_islands, split 0) */
    int par[PN_BODIES], isl_root[PN_BODIES];
    for (int i = 0; i < nb; i++) par[i] = i;
    #define MC_ROOT(x) ({ int _x = (x); while (par[_x] != _x) _x = par[_x] = par[par[_x]]; _x; })
    for (int i = 0; i < c->nrow; i++) { const pn_row *r = &c->rows[i];
        if (r->a >= 0 && r->b >= 0) { const int ra = MC_ROOT(r->a), rb = MC_ROOT(r->b); if (ra != rb) par[ra] = rb; } }
    for (int i = 0; i < c->nrow; i++) {
        const pn_row *r = &c->rows[i]; const int root = MC_ROOT(r->a >= 0 ? r->a : r->b);
        int k = 0; while (k < c->nisl && isl_root[k] != root) k++;
        if (k == c->nisl) { isl_root[k] = root; c->isl_w[k] = 0; c->nisl++; }
        c->isl_w[k]++; c->row_isl[i] = k;
    }
    for (int k = 0, f = 0; k < c->nisl; k++) { c->isl_first[k] = f; c->isl_n[k] = 0; f += c->isl_w[k]; }
    for (int i = 0; i < c->nrow; i++) { const int k = c->row_isl[i]; c->idx[c->isl_first[k] + c->isl_n[k]++] = i; }
    for (int i = 0; i < nb; i++) {
        c->body_isl[i] = -1;
        if (!(B[i].inv_mass > 0.0f)) continue;
        const int root = MC_ROOT(i);
        for (int k = 0; k < c->nisl; k++) if (isl_root[k] == root) { c->body_isl[i] = k; break; }
    }
    #undef MC_ROOT
    for (int i = 0; i < nb; i++) { memcpy(c->V[i], B[i].v, 12); memcpy(c->W[i], B[i].w, 12); }
    mc_phase_start(c, 0);
    return c->nisl;
}
/* item: island k of the current phase with the whole budget, its updates logged */
void pn_mc_island(void *ctx, unsigned k){
    pn_mc *c = (pn_mc *)ctx;
    if (c->serial_phase || (int)k >= c->nisl || c->phase > 1) return;   /* serial_phase: the commit does it */
    float (*V)[3] = c->phase ? c->PV : c->V, (*W)[3] = c->phase ? c->PW : c->W;
    c->isl_ran[k] = greedy(c->B, c->rows, c->idx + c->isl_first[k], c->isl_n[k], c->log_room, pn_dbg_tol, V, W, c->phase,
                           c->log_row + c->isl_log[k], c->log_d + c->isl_log[k]);
}
void pn_mc_commit(pn_mc *c){
    if (c->phase > 1) return;
    const int ph = c->phase, nb = c->nb, budget = mc_budget(ph);
    float (*V)[3] = ph ? c->PV : c->V, (*W)[3] = ph ? c->PW : c->W;
    if (c->nisl) {
        /* greedy_islands' split: a base of up to 3 updates per island, the rest by weight; what
         * an island leaves passes on to the later ones */
        int base = budget / c->nisl < 3 ? budget / c->nisl : 3, left = budget - base * c->nisl, wleft = 0;
        for (int k = 0; k < c->nisl; k++) wleft += c->isl_w[k];
        for (int k = 0; k < c->nisl; k++) {
            left += base;
            const int mine = wleft ? base + (left - base) * c->isl_w[k] / wleft : left;
            int used;
            if (c->serial_phase) {   /* more islands than the log holds: this phase in the serial order */
                used = greedy(c->B, c->rows, c->idx + c->isl_first[k], c->isl_n[k], mine, pn_dbg_tol, V, W, ph, NULL, NULL);
            } else if (c->isl_ran[k] > mine) {   /* it went past its share: back to the start, the share replayed */
                used = mine > 0 ? mine : 0;
                for (int i = 0; i < nb; i++) if (c->body_isl[i] == k) { memcpy(V[i], c->S[i], 12); memcpy(W[i], c->SW[i], 12); }
                for (int u = 0; u < used; u++) row_apply(c->B, &c->rows[c->log_row[c->isl_log[k] + u]], c->log_d[c->isl_log[k] + u], V, W);
            } else used = c->isl_ran[k];
            left -= used; if (left < 0) left = 0;
            wleft -= c->isl_w[k];
        }
    }
    if (ph == 0) {
        for (int i = 0; i < nb; i++) { memcpy(c->B[i].v, c->V[i], 12); memcpy(c->B[i].w, c->W[i], 12); }
        memset(c->PV, 0, sizeof(float) * 3u * (unsigned)nb); memset(c->PW, 0, sizeof(float) * 3u * (unsigned)nb);
        mc_phase_start(c, 1);
    } else c->phase = 2;
}
/* item: body i moved (after both commits; reads only body i and its pseudo velocity) */
void pn_mc_body(void *ctx, unsigned i){
    pn_mc *c = (pn_mc *)ctx;
    if (c->phase == 2 && (int)i < c->nb) integrate_body(&c->B[i], c->PV[i], c->PW[i], c->dt);
}
static void mc_loop(pn_mc_item_fn fn, void *ctx, unsigned n){ for (unsigned i = 0; i < n; i++) fn(ctx, i); }
void pn_step_mc(pn_mc *c, pn_body *B, int nb, const pn_manifold *M, int nm, float dt, pn_mc_runner run){
    const int nisl = pn_mc_begin(c, B, nb, M, nm, dt);
    if (nisl < 0) { pn_step(B, nb, M, nm, dt, 50, 1); return; }
    if (c->phase == 2) return;   /* bad dt / too many bodies: pn_step changes nothing either */
    if (!run) run = mc_loop;
    for (int ph = 0; ph < 2; ph++) {
        if (nisl > 1) run(pn_mc_island, c, (unsigned)nisl); else mc_loop(pn_mc_island, c, (unsigned)nisl);
        pn_mc_commit(c);
    }
    run(pn_mc_body, c, (unsigned)nb);
}
