/* Protect the SDK's process-wide scene state, without forcing a game scene
 * to end or adding GPU Finish. Enter/leave need not run on the same thread. */
#include "save_dialog_scene_guard.h"
#include <psprecomp/os.h>
#include <assert.h>
static psp_os_mutex lock=PSP_OS_MUTEX_INIT;
static psp_os_cond changed=PSP_OS_COND_INIT;
static unsigned game_scenes,ui_waiters,ui_active;
void save_dialog_scene_enter(void){
 psp_os_lock(&lock);
 while(ui_active||ui_waiters)psp_os_cond_wait(&changed,&lock);
 game_scenes++;psp_os_unlock(&lock);
}
void save_dialog_scene_leave(void){
 psp_os_lock(&lock);assert(game_scenes);game_scenes--;
 psp_os_cond_broadcast(&changed);psp_os_unlock(&lock);
}
void save_dialog_gpu_enter(void){
 psp_os_lock(&lock);ui_waiters++;
 while(game_scenes||ui_active)psp_os_cond_wait(&changed,&lock);
 ui_waiters--;ui_active=1;psp_os_unlock(&lock);
}
void save_dialog_gpu_leave(void){
 psp_os_lock(&lock);assert(ui_active);ui_active=0;
 psp_os_cond_broadcast(&changed);psp_os_unlock(&lock);
}
