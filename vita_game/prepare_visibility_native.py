"""Native ordered visibility arithmetic; keep guest control/probe boundaries.

The two box-plane loops and the initial extent test have no calls or writes.
Native kernels borrow RAM only until their return, before the existing loop
probe or nested function call. All exceptional inputs retain the original code.
"""
import re

TARGETS = (
    ('0896AB84', '0896ABA8', '0896AC28', 'native_view_plane_test', 'r_a3', 'r_a0', '12', 0),
    ('0896AC54', '0896AC78', '0896ACB4', 'native_box_extent_test', 'r_s0', None, None, 1),
    ('0896AC54', '0896AD0C', '0896AD8C', 'native_box_plane_test', 'r_s0', 'r_a1', '20', 2),
)

PRELUDE = r'''
extern int sho_mem_read_ok;
extern uint64_t sho_visibility_calls[3],sho_visibility_fallback[3];
/* Same no-callback RAM window as the accepted point-transform path. */
static inline int visibility_range(uint32_t a,uint32_t bytes){
 return sho_spw.span && sho_mem_read_ok && (uint64_t)a>=sho_spw.lo &&
        bytes && (uint64_t)a+bytes-4u-sho_spw.lo<=sho_spw.span;
}
static inline int visibility_bounded_floats(uint32_t a,unsigned n){
 const uint8_t *p=sho_spw.base+(a-PSP_RAM_BASE);
 for(unsigned i=0;i<n;i++){
  uint32_t b;memcpy(&b,p+i*4,4);b&=0x7FFFFFFFu;
  if(b && (b<0x37800000u || b>0x47800000u))return 0;
 }
 return 1;
}
static inline float visibility_load_float(uint32_t a){
 float v;memcpy(&v,sho_spw.base+(a-PSP_RAM_BASE),4);return v;
}
static inline uint32_t visibility_load_byte(uint32_t a){return sho_spw.base[a-PSP_RAM_BASE];}
'''

REPORT = r'''
uint64_t sho_visibility_calls[3],sho_visibility_fallback[3];
void sho_visibility_report(unsigned long long frame){
 fprintf(stderr,"PERF VISIBILITY_NATIVE frame=%llu view_planes=%llu extent_tests=%llu box_planes=%llu view_fallback=%llu extent_fallback=%llu box_fallback=%llu ordered_f32=1 comparison_exact=1 guest_probes_preserved=1\n",frame,
 (unsigned long long)sho_visibility_calls[0],(unsigned long long)sho_visibility_calls[1],(unsigned long long)sho_visibility_calls[2],
 (unsigned long long)sho_visibility_fallback[0],(unsigned long long)sho_visibility_fallback[1],(unsigned long long)sho_visibility_fallback[2]);
 memset(sho_visibility_calls,0,sizeof sho_visibility_calls);memset(sho_visibility_fallback,0,sizeof sho_visibility_fallback);
}
'''


def kernels(source):
    definitions=[]
    for parent,first,last,name,box,one,zero,slot in TARGETS:
        start=source.index(f'    /* {first} ')
        end=source.index(f'    /* {last} ',start)
        code=source[start:end]
        assert not re.search(r'\b(?:goto|PSP_LOOP|psp_func_|psp_write)',code)
        code=re.sub(r'^\s*psp_cpu\.pc = [^;]+;\s*$', '', code, flags=re.M)
        code=re.sub(r'^\s*if \(psp_fpu_trap_pending\(\)\) psp_unimplemented[^;]+;\s*$', '', code, flags=re.M)
        code=re.sub(r'/\*.*?\*/','',code,flags=re.S)
        gprs=sorted(set(re.findall(r'\br_\w+\b',code)))
        fprs=sorted(set(map(int,re.findall(r'psp_cpu\.f\[(\d+)\]',code))))
        dirty_g=sorted(set(re.findall(r'\b(r_\w+)\s*=',code)))
        dirty_f=sorted(set(map(int,re.findall(r'psp_cpu\.f\[(\d+)\]\s*=',code))))
        code=re.sub(r'\br_\w+\b',lambda m:'local_'+m[0],code)
        code=re.sub(r'psp_cpu\.f\[(\d+)\]',lambda m:'local_f_'+m[1],code)
        for op,sym in [('mul','*'),('add','+'),('sub','-')]:
            code=re.sub(r'psp_f'+op+r'\((local_f_\d+), (local_f_\d+)\)',lambda m:'('+m[1]+sym+m[2]+')',code)
        code=re.sub(r'psp_fcmp\((2|14), (local_f_\d+), (local_f_\d+)\)',lambda m:'('+m[2]+('==' if m[1]=='2' else '<=')+m[3]+')',code)
        code=re.sub(r'psp_sll\((local_r_\w+), 2\)',r'(\1 << 2)',code)
        code=code.replace('psp_read_f32(', 'visibility_load_float(').replace('psp_read8(', 'visibility_load_byte(')
        assert not re.search(r'psp_(?:fmul|fadd|fsub|fcmp|fpu_trap|unimplemented|read|sll)',code)
        guard=f'sho_fpu68_on && !(psp_cpu.fcr31 & SHO_FPU68_GUARD) && visibility_range({box},24)'
        if one:
            guard+=f' && {one}==1 && !(psp_f32_to_bits(psp_cpu.f[{zero}])<<1) && visibility_range(r_a2,20)'
            guard+=' && visibility_load_byte(r_a2+16)<=1 && visibility_load_byte(r_a2+17)<=1 && visibility_load_byte(r_a2+18)<=1'
        guard+=f' && visibility_bounded_floats({box},6)'
        if one:guard+=' && visibility_bounded_floats(r_a2,4)'
        declarations=' '.join(f'uint32_t local_{r}={r};' for r in gprs)+' '+ ' '.join(f'float local_f_{r}=psp_cpu.f[{r}];' for r in fprs)
        commit=' '.join(f'{r}=local_{r};' for r in dirty_g)+' '+ ' '.join(f'psp_cpu.f[{r}]=local_f_{r};' for r in dirty_f)
        # Comparisons above set only C; normal arithmetic clears the cause field.
        definitions.append(f'static int {name}(void){{\n if(!({guard})){{sho_visibility_fallback[{slot}]++;return 0;}}\n'+declarations+'\n psp_cpu.fcr31 &= ~PSP_FCR31_CAUSE;\n'+code+'\n'+commit+f'\n sho_visibility_calls[{slot}]++;return 1;\n}}\n')
    return '\n'.join(definitions)


def prepare(source):
    if 'static void psp_body_0896AB84(' not in source:return source
    definitions=kernels(source)
    for parent,first,last,name,*_ in TARGETS:
        start=source.index(f'    /* {first} ')
        end=source.index(f'    /* {last} ',start)
        # Keep the original block as fallback, with its precise trap locations.
        source=source[:end]+f'L_{name}_done: ;\n'+source[end:]
        source=source[:start]+f'    if({name}())goto L_{name}_done;\n'+source[start:]
    anchor='static void psp_body_0896AB84('
    source=source.replace(anchor,REPORT+anchor,1)
    first=source.index('/* ---------------------------------------------------------------\n * psp_func_')
    return source[:first]+PRELUDE+definitions+source[first:]
