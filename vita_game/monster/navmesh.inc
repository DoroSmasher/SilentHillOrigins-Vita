/* s5: Vita navigation mesh (host graph, A* over triangles, funnel corners).
 *
 * The level's AI navmesh is the game's asset: an array of triangles, each with
 * three corners and the index of the neighbour across each edge (edge k runs
 * from corner k to corner k+1; no neighbour = -1). It is imported once per
 * level into nav_mesh below (plain host arrays plus a uniform XZ grid for point
 * location); nothing here touches guest memory. Dynamic per-triangle state the
 * game owns (a door closing a triangle, how many characters stand in it) is
 * asked through a callback when the search expands that triangle.
 *
 *   nav_build      triangles -> adjacency-checked host graph + grid
 *   nav_locate     point -> triangle (XZ containment, nearest height), with a
 *                  nearest-triangle fallback for points just off the mesh
 *   nav_straight   is the straight XZ segment a->b walkable from triangle s
 *                  (crosses only connected, open edges)?
 *   nav_walk       the mover's step: from a point toward another inside the
 *                  mesh, sliding along walls, crossing into neighbours
 *   nav_find_path  A* over triangles (cost: portal midpoint to portal
 *                  midpoint plus a crowd term per occupant, like the game's
 *                  planner), then a string-pulling funnel over the portals of
 *                  the triangle corridor -> corner waypoints ending at the goal.
 *
 * Pure C, no Vita or guest dependencies: vita_game/tests/aidir_nav_test.c
 * builds this file on the host. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define NAV_MAX_WP 32
#define NAV_MAX_EXPAND 8192

typedef struct { float x, y, z; } nav_v3;

typedef struct {
    nav_v3 v[3];
    int32_t nb[3];
    nav_v3 c;              /* centroid */
} nav_tri;

/* Per-triangle dynamic state from the game: bit 15 = closed, bits 0..14 = occupants. */
typedef uint16_t (*nav_flags_fn)(void *ctx, int32_t tri);

typedef struct {
    nav_tri *t; int32_t n;
    float x0, z0, inv; int gx, gz;
    uint32_t *cell_start, *cell_list;
    /* search scratch (one search at a time; the director runs on one thread) */
    float *g; int32_t *parent; uint32_t *stamp; uint32_t gen;
    int32_t *heap; float *heap_f; int32_t heap_n;
    int32_t *corr;         /* triangle corridor of the last search */
    uint64_t expanded;     /* statistics */
} nav_mesh;

static inline float nav_cross(nav_v3 o, nav_v3 a, nav_v3 b){
    return (a.x - o.x) * (b.z - o.z) - (a.z - o.z) * (b.x - o.x);
}
static inline float nav_d2xz(nav_v3 a, nav_v3 b){ const float dx = a.x - b.x, dz = a.z - b.z; return dx * dx + dz * dz; }
static inline float nav_dist(nav_v3 a, nav_v3 b){
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z; return sqrtf(dx * dx + dy * dy + dz * dz);
}
static inline nav_v3 nav_mid(nav_v3 a, nav_v3 b){ nav_v3 r = { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f }; return r; }

static void nav_free(nav_mesh *m){
    free(m->t); free(m->cell_start); free(m->cell_list); free(m->g); free(m->parent); free(m->stamp);
    free(m->heap); free(m->heap_f); free(m->corr);
    memset(m, 0, sizeof *m);
}

