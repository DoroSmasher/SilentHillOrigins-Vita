"""P17 (Claude, 2026-10-29): native two-bone CPU skinning, guest 08952B68.

The game skins character meshes (enemies, Travis) on the CPU every frame: for
each vertex two bone matrices are blended by byte weights (w/255), the s8
normal is rotated and packed back to s8, the float position is transformed.
The generated code emulates the VFPU instruction by instruction; with enemies
on screen it took 36% of the device samples (P16, 88 ms frames).

Semantic port (native-means-semantic): the same outputs, plain float math.
The generated body is kept as sho_skin952_ref, used when a buffer is not one
contiguous host range. Applied to batch-030 (build.py)."""

NATIVE = r'''
/* P17 (Claude, 2026-10-29): native 08952B68, see prepare_skin952.py. */
uint64_t sho_skin952_calls, sho_skin952_vertices, sho_skin952_fallback;
static inline int8_t sho_skin952_pack(float x){   /* vf2iz (scale 2^24, saturating) + vi2c (top byte) */
    const double v = (double)x * 16777216.0;
    const int32_t t = v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : (int32_t)v;
    return (int8_t)(t >> 24);
}
void psp_func_08952B68(void){
    PSP_ENTER(0x08952B68u);
    const int32_t n = (int32_t)r_t0;
    if (n <= 0) { r_v0 = 0; r_v1 = 0; return; }
    const uint32_t sin = r_t1, sout = r_t2, mats = r_t3;
    const uint32_t out = r_a0, in = r_a1, wts = r_a2, ids = r_a3;
    const uint32_t last = (uint32_t)(n - 1);
    uint8_t *po = (uint8_t *)psp_mem_ptr(out, last * sout + 16u);
    const uint8_t *pi = (const uint8_t *)psp_mem_ptr(in, last * sin + 16u);
    const uint8_t *pw = (const uint8_t *)psp_mem_ptr(wts, last * sin + 4u);
    const uint8_t *px = (const uint8_t *)psp_mem_ptr(ids, last * sin + 4u);
    const uint8_t *pm = (const uint8_t *)psp_mem_ptr(mats, 256u * 64u);
    if (!po || !pi || !pw || !px || !pm || (sout & 3u) || (sin & 3u) || ((out | in | wts | ids | mats) & 3u)) {
        sho_skin952_fallback++; sho_skin952_ref(); return;
    }
    const float k = psp_bits_to_f32(0x3B808081u);   /* 1/255 */
    for (uint32_t i = 0; i < (uint32_t)n; i++) {
        uint32_t iw, ww, nw; float p[3];
        memcpy(&iw, px + i * sin, 4); memcpy(&ww, pw + i * sin, 4);
        memcpy(&nw, pi + i * sin, 4); memcpy(p, pi + i * sin + 4u, 12);
        const float *a = (const float *)(pm + (iw & 0xFFu) * 64u), *b = (const float *)(pm + (iw >> 8 & 0xFFu) * 64u);
        const float w0 = (float)(ww & 0xFFu) * k, w1 = (float)(ww >> 8 & 0xFFu) * k;
        float m[4][3];   /* the blended right, up, at, position rows */
        for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m[r][c] = a[r * 4 + c] * w0 + b[r * 4 + c] * w1;
        const float nx = (float)(int8_t)nw, ny = (float)(int8_t)(nw >> 8), nz = (float)(int8_t)(nw >> 16);
        uint8_t *o = po + i * sout;
        float q[3];
        for (int c = 0; c < 3; c++) q[c] = m[0][c] * p[0] + m[1][c] * p[1] + m[2][c] * p[2] + m[3][c];
        uint32_t pack = 0;
        for (int c = 0; c < 3; c++) pack |= (uint32_t)(uint8_t)sho_skin952_pack(m[0][c] * nx + m[1][c] * ny + m[2][c] * nz) << (c * 8);
        memcpy(o, &pack, 4); memcpy(o + 4, q, 12);
    }
    psp_mem_mark_write(out, last * sout + 16u);
    r_v0 = (uint32_t)n; r_v1 = 0; r_at = 0x3B808081u;
    r_a0 = out + (uint32_t)n * sout; r_a1 = in + (uint32_t)n * sin; r_a2 = wts + (uint32_t)n * sin; r_a3 = ids + (uint32_t)n * sin;
    r_t4 = r_a0; r_t5 = r_a2; r_t6 = r_a3;
    sho_skin952_calls++; sho_skin952_vertices += (uint32_t)n;
}
'''

