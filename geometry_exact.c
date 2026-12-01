#include "geometry_exact.h"
#include <psprecomp/vfpu.h>
#include <psprecomp/recomp_rt.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

void sho_geometry_reference(void) {
    psp_vdot(12,16,0,3); psp_vdot(44,16,1,3);
    psp_vdot(76,16,2,3); psp_vdot(108,16,3,3);
    psp_vdot(13,16,4,3); psp_vdot(45,16,5,3);
    psp_vdot(77,16,6,3); psp_vdot(109,16,7,3);
    psp_vdot(14,16,8,3); psp_vdot(46,16,9,3);
    psp_vsub(12,12,35,4); psp_vsub(13,13,39,4); psp_vsub(14,14,43,3);
    psp_vfpu_set_prefix(1,0xF000); psp_vcmp_val(12,12,12,2,4);
    psp_vfpu_set_prefix(1,0xF000); psp_vcmp_val(13,13,13,2,4);
    psp_vfpu_set_prefix(1,0xF000); psp_vcmp_val(14,14,14,2,3);
    psp_vmul(12,12,17,4); psp_vmul(13,13,18,4); psp_vmul(14,14,19,4);
    psp_vfad(78,12,4); psp_vfad(110,13,4); psp_vfad(14,14,4);
    psp_vf2i(14,14,3,0,1);
}

static inline float input(float f) {
    uint32_t b=psp_f32_to_bits(f);
    return (b&0x7F800000u)?f:psp_bits_to_f32(b&0x80000000u);
}
static inline float output(float f,uint32_t sign) {
    uint32_t b=psp_f32_to_bits(f),e=b&0x7F800000u;
    if(e==0x7F800000u && (b&0x7FFFFFu))return psp_bits_to_f32(0x7F800001u|sign);
    return e?f:psp_bits_to_f32(b&0x80000000u);
}
static inline float product(float a,float b) {
    return output(input(a)*input(b),(psp_f32_to_bits(a)^psp_f32_to_bits(b))&0x80000000u);
}

/* Rows after the ten plane dots: threshold compare, weights, the three sums
 * and the integer mask. Shared by the exact and fast kernels. */
static const float ones[4]={1,1,1,1};
/* A sum of four small integers is exact in any arithmetic, so the VFPU dot
 * unit returns it unchanged: every term fits its 26-bit window and the total
 * needs no rounding. Zero is +0 there (the sign comes from the integer sum). */
static float sum4(const float *x,int fast){
    if(fast){
        int ok=1;double t=0;
        for(int i=0;i<4;i++){
            const float f=x[i];
            if(!(f>-1048576.0f&&f<1048576.0f)||f!=(float)(int32_t)f){ok=0;break;}
            t+=(double)f;
        }
        if(ok)return t==0?0.0f:(float)t;
    }
    return psp_vfpu_dot(x,ones);
}
static void geometry_rows(int fast){
    float *v=psp_cpu.v;
    /* The third row deliberately includes its old Z lane, and multiplication
     * also includes its old W lane. They are not unused padding. */
    static const int row[3]={12,44,76},threshold[3]={3,7,11},weight[3]={48,80,112};
    for(int r=0;r<3;r++){
        int base=row[r],n=r==2?3:4;
        for(int i=0;i<n;i++){
            float d=output(input(v[base+i])-input(v[threshold[r]+32*i]),0);
            v[base+i]=(input(d)<0.0f)?1.0f:0.0f;
        }
        for(int i=0;i<4;i++)v[base+i]=product(v[base+i],v[weight[r]+i]);
    }
    v[78]=sum4(v+12,fast);
    v[79]=sum4(v+44,fast);
    v[76]=sum4(v+76,fast);
    if(fast){
        /* 00.52: psp_vf2i(14,14,3,0,1) inline -- mode 3 (floor), scale 2^0,
         * same lanes, same flush of exponent-0 inputs, NaN -> 7FFFFFFF and
         * saturation. Prefixes are identity (checked on entry, none set
         * since), so its eat_prefixes() would change nothing. */
        static int lanes[4],count=-1;
        if(count<0)count=psp_vfpu_regs(14,1,lanes);
        uint32_t d[4];
        for(int i=0;i<count;i++){
            const float f=input(v[lanes[i]]);
            if(f!=f){d[i]=0x7FFFFFFFu;continue;}
            const double x=(double)f;
            if(x>2147483647.0)d[i]=0x7FFFFFFFu;
            else if(x<=-2147483648.0)d[i]=0x80000000u;
            else d[i]=(uint32_t)(int32_t)floor(x);
        }
        for(int i=0;i<count;i++)v[lanes[i]]=psp_bits_to_f32(d[i]);
        return;
    }
    /* Reuse the exact saturation/NaN/floor conversion instead of duplicating
     * it. Prefix state was identity on entry and stays identity here. */
    psp_vf2i(14,14,3,0,1);
}