/* Takes ownership of `tris` (malloc'd, n entries with v[] and nb[] filled). */
static int nav_build(nav_mesh *m, nav_tri *tris, int32_t n){
    nav_free(m);
    if (!tris || n <= 0) { free(tris); return 0; }
    m->t = tris; m->n = n;
    float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
    for (int32_t i = 0; i < n; i++) {
        nav_tri *t = &tris[i];
        for (int k = 0; k < 3; k++) {
            if (t->nb[k] >= n) t->nb[k] = -1;
            lo[0] = fminf(lo[0], t->v[k].x); hi[0] = fmaxf(hi[0], t->v[k].x);
            lo[1] = fminf(lo[1], t->v[k].z); hi[1] = fmaxf(hi[1], t->v[k].z);
        }
        t->c.x = (t->v[0].x + t->v[1].x + t->v[2].x) * (1.0f / 3.0f);
        t->c.y = (t->v[0].y + t->v[1].y + t->v[2].y) * (1.0f / 3.0f);
        t->c.z = (t->v[0].z + t->v[1].z + t->v[2].z) * (1.0f / 3.0f);
    }
    const float w = hi[0] - lo[0] + 0.2f, h = hi[1] - lo[1] + 0.2f;
    float cell = sqrtf(w * h * 2.0f / (float)n);
    if (cell < 0.5f) cell = 0.5f;
    if (w / cell > 128.0f) cell = w / 128.0f;
    if (h / cell > 128.0f) cell = h / 128.0f;
    m->inv = 1.0f / cell; m->x0 = lo[0] - 0.1f; m->z0 = lo[1] - 0.1f;
    m->gx = (int)(w * m->inv) + 1; m->gz = (int)(h * m->inv) + 1;
    const uint32_t cells = (uint32_t)(m->gx * m->gz);
    m->cell_start = calloc(cells + 1u, sizeof(uint32_t));
    m->g = malloc(sizeof(float) * (size_t)n);
    m->parent = malloc(sizeof(int32_t) * (size_t)n);
    m->stamp = calloc((size_t)n, sizeof(uint32_t));
    m->heap = malloc(sizeof(int32_t) * (size_t)(n + 1));
    m->heap_f = malloc(sizeof(float) * (size_t)(n + 1));
    m->corr = malloc(sizeof(int32_t) * (size_t)n);
    if (!m->cell_start || !m->g || !m->parent || !m->stamp || !m->heap || !m->heap_f || !m->corr) { nav_free(m); return 0; }
    for (int pass = 0; pass < 2; pass++) {
        for (int32_t i = 0; i < n; i++) {
            const nav_tri *t = &tris[i];
            const float mnx = fminf(t->v[0].x, fminf(t->v[1].x, t->v[2].x)), mxx = fmaxf(t->v[0].x, fmaxf(t->v[1].x, t->v[2].x));
            const float mnz = fminf(t->v[0].z, fminf(t->v[1].z, t->v[2].z)), mxz = fmaxf(t->v[0].z, fmaxf(t->v[1].z, t->v[2].z));
            int cx0 = (int)((mnx - m->x0) * m->inv), cx1 = (int)((mxx - m->x0) * m->inv);
            int cz0 = (int)((mnz - m->z0) * m->inv), cz1 = (int)((mxz - m->z0) * m->inv);
            if (cx0 < 0) cx0 = 0; if (cz0 < 0) cz0 = 0;
            if (cx1 >= m->gx) cx1 = m->gx - 1; if (cz1 >= m->gz) cz1 = m->gz - 1;
            for (int z = cz0; z <= cz1; z++) for (int x = cx0; x <= cx1; x++) {
                const uint32_t c = (uint32_t)(z * m->gx + x);
                if (pass == 0) m->cell_start[c + 1u]++;
                else m->cell_list[m->cell_start[c]++] = (uint32_t)i;
            }
        }
        if (pass == 0) {
            for (uint32_t c = 0; c < cells; c++) m->cell_start[c + 1u] += m->cell_start[c];
            m->cell_list = malloc(sizeof(uint32_t) * (m->cell_start[cells] ? m->cell_start[cells] : 1u));
            if (!m->cell_list) { nav_free(m); return 0; }
        } else {
            for (uint32_t c = cells; c > 0; c--) m->cell_start[c] = m->cell_start[c - 1u];
            m->cell_start[0] = 0;
        }
    }
    return 1;
}

/* XZ containment with a small tolerance; height of the triangle's plane at p in *y. */
static int nav_contains(const nav_tri *t, nav_v3 p, float *y){
    const float d0 = nav_cross(t->v[0], t->v[1], p), d1 = nav_cross(t->v[1], t->v[2], p), d2 = nav_cross(t->v[2], t->v[0], p);
    const float e = 1e-4f;                            /* either winding */
    const int in = (d0 >= -e && d1 >= -e && d2 >= -e) || (d0 <= e && d1 <= e && d2 <= e);
    if (!in) return 0;
    const float area = d0 + d1 + d2;
    if (fabsf(area) < 1e-12f) { *y = t->c.y; return 1; }
    /* d0 is the weight of v2, d1 of v0, d2 of v1 */
    *y = (t->v[2].y * d0 + t->v[0].y * d1 + t->v[1].y * d2) / area;
    return 1;
}

