/* Fable PX G6: small helpers of group 6 as Vita C.
 *
 *  089CE744 MultiplyGuestMatricesViaVfpu(out, A, B) -> v0 out
 *  089CA8CC ZeroUvAnimationMaterialExtension(obj) -> v0 obj
 *  089D8F90 EvaluateEncodedIntegerComparison(-, x, hi, y; t0 op) -> v0
 *  089D9038 EvaluateEncodedFloatComparison(-, op; f12 x, f13 hi, f14 y) -> v0
 *  089C9C78 ConstructArrayWithCleanupFrame(arr, n, size, src, ctor, dtor, alloc, t3; sp[0], sp[4]) -> v0 arr
 *
 * Semantics follow the MIPS (generated batch-036/037). */
#include "g6_common.h"

void physics_reference_089CE744(void), physics_reference_089CA8CC(void), physics_reference_089D8F90(void);
void physics_reference_089D9038(void), physics_reference_089C9C78(void);

/* 089CE744: out quad c, lane r = sum_k B[c][k] * A[k][r] (quads of 4 floats),
 * each element one dot-product rounding (vmmul E000, M200, E100). Each
 * matrix is mapped once (all loads before the stores, as the original). */
static void g6_mat_mul_v(uint32_t o, uint32_t a, uint32_t b, float A[4][4], float B[4][4], float R[4][4]){
    memcpy(A, g6_map(a & ~15u, 64, 0x089CE748u), 64);
    memcpy(B, g6_map(b & ~15u, 64, 0x089CE758u), 64);
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            const float y[4] = { A[0][r], A[1][r], A[2][r], A[3][r] };
            R[c][r] = phys_vdot4(B[c], y);   /* exact path: psp_vfpu_dot (a double sum misses it by an ulp); Vita path: plain sum */
        }
    memcpy(g6_map(o & ~15u, 64, 0x089CE76Cu), R, 64);
    phys_dirty(o & ~15u, 64);
}
void g6_mat_mul(uint32_t o, uint32_t a, uint32_t b){ float A[4][4], B[4][4], R[4][4]; g6_mat_mul_v(o, a, b, A, B, R); }
/* The guest entry also leaves the VFPU registers as the original does (M1 =
 * A, M2 = B, M0 = out, columns = quads, prefixes cleared): its callers are
 * guest code outside the physics. */
PHYS_ENTRY(089CE744){
    float A[4][4], B[4][4], R[4][4];
    g6_mat_mul_v(PA0, PA1, PA2, A, B, R);
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            psp_cpu.v[4 + 32 * c + r] = A[c][r];
            psp_cpu.v[8 + 32 * c + r] = B[c][r];
            psp_cpu.v[0 + 32 * c + r] = R[c][r];
        }
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
    PV0 = PA0;
}

/* 089CA8CC: clear the 40-byte extension at obj + word(08D8D4F0). The
 * original calls the game's byte fill (088FDBEC); its only effect a caller
 * can see is the cleared bytes. */
uint32_t g6_zero_uv_ext(uint32_t obj){
    const uint32_t e = obj + phys_r32(0x08D8D4F0u);
    uint8_t *p = (uint8_t *)phys_map(e, 0x28);
    if (p) { memset(p, 0, 0x28); phys_dirty(e, 0x28); }
    else for (uint32_t k = 0; k < 0x28; k++) phys_w8(e + k, 0);
    return obj;
}
PHYS_ENTRY(089CA8CC){ PV0 = g6_zero_uv_ext(PA0); }

/* 089D8F90: "y op x" for the operator text at t0 (u16: "<>" is x <= y <=
 * hi, signed). */
uint32_t g6_cmp_int(uint32_t op, int32_t x, int32_t hi, int32_t y){
    uint32_t r;
    switch (phys_r16(op)) {
    case 0x3E3C: r = !(y < x) & !(hi < y); break;   /* "<>" */
    case 0x3D3E: r = !(y < x); break;               /* ">=" */
    case 0x3D3D: r = x == y; break;                 /* "==" */
    case 0x3D3C: r = !(x < y); break;               /* "<=" */
    case 0x3D21: r = x != y; break;                 /* "!=" */
    case 0x003E: r = x < y; break;                  /* ">" */
    case 0x003C: r = y < x; break;                  /* "<" */
    default: r = 0; break;
    }
    return r;
}
PHYS_ENTRY(089D8F90){ PV0 = g6_cmp_int(PT0, (int32_t)PA1, (int32_t)PA2, (int32_t)PA3); }

