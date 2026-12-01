"""Entry-specialize the indexed vertex packing chain; retain interior entries."""
import re
from prepare_lean import lean, PRELUDE, TAG_PRELUDE, GUEST_TAGS

NAMES=('0896CA00','0896CABC','0896CBE4','0896C8E4','08955BF0')

def prepare(source):
    for name in NAMES:
        old=f'void psp_func_{name}(void) {{ psp_body_{name}(0x{name}u); }}'
        if old in source:
            assert source.count(old)==1
            source=source.replace(old,f'extern void sho_pack134_{name}(void);\nvoid psp_func_{name}(void) {{ sho_pack134_{name}(); }}')
    return source

def bodies(sources):
    result={}
    for source in sources:
        text=lean(source)[0]
        for name in NAMES:
            match=re.search(rf'^static void psp_body_{name}\(uint32_t _entry\) \{{\n.*?^\}}\n',text,re.M|re.S)
            if match:result[name]=match[0]
    assert set(result)==set(NAMES)
    return result

def native_source(sources):
    original=bodies(sources)
    text='#include "sho_funcs.h"\n#include <psprecomp/mem.h>\n#include <stdio.h>\n'+PRELUDE
    if GUEST_TAGS:text+=TAG_PRELUDE
    # This separately emitted unit never passed prepare_c77. Use the already
    # established compact COP1 calls and omit per-operation volatile tags,
    # just like ordinary generated game units; retain function-level samples.
    text+='''
#undef SHO_TAGV
#undef SHO_TAG0
#define SHO_TAGV(tag,fn,...) ((fn)(__VA_ARGS__))
#define SHO_TAG0(tag,fn,...) ((fn)(__VA_ARGS__))
float sho_f177_add(float,float),sho_f177_sub(float,float),sho_f177_mul(float,float),sho_f177_div(float,float);
#undef psp_fadd
#undef psp_fsub
#undef psp_fmul
#undef psp_fdiv
#define psp_fadd(a,b) sho_f177_add((a),(b))
#define psp_fsub(a,b) sho_f177_sub((a),(b))
#define psp_fmul(a,b) sho_f177_mul((a),(b))
#define psp_fdiv(a,b) sho_f177_div((a),(b))
'''
    text+='#include "guest_pack134.h"\n'
    for name in NAMES:
        body=original[name]
        body=body[body.index(f'L_{name}: ;'):]
        body=f'void sho_pack134_{name}(void) {{\n PSP_ENTER(0x{name}u);\n pack134_calls[{NAMES.index(name)}]++;\n'+body
        if name=='08955BF0':body=body.replace('L_08955D88: ;','L_08955D88: ; pack134_vertices++;')
        for callee in NAMES:body=body.replace(f'psp_func_{callee}();',f'sho_pack134_{callee}();')
        text+=body+'\n'
    text+='''void sho_guest134_report(unsigned long long frame){
 fprintf(stderr,"PERF GUEST134 frame=%llu drivers=%llu vertices=%llu uv=%llu colour=%llu normal=%llu position=%llu exact_writes=1 original_probes=1\\n",frame,
 (unsigned long long)pack134_calls[4],(unsigned long long)pack134_vertices,
 (unsigned long long)pack134_calls[0],(unsigned long long)pack134_calls[1],
 (unsigned long long)pack134_calls[2],(unsigned long long)pack134_calls[3]);
 memset(pack134_calls,0,sizeof pack134_calls);pack134_vertices=0;
}
'''
    from prepare_guest137 import prepare as private_chain
    return private_chain(text)