/* Closest point of triangle t to p in XZ (the triangle's corner/edge or p itself). */
static nav_v3 nav_closest_xz(const nav_tri *t, nav_v3 p){
    float y;
    if (nav_contains(t, p, &y)) { nav_v3 r = { p.x, y, p.z }; return r; }
    nav_v3 best = t->v[0]; float bd = 1e30f;
    for (int k = 0; k < 3; k++) {
        const nav_v3 a = t->v[k], b = t->v[(k + 1) % 3];
        const float ex = b.x - a.x, ez = b.z - a.z, l2 = ex * ex + ez * ez;
        float s = l2 > 0.0f ? ((p.x - a.x) * ex + (p.z - a.z) * ez) / l2 : 0.0f;
        if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
        const nav_v3 q = { a.x + ex * s, a.y + (b.y - a.y) * s, a.z + ez * s };
        const float d = nav_d2xz(q, p);
        if (d < bd) { bd = d; best = q; }
    }
    return best;
}

/* Triangle under p: XZ containment, the one whose height is nearest p.y
 * (preferring floors at or below p + 1). Off the mesh: the nearest triangle
 * within `snap` (its closest point in *on), else -1. */
static int32_t nav_locate(const nav_mesh *m, nav_v3 p, float snap, nav_v3 *on){
    if (!m->n) return -1;
    int cx = (int)floorf((p.x - m->x0) * m->inv), cz = (int)floorf((p.z - m->z0) * m->inv);
    int32_t best = -1; float bscore = 1e30f;
    if (cx >= 0 && cz >= 0 && cx < m->gx && cz < m->gz) {
        const uint32_t c = (uint32_t)(cz * m->gx + cx);
        for (uint32_t i = m->cell_start[c]; i < m->cell_start[c + 1u]; i++) {
            const nav_tri *t = &m->t[m->cell_list[i]];
            float y;
            if (!nav_contains(t, p, &y)) continue;
            float score = fabsf(y - p.y);
            if (y > p.y + 1.0f) score += 100.0f;          /* a floor above the head */
            if (score < bscore) { bscore = score; best = (int32_t)m->cell_list[i]; if (on) { on->x = p.x; on->y = y; on->z = p.z; } }
        }
    }
    if (best >= 0 || snap <= 0.0f) return best;
    const int r = (int)(snap * m->inv) + 1;
    float bd = snap * snap;
    for (int z = cz - r; z <= cz + r; z++) for (int x = cx - r; x <= cx + r; x++) {
        if (x < 0 || z < 0 || x >= m->gx || z >= m->gz) continue;
        const uint32_t c = (uint32_t)(z * m->gx + x);
        for (uint32_t i = m->cell_start[c]; i < m->cell_start[c + 1u]; i++) {
            const nav_tri *t = &m->t[m->cell_list[i]];
            const nav_v3 q = nav_closest_xz(t, p);
            const float d = nav_d2xz(q, p) + 0.25f * (q.y - p.y) * (q.y - p.y);
            if (d < bd) { bd = d; best = (int32_t)m->cell_list[i]; if (on) *on = q; }
        }
    }
    return best;
}

/* Segments a-b and c-d intersect in XZ (touching counts). */
static int nav_seg_hit(nav_v3 a, nav_v3 b, nav_v3 c, nav_v3 d){
    const float d1 = nav_cross(c, d, a), d2 = nav_cross(c, d, b), d3 = nav_cross(a, b, c), d4 = nav_cross(a, b, d);
    return ((d1 >= 0.0f && d2 <= 0.0f) || (d1 <= 0.0f && d2 >= 0.0f)) && ((d3 >= 0.0f && d4 <= 0.0f) || (d3 <= 0.0f && d4 >= 0.0f));
}

/* Walk the triangles the XZ segment a->b crosses, from triangle s. 1 = b is
 * reached through connected, open triangles (a straight line is a valid path). */
static int nav_straight(const nav_mesh *m, int32_t s, nav_v3 a, nav_v3 b, nav_flags_fn flags, void *ctx){
    int32_t cur = s, prev = -1;
    for (int iter = 0; iter < 1000 && cur >= 0; iter++) {
        float y;
        if (nav_contains(&m->t[cur], b, &y)) return 1;
        int32_t next = -2;
        for (int k = 0; k < 3; k++) {
            const int32_t nb = m->t[cur].nb[k];
            if (nb == prev && prev >= 0) continue;
            const nav_v3 p = m->t[cur].v[k], q = m->t[cur].v[(k + 1) % 3];
            /* leaving through edge k: b is on the far side of it (not the centroid's) and the segment crosses it */
            const float sc = nav_cross(p, q, m->t[cur].c), sb = nav_cross(p, q, b);
            if ((sc > 0.0f && sb > 0.0f) || (sc < 0.0f && sb < 0.0f)) continue;
            if (!nav_seg_hit(a, b, p, q)) continue;
            next = nb; break;
        }
        if (next < 0) return 0;                       /* wall, or numerically lost */
        if (flags && (flags(ctx, next) & 0x8000u)) return 0;
        prev = cur; cur = next;
    }
    return 0;
}

