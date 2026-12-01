"""P75 (Claude, 2026-10-31): route the object world-link functions to the
semantic world_link_native.c (replaces the route-exact c306/c307 ports). The
final definition of each is renamed and left unused; the generated bodies
stay for their continuation labels."""
import re

ROUTES = {
    '08963DD8': 'sho_world_link_object_sync',
    '08964C24': 'sho_world_link_tree',
    '0895AB4C': 'sho_world_link_sphere',
    # P82: light sector linking and the flashlight render loop (light_native.c)
    '08963B00': 'sho_light_sync',
    '089650FC': 'sho_light_link',
    '08880834': 'sho_torch_render',
}


def prepare(source):
    import os
    routes = dict(ROUTES)
    if os.environ.get('SHO_STATIC_BATCH_NATIVE') == '1' and os.environ.get('SHO_NGU_NO_SHADOW') == '1':
        routes['0896BCC8'] = 'sho_rw189_static_batches'   # P83: rw189.c
    for fn, native in routes.items():
        found = list(re.finditer(r'^void psp_func_%s\(void\)\s*\{' % fn, source, re.M))
        if not found:
            continue
        m = found[-1]
        source = (source[:m.start()] + 'void sho_p75_unused_%s(void) {' % fn + source[m.end():]
                  + '\nvoid %s(void);\nvoid psp_func_%s(void) { %s(); }   /* P75 */\n' % (native, fn, native))
    return source
