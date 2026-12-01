"""Claude 303: route 0884723C (flashlight volume) to the native vol303.inc.

The generated body stays as the fallback for any call the native code
declines (pool capacity, transform callback, first sight of a trig input).
Proof: vita_game/tests/vol303_shadow_lockstep.py (route 184/184 identical).
Not route-exact: the native code leaves other caller-saved temporaries
(t4..t7) and does not write the dead stack frames of the guest callees
below sp, so a full-route run with it committing differs at checkpoint
61497 (frame 1219) in those bytes only (and in saved thread contexts that
copy them). Route proofs of later changes therefore run without vol303."""
from pathlib import Path

WRAPPER = 'void psp_func_0884723C(void) { psp_body_0884723C(0x0884723Cu); }'
NATIVE = r'''
void psp_func_0884723C(void) {
    PSP_ENTER(0x0884723Cu);
    v3_guest_trig = 1;
    if (!vol303_run(r_a0, 1)) psp_body_0884723C(0x0884723Cu);
}
'''


def prepare(source):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    vol = (Path(__file__).resolve().parent / 'vol303.inc').read_text()
    # In place of the wrapper: the batch splitter keeps it beside the static body.
    return source.replace(WRAPPER, '\n#include <psprecomp/mem.h>\n' + vol + NATIVE)