/* Move along the mesh from `from` (in triangle s) toward `to` in XZ, sliding
 * along walls (a wall edge keeps the motion's component along it) and
 * crossing into neighbours; the height is not touched. The result in *out,
 * its triangle returned (s when nothing moved). The game's mover does the same
 * walk every frame a character moves. */
static int32_t nav_walk(const nav_mesh *m, int32_t s, nav_v3 from, nav_v3 to, nav_v3 *out){
    nav_v3 cur = from, goal = to;
    int32_t t = s, prev = -1;
    for (int iter = 0; iter < 32; iter++) {
        float y;
        if (nav_d2xz(cur, goal) < 1e-10f) break;
        if (nav_contains(&m->t[t], goal, &y)) { cur = goal; break; }
        const nav_tri *tr = &m->t[t];
        int ek = -1; float best = 2.0f;
        for (int k = 0; k < 3; k++) {
            if (tr->nb[k] == prev && prev >= 0) continue;
            const nav_v3 p = tr->v[k], q = tr->v[(k + 1) % 3];
            const float sc = nav_cross(p, q, tr->c), sb = nav_cross(p, q, goal);
            if ((sc > 0.0f && sb > 0.0f) || (sc < 0.0f && sb < 0.0f)) continue;   /* goal on the inner side */
            /* parameter of the crossing along cur -> goal */
            const float s0 = nav_cross(p, q, cur), den = s0 - sb;
            const float u = den != 0.0f ? s0 / den : 0.0f;
            if (u < best) { best = u; ek = k; }
        }
        if (ek < 0) { cur = nav_closest_xz(tr, cur); break; }  /* numerically lost: stay inside */
        if (best < 0.0f) best = 0.0f; else if (best > 1.0f) best = 1.0f;
        const nav_v3 p = tr->v[ek], q = tr->v[(ek + 1) % 3];
        nav_v3 hit = { cur.x + (goal.x - cur.x) * best, cur.y, cur.z + (goal.z - cur.z) * best };
        const int32_t nb = tr->nb[ek];
        if (nb >= 0) { prev = t; t = nb; cur = hit; continue; }
        /* wall: keep the part of the remaining motion along the edge */
        const float ex = q.x - p.x, ez = q.z - p.z, l2 = ex * ex + ez * ez;
        if (l2 <= 0.0f) { cur = hit; break; }
        const float rx = goal.x - hit.x, rz = goal.z - hit.z, k = (rx * ex + rz * ez) / l2;
        /* step back inside by a hair so the next test starts in this triangle */
        const float ix = tr->c.x - hit.x, iz = tr->c.z - hit.z, il = sqrtf(ix * ix + iz * iz);
        if (il > 0.0f) { hit.x += ix / il * 1e-3f; hit.z += iz / il * 1e-3f; }
        cur = hit;
        goal.x = hit.x + ex * k * 0.9f; goal.z = hit.z + ez * k * 0.9f;
        prev = -1;
        if (fabsf(k) * sqrtf(l2) < 1e-4f) break;
    }
    out->x = cur.x; out->y = to.y; out->z = cur.z;
    return t;
}

/* ---- A* ---- */
static void nav_heap_push(nav_mesh *m, int32_t t, float f){
    int32_t i = m->heap_n++;
    while (i > 0) {
        const int32_t p = (i - 1) >> 1;
        if (m->heap_f[p] <= f) break;
        m->heap[i] = m->heap[p]; m->heap_f[i] = m->heap_f[p]; i = p;
    }
    m->heap[i] = t; m->heap_f[i] = f;
}
static int32_t nav_heap_pop(nav_mesh *m){
    const int32_t top = m->heap[0];
    const int32_t t = m->heap[--m->heap_n]; const float f = m->heap_f[m->heap_n];
    int32_t i = 0;
    for (;;) {
        int32_t c = 2 * i + 1;
        if (c >= m->heap_n) break;
        if (c + 1 < m->heap_n && m->heap_f[c + 1] < m->heap_f[c]) c++;
        if (m->heap_f[c] >= f) break;
        m->heap[i] = m->heap[c]; m->heap_f[i] = m->heap_f[c]; i = c;
    }
    m->heap[i] = t; m->heap_f[i] = f;
    return top;
}
/* Edge of triangle a that borders b, or -1. */
static int nav_edge_to(const nav_mesh *m, int32_t a, int32_t b){
    for (int k = 0; k < 3; k++) if (m->t[a].nb[k] == b) return k;
    return -1;
}

