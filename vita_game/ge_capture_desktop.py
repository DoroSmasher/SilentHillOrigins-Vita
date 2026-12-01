"""Pair the actual old/new GE captures inside the existing P222 oracle."""
from pathlib import Path
import re,hashlib,json,os
ROOT=Path(__file__).resolve().parent

def prepare(source,out):
    inputs=ROOT/'tests/ge_capture_inputs'
    for name,digest in json.loads((inputs/'manifest.json').read_text()).items():
        assert hashlib.sha256((inputs/name).read_bytes()).hexdigest()==digest,('Changed capture baseline',name)
    assert (inputs/'prim_inputs161.h').read_text()==(ROOT/'prim_inputs161.h').read_text(),'Capture ownership ABI changed'
    old=(ROOT/'tests/ge_capture_inputs/ge_capture161.inc').read_text()
    for name in set(re.findall(r'\b(?:sho_ge_\w+|sho_phase229_\w+|capture_span161|PH229)\b',old)):
        if name.startswith(('sho_ge_capture','sho_ge_probe','sho_phase229_')) or name in ('capture_span161','PH229'):
            old=re.sub(r'\b'+name+r'\b','baseline_'+name,old)
    (out/'capture-baseline.inc').write_bytes(old.encode())
    anchor='static void draw_prim(uint32_t type, uint32_t count) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'\n    ge_capture_verify(type,count);')
    prefix='''#define SHO_CAPTURE_PROFILE 1
#include "prim_front161.h"
#include "prim_executor161.h"
#include <psprecomp/os.h>
#include <assert.h>
static void ge_capture_verify(uint32_t,unsigned);
'''
    result=prefix+source+'\n'+(ROOT/'ge_capture_probe.inc').read_text()
    if os.environ.get('SHO_GE_FRONT_PROFILE')=='1':
        from profile_ge_front import prepare as profile_front
        result=profile_front(result)
    return result
