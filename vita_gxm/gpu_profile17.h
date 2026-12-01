/* Optional retail SGX signals. Never invent draw identity or GPU timestamps. */
#ifndef SHO_GPU_PROFILE17_H
#define SHO_GPU_PROFILE17_H
#include <stdatomic.h>
#include "psp2_gpuprof_capture_diagnostic.h"
#include "profile_imports.h"
#include "profile22_identity.h"
#include "psp2_gpuprof_gxm_state.h"
#include "psp2_gpuprof_labels.h"
#include "profile23_bind_cache.h"
/* A function address may still point to an unresolved stub. Inspect the
 * syscall trampoline before calling either optional kernel entry point. */
static volatile sho_profile_api prof17_imports={psp2GpuProfGetInfo,psp2GpuProfReadDiagnostic};
static sho_profile_api prof17_api;
static Psp2GpuProfCapture prof17_capture;
static Psp2GpuProfCaptureEvent *prof17_events;
static Psp2GpuProfInfo prof17_info;
static atomic_int prof17_stop;
static SceUID prof17_thread=-1;
static unsigned prof17_failures,prof17_successes;
static int prof17_available;
static Psp2GpuProfGxmState prof22_state;
static Psp2GpuProfGxmObject prof22_objects[2048];
static Psp2GpuProfLabels prof22_labels;
static SceUID prof22_mutex=-1;
static int prof22_recording;
static sho22_seed prof22_seed;
static unsigned prof22_scene_count;
static uintptr_t prof22_named_programs[512];
static unsigned prof22_named_count;
static sho23_bind_cache prof23_bindings={.dirty=1};
static void prof23_prepare_capture_bindings(void);
static void prof23_observe(void *data,const Psp2GpuProfGxmCall *call){
 sho23_state_observe(data,&prof23_bindings,call);
}
static void prof23_observer_enable(void){psp2GpuProfGxmSetObserver(prof23_observe,&prof22_state);}
static void prof23_observer_disable(void){psp2GpuProfGxmSetObserver(NULL,NULL);}
static void prof22_lock(void *u){(void)u;sceKernelLockMutex(prof22_mutex,1,NULL);}
static void prof22_unlock(void *u){(void)u;sceKernelUnlockMutex(prof22_mutex,1);}
static int prof22_observer_init(void){
 prof22_mutex=sceKernelCreateMutex("sho_capture",0,0,NULL);
 if(prof22_mutex<0)return prof22_mutex;
 int rc=psp2GpuProfGxmStateInit(&prof22_state,prof22_objects,2048,NULL,NULL,NULL);
 if(!rc)prof23_observer_enable();
 return rc;
}
static sho22_work prof22_checkpoint(void){
 sho22_work out={0};
 if(!prof17_available||!prof17_api.read_diagnostic)return out;
 Psp2GpuProfDiagnosticConfig cfg={.size=sizeof cfg,.abi=PSP2_GPUPROF_ABI,.group=2,.tag_group=70};
 Psp2GpuProfDiagnostic d={0};
 if(prof17_api.read_diagnostic(&cfg,&d))return out;
 uint32_t pid=sceKernelGetProcessId();
 for(unsigned c=0;c<4;c++){
  Psp2GpuProfWorkState *a=&d.cores[c].before,*b=&d.cores[c].after;
  if(memcmp(a,b,sizeof *a)||a->ta_pid!=pid||a->render_pid!=pid||
     a->ta_frame!=a->render_frame||a->ta_scene!=a->render_scene)return out;
  if(c&&(a->render_frame!=out.frame||a->render_scene!=out.scene))return (sho22_work){0};
  out=(sho22_work){pid,a->render_frame,a->render_scene,1};
 }
 return out;
}
static void prof22_frame(unsigned frame,const char *name){
 if(prof22_recording)psp2GpuProfFrameName(&prof22_labels,sceKernelGetSystemTimeWide(),frame,name);
}
static void prof22_begin_pass(unsigned ordinal,unsigned target){
 if(!prof22_recording)return;
 char name[64];snprintf(name,sizeof name,"pass%02u target%08X",ordinal,target);
 psp2GpuProfScopePush(&prof22_labels,sceKernelGetSystemTimeWide(),name);prof22_scene_count++;
}
static void prof22_end_pass(void){
 if(prof22_recording)psp2GpuProfScopePop(&prof22_labels,sceKernelGetSystemTimeWide());
}
static void prof22_draw(unsigned index,unsigned first,unsigned count,unsigned variant,int light,int zero){
 if(!prof22_recording)return;
 char name[80];snprintf(name,sizeof name,"draw%03u first%u n%u key%u light%d zero%d",index,first,count,variant,light,zero);
 psp2GpuProfDrawName(&prof22_labels,sceKernelGetSystemTimeWide(),name);
}
static void prof22_shader(uintptr_t patcher,uintptr_t program,unsigned space,unsigned key){
 if(!prof22_recording)return;
 for(unsigned i=0;i<prof22_named_count;i++)if(prof22_named_programs[i]==program)return;
 if(prof22_named_count<512)prof22_named_programs[prof22_named_count++]=program;
 char name[48];snprintf(name,sizeof name,"%s key%u",space==1?"vertex":"fragment",key);
 psp2GpuProfShaderName(&prof22_labels,sceKernelGetSystemTimeWide(),space,patcher,program,name);
}
static int prof17_sampler(SceSize args,void *argp){
 (void)args;(void)argp;
 static const unsigned groups[]={2,4,43,55,71,72,75,76,77,78,103,104,107,108,109,110};
 for(uint64_t id=0;!atomic_load_explicit(&prof17_stop,memory_order_acquire);id++){
  unsigned g=groups[id%16];
  Psp2GpuProfDiagnosticConfig c={.size=sizeof c,.abi=PSP2_GPUPROF_ABI,.group=g,.tag_group=g>=103?102:70};
  Psp2GpuProfDiagnostic d={0};
  Psp2GpuProfDiagnosticObservation o={.sampler_thread=sceKernelGetThreadId(),.sample_id=id,.group=g,.tag_group=c.tag_group,.process_id=sceKernelGetProcessId(),.driver_fingerprint=prof17_info.driver_fingerprint};
  o.clock_before_mhz=scePowerGetGpuClockFrequency();o.before_us=sceKernelGetSystemTimeWide();
  o.result=prof17_api.read_diagnostic(&c,&d);
  o.after_us=sceKernelGetSystemTimeWide();o.clock_after_mhz=scePowerGetGpuClockFrequency();
  if(o.result)prof17_failures++;else prof17_successes++;
  psp2GpuProfCaptureDiagnostic(&prof17_capture,&o,o.result?NULL:&d);
  sceKernelDelayThread(500);
 }
 return 0;
}
static int prof22_query(FILE *log){
 prof17_info=(Psp2GpuProfInfo){.size=sizeof prof17_info,.abi=PSP2_GPUPROF_ABI};
 prof17_api=prof17_imports;
 uint32_t get_words[4]={0},read_words[4]={0};
 if(prof17_api.get_info)memcpy(get_words,(const void *)(uintptr_t)prof17_api.get_info,sizeof get_words);
 if(prof17_api.read_diagnostic)memcpy(read_words,(const void *)(uintptr_t)prof17_api.read_diagnostic,sizeof read_words);
 int get_ready=prof17_api.get_info&&sho_profile_syscall_stub(get_words);
 int read_ready=prof17_api.read_diagnostic&&sho_profile_syscall_stub(read_words);
 fprintf(log,"PROFILE17 imports get_info=%d read_diagnostic=%d get_stub=%08X/%08X/%08X/%08X read_stub=%08X/%08X/%08X/%08X\n",get_ready,read_ready,get_words[0],get_words[1],get_words[2],get_words[3],read_words[0],read_words[1],read_words[2],read_words[3]);fflush(log);
 if(!get_ready)prof17_api.get_info=NULL;
 if(!read_ready)prof17_api.read_diagnostic=NULL;
 int rc=sho_profile_query(prof17_api,&prof17_info);
 prof17_available=rc==0&&prof17_info.status==0&&prof17_info.cores==4&&(prof17_info.capabilities&PSP2_GPUPROF_CAP_DIAGNOSTIC);
 fprintf(log,"PROFILE17 preflight rc=%08X status=%d fingerprint=%08X cores=%u capabilities=%u available=%d native_gpu_timestamps=0 draw_attribution=0\n",(unsigned)rc,prof17_info.status,prof17_info.driver_fingerprint,prof17_info.cores,prof17_info.capabilities,prof17_available);fflush(log);
 return prof17_available;
}
static int prof17_start(FILE *log,sho22_seed seed){
 if(!prof17_available)return 0;
 int rc=0;
 prof23_observer_enable();
 prof23_prepare_capture_bindings(); /* Known live bindings before the snapshot. */
 prof22_seed=seed;prof22_scene_count=prof22_named_count=0;
 prof17_events=calloc(65536,sizeof *prof17_events);if(!prof17_events){fprintf(log,"PROFILE17 allocation failed; CPU stages only\n");prof23_observer_disable();return 0;}
 Psp2GpuProfCaptureConfig cfg={.events=prof17_events,.capacity=65536,.lock=prof22_lock,.unlock=prof22_unlock};
 if(psp2GpuProfCaptureInit(&prof17_capture,&cfg)||psp2GpuProfCaptureStart(&prof17_capture))goto failed;
 Psp2GpuProfCaptureEvent *scratch=calloc(2049,sizeof *scratch);
 if(!scratch)goto failed;
 int attached=psp2GpuProfGxmStateAttach(&prof22_state,&prof17_capture,scratch,2049,sceKernelGetSystemTimeWide());free(scratch);
 if(seed.valid)psp2GpuProfCaptureGxmIdentitySeed365(&prof17_capture,seed.pid,seed.frame,seed.next_scene);
 if(attached){fprintf(log,"PROFILE22 object snapshot failed rc=%d incomplete=%u; global samples only\n",attached,prof22_state.incomplete);}
 else {prof22_recording=1;psp2GpuProfLabelsBegin(&prof22_labels,&prof17_capture,sceKernelGetThreadId());}
 fprintf(log,"PROFILE22 seed calibrated=%d pid=%u frame=%u next_scene=%u observer=%d native_gpu_timestamps=0\n",seed.valid,seed.pid,seed.frame,seed.next_scene,prof22_recording);fflush(log);
 prof17_failures=prof17_successes=0;atomic_store(&prof17_stop,0);
 prof17_thread=sceKernelCreateThread("sho_gpu_signals",prof17_sampler,0x10000100,64*1024,0,0,NULL);
 if(prof17_thread<0)goto failed;
 rc=sceKernelStartThread(prof17_thread,0,NULL);
 if(rc<0){sceKernelDeleteThread(prof17_thread);prof17_thread=-1;goto failed;}
 return 1;
failed:
 psp2GpuProfGxmStateDetach(&prof22_state);prof22_recording=0;
 prof23_observer_disable();
 fprintf(log,"PROFILE17 sampler setup failed rc=%08X thread=%d; CPU only\n",(unsigned)rc,prof17_thread);fflush(log);
 free(prof17_events);prof17_events=NULL;return 0;
}
static void prof17_end(FILE *log,const char *path){
 if(prof17_thread<0)return;
 atomic_store_explicit(&prof17_stop,1,memory_order_release);
 sceKernelWaitThreadEnd(prof17_thread,NULL,NULL);sceKernelDeleteThread(prof17_thread);prof17_thread=-1;
 sho22_work last=prof22_checkpoint();
 int matched=sho22_end_matches(prof22_seed,last,prof22_scene_count);
 fprintf(log,"PROFILE22 identity_end valid=%d pid=%u frame=%u scene=%u submitted_scenes=%u matched=%d\n",last.valid,last.pid,last.frame,last.scene,prof22_scene_count,matched);
 if(prof22_seed.valid&&!matched){
  Psp2GpuProfCaptureEvent gap={.kind=PSP2_GPUPROF_EVENT_COVERAGE_GAP,.before_us=sceKernelGetSystemTimeWide()};gap.after_us=gap.before_us;
  psp2GpuProfCaptureRecord(&prof17_capture,&gap,"completed hardware ordinal disagrees with submission");
 }
 psp2GpuProfGxmStateDetach(&prof22_state);prof22_recording=0;
 prof23_observer_disable();
 psp2GpuProfCaptureStop(&prof17_capture);
 FILE *f=fopen(path,"w");int rc=f?psp2GpuProfCaptureWriteCsv(&prof17_capture,f):PSP2_GPUPROF_CAPTURE_IO;if(f)fclose(f);
 fprintf(log,"PROFILE17 saved=%s rc=%d events=%u dropped=%llu failed_samples=%u successful_samples=%u association=CALIBRATED_CANDIDATE no_identity_seed=%d\n",path,rc,(unsigned)prof17_capture.count,(unsigned long long)prof17_capture.dropped,prof17_failures,prof17_successes,!prof22_seed.valid);fflush(log);
 free(prof17_events);prof17_events=NULL;
}
#endif
