"""Owned, synchronous three-lane model decode/skin experiment; original GE untouched."""
import re

def once(s,a,b):
    assert s.count(a)==1,(a[:100],s.count(a))
    return s.replace(a,b)

def function(s,name):
    m=re.search(r'^static [^\n]*\b'+name+r'\(',s,re.M)
    assert m,name
    return s[m.start():s.index('\n}',m.start())+3]

def prepare(s):
    helpers=[]
    for name in ('read_pos_model_at','read_normal_model_at','read_uv_raw_at','read_colour_at'):
        t=function(s,name)
        if name=='read_pos_model_at':
            t=once(t,'    if (!vp) return read_pos_model(addr, vtype, pos_off, p);','')
        elif name=='read_normal_model_at':
            t=once(t,'    if (!vp) { read_normal_model(addr, vtype, norm_off, n); return; }','')
        elif name=='read_uv_raw_at':
            t=once(t,'    if (!vp) return read_uv_raw(addr, vtype, tex_off, u, v);','')
        else:
            t=once(t,'        else    c = psp_read32(addr + (uint32_t)col_off);','')
            t=once(t,'    else    c = psp_read16(addr + (uint32_t)col_off);','')
        t=t.replace(name,'geo120_'+name)
        assert 'psp_' not in t and 'g_' not in t,t
        helpers.append(t)
    # Keep EXACTLY the same float59 validation/counters/sticky-disable logic,
    # but consume the pure worker's arithmetic instead of calculating it again.
    # The implementation is in an include; supplied separately, not regex guessed.
    from pathlib import Path
    skin=(Path(__file__).parent/'ge_skin59.inc').read_text()
    tail=skin[skin.index(' sho_skin59.fast++;'):skin.rindex('\n}')]
    accept='''static void geo120_accept_skin(ge_mvert *o,const float *w,int want_normal,const ge_mvert *result){
 const float *p=result->pos,*n=result->nrm;
'''+tail.replace('sizeof p','sizeof o->pos').replace('sizeof n','sizeof o->nrm')+'\n}\n'
    prefix='\n'.join(helpers)+'\n'+accept+'\n#include "geo_mt120.inc"\n'
    s=once(s,'static const ge_mvert *g_mv_src;','static const ge_mvert *g_mv_src;\n'+prefix)
    s=once(s,'        uint32_t mdone = 0;','''        const uint64_t parallel_at120=psp_os_mono_ns();
        const int parallel120 = !g_mv_src && sho_geo120_prepare(count,stride,col_off,pos_off,tex_off,norm_off,any_light);
        const uint64_t parallel_ns120=psp_os_mono_ns()-parallel_at120;
        uint32_t mdone = 0;''')
    # Batch timing must not pretend that work moved before its old start
    # vanished. Include the per-PRIM dispatch/copy/join once, on the first batch.
    s=once(s,'const uint64_t elapsed108=psp_os_mono_ns()-sho_model_decode_at;',
           'const uint64_t elapsed108=psp_os_mono_ns()-sho_model_decode_at+(mdone==0?parallel_ns120:0);')
    old='else{sho_skin_float59=1;const int ok59=read_mvert(a,vtype,col_off,pos_off,tex_off,norm_off,any_light,&skin);sho_skin_float59=0;if(!ok59){sho_v108_end(1);break;}}'
    new='''else{
                         if(parallel120 && !sho_skin_disabled59){
                          const geo120_result *r120=&geo120_results[mdone+decoded];
                          skin=r120->base;
                          if(tex_off>=0 && VT_TEX(vtype))note_uv(skin.u,skin.v);
                          unsigned stage120=sho_v108_stage(V108_SKIN);
                          geo120_accept_skin(&skin,r120->weights,any_light,&r120->skin);
                          sho_v108_stage(stage120);geo120_consumed++;
                         }else{
                          sho_skin_float59=1;const int ok59=read_mvert(a,vtype,col_off,pos_off,tex_off,norm_off,any_light,&skin);sho_skin_float59=0;
                          if(!ok59){sho_v108_end(1);break;}
                         }
                        }'''
    s=once(s,old,new)
    return s
