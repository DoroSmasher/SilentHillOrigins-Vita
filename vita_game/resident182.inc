/* Diagnostic only. CPU1 writes samples; CPU0 reads/resets after its existing
 * lifetime join. Never yield, wait or log inside a resident call. Short
 * runClocks deltas can be zero because kernel accounting is deferred. */
typedef struct {
 SceKernelThreadInfo before;uint64_t at;SceUID tid;unsigned topology;int active;
} sho_resident182_sample;
static struct {
 uint64_t samples,wall_us,raw,zero,fail,preempt,intr,release,migrate,info_us;
 uint64_t switched,switched_us,plain_us,plain_max,switched_max;
} resident182[2];
static unsigned resident182_sequence[2];
static sho_resident182_sample resident182_begin(unsigned prim){
 unsigned f=prim==PSP_PRIM_TRIANGLE_FAN;
 sho_resident182_sample s={.topology=f};
 if(!render161_consumer||resident182_sequence[f]++%31)return s;
 uint64_t at=sceKernelGetProcessTimeWide();s.tid=sceKernelGetThreadId();
 s.before.size=sizeof s.before;
 if(sceKernelGetThreadInfo(s.tid,&s.before)<0)resident182[f].fail++;
 else s.active=1;
 s.at=sceKernelGetProcessTimeWide();resident182[f].info_us+=s.at-at;return s;
}
static void resident182_end(sho_resident182_sample *s){
 if(!s->active)return;
 uint64_t at=sceKernelGetProcessTimeWide(),wall=at-s->at;
 SceKernelThreadInfo end={.size=sizeof end};int rc=sceKernelGetThreadInfo(s->tid,&end);
 unsigned f=s->topology;resident182[f].info_us+=sceKernelGetProcessTimeWide()-at;
 if(rc<0||end.runClocks<s->before.runClocks){resident182[f].fail++;return;}
 uint64_t raw=end.runClocks-s->before.runClocks;
 uint32_t p=end.threadPreemptCount-s->before.threadPreemptCount,
   in=end.intrPreemptCount-s->before.intrPreemptCount,
   r=end.threadReleaseCount-s->before.threadReleaseCount,
   m=(uint32_t)end.changeCpuCount-(uint32_t)s->before.changeCpuCount;
 resident182[f].samples++;resident182[f].wall_us+=wall;resident182[f].raw+=raw;
 resident182[f].zero+=raw==0;resident182[f].preempt+=p;resident182[f].intr+=in;
 resident182[f].release+=r;resident182[f].migrate+=m;
 if(p||in||r||m){resident182[f].switched++;resident182[f].switched_us+=wall;
  if(wall>resident182[f].switched_max)resident182[f].switched_max=wall;
 }else{resident182[f].plain_us+=wall;if(wall>resident182[f].plain_max)resident182[f].plain_max=wall;}
}
static void resident182_report(uint64_t frame){
 for(unsigned f=0;f<2;f++){
  fprintf(stderr,"PERF RESIDENT182 frame=%llu fan=%u samples=%llu sample_wall_us=%llu raw_clocks=%llu zero_clock_samples=%llu preemptions=%llu interrupts=%llu releases=%llu migrations=%llu switched_samples=%llu switched_wall_us=%llu switched_max_us=%llu plain_wall_us=%llu plain_max_us=%llu info_us=%llu failures=%llu sample_period=31 raw_units=1\n",
   (unsigned long long)frame,f,(unsigned long long)resident182[f].samples,(unsigned long long)resident182[f].wall_us,
   (unsigned long long)resident182[f].raw,(unsigned long long)resident182[f].zero,(unsigned long long)resident182[f].preempt,
   (unsigned long long)resident182[f].intr,(unsigned long long)resident182[f].release,(unsigned long long)resident182[f].migrate,
   (unsigned long long)resident182[f].switched,(unsigned long long)resident182[f].switched_us,(unsigned long long)resident182[f].switched_max,
   (unsigned long long)resident182[f].plain_us,(unsigned long long)resident182[f].plain_max,
   (unsigned long long)resident182[f].info_us,(unsigned long long)resident182[f].fail);
 }
 memset(resident182,0,sizeof resident182); /* Keep sampling sequence rotating. */
}
static void worker182_report(uint64_t frame){
 static SceKernelThreadInfo previous;static uint64_t last;static SceUID old_tid=-1;
 SceKernelThreadInfo now={.size=sizeof now};uint64_t at=sceKernelGetProcessTimeWide();
 int rc=render155_thread<0?-1:sceKernelGetThreadInfo(render155_thread,&now);
 uint64_t end=sceKernelGetProcessTimeWide();
 int base=rc<0||old_tid!=render155_thread||!last||now.runClocks<previous.runClocks;
 fprintf(stderr,"PERF WORKER182 frame=%llu tid=%08X baseline=%d error=%d interval_us=%llu raw_clocks=%llu preemptions=%u interrupts=%u releases=%u migrations=%u priority=%d affinity=%X core=%d status=%u wait_type=%u info_us=%llu no_added_join=1 raw_units=1\n",
  (unsigned long long)frame,(unsigned)render155_thread,base,rc,
  (unsigned long long)(base?0:at-last),(unsigned long long)(base?0:now.runClocks-previous.runClocks),
  base?0:now.threadPreemptCount-previous.threadPreemptCount,base?0:now.intrPreemptCount-previous.intrPreemptCount,
  base?0:now.threadReleaseCount-previous.threadReleaseCount,base?0:(unsigned)now.changeCpuCount-(unsigned)previous.changeCpuCount,
  now.currentPriority,(unsigned)now.currentCpuAffinityMask,now.currentCpuId,now.status,now.waitType,(unsigned long long)(end-at));
 if(rc>=0){previous=now;last=at;old_tid=render155_thread;}
 else{last=0;old_tid=-1;}
}
