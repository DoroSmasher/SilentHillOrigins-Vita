/* Claude 90: 08863AF0's particle pass on NEON, four particles at a time, on
 * the caller (no pool wake/join). Included in claude_leaf.c after
 * f120_particle, whose order of operations it follows exactly.
 *
 * Exactness. f120_op keeps (float)((double)a op (double)b); for float inputs
 * and +,-,* that is the correctly rounded single result (53 >= 2*24+2, so the
 * double rounding is innocuous), which NEON single precision also gives --
 * except that NEON flushes denormal inputs and results to zero. So a lane is
 * kept only when every input it reads is normal or zero, every result is
 * normal, or zero only where the exact result is zero (add: a == -b, sub:
 * a == b, mul: a or b zero); otherwise the particle is marked slow and the
 * serial body runs it. floor(v) = trunc(v), minus 1 when that is greater
 * than v, for |v| < 2^31; -0 inputs to floor (the probe-replay case) and
 * |v| >= 2^31 are slow. The inexact flag of the two conversions is ORed only
 * from kept lanes. Each 8th call also runs f120_particle on every particle
 * and compares the bits; a mismatch turns the NEON path off for the session
 * and keeps the scalar results. */
#if defined(__ARM_NEON) || defined(SHO_PARTICLE_VECTOR_TEST)
#ifdef SHO_PARTICLE_VECTOR_TEST
#include "particle_vector_test.h"
#else
#include <arm_neon.h>
#endif
#include "neon_cmp.h"   /* vmrs1: vcgt/vcge/vclt/vcle as one NEON instruction each */
uint32_t sho_field90_on = 1;
uint64_t sho_field90_stats[6];   /* calls, particles, slow, checks, mismatches, us */

static inline uint32x4_t particle_input_invalid(float32x4_t v) {   /* denormal, inf or NaN */
    const uint32x4_t u = vreinterpretq_u32_f32(v), e = vandq_u32(u, vdupq_n_u32(0x7F800000u));
    const uint32x4_t inf_nan = vceqq_u32(e, vdupq_n_u32(0x7F800000u));
    const uint32x4_t denormal = vandq_u32(vceqq_u32(e, vdupq_n_u32(0)), vtstq_u32(u, vdupq_n_u32(0x7FFFFFFFu)));
    return vorrq_u32(inf_nan, denormal);
}
/* The result rule: normal, or zero exactly where the exact result is zero. */
static inline uint32x4_t particle_result_invalid(float32x4_t r, uint32x4_t exact_zero) {
    const uint32x4_t u = vreinterpretq_u32_f32(r), e = vandq_u32(u, vdupq_n_u32(0x7F800000u));
    const uint32x4_t normal = vmvnq_u32(vorrq_u32(vceqq_u32(e, vdupq_n_u32(0)), vceqq_u32(e, vdupq_n_u32(0x7F800000u))));
    const uint32x4_t zero = vceqq_u32(vandq_u32(u, vdupq_n_u32(0x7FFFFFFFu)), vdupq_n_u32(0));
    return vmvnq_u32(vorrq_u32(normal, vandq_u32(zero, exact_zero)));
}
/* Claude 299 (D14): rain positions only feed the sprites, so the kernel uses
 * the Vita's NEON arithmetic as it is. Inputs that are denormal, inf or NaN
 * still take the scalar body; results are no longer re-checked per operation
 * (NEON flush-to-zero of a denormal result is accepted). The FCR31 inexact
 * flag is still ORed from the conversions, as before. */
#ifndef SHO_RELAX299
#define SHO_RELAX299 1
#endif
#if SHO_RELAX299
#define F90_ADD(d, a, b) do { d=vaddq_f32((a),(b)); } while(0)
#define F90_SUB(d, a, b) do { d=vsubq_f32((a),(b)); } while(0)
#define F90_MUL(d, a, b) do { d=vmulq_f32((a),(b)); } while(0)
#define F90_RESULT_INVALID(r, z) vdupq_n_u32(0)
#else
#define F90_ADD(d, a, b) do { const float32x4_t left_=(a),right_=(b); d=vaddq_f32(left_,right_); bad=vorrq_u32(bad,particle_result_invalid(d,vceqq_f32(left_,vnegq_f32(right_)))); } while(0)
#define F90_SUB(d, a, b) do { const float32x4_t left_=(a),right_=(b); d=vsubq_f32(left_,right_); bad=vorrq_u32(bad,particle_result_invalid(d,vceqq_f32(left_,right_))); } while(0)
#define F90_MUL(d, a, b) do { const float32x4_t left_=(a),right_=(b); d=vmulq_f32(left_,right_); bad=vorrq_u32(bad,particle_result_invalid(d,vorrq_u32(vceqq_f32(left_,vdupq_n_f32(0)),vceqq_f32(right_,vdupq_n_f32(0))))); } while(0)
#define F90_RESULT_INVALID(r, z) particle_result_invalid((r),(z))
#endif

