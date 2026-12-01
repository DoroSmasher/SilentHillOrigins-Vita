/* 00.57: model-path decode diagnostics and float model-path UV.
 * Included right after ge_early43.inc, inside the generated GE source.
 *
 * Counters: how the decode loop gets its vertex bytes (span vs per-vertex
 * lookup, plain vs blended/skinned), which memory the vertex buffer lives in,
 * and how many model-path PRIMs lie entirely outside the clip volume
 * (model-space AABB through plain-double WVP; diagnostic only, it decides
 * nothing). */
typedef struct {
 uint64_t batches,null_span_batches,null_span_vertices,plain_vertices,
 blended_vertices,blended_misses,source_vertices,morph_vertices,
 region_ram,region_vram,region_other,prims,prims_out,verts,verts_out,uv_float,
 verts_out_blended,skip58_prims,skip58_verts,skip58_checked;
} sho_vtx57_stats;
static sho_vtx57_stats sho_vtx57;
void sho_ge_vtx57_report(unsigned long long out[20]){
 const uint64_t *s=(const uint64_t*)&sho_vtx57;for(int i=0;i<20;i++)out[i]=s[i];
 memset(&sho_vtx57,0,sizeof sho_vtx57);
}
/* 00.91: the per-vertex AABB and per-PRIM off-screen census of 00.57 were
   diagnostics; both are empty now (the 00.58 skip computes its own box). */
static inline void sho_aabb57(float lo[3],float hi[3],const float p[3]){(void)lo;(void)hi;(void)p;}
static inline void sho_aabb58(float lo[3],float hi[3],const float p[3]){
 for(int k=0;k<3;k++){if(p[k]<lo[k])lo[k]=p[k];if(p[k]>hi[k])hi[k]=p[k];}
}
static void sho_wvp_double57(double m[4][4]){
 double p[4][4],v[4][4],w[4][4],pv[4][4];
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){
  p[i][j]=g_tl.proj[4*j+i];
  v[i][j]=i<3?g_tl.view[3*j+i]:(j==3);
  w[i][j]=i<3?g_tl.world[3*j+i]:(j==3);
 }
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){double s=0;for(int k=0;k<4;k++)s+=p[i][k]*v[k][j];pv[i][j]=s;}
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){double s=0;for(int k=0;k<4;k++)s+=pv[i][k]*w[k][j];m[i][j]=s;}
}
static inline void sho_prim_end57(const float lo[3],const float hi[3],uint32_t n,uint32_t vaddr,int blended){(void)lo;(void)hi;(void)n;(void)vaddr;(void)blended;}
/* Model-path UV in plain float: (u*scale+offset)*size. The model path already
 * transforms geometry on the GPU in float; the difference from the exact GE
 * sum is far below 1/1000 texel. The CPU vertex path keeps uv_to_texels. */
static inline void sho_uv_float57(const uint8_t *vp,uint32_t a,uint32_t vtype,int tex_off,psp_vertex *out){
 float u,v;out->u=out->v=0.0f;
 if(!read_uv_raw_at(vp,a,vtype,tex_off,&u,&v))return;
 out->u=(u*g_ge.tex_scale_u+g_ge.tex_offset_u)*(float)g_ge.tex_w;
 out->v=(v*g_ge.tex_scale_v+g_ge.tex_offset_v)*(float)g_ge.tex_h;
 note_uv(out->u,out->v);sho_vtx57.uv_float++;
}

/* 00.67: |P|.|V|.|W| entry by entry. The GE combines the matrices and
 * transforms with every product and partial sum cut to 16 significant bits
 * (ge_wvp, ge_clip_sp), so its error is bounded by these magnitudes, not by
 * the size of the (possibly cancelled) result. SHO_GE_REL67 is that relative
 * bound with headroom; tests/outcode67_test.c measures the actual ratio. */
