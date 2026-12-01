/* s4b: Vita world-collision queries (segment test, ground probe, line of sight).
 *
 * The level's collision mesh is the game's asset: a vertex array, a triangle
 * array (three vertex indices + a plane index), a plane array, per-triangle
 * surface bytes and a BSP over the triangles. It is imported once per level
 * into host arrays: one record per triangle with its three corners, plane and
 * surface (32-byte aligned, the hot test reads one record), plus a uniform
 * grid over the ground plane (XZ) whose cells list the triangles touching
 * them. The BSP is read once to enumerate the triangles; queries never touch
 * guest memory except the caller's in/out records.
 *
 * The query is a segment against the mesh: the nearest triangle whose plane
 * the segment crosses (or ends within 0.1 of) at a point inside the triangle's
 * edges. Callers: the character controller's movement test and its ground
 * probe (3 units down, ground when normal.y > 0.6), the AI director's line of
 * sight, script/trigger and camera queries. Hit record (the game's layout,
 * the callers read it): +0 point, +0x0C triangle, +0x10 plane (n, d),
 * +0x20/+0x24 surface bytes.
 *
 * Entry: 0892DA48 (a0 world, a1 from, a2 to, a3 hit record or 0; v0 = hit).
 * The import key is the world's array addresses plus a snapshot of the first
 * 64 bytes of the vertex, triangle and node arrays; a reloaded level rebuilds. SHO_WCOL_NATIVE=0 at run time
 * (or build time) runs the game's query. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include <psprecomp/mem.h>
#include <psp2/kernel/processmgr.h>

typedef struct {
    float a[3], b[3], c[3];
    float n[3], d;
    uint32_t tri;          /* the game's triangle index (reported in the hit) */
    uint8_t s0, s1, pad[2];
    float pad2[3];
} wcol_tri;                /* 64 bytes */

typedef struct {
    uint32_t key[8];
    uint8_t snap[3][64];   /* first bytes of vertex, triangle and node arrays at import */
    int ready;
    wcol_tri *tris; uint32_t ntris;
    float x0, z0, inv, cell; int gx, gz;
    uint32_t *cell_start, *cell_list;   /* CSR: cell i lists cell_list[cell_start[i] .. cell_start[i+1]) */
} wcol_world;

static wcol_world wcol;
static int wcol_enabled = -1;
uint64_t sho_wcol_guest_calls[2];   /* guest entries of 0892D318 / 0892D7E0 (the game's leaf/split walk) */
static struct { uint64_t calls, hits, fallback, rebuilds, tested, us; } wcol_st;

static void wcol_free(void){
    free(wcol.tris); free(wcol.cell_start); free(wcol.cell_list);
    memset(&wcol, 0, sizeof wcol);
}

/* Enumerate the triangles the BSP references (the game stores no count). */
static int wcol_collect(uint32_t W, uint8_t **seen_out, uint32_t *max_out){
    const uint32_t nodes = psp_read32(W + 0x10u), lists = psp_read32(W + 0x14u);
    uint32_t cap = 1u << 16, n = 0;
    uint8_t *seen = calloc(1u << 16, 1);          /* triangle indices are 16-bit */
    uint16_t *stack = malloc(sizeof(uint16_t) * 65536u);
    uint8_t *visited = calloc(1u << 16, 1);
    if (!seen || !stack || !visited) { free(seen); free(stack); free(visited); return 0; }
    uint32_t sp = 0, maxt = 0;
    stack[sp++] = 0;
    while (sp) {
        const uint16_t node = stack[--sp];
        if (visited[node]) continue;
        visited[node] = 1;
        const uint32_t na = nodes + (uint32_t)node * 8u;
        for (int side = 0; side < 2; side++) {
            const uint32_t count = psp_read8(na + 2u + (uint32_t)side);
            const uint32_t idx = psp_read16(na + 4u + 2u * (uint32_t)side);
            if (count == 0) { if (idx && sp < 65535u) stack[sp++] = (uint16_t)idx; continue; }
            if (count == 1) { seen[idx] = 1; if (idx > maxt) maxt = idx; n++; continue; }
            for (uint32_t k = 0; k < count; k++) {
                const uint32_t t = psp_read16(lists + (idx + k) * 2u);
                seen[t] = 1; if (t > maxt) maxt = t; n++;
            }
        }
    }
    free(stack); free(visited);
    (void)cap;
    *seen_out = seen; *max_out = maxt;
    return n > 0;
}