/* 089D9038: the same for floats, compares as the MIPS makes them. */
uint32_t g6_cmp_float(uint32_t op, float x, float hi, float y){
    uint32_t r;
    switch (phys_r16(op)) {
    case 0x3E3C: r = (x <= y) && !(hi < y); break;
    case 0x3D3E: r = x <= y; break;
    case 0x3D3D: r = x == y; break;
    case 0x3D3C: r = !(x < y); break;
    case 0x3D21: r = !(x == y); break;
    case 0x003E: r = x < y; break;
    case 0x003C: r = !(x <= y); break;
    default: r = 0; break;
    }
    return r;
}
PHYS_ENTRY(089D9038){ PV0 = g6_cmp_float(PA1, PF(12), PF(13), PF(14)); }

/* 089C9C78: C++ array construction (new[] with a cookie {bytes, ~n} before
 * the array when it allocates) with the cleanup frame the unwinder walks:
 * the frame lives where the original keeps it (its 224-byte frame on the
 * guest stack: 089C9BC8 links sp+16, the record at sp+128), as guest code
 * reads it. */
#define G6_ARRAY_HEADER 0x08CF9148u   /* word: the cookie size */
#define G6_CLEANUP_HEAD 0x08CF913Cu   /* word: the innermost cleanup frame */
PHYS_ENTRY(089C9C78){
    uint32_t arr = PA0;
    const uint32_t n = PA1, size = PA2, ctor = PT0, dtor = PT1, alloc = PT2, t3 = PT3;
    uint32_t src = PA3;
    const uint32_t s0 = phys_r32(PSP_), s1 = phys_r32(PSP_ + 4);
    const uint32_t sp = phys_stack_push(224);
    const uint32_t fresh = arr == 0, track = (dtor != 0) | fresh;
    phys_w32(sp + 164, s0); phys_w32(sp + 168, track); phys_w32(sp + 172, t3);
    if (!(arr && !s1)) {
        const int64_t p = (int64_t)(int32_t)n * (int32_t)size;
        psp_cpu.lo = (uint32_t)p; psp_cpu.hi = (uint32_t)((uint64_t)p >> 32);
        const uint32_t bytes = (uint32_t)p;
        if (fresh) {
            const uint32_t want = phys_r32(G6_ARRAY_HEADER) + bytes;
            PA0 = want; PA1 = want;
            if (!alloc) phys_call(0x089109B8u, 0x089C9D10u);
            else { PA2 = alloc; phys_call(alloc, 0x089C9D24u); }
            arr = PV0;
            if (arr) arr += phys_r32(G6_ARRAY_HEADER);
            if (!arr) { phys_stack_pop(224); PV0 = 0; return; }
        }
        const uint32_t ck = arr - phys_r32(G6_ARRAY_HEADER);
        phys_w32(ck, bytes); phys_w32(ck + 4, ~n);
        PA0 = ck; PA1 = ~n;   /* as left for the constructor calls below */
    }
    if (phys_r32(sp + 168)) {
        PA0 = sp + 16; PA1 = sp + 128; PA2 = 1;
        phys_call(0x089C9BC8u, 0x089C9D70u);
        phys_w32(sp + 148, fresh); phys_w32(sp + 132, n); phys_w32(sp + 136, size);
        phys_w32(sp + 152, dtor); phys_w32(sp + 156, phys_r32(sp + 172)); phys_w32(sp + 160, phys_r32(sp + 164));
        phys_w32(sp + 128, arr);
    }
    if (ctor) {
        uint32_t el = arr;
        for (int32_t i = 0; i < (int32_t)n; i++, el += size) {
            if (!src) {
                PA0 = el; PA1 = 0; PA2 = 0; PA3 = 0; PT0 = 0; PT1 = 0; PT2 = 0; PT3 = 0;
                phys_w32(sp, 0);
                phys_call(ctor, 0x089C9DD8u);
            } else {
                PA0 = el; PA1 = src;
                phys_call(ctor, 0x089C9DE8u);
            }
            if (dtor) phys_w32(sp + 140, phys_r32(sp + 140) + 1);
            if (src) src += size;
        }
    }
    if (phys_r32(sp + 168)) phys_w32(G6_CLEANUP_HEAD, phys_r32(phys_r32(G6_CLEANUP_HEAD)));
    phys_stack_pop(224);
    PV0 = arr;
}
