/* Claude 210 diagnostic: one-frame draw record shared by the Vita renderer
 * and the desktop debug host, so the same model draw can be compared line by
 * line. The extent uses the renderer's own projection (sho_model_prepare):
 * guest screen bounds of the vertices in front of the eye, the projected
 * texture coordinates (texture map mode 1) in texels, and how many vertices
 * are behind the eye. */
#ifndef SHO_FRAME_RECORD_H
#define SHO_FRAME_RECORD_H
#include <stdio.h>
#include "model_math.h"
typedef struct {float x0,x1,y0,y1,u0,u1,v0,v1;int behind,front;} sho_frame_extent;
static inline sho_frame_extent sho_frame_model_extent(const psp_model_vertex *v,int count,const psp_xform_state *s){
 sho_model_uniforms m;sho_model_prepare(s,1,1,&m);
 sho_frame_extent e={1e30f,-1e30f,1e30f,-1e30f,1e30f,-1e30f,1e30f,-1e30f,0,0};
 for(int i=0;i<count;i++){
  const float p[4]={v[i].pos[0],v[i].pos[1],v[i].pos[2],1};float c[4];
  for(int r=0;r<4;r++)c[r]=m.u[r][0]*p[0]+m.u[r][1]*p[1]+m.u[r][2]*p[2]+m.u[r][3]*p[3];
  if(!(c[3]>0)){e.behind++;continue;}
  e.front++;
  const float sx=c[0]/c[3]*m.u[5][0]+m.u[5][2],sy=c[1]/c[3]*m.u[5][1]+m.u[5][3];
  if(sx<e.x0)e.x0=sx;if(sx>e.x1)e.x1=sx;if(sy<e.y0)e.y0=sy;if(sy>e.y1)e.y1=sy;
  if(m.u[11][0]>0.5f){
   const float src[4]={m.u[11][1]>0.5f?v[i].u/(s->tex_w>1?s->tex_w:1):p[0],m.u[11][1]>0.5f?v[i].v/(s->tex_h>1?s->tex_h:1):p[1],m.u[11][1]>0.5f?0:p[2],1};
   float q[3];for(int r=0;r<3;r++)q[r]=m.u[8+r][0]*src[0]+m.u[8+r][1]*src[1]+m.u[8+r][2]*src[2]+m.u[8+r][3]*src[3];
   if(q[2]!=0){const float u=q[0]*s->tex_w/q[2],w=q[1]*s->tex_h/q[2];
    if(u<e.u0)e.u0=u;if(u>e.u1)e.u1=u;if(w<e.v0)e.v0=w;if(w>e.v1)e.v1=w;}
  }
 }
 return e;
}
/* The model draw as one line (prefix names the platform). */
static inline void sho_frame_model_line(FILE *out,const char *prefix,unsigned long long n,uint32_t target,int tfmt,const int sc[4],
 uint32_t tex,int fmt,int tw,int th,uint32_t clut,int blend,int src,int dst,int eq,uint32_t fixa,uint32_t fixb,uint32_t pmask,int wc,int wa,
 int ztest,int zwrite,int prim,const psp_model_vertex *v,int count,const psp_xform_state *s){
 const sho_frame_extent e=sho_frame_model_extent(v,count,s);
 fprintf(out,"%s n=%llu target=%08X tfmt=%d sc=%d,%d-%d,%d prim=%d count=%d tex=%08X fmt=%d %dx%d clut=%08X blend=%d %d/%d/%d fixa=%06X fixb=%06X pmask=%08X wc=%d wa=%d z=%d/%d map=%d/%d texwh=%dx%d lit=%d vp=%.1f,%.1f,%.1f,%.1f off=%.1f,%.1f screen=%.1f..%.1f,%.1f..%.1f behind=%d front=%d uv=%.1f..%.1f,%.1f..%.1f rgba0=%08X",
  prefix,n,target,tfmt,sc[0],sc[1],sc[2],sc[3],prim,count,tex,fmt,tw,th,clut,blend,src,dst,eq,fixa&0xFFFFFFu,fixb&0xFFFFFFu,pmask,wc,wa,ztest,zwrite,
  s->tex_map_mode,s->tex_proj_mode,s->tex_w,s->tex_h,s->lighting,s->vp_xs,s->vp_ys,s->vp_xc,s->vp_yc,s->off_x,s->off_y,
  e.x0,e.x1,e.y0,e.y1,e.behind,e.front,e.u0,e.u1,e.v0,e.v1,count>0?v[0].rgba:0u);
 if(s->lighting)for(int i=0;i<4;i++)if(s->light[i].enable)
  fprintf(out," L%d=t%d/k%d pos=%.2f,%.2f,%.2f dir=%.2f,%.2f,%.2f cut=%.3f exp=%.2f att=%.3f,%.3f,%.3f dif=%.2f,%.2f,%.2f",i,s->light[i].type,s->light[i].kind,
   s->light[i].pos[0],s->light[i].pos[1],s->light[i].pos[2],s->light[i].dir[0],s->light[i].dir[1],s->light[i].dir[2],s->light[i].cutoff,s->light[i].exponent,
   s->light[i].atten[0],s->light[i].atten[1],s->light[i].atten[2],s->light[i].dif[0],s->light[i].dif[1],s->light[i].dif[2]);
 fputc('\n',out);
}
#endif
