/* Firmware savedata dialog -> game's existing savedata HLE protocol. */
#include "save_dialog_controller.h"
#include "savedata_dialog_abi.h"
#include "save_text_utf8.h"
#include <psprecomp/os.h>
#include <stdio.h>
#include <string.h>
#ifndef SHO_SAVEDATA_VITA_TEST
#include <psp2/io/fcntl.h>
#endif
static ShoSaveDialogParam param;
static ShoSaveDialogList list;
static ShoSaveDialogMessage message;
static ShoSaveDialogUserMessage error_message;
static SceAppUtilSaveDataSlot slots[PSP_SAVEDATA_MAX_SLOTS];
static SceAppUtilSaveDataSlotEmptyParam empty[PSP_SAVEDATA_MAX_SLOTS];
static char empty_title[PSP_SAVEDATA_MAX_SLOTS][128];
static char list_title[129],error_text[256];
static int opened,closing,stage,consumed,pending_accept=-1;
static uint64_t session,revision;
static int checked(const char *operation,int rc){
 if(rc<0)fprintf(stderr,"SAVE_SYSTEM %s rc=%08X\n",operation,(unsigned)rc);
 return rc<0?-1:0;
}
int save_dialog_system_configure(void){
 SceCommonDialogConfigParam config;
 sceCommonDialogConfigParamInit(&config);
 int language=-1,button=-1;
 int language_rc=sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG,&language);
 int button_rc=sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON,&button);
 if(language_rc>=0&&language>=0&&language<=(int)SCE_SYSTEM_PARAM_LANG_TURKISH)
  config.language=(SceSystemParamLang)language;
 if(button_rc>=0&&(button==SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE||button==SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS))
  config.enterButtonAssign=(SceSystemParamEnterButtonAssign)button;
 /* On read failure leave the SDK's system-default sentinel, never force
  * English, the game's language, or a regional button convention. */
 fprintf(stderr,"SAVE_SYSTEM config language=%u enter_button=%u language_read=%08X button_read=%08X\n",
  (unsigned)config.language,(unsigned)config.enterButtonAssign,(unsigned)language_rc,(unsigned)button_rc);
 return checked("configure",sceCommonDialogSetConfigParam(&config));
}
/* vrw263 (B32): the system dialog reads each slot's icon from iconPath, a 64-byte field. Our
 * host path (ux0:data/sho_native/vfs/ms//PSP/SAVEDATA/<folder>/ICON0.PNG) does not fit it, so iconPath stayed empty
 * and the dialog drew its default icon (vrw263 log: src_len=72). Now a copy of the game's ICON0.PNG in savedata0:.
 * vrw264: savedata0: is read-only to sceIo (vrw263 SAVE_ICON write failed, no permission), files go in through
 * sceAppUtilSaveDataDataSave; the slot's metadata is set first, the icon file written after it. SAVE_ICON: one line a
 * slot when the dialog opens (source path length, bytes read, the save's result, path given). */
