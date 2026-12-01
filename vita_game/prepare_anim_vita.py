"""Fable s2: route the game's billboard walk 088E31AC to the Vita animation
subsystem (anim_vita.c) and count entries of the guest functions it replaces
(088E2AB0, 08976E54) for the PERF ANIM_VITA line. Advance and pose enter the
subsystem from the A1 adapters (animation_a1.c, -DSHO_ANIM_VITA)."""
DECL = ('int va_billboards(uint32_t root, uint32_t camera);\n'
        'extern unsigned long long va_guest_entries[];\n')
WRAPPERS = {
    'void psp_func_088E31AC(void) { psp_body_088E31AC(0x088E31ACu); }':
        'void psp_func_088E31AC(void) { if (va_billboards(r_a0, r_a1)) return; va_guest_entries[7]++; psp_body_088E31AC(0x088E31ACu); }',
    'void psp_func_088E2AB0(void) { psp_body_088E2AB0(0x088E2AB0u); }':
        'void psp_func_088E2AB0(void) { va_guest_entries[0]++; psp_body_088E2AB0(0x088E2AB0u); }',
    'void psp_func_08976E54(void) { psp_body_08976E54(0x08976E54u); }':
        'void psp_func_08976E54(void) { va_guest_entries[1]++; psp_body_08976E54(0x08976E54u); }',
}
def prepare(source):
    hits = [w for w in WRAPPERS if w in source]
    if not hits:
        return source
    first = min(source.index(w) for w in hits)
    source = source[:first] + DECL + source[first:]
    for w in hits:
        assert source.count(w) == 1, w
        source = source.replace(w, WRAPPERS[w])
    return source
