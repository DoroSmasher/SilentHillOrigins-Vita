"""One-function GPR localization, with explicit runtime observation boundaries.

Memory operations still use the existing runtime (including write versions).
Only RAM accesses proven to take its non-observing fast path avoid a spill.
Separate module mappings, VFPU loads and unknown calls remain boundaries.
"""
import re

def extract(source):
    a=source.index('static void psp_body_08971324(uint32_t _entry) {')
    b=source.index('\n}',a)+2
    return a,b,source[a:b]

def prepare(source):
    a,b,body=extract(source)
    # Start with the frequently rewritten address/argument registers. Callee-
    # saved GPRs stay on their original path, limiting boundary spill pressure.
    regs=sorted(set(re.findall(r'\br_\w+\b',body)) & {'r_a0','r_a1','r_a2','r_a3','r_t0','r_t1','r_sp'})
    pure=set('psp_mfv psp_fpu_trap_pending psp_f32_to_bits psp_bits_to_f32 psp_cvt_s_w psp_fmul psp_fpu_set_cond psp_fcmp psp_fpu_cond psp_sll psp_sltu psp_slt psp_srl psp_div psp_mult PSP_ENTER PSP_SP_ENTER PSP_SP_CHECK PSP_SP_CALL'.split())
    boundaries={'sho_geometry_classify':'void','sho_geometry_slide63':'int',
                'psp_unimplemented':'void'}
    memories={'psp_read32':('uint32_t',4),'psp_read16':('uint16_t',2),
              'psp_read_f32':('float',4),'psp_write32':('void',4),
              'psp_write16':('void',2),'psp_write_f32':('void',4)}
    calls=set(re.findall(r'\b((?:psp_|sho_geometry_|PSP_)\w+)\s*\(',body))
    for call in sorted(calls):
        if call.startswith('psp_func_'):boundaries[call]='void'
    assert not calls-pure-set(boundaries)-set(memories)-{'psp_body_08971324','PSP_LOOP','psp_lv_q'},calls
    # Replace call names only. Arguments retain their original evaluation order.
    for name in boundaries:
        body=re.sub(r'\b'+name+r'(?=\s*\()', 'SHO84_'+name,body)
    for name in memories:
        body=re.sub(r'\b'+name+r'(?=\s*\()', 'SHO84_'+name,body)
    body=body.replace('PSP_LOOP(', 'SHO84_LOOP(')
    body=body.replace('psp_lv_q(', 'SHO84_psp_lv_q(')
    body=re.sub(r'\br_\w+\b',lambda m:f'local84_regs[{regs.index(m[0])}]' if m[0] in regs else m[0],body)
    body=re.sub(r'\breturn\s*;', 'SHO84_SAVE(); return;',body)
    save=' '.join(f'{r} = values84[{i}];' for i,r in enumerate(regs))
    load=' '.join(f'values84[{i}] = {r};' for i,r in enumerate(regs))
    definitions=[
        'extern int sho_mem_read_ok, sho_mem_write_ok;',
        'static __attribute__((noinline)) void sho_local84_save(const uint32_t *values84) { '+save+' }',
        'static __attribute__((noinline)) void sho_local84_load(uint32_t *values84, uint32_t *base84, uint32_t *size84) { '+load+' psp_mem_module_region(base84,size84); }',
        '#define SHO84_SAVE() sho_local84_save(local84_regs)',
        '#define SHO84_LOAD() sho_local84_load(local84_regs,&module84_base,&module84_size)',
        '#define SHO84_RAM(a,n,w) (((w) ? sho_mem_write_ok : sho_mem_read_ok) && (((a)&PSP_ADDR_MASK)-PSP_RAM_BASE <= PSP_RAM_SIZE-(n)) && (((a)&PSP_ADDR_MASK)-module84_base >= module84_size) && (!module84_size || ((a)&PSP_ADDR_MASK)>=module84_base || module84_base-((a)&PSP_ADDR_MASK)>=(n)))',
        '#define SHO84_LOOP(a) do { if (__builtin_expect(--sho_probe_budget == 0u,0)) { SHO84_SAVE(); sho_probe_slow(a); SHO84_LOAD(); } } while (0)',
        '#define SHO84_psp_lv_q(v,a) ({ uint32_t address84=(a), vector84=(v); int slow84=!SHO84_RAM(address84&~15u,16,0); if(slow84) SHO84_SAVE(); psp_lv_q(vector84,address84); if(slow84) SHO84_LOAD(); (void)0; })',
    ]
    for name,kind in boundaries.items():
        expression=f'{name}(__VA_ARGS__);'
        if kind!='void':expression='int result84 = '+expression
        tail='result84;' if kind!='void' else '(void)0;'
        definitions.append(f'#define SHO84_{name}(...) ({{ SHO84_SAVE(); {expression} SHO84_LOAD(); {tail} }})')
    for name,(kind,n) in memories.items():
        if kind=='void':
            definitions.append(f'#define SHO84_{name}(a,v) ({{ uint32_t address84=(a); __auto_type value84=(v); int slow84=!SHO84_RAM(address84,{n},1); if(slow84) SHO84_SAVE(); {name}(address84,value84); if(slow84) SHO84_LOAD(); (void)0; }})')
        else:
            definitions.append(f'#define SHO84_{name}(a) ({{ uint32_t address84=(a); int slow84=!SHO84_RAM(address84,{n},0); if(slow84) SHO84_SAVE(); {kind} result84={name}(address84); if(slow84) SHO84_LOAD(); result84; }})')
    definitions=[line.replace('if(slow84)', 'if(__builtin_expect(slow84,0))') for line in definitions]
    declarations=f'\n    uint32_t module84_base, module84_size, local84_regs[{len(regs)}];\n    SHO84_LOAD();\n'
    marker='    PSP_ENTER(0x08971324u);'
    assert body.count(marker)==1
    body=body.replace(marker,marker+declarations)
    # Flush on natural fallthrough too (normally the guest epilogue returns).
    body=body[:-1]+'    SHO84_SAVE();\n}'
    undef=['SHO84_SAVE','SHO84_LOAD','SHO84_RAM','SHO84_LOOP','SHO84_psp_lv_q']+['SHO84_'+n for n in boundaries]+['SHO84_'+n for n in memories]
    return source[:a]+'\n'.join(definitions)+'\n'+body+'\n'+'\n'.join('#undef '+n for n in undef)+'\n'+source[b:]
