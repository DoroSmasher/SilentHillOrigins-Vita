/* Native particle simulation. No guest registers, stack, FPU helpers, replay,
 * temporary result arrays or guest calls. The immutable game's noise table
 * is supplied by the caller; this code consumes no RNG values. */
#ifndef SHO_A2_PARTICLES_H
#define SHO_A2_PARTICLES_H
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#ifdef SHO_A2_VECTOR_TEST
#include "tests/particle_vector_test.h"
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include "neon_cmp.h"   /* vmrs1: compares as NEON instructions, not vcmpe+vmrs per lane */

typedef struct {float x,y,z;uint32_t payload;} a2_particle;
typedef struct {float x,y,z;} a2_position;
/* Object slice +84..+b3, not a mirrored execution frame. */
typedef struct {
 float noise_x,noise_z,noise_angle,wind_angle,fall_speed,noise_drift;
 float turbulence,wind_speed,noise_turn,wind_turn,reference_y;
 uint32_t follow;
} a2_field;
_Static_assert(sizeof(a2_particle)==16,"particle stride");
_Static_assert(offsetof(a2_field,follow)==0x2c,"field follow offset");

static unsigned a2_noise_index(float x){
 /* PSP selects the cell with truncation, but interpolates with floor.
  * Keep this distinction for negative coordinates. Large finite values
  * are reduced in host math without an undefined float-to-int conversion. */
 if(fabsf(x)<2147483648.0f)return (uint32_t)(int32_t)x&63u;
 if(!isfinite(x))return 0;
 return (uint32_t)(int32_t)fmodf(truncf(x),64.0f)&63u;
}
static float a2_noise(const float *table,float x,float z){
 const unsigned ix=a2_noise_index(x),iz=a2_noise_index(z);
 const unsigned nx=(ix+1)&63u,nz=(iz+1)&63u;
 const float fx=x-floorf(x),fz=z-floorf(z);
 const float a=table[ix*64+iz],b=table[nx*64+iz];
 const float c=table[ix*64+nz],d=table[nx*64+nz];
 const float lo=(b-a)*fx+a,hi=(d-c)*fx+c;
 return (hi-lo)*fz+lo;
}
typedef struct {
 float noise_x,noise_z,dt,turbulence,dx,dz,dy,height;
 float xmin,xmax,zmin,zmax,diameter;
} a2_field_step;
static void a2_particle_one(a2_particle *p,const a2_field_step *s,const float *table){
 const float n=a2_noise(table,p->x+s->noise_x,p->z+s->noise_z);
 /* The field's noise amplitude is a per-frame value, before multiplying by
  * each sample. Keeping that order also avoids cancellation drift near y=0. */
 const float noisy_y=p->y+n*(s->dt*s->turbulence);
 p->x+=s->dx;p->z+=s->dz;p->y=s->dy+noisy_y;
 if(p->x<s->xmin)p->x+=s->diameter;
 if(p->z<s->zmin)p->z+=s->diameter;
 if(s->xmax<p->x)p->x-=s->diameter;
 if(s->zmax<p->z)p->z-=s->diameter;
 if(p->y<0.0f)p->y+=s->height;
 if(s->height<p->y)p->y-=s->height;
}
#if defined(__ARM_NEON) || defined(SHO_A2_VECTOR_TEST)
static float32x4_t a2_floor4(float32x4_t x){
 const float32x4_t t=vcvtq_f32_s32(vcvtq_s32_f32(x));
 return vsubq_f32(t,vbslq_f32(sho_vcgtq_f32(t,x),vdupq_n_f32(1.0f),vdupq_n_f32(0.0f)));
}
static unsigned a2_particles4(a2_particle *particles,unsigned count,const a2_field_step *s,const float *table){
 unsigned k=0;
 for(;k+4<=count;k+=4){
  float32x4x4_t p=vld4q_f32((const float*)(particles+k));
  const float32x4_t x=vaddq_f32(p.val[0],vdupq_n_f32(s->noise_x));
  const float32x4_t z=vaddq_f32(p.val[2],vdupq_n_f32(s->noise_z));
  /* NEON has no gather. Four scalar table addresses feed vector lerps.
   * Exceptional coordinates use the same native scalar computation. */
  float xs[4],zs[4],a[4],b[4],c[4],d[4];vst1q_f32(xs,x);vst1q_f32(zs,z);
  /* |c| < 2^31 in every lane (false for NaN), as one vector test */
  const float32x4_t range=vdupq_n_f32(2147483648.0f);
  const uint32x4_t outside=vmvnq_u32(vandq_u32(sho_vcltq_f32(vabsq_f32(x),range),sho_vcltq_f32(vabsq_f32(z),range)));
  const uint32x2_t outside2=vorr_u32(vget_low_u32(outside),vget_high_u32(outside));
  if(vget_lane_u32(outside2,0)|vget_lane_u32(outside2,1)){for(unsigned j=0;j<4;j++)a2_particle_one(particles+k+j,s,table);continue;}
  for(unsigned j=0;j<4;j++){
   const unsigned ix=(uint32_t)(int32_t)xs[j]&63u,iz=(uint32_t)(int32_t)zs[j]&63u;
   const unsigned nx=(ix+1)&63u,nz=(iz+1)&63u;
   a[j]=table[ix*64+iz];b[j]=table[nx*64+iz];c[j]=table[ix*64+nz];d[j]=table[nx*64+nz];
  }
  const float32x4_t fx=vsubq_f32(x,a2_floor4(x)),fz=vsubq_f32(z,a2_floor4(z));
  const float32x4_t av=vld1q_f32(a),cv=vld1q_f32(c);
  const float32x4_t lo=vaddq_f32(vmulq_f32(vsubq_f32(vld1q_f32(b),av),fx),av);
  const float32x4_t hi=vaddq_f32(vmulq_f32(vsubq_f32(vld1q_f32(d),cv),fx),cv);
  const float32x4_t noise=vaddq_f32(vmulq_f32(vsubq_f32(hi,lo),fz),lo);
  p.val[1]=vaddq_f32(vdupq_n_f32(s->dy),vaddq_f32(p.val[1],vmulq_f32(noise,vdupq_n_f32(s->dt*s->turbulence))));
  p.val[0]=vaddq_f32(p.val[0],vdupq_n_f32(s->dx));p.val[2]=vaddq_f32(p.val[2],vdupq_n_f32(s->dz));
  p.val[0]=vaddq_f32(p.val[0],vbslq_f32(sho_vcltq_f32(p.val[0],vdupq_n_f32(s->xmin)),vdupq_n_f32(s->diameter),vdupq_n_f32(0)));
  p.val[2]=vaddq_f32(p.val[2],vbslq_f32(sho_vcltq_f32(p.val[2],vdupq_n_f32(s->zmin)),vdupq_n_f32(s->diameter),vdupq_n_f32(0)));
  p.val[0]=vsubq_f32(p.val[0],vbslq_f32(sho_vcgtq_f32(p.val[0],vdupq_n_f32(s->xmax)),vdupq_n_f32(s->diameter),vdupq_n_f32(0)));
  p.val[2]=vsubq_f32(p.val[2],vbslq_f32(sho_vcgtq_f32(p.val[2],vdupq_n_f32(s->zmax)),vdupq_n_f32(s->diameter),vdupq_n_f32(0)));
  p.val[1]=vaddq_f32(p.val[1],vbslq_f32(sho_vcltq_f32(p.val[1],vdupq_n_f32(0)),vdupq_n_f32(s->height),vdupq_n_f32(0)));
  p.val[1]=vsubq_f32(p.val[1],vbslq_f32(sho_vcgtq_f32(p.val[1],vdupq_n_f32(s->height)),vdupq_n_f32(s->height),vdupq_n_f32(0)));
  vst4q_f32((float*)(particles+k),p);
 }
 return k;
}
#endif
static a2_field_step a2_prepare_field_step(a2_field *f,a2_position centre,float dt,float radius,float height,float *attached_y){
 /* 088F9568 is sin, 088F932C is cos (confirmed from their kernels). */
 f->noise_x+=sinf(f->noise_angle)*dt*f->noise_drift;
 f->noise_z+=cosf(f->noise_angle)*dt*f->noise_drift;
 f->noise_angle+=dt*f->noise_turn;f->wind_angle-=dt*f->wind_turn;
 const float follow=f->follow?centre.y-f->reference_y:0.0f;
 if(f->follow&&attached_y)*attached_y=centre.y;
 const a2_field_step s={f->noise_x,f->noise_z,dt,f->turbulence,
  sinf(f->wind_angle)*dt*f->wind_speed,cosf(f->wind_angle)*dt*f->wind_speed,
  follow+f->fall_speed*dt,height,centre.x-radius,centre.x+radius,centre.z-radius,centre.z+radius,radius*2.0f};
 return s;
}
static void a2_update_field_positions(a2_particle *particles,unsigned count,const a2_field_step *step,const float *table){
 unsigned k=0;
#if defined(__ARM_NEON) || defined(SHO_A2_VECTOR_TEST)
 k=a2_particles4(particles,count,step,table);
#endif
 for(;k<count;k++)a2_particle_one(particles+k,step,table);
}
static void a2_update_field(a2_field *f,a2_particle *particles,unsigned count,
 const float *table,a2_position centre,float dt,float radius,float height,float *attached_y){
 if(!particles)return;
 const a2_field_step step=a2_prepare_field_step(f,centre,dt,radius,height,attached_y);
 a2_update_field_positions(particles,count,&step,table);
}
#endif
