/* Fable PX G1: immediate-mode 3D submission (RwIm3D end-of-transform /
 * render-primitive path), 08990874 SubmitVertexRecordsWithOptionalLocalTransform.
 *
 * State: word 08CF8E50 -> {u16 count +0, vertices +4 (36 bytes each), ...,
 * +12: {+4 local transform or 0, +36 primitive type 1..5, +40 indices or 0,
 * +44 index count}}.
 *   With a local transform whose identity bit (0x20000) is clear: push the
 *   world matrix (0898A1E8), load it as the GE model matrix (0898A92C with
 *   the matrix widened to 4x4, w column 0,0,0,1, on the stack); without one:
 *   an identity translated by 0 (0899324C mode 0 from 08D8B580) instead.
 *   Then the GE state calls (0898A534, 0897E100, 08982594(1), 0898260C(0)),
 *   a display-list buffer (08982BC0) for the vertices (+ indices, copied),
 *   the vertices copied as they are with a transform, else fields 0, 4, 8
 *   and position (24..32) minus the camera origin at 08D8B580; the draw
 *   (08982E6C with the GE primitive of table 08D8AB34, vertex type 0x1FF or
 *   0x11FF indexed); pop the world matrix (0898A8EC) when pushed. v0 = 1.
 * The 4x4 widening goes through the VFPU registers M0 as the original does
 * (lv.q v0..v3, vidt C030 (w lane), sv.q): the GE loader that follows is
 * guest code, so its register view is kept. Not on the shadow route
 * (no calls there): ported, review-only (STATUS_g1.md). */
#include "g1_common.h"

void psp_func_0898A1E8(void), psp_func_0898A92C(void), psp_func_0898A534(void), psp_func_0897E100(void),
     psp_func_08982594(void), psp_func_0898260C(void), psp_func_08982BC0(void), psp_func_088DB4A0(void),
     psp_func_08982E6C(void), psp_func_0898A8EC(void), psp_func_0899129C(void), psp_func_089911E4(void);

#define G1_IM3D 0x08CF8E50u
#define G1_IM3D_ORIGIN 0x08D8B578u

/* M0 rows = the 4 quads at src (16-aligned as lv.q), w lanes 0,0,0,1 (vidt
 * of column 3), then stored at dst (sv.q). */
static void g1_widen_matrix(uint32_t src, uint32_t dst)
{
    src &= ~15u; dst &= ~15u;
    const uint8_t *sp = phys_map(src, 64); uint8_t *dp = phys_map(dst, 64);
    for (int r = 0; r < 4; r++) {
        int l[4]; psp_vfpu_regs((uint32_t)r, 4, l);
        for (int i = 0; i < 4; i++) psp_cpu.v[l[i]] = sp ? phys_ldf(sp, 16u * (uint32_t)r + 4u * (uint32_t)i) : phys_rf(src + 16u * (uint32_t)r + 4u * (uint32_t)i);
        psp_cpu.v[l[3]] = r == 3 ? 1.0f : 0.0f;
    }
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
    for (int r = 0; r < 4; r++) {
        int l[4]; psp_vfpu_regs((uint32_t)r, 4, l);
        for (int i = 0; i < 4; i++) {
            if (dp) phys_stf(dp, 16u * (uint32_t)r + 4u * (uint32_t)i, psp_cpu.v[l[i]]);
            else phys_wf(dst + 16u * (uint32_t)r + 4u * (uint32_t)i, psp_cpu.v[l[i]]);
        }
    }
    if (dp) phys_dirty(dst, 64);
}

