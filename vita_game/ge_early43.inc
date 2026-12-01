/* Included in generated native GE after its exact matrix/clip/screen functions.
 * No ordinary float WVP approximation. Only within a single immutable PRIM.
 * Position cache never owns a guest pointer or a material/lighting result. */
#include "early_clip.h"
#include "ge_retry61.inc"
typedef struct {float clip[4],sx,sy,sz;int x,y;unsigned ready;} sho_pos43;
static struct {uint32_t epoch,key[3];sho_pos43 value;} sho_pos_cache43[1024];
static uint32_t sho_pos_epoch43;
static int sho_early_enabled43=1,sho_early_scope43,sho_early_matrix43;
static ge_sp sho_early_wsp43[4][4];
static sho_pos43 *sho_early_src43;
static sho_early43_stats sho_early_stats43;
void sho_ge_early43_configure(int enabled){sho_early_enabled43=!!enabled;}
void sho_ge_early43_report(sho_early43_stats *out){*out=sho_early_stats43;memset(&sho_early_stats43,0,sizeof sho_early_stats43);}
static void sho_early_begin43(void){
 sho_retry_begin61();
 if(!++sho_pos_epoch43){memset(sho_pos_cache43,0,sizeof sho_pos_cache43);sho_pos_epoch43=1;}
 sho_early_scope43=1;sho_early_matrix43=0;
}
static void sho_early_end43(void){sho_early_scope43=0;sho_early_matrix43=0;}
static unsigned sho_pos_slot43(const float pos[3],uint32_t key[3]){
 memcpy(key,pos,12);uint32_t h=2166136261u;
 for(int i=0;i<3;i++){h=(h^key[i])*16777619u;h^=h>>16;}
 return (h^(h>>10)^(h>>20))&1023;
}
static void sho_early_matrix_prepare43(void){
 if(sho_early_matrix43)return;
 double m[4][4];ge_wvp(m);
 for(int i=0;i<4;i++)for(int j=0;j<4;j++)sho_early_wsp43[i][j]=ge_sp_of(m[i][j]);
 sho_early_matrix43=1;sho_early_stats43.matrix_calculations++;
}
static sho_pos43 sho_early_position43(const float pos[3]){
 uint32_t key[3];unsigned s=sho_pos_slot43(pos,key);
 if(sho_pos_cache43[s].epoch==sho_pos_epoch43&&!memcmp(sho_pos_cache43[s].key,key,12)){
  sho_early_stats43.clip_hits++;return sho_pos_cache43[s].value;
 }
 sho_pos43 value={0};ge_clip_sp(sho_early_wsp43,pos,value.clip);
 sho_early_stats43.clip_calculations++;
 sho_pos_cache43[s].epoch=sho_pos_epoch43;memcpy(sho_pos_cache43[s].key,key,12);sho_pos_cache43[s].value=value;
 return value;
}
static void sho_early_screen43(sho_pos43 *p,const float model[3]){
 if(p->ready){sho_early_stats43.screen_hits++;return;}
 /* Multiple copies of one position in the current expanded run can still
    have ready=0. Recover a screen result calculated by a preceding triangle. */
 uint32_t key[3];unsigned s=sho_pos_slot43(model,key);
 if(sho_pos_cache43[s].epoch==sho_pos_epoch43&&!memcmp(sho_pos_cache43[s].key,key,12)&&sho_pos_cache43[s].value.ready){
  *p=sho_pos_cache43[s].value;sho_early_stats43.screen_hits++;return;
 }
 clip_to_screen(p->clip,&p->sx,&p->sy,&p->sz,&p->x,&p->y);p->ready=1;
 sho_early_stats43.screen_calculations++;
 if(sho_pos_cache43[s].epoch==sho_pos_epoch43&&!memcmp(sho_pos_cache43[s].key,key,12))sho_pos_cache43[s].value=*p;
}
static int sho_early_reason43(sho_pos43 p[3],const psp_model_vertex v[3]){
 const float *c[3]={p[0].clip,p[1].clip,p[2].clip};
 for(int i=0;i<3;i++)for(int k=0;k<4;k++)if(!isfinite(c[i][k]))return SHO_E43_NONFINITE;
 if(c[0][3]<=0&&c[1][3]<=0&&c[2][3]<=0)return SHO_E43_EYE;
 for(int k=0;k<2;k++){
  if((c[0][k]>c[0][3]&&c[1][k]>c[1][3]&&c[2][k]>c[2][3])||
     (c[0][k]<-c[0][3]&&c[1][k]<-c[1][3]&&c[2][k]<-c[2][3]))return SHO_E43_XY;
 }
 if(g_tl.depth_clamp){
  if(c[0][2]>c[0][3]&&c[1][2]>c[1][3]&&c[2][2]>c[2][3])return SHO_E43_FAR;
  int outside=0;for(int i=0;i<3;i++)outside+=c[i][2]+c[i][3]<0;
  if(outside==3)return SHO_E43_NEAR;
  if(outside)return SHO_E43_SPLIT; /* Preserve exact cut vertices/attributes. */
 }else for(int i=0;i<3;i++){
  if(c[i][3]==0)return SHO_E43_EYE;
  float z=c[i][2]/c[i][3];if(!(z>=-1&&z<=1))return SHO_E43_DEPTH;
 }
 /* From here only the exact emit_tri_indexed fast path may be rejected.
    Mixed/near-zero W remains unchanged on the original slow clip path. */
 for(int i=0;i<3;i++)if(!(c[i][3]>1e-6f))return SHO_E43_KEEP;
 float ox=g_tl.vp_set?g_tl.off_x:1808.f,oy=g_tl.vp_set?g_tl.off_y:1912.f;
 for(int i=0;i<3;i++){
  sho_early_screen43(&p[i],v[i].pos);
  if(p[i].sx<-ox||p[i].sx>=4096-ox||p[i].sy<-oy||p[i].sy>=4096-oy)return SHO_E43_GUARD;
 }
 if(g_tl.cull_enable){
  /* Keep pathological fixed-point ranges on the original emitter; do not
     turn its int subtraction/area edge cases into an early rejection. */
  for(int i=0;i<3;i++)if(p[i].x<-(1<<26)||p[i].x>(1<<26)||p[i].y<-(1<<26)||p[i].y>(1<<26))return SHO_E43_KEEP;
  int64_t ax=(int64_t)p[1].x-p[0].x,ay=(int64_t)p[1].y-p[0].y;
  int64_t bx=(int64_t)p[2].x-p[0].x,by=(int64_t)p[2].y-p[0].y;
  int64_t area=ax*by-ay*bx;
  if(area!=0&&((area<0)==(g_tl.cull_ccw!=0)))return SHO_E43_CULL;
 }
 return SHO_E43_KEEP;
}
/* Small native CPU gate. Its reference is the actual unchanged GE emitter,
   with a private counting backend: it never submits GXM work. */