#define SHO_GE_REL67 (1.0/1024.0)
static void sho_wvp_abs67(double a[4][4]){
 double p[4][4],v[4][4],w[4][4],pv[4][4];
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){
  p[i][j]=fabs(g_tl.proj[4*j+i]);
  v[i][j]=i<3?fabs(g_tl.view[3*j+i]):(j==3);
  w[i][j]=i<3?fabs(g_tl.world[3*j+i]):(j==3);
 }
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){double s=0;for(int k=0;k<4;k++)s+=p[i][k]*v[k][j];pv[i][j]=s;}
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){double s=0;for(int k=0;k<4;k++)s+=pv[i][k]*w[k][j];a[i][j]=s;}
}
/* Planes (bit 0..3: x>w, x<-w, y>w, y<-w; bit 4: w<0) beyond which every
 * point of the box lies by more than the GE error bound; 0 when none. */
static unsigned sho_aabb_outmask58(const float lo[3],const float up[3]){
 double m[4][4],a[4][4];sho_wvp_double57(m);sho_wvp_abs67(a);
 unsigned all=0x1F;
 for(int c=0;c<8&&all;c++){
  const double x=(c&1)?up[0]:lo[0],y=(c&2)?up[1]:lo[1],z=(c&4)?up[2]:lo[2];
  double q[4],b[4];
  for(int i=0;i<4;i++){q[i]=m[i][0]*x+m[i][1]*y+m[i][2]*z+m[i][3];b[i]=a[i][0]*fabs(x)+a[i][1]*fabs(y)+a[i][2]*fabs(z)+a[i][3];}
  for(int i=0;i<4;i++)if(!isfinite(q[i])||!isfinite(b[i]))return 0;
  const double e=1e-4*(fabs(q[0])+fabs(q[1])+fabs(q[3]));
  const double ex=e+SHO_GE_REL67*(b[0]+b[3]),ey=e+SHO_GE_REL67*(b[1]+b[3]),ew=e+SHO_GE_REL67*b[3];
  unsigned out=0;
  if(q[0]-q[3]>ex)out|=1;if(-q[0]-q[3]>ex)out|=2;if(q[1]-q[3]>ey)out|=4;if(-q[1]-q[3]>ey)out|=8;if(q[3]<-ew)out|=16;
  all&=out;
 }
 return all;
}
/* 00.58: skip a non-blended model PRIM whose every vertex lies beyond one
 * clip plane (x>w, x<-w, y>w, y<-w) or behind the eye (w<0). Positions only
 * are read first; the exact emitter would reject every triangle of such a
 * PRIM (early43 XY/EYE), so nothing is drawn either way. A relative margin
 * of 1e-4 covers double-vs-GE rounding; anything unusual keeps the PRIM. */
static int sho_prim_offscreen58(uint32_t count,int stride,int pos_off){
 const uint32_t vtype=g_ge.vtype;
 if(!count||stride<=0||VT_INDEX(vtype)==3||!VT_POS(vtype))return 0;
 const int isz=VT_INDEX(vtype);
 const uint8_t *ispan=NULL,*vspan;uint32_t hi=count-1;
 if(isz){
  ispan=(const uint8_t*)psp_mem_read_ptr(g_ge.iaddr,count*(uint32_t)isz);if(!ispan)return 0;
  hi=0;for(uint32_t k=0;k<count;k++){const uint32_t ix=isz==1?ispan[k]:(uint32_t)ispan[2*k]|((uint32_t)ispan[2*k+1]<<8);if(ix>hi)hi=ix;}
 }
 vspan=(const uint8_t*)psp_mem_read_ptr(g_ge.vaddr,(hi+1)*(uint32_t)stride);if(!vspan)return 0;
 float lo[3]={INFINITY,INFINITY,INFINITY},up[3]={-INFINITY,-INFINITY,-INFINITY};
 for(uint32_t k=0;k<count;k++){
  const uint32_t ix=!isz?k:isz==1?ispan[k]:(uint32_t)ispan[2*k]|((uint32_t)ispan[2*k+1]<<8);
  float p[3];if(!read_pos_model_at(vspan+ix*(uint32_t)stride,0,vtype,pos_off,p))return 0;
  sho_aabb58(lo,up,p);
 }
 for(int k=0;k<3;k++)if(!isfinite(lo[k])||!isfinite(up[k]))return 0;
 sho_vtx57.skip58_checked++;
 const unsigned all=sho_aabb_outmask58(lo,up);
 if(!all)return 0;
 sho_vtx57.skip58_prims++;sho_vtx57.skip58_verts+=count;
 return 1;
}
