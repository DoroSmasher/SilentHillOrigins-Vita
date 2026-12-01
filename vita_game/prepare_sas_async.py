"""P219: staged output + source snapshots; existing SAS118 arithmetic intact."""
import re
from prepare_sas118 import prepare as synchronous, function_text, rep

def prepare(source,voice_include,async_include,*,guest_wait=False):
    s=synchronous(source,voice_include)
    s=rep(s,'int sas118_report = 1;', 'int sas118_report = 0;') # staged jobs use SAS219 accounting
    # Generate the complete arithmetic/output kernel from the accepted one.
    # It writes only the private output; no guest CPU or memory APIs survive.
    body=function_text(s,'mix_to_guest_body')
    body=body.replace('mix_to_guest_body(', 'sas_mix_private(').replace('sas118_render(', 'sas_render_private(')
    body=body.replace('psp_mem_read_block(', 'sas_output_read_block(').replace('psp_mem_write_block(', 'sas_output_write_block(')
    body=body.replace('psp_read16(', 'sas_output_read16(').replace('psp_write16(', 'sas_output_write16(')
    assert 'psp_' not in body
    render=function_text(s,'sas118_render')
    start=render.index('    memset(l,')
    render='static void sas_render_private(int64_t *l,int64_t *r,int64_t *el,int64_t *er,uint32_t samples) {\n    const uint64_t t0=s118_us();\n'+render[start:]
    render=render.replace('    const uint64_t t1 = s118_us();', '''    if(!sas118_enabled || s118_state<0 || sas_job.busy<(uint32_t)sas118_min_voices){
        int64_t *const mix[4]={l,r,el,er};s118_take(mix,0);return;
    }
    const uint64_t t1 = s118_us();''')
    # Resolution, snapshot and thread creation happen on the caller beforehand.
    assert 'psp_' not in render and 'render(' not in render
    if guest_wait:
        # One Media Engine worker owns the entire mix. The accepted per-voice
        # kernel reads the resolved guest spans directly; no nested workers.
        render='''static void sas_render_private(int64_t *l,int64_t *r,int64_t *el,int64_t *er,uint32_t samples){
    int64_t *const mix[4]={l,r,el,er};
    for(unsigned c=0;c<4;c++)memset(mix[c],0,samples*sizeof *mix[c]);
    for(unsigned k=0;k<s118_count;k++){
        unsigned vi=s118_list[k];sas118_voice_w(mix,vi,samples,s118_h[vi],s118_hn[vi]);
    }
}
static void sas_rev_private(int64_t *l,int64_t *r,const int64_t *el,const int64_t *er,uint32_t n){
    if(g_rev.type<0)return;
    const rev_type p=rev_params();int64_t yl[SAS_MAX_GRAIN/2],yr[SAS_MAX_GRAIN/2];
    s119_p=&p;s119_el=el;s119_er=er;s119_t0=g_rev.t;s119_steps=n/2;
    s119_side(0,yl);s119_side(1,yr);g_rev.t=s119_t0+s119_steps;
    if(!g_rev.von_wet)return;
    for(uint32_t k=0;k<s119_steps;k++){
        l[2*k]+=shr_floor(yl[k]*31*(int64_t)g_rev.evol_l,16);
        r[2*k]+=shr_floor(yr[k]*31*(int64_t)g_rev.evol_r,16);
    }
}
'''
        body=body.replace('sas119_rev_render(', 'sas_rev_private(')
    before,kernel,after=async_include.split('/* ASYNC_KERNEL */')
    s=rep(s,'static void hle_Core(void) {',before+'\n'+render+'\n'+body+'\n'+after+'\nstatic void hle_Core(void) {')
    # Replace only successful render paths, retaining original validations.
    for old,new in [
        ('if (out) { mix_to_guest(out, 0, 0, 0); { const uint64_t t = s118_us(); s_core(); s118_interval.core_us += s118_us() - t; } }',
         'if(out && !sas_async_submit(out,0,0,0)){ mix_to_guest(out,0,0,0);s_core(); }'),
        ('if (out) { mix_to_guest(out, 1, (int32_t)psp_arg(2), (int32_t)psp_arg(3)); { const uint64_t t = s118_us(); s_core(); s118_interval.core_us += s118_us() - t; } }',
         'if(out && !sas_async_submit(out,1,(int32_t)psp_arg(2),(int32_t)psp_arg(3))){mix_to_guest(out,1,(int32_t)psp_arg(2),(int32_t)psp_arg(3));s_core();}')]:s=rep(s,old,new)
    # Every SAS HLE joins before observing/modifying host state, including getters.
    names=re.findall(r'psp_hle_register\([^;]*?\b(hle_\w+)\);',s,re.S)
    assert len(names)==29,len(names)
    for name in names:
        s,n=re.subn(r'static void '+name+r'\(void\)\s*\{','static void '+name+'(void) { sas_async_barrier(SAS_BARRIER_HLE);',s)
        assert n==1,(name,n)
    for name in ['hle_Core','hle_CoreWithMix']:
        timer=('sas_call_time call_start __attribute__((cleanup(sas_caller_end)))=sas_call_begin(); '
               if guest_wait else 'uint64_t call_start __attribute__((cleanup(sas_caller_end)))=s118_us(); ')
        s=rep(s,'static void '+name+'(void) { sas_async_barrier(',
              'static void '+name+'(void) { '+timer+'sas_async_barrier(')
    s='#include "sas_async.h"\n'+s
    s=rep(s,'void psp_sas_reset(void) {','void psp_sas_reset(void) { sas_async_barrier(SAS_BARRIER_RESET);')
    s=rep(s,'void psp_sas_init(void) { psp_sas_reset(); }','void psp_sas_init(void) { psp_sas_reset(); sas_async_initialize(); }')
    s=rep(s,'uint64_t psp_sas_frames(void)   { return g_frames_rendered; }','uint64_t psp_sas_frames(void)   { sas_async_barrier(SAS_BARRIER_HLE);return g_frames_rendered; }')
    s=rep(s,'uint64_t psp_sas_nonzero(void)  { return g_samples_nonzero; }','uint64_t psp_sas_nonzero(void)  { sas_async_barrier(SAS_BARRIER_HLE);return g_samples_nonzero; }')
    return s

