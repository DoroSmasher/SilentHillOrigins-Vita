"""Apply only the device's matrix transforms to the frozen desktop batches."""
import re
from pathlib import Path
from prepare_lean import lean
from prepare_matrix105 import prepare as product
from prepare_matrix106 import prepare as pair
from prepare_matrix107 import prepare as palette
def instrument(text):
    # Wrap calls, never declarations/definitions. No device source is changed.
    groups={0:['psp_mem_mapped_span','psp_mem_ptr'],1:['psp_mem_read_ptr','psp_mem_read_block'],
            2:['psp_mem_write_block','psp_mem_mark_write'],3:['sho_matrix104_get','sho_matrix104_put'],
            4:['sho_vmmul_c','m148_mul'],5:['psp_vfpu_dot','m148_check'],6:['sho_probe_slow'],7:['sho_pool_run','sho_pool_run_pair']}
    void={'psp_mem_mark_write','sho_matrix104_put','sho_vmmul_c','sho_probe_slow'}
    edits=[]
    for category,names in groups.items():
        for name in names:
            for m in re.finditer(r'\b'+name+r'\(',text):
                start=m.start();i=m.end();depth=1
                while depth:
                    if text[i]=='(':depth+=1
                    if text[i]==')':depth-=1
                    i+=1
                line=text[text.rfind('\n',0,start)+1:start]
                # Return type directly preceding an identifier denotes a declaration.
                if re.search(r'(?:void|int|float|unsigned|uint\d+_t)\s+$',line) or text[i:].lstrip().startswith('{'):continue
                macro='MATRIX_TIMED_VOID' if name in void else 'MATRIX_TIMED'
                edits.append((start,i,f'{macro}({category},{text[start:i]})'))
    for a,b,replacement in sorted(edits,reverse=True):text=text[:a]+replacement+text[b:]
    return '#include "matrix_profile.h"\n'+text
def prepare(source):
    if 'static void psp_body_08951530(' not in source and 'static void psp_body_08991D30(' not in source:return source
    # Transforms match lean comments/labels. Restrict lean conversion to these
    # two bodies: keep the original PC stores everywhere for checkpoint parity.
    names=['08951530','08991D30']
    for name in names:
        marker='static void psp_body_'+name+'('
        if marker not in source:continue
        a=source.index(marker);b=source.index('\n/* ---------------------------------------------------------------',a)
        old=source[a:b];body=old
        body=re.sub(r'L_([0-9A-F]{8}): PSP_MARK\([^\n]+',r'L_\1: ;',body)
        # PC assignments retained for original fallback. Fused pieces set
        # their original final PC explicitly in both test builds.
        body=re.sub(r'^\s*psp_cpu.pc = 0x[0-9A-F]{8}u;\n','',body,flags=re.M)
        tail='\n/* ---------------------------------------------------------------'
        if name=='08951530':body=palette(pair(product(body+tail)))[:-len(tail)]
        else:body=product(body+tail)[:-len(tail)]
        source=source[:a]+body+source[b:]
    prelude='''
#include "vfpu_c.h"
#include "matrix_profile.h"
extern unsigned sho_probe_budget;
void sho_probe_slow(uint32_t);
'''
    source=source.replace('#include "sho_funcs.h"','#include "sho_funcs.h"\n'+prelude,1)
    # Fast fallback arithmetic is the shipping C4 policy, not raw VFPU.
    source=source.replace('psp_vmmul(', 'sho_vmmul_c(')
    for name,f in [('08951530',0)]:
        old=f'void psp_func_{name}(void) {{ psp_body_{name}(0x{name}u); }}'
        if old in source:source=source.replace(old,f'void psp_func_{name}(void) {{ matrix_profile_enter({f}); psp_body_{name}(0x{name}u); matrix_profile_leave({f}); }}')
    # 1D30's public entry is provided by matrix105.c, instrumented there.
    return source