void sho_geometry_exact(void) {
    /* A prefix only affects the first instruction, but changes its result.
     * Keep the original sequence for every non-identity entry state. */
    if(psp_vfpu_prefix_pending()){sho_geometry_reference();return;}
    float *v=psp_cpu.v;
    const float position[4]={v[16],v[17],v[18],0};
    static const int plane[10]={0,32,64,96,4,36,68,100,8,40};
    static const int dest[10]={12,13,14,15,44,45,46,47,76,77};
    static const int encoded[10]={12,44,76,108,13,45,77,109,14,46};
    for(int i=0;i<10;i++){
        const int p=plane[i];float normal[4]={v[p],v[p+1],v[p+2],0};
        float r=psp_vfpu_dot(position,normal);
        v[dest[i]]=r;
        psp_vfpu_note_dot((uint32_t)encoded[i],16,(uint32_t)i,position,normal,r);
    }
    geometry_rows(0);
}


/* Fast kernel (Vita 00.26). Only the sign of (dot - threshold) of each plane
 * is observable: every dot lane is overwritten by the row code. The dots are
 * computed in double, where each float product is exact, and the sign is
 * accepted only when |S - t| exceeds a margin far above the VFPU dot unit's
 * deviation from the exact sum (26-bit products, truncating alignment, one
 * rounding: well under 2^-20 of the sum of |terms|) and above the flush
 * range. Anything else -- NaN/inf operands, huge values, a vertex on or near a
 * plane -- runs the exact kernel. The stored float has the same comparison
 * outcome, so the full CPU state is bit-identical. */
/* 00.53 counters: fast kernel outcomes per report interval. */
static unsigned long long geo_fast_ok, geo_prefix, geo_nonfinite, geo_huge, geo_margin;
void sho_geometry_counts(unsigned long long out[5]) {
    out[0]=geo_fast_ok; out[1]=geo_prefix; out[2]=geo_nonfinite; out[3]=geo_huge; out[4]=geo_margin;
    geo_fast_ok=geo_prefix=geo_nonfinite=geo_huge=geo_margin=0;
}
static int fast_planes(uint32_t *mask){
    float *v=psp_cpu.v;
    static const int plane[10]={0,32,64,96,4,36,68,100,8,40};
    static const int dest[10]={12,13,14,15,44,45,46,47,76,77};
    static const int limit[10]={3,35,67,99,7,39,71,103,11,43};
    #define SHO_FINITE(f) ((psp_f32_to_bits(f)&0x7F800000u)!=0x7F800000u)
    if(!SHO_FINITE(v[16])||!SHO_FINITE(v[17])||!SHO_FINITE(v[18])){geo_nonfinite++;return 0;}
    /* 00.52: single precision. Three float products and two float additions
     * deviate from the exact sum by at most about 5 * 2^-24 of the sum of
     * |terms|; with the VFPU dot unit's own deviation (well under 2^-20) that
     * stays about three times below the 2^-18 acceptance margin. Overflow
     * makes mag infinite and is rejected before the margin test. */
    const float x=input(v[16]),y=input(v[17]),z=input(v[18]);
    float out[10];uint32_t bits=0;
    for(int i=0;i<10;i++){
        const int p=plane[i];
        const float nx=v[p],ny=v[p+1],nz=v[p+2],th=v[limit[i]];
        if(!SHO_FINITE(nx)||!SHO_FINITE(ny)||!SHO_FINITE(nz)||!SHO_FINITE(th)){geo_nonfinite++;return 0;}
        const float a=x*input(nx),b=y*input(ny),c=z*input(nz);
        const float sum=a+b+c,mag=fabsf(a)+fabsf(b)+fabsf(c),t=input(th);
        if(!(mag<=0x1p100f)||!(fabsf(t)<=0x1p100f)){geo_huge++;return 0;}
        if(fabsf(sum-t)<=(mag+fabsf(t))*0x1p-18f+0x1p-124f){geo_margin++;return 0;}
        out[i]=sum;
        bits|=(uint32_t)(sum<t)<<i;
    }
    #undef SHO_FINITE
    for(int i=0;i<10;i++)v[dest[i]]=out[i];
    *mask=bits;
    return 1;
}
/* Origins' ordinary classification weights encode one bit per plane.
 * The first two row sums overwrite v78/v79 BEFORE the third sum, so the
 * latter is simply the ten-bit mask. Keep every observable scratch lane;
 * old third-row Z/W products are overwritten and have no register result.
 * Other weights retain the previous generic arithmetic, including NaNs,
 * signed zero, non-integers and saturation. */