/* Corridor s..g into m->corr; returns its length (0 = unreachable). */
static int32_t nav_astar(nav_mesh *m, int32_t s, nav_v3 sp, int32_t gt, nav_v3 gp, float crowd, nav_flags_fn flags, void *ctx){
    if (++m->gen == 0) { memset(m->stamp, 0, sizeof(uint32_t) * (size_t)m->n); m->gen = 1; }
    const uint32_t open_mark = m->gen;
    /* a triangle's entry point is the midpoint of the portal it was entered by */
    m->heap_n = 0;
    m->g[s] = 0.0f; m->parent[s] = -1; m->stamp[s] = open_mark;
    nav_heap_push(m, s, nav_dist(sp, gp));
    int32_t found = 0; uint32_t expanded = 0;
    while (m->heap_n > 0 && expanded < NAV_MAX_EXPAND) {
        const int32_t t = nav_heap_pop(m);
        if (t == gt) { found = 1; break; }
        expanded++;
        nav_v3 entry = sp;
        if (m->parent[t] >= 0) {
            const int e = nav_edge_to(m, m->parent[t], t);
            if (e >= 0) entry = nav_mid(m->t[m->parent[t]].v[e], m->t[m->parent[t]].v[(e + 1) % 3]);
        }
        for (int k = 0; k < 3; k++) {
            const int32_t nb = m->t[t].nb[k];
            if (nb < 0 || nb == m->parent[t]) continue;
            const uint16_t fl = flags ? flags(ctx, nb) : 0;
            if (fl & 0x8000u) continue;
            const nav_v3 mid = nav_mid(m->t[t].v[k], m->t[t].v[(k + 1) % 3]);
            const float g = m->g[t] + nav_dist(entry, mid) + (float)(fl & 0x7FFFu) * crowd + (nb == gt ? nav_dist(mid, gp) : 0.0f);
            if (m->stamp[nb] == open_mark && m->g[nb] <= g) continue;
            m->stamp[nb] = open_mark; m->g[nb] = g; m->parent[nb] = t;
            nav_heap_push(m, nb, g + (nb == gt ? 0.0f : nav_dist(mid, gp)));
        }
    }
    m->expanded += expanded;
    if (!found) return 0;
    int32_t len = 0;
    for (int32_t t = gt; t >= 0 && len < m->n; t = m->parent[t]) m->corr[len++] = t;
    for (int32_t i = 0; i < len / 2; i++) { const int32_t x = m->corr[i]; m->corr[i] = m->corr[len - 1 - i]; m->corr[len - 1 - i] = x; }
    return len;
}

/* A corner is a wall's end: walk round it a body's width away, toward the
 * other end of the portal it bounds (at most 45% of the portal). */
#define NAV_CORNER_PAD 0.3f
static nav_v3 nav_pad(nav_v3 c, nav_v3 other){
    const float dx = other.x - c.x, dz = other.z - c.z, l = sqrtf(dx * dx + dz * dz);
    if (l <= 0.0f) return c;
    const float k = fminf(NAV_CORNER_PAD, 0.45f * l) / l;
    nav_v3 r = { c.x + dx * k, c.y + (other.y - c.y) * k, c.z + dz * k };
    return r;
}

/* Funnel over the corridor's portals. Portal endpoints are ordered (right,
 * left) as seen walking from the triangle into the next one; "left of" is
 * counter-clockwise in nav_cross terms. Writes corners (not the start) and the
 * goal into wp; returns the count. */