static unsigned sho_early_probe_draws43;
static void sho_early_probe_draw43(int prim,const psp_vertex *v,int n){(void)prim;(void)v;sho_early_probe_draws43+=(unsigned)n;}
unsigned sho_ge_early43_selftest(void){
 __typeof__(g_tl) saved=g_tl;sho_early43_stats stats=sho_early_stats43;
 psp_render_backend be={.draw=sho_early_probe_draw43};uint32_t seed=0x43c1e;
 unsigned errors=0,rejected=0;uint64_t guard=g_clip_guard,eye=g_clip_eye,z=g_clip_z,split=g_clip_split,culled=g_culled;
 sho_early_begin43();
 for(unsigned trial=0;trial<1024;trial++){
  memset(&g_tl,0,sizeof g_tl);g_tl.depth_clamp=trial&1;g_tl.cull_enable=(trial>>1)&1;g_tl.cull_ccw=(trial>>2)&1;
  g_tl.vp_set=1;g_tl.vp_xs=240;g_tl.vp_ys=-136;g_tl.vp_xc=240;g_tl.vp_yc=136;g_tl.vp_zs=32767.5f;g_tl.vp_zc=32767.5f;
  sho_pos43 p[3]={0};psp_model_vertex mv[3]={0};psp_vertex sv[3]={0};float cl[3][4];
  for(int i=0;i<3;i++){
   for(int k=0;k<4;k++){seed=seed*1664525u+1013904223u;p[i].clip[k]=((int)(seed>>16)-32768)/8192.f;}
   /* Invalid epochs keep this clip-only probe out of the model-position cache. */
   if(trial%16==0)p[i].clip[3]=0;if(trial%16==1)p[i].clip[2]=-p[i].clip[3];
   memcpy(cl[i],p[i].clip,16);
   if(cl[i][3]>1e-6f)clip_to_screen(cl[i],&sv[i].precise_x,&sv[i].precise_y,&sv[i].z,&sv[i].x,&sv[i].y);
   sv[i].precise=1;sv[i].rgba=0xFF998877u;sv[i].inv_w=1;sv[i].tex_q=1;
  }
  /* Clear cached screen results: synthetic clips have no matching models. */
  if(!++sho_pos_epoch43){memset(sho_pos_cache43,0,sizeof sho_pos_cache43);sho_pos_epoch43=1;}
  int reason=sho_early_reason43(p,mv);sho_early_probe_draws43=0;
  emit_tri_indexed(&be,sv,cl,0,1,2,0);
  if(reason>=SHO_E43_EYE){rejected++;errors+=sho_early_probe_draws43!=0;}
 }
 if(!rejected)errors++;
 g_tl=saved;sho_early_stats43=stats;g_clip_guard=guard;g_clip_eye=eye;g_clip_z=z;g_clip_split=split;g_culled=culled;
 sho_early_end43();sho_early_enabled43=errors?0:sho_early_enabled43;
 fprintf(stderr,"GE EARLY SELFTEST43 errors=%u cases=1024 rejected=%u exact_emitter=1 GXM_submission=0\n",errors,rejected);
 return errors;
}
