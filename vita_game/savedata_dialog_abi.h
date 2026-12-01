/* Missing VitaSDK savedata-dialog declarations. Only ABI declarations, no
 * emulator implementation. Layout cross-checked against the public ABI at
 * Vita3K/vita3k/dialog/include/dialog/types.h and VitaSDK SceCommonDialog.yml.
 * Keep SDK AppUtil/CommonDialog types, including their ARM size assertions. */
#ifndef SHO_SAVEDATA_DIALOG_ABI_H
#define SHO_SAVEDATA_DIALOG_ABI_H
#ifdef SHO_SAVEDATA_VITA_TEST
#include "tests/savedata_vita_platform_test.h"
#else
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#endif
#include <stddef.h>
typedef struct {
 const SceAppUtilSaveDataSlot *slotList;
 unsigned slotListSize; int focusPos; unsigned focusId;
 const char *listTitle; int itemStyle; char reserved[28];
} ShoSaveDialogList;
typedef struct {
 int sysMsgType,value; SceAppUtilSaveDataSlot targetSlot; char reserved[32];
} ShoSaveDialogMessage;
typedef struct {
 int buttonType; const char *msg;
 SceAppUtilSaveDataSlot targetSlot; char reserved[32];
} ShoSaveDialogUserMessage;
typedef struct {
 unsigned sdkVersion; SceCommonDialogParam commonParam;
 int mode,dispType; void *fixedParam; ShoSaveDialogList *listParam;
 ShoSaveDialogUserMessage *userMsgParam; ShoSaveDialogMessage *sysMsgParam;
 void *errorCodeParam,*progressBarParam,*slotConfParam;
 int flag; void *userdata; char reserved[32];
} ShoSaveDialogParam;
typedef struct {int flag; char reserved[36];} ShoSaveDialogFinish;
typedef struct {
 int mode,result,buttonId,slotId; void *slotInfo,*userdata; char reserved[32];
} ShoSaveDialogResult;
#ifndef SHO_SAVEDATA_VITA_TEST
_Static_assert(sizeof(ShoSaveDialogList)==0x34,"savedata list ABI");
_Static_assert(sizeof(ShoSaveDialogMessage)==0x38,"savedata message ABI");
_Static_assert(sizeof(ShoSaveDialogUserMessage)==0x38,"savedata user message ABI");
_Static_assert(sizeof(ShoSaveDialogParam)==0x9c,"savedata init ABI");
_Static_assert(offsetof(ShoSaveDialogParam,listParam)==0x5c,"savedata list offset");
_Static_assert(sizeof(ShoSaveDialogResult)==0x38,"savedata result ABI");
_Static_assert(sizeof(ShoSaveDialogFinish)==0x28,"savedata finish ABI");
#endif
int sceSaveDataDialogInit(const ShoSaveDialogParam *);
int sceSaveDataDialogContinue(const ShoSaveDialogParam *);
int sceSaveDataDialogGetStatus(void);
int sceSaveDataDialogGetSubStatus(void);
int sceSaveDataDialogGetResult(ShoSaveDialogResult *);
int sceSaveDataDialogFinish(const ShoSaveDialogFinish *);
int sceSaveDataDialogAbort(void);
int sceSaveDataDialogTerm(void);
#endif
