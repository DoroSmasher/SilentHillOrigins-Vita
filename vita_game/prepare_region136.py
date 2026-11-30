"""Specialize verified straight-line Allegrex leaves, never arbitrary C.

Instruction annotations constrain the supported semantic subset. Unknown calls,
control flow, alternate entries or changing memory bases reject the whole leaf.
The original executes after an unsuccessful guard; no guest side effect occurs
before that decision. Stores, including their generation stamps, remain ordered.
"""
import re

BODY = re.compile(r'^static void psp_body_([0-9A-F]{8})\(uint32_t _entry\) \{\n(.*?)^\}', re.M | re.S)
OPS = set('lwc1 swc1 lw sw add.s sub.s mul.s div.s mov.s mtc1 mfc1 or addu addiu lui ori andi sll srl sra jr nop'.split())
CALLS = set('PSP_ENTER PSP_SP_ENTER PSP_SP_CHECK psp_read_f32 psp_write_f32 psp_read32 psp_write32 psp_fadd psp_fsub psp_fmul psp_fdiv psp_fpu_trap_pending psp_unimplemented psp_bits_to_f32 psp_f32_to_bits psp_sll psp_srl psp_sra'.split())
MEM = re.compile(r'psp_(read|write)(_f32|32)\((r_\w+) \+ (-?\d+)')

def describe(name, body):
    clean = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    calls = set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', clean)) - {'if', 'return'}
    ops = re.findall(r'/\* [0-9A-F]{8}  (\S+)', body)
    if not ops or set(ops) - OPS or calls - CALLS:
        return
    if 'switch ' in clean or 'goto ' in clean or clean.count('return;') != 1:
        return
    if len(re.findall(r'^L_', body, re.M)) != 1 or ops[-2:] != ['jr', ops[-1]]:
        return
    # The only control-flow instruction is the final return and its delay slot.
    if ops.count('jr') != 1 or not re.search(r'/\* [0-9A-F]{8}  jr\s+\$ra ', body):
        return
    memories = MEM.findall(body)
    if len(memories) != len(re.findall(r'psp_(?:read|write)(?:_f32|32)\(', body)):
        return
    if len(memories) < 4 or 'psp_cpu.f[' not in body:
        return
    ranges = {}
    for kind, width, base, offset in memories:
        if re.search(r'\b' + base + r'\s*=', clean):
            return
        lo, hi = ranges.get(base, (int(offset), int(offset)))
        ranges[base] = (min(lo, int(offset)), max(hi, int(offset)))
    return dict(name=name, ranges=ranges, reads=sum(k == 'read' for k, *_ in memories),
                writes=sum(k == 'write' for k, *_ in memories), instructions=len(ops))

PRELUDE = r'''
#include "write_granule.h"
/* 01.36: borrowed pointers exist only inside a proven no-callback leaf. */
extern int sho_mem_read_ok, sho_mem_write_ok;
extern uint64_t g_write_serial, g_ram_write[];
extern uint32_t sho_region136_calls, sho_region136_fallback;
static inline int sho_region136_range(uint32_t a,int lo,int hi){
 int64_t first=(int64_t)(uint64_t)a+lo,last=(int64_t)(uint64_t)a+hi;
 return first>=0 && last<=UINT32_MAX && first>=sho_spw.lo &&
        (uint64_t)last-sho_spw.lo<=sho_spw.span;
}
static inline void sho_region136_store(uint8_t *p,uint32_t bits){
 memcpy(p,&bits,4);
 uint32_t off=(uint32_t)(p-sho_spw.base);
 const uint64_t s=g_write_serial;g_write_pending=1u;
 g_ram_write[off>>SHO_WRITE_GRANULE_SHIFT]=s;g_ram_write[(off+3u)>>SHO_WRITE_GRANULE_SHIFT]=s;
}
'''