NATIVE4 = r'''
/* P51 (Claude, 2026-10-30): native 08952E24, the four-bone sibling of
 * 08952B68 (MatFX skinned atomics, 08952074: Alessa in Travis's arms took
 * 59% of the device samples, 126 ms frames). Same arguments; four byte
 * weights and bone indices; the packed normal's fourth byte is the fourth
 * weight packed like the components (vf2iz 2^24 + vi2c). */
uint64_t sho_skin4_calls, sho_skin4_vertices, sho_skin4_fallback;
void psp_func_08952E24(void){
    PSP_ENTER(0x08952E24u);
    const int32_t n = (int32_t)r_t0;
    if (n <= 0) { r_v0 = 0; r_v1 = 0; return; }
    const uint32_t sin = r_t1, sout = r_t2, mats = r_t3;
    const uint32_t out = r_a0, in = r_a1, wts = r_a2, ids = r_a3;
    const uint32_t last = (uint32_t)(n - 1);
    uint8_t *po = (uint8_t *)psp_mem_ptr(out, last * sout + 16u);
    const uint8_t *pi = (const uint8_t *)psp_mem_ptr(in, last * sin + 16u);
    const uint8_t *pw = (const uint8_t *)psp_mem_ptr(wts, last * sin + 4u);
    const uint8_t *px = (const uint8_t *)psp_mem_ptr(ids, last * sin + 4u);
    const uint8_t *pm = (const uint8_t *)psp_mem_ptr(mats, 256u * 64u);
    if (!po || !pi || !pw || !px || !pm || (sout & 3u) || (sin & 3u) || ((out | in | wts | ids | mats) & 3u)) {
        sho_skin4_fallback++; sho_skin4_ref(); return;
    }
    const float k = psp_bits_to_f32(0x3B808081u);   /* 1/255 */
    for (uint32_t i = 0; i < (uint32_t)n; i++) {
        uint32_t iw, ww, nw; float p[3];
        memcpy(&iw, px + i * sin, 4); memcpy(&ww, pw + i * sin, 4);
        memcpy(&nw, pi + i * sin, 4); memcpy(p, pi + i * sin + 4u, 12);
        float w[4], m[4][3];   /* the blended right, up, at, position rows */
        for (int j = 0; j < 4; j++) w[j] = (float)(ww >> (8 * j) & 0xFFu) * k;
        const float *b0 = (const float *)(pm + (iw & 0xFFu) * 64u), *b1 = (const float *)(pm + (iw >> 8 & 0xFFu) * 64u);
        const float *b2 = (const float *)(pm + (iw >> 16 & 0xFFu) * 64u), *b3 = (const float *)(pm + (iw >> 24) * 64u);
        for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++)
            m[r][c] = ((b0[r * 4 + c] * w[0] + b1[r * 4 + c] * w[1]) + b2[r * 4 + c] * w[2]) + b3[r * 4 + c] * w[3];
        const float nx = (float)(int8_t)nw, ny = (float)(int8_t)(nw >> 8), nz = (float)(int8_t)(nw >> 16);
        uint8_t *o = po + i * sout;
        float q[3];
        for (int c = 0; c < 3; c++) q[c] = m[0][c] * p[0] + m[1][c] * p[1] + m[2][c] * p[2] + m[3][c];
        uint32_t pack = (uint32_t)(uint8_t)sho_skin952_pack(w[3]) << 24;
        for (int c = 0; c < 3; c++) pack |= (uint32_t)(uint8_t)sho_skin952_pack(m[0][c] * nx + m[1][c] * ny + m[2][c] * nz) << (c * 8);
        memcpy(o, &pack, 4); memcpy(o + 4, q, 12);
    }
    psp_mem_mark_write(out, last * sout + 16u);
    r_v0 = (uint32_t)n; r_v1 = 0;
    sho_skin4_calls++; sho_skin4_vertices += (uint32_t)n;
}
'''


