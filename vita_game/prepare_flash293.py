"""Claude 293 (D13): the frame orchestrator 0887FC84 without the PSP light.

REA 0887FC84 builds the indoor/outdoor scene: main scene (08965B9C at
0887FD68), then the PSP technique: aux target and size (08848BD4, 0898B390,
0897ECBC), the scene again into the aux target (089655D0 0x82, 08965B9C 0x20
and 8), the cookie 08847EFC, the volume and receivers 08847100, smoothing
08848BE8 and the main *= aux multiply 088EB4E4. Each listed jal site gets
`if(!sho_flash293_skip(site))`; the delay-slot instruction before the call
still runs. Everything else of the function is the generated code as is.

Markers for the native light (flash293.c): BEGIN at the entry of 0887FC84
(the main scene's draws come from its earlier calls: the 08965B9C call at
0887FD68 adds nothing to the list, lockstep probe 293b), END right after that
call, before the characters (08953808), which the PSP draws after the
multiply; SHADOW_BEGIN/END around the light-view depth pass 08846984. Each writes one tagged GE NOP into the game's list, so the renderer
sees the light at its exact place in the command stream.

prepare(source) -> (source, stats) for build.py / build_lockstep.py."""

FUNCTION = 'psp_body_0887FC84'
SITES = {
    # outdoor (089EE905 != 0)
    0x0887FD94: '08848BD4', 0x0887FD9C: '0898B390', 0x0887FDA4: '0897ECBC',
    0x0887FDAC: '08847EFC', 0x0887FDB4: '0898B390',
    # building (089EE905 == 0)
    0x0887FDD0: '08848BD4', 0x0887FDD8: '0898B390', 0x0887FDE0: '0897ECBC',
    # both: aux scene, cookie (building), volume/receivers, smoothing, multiply
    0x0887FDF0: '089655D0', 0x0887FE00: '08965B9C', 0x0887FE10: '08965B9C',
    0x0887FE24: '08847EFC', 0x0887FE2C: '0898B390', 0x0887FE34: '08847100',
    0x0887FE78: '08848BE8', 0x0887FE8C: '088EB4E4',
}
MAIN_SCENE = (0x0887FD68, '08965B9C')
SHADOW = 'void psp_func_08846984(void) { psp_body_08846984(0x08846984u); }'
# fog1: the outdoor scene 08880008(zone, ..., composite) announces itself to
# the native renderer (flash293.c sho_flash293_fog), before any of its draws.
FOG = 'void psp_func_08880008(void) { psp_body_08880008(0x08880008u); }'
# vrw167 B: the street scene 08880008's fog-mask sectors pass, 089655D0(camera, 0x83) (vrw_game_fog.inc)
STREET = 'psp_body_08880008'
STREET_SITE = (0x08880128, '089655D0')
# vrw169: after the street's world draw (089655D0(camera, 0x68), jal at 0888006C) the fog's layer A goes to the worker (vrw_game_fog.inc sho_fog_kick)
STREET_KICK = (0x0888006C, '089655D0')
PRELUDE = ('extern int sho_flash293_skip(uint32_t site);   /* Claude 293 */\n'
           'extern void sho_flash293_done(uint32_t site);\n'
           'extern void sho_fog_kick(void);   /* vrw169 */\n'
           'extern void sho_flash293_mark(unsigned kind);\n'
           'extern void sho_flash293_fog(uint32_t zone, uint32_t composite);\n')
WEAK = ('\n__attribute__((weak)) int sho_flash293_skip(uint32_t site){(void)site;return 1;}\n'
        '__attribute__((weak)) void sho_flash293_mark(unsigned kind){(void)kind;}\n'
        '__attribute__((weak)) void sho_flash293_done(uint32_t site){(void)site;}\n'
        '__attribute__((weak)) void sho_fog_kick(void){}\n'
        '__attribute__((weak)) void sho_flash293_fog(uint32_t zone, uint32_t composite){(void)zone;(void)composite;}\n')


def call_at(body, site, fn):
    comment = '/* %08X  jal        0x%s */' % (site, fn)
    at = body.find(comment)
    assert at >= 0, 'jal site %08X %s' % (site, fn)
    call = 'psp_func_%s();' % fn
    k = body.find(call, at)
    assert k >= 0 and body.count('jal', at + len(comment), k) == 0, 'call after %08X' % site
    return k, call


def prepare(source):
    stats = {'flash293_sites': 0, 'flash293_shadow': 0, 'flash293_fog': 0, 'flash293_street': 0}
    start = source.find('static void %s(uint32_t _entry) {' % STREET)
    if start >= 0:
        end = source.index('\n}\n', start) + 3
        body = source[start:end]
        k, call = call_at(body, *STREET_KICK)
        body = body[:k] + call + 'sho_fog_kick();' + body[k + len(call):]
        k, call = call_at(body, *STREET_SITE)
        guarded = 'if(!sho_flash293_skip(0x%08Xu)){psp_func_%s();sho_flash293_done(0x%08Xu);}' % (STREET_SITE[0], STREET_SITE[1], STREET_SITE[0])
        body = body[:k] + guarded + body[k + len(call):]
        source = source[:start] + body + source[end:]
        stats['flash293_street'] = 1
    start = source.find('static void %s(uint32_t _entry) {' % FUNCTION)
    if start >= 0:
        end = source.index('\n}\n', start) + 3
        body = source[start:end]
        for site, fn in sorted(SITES.items()):
            k, call = call_at(body, site, fn)
            guarded = 'if(!sho_flash293_skip(0x%08Xu))psp_func_%s();' % (site, fn)
            body = body[:k] + guarded + body[k + len(call):]
            stats['flash293_sites'] += 1
        # the true entry only: re-entries jump to their own labels
        assert body.count('\nL_0887FC84:') == 1
        k = body.index('\n', body.index('\nL_0887FC84:') + 1) + 1
        body = body[:k] + '    sho_flash293_mark(1u);\n' + body[k:]
        k, call = call_at(body, *MAIN_SCENE)
        body = body[:k] + call + 'sho_flash293_mark(2u);' + body[k + len(call):]
        assert stats['flash293_sites'] == len(SITES)
        source = source[:start] + body + source[end:]
    if SHADOW in source:
        assert source.count(SHADOW) == 1
        source = source.replace(SHADOW, 'void psp_func_08846984(void) { sho_flash293_mark(3u); '
                                'psp_body_08846984(0x08846984u); sho_flash293_mark(4u); }')
        stats['flash293_shadow'] = 1
    if FOG in source:
        assert source.count(FOG) == 1
        source = source.replace(FOG, 'void psp_func_08880008(void) { sho_flash293_fog(r_a0, r_a2); '
                                'psp_body_08880008(0x08880008u); }')
        stats['flash293_fog'] = 1
    if stats['flash293_sites'] or stats['flash293_shadow'] or stats['flash293_fog'] or stats['flash293_street']:
        anchor = '#include "sho_funcs.h"\n'
        assert source.count(anchor) == 1
        source = source.replace(anchor, anchor + PRELUDE, 1) + WEAK
    return source, stats
