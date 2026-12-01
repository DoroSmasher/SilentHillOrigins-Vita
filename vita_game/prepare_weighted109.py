"""Weak native bridge before weighted CPU decode. Reference GE is untouched."""
def once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b)

def prepare(s):
    anchor='static const ge_mvert *g_mv_src;'
    helper='''
static int sho_decode_weighted109(const sho_weighted_key109 *k,sho_weighted_vertex109 *out){
 for(unsigned i=0;i<k->count;i++){
  uint32_t a=vertex_addr(i,(int)k->stride);ge_mvert m;float weights[8]={0};
  if(!read_vertex_set(a,k->vtype,k->col_off,k->pos_off,k->tex_off,k->norm_off,k->want_normal,&m,weights))return 0;
  mvert_texels(&m,k->vtype,k->tex_off);
  float *o=out[i].f;memcpy(o,m.pos,12);
  for(unsigned j=0;j<4;j++)o[3+j]=((m.rgba>>(8*j))&255)/255.f;
  o[7]=m.u;o[8]=m.v;memcpy(o+9,m.nrm,12);o[12]=1;
  memcpy(out[i].w,weights,32);
 }return 1;
}
'''
    # vertex_addr is defined later; forward declaration matches its real ABI.
    s=once(s,anchor,anchor+'\nstatic uint32_t vertex_addr(uint32_t i, int stride);\n'+helper)
    anchor='    if(sho_ge_try_resident93 && !g_mv_src'
    hook='''    if(g_vl.w_fmt){
        if(count>512 && count<=SHO_W109_VERTICES){sho_admission111[11][0]++;sho_admission111[11][1]+=(unsigned)count;}
        unsigned wr=0;
        if(!sho_ge_try_weighted109)wr=1;
        else if(g_mv_src)wr=2;
        else if(g_vl.morph_n!=1)wr=3;
        else if(screen_space)wr=4;
        else if(type!=PSP_PRIM_TRIANGLES && type!=PSP_PRIM_TRIANGLE_STRIP && type!=PSP_PRIM_TRIANGLE_FAN)wr=5;
        else if(count<3)wr=6;
        else if(count>SHO_W109_VERTICES)wr=7;
        else if(stride<=0||stride>128)wr=8;
        sho_admission111[wr][0]++;sho_admission111[wr][1]+=count>0?(unsigned)count:0;
        if(!wr){
            psp_xform_state wx;fill_xform_state(&wx);
            sho_weighted_key109 wk={0};wk.address=g_ge.vaddr;wk.index_address=g_ge.iaddr;wk.vtype=g_ge.vtype;
            wk.count=count;wk.stride=(unsigned)stride;wk.col_off=col_off;wk.pos_off=pos_off;wk.tex_off=tex_off;wk.norm_off=norm_off;
            wk.want_normal=any_light;wk.colour=current_colour();wk.bones=(unsigned)g_vl.w_n;
            wk.uv[0]=g_ge.tex_scale_u;wk.uv[1]=g_ge.tex_scale_v;wk.uv[2]=g_ge.tex_offset_u;wk.uv[3]=g_ge.tex_offset_v;
            wk.tex_w=g_ge.tex_w;wk.tex_h=g_ge.tex_h;
            if(sho_ge_try_weighted109(type,&wk,&wx,g_tl.bone,sho_decode_weighted109)){
                sho_admission111[9][0]++;sho_admission111[9][1]+=count;return;
            }
            sho_admission111[10][0]++;sho_admission111[10][1]+=count;
        }
    }
'''
    s=once(s,anchor,hook+anchor)
    prefix='''#include "weighted109.h"
static uint64_t sho_admission111[12][2];
void sho_ge_weighted_admission111(uint64_t out[12][2]){memcpy(out,sho_admission111,sizeof sho_admission111);memset(sho_admission111,0,sizeof sho_admission111);}
extern int sho_ge_try_weighted109(unsigned,const sho_weighted_key109*,const psp_xform_state*,const float*,sho_weighted_decode109) __attribute__((weak));
'''
    return prefix+s
