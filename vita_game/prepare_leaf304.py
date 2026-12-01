"""Claude 304: native leaves with the largest exact guest instruction counts
on the truck (IC230, d230b) that were still generated code (REA R1, A).

  08993874 HasZeroModuloByteSum: byte sum of a free-list block bitmap == 0
  0896586C TestBoxInsidePlaneSet: box (min,max) against N 20-byte planes
  0899617C NormalizeThreeVector: dst = src / |src| (52 callers)

Each keeps the values in locals and leaves every register the original
leaves (temporaries included), using the same COP1 helpers, trap checks and
probes (PSP_ENTER, PSP_LOOP per back edge) as the generated code. The
generated body stays for interior entries.
Applied to device lean batches (build.py) and lockstep batches (--transform)."""

TRAP = 'if(psp_fpu_trap_pending())psp_unimplemented(0x{:08X}u,"FPU exception")'


def T(a):
    return TRAP.format(a)


N08993874 = r'''
uint64_t sho_leaf304_n_08993874;
void psp_func_08993874(void) {
    PSP_ENTER(0x08993874u);
    const uint32_t p=r_a0,n=r_a1;
    uint32_t s=0;
    const uint8_t *b=n?(const uint8_t *)psp_mem_ptr(p,n):0;
    if(b){for(uint32_t i=0;i<n;i++){s+=b[i];if(i+1u<n)PSP_LOOP(0x08993884u);}}
    else for(uint32_t i=0;i<n;i++){s+=psp_read8(p+i);if(i+1u<n)PSP_LOOP(0x08993884u);}
    r_a2=n;r_t0=0;r_a3=s;r_v0=s==0;
    sho_leaf304_n_08993874++;
}
'''

N0896586C = r'''
uint64_t sho_leaf304_n_0896586C;
void psp_func_0896586C(void) {
    PSP_ENTER(0x0896586Cu);
    uint32_t a0=r_a0,a1=r_a1,a3=r_a3,t0=r_t0,t1=r_t1,v0;
    const uint32_t a2=r_a2;
    const float z=psp_bits_to_f32(0);
    float f13=L304_RF(a2+0),f14=L304_RF(a2+12),f15=L304_RF(a2+4),f16=L304_RF(a2+16),f17,f18;
    f13=psp_fsub(f13,f14);@08965880;
    f17=L304_RF(a2+8);
    f15=psp_fsub(f15,f16);@08965888;
    f18=L304_RF(a2+20);
    f17=psp_fsub(f17,f18);@08965890;
    f13=psp_fmul(f13,f13);@08965894;
    f15=psp_fmul(f15,f15);@08965898;
    f14=psp_fmul(f17,f17);@0896589C;
    f13=psp_fadd(f13,f15);@089658A0;
    f13=psp_fadd(f13,f14);@089658A4;
    psp_fpu_set_cond(psp_fcmp(2,f13,z));@089658A8;
    if(psp_fpu_cond())v0=1;
    else for(;;){
        a3=psp_read8(a0+16);t0=psp_read8(a0+17);
        t1=a3+a3;a3=psp_sll(a3+t1,2)+a2;t1=t0+t0;
        f13=L304_RF(a3+0);
        a3=psp_sll(t0+t1,2);
        f14=L304_RF(a0+0);
        a3=a2+a3;
        f15=L304_RF(a3+4);
        f13=psp_fmul(f13,f14);@089658F4;
        f16=L304_RF(a0+4);
        a3=psp_read8(a0+18);
        f15=psp_fmul(f15,f16);@08965900;
        t0=a3+a3;a3=psp_sll(a3+t0,2)+a2;
        f13=psp_fadd(f13,f15);@08965914;
        f14=L304_RF(a3+8);f16=L304_RF(a0+8);f17=L304_RF(a0+12);
        f14=psp_fmul(f14,f16);@08965924;
        f13=psp_fadd(f13,f14);@08965928;
        f13=psp_fsub(f13,f17);@0896592C;
        psp_fpu_set_cond(psp_fcmp(14,f13,z));@08965930;
        if(!psp_fpu_cond()){v0=0;break;}
        a1=a1-1u;a0=a0+20u;
        if(a1){PSP_LOOP(0x089658C0u);continue;}
        v0=1;break;
    }
    psp_cpu.f[12]=z;psp_cpu.f[13]=f13;psp_cpu.f[14]=f14;psp_cpu.f[15]=f15;
    psp_cpu.f[16]=f16;psp_cpu.f[17]=f17;psp_cpu.f[18]=f18;
    r_a0=a0;r_a1=a1;r_a3=a3;r_t0=t0;r_t1=t1;r_v0=v0;
    sho_leaf304_n_0896586C++;
}
'''.replace('@8', '@0896588').replace('@0896588F', '@089658F').replace('@08965889', '@0896589') \
   .replace('@0896588A', '@089658A').replace('@08965889', '@0896589')

