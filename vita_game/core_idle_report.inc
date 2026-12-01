/* Claude 205: per-core load from sceKernelGetSystemInfo. The thread counters
 * (WORKER182, GUEST199) show one thread's run time; this shows each CPU's
 * idle clock over the report interval, plus how often the core left idle and
 * switched threads. The raw deltas are logged as they are: the idle clock's
 * unit on this firmware is not validated yet (assumed microseconds, like
 * runClocks), so busy_estimate = 100 * (1 - idle/wall) is an estimate and is
 * not clamped; a negative or >100 value means the unit or a reset is wrong.
 * Cores 0-2 run the game's threads (USER_0..2); core 3 is the system's. */
#include <psp2/kernel/threadmgr.h>
static void report_core_idle_share(uint64_t frame){
 static SceKernelSystemInfo previous;static uint64_t previous_at;static int have_previous;static unsigned errors;
 SceKernelSystemInfo now={0};now.size=sizeof now;
 const int rc=sceKernelGetSystemInfo(&now);
 if(rc<0){if(errors++<4)fprintf(stderr,"PERF CORE_IDLE frame=%llu error=%08X\n",(unsigned long long)frame,(unsigned)rc);have_previous=0;return;}
 const uint64_t at=sceKernelGetProcessTimeWide();
 if(have_previous&&at>previous_at){
  const uint64_t wall=at-previous_at;char line[480];
  int n=snprintf(line,sizeof line,"PERF CORE_IDLE frame=%llu wall_us=%llu active_mask=%X",(unsigned long long)frame,(unsigned long long)wall,(unsigned)now.activeCpuMask);
  for(int c=0;c<4&&n>0&&n<(int)sizeof line;c++){
   const int64_t idle=(int64_t)(now.cpuInfo[c].idleClock-previous.cpuInfo[c].idleClock);
   n+=snprintf(line+n,sizeof line-n," cpu%d_idle_raw=%lld cpu%d_busy_estimate=%.1f cpu%d_wakeups=%u cpu%d_switches=%u",
    c,(long long)idle,c,100.*(1.-(double)idle/(double)wall),c,now.cpuInfo[c].comesOutOfIdleCount-previous.cpuInfo[c].comesOutOfIdleCount,
    c,now.cpuInfo[c].threadSwitchCount-previous.cpuInfo[c].threadSwitchCount);
  }
  fprintf(stderr,"%s\n",line);
 }
 previous=now;previous_at=at;have_previous=1;
}