/* floor as f120_floor for the values a kept lane can see. */
static inline float32x4_t particle_floor_vector(float32x4_t v, uint32x4_t *bad) {
    const uint32x4_t u = vreinterpretq_u32_f32(v);
    *bad = vorrq_u32(*bad, vceqq_u32(u, vdupq_n_u32(0x80000000u)));                 /* -0: probe case */
    *bad = vorrq_u32(*bad, sho_vcgeq_f32(vabsq_f32(v), vdupq_n_f32(2147483648.0f)));     /* conversion range */
    const float32x4_t t = vcvtq_f32_s32(vcvtq_s32_f32(v));
    const uint32x4_t above = sho_vcgtq_f32(t, v);
    return vsubq_f32(t, vbslq_f32(above, vdupq_n_f32(1.0f), vdupq_n_f32(0.0f)));
}

/* Separate whole-array stages prevent noise/table temporaries from keeping
 * all position and wrap constants live. Intermediate flags are private to
 * this caller; no guest state is committed until every stage finishes. */
static float particle_noise[F120_MAX];
enum { PARTICLE_INEXACT = 8 };
static __attribute__((noinline)) void particle_noise_stage(field120_job *j,unsigned lo,unsigned n4){
 const float32x4_t o132=vdupq_n_f32(j->o132),o136=vdupq_n_f32(j->o136);
 for(unsigned k=lo;k<n4;k+=4){
        const float32x4x4_t p = vld4q_f32((const float *)(j->src + 16u * k));
        const float32x4_t x0 = p.val[0], z0 = p.val[2];
        uint32x4_t bad = vorrq_u32(particle_input_invalid(x0), particle_input_invalid(z0));
        float32x4_t nx, nz;
        F90_ADD(nx, x0, o132);
        F90_ADD(nz, z0, o136);
        /* noise(nx, nz): conversions, floors, table, lerps (f120_noise order). */
        bad = vorrq_u32(bad, sho_vcgeq_f32(vabsq_f32(nx), vdupq_n_f32(2147483648.0f)));
        bad = vorrq_u32(bad, sho_vcgeq_f32(vabsq_f32(nz), vdupq_n_f32(2147483648.0f)));
        const int32x4_t ix = vcvtq_s32_f32(nx), iy = vcvtq_s32_f32(nz);
        const uint32x4_t inexact = vorrq_u32(vmvnq_u32(vceqq_f32(vcvtq_f32_s32(ix), nx)), vmvnq_u32(vceqq_f32(vcvtq_f32_s32(iy), nz)));
        const float32x4_t flx = particle_floor_vector(nx, &bad);
        float32x4_t fx; F90_SUB(fx, nx, flx);
        const float32x4_t fly = particle_floor_vector(nz, &bad);
        uint32_t sx[4], sy[4];
        vst1q_u32(sx, vandq_u32(vreinterpretq_u32_s32(ix), vdupq_n_u32(0x3Fu)));
        vst1q_u32(sy, vandq_u32(vreinterpretq_u32_s32(iy), vdupq_n_u32(0x3Fu)));
        float ta[4], tb[4], tc[4], td[4];
        for (int l = 0; l < 4; l++) {
            const uint32_t s0 = sx[l], s1 = sy[l], s2 = (s0 + 1u) & 0x3Fu, s3 = (s1 + 1u) & 0x3Fu;
            ta[l] = f120_ld(j->table + (s0 << 8) + (s1 << 2)); tb[l] = f120_ld(j->table + (s2 << 8) + (s1 << 2));
            tc[l] = f120_ld(j->table + (s0 << 8) + (s3 << 2)); td[l] = f120_ld(j->table + (s2 << 8) + (s3 << 2));
        }
        const float32x4_t a = vld1q_f32(ta), b = vld1q_f32(tb), c = vld1q_f32(tc), d = vld1q_f32(td);
        bad = vorrq_u32(bad, vorrq_u32(vorrq_u32(particle_input_invalid(a), particle_input_invalid(b)), vorrq_u32(particle_input_invalid(c), particle_input_invalid(d))));
        float32x4_t e14, e16, fy, e0, e15, e13, n;
        F90_SUB(e14, b, a); F90_SUB(e16, d, c); F90_SUB(fy, nz, fly);
        F90_MUL(e14, e14, fx); F90_MUL(e16, e16, fx);
        F90_ADD(e0, e14, a); F90_ADD(e15, e16, c); F90_SUB(e15, e15, e0);
        F90_MUL(e13, e15, fy); F90_ADD(n, e13, e0);

  uint32_t invalid[4],inexact_lanes[4];
  vst1q_f32(particle_noise+k,n);vst1q_u32(invalid,bad);vst1q_u32(inexact_lanes,inexact);
  for(unsigned lane=0;lane<4;lane++)j->flag[k+lane]=(invalid[lane]?F120_SLOW:0)|(inexact_lanes[lane]?PARTICLE_INEXACT:0);
 }
}
static __attribute__((noinline)) void particle_position_stage(field120_job *j,unsigned lo,unsigned n4,unsigned axis){
 const float32x4_t lower=vdupq_n_f32(axis==0?j->st6:axis==1?j->f26:j->st8);
 const float32x4_t upper=vdupq_n_f32(axis==0?j->st14:axis==1?j->f22:j->st13);
 const float32x4_t step=vdupq_n_f32(axis==1?j->f22:j->f20);
 const float32x4_t offset=vdupq_n_f32(axis==0?j->st12:axis==1?j->f24:j->f30);
 const float32x4_t gain=vdupq_n_f32(j->f28);
 for(unsigned k=lo;k<n4;k+=4){
  float input[4];for(unsigned lane=0;lane<4;lane++)input[lane]=f120_ld(j->src+16u*(k+lane)+4u*axis);
  float32x4_t value=vld1q_f32(input),result,term;
  uint32x4_t bad=particle_input_invalid(value);
  if(axis==1){
   term=vld1q_f32(particle_noise+k);F90_MUL(result,term,gain);
   F90_ADD(term,value,result);F90_ADD(value,offset,term);
  }else{F90_ADD(result,value,offset);value=result;}
  uint32x4_t mask=sho_vcltq_f32(value,lower);result=vaddq_f32(value,step);
  bad=vorrq_u32(bad,vandq_u32(mask,F90_RESULT_INVALID(result,vceqq_f32(value,vnegq_f32(step)))));
  value=vbslq_f32(mask,result,value);
  mask=vmvnq_u32(sho_vcleq_f32(value,upper));result=vsubq_f32(value,step);
  bad=vorrq_u32(bad,vandq_u32(mask,F90_RESULT_INVALID(result,vceqq_f32(value,step))));
  value=vbslq_f32(mask,result,value);
  float output[4];uint32_t invalid[4];vst1q_f32(output,value);vst1q_u32(invalid,bad);
  for(unsigned lane=0;lane<4;lane++){j->out[k+lane][axis]=output[lane];if(invalid[lane])j->flag[k+lane]|=F120_SLOW;}
 }
}
/* Claude 231: particles [lo, hi) of one call; lo is a multiple of 4, and hi
 * too unless hi == n (the scalar tail). Each particle's arithmetic, flags and
 * outputs are those of the whole-array pass; ranges are disjoint, so lanes of
 * the pool may run them side by side. */