NATIVE3 = r'''
/* Fable fab3 (2026-11-01): native 08952C8C, the three-bone sibling of
 * 08952B68/08952E24 (same arguments: a0 out, a1 in, a2 weights, a3 bone
 * indices, t0 count, t1 input stride, t2 output stride, t3 bone palette).
 * At the boss (EG_Cult) the VFPU emulation of this loop took 41 % of the
 * device samples, ~36 of 88 ms a frame (fab1 run). Three byte weights and
 * bone indices; matrices summed in the VFPU order (m0 + m1) + m2. The
 * packed normal's fourth byte is padding (lane w of a VFPU register that
 * this loop never sets); written as 0, as the two-bone port does. */
uint64_t sho_skin3_calls, sho_skin3_vertices, sho_skin3_fallback;
void psp_func_08952C8C(void){
    PSP_ENTER(0x08952C8Cu);
    const int32_t n = (int32_t)r_t0;
    if (n <= 0) { r_v0 = 0; r_v1 = 0; return; }
    const uint32_t sin = r_t1, sout = r_t2, mats = r_t3;
    const uint32_t out = r_a0, in = r_a1, wts = r_a2, ids = r_a3;
    const uint32_t last = (uint32_t)(n - 1);
    uint8_t *po = (uint8_t *)psp_mem_ptr(out, last * sout + 16u);
    const uint8_t *pi = (const uint8_t *)psp_mem_ptr(in, last * sin + 16u);
    const uint8_t *pw = (const uint8_t *)psp_mem_ptr(wts, last * sin + 4u);
    const uint8_t *px = (const uint8_t *)psp_mem_ptr(ids, last * sin + 4u);
    const uint8_t *pm = (const uint8_t *)psp_mem_ptr(mats, 256u * 64u);
    if (!po || !pi || !pw || !px || !pm || (sout & 3u) || (sin & 3u) || ((out | in | wts | ids | mats) & 3u)) {
        sho_skin3_fallback++; sho_skin3_ref(); return;
    }
    const float k = psp_bits_to_f32(0x3B808081u);   /* 1/255 */
    for (uint32_t i = 0; i < (uint32_t)n; i++) {
        uint32_t iw, ww, nw; float p[3];
        memcpy(&iw, px + i * sin, 4); memcpy(&ww, pw + i * sin, 4);
        memcpy(&nw, pi + i * sin, 4); memcpy(p, pi + i * sin + 4u, 12);
        const float *b0 = (const float *)(pm + (iw & 0xFFu) * 64u), *b1 = (const float *)(pm + (iw >> 8 & 0xFFu) * 64u);
        const float *b2 = (const float *)(pm + (iw >> 16 & 0xFFu) * 64u);
        const float w0 = (float)(ww & 0xFFu) * k, w1 = (float)(ww >> 8 & 0xFFu) * k, w2 = (float)(ww >> 16 & 0xFFu) * k;
        float m[4][3];   /* the blended right, up, at, position rows */
        for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++)
            m[r][c] = (b0[r * 4 + c] * w0 + b1[r * 4 + c] * w1) + b2[r * 4 + c] * w2;
        const float nx = (float)(int8_t)nw, ny = (float)(int8_t)(nw >> 8), nz = (float)(int8_t)(nw >> 16);
        uint8_t *o = po + i * sout;
        float q[3];
        for (int c = 0; c < 3; c++) q[c] = m[0][c] * p[0] + m[1][c] * p[1] + m[2][c] * p[2] + m[3][c];
        uint32_t pack = 0;
        for (int c = 0; c < 3; c++) pack |= (uint32_t)(uint8_t)sho_skin952_pack(m[0][c] * nx + m[1][c] * ny + m[2][c] * nz) << (c * 8);
        memcpy(o, &pack, 4); memcpy(o + 4, q, 12);
    }
    psp_mem_mark_write(out, last * sout + 16u);
    r_v0 = (uint32_t)n; r_v1 = 0; r_at = 0x3B808081u;
    r_a0 = out + (uint32_t)n * sout; r_a1 = in + (uint32_t)n * sin; r_a2 = wts + (uint32_t)n * sin; r_a3 = ids + (uint32_t)n * sin;
    r_t4 = r_a0; r_t5 = r_a2; r_t6 = r_a3; r_t9 = (uint32_t)n;
    sho_skin3_calls++; sho_skin3_vertices += (uint32_t)n;
}
'''

OLD3 = 'void psp_func_08952C8C(void) { psp_body_08952C8C(0x08952C8Cu); }'

OLD = 'void psp_func_08952B68(void) { psp_body_08952B68(0x08952B68u); }'
OLD4 = 'void psp_func_08952E24(void) { psp_body_08952E24(0x08952E24u); }'


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    source = source.replace(OLD, 'void sho_skin952_ref(void) { psp_body_08952B68(0x08952B68u); }\nvoid sho_skin952_ref(void);\n' + NATIVE)
    # P51: the four-bone sibling; after NATIVE, whose packing it uses.
    assert source.count(OLD4) == 1
    source = source.replace(OLD4, 'void sho_skin4_ref(void) { psp_body_08952E24(0x08952E24u); }\nvoid sho_skin4_ref(void);\n' + NATIVE4)
    # Fable fab3: the three-bone sibling, same packing helper.
    assert source.count(OLD3) == 1
    return source.replace(OLD3, 'void sho_skin3_ref(void) { psp_body_08952C8C(0x08952C8Cu); }\nvoid sho_skin3_ref(void);\n' + NATIVE3)