static unsigned long long geo_rows62,geo_generic62;
void sho_geometry_rows62_counts(unsigned long long out[2]){
    out[0]=geo_rows62;out[1]=geo_generic62;geo_rows62=geo_generic62=0;
}
static int geometry_bitrows62(uint32_t mask){
    float *v=psp_cpu.v;
    static const float weights[10]={1,2,4,8,16,32,64,128,256,512};
    if(memcmp(v+48,weights,16)||memcmp(v+80,weights+4,16)||
       memcmp(v+112,weights+8,8))return 0;
    for(int i=0;i<4;i++){
        v[12+i]=(mask&(1u<<i))?weights[i]:0.0f;
        v[44+i]=(mask&(16u<<i))?weights[4+i]:0.0f;
    }
    v[77]=(mask&512)?512.0f:0.0f;
    v[78]=(float)(mask&15);v[79]=(float)(mask&240);
    v[76]=psp_bits_to_f32(mask);
    return 1;
}
void sho_geometry_fast(void) {
    if(psp_vfpu_prefix_pending()){geo_prefix++;sho_geometry_reference();return;}
    uint32_t mask;
    if(!fast_planes(&mask)){sho_geometry_exact();return;}
    geo_fast_ok++;
    if(geometry_bitrows62(mask)){geo_rows62++;return;}
    geo_generic62++;
    geometry_rows(1);
}

static int mode=-1;
static unsigned long long calls,checks,fast_disabled;
#ifdef __vita__
/* 00.26 profiler tag: time in this kernel is reported as pseudo-function
 * 0000C1A5 instead of its caller 08971324. */
extern volatile uint32_t sho_prof_fn;
static void classify_body(void);
void sho_geometry_classify(void) {
    const uint32_t caller=sho_prof_fn;sho_prof_fn=0x0000C1A5u;
    classify_body();
    sho_prof_fn=caller;
}
static void classify_body(void) {
#else
void sho_geometry_classify(void) {
#endif
    if(mode<0){
        const char *s=getenv("SHO_GEOMETRY_MODE");
#ifdef __vita__
        const int fallback=3;
#else
        const int fallback=1;
#endif
        mode=s && !strcmp(s,"reference")?0:s && !strcmp(s,"verify")?2:s && !strcmp(s,"exact")?1:s && !strcmp(s,"fast")?3:fallback;
        fprintf(stderr,"GEOMETRY mode=%s (bit-exact fixed-register kernel)\n",mode==0?"reference":mode==2?"verify":mode==3?"fast+sampled-verify":"exact");
    }
    if(!mode){sho_geometry_reference();return;}
    if(mode==2 && ((calls++ & 1023u)==0)){
        psp_cpu_state before=psp_cpu;
        sho_geometry_reference();psp_cpu_state expected=psp_cpu;
        psp_cpu=before;sho_geometry_exact();
        if(memcmp(&expected,&psp_cpu,sizeof expected)){
            fprintf(stderr,"GEOMETRY MISMATCH pc=%08X check=%llu\n",before.pc,checks);
            /* Validation failure must be visible and must not silently feed
             * wrong clipping masks or indices into the game. */
            abort();
        }
        if((++checks & 8191u)==0)fprintf(stderr,"GEOMETRY verified=%llu mismatches=0\n",checks);
    }else if(mode==3){
        if((calls++ & 4095u)==0){
            /* Sampled on-device check against the original VFPU sequence. A
             * mismatch is reported and the exact kernel is used from then on;
             * the reference result is what the game receives for this call. */
            psp_cpu_state before=psp_cpu;
            sho_geometry_reference();psp_cpu_state expected=psp_cpu;
            psp_cpu=before;sho_geometry_fast();
            if(memcmp(&expected,&psp_cpu,sizeof expected)){
                psp_cpu=expected;mode=1;fast_disabled++;
                fprintf(stderr,"GEOMETRY FAST MISMATCH check=%llu -> exact kernel from now on\n",checks);
                return;
            }
            if((++checks & 1023u)==0)fprintf(stderr,"GEOMETRY fast verified=%llu mismatches=0\n",checks);
        }else sho_geometry_fast();
    }else sho_geometry_exact();
}
