"""Claude 306: native 08964C24 LinkObjectIntoOverlappingTreeLeaves (REA R1, B).

RenderWare-style world sector linking: the object's world bounding sphere
(guest 0895AB4C) gives a box; the split tree at world+0x1C is walked with a
64-entry stack; every leaf (type < 0) the box reaches gets a 24-byte link
record from the guest allocator (vtable 08CF8634+0x118, arg 0x30507) put at
the head of the leaf's list (+0x38) and of the object's list (+0x64).

The walk runs in host locals with the same COP1 compares (psp_fcmp 12 / c.lt,
so fcr31 matches) and box helpers. Route-exact: the original's frame (saved
registers, box, the 64-entry stack) is written where it writes it, every
register it sets is set (before each guest call: the allocator suspends
interrupts, an HLE checkpoint) and the guest calls get its sp, ra and pc.
Proof: full lockstep route, all checkpoints identical."""

NATIVE = r'''
/* ---- Claude 306 native 08964C24 (vita_game/prepare_tree306.py) ---- */
uint64_t sho_tree306_n[2];   /* calls, links made */
#ifdef psp_fadd
#define TREE306_PROF(a) (sho_prof_fn = (a))
#else
#define TREE306_PROF(a) ((void)0)
#endif
#ifndef TREE306_ENTER
#define TREE306_ENTER(a) PSP_ENTER(a)
#endif
#define TREE306_TRAP(pc) do { if (psp_fpu_trap_pending()) psp_unimplemented((pc), "FPU exception"); } while (0)
static void tree306_run(void) {
    const uint32_t world = r_a0, atom = r_a1, sp = r_sp - 320u;
    /* prologue: the original's frame (saved registers at sp+280..316) */
    psp_write32(sp + 280, r_s0); psp_write32(sp + 284, r_s1); psp_write32(sp + 288, r_s2);
    psp_write32(sp + 292, r_s3); psp_write32(sp + 296, r_s4); psp_write32(sp + 300, r_s5);
    psp_write32(sp + 304, r_s6); psp_write32(sp + 308, r_s7); psp_write32(sp + 312, r_fp);
    psp_write32(sp + 316, r_ra);
    r_sp = sp; r_s0 = atom; r_s2 = world; r_s1 = 0;
    r_ra = 0x08964C64u; r_a0 = atom; psp_cpu.pc = 0x08964C60u;
    psp_func_0895AB4C(); TREE306_PROF(0x08964C24u);
    const uint32_t s = r_v0;
    const float cx = psp_read_f32(s + 0), cy = psp_read_f32(s + 4), cz = psp_read_f32(s + 8);
    float box[6];                                   /* lo x,y,z then hi x,y,z (sp+256) */
    box[0] = psp_fsub(cx, psp_read_f32(s + 12)); TREE306_TRAP(0x08964CC0u);
    box[1] = psp_fsub(cy, psp_read_f32(s + 12)); TREE306_TRAP(0x08964CD0u);
    box[2] = psp_fsub(cz, psp_read_f32(s + 12)); TREE306_TRAP(0x08964CE0u);
    box[3] = psp_fadd(cx, psp_read_f32(s + 12)); TREE306_TRAP(0x08964CECu);
    box[4] = psp_fadd(cy, psp_read_f32(s + 12)); TREE306_TRAP(0x08964CF8u);
    const float rr = psp_read_f32(s + 12);
    box[5] = psp_fadd(cz, rr); TREE306_TRAP(0x08964D08u);
    for (unsigned i = 0; i < 6; i++) psp_write_f32(sp + 256 + 4 * i, box[i]);
    psp_cpu.f[15] = cz; psp_cpu.f[16] = cy; psp_cpu.f[17] = cy;
    float f12 = box[5], f13 = rr, f14 = cx;
    uint32_t a0 = psp_f32_to_bits(cz), a1 = psp_f32_to_bits(cy);
    uint32_t node = psp_read32(world + 28);
    int32_t depth = 0;
    r_s3 = 0x08D00000u; r_s4 = 0x08D80000u; r_s5 = 0x00030507u; r_s6 = atom + 100u;
    r_s7 = sp + 256u; r_fp = sp + 268u;
    do {
        const uint32_t type = psp_read32(node + 0);
        if ((int32_t)type < 0) {                     /* leaf: link the object */
            const uint32_t vt = psp_read32(0x08CF8634u), off = psp_read32(0x08D7B09Cu);
            const uint32_t fn = psp_read32(vt + 280u);
            r_a0 = psp_read32(vt + off); r_a1 = 0x00030507u; r_a2 = fn;
            psp_cpu.f[12] = f12; psp_cpu.f[13] = f13; psp_cpu.f[14] = f14;
            r_s1 = (uint32_t)depth; r_s2 = node;
            r_ra = 0x08964D48u; psp_cpu.pc = 0x08964D44u;
            psp_dispatch(fn); TREE306_PROF(0x08964C24u);
            const uint32_t v = r_v0;
            psp_write32(v + 20, node);
            psp_write32(v + 8, atom);
            psp_write32(v + 0, psp_read32(node + 56));
            psp_write32(v + 4, node + 56);
            psp_write32(psp_read32(node + 56) + 4, v);
            psp_write32(node + 56, v);
            const uint32_t head = psp_read32(atom + 100);
            psp_write32(v + 16, atom + 100);
            psp_write32(v + 12, head);
            psp_write32(psp_read32(atom + 100) + 4, v + 12);
            psp_write32(atom + 100, v + 12);
            sho_tree306_n[1]++;
            a0 = sp + ((uint32_t)depth << 2); a1 = v + 12;
            node = psp_read32(a0); depth--;
        } else {
            f13 = psp_read_f32(sp + 256 + type);     /* lo */
            f14 = psp_read_f32(node + 16);
            f12 = psp_read_f32(node + 20);
            a0 = node;
            const int lt = psp_fcmp(12, f13, f14); psp_fpu_set_cond(lt); TREE306_TRAP(0x08964DB8u);
            a1 = sp + 268 + type;
            f13 = psp_read_f32(a1);                  /* hi */
            const int b = psp_fcmp(12, f12, f13); psp_fpu_set_cond(b); TREE306_TRAP(lt ? 0x08964DC4u : 0x08964DECu);
            if (lt) {
                const uint32_t left = psp_read32(node + 8);
                if (b) {
                    depth++; a0 = psp_read32(node + 12); a1 = sp + ((uint32_t)depth << 2);
                    psp_write32(a1, a0);
                }
                node = left;
            } else if (b) node = psp_read32(node + 12);
            else { a0 = sp + ((uint32_t)depth << 2); node = psp_read32(a0); depth--; }
        }
        if (depth >= 0) PSP_LOOP(0x08964D20u);
    } while (depth >= 0);
    r_a0 = a0; r_a1 = a1;
    psp_cpu.f[12] = f12; psp_cpu.f[13] = f13; psp_cpu.f[14] = f14;
    r_s0 = psp_read32(sp + 280); r_s1 = psp_read32(sp + 284); r_s2 = psp_read32(sp + 288);
    r_s3 = psp_read32(sp + 292); r_s4 = psp_read32(sp + 296); r_s5 = psp_read32(sp + 300);
    r_s6 = psp_read32(sp + 304); r_s7 = psp_read32(sp + 308); r_fp = psp_read32(sp + 312);
    r_ra = psp_read32(sp + 316); r_sp = sp + 320u;
    sho_tree306_n[0]++;
}
void psp_func_08964C24(void) {
    TREE306_ENTER(0x08964C24u);
    tree306_run();
}
'''

WRAPPER = 'void psp_func_08964C24(void) { psp_body_08964C24(0x08964C24u); }'


def prepare(source, native=NATIVE):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    # In place of the wrapper: the batch splitter keeps it beside the static body.
    return source.replace(WRAPPER, native)