def memory(source, *, pages=False):
    for name in ['int psp_mem_init(void) {','void psp_mem_free(void) {','int psp_mem_map_module(uint32_t base, uint32_t size) {']:
        source=rep(source,name,name+'sas_async_barrier(SAS_BARRIER_RESET);')
    source=rep(source,'static void *profile_ptr(uint32_t addr,uint32_t size,int kind){',
               '''static void *profile_ptr(uint32_t addr,uint32_t size,int kind){
#ifdef SAS_PENDING_PROFILE
    uint32_t off=(addr&PSP_ADDR_MASK)-PSP_RAM_BASE;
    int eligible=size && size<=4 && off<=PSP_RAM_SIZE-size && kind!=0 &&
        (kind==1 || (!g_access_profile&&!g_access_barrier_enabled&&!g_write_observer&&!(g_wwatch&&g_warmed)));
    sas_async_note_access(addr,size,kind,eligible,1);
#endif
    sas_async_memory_access(addr,size,kind);''')
    if not pages:
        source=rep(source,'sho_mem_read_ok = ram;', 'sho_mem_read_ok = ram && !sho_sas_pending;')
        source=rep(source,'sho_mem_write_ok = ram &&', 'sho_mem_write_ok = ram && !sho_sas_pending &&')
        source=rep(source,'if (!psp_mem.ram || !sho_sp_on)', 'if (!psp_mem.ram || !sho_sp_on || sho_sas_pending)')
    else:
        source=source.replace('if (__builtin_expect(sho_mem_read_ok, 1))', 'if (__builtin_expect(sho_mem_read_ok && sas_async_fast_access(addr,sizeof(TYPE)), 1))')
        source=source.replace('if (__builtin_expect(sho_mem_write_ok, 1))', 'if (__builtin_expect(sho_mem_write_ok && sas_async_fast_access(addr,sizeof(TYPE)), 1))')
        source=source.replace('sho_mem_write_ok && off <=', 'sho_mem_write_ok && sas_async_fast_access(addr,4) && off <=')
        source=source.replace('if (!__builtin_expect(sho_mem_write_ok, 1))', 'if (!__builtin_expect(sho_mem_write_ok && sas_async_fast_access(addr,4), 1))')
        source=source.replace('sho_mem_read_ok && mo <', 'sho_mem_read_ok && sas_async_fast_access(a,4) && mo <')
        source=source.replace('    const uint32_t a = addr & PSP_ADDR_MASK, mo = a - g_module_base;\n',
                              '    if(!sas_async_fast_access(addr,n))return NULL;\n    const uint32_t a = addr & PSP_ADDR_MASK, mo = a - g_module_base;\n')
        source=source.replace(' if(!(write?sho_mem_write_ok:sho_mem_read_ok))return NULL;',
                              ' if(!(write?sho_mem_write_ok:sho_mem_read_ok)||!sas_async_fast_access(address,bytes))return NULL;')
    source=source.replace('TYPE v_; memcpy(', 'SAS_NOTE_FAST(addr,sizeof(TYPE),1); TYPE v_; memcpy(')
    source=source.replace('          memcpy(base_ + off_, &val, sizeof(TYPE));', '          SAS_NOTE_FAST(addr,sizeof(TYPE),2); memcpy(base_ + off_, &val, sizeof(TYPE));')
    source=rep(source,'int sho_memory_lease_open(sho_ram_lease *lease) {',
               'int sho_memory_lease_open(sho_ram_lease *lease) {sas_async_barrier(SAS_BARRIER_BORROW);')
    prelude='''#include "sas_async.h"
#ifdef SAS_PENDING_PROFILE
#define SAS_NOTE_FAST(a,n,k) sas_async_note_access(a,n,k,1,0)
#else
#define SAS_NOTE_FAST(a,n,k) ((void)0)
#endif
'''
    if pages:prelude+='#ifndef SHO_SAS_PAGE_FENCES\n#error "page-fenced SAS memory requires SHO_SAS_PAGE_FENCES in all generated batches"\n#endif\n'
    return prelude+source+'\nvoid sho_sas_memory_refresh(void){sho_mem_refresh_inline();}\n'
