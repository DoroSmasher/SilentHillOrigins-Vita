"""s1: the game's particle system (ClimaxP1 / ParticleX) runs as a Vita
subsystem (ptx_native.c). The frame-level entries go there; the per-emitter
guest functions below them are no longer reached and only count, so the PERF
PTX line shows they stay at zero. SHO_PTX_NATIVE=0 leaves the guest system.
s1b: A/B (ux0:data/sho_native/ptx.txt, read once at boot -> sho_ptx_on): each routed
entry runs the game's body while the file says 0; 088EC5A8 runs both (the
game's own set fields stay valid for a switch)."""
import os

ROUTES = (
    ('088F1E24', 'sho_ptx_handle_update'),   # ParticleX_Handle update (f12, f13, a0)
    ('088F1F10', 'sho_ptx_handle_prime'),    # ParticleX_Handle prime (f12, a0)
    ('088F3124', 'sho_ptx_render_object'),   # one object's item tree, in the sorted transparent list
    ('088EC5A8', 'sho_ptx_set_initialise'),  # ClimaxP1InitialiseStdEmitter: the set (re)starts
    ('08863E34', 'sho_cloud_update'),        # s1b: a cloud field's update (cloud_native.c)
    ('088647AC', 'sho_cloud_draw_mask'),     # s1b: layer A into the native fog mask
    ('08864ED4', 'sho_cloud_draw_lit'),      # s1b: layer B, the flashlight-lit sprites
)
OBSERVE = (('088F1138', 'sho_ptx_set_destroy'),)   # the set is freed: forget it, then the game's body
# Old entries, in the order of sho_ptx_old_calls[].
COUNTED = ('088F12E0', '088EE0EC', '088F2838', '088EC734', '088F11EC', '088F3050', '088F1A6C', '088EC8C0')
DECL = 'extern uint32_t sho_ptx_on; extern uint64_t sho_ptx_old_calls[16];\n'


def _wrap(addr):
    return 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (addr, addr, addr)


def enabled():
    return os.environ.get('SHO_PTX_NATIVE', '1') != '0'


def prepare(source):
    if not enabled():
        return source
    for addr, fn in ROUTES:
        w = _wrap(addr)
        if w in source:
            assert source.count(w) == 1, addr
            if addr == '088EC5A8':
                body = '%s(); psp_body_%s(0x%su);' % (fn, addr, addr)
            else:
                body = 'if (sho_ptx_on) %s(); else psp_body_%s(0x%su);' % (fn, addr, addr)
            source = source.replace(w, DECL + 'void %s(void);\nvoid psp_func_%s(void) { %s }' % (fn, addr, body))
    for addr, fn in OBSERVE:
        w = _wrap(addr)
        if w in source:
            assert source.count(w) == 1, addr
            source = source.replace(w, 'void %s(void);\nvoid psp_func_%s(void) { %s(); psp_body_%s(0x%su); }' % (fn, addr, fn, addr, addr))
    for i, addr in enumerate(COUNTED):
        w = _wrap(addr)
        if w in source:
            assert source.count(w) == 1, addr
            source = source.replace(w, DECL + 'void psp_func_%s(void) { sho_ptx_old_calls[%d]++; psp_body_%s(0x%su); }' % (addr, i, addr, addr))
    return source