static unsigned char icon_buf[256u*1024u];
static int slot_icon_read(unsigned i,const char *src,char *out,size_t cap){
 out[0]=0;
 if(!src[0])return -1;
#ifdef SHO_SAVEDATA_VITA_TEST
 (void)i;if(strlen(src)<cap)strcpy(out,src);
 return -1;
#else
 int n=-1;
 SceUID f=sceIoOpen(src,SCE_O_RDONLY,0);
 if(f>=0){n=sceIoRead(f,icon_buf,sizeof icon_buf);sceIoClose(f);}else n=f;
 if(n>0&&n<(int)sizeof icon_buf)snprintf(out,cap,"savedata0:sho_icon%02u.png",i);
 else fprintf(stderr,"SAVE_ICON slot=%u src_len=%u read=%d path=none\n",i,(unsigned)strlen(src),n);
 return out[0]?n:-1;
#endif
}
static int slot_icon_write(unsigned i,int n,const char *path,size_t src_len){
#ifdef SHO_SAVEDATA_VITA_TEST
 (void)i;(void)n;(void)path;(void)src_len;return 0;
#else
 SceAppUtilSaveDataFileSlot fs;memset(&fs,0,sizeof fs);fs.id=i;fs.slotParam=NULL;
 SceAppUtilSaveDataFile file;memset(&file,0,sizeof file);
 file.filePath=path+10;   /* the path inside savedata0: */
 file.buf=icon_buf;file.bufSize=(SceSize)n;file.offset=0;file.mode=SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE;
 SceSize need=0;
 const int rc=sceAppUtilSaveDataDataSave(&fs,&file,1,NULL,&need);
 fprintf(stderr,"SAVE_ICON slot=%u src_len=%u read=%d save=%08X need_kb=%u path=%s\n",i,(unsigned)src_len,n,(unsigned)rc,(unsigned)need,rc<0?"none":path);
 return rc;
#endif
}
static int loading(unsigned mode){return mode==0||mode==2||mode==4||mode==16||mode==18;}
static int saving(unsigned mode){return mode==1||mode==3||mode==5||mode==17||mode==19;}
static int mirror_slots(const psp_savedata_view *v){
 /* Native metadata in savedata0: is a presentation mirror. The real game
  * payload stays under ms0:/PSP/SAVEDATA, owned by the HLE. IDs are local
  * to this request; regenerate for filtered LOAD lists as well. */
 memset(slots,0,sizeof slots);memset(empty,0,sizeof empty);
 for(int i=0;i<v->count;i++){
  const psp_savedata_slot *s=&v->slots[i];slots[i].id=(unsigned)i;
  sho_save_text_utf8(empty_title[i],sizeof empty_title[i],s->title[0]?s->title:s->name);
  empty[i].title=(void*)empty_title[i];slots[i].emptyParam=&empty[i];
  if(s->exists){
   SceAppUtilSaveDataSlotParam metadata={0};metadata.status=1;
   sho_save_text_utf8(metadata.title,sizeof metadata.title,v->title);
   sho_save_text_utf8(metadata.subTitle,sizeof metadata.subTitle,s->title);
   sho_save_text_utf8(metadata.detail,sizeof metadata.detail,s->detail);metadata.sizeKB=(unsigned)((s->bytes+1023u)/1024u);
   const int icon_n=slot_icon_read((unsigned)i,s->icon_path,metadata.iconPath,sizeof metadata.iconPath);   /* vrw263/264 (B32) */
   int rc=sceAppUtilSaveDataSlotSetParam((unsigned)i,&metadata,NULL);
   if((unsigned)rc==0x80100641u)rc=sceAppUtilSaveDataSlotCreate((unsigned)i,&metadata,NULL);
   if(checked("slot_metadata",rc))return -1;
   if(icon_n>0&&slot_icon_write((unsigned)i,icon_n,metadata.iconPath,strlen(s->icon_path))<0){   /* no icon file: no path, as before */
    metadata.iconPath[0]=0;(void)sceAppUtilSaveDataSlotSetParam((unsigned)i,&metadata,NULL);
   }
  }else{
   int rc=sceAppUtilSaveDataSlotDelete((unsigned)i,NULL);
   if((unsigned)rc!=0x80100641u&&checked("empty_slot_metadata",rc))return -1;
  }
 }
 return 0;
}
static void parameters(const psp_savedata_view *v){
 memset(&param,0,sizeof param);memset(&list,0,sizeof list);
 memset(&message,0,sizeof message);memset(&error_message,0,sizeof error_message);
 param.sdkVersion=PSP2_SDK_VERSION;_sceCommonDialogSetMagicNumber(&param.commonParam);
 param.dispType=loading(v->mode)?2:saving(v->mode)?1:3;
 if(v->stage==PSP_SAVEDATA_LIST&&v->count){
  param.mode=2;param.listParam=&list;list.slotList=slots;list.slotListSize=(unsigned)v->count;
  list.focusPos=8;list.focusId=(unsigned)v->selected;
  snprintf(list_title,sizeof list_title,"%s",v->title);list.listTitle=list_title;
 }else if(v->stage==PSP_SAVEDATA_ERROR){
  /* USER_MSG is also firmware UI. Do not reinterpret PSP errors as Vita
   * error numbers; show the HLE's actual storage error text. */
  param.mode=3;param.userMsgParam=&error_message;error_message.buttonType=0;
  snprintf(error_text,sizeof error_text,"%s",v->message);error_message.msg=error_text;
  if(v->selected>=0&&v->selected<v->count)error_message.targetSlot=slots[v->selected];
 }else{
  param.mode=4;param.sysMsgParam=&message;
  message.sysMsgType=v->stage==PSP_SAVEDATA_DONE?6:
   v->stage==PSP_SAVEDATA_CONFIRM?(saving(v->mode)?3:2):1;
  if(v->selected>=0&&v->selected<v->count)message.targetSlot=slots[v->selected];
 }
}
int save_dialog_system_open(void){return opened;}
static int close_step(void){
 if(!closing){
  int rc;
  if(sceSaveDataDialogGetSubStatus()==SCE_COMMON_DIALOG_STATUS_FINISHED){
   ShoSaveDialogFinish finish={0};rc=sceSaveDataDialogFinish(&finish);
  }else rc=sceSaveDataDialogAbort();
  if(checked("finish_or_abort",rc))return -1;
  closing=1;
 }
 if(sceSaveDataDialogGetStatus()!=SCE_COMMON_DIALOG_STATUS_FINISHED)return 0;
 if(checked("term",sceSaveDataDialogTerm()))return -1;
 opened=closing=consumed=0;pending_accept=-1;return 0;
}
int save_dialog_system_step(const psp_savedata_view *v){
 if(opened&&(closing||!v->active||v->session!=session))return close_step();
 if(!v->active)return 0;
 if(!opened){
  /* Refresh after returning from system settings or a suspend/resume. */
  if(save_dialog_system_configure())return -1;
  if(v->count<0||v->count>PSP_SAVEDATA_MAX_SLOTS)return -1;
  uint64_t at=psp_os_mono_ns();int rc=mirror_slots(v);
  fprintf(stderr,"SAVE_TIME slot_metadata_us=%llu slots=%d\n",(unsigned long long)((psp_os_mono_ns()-at)/1000u),v->count);
  if(rc)return -1;
  parameters(v);
  at=psp_os_mono_ns();rc=sceSaveDataDialogInit(&param);
  fprintf(stderr,"SAVE_TIME firmware_init_us=%llu rc=%08X\n",(unsigned long long)((psp_os_mono_ns()-at)/1000u),(unsigned)rc);
  if(checked("init",rc))return -1;
  opened=1;closing=consumed=0;pending_accept=-1;session=v->session;revision=v->revision;stage=v->stage;
  return 0;
 }
 /* SELECT and ACCEPT must use separate HLE revisions. */
 if(pending_accept>=0){
  if(v->revision==revision)return 0;
  if(v->stage!=PSP_SAVEDATA_LIST||v->selected!=pending_accept)return -1;
  pending_accept=-1;revision=v->revision;
  return psp_savedata_respond(v->session,v->revision,PSP_SAVEDATA_ACCEPT,0)?0:-1;
 }
 if(consumed){
  if(v->revision==revision)return 0;
  parameters(v);
  if(checked("continue",sceSaveDataDialogContinue(&param)))return -1;
  revision=v->revision;stage=v->stage;consumed=0;return 0;
 }
 if(sceSaveDataDialogGetSubStatus()!=SCE_COMMON_DIALOG_STATUS_FINISHED)return 0;
 ShoSaveDialogResult result={0};
 if(checked("result",sceSaveDataDialogGetResult(&result)))return -1;
 if(v->revision!=revision)return -1;
 int action=PSP_SAVEDATA_CANCEL,index=0;
 if(result.result==SCE_COMMON_DIALOG_RESULT_OK){
  if(stage==PSP_SAVEDATA_LIST){
   if(result.slotId<0||result.slotId>=v->count)return -1;
   action=PSP_SAVEDATA_SELECT;index=result.slotId;pending_accept=index;
  }else if(stage!=PSP_SAVEDATA_CONFIRM||result.buttonId==1)action=PSP_SAVEDATA_ACCEPT;
 }
 if(!psp_savedata_respond(v->session,v->revision,action,index))return -1;
 consumed=1;return 0;
}
