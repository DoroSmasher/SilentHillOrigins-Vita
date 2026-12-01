/* Bounded per-location aggregation. One short mutex per executor frame;
 * file writes happen only at point boundaries or real shader compilations. */
#include "tour_diag.h"
#include <psprecomp/os.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#ifndef SHO_TOUR_TEST
#include <psp2/io/stat.h>
#endif
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER,files=PTHREAD_MUTEX_INITIALIZER;
static struct {
 unsigned epoch;int zone,phase;uint64_t started,frames,total,texture,vertex,draw,scenes,records;
 uint64_t waits,wait_us,max,bins[257],bundle,disk,compiled,failed,compile_us,vg,fg;
 uint64_t draws,triangles;uint32_t min_user,min_cdram,min_phy,peak_heap,mem_samples;
} point;
static unsigned compiles;
static uint64_t previous_vg,previous_fg;
static uint64_t previous_draws,previous_triangles;
static uint64_t now_us(void){return psp_os_mono_ns()/1000u;}
static const char *directory(void){
#ifdef SHO_TOUR_TEST
 return ".";
#else
 sceIoMkdir("ux0:data/sho_native/run",0777);return "ux0:data/sho_native/run";
#endif
}
static FILE *open_append(const char *leaf,const char *header){
 char path[160];snprintf(path,sizeof path,"%s/%s",directory(),leaf);
 FILE *f=fopen(path,"a+");if(!f){fprintf(stderr,"TOUR IO_ERROR file=%s\n",leaf);return NULL;}
 if(!fseek(f,0,SEEK_END)&&ftell(f)==0)fputs(header,f);
 return f;
}
/* vrw51: the driver coverage tour. At each point's measure start: what the old
 * path still drew and which MatFX effects showed since the last point (printed with the zone), and a
 * picture of the screen (run/shots/p<n>_z<zone>.bmp). Weak: no-ops without the driver. */
