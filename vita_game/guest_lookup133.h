#ifndef SHO_GUEST_LOOKUP133_H
#define SHO_GUEST_LOOKUP133_H
/* Borrow a read-only table only until the next guest scheduling probe. */
static uint64_t lookup133_calls[2],lookup133_records[2],lookup133_declined;
static const unsigned char *lookup133_table(uint32_t base,uint32_t n){
 uint32_t a=base&PSP_ADDR_MASK;
 if(!n||n>65536u||a<PSP_RAM_BASE||a-PSP_RAM_BASE>=PSP_RAM_SIZE||
    20u*n>PSP_RAM_SIZE-(a-PSP_RAM_BASE))return NULL;
 return psp_mem_read_ptr(base,20u*n);
}
/* 0: execute original loop head, 1: found, 2: exhausted. */
static int sho_lookup133_forward(void){
 if((int32_t)r_a0<0||(int32_t)r_a1<=0||r_a0>=r_a1)return 0;
 uint32_t n=r_a1-r_a0;const unsigned char *p=lookup133_table(r_a2,n);
 if(!p){lookup133_declined++;return 0;}lookup133_calls[0]++;
 for(;;){
  memcpy(&r_a3,p,4);lookup133_records[0]++;
  if(r_a3==r_s0)return 1;
  r_a0++;r_a3=psp_slt(r_a0,r_a1);r_a2+=20;
  if(!r_a3)return 2;
  if(__builtin_expect(--sho_probe_budget==0u,0)){
   sho_probe_slow(0x088DE764u);return 0;
  }
  p+=20;
 }
}
static int sho_lookup133_reverse(void){
 if(r_s4>768u||r_a0>=768u)return 0;
 const unsigned char *p=lookup133_table(r_s1,768u);
 if(!p){lookup133_declined++;return 0;}lookup133_calls[1]++;
 for(;;){
  r_s4--;if((int32_t)r_s4<0)r_s4=767u;
  r_a1=r_s4*20u;r_a2=r_a1+r_s1;
  memcpy(&r_a2,p+r_a1,4);lookup133_records[1]++;
  if(r_a2==r_s0)return 1;
  r_a0++;r_a1=psp_slt(r_a0,768u);
  if(!r_a1)return 2;
  if(__builtin_expect(--sho_probe_budget==0u,0)){
   sho_probe_slow(0x088DE7A8u);return 0;
  }
 }
}
void sho_guest133_report(unsigned long long frame){
 fprintf(stderr,"PERF GUEST133 frame=%llu forward_chunks=%llu reverse_chunks=%llu forward_records=%llu reverse_records=%llu declined=%llu probe_lifetime=1 stale_result_cache=0\n",frame,
 (unsigned long long)lookup133_calls[0],(unsigned long long)lookup133_calls[1],
 (unsigned long long)lookup133_records[0],(unsigned long long)lookup133_records[1],(unsigned long long)lookup133_declined);
 memset(lookup133_calls,0,sizeof lookup133_calls);memset(lookup133_records,0,sizeof lookup133_records);lookup133_declined=0;
}
#endif