static int wcol_import(uint32_t W){
    wcol_free();
    uint8_t *seen; uint32_t maxt;
    if (!wcol_collect(W, &seen, &maxt)) return 0;
    const uint32_t verts = psp_read32(W), tris = psp_read32(W + 4u), surf = psp_read32(W + 8u),
                   planes = psp_read32(W + 0xCu), split = psp_read32(W + 0x18u);
    uint32_t n = 0;
    for (uint32_t t = 0; t <= maxt; t++) n += seen[t];
    wcol.tris = memalign(64, sizeof(wcol_tri) * n);
    if (!wcol.tris) { free(seen); return 0; }
    float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
    uint32_t k = 0;
    for (uint32_t t = 0; t <= maxt; t++) {
        if (!seen[t]) continue;
        wcol_tri *r = &wcol.tris[k++];
        const uint32_t ta = tris + t * 8u;
        const uint32_t vi[3] = { psp_read16(ta), psp_read16(ta + 2u), psp_read16(ta + 4u) };
        float *dst[3] = { r->a, r->b, r->c };
        for (int j = 0; j < 3; j++) {
            const uint32_t va = verts + vi[j] * 16u;
            dst[j][0] = psp_read_f32(va); dst[j][1] = psp_read_f32(va + 4u); dst[j][2] = psp_read_f32(va + 8u);
            if (dst[j][0] < lo[0]) lo[0] = dst[j][0]; if (dst[j][0] > hi[0]) hi[0] = dst[j][0];
            if (dst[j][2] < lo[1]) lo[1] = dst[j][2]; if (dst[j][2] > hi[1]) hi[1] = dst[j][2];
        }
        const uint32_t pa = planes + (psp_read16(ta + 6u) & 0x1FFFu) * 16u;
        r->n[0] = psp_read_f32(pa); r->n[1] = psp_read_f32(pa + 4u); r->n[2] = psp_read_f32(pa + 8u); r->d = psp_read_f32(pa + 12u);
        r->tri = t;
        const uint32_t sa = (int32_t)t < (int32_t)split ? verts + t * 16u + 0xCu : surf + (t - split) * 2u;
        r->s0 = psp_read8(sa); r->s1 = psp_read8(sa + 1u);
    }
    free(seen);
    wcol.ntris = n;
    /* Grid: about 4 triangles per cell on average, at most 256 x 256. */
    const float w = hi[0] - lo[0] + 0.2f, h = hi[1] - lo[1] + 0.2f;
    float cell = sqrtf(w * h * 4.0f / (float)(n ? n : 1));
    if (cell < 0.5f) cell = 0.5f;
    if (w / cell > 256.0f) cell = w / 256.0f;
    if (h / cell > 256.0f) cell = h / 256.0f;
    wcol.cell = cell; wcol.inv = 1.0f / cell;
    wcol.x0 = lo[0] - 0.1f; wcol.z0 = lo[1] - 0.1f;
    wcol.gx = (int)(w * wcol.inv) + 1; wcol.gz = (int)(h * wcol.inv) + 1;
    const uint32_t cells = (uint32_t)(wcol.gx * wcol.gz);
    wcol.cell_start = calloc(cells + 1u, sizeof(uint32_t));
    if (!wcol.cell_start) return 0;
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t i = 0; i < n; i++) {
            const wcol_tri *r = &wcol.tris[i];
            const float mnx = fminf(r->a[0], fminf(r->b[0], r->c[0])) - 0.1f, mxx = fmaxf(r->a[0], fmaxf(r->b[0], r->c[0])) + 0.1f;
            const float mnz = fminf(r->a[2], fminf(r->b[2], r->c[2])) - 0.1f, mxz = fmaxf(r->a[2], fmaxf(r->b[2], r->c[2])) + 0.1f;
            int cx0 = (int)((mnx - wcol.x0) * wcol.inv), cx1 = (int)((mxx - wcol.x0) * wcol.inv);
            int cz0 = (int)((mnz - wcol.z0) * wcol.inv), cz1 = (int)((mxz - wcol.z0) * wcol.inv);
            if (cx0 < 0) cx0 = 0; if (cz0 < 0) cz0 = 0;
            if (cx1 >= wcol.gx) cx1 = wcol.gx - 1; if (cz1 >= wcol.gz) cz1 = wcol.gz - 1;
            for (int z = cz0; z <= cz1; z++) for (int x = cx0; x <= cx1; x++) {
                const uint32_t c = (uint32_t)(z * wcol.gx + x);
                if (pass == 0) wcol.cell_start[c + 1u]++;
                else wcol.cell_list[wcol.cell_start[c]++] = i;
            }
        }
        if (pass == 0) {
            for (uint32_t c = 0; c < cells; c++) wcol.cell_start[c + 1u] += wcol.cell_start[c];
            wcol.cell_list = malloc(sizeof(uint32_t) * (wcol.cell_start[cells] ? wcol.cell_start[cells] : 1u));
            if (!wcol.cell_list) return 0;
        } else {
            for (uint32_t c = cells; c > 0; c--) wcol.cell_start[c] = wcol.cell_start[c - 1u];
            wcol.cell_start[0] = 0;
        }
    }
    wcol_st.rebuilds++;
    fprintf(stderr, "WCOL import world=%08X tris=%u grid=%dx%d cell=%.2f refs=%u\n", (unsigned)W, (unsigned)n,
            wcol.gx, wcol.gz, (double)cell, (unsigned)wcol.cell_start[cells]);
    return 1;
}