__attribute__((weak)) void ngu_vrw_callers_flush(const char *tag){(void)tag;}
__attribute__((weak)) void vrw_game_matfx_flush(const char *tag){(void)tag;}
__attribute__((weak)) int vrw_screen_shot(const char *path){(void)path;return 0;}
static void tour_driver_point(int zone,int measure){
 char tag[48];snprintf(tag,sizeof tag,"zone=%d phase=%s",zone,measure?"measure":"load");
 ngu_vrw_callers_flush(tag);vrw_game_matfx_flush(tag);
 if(0&&measure){   /* vrw230: the shot moved to the point's report (after its window) */
  char path[96];
#ifndef SHO_TOUR_TEST
  sceIoMkdir("ux0:data/sho_native/run/shots",0777);
#endif
  static unsigned shot_n;   /* points of one zone do not overwrite each other */
  snprintf(path,sizeof path,"%s/shots/p%03u_z%03d.bmp",directory(),shot_n++,zone);
  if(!vrw_screen_shot(path))fprintf(stderr,"TOUR SHOT not_asked zone=%d\n",zone);
 }
}
void tour_point_begin(int zone,int measure){
 tour_driver_point(zone,measure);
 uint64_t now=now_us();pthread_mutex_lock(&lock);
 unsigned epoch=point.epoch+1;memset(&point,0,sizeof point);
 point.epoch=epoch;point.zone=zone;point.phase=measure;point.started=now;
 pthread_mutex_unlock(&lock);
 fprintf(stderr,"TOUR BEGIN at_us=%llu epoch=%u zone=%d phase=%s\n",
  (unsigned long long)now,epoch,zone,measure?"measure":"load");
}
void tour_render(uint64_t total,uint64_t tex,uint64_t vertex,uint64_t draw,
 unsigned scenes,unsigned records,uint64_t waits,uint64_t wait_us,uint64_t vg,uint64_t fg,
 uint64_t draws,uint64_t triangles){
 pthread_mutex_lock(&lock);
 if(point.started){
  point.frames++;point.total+=total;point.texture+=tex;point.vertex+=vertex;point.draw+=draw;
  point.scenes+=scenes;point.records+=records;point.waits+=waits;point.wait_us+=wait_us;
  if(total>point.max)point.max=total;
  unsigned bin=total/2000u>256?256:(unsigned)(total/2000u);point.bins[bin]++;
  if(vg>=previous_vg)point.vg+=vg-previous_vg;
  if(fg>=previous_fg)point.fg+=fg-previous_fg;
  if(draws>=previous_draws)point.draws+=draws-previous_draws;
  if(triangles>=previous_triangles)point.triangles+=triangles-previous_triangles;
 }
 previous_vg=vg;previous_fg=fg;
 previous_draws=draws;previous_triangles=triangles;
 pthread_mutex_unlock(&lock);
}
void tour_memory(const uint32_t v[4]){
 pthread_mutex_lock(&lock);
 if(point.started){
  if(!point.mem_samples||v[0]<point.min_user)point.min_user=v[0];
  if(!point.mem_samples||v[1]<point.min_cdram)point.min_cdram=v[1];
  if(!point.mem_samples||v[2]<point.min_phy)point.min_phy=v[2];
  if(v[3]>point.peak_heap)point.peak_heap=v[3];
  point.mem_samples++;
 }
 pthread_mutex_unlock(&lock);
}
void tour_cache_hit(int bundled){
 pthread_mutex_lock(&lock);if(bundled)point.bundle++;else point.disk++;pthread_mutex_unlock(&lock);
}
unsigned tour_shader_count(void){return __atomic_load_n(&compiles,__ATOMIC_RELAXED);}
tour_shader_scope tour_shader_begin(uint64_t key,int fragment){
 tour_shader_scope s={.begin=now_us(),.fragment=fragment,.key=key};
 pthread_mutex_lock(&lock);s.epoch=point.epoch;s.zone=point.zone;s.phase=point.phase;pthread_mutex_unlock(&lock);
 return s;
}
void tour_shader_end(tour_shader_scope *s){
 uint64_t end=now_us(),elapsed=end-s->begin;__atomic_fetch_add(&compiles,1,__ATOMIC_RELAXED);
 pthread_mutex_lock(&lock);
 if(point.epoch==s->epoch){point.compiled++;point.failed+=!s->ok;point.compile_us+=elapsed;}
 pthread_mutex_unlock(&lock);
 pthread_mutex_lock(&files);
 FILE *f=open_append("tour1-shaders.csv","begin_us,end_us,zone,phase,epoch,kind,source_key,success,pipeline_wall_us\n");
 if(f){fprintf(f,"%llu,%llu,%d,%d,%u,%c,%016llX,%d,%llu\n",
  (unsigned long long)s->begin,(unsigned long long)end,s->zone,s->phase,s->epoch,s->fragment?'f':'v',
  (unsigned long long)s->key,s->ok,(unsigned long long)elapsed);fclose(f);}
 pthread_mutex_unlock(&files);
 fprintf(stderr,"TOUR SHADER zone=%d phase=%d key=%016llX success=%d pipeline_us=%llu\n",
  s->zone,s->phase,(unsigned long long)s->key,s->ok,(unsigned long long)elapsed);
}
void tour_point_report(const char *status){
 /* Snapshot under the short metrics lock, then do I/O without blocking the
  * render worker. An in-flight async frame stays attributed to current time. */
 pthread_mutex_lock(&lock);__typeof__(point) p=point;pthread_mutex_unlock(&lock);
 if(!p.started)return;
 if(p.phase){   /* vrw230: the measured point's screen, after its window */
  char path[96];
#ifndef SHO_TOUR_TEST
  sceIoMkdir("ux0:data/sho_native/run/shots",0777);
#endif
  static unsigned shot_n;snprintf(path,sizeof path,"%s/shots/p%03u_z%03d.bmp",directory(),shot_n++,p.zone);
  if(!vrw_screen_shot(path))fprintf(stderr,"TOUR SHOT not_asked zone=%d\n",p.zone);
 }
 uint64_t threshold=(p.frames*95u+99u)/100u,sum=0;unsigned p95=0;
 for(;p95<256;p95++){sum+=p.bins[p95];if(sum>=threshold)break;}
 pthread_mutex_lock(&files);
 FILE *f=open_append("tour1-details.csv","begin_us,end_us,epoch,zone,phase,status,worker_frames,worker_sum_us,worker_p95_upper_us,worker_max_us,texture_inclusive_us,vertex_us,draw_inclusive_us,scenes,records,feedback_waits,feedback_wait_us,bundle_hits,disk_hits,NGX_compile_attempts,NGX_compile_failed,NGX_compile_pipeline_us,vertex_generic_draws,fragment_generic_selections,GXM_draws,GXM_topology_triangles,min_free_user,min_free_cdram,min_free_phycont,peak_native_heap,memory_samples,p95_overflow\n");
 if(f){fprintf(f,"%llu,%llu,%u,%d,%d,%s,%llu,%llu,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%u,%u,%u,%u,%u,%d\n",
  (unsigned long long)p.started,(unsigned long long)now_us(),p.epoch,p.zone,p.phase,status,
  (unsigned long long)p.frames,(unsigned long long)p.total,p.frames?(p95+1u)*2000u:0u,(unsigned long long)p.max,
  (unsigned long long)p.texture,(unsigned long long)p.vertex,(unsigned long long)p.draw,
  (unsigned long long)p.scenes,(unsigned long long)p.records,(unsigned long long)p.waits,(unsigned long long)p.wait_us,
  (unsigned long long)p.bundle,(unsigned long long)p.disk,(unsigned long long)p.compiled,
  (unsigned long long)p.failed,(unsigned long long)p.compile_us,(unsigned long long)p.vg,(unsigned long long)p.fg,
  (unsigned long long)p.draws,(unsigned long long)p.triangles,p.min_user,p.min_cdram,p.min_phy,p.peak_heap,p.mem_samples,p95==256);fclose(f);}
 pthread_mutex_unlock(&files);
 fprintf(stderr,"TOUR POINT epoch=%u zone=%d phase=%d status=%s worker_frames=%llu waits=%llu wait_us=%llu compiles=%llu failed=%llu\n",
  p.epoch,p.zone,p.phase,status,(unsigned long long)p.frames,(unsigned long long)p.waits,
  (unsigned long long)p.wait_us,(unsigned long long)p.compiled,(unsigned long long)p.failed);
}
