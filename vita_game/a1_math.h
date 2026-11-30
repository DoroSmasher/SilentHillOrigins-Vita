#ifndef SHO_A1_MATH_H
#define SHO_A1_MATH_H
/* Host math for animation/frame matrices. No PSP register or flag emulation. */
#include <stdint.h>
#include <math.h>
#include <string.h>

typedef union { float f[16]; uint32_t word[16]; } a1_matrix;

static inline void a1_identity(a1_matrix *m) {
 memset(m,0,sizeof *m);m->f[0]=m->f[5]=m->f[10]=m->f[15]=1.0f;
}
static inline void a1_rw_identity(a1_matrix *m) {
 /* RenderWare flags are not a homogeneous float. Keep padding owned by caller. */
 for(unsigned r=0;r<4;r++)for(unsigned c=0;c<3;c++)m->f[r*4+c]=r==c?1.0f:0.0f;
 m->word[3]|=0x20003u;
}
static inline void a1_product(a1_matrix *out,const a1_matrix *left,const a1_matrix *right) {
 a1_matrix d;
 for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)
  d.f[r*4+c]=((left->f[r*4]*right->f[c]+left->f[r*4+1]*right->f[4+c])+
                left->f[r*4+2]*right->f[8+c])+left->f[r*4+3]*right->f[12+c];
 *out=d;
}
static inline void a1_affine(a1_matrix *out,const a1_matrix *left,const a1_matrix *right) {
 a1_matrix d;
 for(unsigned r=0;r<4;r++)for(unsigned c=0;c<3;c++) {
  float v=(left->f[r*4]*right->f[c]+left->f[r*4+1]*right->f[4+c])+left->f[r*4+2]*right->f[8+c];
  d.f[r*4+c]=r==3?v+right->f[12+c]:v;
 }
 d.word[3]=left->word[3]&right->word[3];d.f[7]=d.f[11]=0.0f;d.f[15]=1.0f;
 *out=d; /* Snapshot operands before committing: either input may alias out. */
}
static inline void a1_quat_matrix(a1_matrix *m,const float *key) {
 const float x=key[2],y=key[3],z=key[4],w=key[5];
 const float xx=x*x,yy=y*y,zz=z*z,xy=x*y,xz=x*z,yz=y*z;
 m->f[0]=1.0f-2.0f*(yy+zz);m->f[1]=2.0f*(xy+w*z);m->f[2]=2.0f*(xz-w*y);
 m->f[4]=2.0f*(xy-w*z);m->f[5]=1.0f-2.0f*(xx+zz);m->f[6]=2.0f*(yz+w*x);
 m->f[8]=2.0f*(xz+w*y);m->f[9]=2.0f*(yz-w*x);m->f[10]=1.0f-2.0f*(xx+yy);
 m->f[12]=key[6];m->f[13]=key[7];m->f[14]=key[8];m->word[3]=3;
}
static inline void a1_slerp(float out[4],const float qa[4],const float qb[4],float t) {
 float a[4],b[4],d[4];memcpy(a,qa,sizeof a);memcpy(b,qb,sizeof b);
 float dot=((a[0]*b[0]+a[1]*b[1])+a[2]*b[2])+a[3]*b[3];
 dot=fminf(1.0f,fmaxf(-1.0f,dot));
 float wa=1.0f-t,wb=t;
 if(dot<0.998046875f) {
  const float angle=acosf(fabsf(dot)),den=sinf(angle);
  if(den<0.00005f){memcpy(out,a,sizeof a);return;}
  wa=sinf((1.0f-t)*angle)/den;wb=sinf(t*angle)/den;
  if(dot<0.0f)wb=-wb;
 }
 for(unsigned k=0;k<4;k++)d[k]=wa*a[k]+wb*b[k];
 memcpy(out,d,sizeof d);
}
static inline void a1_scaled_key_matrix(a1_matrix *out,const float *key) {
 a1_matrix rotation,d;a1_identity(&rotation);a1_quat_matrix(&rotation,key);
 a1_identity(&d);
 for(unsigned row=0;row<3;row++)for(unsigned col=0;col<3;col++)d.f[row*4+col]=key[9+row]*rotation.f[row*4+col];
 d.word[3]=0;*out=d;
 /* Position is read after the matrix commit, as in 088E5E60. */
 out->f[12]=key[6];out->f[13]=key[7];out->f[14]=key[8];
}
#endif
