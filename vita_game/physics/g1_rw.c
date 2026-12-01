/* Fable PX G1: small engine services around the physics (RenderWare-style
 * core: errors, matrix tolerances, plugin registries, rand, strings).
 *
 * Engine: word 08CF8634 = RwEngineInstance; module offsets: errors at word
 * 08D8AB58, matrix module at word 08D8AB60 (+4 flags, +12 tolerances), the
 * extension module at word 08D8AC0C (+8, +12, +16 callbacks); engine +280
 * free-list alloc, +284 free-list free.
 *   088FD98C rand(): seed (word 089F5D54)+88 = seed * 0x41C64E6D + 12345;
 *            v0 = seed & 0x7FFFFFFF.
 *   088FD2E0 copysignf(f12, f13).
 *   08990804 SetImmediateInputPointer: word 08CF8E50 = *a1; v0 = 1.
 *   089911E4 RwErrorSet(err): only when no error is pending (0, 0x80000000):
 *            code = err->code unless err->flags bit 31; v0 = err.
 *   0899129C _rwerror(code, ...): v0 = code (the varargs spill is local).
 *   08991844 / 089918C4 / 08991958: the orthogonality, normality and
 *            identity errors of a matrix (sums of squares, MIPS order).
 *   08991B54 RwMatrixGetTolerance(out): the three tolerances; v0 = 1.
 *   08991BDC RwMatrixOptimize(m, tol): flag bits from the three errors
 *            (bit 0 normal, bit 1 orthogonal, 0x20000 identity when both).
 *   08991088 ClassifyChunkTypeFlag(&type): v0 = the case of the original's
 *            jump table (089ECF88) for type 1..26, else 0.
 *   08995974 FindPluginOffsetById(reg, id): v0 = entry offset or -1.
 *   089967B0 CompareAsciiStringsIgnoringCase(a, b) (null: 0).
 * The allocating / callback-forwarding services are in g1_plugin.c. */
#include "g1_common.h"



uint32_t g1_rand(void)
{
    const uint32_t st = phys_r32(0x089F5D54u), s = phys_r32(st + 88) * 0x41C64E6Du + 12345u;
    phys_w32(st + 88, s);
    return s & 0x7FFFFFFFu;
}
PHYS_ENTRY(088FD98C)
{
    const uint32_t st = phys_r32(0x089F5D54u), old = phys_r32(st + 88);
    psp_mult(old, 0x41C64E6Du);   /* hi/lo as the original leaves them */
    PV0 = g1_rand();
    PA0 = st; PA1 = phys_r32(st + 88); PA2 = old;
}

PHYS_ENTRY(088FD2E0) { PF(0) = phys_float((phys_bits(PF(12)) & 0x7FFFFFFFu) | (phys_bits(PF(13)) & 0x80000000u)); }

PHYS_ENTRY(08990804) { phys_w32(0x08CF8E50u, phys_r32(PA1)); PV0 = 1; }

uint32_t g1_error_set(uint32_t err)
{
    const uint32_t e = g1_module(G1_MOD_ERROR);
    if (!phys_r32(e) && phys_r32(e + 4) == 0x80000000u) {
        phys_w32(e, (phys_r32(err + 4) & 0x80000000u) ? 0 : phys_r32(err));
        phys_w32(g1_module(G1_MOD_ERROR) + 4, phys_r32(err + 4));
    }
    return err;
}
PHYS_ENTRY(089911E4) { PV0 = g1_error_set(PA0); }
PHYS_ENTRY(0899129C) { PV0 = PA0; }

/* ---- matrix tolerances --------------------------------------------------- */
static float g1_sq3(const float *v) { return g1_add(g1_add(g1_mul(v[0], v[0]), g1_mul(v[1], v[1])), g1_mul(v[2], v[2])); }
static void g1_rows(uint32_t m, float r[4][3])
{
    const uint8_t *p = phys_map(m, 60);
    if (p) { for (int i = 0; i < 4; i++) for (int c = 0; c < 3; c++) r[i][c] = phys_ldf(p, 16u * (uint32_t)i + 4u * (uint32_t)c); return; }
    for (int i = 0; i < 4; i++) for (int c = 0; c < 3; c++) r[i][c] = phys_rf(m + 16u * (uint32_t)i + 4u * (uint32_t)c);
}
static float g1_dot3(const float *a, const float *b) { return g1_add(g1_add(g1_mul(a[0], b[0]), g1_mul(a[1], b[1])), g1_mul(a[2], b[2])); }

/* 08991844: (u.t)^2 + (t.r)^2 + (r.u)^2 */
float g1_matrix_ortho_error(uint32_t m)
{
    float r[4][3]; g1_rows(m, r);
    const float ut = g1_dot3(r[1], r[2]), tr = g1_dot3(r[2], r[0]), ru = g1_dot3(r[0], r[1]);
    return g1_add(g1_add(g1_mul(ut, ut), g1_mul(tr, tr)), g1_mul(ru, ru));
}
PHYS_ENTRY(08991844) { PF(0) = g1_matrix_ortho_error(PA0); PF(1) = g1_mul(phys_rf(PA0 + 24), phys_rf(PA0 + 40)); }   /* f1 as left */