def native_point_transform(body, info):
    """Ordered native point transform; bounded inputs prove normal intermediates.

    Nonzero inputs in [2^-16,2^16] lie on a binary grid no finer than2^-39;
    products on2^-78. Rounded sums remain normal or exact zero, no overflow.
    Reject matrix/output overlap: final translation loads follow stores.
    """
    assert info['name']=='08995EEC' and info['reads']==15 and info['writes']==3
    entry='    PSP_ENTER(0x08995EECu);'
    code=body.replace(entry,'').replace('    PSP_SP_ENTER();','')
    code=re.sub(r'^L_[0-9A-F]+: ;\s*$', '', code, flags=re.M)
    code=re.sub(r'^\s*psp_cpu\.pc = [^;]+;\s*$', '', code, flags=re.M)
    code=re.sub(r'^\s*if \(psp_fpu_trap_pending\(\)\) psp_unimplemented[^;]+;\s*$', '', code, flags=re.M)
    code=re.sub(r'^\s*/\*.*?\*/\s*$', '', code, flags=re.M)
    code=code.replace('    PSP_SP_CHECK(0x08995F7Cu);','')
    fprs=sorted(set(map(int,re.findall(r'psp_cpu\.f\[(\d+)\]',code))))
    code=re.sub(r'psp_cpu\.f\[(\d+)\]',lambda m:'point_f_'+m[1],code)
    for op,sym in [('mul','*'),('add','+')]:
        code=re.sub(r'psp_f'+op+r'\((point_f_\d+), (point_f_\d+)\)',lambda m:'('+m[1]+sym+m[2]+')',code)
    for base,ptr in [('r_a1','point_input'),('r_a2','point_matrix')]:
        code=re.sub(r'psp_read_f32\('+base+r' \+ (\d+)\)',lambda m:'({float q;memcpy(&q,'+ptr+'+'+m[1]+',4);q;})',code)
    code=re.sub(r'psp_write_f32\(r_a0 \+ (\d+), (point_f_\d+)\);',lambda m:'sho_region136_store(point_output+'+m[1]+',psp_f32_to_bits('+m[2]+'));',code)
    assert not re.search(r'psp_(fadd|fmul|read|write|unimplemented|fpu_trap)',code)
    commit=' '.join(f'psp_cpu.f[{i}]=point_f_{i};' for i in fprs)
    code=code.replace('return;',commit+' sho_point_transform_calls++;return;')
    guard='sho_spw.span && sho_mem_read_ok && sho_mem_write_ok && sho_fpu68_on && !(psp_cpu.fcr31 & SHO_FPU68_GUARD)'
    guard+=' && sho_region136_range(r_a0,0,8) && sho_region136_range(r_a1,0,8) && sho_region136_range(r_a2,0,56)'
    guard+=' && ((uint64_t)r_a0+12<=r_a2 || (uint64_t)r_a2+60<=r_a0)'
    fast=r'''
 if(__builtin_expect(GUARD,1)){
  uint8_t *point_output=(uint8_t*)sho_spw.base+(r_a0-PSP_RAM_BASE);
  const uint8_t *point_input=sho_spw.base+(r_a1-PSP_RAM_BASE),*point_matrix=sho_spw.base+(r_a2-PSP_RAM_BASE);
  int safe_inputs=1;
  for(unsigned i=0;i<3;i++){
   uint32_t b;memcpy(&b,point_input+i*4,4);b&=0x7FFFFFFFu;
   if(b && (b<0x37800000u || b>0x47800000u))safe_inputs=0;
  }
  for(unsigned row=0;row<4;row++)for(unsigned col=0;col<3;col++){
   uint32_t b;memcpy(&b,point_matrix+row*16+col*4,4);b&=0x7FFFFFFFu;
   if(b && (b<0x37800000u || b>0x47800000u))safe_inputs=0;
  }
  if(__builtin_expect(safe_inputs,1)){
   DECLS
   psp_cpu.fcr31 &= ~PSP_FCR31_CAUSE;
   CODE
  }
 }
 sho_point_transform_fallback++;
'''
    fast=fast.replace('GUARD',guard).replace('DECLS',' '.join(f'float point_f_{i};' for i in fprs)).replace('CODE',code)
    return body.replace(entry,entry+fast)


