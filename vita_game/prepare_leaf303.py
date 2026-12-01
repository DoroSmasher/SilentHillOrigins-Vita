"""Claude 303: native selected-matrix leaves (REA audit R1, category A).

  0898A92C MultiplySelectedMatrixAndMarkDirty: M[sel] = M[sel] x A0, dirty bit
  0898A7E4 ComposeCameraRelativeMatrix: A0 = (M[sel2] - origin) x M[sel1]

Both are 8 lv.q + one vmmul + 4 sv.q around a few words. The native version
moves each 64-byte operand with one block access (lv.q/sv.q semantics: the
address aligned down to 16) into the same VFPU registers, runs the same
psp_vmmul and leaves every GPR/FPR/VFPU/stack byte the original leaves.
Addresses that are not plain mapped RAM go to the generated body.
Applied to device lean batches (build.py) and lockstep batches (--transform)."""

NATIVE = r'''
/* ---- Claude 303 native selected-matrix leaves (vita_game/prepare_leaf303.py) ---- */
uint64_t sho_leaf303_calls[4];
static int leaf303_ram(uint32_t a){
    a=(a&~15u)&0x3FFFFFFFu;
    return a>=0x08800000u&&a<=0x0A000000u-64u&&psp_mem_mapped_span(a)>=64u;
}
static void leaf303_load(unsigned vt,uint32_t a){   /* four lv.q vt..vt+3 from a..a+63 */
    float m[16];psp_mem_read_block(m,a&~15u,64);
    for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)psp_cpu.v[vt+c*32+i]=m[c*4+i];
}
static void leaf303_store(unsigned vt,uint32_t a){  /* four sv.q vt..vt+3 to a..a+63 */
    float m[16];
    for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)m[c*4+i]=psp_cpu.v[vt+c*32+i];
    psp_mem_write_block(a&~15u,m,64);
}
void psp_func_0898A92C(void) {
    PSP_ENTER(0x0898A92Cu);   /* probe first, as the original; a decline re-enters the body */
    const uint32_t idx=psp_read32(0x08D8D494u),sel=psp_read32(0x08D8D498u+psp_sll(idx,2));
    if(!leaf303_ram(sel)||!leaf303_ram(r_a0)||((sel|r_a0)&15u)){sho_leaf303_calls[1]++;psp_body_0898A92C(0x0898A92Cu);return;}
    const uint32_t t0=psp_read32(0x08D8D4A8u),a1=t0|psp_sll(1u,idx);
    psp_write32(0x08D8D4A8u,a1);
    leaf303_load(20,sel);leaf303_load(24,r_a0);
    psp_vmmul(28,52,24,4);
    leaf303_store(28,sel);
    r_a1=a1;r_a2=sel;r_a3=0x08D90000u;r_t0=t0;r_t1=1u;
    sho_leaf303_calls[0]++;
}
void psp_func_0898A7E4(void) {
    PSP_ENTER(0x0898A7E4u);
    const uint32_t src=psp_read32(0x08D8D4A0u),right=psp_read32(0x08D8D49Cu),sp=r_sp-64u;
    if(!leaf303_ram(src)||!leaf303_ram(right)||!leaf303_ram(sp)||!leaf303_ram(r_a0)||((src|right|sp|r_a0)&15u)){
        sho_leaf303_calls[3]++;psp_body_0898A7E4(0x0898A7E4u);return;}
    uint32_t w[16];psp_mem_read_block(w,src,64);
    const float ox=psp_read_f32(0x08D8B580u),oy=psp_read_f32(0x08D8B584u),oz=psp_read_f32(0x08D8B588u);
    float x,y,z;memcpy(&x,&w[12],4);memcpy(&y,&w[13],4);memcpy(&z,&w[14],4);
    const uint32_t a3=w[12],t0=w[13],t1=w[14];
    x=psp_fsub(x,ox);if(psp_fpu_trap_pending())psp_unimplemented(0x0898A888u,"FPU exception");
    y=psp_fsub(y,oy);if(psp_fpu_trap_pending())psp_unimplemented(0x0898A898u,"FPU exception");
    z=psp_fsub(z,oz);if(psp_fpu_trap_pending())psp_unimplemented(0x0898A8A8u,"FPU exception");
    memcpy(&w[12],&x,4);memcpy(&w[13],&y,4);memcpy(&w[14],&z,4);
    psp_mem_write_block(sp,w,64);
    leaf303_load(20,right);leaf303_load(24,sp);
    psp_vmmul(28,52,24,4);
    leaf303_store(28,r_a0);
    r_a1=right;r_a2=0x08D8B578u;r_a3=a3;r_t0=t0;r_t1=t1;
    psp_cpu.f[12]=z;psp_cpu.f[13]=ox;psp_cpu.f[14]=oy;psp_cpu.f[15]=oz;
    sho_leaf303_calls[2]++;
}
'''

WRAPPERS = ('void psp_func_0898A92C(void) { psp_body_0898A92C(0x0898A92Cu); }',
            'void psp_func_0898A7E4(void) { psp_body_0898A7E4(0x0898A7E4u); }')


def prepare(source):
    if not all(w in source for w in WRAPPERS):
        return source
    for w in WRAPPERS:
        assert source.count(w) == 1, w
    # 0898A7E4 precedes 0898A92C in the batch: the helpers and 0898A7E4 take
    # 0898A7E4's wrapper place, 0898A92C its own, so the batch splitter keeps
    # each beside its static body.
    head, rest = NATIVE.split('void psp_func_0898A92C(void) {', 1)
    a92c, a7e4 = rest.split('void psp_func_0898A7E4(void) {', 1)
    source = source.replace(WRAPPERS[1], head + 'void psp_func_0898A7E4(void) {' + a7e4)
    return source.replace(WRAPPERS[0], 'void psp_func_0898A92C(void) {' + a92c)
