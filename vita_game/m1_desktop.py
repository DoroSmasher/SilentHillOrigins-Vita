"""Desktop prelude for frozen Claude M1; rewritten statements stay unchanged."""
from pathlib import Path
import hashlib,importlib.util,json

INPUTS=Path(__file__).resolve().parent/'tests/m1_inputs'
manifest=json.loads((INPUTS/'manifest.json').read_text())
for name,digest in manifest['files'].items():
    assert hashlib.sha256((INPUTS/name).read_bytes()).hexdigest()==digest,name
spec=importlib.util.spec_from_file_location('frozen_m1',INPUTS/'prepare_fpu229.py')
module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
PRELUDE='''
/* C77 floating-point call bindings only; no lean scheduler/probe changes. */
#include "fpu229.h"
float sho_f177_add(float,float),sho_f177_sub(float,float),sho_f177_mul(float,float),sho_f177_div(float,float);
#define psp_fadd(a,b) sho_f177_add((a),(b))
#define psp_fsub(a,b) sho_f177_sub((a),(b))
#define psp_fmul(a,b) sho_f177_mul((a),(b))
#define psp_fdiv(a,b) sho_f177_div((a),(b))
'''
def baseline(source):
    anchor='#include "sho_funcs.h"\n'
    assert source.count(anchor)==1
    return source.replace(anchor,anchor+PRELUDE,1)
def prepare(source):
    source,stats=module.prepare(source)
    return baseline(source),stats