N0899617C = r'''
uint64_t sho_leaf304_n_0899617C;
void psp_func_0899617C(void) {
    PSP_ENTER(0x0899617Cu);
    const uint32_t a0=r_a0,a1=r_a1;
    const float z=psp_bits_to_f32(0);
    float f13=L304_RF(a1+0),f12=L304_RF(a1+4),f15,f16,f0;
    f15=psp_fmul(f13,f13);@08996188;
    f16=L304_RF(a1+8);
    f12=psp_fmul(f12,f12);@08996190;
    f16=psp_fmul(f16,f16);@08996194;
    f12=psp_fadd(f15,f12);@08996198;
    f12=psp_fadd(f12,f16);@0899619C;
    f0=psp_fsqrt_cop1(f12);@089961A0;
    psp_fpu_set_cond(psp_fcmp(14,f0,z));@089961A4;
    f12=f0;
    if(!psp_fpu_cond()){r_a2=0x3F800000u;f12=psp_fdiv(psp_bits_to_f32(0x3F800000u),f0);@089961BC;}
    f13=psp_fmul(f13,f12);@089961C0;
    L304_WF(a0+0,f13);
    f13=L304_RF(a1+4);
    f13=psp_fmul(f13,f12);@089961CC;
    L304_WF(a0+4,f13);
    f13=L304_RF(a1+8);
    f12=psp_fmul(f13,f12);@089961D8;
    L304_WF(a0+8,f12);
    psp_cpu.f[0]=f0;psp_cpu.f[12]=f12;psp_cpu.f[13]=f13;psp_cpu.f[14]=z;psp_cpu.f[15]=f15;psp_cpu.f[16]=f16;
    sho_leaf304_n_0899617C++;
}
'''


def _traps(text):
    import re
    return re.sub(r'@([0-9A-F]{8})', lambda m: T(int(m.group(1), 16)), text)


IO = r'''
#ifndef L304_RF
#ifdef psp_fsub   /* lean device batch: the same accessors as its generated code */
#define L304_RF(a) sho_sp_rf(a)
#define L304_WF(a,v) sho_wf177((a),(v))
#else
#define L304_RF(a) psp_read_f32(a)
#define L304_WF(a,v) psp_write_f32((a),(v))
#endif
#endif
'''

NATIVE = {'08993874': N08993874, '0896586C': _traps(N0896586C), '0899617C': _traps(N0899617C)}


# P83 (Claude, 2026-10-31): the same three leaves as C (SHO_LEAF_SEMANTIC=1):
# no guest temporaries, COP1 helpers, traps or loop probes; the results are
# the outputs. A span that is not mapped RAM runs the generated body.
SEMANTIC = {
'08993874': r'''
uint64_t sho_leaf304_n_08993874;
void psp_func_08993874(void) {   sho_leaf304_n_08993874++; /* P83: a free-list block bitmap is all zero */
    const uint32_t n = r_a1; const uint8_t *b = n ? (const uint8_t *)psp_mem_ptr(r_a0, n) : 0;
    if (n && !b) { psp_body_08993874(0x08993874u); return; }
    uint32_t s = 0; for (uint32_t i = 0; i < n; i++) s |= b[i];
    r_v0 = s == 0;
}
''',
'0896586C': r'''
uint64_t sho_leaf304_n_0896586C;
void psp_func_0896586C(void) {   sho_leaf304_n_0896586C++; /* P83: box (min x,y,z, max x,y,z) inside every one of n planes */
    const uint32_t n = r_a1;
    const float *p = n ? (const float *)psp_mem_ptr(r_a0, n * 20u) : 0, *b = (const float *)psp_mem_ptr(r_a2, 24u);
    if (!b || (n && !p)) { psp_body_0896586C(0x0896586Cu); return; }
    const float dx = b[0] - b[3], dy = b[1] - b[4], dz = b[2] - b[5];
    if (dx * dx + dy * dy + dz * dz != 0.0f)
        for (uint32_t i = 0; i < n; i++, p += 5) {
            const uint8_t *k = (const uint8_t *)(p + 4);
            if (0.0f < b[k[0] * 3u] * p[0] + b[k[1] * 3u + 1u] * p[1] + b[k[2] * 3u + 2u] * p[2] - p[3]) { r_v0 = 0; return; }
        }
    r_v0 = 1;
}
''',
'0899617C': r'''
float sqrtf(float);
uint64_t sho_leaf304_n_0899617C;
void psp_func_0899617C(void) {   sho_leaf304_n_0899617C++; /* P83: dst = src / |src| (0 stays 0) */
    const float *s = (const float *)psp_mem_ptr(r_a1, 12u); float *d = (float *)psp_mem_ptr(r_a0, 12u);
    if (!s || !d) { psp_body_0899617C(0x0899617Cu); return; }
    const float x = s[0], y = s[1], z = s[2];
    const float length = sqrtf(x * x + y * y + z * z);
    const float l = 0.0f < length ? 1.0f / length : length;
    d[0] = x * l; d[1] = y * l; d[2] = z * l; psp_mem_mark_write(r_a0, 12u);
    psp_cpu.f[0] = length;   /* P84: RwV3dNormalize returns the length (P83 left f0 stale: Travis vanished, credits ran) */
}
''',
}


def prepare(source):
    import os
    if os.environ.get('SHO_LEAF_SEMANTIC') == '1':
        for a, code in SEMANTIC.items():
            w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
            if w in source:
                assert source.count(w) == 1, a
                source = source.replace(w, code)
        return source
    for a, code in NATIVE.items():
        w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if w in source:
            assert source.count(w) == 1, a
            source = source.replace(w, IO + code)
    return source