static int nav_funnel(const nav_mesh *m, const int32_t *corr, int32_t len, nav_v3 sp, nav_v3 gp, nav_v3 *wp, int max){
    int n = 0;
    nav_v3 apex = sp, L = sp, R = sp, Lo = sp, Ro = sp;   /* Lo/Ro: the other end of the portal L/R came from */
    int32_t ai = 0, li = 0, ri = 0;
    /* portal i (1..len-1) is between corr[i-1] and corr[i]; portal len is the goal */
    for (int32_t i = 1; i <= len && n < max - 1; i++) {
        nav_v3 pl, pr;
        if (i == len) { pl = gp; pr = gp; }
        else {
            const int e = nav_edge_to(m, corr[i - 1], corr[i]);
            if (e < 0) break;
            const nav_tri *t = &m->t[corr[i - 1]];
            const nav_v3 a = t->v[e], b = t->v[(e + 1) % 3];
            /* the inside of t (its centroid) is behind the portal */
            if (nav_cross(t->c, a, b) > 0.0f) { pr = a; pl = b; } else { pr = b; pl = a; }
            /* the apex on the portal itself (start on a shared edge, or a corner
             * at one of its ends): the portal does not narrow the view */
            const float l2 = nav_d2xz(a, b);
            const float s = l2 > 0.0f ? ((apex.x - a.x) * (b.x - a.x) + (apex.z - a.z) * (b.z - a.z)) / l2 : 0.0f;
            if (fabsf(nav_cross(a, b, apex)) <= 1e-4f * (l2 + 1e-6f) && s >= -1e-4f && s <= 1.0f + 1e-4f) continue;
        }
        /* right side: tighten when pr is left of (or on) R */
        if (nav_cross(apex, R, pr) >= 0.0f) {
            if ((apex.x == R.x && apex.z == R.z) || nav_cross(apex, L, pr) < 0.0f) { R = pr; Ro = pl; ri = i; }
            else {                                       /* crossed the left side: L is a corner */
                if (!n || wp[n - 1].x != L.x || wp[n - 1].z != L.z) wp[n++] = nav_pad(L, Lo);
                apex = L; ai = li;
                R = apex; L = apex; ri = ai; li = ai;
                i = ai; continue;
            }
        }
        /* left side: tighten when pl is right of (or on) L */
        if (nav_cross(apex, L, pl) <= 0.0f) {
            if ((apex.x == L.x && apex.z == L.z) || nav_cross(apex, R, pl) > 0.0f) { L = pl; Lo = pr; li = i; }
            else {
                if (!n || wp[n - 1].x != R.x || wp[n - 1].z != R.z) wp[n++] = nav_pad(R, Ro);
                apex = R; ai = ri;
                R = apex; L = apex; ri = ai; li = ai;
                i = ai; continue;
            }
        }
    }
    if (n == 0 || wp[n - 1].x != gp.x || wp[n - 1].z != gp.z) { if (n < max) wp[n++] = gp; else wp[max - 1] = gp; }
    return n;
}

/* Path from sp (in triangle s) to gp: corner waypoints ending at gp.
 * 0 = no path. */
static int nav_find_path(nav_mesh *m, int32_t s, nav_v3 sp, nav_v3 gp, float crowd,
                         nav_flags_fn flags, void *ctx, nav_v3 *wp, int max, int *straight){
    *straight = 0;
    if (s < 0 || s >= m->n) return 0;
    nav_v3 on;
    const int32_t gt = nav_locate(m, gp, 2.0f, &on);
    if (gt < 0) return 0;
    if (gt == s || nav_straight(m, s, sp, gp, flags, ctx)) { wp[0] = gp; *straight = 1; return 1; }
    const int32_t len = nav_astar(m, s, sp, gt, on, crowd, flags, ctx);
    if (!len) return 0;
    int n = nav_funnel(m, m->corr, len, sp, on, wp, max);
    /* The funnel is shortest inside the corridor; the corridor itself can
     * staircase across open floor. Drop a corner when the floor between its
     * neighbours is open in a straight line. */
    int out = 0;
    nav_v3 cur = sp; int32_t ct = s;
    for (int i = 0; i < n; ) {
        int j = n - 1;
        for (; j > i; j--) if (nav_straight(m, ct, cur, wp[j], flags, ctx)) break;
        cur = wp[j]; wp[out++] = cur;
        i = j + 1;
        if (i < n) {                                   /* the corner sits on an edge: start just past it */
            const float dx = wp[i].x - cur.x, dz = wp[i].z - cur.z, l = sqrtf(dx * dx + dz * dz);
            nav_v3 q = cur;
            if (l > 0.0f) { q.x += dx / l * 0.02f; q.z += dz / l * 0.02f; }
            ct = nav_locate(m, q, 0.0f, 0);
            if (ct < 0) { for (; i < n; i++) wp[out++] = wp[i]; break; }
            cur = q;
        }
    }
    n = out;
    wp[n - 1] = gp;                                    /* end at the real goal (may sit just off the mesh) */
    return n;
}
