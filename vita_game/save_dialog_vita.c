/* Genuine firmware savedata UI. A dedicated thread owns the native dialog
 * lifecycle. Its GXM buffers are separate from every game render target. */
#include "save_dialog_vita.h"
#include "save_dialog_controller.h"
#include "save_dialog_scene_guard.h"
#include "savedata_dialog_abi.h"
#include <psprecomp/hle.h>
#include <psprecomp/os.h>
#ifndef SHO_SAVEDATA_VITA_TEST
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/sysmodule.h>
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/fcntl.h>
#endif
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#define SAVE_PITCH 1024u
#define SAVE_WIDTH 960u
#define SAVE_HEIGHT 544u
#define SAVE_BUFFER_BYTES (SAVE_PITCH*SAVE_HEIGHT*4u)
#define SAVE_ALLOCATION_BYTES ((SAVE_BUFFER_BYTES+0x3ffffu)&~0x3ffffu)
static psp_os_mutex display_lock=PSP_OS_MUTEX_INIT;
static _Atomic unsigned modal,release_buttons,queue_available;
static _Atomic int startup,failed;
static uint32_t *pixels[2];
static SceGxmSyncObject *syncs[2];
static SceGxmColorSurface surfaces[2];
static SceUID buffer_uid[2]={-1,-1};
static unsigned buffers_ready;
static _Atomic uint64_t current_session,failure_session;
static unsigned bank;
static psp_os_thread ui_thread;
static psp_savedata_view view;
static uint64_t timed_session;
int __real_sceDisplaySetFrameBuf(const SceDisplayFrameBuf *,SceDisplaySetBufSync);
int __real_sceGxmInitialize(const SceGxmInitializeParams *);
int __real_sceGxmBeginScene(SceGxmContext *,unsigned,const SceGxmRenderTarget *,const SceGxmValidRegion *,SceGxmSyncObject *,SceGxmSyncObject *,const SceGxmColorSurface *,const SceGxmDepthStencilSurface *);
int __real_sceGxmEndScene(SceGxmContext *,const SceGxmNotification *,const SceGxmNotification *);
static void session_failure(void){atomic_store(&failure_session,atomic_load(&current_session));atomic_store(&failed,1);}
int __wrap_sceGxmBeginScene(SceGxmContext *c,unsigned flags,const SceGxmRenderTarget *rt,const SceGxmValidRegion *region,SceGxmSyncObject *vs,SceGxmSyncObject *fs,const SceGxmColorSurface *colour,const SceGxmDepthStencilSurface *depth){
 save_dialog_scene_enter();
 int rc=__real_sceGxmBeginScene(c,flags,rt,region,vs,fs,colour,depth);
 if(rc<0)save_dialog_scene_leave();
 return rc;
}
int __wrap_sceGxmEndScene(SceGxmContext *c,const SceGxmNotification *v,const SceGxmNotification *f){
 int rc=__real_sceGxmEndScene(c,v,f);
 if(rc>=0)save_dialog_scene_leave();
 return rc;
}
static void display_callback(const void *data){
 void *base=*(void *const *)data;
 SceDisplayFrameBuf fb={.size=sizeof fb,.base=base,.pitch=SAVE_PITCH,
  .pixelformat=SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,.width=SAVE_WIDTH,.height=SAVE_HEIGHT};
 psp_os_lock(&display_lock);
 int rc=__real_sceDisplaySetFrameBuf(&fb,SCE_DISPLAY_SETBUF_NEXTFRAME);
 psp_os_unlock(&display_lock);
 if(rc<0){fprintf(stderr,"SAVE_SYSTEM display rc=%08X\n",(unsigned)rc);session_failure();}
 /* Queue completion must also retire scanout before the CPU clears an old
  * bank. Waiting in the display callback does not stall the guest token. */
 sceDisplayWaitVblankStart();
}
int __wrap_sceGxmInitialize(const SceGxmInitializeParams *input){
 /* P53 has no display queue; game output uses direct SDK display flips.
  * Add a queue for the firmware UI, preserving all other GXM parameters.
  * Never replace a queue owned by a future renderer. */
 if(!input||input->displayQueueCallback||input->displayQueueMaxPendingCount||input->displayQueueCallbackDataSize)
  return __real_sceGxmInitialize(input);
 SceGxmInitializeParams params=*input;
 params.displayQueueMaxPendingCount=1;params.displayQueueCallback=display_callback;
 params.displayQueueCallbackDataSize=sizeof(void *);
 if(!(params.flags&(SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_1|
                    SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2)))
  params.flags|=SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2;
 int rc=__real_sceGxmInitialize(&params);
 if(rc>=0)atomic_store(&queue_available,1);
 return rc;
}
int __wrap_sceDisplaySetFrameBuf(const SceDisplayFrameBuf *fb,SceDisplaySetBufSync sync){
 psp_os_lock(&display_lock);
 int rc=atomic_load(&modal)?0:__real_sceDisplaySetFrameBuf(fb,sync);
 psp_os_unlock(&display_lock);return rc;
}
static void own_display(void){
 psp_os_lock(&display_lock);atomic_store(&modal,1);atomic_store(&release_buttons,1);psp_os_unlock(&display_lock);
}
static void return_display(void){
 /* Keep UI buffers alive: the last firmware frame may still be on scanout
  * until the game submits its next completed frame. */
 sceGxmDisplayQueueFinish();
 psp_os_lock(&display_lock);atomic_store(&modal,0);psp_os_unlock(&display_lock);
}
static int buffers(void){
 if(buffers_ready)return 0;
 unsigned mapped[2]={0,0};
 for(unsigned i=0;i<2;i++){
  /* Scanout needs physically continuous memory (80024003 in savevit2).
   * Each bank has its own aligned block. Never fall back to paged USER_RW. */
  size_t allocation=SAVE_ALLOCATION_BYTES;
  unsigned type=SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
  buffer_uid[i]=sceKernelAllocMemBlock("sho_save_system",type,allocation,NULL);
  if(buffer_uid[i]<0){
   SceKernelAllocMemBlockOpt opt={0};opt.size=sizeof opt;
   opt.attr=SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;opt.alignment=0x100000u;
   allocation=(SAVE_BUFFER_BYTES+0xfffffu)&~0xfffffu;
   type=SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW;
   buffer_uid[i]=sceKernelAllocMemBlock("sho_save_system",type,allocation,&opt);
  }
  void *base=NULL;
  if(buffer_uid[i]<0||sceKernelGetMemBlockBase(buffer_uid[i],&base)<0||!base)goto fail;
  pixels[i]=base;
  if(sceGxmMapMemory(base,allocation,SCE_GXM_MEMORY_ATTRIB_RW)<0)goto fail;
  mapped[i]=1;memset(base,0,allocation);
  if(sceGxmSyncObjectCreate(&syncs[i])<0)goto fail;
  if(sceGxmColorSurfaceInit(&surfaces[i],SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,
   SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,SAVE_WIDTH,SAVE_HEIGHT,SAVE_PITCH,pixels[i])<0)goto fail;
  fprintf(stderr,"SAVE_SYSTEM buffer bank=%u type=%08X bytes=%u base=%p physical=1\n",i,type,(unsigned)allocation,base);
 }
 buffers_ready=1;return 0;
fail:
 for(unsigned i=0;i<2;i++){
  if(syncs[i]){sceGxmSyncObjectDestroy(syncs[i]);syncs[i]=NULL;}
  if(mapped[i])sceGxmUnmapMemory(pixels[i]);
  if(buffer_uid[i]>=0){sceKernelFreeMemBlock(buffer_uid[i]);buffer_uid[i]=-1;}
  pixels[i]=NULL;
 }
 fprintf(stderr,"SAVE_SYSTEM buffers unavailable; no paged scanout fallback\n");return -1;
}
static int draw_system_dialog(void){
 unsigned next=bank^1u;
 sceGxmDisplayQueueFinish();
 memset(pixels[next],0,SAVE_BUFFER_BYTES);
 SceCommonDialogUpdateParam update={0};
 update.renderTarget.colorSurfaceData=pixels[next];
 update.renderTarget.surfaceType=SCE_GXM_COLOR_SURFACE_LINEAR;
 update.renderTarget.colorFormat=SCE_GXM_COLOR_FORMAT_A8B8G8R8;
 update.renderTarget.width=SAVE_WIDTH;update.renderTarget.height=SAVE_HEIGHT;
 update.renderTarget.strideInPixels=SAVE_PITCH;update.displaySyncObject=syncs[next];
 int rc=sceCommonDialogUpdate(&update);
 if(rc>=0)rc=sceGxmPadHeartbeat(&surfaces[next],syncs[next]);
 if(rc>=0)rc=sceGxmDisplayQueueAddEntry(syncs[bank],syncs[next],&pixels[next]);
 if(rc<0){fprintf(stderr,"SAVE_SYSTEM render rc=%08X\n",(unsigned)rc);return -1;}
 bank=next;return 0;
}
static void worker_step(void){
  int active=psp_savedata_snapshot(&view);
  atomic_store(&current_session,view.session);
  if(atomic_load(&failed)&&!save_dialog_system_open()&&
     (!active||view.session!=atomic_load(&failure_session))){
   atomic_store(&failed,0);fprintf(stderr,"SAVE_SYSTEM recovered next_session_allowed=1\n");
  }
  if(active&&!atomic_load(&failed)){
   own_display();
  }
  if(active||save_dialog_system_open()){
   /* CommonDialog rejects updates inside ANY open game GXM scene. Protect
    * lifecycle and rendering together; never end the game's scene here. */
   int first=active&&timed_session!=view.session;
   uint64_t at=first?psp_os_mono_ns():0;
   save_dialog_gpu_enter();
   if(first){timed_session=view.session;fprintf(stderr,"SAVE_TIME scene_boundary_wait_us=%llu session=%llu\n",(unsigned long long)((psp_os_mono_ns()-at)/1000u),(unsigned long long)view.session);}
   if(active&&!atomic_load(&failed)&&!buffers_ready){
    at=psp_os_mono_ns();int rc=buffers();
    fprintf(stderr,"SAVE_TIME buffers_us=%llu rc=%d\n",(unsigned long long)((psp_os_mono_ns()-at)/1000u),rc);
    if(rc<0)session_failure();
   }
   int original_active=view.active;
   if(atomic_load(&failed))view.active=0;
   if(save_dialog_system_step(&view)<0)session_failure();
   view.active=original_active; /* snapshots are revision-cached */
   if(save_dialog_system_open()&&buffers_ready&&draw_system_dialog()<0)session_failure();
   save_dialog_gpu_leave();
  }
  if(!save_dialog_system_open()&&(!active||atomic_load(&failed))){
   if(atomic_load(&modal))return_display();
  }
}
/* lang1 (2026-11-30): AppUtil made once, by whoever needs it first (this worker, or the game's language question at
 * boot, origins_hle.c sceUtilityGetSystemParamInt 8): a second sceAppUtilInit would fail the save system */
