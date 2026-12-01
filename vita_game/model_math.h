#ifndef SHO_VITA_MODEL_MATH_H
#define SHO_VITA_MODEL_MATH_H
#include <math.h>
#include <float.h>
#include <stdint.h>
#include <psprecomp/render.h>
/* First model-space path: CPU skin/morph decode is retained. A cheap float
 * projection classifies triangles which need neither GE clipping nor
 * ambiguous fixed-point culling. The GPU performs the actual projection/fog.
 * Near-plane/guard-band/depth boundary batches retain the exact GE path. */
typedef struct {float u[12][4];} sho_model_uniforms;
static void sho_model_prepare(const psp_xform_state *s,unsigned w,unsigned h,sho_model_uniforms *o){
 double eye[4][4]={{0}};
 for(int y=0;y<3;y++)for(int x=0;x<4;x++){
  double v=x==3?s->view[9+y]:0;
  for(int k=0;k<3;k++)v+=(double)s->view[k*3+y]*s->world[x*3+k];
  eye[y][x]=v;
 }
 eye[3][3]=1;
 for(int y=0;y<4;y++)for(int x=0;x<4;x++){
  double v=0;for(int k=0;k<4;k++)v+=(double)s->proj[k*4+y]*eye[k][x];
  o->u[y][x]=(float)v;
 }
 for(int x=0;x<4;x++)o->u[4][x]=(float)eye[2][x];
 o->u[5][0]=s->vp_set?s->vp_xs:240;o->u[5][1]=s->vp_set?s->vp_ys:-136;
 o->u[5][2]=s->vp_set?s->vp_xc-s->off_x:240;
 o->u[5][3]=s->vp_set?s->vp_yc-s->off_y:136;
 o->u[6][0]=s->vp_zs?s->vp_zs:32767.5f;
 o->u[6][1]=s->vp_zs?s->vp_zc:32767.5f;
 o->u[6][2]=s->fog_end;o->u[6][3]=s->fog_range;
 o->u[7][0]=(float)w;o->u[7][1]=(float)h;o->u[7][2]=(float)s->fog_enable;o->u[7][3]=0;
 for(int y=0;y<3;y++)for(int x=0;x<4;x++)o->u[8+y][x]=s->tgen[x*3+y];
 /* Claude 168: the flags the shaders test, as the GE applies them: only map
  * mode 1 uses the matrix; its UV source is projection mode 1, and modes 0, 2
  * and 3 (position, both normals: the decoder reads no normal) the position.
  * Map modes 2 and 3 keep the vertex's own UV. */
 o->u[11][0]=s->tex_map_mode==1;o->u[11][1]=s->tex_map_mode==1&&s->tex_proj_mode==1;
 o->u[11][2]=(float)s->tex_w;o->u[11][3]=(float)s->tex_h;
}
enum {SHO_MODEL_ACCEPT,SHO_MODEL_DISABLED,SHO_MODEL_CLEAR,SHO_MODEL_FLAT,
 SHO_MODEL_TEXGEN,SHO_MODEL_SPOT_SPEC,SHO_MODEL_NONFINITE,SHO_MODEL_REASON_COUNT};
