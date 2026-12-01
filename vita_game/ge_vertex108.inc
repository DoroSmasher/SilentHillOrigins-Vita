/* Sampled, exclusive wall residence inside vertex loops; no GPU timestamps.
 * One rotating sample in each 65 attempts, independently for CPU/model paths.
 * Skin scopes restore their caller's stage (including recursive exact checks).
 * GE execution/reporting is serialized by the existing guest token. */
enum { V108_READ, V108_SKIN, V108_TRANSFORM, V108_LIGHT, V108_UV,
       V108_SCREEN, V108_RETRY, V108_STAGES };
static struct {
 uint64_t attempts[2], samples[2], ns[2][V108_STAGES], total[2];
 uint64_t batch_ns[2], batch_vertices[2], batches[2];
 uint64_t weighted[2], morphed[2], cached[2], retry[2], aborted[2];
 uint64_t at;
 unsigned phase[2],active,path,stage;
} sho_v108;
static void sho_v108_batch(unsigned path,uint64_t elapsed,unsigned vertices){
 sho_v108.batch_ns[path]+=elapsed;sho_v108.batch_vertices[path]+=vertices;sho_v108.batches[path]++;
}
static void sho_v108_begin(unsigned path,int weighted,int morph){
 /* A defensive close also makes malformed instrumentation visible. */
 if(sho_v108.active)abort();
 sho_v108.path=path;sho_v108.stage=V108_READ;
 sho_v108.attempts[path]++;sho_v108.weighted[path]+=!!weighted;
 sho_v108.morphed[path]+=morph>1;
 /* 65, rather than 64: rotate across periodic/indexed input sequences. */
 sho_v108.active=sho_v108.phase[path]==0;
 sho_v108.phase[path]=sho_v108.active?64u:sho_v108.phase[path]-1u;
 if(sho_v108.active){sho_v108.samples[path]++;sho_v108.at=psp_os_mono_ns();}
}
static unsigned sho_v108_stage(unsigned next){
 unsigned old=sho_v108.stage;
 if(sho_v108.active){uint64_t now=psp_os_mono_ns(),dt=now-sho_v108.at;
  sho_v108.ns[sho_v108.path][old]+=dt;sho_v108.total[sho_v108.path]+=dt;
  sho_v108.at=now;sho_v108.stage=next;}
 return old;
}
static void sho_v108_end(int aborted){
 if(sho_v108.active)sho_v108_stage(V108_READ);
 sho_v108.aborted[sho_v108.path]+=!!aborted;sho_v108.active=0;
}
void sho_ge_vertex108_report(unsigned long long frame,unsigned mode){
 if(sho_v108.active)abort();
 uint64_t clock_sum=0,clock_min=UINT64_MAX;
 for(unsigned i=0;i<64;i++){uint64_t t=psp_os_mono_ns();uint64_t dt=psp_os_mono_ns()-t;
  clock_sum+=dt;if(dt<clock_min)clock_min=dt;}
 fprintf(stderr,"PERF VERTEX108_CLOCK frame=%llu pairs=64 min_ns=%llu mean_ns=%.3f outside_vertex_timer=1\n",frame,(unsigned long long)clock_min,(double)clock_sum/64.0);
 for(unsigned p=0;p<2;p++){
  fprintf(stderr,"PERF VERTEX108 frame=%llu mode=%u path=%s attempts=%llu samples=%llu weighted=%llu morphed=%llu cached=%llu retry=%llu aborted=%llu sampled_total_ms=%.6f sample_period=65 exclusive_wall=1\n",
   frame,mode,p?"model":"cpu",(unsigned long long)sho_v108.attempts[p],(unsigned long long)sho_v108.samples[p],
   (unsigned long long)sho_v108.weighted[p],(unsigned long long)sho_v108.morphed[p],(unsigned long long)sho_v108.cached[p],
   (unsigned long long)sho_v108.retry[p],(unsigned long long)sho_v108.aborted[p],sho_v108.total[p]/1e6);
  fprintf(stderr,"PERF VERTEX108_STAGE frame=%llu mode=%u path=%s read_cache_morph_ms=%.6f skin_ms=%.6f transform_ms=%.6f colour_light_fog_ms=%.6f uv_ms=%.6f screen_cache_ms=%.6f prepared_retry_ms=%.6f sampled_only=1\n",frame,mode,p?"model":"cpu",sho_v108.ns[p][0]/1e6,sho_v108.ns[p][1]/1e6,sho_v108.ns[p][2]/1e6,sho_v108.ns[p][3]/1e6,sho_v108.ns[p][4]/1e6,sho_v108.ns[p][5]/1e6,sho_v108.ns[p][6]/1e6);
  fprintf(stderr,"PERF VERTEX108_BATCH frame=%llu mode=%u path=%s batches=%llu vertices=%llu total_ms=%.6f includes_setup_and_sampling=1\n",frame,mode,p?"model":"cpu",(unsigned long long)sho_v108.batches[p],(unsigned long long)sho_v108.batch_vertices[p],sho_v108.batch_ns[p]/1e6);
 }
 /* Keep sampling phase across reports; do not repeatedly select vertex 0. */
 unsigned a=sho_v108.phase[0],b=sho_v108.phase[1];
 memset(&sho_v108,0,sizeof sho_v108);sho_v108.phase[0]=a;sho_v108.phase[1]=b;
}
