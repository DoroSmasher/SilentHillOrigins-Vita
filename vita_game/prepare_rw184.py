"""Annotate standard RW callback/replay scope, preserving each original body."""
import os,re
def prepare(source):
    changed=0
    names=('0896B728','08965D24')
    if os.environ.get('SHO_VRW')=='1':names=names[1:]   # the first is the Vita driver's (prepare_vrw.py): its wrapper stays as generated
    for name in names:
        pattern=r'(void psp_func_'+name+r'\(void\) \{)([^{}]*)(\})'
        def scope(m):
            nonlocal changed
            changed+=1
            return m[1]+f' sho_rw184_scope rw184 __attribute__((cleanup(sho_rw184_leave)))={{sho_rw184_enter(0x{name}u)}};'+m[2]+m[3]
        source=re.sub(pattern,scope,source)
    return ('#include "rw184.h"\n'+source) if changed else source
