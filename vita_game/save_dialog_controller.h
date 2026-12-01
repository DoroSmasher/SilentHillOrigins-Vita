#ifndef SHO_SAVE_DIALOG_CONTROLLER_H
#define SHO_SAVE_DIALOG_CONTROLLER_H
#include <psprecomp/savedata.h>
/* One native UI thread; firmware owns all controls and drawing. */
int save_dialog_system_step(const psp_savedata_view *view);
int save_dialog_system_open(void);
int save_dialog_system_configure(void);
#endif
