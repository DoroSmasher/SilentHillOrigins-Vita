/* 00.91-c2 (Claude): counters, sampled dot check and the same-build A/B
 * controller for vfpu_c.h. */
#include "vfpu_c.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Value memo: inputs contain their exact bits, independent of guest addresses,
 * matrix register layout and frame. Guest token serializes this table. */
uint32_t sho_matrix104_on;
typedef struct { uint32_t size,key[32];float out[4][4]; } matrix104_entry;
static matrix104_entry matrix104_table[512];
static uint64_t matrix104_hits,matrix104_misses,matrix104_stores;
static unsigned matrix104_hash(int size,const float a[4][4],const float b[4][4]){
 uint32_t key[32],h=(uint32_t)size;memcpy(key,a,64);memcpy(key+16,b,64);
 for(unsigned i=0;i<32;i++)h=(h^key[i])*16777619u;
 return (h^(h>>16))&511u;
}
int sho_matrix104_get(int size,const float a[4][4],const float b[4][4],float out[4][4]){
 matrix104_entry *e=&matrix104_table[matrix104_hash(size,a,b)];
 if(e->size==(unsigned)size&&!memcmp(e->key,a,64)&&!memcmp(e->key+16,b,64)){
  memcpy(out,e->out,64);matrix104_hits++;return 1;
 }
 matrix104_misses++;return 0;
}
/* Claude 129: the same lookup without counters, for pool lanes (read only;
 * nothing puts while a pool call runs). */
int sho_matrix104_peek(int size,const float a[4][4],const float b[4][4],float out[4][4]){
 const matrix104_entry *e=&matrix104_table[matrix104_hash(size,a,b)];
 if(e->size==(unsigned)size&&!memcmp(e->key,a,64)&&!memcmp(e->key+16,b,64)){memcpy(out,e->out,64);return 1;}
 return 0;
}
void sho_matrix104_put(int size,const float a[4][4],const float b[4][4],const float out[4][4]){
 matrix104_entry *e=&matrix104_table[matrix104_hash(size,a,b)];
 memcpy(e->key,a,64);memcpy(e->key+16,b,64);memcpy(e->out,out,64);e->size=(unsigned)size;matrix104_stores++;
}

uint32_t sho_vfpu_c_on = 1, sho_vfpu_c_dot_ok = 1;
uint32_t sho_vfpu_c_fast, sho_vfpu_c_slow, sho_vfpu_c_dot_fast;
static uint32_t checks, exact_bits, mismatches;
static double max_rel;
#ifdef SHO_VFPUC_TEST
static int inject_mismatch100;
#endif

float sho_vfpu_c_dot_check(const float s[4], const float t[4], float fast) {
#ifdef SHO_VFPUC_TEST
    if(inject_mismatch100) fast = INFINITY;
#endif
    const float ref = psp_vfpu_dot(s, t);
    checks++;
    if (psp_f32_to_bits(ref) == psp_f32_to_bits(fast)) { exact_bits++; return fast; }
    /* The PSP accumulates with a couple of extra bits, so its error scales
       with the products, not with a (possibly cancelled) sum: measure the
       difference against sum|s*t|, bound 2^-20 of it. */
    double mag = 0; for (int i = 0; i < 4; i++) mag += fabs((double)s[i] * (double)t[i]);
    const double d = fabs((double)fast - (double)ref);
    const double rel = mag > 0 ? d / mag : d;
    if (rel > max_rel) max_rel = rel;
    if (!(rel <= 0x1p-20)) {                     /* also catches NaN */
        mismatches++; sho_vfpu_c_dot_ok = 0;
        fprintf(stderr, "VFPUC DOT MISMATCH fast=%08X exact=%08X rel=%g -> exact dot for the session\n",
                (unsigned)psp_f32_to_bits(fast), (unsigned)psp_f32_to_bits(ref), rel);
        return ref;
    }
    return fast;
}

/* Called once per PERF report; fast mode stays enabled in both geometry modes. */
void sho_vfpu_c_report(unsigned long long frame) {
    static uint32_t last_fast, last_slow;
    fprintf(stderr, "PERF VFPUC frame=%llu mode=%u fast=%u slow=%u dot_checks=%u dot_exact_bits=%u dot_max_rel=%.3g dot_mismatches=%u dot_enabled=%u\n",
            frame, sho_vfpu_c_on, sho_vfpu_c_fast - last_fast, sho_vfpu_c_slow - last_slow,
            checks, exact_bits, max_rel, mismatches, sho_vfpu_c_dot_ok);
    last_fast = sho_vfpu_c_fast; last_slow = sho_vfpu_c_slow;
    checks = exact_bits = 0; max_rel = 0;
    fprintf(stderr,"PERF MATRIX104 frame=%llu enabled=%u hits=%llu misses=%llu stores=%llu cache_bytes=%u value_bits_key=1 preserved_c4_math=1\n",frame,sho_matrix104_on,
      (unsigned long long)matrix104_hits,(unsigned long long)matrix104_misses,(unsigned long long)matrix104_stores,(unsigned)sizeof matrix104_table);
    matrix104_hits=matrix104_misses=matrix104_stores=0;
    /* 01.00: fast mode pinned; the geometry A/B remains independent. */
}