/* 089918C4: sum of (|axis|^2 - 1)^2 */
float g1_matrix_normal_error(uint32_t m)
{
    float r[4][3]; g1_rows(m, r);
    const float one = g1_k(0x3F800000u);
    const float a = g1_sub(g1_sq3(r[0]), one), b = g1_sub(g1_sq3(r[1]), one), c = g1_sub(g1_sq3(r[2]), one);
    return g1_add(g1_add(g1_mul(a, a), g1_mul(b, b)), g1_mul(c, c));
}
PHYS_ENTRY(089918C4) { PF(0) = g1_matrix_normal_error(PA0); }

/* 08991958: squared distance of the 12 entries from the identity */
float g1_matrix_identity_error(uint32_t m)
{
    float r[4][3]; g1_rows(m, r);
    const float one = g1_k(0x3F800000u);
    const float x = g1_sub(r[0][0], one), y = g1_sub(r[1][1], one), z = g1_sub(r[2][2], one);
    const float er = g1_add(g1_add(g1_mul(x, x), g1_mul(r[0][1], r[0][1])), g1_mul(r[0][2], r[0][2]));
    const float eu = g1_add(g1_add(g1_mul(r[1][0], r[1][0]), g1_mul(y, y)), g1_mul(r[1][2], r[1][2]));
    const float et = g1_add(g1_add(g1_mul(r[2][0], r[2][0]), g1_mul(r[2][1], r[2][1])), g1_mul(z, z));
    const float ep = g1_add(g1_add(g1_mul(r[3][0], r[3][0]), g1_mul(r[3][1], r[3][1])), g1_mul(r[3][2], r[3][2]));
    return g1_add(g1_add(g1_add(er, eu), et), ep);
}
PHYS_ENTRY(08991958) { PF(0) = g1_matrix_identity_error(PA0); PF(1) = phys_rf(PA0 + 48); }

uint32_t g1_matrix_get_tolerance(uint32_t o)
{
    const uint32_t t = g1_module(G1_MOD_MATRIX) + 12u;
    phys_w32(o, phys_r32(t)); phys_w32(o + 4, phys_r32(t + 4)); phys_w32(o + 8, phys_r32(t + 8));
    return 1;
}
PHYS_ENTRY(08991B54) { PV0 = g1_matrix_get_tolerance(PA0); }

PHYS_ENTRY(08991BDC)
{
    const uint32_t m = PA0, tol = PA1 ? PA1 : g1_module(G1_MOD_MATRIX) + 12u;
    phys_stack_push(32);
    float e = g1_matrix_normal_error(m);
    const int normal = !(phys_rf(tol) < e);
    e = g1_matrix_ortho_error(m);
    const int ortho = !(phys_rf(tol + 4) < e);
    int ident = 0;
    if (normal && ortho) { e = g1_matrix_identity_error(m); ident = !(phys_rf(tol + 8) < e); }
    phys_stack_pop(32);
    uint32_t fl = phys_r32(m + G1_M_FLAGS);
    fl = normal ? fl | 1u : fl & ~1u;
    fl = ortho ? fl | 2u : fl & ~2u;
    fl = ident ? fl | G1_MF_IDENTITY : fl & ~G1_MF_IDENTITY;
    phys_w32(m + G1_M_FLAGS, fl);
    PF(0) = e; PF(1) = ident || (normal && ortho) ? phys_rf(m + 48) : g1_mul(phys_rf(m + 24), phys_rf(m + 40));
    PV0 = m;
}



/* ---- streams, plugins ------------------------------------------------------ */
uint32_t g1_chunk_type_flag(uint32_t ptype)
{
    const uint32_t t = phys_r32(ptype) - 1u;
    if (t >= 26u) return 0;
    /* the jump table's case labels and the value each returns */
    switch (phys_r32(0x089ECF88u + 4u * t)) {
    case 0x089910CCu: case 0x089910D4u: case 0x089910DCu: case 0x089910E4u: case 0x089910ECu: case 0x089910F4u:
    case 0x089910FCu: case 0x0899110Cu: case 0x08991114u: case 0x0899111Cu: case 0x08991124u: case 0x08991134u:
    case 0x0899113Cu: return 1;
    case 0x089910B4u: case 0x089910BCu: case 0x089910C4u: case 0x08991104u: case 0x0899112Cu: case 0x08991144u:
        return 0;
    default: psp_unimplemented(0x08991088u, "g1: unknown chunk-type jump target"); return 0;
    }
}
PHYS_ENTRY(08991088) { PV0 = g1_chunk_type_flag(PA0); }

PHYS_ENTRY(08995974)
{
    for (uint32_t e = phys_r32(PA0 + 16); e; e = phys_r32(e + 48))
        if (phys_r32(e + 8) == PA1) { PV0 = phys_r32(e); return; }
    PV0 = 0xFFFFFFFFu;
}





static inline int32_t g1_lower(int32_t c) { return c >= 65 && c < 91 ? (int32_t)(int8_t)(c + 32) : c; }
PHYS_ENTRY(089967B0)
{
    uint32_t a = PA0, b = PA1;
    if (!a || !b) { PV0 = 0; return; }
    for (;;) {
        const int32_t x = g1_lower((int8_t)phys_r8(a)), y = g1_lower((int8_t)phys_r8(b));
        if (x != y) { PV0 = (uint32_t)(x - y); return; }
        a++; b++;
        if (!x || !y) { PV0 = 0; return; }
    }
}

