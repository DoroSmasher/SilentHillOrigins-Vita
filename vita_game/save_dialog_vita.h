#ifndef SHO_SAVE_DIALOG_VITA_H
#define SHO_SAVE_DIALOG_VITA_H
#include <stdint.h>
#ifdef SHO_NATIVE_SAVEDATA
int game_savedata_init(void);
int game_savedata_input_blocked(uint32_t buttons);
int game_savedata_sync_storage(void);
#else
static inline int game_savedata_init(void){return 0;}
static inline int game_savedata_input_blocked(uint32_t buttons){(void)buttons;return 0;}
#endif
#endif
