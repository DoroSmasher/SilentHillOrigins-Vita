"""Fable s3 (2026-11-02): route the world render walk and object world
placement to the host scene (world_scene_native.c). Runs after
prepare_world_link: the final definition of each function (generated wrapper
or P75 route) is renamed sho_ws_prev_X and stays the runtime A/B fallback.
The internals of the old walk get an entry counter (PERF WORLD_SCENE
old_entries, expected 0 with the subsystem on)."""
import re

ROUTES = ('089655D0', '08965B9C', '08962B78', '08963DD8', '08964C24', '08963D88', '08963D08', '08962BB8')
COUNTED = ('08964A6C', '0896554C', '08965438', '08962324', '08962270')


def _rename(source, fn):
    found = list(re.finditer(r'^void psp_func_%s\(void\)\s*\{' % fn, source, re.M))
    if not found:
        return source, False
    m = found[-1]
    return source[:m.start()] + 'void sho_ws_prev_%s(void) {' % fn + source[m.end():], True


def prepare(source):
    for fn in ROUTES:
        source, ok = _rename(source, fn)
        if ok:
            source += ('\nvoid sho_ws_prev_%s(void);\nvoid sho_ws_%s(void);\n'
                       'void psp_func_%s(void) { sho_ws_%s(); }   /* Fable s3 */\n' % (fn, fn, fn, fn))
    for i, fn in enumerate(COUNTED):
        source, ok = _rename(source, fn)
        if ok:
            source += ('\nextern unsigned sho_ws_old_calls[5];\nvoid sho_ws_prev_%s(void);\n'
                       'void psp_func_%s(void) { sho_ws_old_calls[%d]++; sho_ws_prev_%s(); }   /* Fable s3 */\n' % (fn, fn, i, fn))
    return source