PHYS_ENTRY(08990874)
{
    const uint32_t sp = phys_stack_push(256);
    const uint32_t g = phys_r32(G1_IM3D) + 12u;
    const uint32_t ltm = phys_r32(g + 4);
    int pushed;
    if (!ltm) {
        g1_matrix_translate(sp, G1_IM3D_ORIGIN + 8u, 0);
        pushed = 1;
        G1_CALL(0898A1E8, 0x0899093Cu);
        g1_widen_matrix(sp, sp + 144u);
        PA0 = sp + 144u; G1_CALL(0898A92C, 0x0899096Cu);
    } else {
        pushed = !(phys_r32(ltm + 12) & G1_MF_IDENTITY);
        if (pushed) {
            G1_CALL(0898A1E8, 0x089908DCu);
            g1_widen_matrix(phys_r32(g + 4), sp + 80u);
            PA0 = sp + 80u; G1_CALL(0898A92C, 0x08990910u);
        }
    }
    G1_CALL(0898A534, 0x08990974u);
    G1_CALL(0897E100, 0x0899097Cu);
    PA0 = 1; G1_CALL(08982594, 0x08990984u);
    PA0 = 0; G1_CALL(0898260C, 0x0899098Cu);
    const uint32_t im = phys_r32(G1_IM3D);
    const uint32_t nidx = phys_r32(g + 44) & 0xFFFFu, src = phys_r32(im + 4), n = phys_r16(im);
    const uint32_t idx = phys_r32(g + 40), vbytes = n * 36u;
    uint32_t vtype, count, ibuf, vbuf;
    if (idx) {
        PA0 = 2u * nidx + vbytes; G1_CALL(08982BC0, 0x089909D0u);
        vbuf = PV0; ibuf = vbuf + vbytes;
        PA0 = ibuf; PA1 = idx; PA2 = 2u * nidx; G1_CALL(088DB4A0, 0x089909E8u);
        vtype = 0x11FFu; count = nidx;
    } else {
        PA0 = vbytes; G1_CALL(08982BC0, 0x089909FCu);
        vbuf = PV0; ibuf = 0; vtype = 0x1FFu; count = n;
    }
    if (phys_r32(g + 4)) {
        PA0 = vbuf; PA1 = src; PA2 = vbytes; G1_CALL(088DB4A0, 0x08990A24u);
    } else if ((int32_t)n > 0) {
        const uint8_t *o = phys_map(G1_IM3D_ORIGIN, 20);
        const float ox = phys_ldf(o, 8), oy = phys_ldf(o, 12), oz = phys_ldf(o, 16);
        uint8_t *d = phys_map(vbuf, vbytes); const uint8_t *s = phys_map(src, vbytes);
        if (d && s && g1_apart(vbuf, vbytes, src, vbytes) && g1_apart(vbuf, vbytes, G1_IM3D_ORIGIN, 20)) {
            for (uint32_t k = 0; k < n; k++, d += 36, s += 36) {
                phys_st32(d, 0, phys_ld32(s, 0)); phys_st32(d, 4, phys_ld32(s, 4)); phys_st32(d, 8, phys_ld32(s, 8));
                phys_stf(d, 24, g1_sub(phys_ldf(s, 24), ox));
                phys_stf(d, 28, g1_sub(phys_ldf(s, 28), oy));
                phys_stf(d, 32, g1_sub(phys_ldf(s, 32), oz));
            }
            phys_dirty(vbuf, vbytes);
        } else
            for (uint32_t k = 0; k < n; k++) {
                const uint32_t a = vbuf + 36u * k, b = src + 36u * k;
                phys_w32(a, phys_r32(b)); phys_w32(a + 4, phys_r32(b + 4)); phys_w32(a + 8, phys_r32(b + 8));
                for (uint32_t c = 0; c < 3; c++)
                    phys_wf(a + 24 + 4 * c, g1_sub(phys_rf(b + 24 + 4 * c), phys_rf(G1_IM3D_ORIGIN + 8 + 4 * c)));
            }
    }
    const uint32_t prim = phys_r32(g + 36);
    if (prim - 1u < 5u) {
        PA0 = phys_r32(0x08D8AB34u + (phys_r32(g + 36) << 2)); PA1 = vtype; PA2 = count; PA3 = ibuf; PT0 = vbuf;
        G1_CALL(08982E6C, 0x08990AE0u);
    } else {
        phys_w32(sp + 64, 1);
        phys_w32(sp + 68, 0x25u);   /* _rwerror(0x25) is the code itself */
        g1_error_set(sp + 64u);
    }
    if (pushed) G1_CALL(0898A8EC, 0x08990B14u);
    phys_stack_pop(256);
    PV0 = 1;
}
