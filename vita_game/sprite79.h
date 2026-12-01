/* Claude 79: transformed SPRITES drawn on the GPU (GXM instancing).
 *
 * c75/SPRITE180 transform every sprite vertex on the CPU (CPU1 + the CPU2
 * helper) and the backend then builds a quad per sprite (emit_quad139). At
 * the truck that is 23.4 ms/frame of PATH174 wall for ~1900 rain sprites in
 * 16 batches (01.72). Here the CPU only repacks the guest's two endpoint
 * records into one 52-byte stream slot per sprite; sprite_v79.cg projects
 * both endpoints and builds the corner, so the GPU does the per-vertex work.
 *
 * Slot (13 floats, the live stream's slot size): pos A [0..2], pos B [3..5],
 * raw UV A/B [6..9] (normalised as read_uv_raw_at), colour B [10] as the
 * guest's 8888 bytes, [11] 1.0 when the vertex type has UVs, [12] unused.
 *
 * Uniform rows (spriteU, in the packet's model_uniforms rows 0..9):
 *  0..3 WVP rows (m[i][0..3], the floats sprite180 uses)
 *  4 vp_xs vp_xc off_x vp_set        5 vp_ys vp_yc off_y 0
 *  6 vp_zs vp_zc fog_enable fog_end  7 fog_range su ou tw
 *  8 sv ov th 0                      9 eye-z row: view row 2 times world
 * The CPU reference below is sho_sprite175/sprite180_kernel plus
 * sho_quad_stream139 (colour/fog from endpoint 1, depth from endpoint 0,
 * affine UVs, transposed UV axes when exactly one screen axis is reversed). */
#ifndef SHO_SPRITE79_H
#define SHO_SPRITE79_H
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct {
 float m[4][4],world[12],view[12],fog_end,fog_range;
 float vp_xs,vp_xc,vp_ys,vp_yc,vp_zs,vp_zc,off_x,off_y;
 float su,ou,sv,ov,tw,th;int vp_set,fog_enable;
} sho_sprite79_state;

enum { SHO_SPRITE79_ROWS=10, SHO_SPRITE79_SLOT_FLOATS=13, SHO_SPRITE79_MAX=512 };

static inline void sho_sprite79_rows(const sho_sprite79_state *s,float u[SHO_SPRITE79_ROWS][4]){
 memset(u,0,sizeof(float)*SHO_SPRITE79_ROWS*4);
 for(int i=0;i<4;i++)for(int j=0;j<4;j++)u[i][j]=s->m[i][j];
 u[4][0]=s->vp_xs;u[4][1]=s->vp_xc;u[4][2]=s->off_x;u[4][3]=(float)(s->vp_set!=0);
 u[5][0]=s->vp_ys;u[5][1]=s->vp_yc;u[5][2]=s->off_y;
 u[6][0]=s->vp_zs;u[6][1]=s->vp_zc;u[6][2]=(float)(s->fog_enable!=0);u[6][3]=s->fog_end;
 u[7][0]=s->fog_range;u[7][1]=s->su;u[7][2]=s->ou;u[7][3]=s->tw;
 u[8][0]=s->sv;u[8][1]=s->ov;u[8][2]=s->th;
 /* eye.z = v2*w0 + v5*w1 + v8*w2 + v11, w = world * p (mul_4x3, columns). */
 const float *w=s->world,*v=s->view;
 for(int k=0;k<3;k++)u[9][k]=v[2]*w[k*3]+v[5]*w[k*3+1]+v[8]*w[k*3+2];
 u[9][3]=v[2]*w[9]+v[5]*w[10]+v[8]*w[11]+v[11];
}

/* One endpoint exactly as sprite180_kernel / sho_sprite175 compute it. */
typedef struct {float x,y,z,u,v;int fog;uint32_t rgba;} sho_sprite79_point;
static inline void sho_sprite79_mul_4x3(const float m[12],const float in[3],float out[3]){
 out[0]=m[0]*in[0]+m[3]*in[1]+m[6]*in[2]+m[9];
 out[1]=m[1]*in[0]+m[4]*in[1]+m[7]*in[2]+m[10];
 out[2]=m[2]*in[0]+m[5]*in[1]+m[8]*in[2]+m[11];
}
static inline sho_sprite79_point sho_sprite79_reference(const sho_sprite79_state *s,const float model[3],
                                                        float raw_u,float raw_v,int has_uv,uint32_t rgba){
 sho_sprite79_point o={0};o.rgba=rgba;o.fog=255;
 if(s->fog_enable){
  float world[3],eye[3];sho_sprite79_mul_4x3(s->world,model,world);sho_sprite79_mul_4x3(s->view,world,eye);
  const float f=(s->fog_end+eye[2])*s->fog_range;
  if(!isfinite(f)||f<=0.0f)o.fog=0;
  else if(f<1.0f)o.fog=(int)(f*256.0f)>255?255:(int)(f*256.0f);
 }
 if(has_uv){o.u=(raw_u*s->su+s->ou)*s->tw;o.v=(raw_v*s->sv+s->ov)*s->th;}
 const float (*m)[4]=s->m;
 const float cx=m[0][0]*model[0]+m[0][1]*model[1]+m[0][2]*model[2]+m[0][3];
 const float cy=m[1][0]*model[0]+m[1][1]*model[1]+m[1][2]*model[2]+m[1][3];
 const float cz=m[2][0]*model[0]+m[2][1]*model[1]+m[2][2]*model[2]+m[2][3];
 const float cw=m[3][0]*model[0]+m[3][1]*model[1]+m[3][2]*model[2]+m[3][3];
 if(cw>1e-6f){
  const float inv=1.0f/cw,nx=cx*inv,ny=cy*inv;
  if(s->vp_set){o.x=nx*s->vp_xs+s->vp_xc-s->off_x;o.y=ny*s->vp_ys+s->vp_yc-s->off_y;}
  else{o.x=nx*240.0f+240.0f;o.y=ny*-136.0f+136.0f;}
  o.z=s->vp_zs==0.0f?((cz/cw)*0.5f+0.5f)*65535.0f:floorf(cz*inv*s->vp_zs+s->vp_zc);
 }
 return o;
}

/* The live stream vertex (13 floats) of corner k (0..3) of the quad that
 * sho_quad_stream139 builds from endpoints a and b (non-point sprite). */
static inline void sho_sprite79_corner(const sho_sprite79_point *a,const sho_sprite79_point *b,unsigned k,float q[13]){
 memset(q,0,13*sizeof(float));
 q[0]=(k==1||k==2)?b->x:a->x;q[1]=k>=2?b->y:a->y;q[2]=a->z/65535.f;
 for(unsigned i=0;i<4;i++)q[3+i]=((b->rgba>>(8*i))&255)/255.f;
 /* sho_quad_stream139 compares the 1/16 fixed-point positions. */
 const int ax=(int)floorf(a->x*16.0f+0.5f),ay=(int)floorf(a->y*16.0f+0.5f);
 const int bx=(int)floorf(b->x*16.0f+0.5f),by=(int)floorf(b->y*16.0f+0.5f);
 const int swap=(bx<ax)!=(by<ay);
 float u=a->u,v=a->v;
 if(k==2){u=b->u;v=b->v;}
 else if(k==1){if(swap)v=b->v;else u=b->u;}
 else if(k==3){if(swap)u=b->u;else v=b->v;}
 q[7]=u;q[8]=v;q[9]=b->fog/255.f;q[10]=1.f;q[11]=1.f;
}
#endif