static int apputil_rc;
static volatile int apputil_state;   /* 0 not made, 1 being made, 2 made (apputil_rc) */
int sho_apputil_once(void){
 if(__sync_bool_compare_and_swap(&apputil_state,0,1)){
  int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_APPUTIL);
  if(rc>=0){SceAppUtilInitParam init={0};SceAppUtilBootParam boot={0};rc=sceAppUtilInit(&init,&boot);}
  apputil_rc=rc; __sync_synchronize(); apputil_state=2;
 }
 while(apputil_state!=2)sceKernelDelayThread(1000);
 return apputil_rc;
}
/* lang1: the Vita's system language as the PSP's language number (sceUtilityGetSystemParamInt 8: 0 Japanese,
 * 1 English, 2 French, 3 Spanish, 4 German, 5 Italian, 6 Dutch, 7 Portuguese, 8 Russian, 9 Korean, 10/11 Chinese).
 * The Vita numbers 0..11 are the same; Portuguese (Brazil) 17 -> 7, English (UK) 18 -> 1, the rest -> English.
 * -1: not readable. The game (088DD25C) maps it to its own: English, French, Spanish, German, Italian; others English. */
int sho_vita_language_psp(void){
 int lang=-1;
 if(sho_apputil_once()<0||sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG,&lang)<0){fprintf(stderr,"LANG vita unreadable\n");return -1;}
 const int psp=lang>=0&&lang<=11?lang:lang==17?7:1;
 fprintf(stderr,"LANG vita=%d psp=%d\n",lang,psp);
 return psp;
}
static void worker(void *unused){
 (void)unused;
 int rc=sho_apputil_once();
 if(rc>=0)rc=save_dialog_system_configure();
 if(rc<0){fprintf(stderr,"SAVE_SYSTEM startup rc=%08X\n",(unsigned)rc);atomic_store(&startup,-1);return;}
 atomic_store(&startup,1);
 for(;;){worker_step();psp_os_sleep_until_ns(psp_os_mono_ns()+16666667u);}
}
static int redraw(void){
 if(atomic_load(&failed))return -1;
 /* Immediate game-input suppression while the worker opens the dialog. */
 own_display();return 0;
}
int game_savedata_input_blocked(uint32_t buttons){
 if(atomic_load(&modal))return 1;
 if(!atomic_load(&release_buttons))return 0;
 if(!buttons)atomic_store(&release_buttons,0);
 return 1;
}
int game_savedata_sync_storage(void){
 char path[1024],device[32];psp_io_host_path("ms0:/PSP/SAVEDATA",path,sizeof path);
 char *end=strchr(path,':');
 if(!end||(size_t)(end-path)+1>=sizeof device){errno=EINVAL;return -1;}
 size_t n=(size_t)(end-path)+1;memcpy(device,path,n);device[n]=0;
 int rc=sceIoSync(device,0);
 if(rc<0){fprintf(stderr,"SAVE_SYSTEM sync rc=%08X\n",(unsigned)rc);errno=EIO;return -1;}
 return 0;
}
int game_savedata_init(void){
 if(atomic_load(&startup)>0)return 0;
 if(!atomic_load(&queue_available))return -1;
 if(psp_os_thread_start(&ui_thread,worker,NULL,256*1024)<0)return -1;
 while(!atomic_load(&startup))psp_os_sleep_until_ns(psp_os_mono_ns()+1000000u);
 if(atomic_load(&startup)<0)return -1;
 psp_savedata_set_host(1);psp_savedata_set_redraw(redraw);
 fprintf(stderr,"SAVE_SYSTEM ready firmware=sceSaveDataDialog storage=original_game custom_UI=0 scene_guard=1 physical_scanout=1 session_recovery=1\n");
 return 0;
}
