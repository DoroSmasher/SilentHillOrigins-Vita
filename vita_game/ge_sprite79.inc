/* Claude 79: GE side of the GPU sprite path (sprite79.h, sprite79.inc).
 * Same gate as sho_sprite175 plus: perspective (not screen-space), not
 * indexed, finite positions. The two endpoint records of each sprite are
 * read from the owned span with the GE's own decoders and repacked; the
 * renderer projects them on the GPU. Any refusal happens before the first
 * slot is queued, so the CPU path then draws the whole PRIM. */
#include "sprite79.h"
extern int sho_sprite79_accept(void) __attribute__((weak));
extern int sho_sprite79_draw(const sho_sprite79_state *s,const float *slots,unsigned sprites,float alpha_lo,float alpha_hi) __attribute__((weak));
static float sprite79_slots[SHO_SPRITE79_MAX*SHO_SPRITE79_SLOT_FLOATS] __attribute__((aligned(16)));
static uint64_t sho_sprite79_prims;
static int sho_sprite79_ge(uint32_t count,int col_off,int pos_off,int tex_off,int stride,int screen_space){
 const uint32_t vtype=g_ge.vtype;
 if(!sho_sprite79_accept||!sho_sprite79_draw||screen_space||g_mv_src||g_vl.w_fmt||g_vl.morph_n!=1||g_tl.lighting||
    g_tl.tex_map_mode!=0||sho_model_cpu_retry||g_prof_on>0||!VT_POS(vtype)||VT_INDEX(vtype)||stride<=0||count<2)return 0;
 const uint32_t sprites=count/2;
 const uint64_t va=(uint64_t)(g_ge.vaddr&PSP_ADDR_MASK),bytes=(uint64_t)sprites*2u*(unsigned)stride;
 if(va+bytes>UINT32_MAX)return 0;
 const uint8_t *span=(const uint8_t*)psp_mem_read_ptr((uint32_t)va,(uint32_t)bytes);
 if(!span)return 0;
 sho_sprite79_state s;memset(&s,0,sizeof s);
 {double wvp[4][4];ge_wvp(wvp);
  for(int i=0;i<4;i++)for(int j=0;j<4;j++){s.m[i][j]=(float)wvp[i][j];if(!isfinite(s.m[i][j]))return 0;}}
 if(VT_POS(vtype)==3)for(uint32_t i=0;i<sprites*2u;i++){
  float p[3];memcpy(p,span+(size_t)i*(unsigned)stride+pos_off,12);
  if(!isfinite(p[0])||!isfinite(p[1])||!isfinite(p[2]))return 0;
 }
 if(!sho_sprite79_accept())return 0;
 memcpy(s.world,g_tl.world,sizeof s.world);memcpy(s.view,g_tl.view,sizeof s.view);
 s.fog_end=g_tl.fog_end;s.fog_range=g_tl.fog_range;s.fog_enable=g_tl.fog_enable;
 s.vp_xs=g_tl.vp_xs;s.vp_xc=g_tl.vp_xc;s.vp_ys=g_tl.vp_ys;s.vp_yc=g_tl.vp_yc;s.vp_zs=g_tl.vp_zs;s.vp_zc=g_tl.vp_zc;
 s.off_x=g_tl.off_x;s.off_y=g_tl.off_y;s.vp_set=g_tl.vp_set;
 s.su=g_ge.tex_scale_u;s.ou=g_ge.tex_offset_u;s.sv=g_ge.tex_scale_v;s.ov=g_ge.tex_offset_v;
 s.tw=(float)g_ge.tex_w;s.th=(float)g_ge.tex_h;
 const uint32_t base=current_colour();
 const int vertex_colour=col_off>=0&&VT_COLOR(vtype)>=4,has_uv=tex_off>=0&&VT_TEX(vtype);
 const uint64_t at=psp_os_mono_ns();
 for(uint32_t done=0;done<sprites;){
  unsigned n=sprites-done;if(n>SHO_SPRITE79_MAX)n=SHO_SPRITE79_MAX;
  float alo=1,ahi=0;
  for(unsigned i=0;i<n;i++){
   const uint8_t *a=span+(size_t)(done+i)*2u*(unsigned)stride,*b=a+stride;
   float *o=sprite79_slots+(size_t)i*SHO_SPRITE79_SLOT_FLOATS;
   read_pos_model_at(a,0,vtype,pos_off,o);read_pos_model_at(b,0,vtype,pos_off,o+3);
   o[6]=o[7]=o[8]=o[9]=0;
   if(has_uv){read_uv_raw_at(a,0,vtype,tex_off,&o[6],&o[7]);read_uv_raw_at(b,0,vtype,tex_off,&o[8],&o[9]);}
   /* Colour of endpoint 1, as the CPU quad takes it. */
   const uint32_t c=vertex_colour?read_colour_at(b,0,vtype,col_off):base;
   memcpy(o+10,&c,4);note_colour(c);
   const float alpha=(float)(c>>24)/255.f;if(alpha<alo)alo=alpha;if(alpha>ahi)ahi=alpha;
   o[11]=has_uv?1.f:0.f;o[12]=0;
  }
  /* The renderer refuses only an empty or oversized part, never after accept. */
  if(!sho_sprite79_draw(&s,sprite79_slots,n,alo,ahi)&&!done)return 0;
  done+=n;
 }
 if(g_tl.fog_enable)g_fog_verts+=sprites*2u;
 g_xformed+=sprites*2u;game_ge_vertex_profile(psp_os_mono_ns()-at,sprites*2u);
 sho_sprite175_prims++;sho_sprite175_vertices+=count;sho_sprite79_prims++;
 return 1;
}
