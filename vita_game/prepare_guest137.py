"""Share private GPR state across the five recovered vertex packers.

Instructions/stores/COP1 stay intact. Unknown helpers reject generation.
External calls, slow memory and scheduling probes publish canonical CPU state.
"""
import re

NAMES=('0896CA00','0896CABC','0896CBE4','0896C8E4','08955BF0')
REGS='zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra'.split()
MEM={'psp_read8':('uint8_t','8'), 'psp_read16':('uint16_t','16'),
     'psp_read32':('uint32_t','32'), 'psp_read_f32':('float','f'),
     'psp_write8':('uint8_t','8'), 'psp_write16':('uint16_t','16'),
     'psp_write32':('uint32_t','32'), 'psp_write_f32':('float','f')}
PURE=set('PSP_SP_CHECK PSP_SP_CALL psp_sll psp_srl psp_sra psp_slt psp_bits_to_f32 psp_f32_to_bits psp_fmul psp_f32_to_i32 psp_fcmp psp_fpu_cond psp_fpu_set_cond psp_fpu_trap_pending'.split())

def prepare(source):
    start=source.index('void sho_pack134_0896CA00(void) {')
    end=source.index('void sho_guest134_report(')
    code=source[start:end]
    calls=set(re.findall(r'\b((?:psp_|sho_pack134_|PSP_)\w+)\s*\(',code))
    externals={n for n in calls if n.startswith('psp_func_')}|{'psp_unimplemented'}
    inners={'sho_pack134_'+n for n in NAMES}
    assert not calls-PURE-set(MEM)-externals-inners-{'PSP_ENTER','PSP_LOOP'},calls
    prelude=r'''
#include "write_granule.h"
typedef struct { uint32_t r[32]; } pack137_context;
static uint64_t pack137_roots,pack137_inner,pack137_syncs;
static uint64_t skin_pack_driver_us,skin_pack_driver_calls;
static inline void pack137_save(const pack137_context *c){memcpy(psp_cpu.r,c->r,sizeof c->r);}
static inline void pack137_load(pack137_context *c){memcpy(c->r,psp_cpu.r,sizeof c->r);}
static inline void pack137_probe(pack137_context *c,uint32_t pc){
 if(__builtin_expect(--sho_probe_budget==0u,0)){
  pack137_syncs++;pack137_save(c);sho_probe_slow(pc);pack137_load(c);
 }
}
#define PACK137_ENTER(pc) do {sho_prof_fn=(pc);pack137_inner++;pack137_probe(c137,pc);}while(0)
#define PACK137_LOOP(pc) pack137_probe(c137,pc)
#define PACK137_OBSERVE(fn,...) ({pack137_syncs++;pack137_save(c137);fn(__VA_ARGS__);pack137_load(c137);(void)0;})
'''
    # Window is refreshed by mapping/barrier/observer changes. Borrow nothing
    # across a callback. Its span guarantees the largest four-byte access.
    for name,(typ,suffix) in MEM.items():
        write=name.startswith('psp_write')
        guard=('sho_mem_write_ok && ' if write else '')+'sho_spw.span && a-sho_spw.lo<=sho_spw.span'
        if write:
            prelude+=f'''static __attribute__((noinline,cold)) void pack137_slow_{name}(pack137_context *c137,uint32_t a,{typ} v){{
 PACK137_OBSERVE(({name}),a,v);
}}
static inline __attribute__((always_inline)) void pack137_{name}(pack137_context *c137,uint32_t a,{typ} v){{
 if(__builtin_expect({guard},1)){{
  uint32_t off=a-PSP_RAM_BASE;memcpy((uint8_t*)sho_spw.base+off,&v,sizeof v);
  const uint64_t s=g_write_serial;g_write_pending=1u;
  g_ram_write[off>>SHO_WRITE_GRANULE_SHIFT]=s;g_ram_write[(off+sizeof v-1u)>>SHO_WRITE_GRANULE_SHIFT]=s;return;
 }}
 pack137_slow_{name}(c137,a,v);
}}
'''
        else:
            prelude+=f'''static __attribute__((noinline,cold)) {typ} pack137_slow_{name}(pack137_context *c137,uint32_t a){{
 pack137_syncs++;pack137_save(c137);{typ} v=({name})(a);pack137_load(c137);return v;
}}
static inline __attribute__((always_inline)) {typ} pack137_{name}(pack137_context *c137,uint32_t a){{
 if(__builtin_expect({guard},1)){{{typ} v;memcpy(&v,sho_spw.base+(a-PSP_RAM_BASE),sizeof v);return v;}}
 return pack137_slow_{name}(c137,a);
}}
'''
    for n in NAMES:prelude+=f'static void pack137_{n}(pack137_context *c137);\n'
    for n in NAMES:
        code=code.replace(f'void sho_pack134_{n}(void)',f'static void pack137_{n}(pack137_context *c137)')
        code=code.replace(f'sho_pack134_{n}();',f'pack137_{n}(c137);')
    for name in sorted(externals):
        code=re.sub(r'\b'+name+r'\(',f'PACK137_OBSERVE({name},',code)
    for name in MEM:
        code=re.sub(r'\b'+name+r'\(',f'pack137_{name}(c137,',code)
    code=code.replace('PSP_ENTER(','PACK137_ENTER(').replace('PSP_LOOP(','PACK137_LOOP(')
    code=re.sub(r'\br_(\w+)\b',lambda m:f'c137->r[{REGS.index(m[1])}]' if m[1]!='zero' else 'r_zero',code)
    wrappers=''
    for n in NAMES:
        timing_start='uint64_t driver_start=skin_pack_clock();' if n=='08955BF0' else ''
        timing_end='skin_pack_driver_us+=skin_pack_clock()-driver_start;skin_pack_driver_calls++;' if n=='08955BF0' else ''
        wrappers+=f'void sho_pack134_{n}(void){{{timing_start}pack137_context c;pack137_roots++;pack137_load(&c);pack137_{n}(&c);pack137_save(&c);{timing_end}}}\n'
    tail=source[end:]
    anchor=' memset(pack134_calls,0,sizeof pack134_calls);pack134_vertices=0;'
    assert tail.count(anchor)==1
    tail=tail.replace(anchor,anchor+'''\n fprintf(stderr,"PERF PACK137 frame=%llu roots=%llu inner=%llu syncs=%llu private_GPR_chain=1 exact_stamps=1\\n",frame,
 (unsigned long long)pack137_roots,(unsigned long long)pack137_inner,(unsigned long long)pack137_syncs);
 pack137_roots=pack137_inner=pack137_syncs=0;''')
    tail=tail.replace(' pack137_roots=pack137_inner=pack137_syncs=0;', '''
 fprintf(stderr,"PERF SKIN_PACK frame=%llu calls=%llu entry_us=%llu inclusive_wall=1\\n",frame,
 (unsigned long long)skin_pack_driver_calls,(unsigned long long)skin_pack_driver_us);
 skin_pack_driver_calls=skin_pack_driver_us=0;
 pack137_roots=pack137_inner=pack137_syncs=0;''')
    # This context is a host stack object, never guest RAM or psp_cpu. Explicit
    # alias information lets GCC retain fields across direct guest RAM stores.
    text=source[:start]+prelude+code+wrappers+tail
    from prepare_skin_weights import prepare as skin_weights
    text=skin_weights(text)
    for n in NAMES[:-1]:
        text=text.replace(f'static void pack137_{n}(',f'static inline __attribute__((always_inline)) void pack137_{n}(')
    text=text.replace('pack137_context *c137','pack137_context *__restrict__ c137')
    import os
    if os.environ.get('SHO_SKIN238','1')=='1':   # default ON since 272 (p238 accepted; lost from build commands at p253)
        # Claude 238: native packing of all vertices but the last (skin238.inc).
        from prepare_skin238 import prepare as skin238
        text=skin238(text)
    return text