static void wcol_snap(const uint32_t key[8], uint8_t s[3][64]){
    const uint32_t a[3] = { key[1], key[2], key[5] };
    for (int i = 0; i < 3; i++) psp_mem_read_block(s[i], a[i], 64);
}
static int wcol_current(uint32_t W){
    uint32_t key[8] = { W };
    for (int i = 0; i < 7; i++) key[i + 1] = psp_read32(W + 4u * (uint32_t)i);
    uint8_t s[3][64];
    wcol_snap(key, s);
    if (wcol.ready && !memcmp(key, wcol.key, sizeof key) && !memcmp(s, wcol.snap, sizeof s)) return 1;
    wcol.ready = 0;
    if (!key[1] || !key[2] || !key[4] || !key[5]) return 0;
    if (!wcol_import(W)) { wcol_free(); return 0; }
    memcpy(wcol.key, key, sizeof key);
    memcpy(wcol.snap, s, sizeof s);
    wcol.ready = 1;
    return 1;
}

/* Segment p0 -> p1; nearest accepted crossing, parameter t (< 1.1). */
static const wcol_tri *wcol_segment(const float p0[3], const float p1[3], float hit[3]){
    const float dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
    float mnx = fminf(p0[0], p1[0]) - 0.1f, mxx = fmaxf(p0[0], p1[0]) + 0.1f;
    float mnz = fminf(p0[2], p1[2]) - 0.1f, mxz = fmaxf(p0[2], p1[2]) + 0.1f;
    int cx0 = (int)floorf((mnx - wcol.x0) * wcol.inv), cx1 = (int)floorf((mxx - wcol.x0) * wcol.inv);
    int cz0 = (int)floorf((mnz - wcol.z0) * wcol.inv), cz1 = (int)floorf((mxz - wcol.z0) * wcol.inv);
    if (cx0 < 0) cx0 = 0; if (cz0 < 0) cz0 = 0;
    if (cx1 >= wcol.gx) cx1 = wcol.gx - 1; if (cz1 >= wcol.gz) cz1 = wcol.gz - 1;
    const wcol_tri *best = 0;
    float best_t = 1.1f;
    uint64_t tested = 0;
    for (int z = cz0; z <= cz1; z++) for (int x = cx0; x <= cx1; x++) {
        /* Long segments: skip cells the segment's XZ line misses by more than a cell. */
        const uint32_t c = (uint32_t)(z * wcol.gx + x);
        const uint32_t e = wcol.cell_start[c + 1u];
        for (uint32_t i = wcol.cell_start[c]; i < e; i++) {
            const wcol_tri *r = &wcol.tris[wcol.cell_list[i]];
            tested++;
            const float d0 = r->n[0] * p0[0] + r->n[1] * p0[1] + r->n[2] * p0[2] + r->d;
            const float d1 = r->n[0] * p1[0] + r->n[1] * p1[1] + r->n[2] * p1[2] + r->d;
            const int crosses = (d0 >= 0.0f && d1 < 0.0f) || (d0 < 0.0f && d1 > 0.0f) || d0 * d0 < 0.01f || d1 * d1 < 0.01f;
            if (!crosses) continue;
            const float den = d1 - d0;
            if (den == 0.0f) continue;
            const float t = -d0 / den;
            if (!(t < best_t)) continue;
            const float q[3] = { p0[0] + dx * t, p0[1] + dy * t, p0[2] + dz * t };
            /* inside: on the inner side of all three edges (edge x normal) */
            const float *v[3] = { r->a, r->b, r->c };
            int inside = 1;
            for (int k = 0; k < 3 && inside; k++) {
                const float *a = v[k], *b = v[(k + 1) % 3];
                const float ex = b[0] - a[0], ey = b[1] - a[1], ez = b[2] - a[2];
                const float cx = ey * r->n[2] - ez * r->n[1], cy = ez * r->n[0] - ex * r->n[2], cz = ex * r->n[1] - ey * r->n[0];
                inside = (q[0] - a[0]) * cx + (q[1] - a[1]) * cy + (q[2] - a[2]) * cz > 0.0f;
            }
            if (!inside) continue;
            best = r; best_t = t; hit[0] = q[0]; hit[1] = q[1]; hit[2] = q[2];
        }
    }
    wcol_st.tested += tested;
    return best;
}

static volatile int wcol_lock;
uint64_t sho_wcol_host_calls;   /* s4c: queries from host callers (character controller) */