static uint32_t particle_kernel_range(field120_job *j,unsigned lo,unsigned hi){
 if(hi>j->n)hi=j->n;
 unsigned n4=hi&~3u;uint32_t sticky=0;
 if(n4<lo)n4=lo;
 particle_noise_stage(j,lo,n4);
 particle_position_stage(j,lo,n4,0);particle_position_stage(j,lo,n4,1);particle_position_stage(j,lo,n4,2);
 for(unsigned k=lo;k<n4;k++){
  if(j->flag[k]&F120_SLOW)j->flag[k]=F120_SLOW;
  else{if(j->flag[k]&PARTICLE_INEXACT)sticky|=PSP_FE_I<<2;j->flag[k]=0;}
 }
 for(unsigned k=n4;k<hi;k++)if(!f120_particle(j,k,&sticky))j->flag[k]=F120_SLOW;
 return sticky;
}
/* Parameters are checked once by the caller, as before (all lanes would
 * reach the same verdict). */
static int particle_parameters_ok(const field120_job *j){
 const float parameters[]={j->o132,j->o136,j->f20,j->f22,j->f24,j->f26,j->f28,j->f30,j->st12,j->st6,j->st8,j->st14,j->st13};
 for(unsigned i=0;i<13;i++){
  uint32_t bits=psp_f32_to_bits(parameters[i]),exponent=bits&0x7f800000u;
  if(exponent==0x7f800000u||(!exponent&&(bits&0x7fffffffu)))return 0;
 }
 return 1;
}
/* Claude 231: the pass on the three pool lanes (caller + two workers). Lane
 * boundaries are multiples of 4; the last lane also takes the scalar tail.
 * Lanes touch only their own particles' out/flag/noise entries and read the
 * job's host spans; nothing calls a guest memory helper or touches psp_cpu. */
uint32_t sho_field231_on=1;
uint32_t sho_field231_min=256;   /* fewer particles: one lane on the caller */
static void particle_lane231(void *ctx,unsigned lane){
 field120_job *j=ctx;
 const unsigned q=(j->n/4u+SHO_POOL_LANES-1u)/SHO_POOL_LANES*4u;
 unsigned lo=q*lane,hi=lane+1u==SHO_POOL_LANES?j->n:q*(lane+1u);
 if(lo>j->n)lo=j->n;if(hi>j->n)hi=j->n;if(hi<lo)hi=lo;
 j->sticky[lane]=particle_kernel_range(j,lo,hi);
}
static uint32_t particle_kernel(field120_job *j){
 if(!particle_parameters_ok(j)){memset(j->flag,F120_SLOW,j->n);return 0;}
 if(!sho_field231_on||j->n<sho_field231_min)return particle_kernel_range(j,0,j->n);
 j->sticky[0]=j->sticky[1]=j->sticky[2]=0;
 sho_pool_run(SHO_POOL_FIELD,particle_lane231,j);
 return j->sticky[0]|j->sticky[1]|j->sticky[2];
}
#undef F90_ADD
#undef F90_SUB
#undef F90_MUL
#endif
