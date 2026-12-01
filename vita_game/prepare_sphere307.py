"""Claude 307: native 0895AB4C RefreshWorldBoundingSphere (REA R1, B).

  if (o->flags4C & 2) 0895BA38(o);           refresh the local sphere
  if (089769D8(frame) || (o->byte3 & 1)) {    frame dirty or sphere stale
      m = 08976CA0(frame);                    the frame's LTM
      089962C8(o+0x2C, o+0x1C, m);            transform the centre
      radius +0x38 = +0x28 * (m->flags & 3 == 3 ? 1 : sqrt(max column length^2));
      o->byte3 &= ~1; }
  return o+0x2C;

Route-exact: the original's 32-byte frame (saved s0..s2, ra) is written,
every register it sets is set before each guest call and at return, the
guest calls get its sp, ra and pc; COP1 through the same helpers in the same
order (fcr31 identical). Proof: full lockstep route, all checkpoints identical."""

NATIVE = r'''
/* ---- Claude 307 native 0895AB4C (vita_game/prepare_sphere307.py) ---- */
uint64_t sho_sphere307_n[2];   /* calls, recomputed */
#ifdef psp_fadd
#define SPH307_PROF(a) (sho_prof_fn = (a))
#else
#define SPH307_PROF(a) ((void)0)
#endif
#define SPH307_TRAP(pc) do { if (psp_fpu_trap_pending()) psp_unimplemented((pc), "FPU exception"); } while (0)
void psp_func_0895AB4C(void) {
    PSP_ENTER(0x0895AB4Cu);
    const uint32_t o = r_a0, sp = r_sp - 32u;
    psp_write32(sp + 12, r_s2);
    const uint32_t frame = psp_read32(o + 4);
    const uint32_t a1 = psp_read32(o + 76) & 2u;
    psp_write32(sp + 8, r_s1);
    psp_write32(sp + 4, r_s0);
    psp_write32(sp + 16, r_ra);
    r_sp = sp; r_s2 = frame; r_s1 = o + 44u; r_s0 = o; r_a1 = a1;
    if (a1) {
        r_ra = 0x0895AB80u; psp_cpu.pc = 0x0895AB7Cu; r_a0 = o;
        psp_func_0895BA38(); SPH307_PROF(0x0895AB4Cu);
    }
    r_ra = 0x0895AB88u; psp_cpu.pc = 0x0895AB84u; r_a0 = frame;
    psp_func_089769D8(); SPH307_PROF(0x0895AB4Cu);
    int run = r_v0 != 0;
    if (!run) { r_a0 = psp_read8(o + 3) & 1u; run = r_a0 != 0; }
    if (run) {
        r_ra = 0x0895ABA8u; psp_cpu.pc = 0x0895ABA4u; r_a0 = frame;
        psp_func_08976CA0(); SPH307_PROF(0x0895AB4Cu);
        const uint32_t m = r_v0;
        r_s2 = m; r_a1 = o + 28u; r_a0 = o + 44u; r_ra = 0x0895ABBCu; psp_cpu.pc = 0x0895ABB8u; r_a2 = m;
        psp_func_089962C8(); SPH307_PROF(0x0895AB4Cu);
        const uint32_t a2 = psp_read32(m + 12) & 3u;
        float f12 = psp_read_f32(o + 40);
        uint32_t b;
        if (a2 == 3u) {
            b = psp_read8(o + 3);
            psp_write_f32(o + 56, f12);
            r_a2 = a2;
        } else {
            float f13 = psp_read_f32(m + 0), f14 = psp_read_f32(m + 4);
            f13 = psp_fmul(f13, f13);
            float f15 = psp_read_f32(m + 16);
            f14 = psp_fmul(f14, f14);
            float f16 = psp_read_f32(m + 20);
            f15 = psp_fmul(f15, f15);
            float f17 = psp_read_f32(m + 32), f18 = psp_read_f32(m + 8);
            f16 = psp_fmul(f16, f16);
            float f19 = psp_read_f32(m + 36);
            f17 = psp_fmul(f17, f17);
            f13 = psp_fadd(f13, f14);
            float f0 = psp_read_f32(m + 24);
            f19 = psp_fmul(f19, f19);
            const float f2 = psp_read_f32(m + 40);
            f15 = psp_fadd(f15, f16);
            f0 = psp_fmul(f0, f0);
            f14 = psp_fmul(f2, f2);
            f17 = psp_fadd(f17, f19);
            f18 = psp_fmul(f18, f18);
            f15 = psp_fadd(f15, f0);
            f14 = psp_fadd(f17, f14);
            f13 = psp_fadd(f13, f18);
            SPH307_TRAP(0x0895AC3Cu);
            f16 = f14;
            int c = psp_fcmp(12, f15, f16); psp_fpu_set_cond(c); SPH307_TRAP(0x0895AC40u);
            if (!c) f16 = f15;
            c = psp_fcmp(12, f13, f16); psp_fpu_set_cond(c); SPH307_TRAP(0x0895AC50u);
            if (c) {
                f13 = f14;
                c = psp_fcmp(12, f15, f13); psp_fpu_set_cond(c); SPH307_TRAP(0x0895AC5Cu);
                if (!c) f13 = f15;
            }
            f13 = psp_fsqrt_cop1(f13); SPH307_TRAP(0x0895AC74u);
            f12 = psp_fmul(f12, f13); SPH307_TRAP(0x0895AC78u);
            psp_write_f32(o + 56, f12);
            b = psp_read8(o + 3);
            psp_cpu.f[0] = f0; psp_cpu.f[2] = f2; psp_cpu.f[13] = f13; psp_cpu.f[14] = f14;
            psp_cpu.f[15] = f15; psp_cpu.f[16] = f16; psp_cpu.f[17] = f17; psp_cpu.f[18] = f18; psp_cpu.f[19] = f19;
            r_a2 = m + 32u;
        }
        psp_cpu.f[12] = f12;
        r_a1 = b;
        r_a0 = b & 0xFFFFFFFEu;
        psp_write8(o + 3, (uint8_t)r_a0);
        sho_sphere307_n[1]++;
    }
    r_v0 = o + 44u;
    r_s0 = psp_read32(sp + 4); r_s1 = psp_read32(sp + 8); r_s2 = psp_read32(sp + 12);
    r_ra = psp_read32(sp + 16); r_sp = sp + 32u;
    sho_sphere307_n[0]++;
}
'''

WRAPPER = 'void psp_func_0895AB4C(void) { psp_body_0895AB4C(0x0895AB4Cu); }'


def prepare(source):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    # In place of the wrapper: the batch splitter keeps it beside the static body.
    return source.replace(WRAPPER, NATIVE)
