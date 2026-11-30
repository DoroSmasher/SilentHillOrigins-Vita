"""Native RAM-only skin weight remapping inside the recovered pack chain.

Borrow memory only across a block with no calls or scheduling handoff. Keep
the original block for aliases, observers, unusual arithmetic and probe expiry.
"""
import re


def prepare(source):
    first = source.index('L_08955DD0: ;')
    last = source.index('L_08955EFC: ;', first)
    original = source[first:last]
    assert not re.search(r'psp_func_|PACK137_ENTER', original)
    assert set(re.findall(r'goto (L_\w+)', original)) <= {
        'L_08955E98', 'L_08955EA8', 'L_08955ED4', 'L_08955EE8', 'L_08955EFC'}
    gprs = sorted(set(map(int, re.findall(r'c137->r\[(\d+)\]', original))))
    fprs = sorted(set(map(int, re.findall(r'psp_cpu\.f\[(\d+)\]', original))))
    dirty_g = sorted(set(map(int, re.findall(r'c137->r\[(\d+)\]\s*=', original))))
    dirty_f = sorted(set(map(int, re.findall(r'psp_cpu\.f\[(\d+)\]\s*=', original))))
    code = re.sub(r'/\*.*?\*/', '', original, flags=re.S)
    code = re.sub(r'^\s*if \(psp_fpu_trap_pending\(\)\).*?;\s*$', '', code, flags=re.M)
    code = re.sub(r'c137->r\[(\d+)\]', r'weight_r_\1', code)
    code = re.sub(r'psp_cpu\.f\[(\d+)\]', r'weight_f_\1', code)
    for name in ('read8', 'read16', 'read32', 'read_f32', 'write8'):
        code = code.replace('pack137_psp_'+name+'(c137,', 'skin_weight_'+name+'(')
    code = re.sub(r'psp_fmul\((weight_f_\d+), (weight_f_\d+)\)',
                  r'skin_weight_scale(\1, \2)', code)
    code = re.sub(r'PACK137_LOOP\([^)]*\)', '(--sho_probe_budget)', code)
    code = re.sub(r'\bL_([0-9A-F]+)\b', r'L_weight_\1', code)
    code += '\nL_weight_08955EFC: ;\n'
    assert not re.search(r'pack137_psp_|PACK137_|psp_fmul|trap_pending', code)
    declarations = ' '.join(f'uint32_t weight_r_{r}=c137->r[{r}];' for r in gprs)
    declarations += ' '.join(f'float weight_f_{r}=psp_cpu.f[{r}];' for r in fprs)
    commit = ' '.join(f'c137->r[{r}]=weight_r_{r};' for r in dirty_g)
    commit += ' '.join(f'psp_cpu.f[{r}]=weight_f_{r};' for r in dirty_f)
    helpers = r'''
#include "write_granule.h"
static uint64_t skin_weight_native_calls,skin_weight_fallback_calls,skin_weight_slots,skin_weight_wall_us;
static uint64_t skin_weight_rejected_state,skin_weight_rejected_budget,skin_weight_rejected_range,skin_weight_rejected_alias,skin_weight_rejected_arithmetic;
#if defined(__vita__)
#include <psp2/kernel/processmgr.h>
static uint64_t skin_pack_clock(void){return sceKernelGetProcessTimeWide();}
#else
static uint64_t skin_pack_clock(void){return 0;}
#endif
static int skin_weight_range(uint32_t a,unsigned n){
 return n && sho_spw.span && a>=sho_spw.lo &&
  (uint64_t)a+n-1u <= (uint64_t)sho_spw.lo+sho_spw.span;
}
static int skin_weight_overlap(uint32_t a,unsigned n,uint32_t b,unsigned m){
 return (uint64_t)a+n>b && (uint64_t)b+m>a;
}
static uint8_t skin_weight_read8(uint32_t a){return sho_spw.base[a-PSP_RAM_BASE];}
static uint16_t skin_weight_read16(uint32_t a){uint16_t v;memcpy(&v,sho_spw.base+(a-PSP_RAM_BASE),2);return v;}
static uint32_t skin_weight_read32(uint32_t a){uint32_t v;memcpy(&v,sho_spw.base+(a-PSP_RAM_BASE),4);return v;}
static float skin_weight_read_f32(uint32_t a){float v;memcpy(&v,sho_spw.base+(a-PSP_RAM_BASE),4);return v;}
static void skin_weight_write8(uint32_t a,uint8_t v){
 uint32_t off=a-PSP_RAM_BASE;((uint8_t*)sho_spw.base)[off]=v;
 const uint64_t s=g_write_serial;g_write_pending=1u;g_ram_write[off>>SHO_WRITE_GRANULE_SHIFT]=s;
}
static float skin_weight_scale(float a,float b){
 psp_cpu.fcr31 &= ~PSP_FCR31_CAUSE;return a*b;
}
static __attribute__((noinline)) int native_skin_weights(pack137_context *c137){
 if(!sho_mem_write_ok || !sho_fpu68_on || (psp_cpu.fcr31 & SHO_FPU68_GUARD) ||
    psp_f32_to_bits(psp_cpu.f[20])!=0x43000000u ||
    !skin_weight_range(c137->r[29],72) || !skin_weight_range(c137->r[16],2)){skin_weight_rejected_state++;goto fallback;}
 unsigned slots=skin_weight_read8(c137->r[29]);
 if(slots>32 || sho_probe_budget<=slots*5u+1u){skin_weight_rejected_budget++;goto fallback;}
 uint64_t bone=(uint64_t)c137->r[23]+c137->r[5];
 uint64_t weights=(uint64_t)c137->r[18]+16u*skin_weight_read16(c137->r[16]);
 uint64_t output=(uint64_t)c137->r[17]+c137->r[22];
 if(bone>UINT32_MAX || weights>UINT32_MAX || output>UINT32_MAX ||
    !skin_weight_range(bone,4) || !skin_weight_range(weights,16) ||
    (slots && !skin_weight_range(output,slots))){skin_weight_rejected_range++;goto fallback;}
 if(skin_weight_overlap(c137->r[29]+64,8,bone,4) ||
    skin_weight_overlap(c137->r[29]+64,8,weights,16) ||
    skin_weight_overlap(c137->r[29]+64,8,c137->r[16],2)){skin_weight_rejected_alias++;goto fallback;}
 if(slots && (skin_weight_overlap(output,slots,c137->r[29],72) ||
    skin_weight_overlap(output,slots,c137->r[16],2) ||
    skin_weight_overlap(output,slots,bone,4) || skin_weight_overlap(output,slots,weights,16))){skin_weight_rejected_alias++;goto fallback;}
 /* Four weights in [0,1], either zero or >=2^-16: scale by128 is normal
  * or exact zero and converts to a representable signed integer. */
 for(unsigned i=0;i<4;i++){
  uint32_t b=skin_weight_read32(weights+4*i);
  if(b && (b<0x37800000u || b>0x3f800000u)){skin_weight_rejected_arithmetic++;goto fallback;}
 }
 uint64_t weight_start=skin_pack_clock();
'''
    helpers += declarations+'\n'+code+'\n'+commit+'''
 skin_weight_wall_us+=skin_pack_clock()-weight_start;
 skin_weight_native_calls++;skin_weight_slots+=slots;return 1;
fallback:skin_weight_fallback_calls++;return 0;
}
#ifdef SHO_GUEST_PACK_TEST
uint64_t sho_skin_weight_native_count(void){return skin_weight_native_calls;}
#endif
'''
    source = source[:first]+original.replace('L_08955DD0: ;',
        'L_08955DD0: ;\n if(native_skin_weights(c137))goto L_08955EFC;', 1)+source[last:]
    anchor = 'static void pack137_0896CA00('
    # Insert after the context/memory helpers, before the forward declarations.
    assert anchor in source
    source = source.replace(anchor, helpers+'\n'+anchor, 1)
    anchor = ' memset(pack134_calls,0,sizeof pack134_calls);pack134_vertices=0;'
    assert source.count(anchor)==1
    source = source.replace(anchor, '''
 fprintf(stderr,"PERF SKIN_WEIGHTS frame=%llu native=%llu fallback=%llu slots=%llu kernel_us=%llu state_reject=%llu budget_reject=%llu range_reject=%llu alias_reject=%llu arithmetic_reject=%llu native_RAM_block=1 exact_stamps=1 probes_preserved=1\\n",frame,
 (unsigned long long)skin_weight_native_calls,(unsigned long long)skin_weight_fallback_calls,(unsigned long long)skin_weight_slots,(unsigned long long)skin_weight_wall_us,
 (unsigned long long)skin_weight_rejected_state,(unsigned long long)skin_weight_rejected_budget,(unsigned long long)skin_weight_rejected_range,(unsigned long long)skin_weight_rejected_alias,(unsigned long long)skin_weight_rejected_arithmetic);
 skin_weight_native_calls=skin_weight_fallback_calls=skin_weight_slots=skin_weight_wall_us=0;
 skin_weight_rejected_state=skin_weight_rejected_budget=skin_weight_rejected_range=skin_weight_rejected_alias=skin_weight_rejected_arithmetic=0;
'''+anchor)
    return source
