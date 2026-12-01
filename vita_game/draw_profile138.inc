/* Sample existing backend callbacks, never vertices. Stage wall includes
 * nested coherence/GPU calls and preemption; do not add it to WALL44 phases.
 * Period 17 rotates relative to recurring 25-call truck frames. */
enum { D138_MIXED,D138_TARGET,D138_BOUNDS,D138_COPY,D138_PREPARE,
       D138_EXPAND,D138_TAIL,D138_STATE,D138_BATCH,D138_IMPORT,
       D138_EXPAND_TEXTURE,D138_EXPAND_BEGIN,D138_STAGES };
typedef struct { uint64_t at; unsigned stage; int active; } sho_draw138_sample;
static struct {
 uint64_t calls,samples,vertices,ns[D138_STAGES],total;
 uint64_t prim_calls[7],prim_samples[7];
 unsigned phase;
} sho_draw138;
static sho_draw138_sample sho_draw138_begin(uint64_t at,int prim,int count){
 sho_draw138.calls++;
 if(prim>=0&&prim<7)sho_draw138.prim_calls[prim]++;
 int active=sho_draw138.phase==0;
 sho_draw138.phase=active?16:sho_draw138.phase-1;
 if(active){sho_draw138.samples++;if(count>0)sho_draw138.vertices+=count;
  if(prim>=0&&prim<7)sho_draw138.prim_samples[prim]++;}
 return (sho_draw138_sample){at,D138_MIXED,active};
}
static void sho_draw138_stage(sho_draw138_sample *s,unsigned next){
 if(!s->active)return;
 uint64_t now=sceKernelGetProcessTimeWide(),dt=now-s->at;
 sho_draw138.ns[s->stage]+=dt;sho_draw138.total+=dt;
 s->at=now;s->stage=next;
}
static void sho_draw138_end(sho_draw138_sample *s){
 sho_draw138_stage(s,s->stage);
}
static sho_draw138_sample *sho_draw154_active;
typedef struct {sho_draw138_sample *sample;unsigned previous;} sho_draw154_scope;
static sho_draw154_scope sho_draw154_enter(unsigned next){
 sho_draw138_sample *s=sho_draw154_active;
 if(!s||!s->active||(s->stage!=D138_EXPAND&&s->stage!=D138_EXPAND_TEXTURE&&s->stage!=D138_EXPAND_BEGIN))return (sho_draw154_scope){0};
 sho_draw154_scope scope={s,s->stage};sho_draw138_stage(s,next);return scope;
}
static void sho_draw154_leave(sho_draw154_scope *scope){
 if(scope->sample)sho_draw138_stage(scope->sample,scope->previous);
}
typedef struct {sho_draw138_sample *previous;} sho_draw154_binding;
static void sho_draw154_unbind(sho_draw154_binding *binding){sho_draw154_active=binding->previous;}
#define SHO_DRAW154_SCOPE(next) sho_draw154_scope draw154_scope __attribute__((cleanup(sho_draw154_leave)))=sho_draw154_enter(next)
static void sho_draw138_report(uint64_t frame){
 fprintf(stderr,"PERF DRAW138 frame=%llu calls=%llu samples=%llu sampled_vertices=%llu sample_period=17 mixed_ms=%.3f target_ms=%.3f bounds_ms=%.3f copy_ms=%.3f prepare_ms=%.3f expand_ms=%.3f tail_ms=%.3f sampled_total_ms=%.3f sampled_only=1 nested_wall=1\n",
 (unsigned long long)frame,(unsigned long long)sho_draw138.calls,
 (unsigned long long)sho_draw138.samples,(unsigned long long)sho_draw138.vertices,
 sho_draw138.ns[0]/1000.,sho_draw138.ns[1]/1000.,sho_draw138.ns[2]/1000.,
 sho_draw138.ns[3]/1000.,(sho_draw138.ns[4]+sho_draw138.ns[D138_STATE]+sho_draw138.ns[D138_BATCH]+sho_draw138.ns[D138_IMPORT])/1000.,(sho_draw138.ns[5]+sho_draw138.ns[D138_EXPAND_TEXTURE]+sho_draw138.ns[D138_EXPAND_BEGIN])/1000.,
 sho_draw138.ns[6]/1000.,sho_draw138.total/1000.);
 fprintf(stderr,"PERF BACKEND153 frame=%llu samples=%llu sample_period=17 state_ms=%.3f batch_dependency_ms=%.3f import_rows_ms=%.3f expand_ms=%.3f copy_ms=%.3f sampled_total_ms=%.3f sampled_only=1 nested_wall=1\n",
 (unsigned long long)frame,(unsigned long long)sho_draw138.samples,
 sho_draw138.ns[D138_STATE]/1000.,sho_draw138.ns[D138_BATCH]/1000.,
 sho_draw138.ns[D138_IMPORT]/1000.,(sho_draw138.ns[D138_EXPAND]+sho_draw138.ns[D138_EXPAND_TEXTURE]+sho_draw138.ns[D138_EXPAND_BEGIN])/1000.,
 sho_draw138.ns[D138_COPY]/1000.,sho_draw138.total/1000.);
 fprintf(stderr,"PERF EXPAND154 frame=%llu samples=%llu geometry_ms=%.3f texture_ms=%.3f begin_live_ms=%.3f sample_period=17 exclusive_expand_stages=1 sampled_only=1\n",
 (unsigned long long)frame,(unsigned long long)sho_draw138.samples,
 sho_draw138.ns[D138_EXPAND]/1000.,sho_draw138.ns[D138_EXPAND_TEXTURE]/1000.,sho_draw138.ns[D138_EXPAND_BEGIN]/1000.);
 fprintf(stderr,"PERF DRAW138_PRIMS frame=%llu calls_samples=",(unsigned long long)frame);
 for(unsigned i=0;i<7;i++)fprintf(stderr,"%s%llu/%llu",i?",":"",
  (unsigned long long)sho_draw138.prim_calls[i],(unsigned long long)sho_draw138.prim_samples[i]);
 fputc('\n',stderr);
 unsigned phase=sho_draw138.phase;memset(&sho_draw138,0,sizeof sho_draw138);sho_draw138.phase=phase;
}
