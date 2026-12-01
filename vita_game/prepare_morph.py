"""P31 (Claude, 2026-10-30): native morph-target blend, 089487AC.

Cutscene characters animate their faces with morph targets. For every target
whose weight changed since the last frame (weights: atom + [08CF7FE0], last
applied: the table at geometry + [08CF7FD8]), the game locks the geometry
(0895C54C), adds (new - old) x the target's deltas to positions (flag 2),
normals (0x10) and texture coordinates (4) and moves the prelit colours from
the old to the new weight (8), all through a run-length list (byte: bit 7
set = that many changed vertices follow, else that many are skipped), then
unlocks (0895C9A0) and finally calls the atom's next render callback.
P29 measured it only in cutscenes: 2.8 ms a call, 3.2 ms a frame in the
Kauffman scene. Same steps here in C over the arrays in place; the lock,
unlock and the callback stay the game's own calls."""

OLD = 'void psp_func_089487AC(void) { psp_body_089487AC(0x089487ACu); }'
NEW = r'''
#include <string.h>
uint64_t sho_morph_calls, sho_morph_targets;
/* One run-length list: the number of destination and source entries it spans. */
static void sho_morph_span(const uint8_t *rle, uint32_t len, uint32_t *dst, uint32_t *src){
    uint32_t d = 0, s = 0;
    for (uint32_t i = 0; i < len; i++) { const uint32_t n = rle[i] & 0x7Fu; d += n; if (rle[i] & 0x80u) s += n; }
    *dst = d; *src = s;
}
/* dst[k] += f * src[j] over `comps` floats per entry, for the changed runs. */
static void sho_morph_add(uint32_t dst, uint32_t src, const uint8_t *rle, uint32_t len, float f, unsigned comps){
    uint32_t nd, ns; sho_morph_span(rle, len, &nd, &ns);
    if (!nd || !ns) return;
    float *d = (float *)psp_mem_ptr(dst, nd * comps * 4u);
    const float *s = (const float *)psp_mem_read_ptr(src, ns * comps * 4u);
    if (!d || !s) return;
    uint32_t di = 0, si = 0;
    for (uint32_t i = 0; i < len; i++) {
        const uint32_t n = rle[i] & 0x7Fu;
        if (!(rle[i] & 0x80u)) { di += n; continue; }
        for (uint32_t k = 0; k < n; k++, di++, si++)
            for (unsigned c = 0; c < comps; c++) { const float t = f * s[si * comps + c]; d[di * comps + c] = d[di * comps + c] + t; }
    }
    psp_mem_mark_write(dst, nd * comps * 4u);
}
/* Prelit colours: each byte loses old x delta and gains new x delta, wrapping. */
static void sho_morph_rgba(uint32_t dst, uint32_t src, const uint8_t *rle, uint32_t len, float old, float now){
    uint32_t nd, ns; sho_morph_span(rle, len, &nd, &ns);
    if (!nd || !ns) return;
    uint8_t *d = (uint8_t *)psp_mem_ptr(dst, nd * 4u);
    const uint8_t *s = (const uint8_t *)psp_mem_read_ptr(src, ns * 4u);
    if (!d || !s) return;
    uint32_t di = 0, si = 0;
    for (uint32_t i = 0; i < len; i++) {
        const uint32_t n = rle[i] & 0x7Fu;
        if (!(rle[i] & 0x80u)) { di += n; continue; }
        for (uint32_t k = 0; k < n; k++, di++, si++) {
            uint8_t *c = d + di * 4u; const uint8_t *v = s + si * 4u;
            for (int j = 3; j >= 0; j--) c[j] = (uint8_t)(c[j] - (uint8_t)(int)(old * (float)v[j]));
            for (int j = 3; j >= 0; j--) c[j] = (uint8_t)(c[j] + (uint8_t)(int)(now * (float)v[j]));
        }
    }
    psp_mem_mark_write(dst, nd * 4u);
}
static float sho_morph_f(uint32_t a){ const uint32_t v = psp_read32(a); float f; memcpy(&f, &v, 4); return f; }
void psp_func_089487AC(void) {   /* P31: see prepare_morph.py */
    PSP_ENTER(0x089487ACu);
    const uint32_t atom = r_a0, ra = r_ra;
    const uint32_t geom = psp_read32(atom + 0x18u);
    const uint32_t mt = psp_read32(geom + psp_read32(0x08CF7FD8u));
    const uint32_t pw = atom + psp_read32(0x08CF7FE0u);
    if (mt && psp_read32(pw)) {
        const uint32_t ms = psp_read32(geom + 0x5Cu);
        const uint32_t pos = psp_read32(ms + 0x14u), nrm = psp_read32(ms + 0x18u);
        const uint32_t col = psp_read32(geom + 0x30u), uv = psp_read32(geom + 0x34u);
        for (uint32_t i = 0; i < psp_read32(mt); i++) {
            const uint32_t wa = psp_read32(pw) + 4u * i, oa = psp_read32(mt + 8u) + 4u * i;
            float w = sho_morph_f(wa);
            const float old = sho_morph_f(oa);
            if (w != old) {
                const float f = w - old;
                const uint32_t rec = psp_read32(mt + 4u) + 0x40u * i;
                const uint32_t dp = psp_read32(rec + 0x20u), dn = psp_read32(rec + 0x24u), dc = psp_read32(rec + 0x28u), du = psp_read32(rec + 0x2Cu);
                r_a0 = geom; r_a1 = psp_read32(rec + 0x0Cu); r_ra = 0x08948884u; psp_func_0895C54C();   /* lock */
                const uint32_t flags = psp_read32(rec + 0x08u), len = psp_read32(rec + 0x14u);
                const uint8_t *rle = len ? (const uint8_t *)psp_mem_read_ptr(psp_read32(rec + 0x10u), len) : NULL;
                if (rle) {
                    if (flags & 2u) sho_morph_add(pos, dp, rle, len, f, 3);
                    if (flags & 0x10u) sho_morph_add(nrm, dn, rle, len, f, 3);
                    if (flags & 8u) sho_morph_rgba(col, dc, rle, len, old, w);
                    if (flags & 4u) sho_morph_add(uv, du, rle, len, f, 2);
                }
                r_a0 = geom; r_ra = 0x08948D9Cu; psp_func_0895C9A0();   /* unlock */
                w = sho_morph_f(psp_read32(pw) + 4u * i);
                sho_morph_targets++;
            }
            uint32_t wb; memcpy(&wb, &w, 4); psp_write32(oa, wb);
        }
    }
    sho_morph_calls++;
    r_a0 = atom; r_ra = 0x08948DF0u;
    psp_dispatch(psp_read32(pw + 8u));
    r_ra = ra; r_v0 = atom;
}
'''


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    return source.replace(OLD, NEW)