/* s4c: the same query for host callers (the native character controller):
 * 1 hit (point, plane normal), 0 none, -1 when the world cannot be answered
 * here (switched off, no level mesh) and the caller uses the game's query. */
int sho_wcol_segment_host(uint32_t W, const float p0[3], const float p1[3], float hit[3], float n[3]){
    if (wcol_enabled < 0) { const char *e = getenv("SHO_WCOL_NATIVE"); wcol_enabled = !(e && e[0] == '0'); }
    if (!wcol_enabled || !W) return -1;
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    while (__sync_lock_test_and_set(&wcol_lock, 1)) { }
    if (!wcol_current(W)) { wcol_st.fallback++; __sync_lock_release(&wcol_lock); return -1; }
    wcol_st.calls++; sho_wcol_host_calls++;
    const wcol_tri *r = wcol_segment(p0, p1, hit);
    if (r) { n[0] = r->n[0]; n[1] = r->n[1]; n[2] = r->n[2]; wcol_st.hits++; }
    __sync_lock_release(&wcol_lock);
    wcol_st.us += sceKernelGetProcessTimeWide() - t0;
    return r != 0;
}

/* Wrapper entry for 0892DA48. 1 = answered here (v0 set), 0 = run the game's query. */
static int sho_wcol_query(void){
    if (wcol_enabled < 0) { const char *e = getenv("SHO_WCOL_NATIVE"); wcol_enabled = !(e && e[0] == '0'); }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    {   static uint64_t next;
        if (t0 >= next) {
            next = t0 + 10000000u;
            fprintf(stderr, "PERF WCOL on=%d calls=%llu hits=%llu fallback=%llu rebuilds=%llu tris=%u tested=%llu us=%llu guest_leaf=%llu guest_split=%llu host=%llu\n",
                    wcol_enabled, (unsigned long long)wcol_st.calls, (unsigned long long)wcol_st.hits, (unsigned long long)wcol_st.fallback,
                    (unsigned long long)wcol_st.rebuilds, (unsigned)wcol.ntris, (unsigned long long)wcol_st.tested, (unsigned long long)wcol_st.us,
                    (unsigned long long)sho_wcol_guest_calls[0], (unsigned long long)sho_wcol_guest_calls[1], (unsigned long long)sho_wcol_host_calls);
        } }
    if (!wcol_enabled) return 0;
    const uint32_t W = r_a0, from = r_a1, to = r_a2, out = r_a3;
    while (__sync_lock_test_and_set(&wcol_lock, 1)) { }
    if (!W || !wcol_current(W)) { wcol_st.fallback++; __sync_lock_release(&wcol_lock); return 0; }
    wcol_st.calls++;
    psp_write32(W + 0x30u, out);                     /* the game keeps the last record pointer there */
    const float p0[3] = { psp_read_f32(from), psp_read_f32(from + 4u), psp_read_f32(from + 8u) };
    const float p1[3] = { psp_read_f32(to), psp_read_f32(to + 4u), psp_read_f32(to + 8u) };
    float q[3];
    const wcol_tri *r = wcol_segment(p0, p1, q);
    if (r && out) {
        psp_write_f32(out, q[0]); psp_write_f32(out + 4u, q[1]); psp_write_f32(out + 8u, q[2]);
        psp_write32(out + 0xCu, r->tri);
        psp_write_f32(out + 0x10u, r->n[0]); psp_write_f32(out + 0x14u, r->n[1]); psp_write_f32(out + 0x18u, r->n[2]);
        psp_write_f32(out + 0x1Cu, r->d);
        psp_write32(out + 0x20u, r->s0); psp_write32(out + 0x24u, r->s1);
    }
    if (r) wcol_st.hits++;
    __sync_lock_release(&wcol_lock);
    r_v0 = r ? 1u : 0u;
    wcol_st.us += sceKernelGetProcessTimeWide() - t0;
    return 1;
}

/* s5: line of sight for the AI director (sho_monster_io.h): the current
 * level's collision world, segment from -> to; 1 = nothing in between. The
 * game's own LOS (088AA18C) asks 0892DA48 with the same world. No world or
 * no mesh: clear (the game would not have one to block either). */
uint64_t sho_wcol_los_calls, sho_wcol_los_blocked;
int sho_world_segment_clear(sho_v3 from, sho_v3 to){
    const uint32_t level = psp_read32(0x089EF088u), zone = level ? psp_read32(level + 0xCu) : 0;
    const uint32_t W = zone ? psp_read32(zone + 0x78u) : 0;
    if (!W) return 1;
    const float p0[3] = { from.x, from.y, from.z }, p1[3] = { to.x, to.y, to.z };
    float q[3], n[3];
    const int clear = sho_wcol_segment_host(W, p0, p1, q, n) != 1;   /* -1 (no mesh here): clear */
    sho_wcol_los_calls++;
    if (!clear) sho_wcol_los_blocked++;
    return clear;
}