static int sho_model_state_reason(const psp_xform_state *s,int flat,int clear,int light_mode){
 if(!s)return SHO_MODEL_NONFINITE;
 if(clear)return SHO_MODEL_CLEAR;
 if(light_mode==1)return SHO_MODEL_ACCEPT; /* R16 ignores material colour/UV. */
 if(flat)return SHO_MODEL_FLAT;
 /* Claude 168: every map/projection mode; sho_model_prepare maps them. */
 if(s->tex_map_mode==1)for(int k=0;k<12;k++)if(!isfinite(s->tgen[k]))return SHO_MODEL_NONFINITE;
 if(s->lighting)for(int i=0;i<4;i++)if(s->light[i].enable){
  /* Claude 167: spot lights, specular and powered diffuse run on the GPU too. */
  if(s->light[i].type<0||s->light[i].type>2||s->light[i].kind<0||s->light[i].kind>2)return SHO_MODEL_SPOT_SPEC;
  for(int k=0;k<3;k++)if(!isfinite(s->light[i].pos[k])||!isfinite(s->light[i].atten[k])||!isfinite(s->light[i].dir[k]))return SHO_MODEL_NONFINITE;
  if(!isfinite(s->light[i].cutoff)||!isfinite(s->light[i].exponent))return SHO_MODEL_NONFINITE;
 }
 if(s->lighting&&!isfinite(s->mat_spec_coef))return SHO_MODEL_NONFINITE;
 if(s->fog_enable&&(!isfinite(s->fog_end)||!isfinite(s->fog_range)))return SHO_MODEL_NONFINITE;
 return SHO_MODEL_ACCEPT;
}
static int sho_model_state_supported(const psp_xform_state *s,int flat,int clear,int light_mode){
 return sho_model_state_reason(s,flat,clear,light_mode)==SHO_MODEL_ACCEPT;
}
static void sho_model_uv(const sho_model_uniforms *o,const psp_model_vertex *v,float uvq[3]){
 uvq[0]=v->u;uvq[1]=v->v;uvq[2]=1;
 if(o->u[11][0]!=1)return;
 float src[4]={v->pos[0],v->pos[1],v->pos[2],1};
 if(o->u[11][1]==1){src[0]=v->u/(o->u[11][2]?o->u[11][2]:1);src[1]=v->v/(o->u[11][3]?o->u[11][3]:1);src[2]=0;}
 for(int y=0;y<3;y++){uvq[y]=0;for(int x=0;x<4;x++)uvq[y]+=o->u[8+y][x]*src[x];}
 uvq[0]*=o->u[11][2];uvq[1]*=o->u[11][3];
}
typedef struct {float x,y,z,w,fog;} sho_model_projection;
static int sho_model_project(const sho_model_uniforms *o,const psp_model_vertex *v,sho_model_projection *p){
 float c[4],err[4];
 for(int y=0;y<4;y++){
  float a=o->u[y][0]*v->pos[0],b=o->u[y][1]*v->pos[1],d=o->u[y][2]*v->pos[2],e=o->u[y][3];
  c[y]=((a+b)+d)+e;
  err[y]=32*FLT_EPSILON*(fabsf(a)+fabsf(b)+fabsf(d)+fabsf(e)+1);
  if(!isfinite(c[y]))return 0;
 }
 float w=c[3],margin=fmaxf(w*.001f,err[3]);
 if(!(w>1e-5f&&err[3]<w*.001f))return 0;
 for(int i=0;i<3;i++)if(!(fabsf(c[i])+err[i]<w-margin))return 0;
 p->x=c[0]/w*o->u[5][0]+o->u[5][2];
 p->y=c[1]/w*o->u[5][1]+o->u[5][3];
 p->z=floorf(c[2]/w*o->u[6][0]+o->u[6][1]);p->w=w;
 float ez=0;for(int i=0;i<3;i++)ez+=o->u[4][i]*v->pos[i];ez+=o->u[4][3];
 p->fog=o->u[7][2]?fminf(255,fmaxf(0,floorf((o->u[6][2]+ez)*o->u[6][3]*256)))/255.f:1;
 /* W=1 GPU output intentionally retains PSP's affine color/fog and manual
  * projective UV. Hardware clipping is safe only after this interior proof. */
 return isfinite(p->x)&&isfinite(p->y)&&isfinite(p->z)&&isfinite(p->fog)&&
  p->x>1&&p->x<o->u[7][0]-1&&p->y>1&&p->y<o->u[7][1]-1&&p->z>1&&p->z<65534;
}
static unsigned sho_model_triangle_count(int prim,unsigned count){
 return prim==PSP_PRIM_TRIANGLES?count/3:count>=3?count-2:0;
}
static void sho_model_indices(int prim,unsigned tri,unsigned out[3]){
 if(prim==PSP_PRIM_TRIANGLES){out[0]=tri*3;out[1]=tri*3+1;out[2]=tri*3+2;}
 else if(prim==PSP_PRIM_TRIANGLE_FAN){out[0]=0;out[1]=tri+1;out[2]=tri+2;}
 else{out[0]=tri+(tri&1);out[1]=tri+1-(tri&1);out[2]=tri+2;}
}
static float sho_model_area(const sho_model_projection p[3]){
 /* The orientation proof leaves small/sliver triangles on exact GE. */
 return (p[1].x-p[0].x)*(p[2].y-p[0].y)-(p[1].y-p[0].y)*(p[2].x-p[0].x);
}
#endif
