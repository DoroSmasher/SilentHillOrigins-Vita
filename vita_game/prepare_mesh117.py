"""Entry-specialized mesh/material driver using the live guest CPU state.

Recover the exact binding/control flow from the original guest body. Keep the
guest-visible register/RAM state live at every call and observer boundary;
there is no deferred register spill, snapshot of all materials, or second draw.
Only the entry is replaced; all continuation labels retain the guest body.
Current Vita CPU state is global, not TLS. The pointer spelling alone does
not remove TLS calls; the compiler specializes the entry-only control flow.
"""
import re
from prepare_lean import lean, TAG_PRELUDE, GUEST_TAGS
from prepare_claude_sp import HELPERS,R32,RF

NAME='089534A8'
REGS='zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra'.split()

def prepare(source):
    entry=f'void psp_func_{NAME}(void) {{ psp_body_{NAME}(0x{NAME}u); }}'
    if entry not in source:return source
    assert source.count(entry)==1
    return source.replace(entry,f'extern int sho_mesh117_try(void);\nvoid psp_func_{NAME}(void) {{ if(!sho_mesh117_try())psp_body_{NAME}(0x{NAME}u); }}')

def original(source):
    source=lean(source)[0]
    start=source.index(f'static void psp_body_{NAME}(')
    end=source.index('\n/* ---------------------------------------------------------------',start)
    return source[start:end]

def native_source(source):
    body=original(source)
    body=body[:body.index(f'void psp_func_{NAME}(')]
    body=re.sub(r'/\*.*?\*/','',body,flags=re.S)
    body=body.replace(f'psp_body_{NAME}', 'submit117')
    body=body.replace('    PSP_ENTER(0x089534A8u);', '    psp_cpu_state *cpu117=&psp_cpu;\n    PSP_ENTER(0x089534A8u);')
    body=re.sub(r'\br_(\w+)\b',lambda m:f'cpu117->r[{REGS.index(m[1])}]',body)
    body=body.replace('psp_cpu.pc','cpu117->pc')
    body=R32.sub('sho_sp_r32(',RF.sub('sho_sp_rf(',body))
    body=body.replace('L_089535F0: ;','L_089535F0: ; splits117++;')
    for name,counter in [('089827B0','palettes117'),('089675A4','materials117'),('08982E6C','draws117')]:
        anchor=f'psp_func_{name}();'
        assert body.count(anchor)==1
        body=body.replace(anchor,f'{counter}++; {anchor}')
    return '''/* Generated from the original mesh submit body. Not a GE/GXM bypass.
 * Use a pointer to the live global guest CPU; all register values remain live.
 * Material callbacks, palette uploads, guest writes and probes stay ordered. */
#include "sho_funcs.h"
#include <psprecomp/mem.h>
#include <string.h>
#include <stdio.h>
extern unsigned sho_matrix104_on,sho_probe_budget;
extern volatile uint32_t sho_prof_fn;
void sho_probe_slow(uint32_t);
static uint64_t calls117,splits117,palettes117,materials117,draws117;
#undef PSP_ENTER
#undef PSP_LOOP
#undef PSP_SP_ENTER
#undef PSP_SP_CHECK
#undef PSP_SP_CALL
#define PSP_ENTER(a) do { sho_prof_fn=(a); if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(a); }while(0)
#define PSP_LOOP(a) do { if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(a); }while(0)
#define PSP_SP_ENTER() ((void)0)
#define PSP_SP_CHECK(a) ((void)0)
#define PSP_SP_CALL(t,a,b) ((void)0)
'''+HELPERS+(TAG_PRELUDE if GUEST_TAGS else '')+body+'''
int sho_mesh117_try(void){
 if(!sho_matrix104_on)return 0;
 calls117++;submit117(0x089534A8u);return 1;
}
void sho_mesh117_report(unsigned long long frame){
 fprintf(stderr,"PERF MESH117 frame=%llu enabled=%u calls=%llu splits=%llu palette_uploads=%llu material_binds=%llu draws=%llu live_CPU_pointer=1 original_binding_order=1 direct_GXM=0\\n",frame,sho_matrix104_on,
  (unsigned long long)calls117,(unsigned long long)splits117,(unsigned long long)palettes117,(unsigned long long)materials117,(unsigned long long)draws117);
 calls117=splits117=palettes117=materials117=draws117=0;
}
'''
