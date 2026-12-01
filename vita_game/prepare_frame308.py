"""Claude 308: native frame hierarchy walks (REA R1 group frame-hierarchy).

  08979E28 UpdateFrameHierarchyMatrices: siblings (+0x9C), children (+0x98);
           flags |= byte3; bit 4 -> LTM = 08991D30(+0x50, +0x10, parent+0x50),
           byte3 &= ~4
  08979AB8 UpdateFrameHierarchyAndNotifyAttachments: the same walk, then
           every attachment of the list at +0x90 gets its callback
           (*(node-8+16))(node-8), byte3 &= ~0x0C
  08979B98 the walk without matrices: callbacks only, byte3 &= ~8
  08979C3C sync one dirty root: bit 1 -> (bit 4: LTM = modelling matrix),
           the root's own attachments, then 08979AB8(children, bit 4);
           otherwise the attachments and 08979B98(children); byte3 &= 0xF0

Route-exact: each level writes the original's 32-byte frame (saved
registers where it saves them), sets every register it sets before each
guest call (the matrix product, the callbacks, the recursion) and at
return, with its ra and pc; probes at the original's back edges.
Proof: full lockstep route, all checkpoints identical."""

NATIVE = {
'08979E28': r'''
uint64_t sho_frame308_n[4];
void psp_func_08979E28(void) {
    PSP_ENTER(0x08979E28u);
    uint32_t node = r_a0;
    const uint32_t fl = r_a1, sp = r_sp - 32u;
    psp_write32(sp + 4, r_s1); psp_write32(sp + 0, r_s0); psp_write32(sp + 8, r_s2);
    psp_write32(sp + 12, r_s3); psp_write32(sp + 16, r_ra);
    r_sp = sp; r_s1 = node; r_s0 = fl;
    if (node) {
        r_s2 = 0xFFFFFFFBu;
        for (;;) {
            const uint32_t s3 = fl | psp_read8(node + 3);
            r_s3 = s3; r_a0 = s3 & 4u;
            if (s3 & 4u) {
                r_a2 = psp_read32(node + 4) + 80u; r_a0 = node + 80u; r_a1 = node + 16u;
                r_ra = 0x08979E78u; psp_cpu.pc = 0x08979E74u;
                psp_func_08991D30(); FRAME308_PROF(0x08979E28u);
                r_a0 = psp_read8(node + 3) & 0xFFFFFFFBu;
                psp_write8(node + 3, (uint8_t)r_a0);
            }
            r_a0 = psp_read32(node + 152); r_ra = 0x08979E90u; psp_cpu.pc = 0x08979E8Cu; r_a1 = s3;
            psp_func_08979E28(); FRAME308_PROF(0x08979E28u);
            node = psp_read32(node + 156); r_s1 = node;
            if (!node) break;
            PSP_LOOP(0x08979E50u);
        }
    }
    r_s0 = psp_read32(sp + 0); r_s1 = psp_read32(sp + 4); r_s2 = psp_read32(sp + 8);
    r_s3 = psp_read32(sp + 12); r_ra = psp_read32(sp + 16); r_sp = sp + 32u;
    sho_frame308_n[0]++;
}
''',
'08979AB8': r'''
void psp_func_08979AB8(void) {
    PSP_ENTER(0x08979AB8u);
    uint32_t node = r_a0;
    const uint32_t fl = r_a1, sp = r_sp - 32u;
    psp_write32(sp + 4, r_s1); psp_write32(sp + 0, r_s0); psp_write32(sp + 8, r_s2);
    psp_write32(sp + 12, r_s3); psp_write32(sp + 16, r_s4); psp_write32(sp + 20, r_s5);
    psp_write32(sp + 24, r_s6); psp_write32(sp + 28, r_ra);
    r_sp = sp; r_s1 = node; r_s0 = fl;
    if (node) {
        r_s3 = 8u; r_s2 = 0xFFFFFFF3u;
        for (;;) {
            const uint32_t s6 = fl | psp_read8(node + 3), s5 = node + 144u;
            r_s6 = s6; r_a0 = s6 & 4u; r_s5 = s5;
            if (s6 & 4u) {
                r_a2 = psp_read32(node + 4) + 80u; r_a0 = node + 80u; r_a1 = node + 16u;
                r_ra = 0x08979B18u; psp_cpu.pc = 0x08979B14u;
                psp_func_08991D30(); FRAME308_PROF(0x08979AB8u);
            }
            uint32_t s4 = psp_read32(node + 144);
            r_s4 = s4;
            while (s4 != s5) {
                r_a0 = s4 - 8u; r_a1 = psp_read32(s4 - 8u + 16u);
                r_ra = 0x08979B3Cu; psp_cpu.pc = 0x08979B38u;
                psp_dispatch(r_a1); FRAME308_PROF(0x08979AB8u);
                s4 = psp_read32(s4 + 0); r_s4 = s4;
                if (s4 != s5) PSP_LOOP(0x08979B2Cu);
            }
            r_a0 = psp_read8(node + 3) & 0xFFFFFFF3u;
            const uint32_t child = psp_read32(node + 152);
            psp_write8(node + 3, (uint8_t)r_a0);
            r_a0 = child; r_ra = 0x08979B64u; psp_cpu.pc = 0x08979B60u; r_a1 = s6;
            psp_func_08979AB8(); FRAME308_PROF(0x08979AB8u);
            node = psp_read32(node + 156); r_s1 = node;
            if (!node) break;
            PSP_LOOP(0x08979AF0u);
        }
    }
    r_s0 = psp_read32(sp + 0); r_s1 = psp_read32(sp + 4); r_s2 = psp_read32(sp + 8);
    r_s3 = psp_read32(sp + 12); r_s4 = psp_read32(sp + 16); r_s5 = psp_read32(sp + 20);
    r_s6 = psp_read32(sp + 24); r_ra = psp_read32(sp + 28); r_sp = sp + 32u;
    sho_frame308_n[1]++;
}
''',
'08979B98': r'''
void psp_func_08979B98(void) {
    PSP_ENTER(0x08979B98u);
    uint32_t node = r_a0;
    const uint32_t sp = r_sp - 32u;
    psp_write32(sp + 0, r_s0); psp_write32(sp + 4, r_s1); psp_write32(sp + 8, r_s2);
    psp_write32(sp + 12, r_s3); psp_write32(sp + 16, r_s4); psp_write32(sp + 20, r_ra);
    r_sp = sp; r_s0 = node;
    if (node) {
        r_s2 = 8u; r_s1 = 0xFFFFFFF7u;
        for (;;) {
            const uint32_t s4 = node + 144u;
            uint32_t s3 = psp_read32(node + 144);
            r_s3 = s3; r_s4 = s4;
            while (s3 != s4) {
                r_a0 = s3 - 8u; r_a1 = psp_read32(s3 - 8u + 16u);
                r_ra = 0x08979BECu; psp_cpu.pc = 0x08979BE8u;
                psp_dispatch(r_a1); FRAME308_PROF(0x08979B98u);
                s3 = psp_read32(s3 + 0); r_s3 = s3;
                if (s3 != s4) PSP_LOOP(0x08979BDCu);
            }
            const uint32_t b = psp_read8(node + 3) & 0xFFFFFFF7u;
            r_a1 = psp_read32(node + 152);
            psp_write8(node + 3, (uint8_t)b);
            r_ra = 0x08979C10u; psp_cpu.pc = 0x08979C0Cu; r_a0 = r_a1;
            psp_func_08979B98(); FRAME308_PROF(0x08979B98u);
            node = psp_read32(node + 156); r_s0 = node;
            if (!node) break;
            PSP_LOOP(0x08979BC4u);
        }
    }
    r_s0 = psp_read32(sp + 0); r_s1 = psp_read32(sp + 4); r_s2 = psp_read32(sp + 8);
    r_s3 = psp_read32(sp + 12); r_s4 = psp_read32(sp + 16); r_ra = psp_read32(sp + 20); r_sp = sp + 32u;
    sho_frame308_n[2]++;
}
''',
'08979C3C': r'''
void psp_func_08979C3C(void) {
    PSP_ENTER(0x08979C3Cu);
    const uint32_t node = r_a0, sp = r_sp - 32u;
    psp_write32(sp + 8, r_s2);
    const uint32_t s2 = psp_read8(node + 3), s1 = node + 144u;
    psp_write32(sp + 4, r_s1); psp_write32(sp + 0, r_s0); psp_write32(sp + 12, r_s3);
    psp_write32(sp + 16, r_s4); psp_write32(sp + 20, r_s5); psp_write32(sp + 24, r_ra);
    r_sp = sp; r_s2 = s2; r_s1 = s1; r_a1 = s2 & 1u; r_s0 = node;
    const int dirty = (s2 & 1u) != 0;
    uint32_t s5 = 0;
    if (dirty) {
        s5 = s2 & 4u; r_s5 = s5; r_a0 = node + 16u;
        if (s5) {                                   /* LTM = modelling matrix */
            uint32_t m[16];
            for (unsigned i = 0; i < 16; i++) m[i] = psp_read32(node + 16u + 4u * i);
            for (unsigned i = 0; i < 16; i++) psp_write32(node + 80u + 4u * i, m[i]);
            r_a2 = m[12]; r_a3 = m[13]; r_t0 = m[14]; r_a0 = m[15]; r_a1 = node + 80u;
        }
    }
    uint32_t s4 = psp_read32(node + 144);
    r_s4 = s4;
    if (s4 != s1) {
        r_s3 = 8u;
        do {
            r_a0 = s4 - 8u; r_a1 = psp_read32(s4 - 8u + 16u);
            r_ra = dirty ? 0x08979D24u : 0x08979D68u; psp_cpu.pc = dirty ? 0x08979D20u : 0x08979D64u;
            psp_dispatch(r_a1); FRAME308_PROF(0x08979C3Cu);
            s4 = psp_read32(s4 + 0); r_s4 = s4;
            if (s4 != s1) PSP_LOOP(dirty ? 0x08979D14u : 0x08979D58u);
        } while (s4 != s1);
    }
    r_a0 = psp_read32(node + 152);
    if (dirty) {
        r_ra = 0x08979D3Cu; psp_cpu.pc = 0x08979D38u; r_a1 = s5;
        psp_func_08979AB8(); FRAME308_PROF(0x08979C3Cu);
    } else {
        r_ra = 0x08979D7Cu; psp_cpu.pc = 0x08979D78u;
        psp_func_08979B98(); FRAME308_PROF(0x08979C3Cu);
    }
    r_a0 = s2 & 0xFFFFFFF0u;
    psp_write8(node + 3, (uint8_t)r_a0);
    r_s0 = psp_read32(sp + 0); r_s1 = psp_read32(sp + 4); r_s2 = psp_read32(sp + 8);
    r_s3 = psp_read32(sp + 12); r_s4 = psp_read32(sp + 16); r_s5 = psp_read32(sp + 20);
    r_ra = psp_read32(sp + 24); r_sp = sp + 32u;
    sho_frame308_n[3]++;
}
''',
}


PRE = r'''
#ifndef FRAME308_PROF
extern uint64_t sho_frame308_n[4];
#ifdef psp_fadd
#define FRAME308_PROF(a) (sho_prof_fn = (a))
#else
#define FRAME308_PROF(a) ((void)0)
#endif
#endif
'''


def prepare(source):
    for a, code in NATIVE.items():
        w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if w in source:
            assert source.count(w) == 1, a
            source = source.replace(w, PRE + code)
    return source