def specialize(name, body, info):
    if name=='08995EEC':return native_point_transform(body,info)
    # Execute the original entry/probe BEFORE borrowing state or pointers.
    entry = f'    PSP_ENTER(0x{name}u);'
    assert body.count(entry) == 1
    code = body.replace(entry, '').replace('    PSP_SP_ENTER();', '')
    code = re.sub(r'^L_[0-9A-F]+: ;\s*$', '', code, flags=re.M)
    gprs = sorted(set(re.findall(r'\br_\w+\b', code)) - {'r_zero'})
    fprs = sorted(set(map(int, re.findall(r'psp_cpu\.f\[(\d+)\]', code))))
    # Localize only operand fields. FCR31 and PC stay canonical at all times.
    code = re.sub(r'\br_\w+\b', lambda m: 'v136_' + m[0] if m[0] in gprs else m[0], code)
    code = re.sub(r'psp_cpu\.f\[(\d+)\]', lambda m: 'f136_' + m[1], code)
    for base in info['ranges']:
        low = info['ranges'][base][0]
        code = re.sub(r'psp_read(_f32|32)\(v136_' + base + r' \+ (-?\d+)\)',
                      lambda m: '({ ' + ('float' if m[1] == '_f32' else 'uint32_t') +
                      ' x136;memcpy(&x136,p136_' + base + f'+({int(m[2])-low}),4);x136; }})', code)
        # Store statements in the supported emitter grammar have a scalar RHS.
        code = re.sub(r'psp_write(_f32|32)\(v136_' + base + r' \+ (-?\d+), ([^;]+)\);',
                      lambda m: 'sho_region136_store(p136_' + base + f'+({int(m[2])-low}),' +
                      (f'psp_f32_to_bits({m[3]})' if m[1] == '_f32' else m[3]) + ');', code)
    assert not re.search(r'psp_(?:read|write)(?:_f32|32)\(', code)
    # Dirty sets are known statically in these straight-line bodies. Publishing
    # untouched input FPRs at every potential exception would keep them live
    # unnecessarily, defeating register allocation and inflating the ARM stack.
    dirty = set()
    lines = []
    for line in code.splitlines():
        assigned = re.match(r'\s*(v136_r_\w+|f136_\d+)\s*=', line)
        if assigned:
            dirty.add(assigned[1])
        publish = ' '.join((f'{r[5:]}={r};' if r.startswith('v136_') else
                             f'psp_cpu.f[{r[5:]}]={r};') for r in sorted(dirty))
        line = re.sub(r'if \(psp_fpu_trap_pending\(\)\) (psp_unimplemented\([^;]+;)',
                      lambda m: 'if (psp_fpu_trap_pending()) { ' + publish + m[1] + ' }', line)
        lines.append(line.replace('return;', publish + ' return;'))
    code = '\n'.join(lines)
    declarations = '\n'.join([f'uint32_t v136_{r}={r};' for r in gprs] +
                             [f'float f136_{r}=psp_cpu.f[{r}];' for r in fprs] +
                             [f'uint8_t *p136_{r}=(uint8_t*)sho_spw.base+((uint32_t)({r}+({lo}))-PSP_RAM_BASE);' for r, (lo,hi) in info['ranges'].items()])
    guard = ['sho_spw.span', 'sho_mem_read_ok']
    if info['writes']:
        guard += ['sho_mem_write_ok']
    guard += [f'sho_region136_range({r},{lo},{hi})' for r, (lo, hi) in info['ranges'].items()]
    fast = '\n if(__builtin_expect(' + ' && '.join(guard) + ',1)){\n sho_region136_calls++;\n' + declarations + '\n' + code + '\n }\n sho_region136_fallback++;\n'
    return body.replace(entry, entry + fast)

def prepare(source):
    if 'struct sho_spw_t {' not in source:
        return source, []
    selected = []
    def replace(m):
        name, body = m.groups()
        canonical = body.replace('sho_sp_rf(', 'psp_read_f32(').replace('sho_sp_r32(', 'psp_read32(')
        info = describe(name, canonical)
        if not info:
            return m[0]
        selected.append(info)
        return f'static void psp_body_{name}(uint32_t _entry) {{\n' + specialize(name, canonical, info) + '}'
    text = BODY.sub(replace, source)
    if selected:
        first = text.index('/* ---------------------------------------------------------------\n * psp_func_')
        extra=''
        if any(x['name']=='08995EEC' for x in selected):
            extra='\nstatic uint64_t sho_point_transform_calls,sho_point_transform_fallback;\n'
            report=r'''
void sho_point_transform_report(unsigned long long frame){
 fprintf(stderr,"PERF POINT_TRANSFORM frame=%llu calls=%llu fallback=%llu whole_point_transform=1 ordered_f32=1 COP1_helpers=0\n",frame,
 (unsigned long long)sho_point_transform_calls,(unsigned long long)sho_point_transform_fallback);
 sho_point_transform_calls=sho_point_transform_fallback=0;
}
'''
            text=text.replace('static void psp_body_08995EEC(',report+'static void psp_body_08995EEC(',1)
        text = text[:first] + PRELUDE + extra + text[first:]
    return text, selected
