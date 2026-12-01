/* player_mc2 internals: game globals and the helpers shared by pmc2_core.c / pmc2_tick.c. */
#ifndef PMC2_INT_H
#define PMC2_INT_H
#include <stdint.h>

/* message handle globals (each holds the message object; REA registration names) */
#define G_MSG_NONE      0x08D8ACC0u
#define G_MSG_TICK      0x08D8AC88u   /* iMsgRunningTick */
#define G_MSG_PAUSED    0x08D8ADD8u   /* iMsgPausedTick */
#define G_MSG_POST      0x08D8B0D8u   /* iMsgRunningPostTick */
#define G_MSG_GETPLAYER 0x08D8ACC8u   /* GetPlayer */
#define G_MSG_IGC       0x08D8B2D0u   /* IGCActive */
#define G_MSG_LUB       0x08D8B1D0u   /* heartbeat, first beat */
#define G_MSG_DUB       0x08D8B1D8u   /* heartbeat, second beat */
#define G_MSG_LIGHT_ON  0x08D8B1B8u   /* flashlight on */
#define G_MSG_LIGHT_OFF 0x08D8B1C0u
#define G_MSG_LIGHT_SND_ON  0x08D8AEF0u
#define G_MSG_LIGHT_SND_OFF 0x08D8AEF8u
#define G_MSG_NEXT_WEAPON   0x08D8B190u
#define G_MSG_PREV_WEAPON   0x08D8B198u
#define G_MSG_SWAP_WEAPON   0x08D8B1A0u
#define VT_PLAYER 0x08CFBA00u
/* other globals */
#define G_CTYPE      0x089E5CA1u
#define G_STATS      0x08D8AD18u   /* play statistics, floats (08884B64) */
#define G_LEVEL      0x089EF088u
#define G_GAME       0x089EFEB0u   /* game / action map */
#define G_INV        0x089EF6E0u
#define G_POI        0x089EF660u
#define G_CAMDIR     0x089EE3A8u
#define G_UPDATE     0x08D8BF40u   /* sUpdateData (088DB798): +0xC camera, +0x14 player */
#define G_STRUGGLE   0x08D8ACD8u
#define G_LIGHT_A    0x089EE8E8u
#define G_LIGHT_B    0x089EE8E9u
#define G_SHAKES     0x089EED20u
#define G_NOISE_LVL  0x089EED0Cu
#define G_NOISE_OBJ  0x089F561Cu
#define G_NOISE_BOOST 0x089F54F4u
#define G_IGC_ONCE   0x08D06340u
#define G_IGC        0x08D06344u
#define G_INVERT     0x089EF416u   /* 088858B0 */
#define G_SWITCH_LOCK 0x089EEA18u
#define G_RECOVER    0x08D8AD04u   /* 08833738 writes the recovery scale here */
#define G_DIFF_ON    0x08D8ACECu
#define G_DIFF_A     0x08D8ACE8u
#define G_DIFF_B     0x08D8AD14u
#define G_DIFF_RATE  0x08D8ACFCu
#define G_ATOMIC_WORLD 0x08CF8284u /* RpAtomic plugin offset of the world link (08964C10) */

int pmc2_strnicmp_gh(uint32_t g, const char *h, int n);
uint32_t pmc2_hash_h(const char *s, int n);
int32_t pmc2_clip_index(uint32_t C, const char *name);
uint32_t pmc2_clip_anim(uint32_t C, int32_t i);
int pmc2_graph_get(uint32_t slot);
uint32_t pmc2_graph_state_name(uint32_t g);
void pmc2_graph_state_tuning(uint32_t g, uint32_t state, float out[3]);
float pmc2_layer_time(uint32_t C);
float pmc2_upper_time(uint32_t C);
int pmc2_vt_busy(uint32_t C);
float pmc2_vt_recover_rate(uint32_t C);
void pmc2_char_grab_side(uint32_t chr, int held);
void pmc2_life_next(uint32_t C);
uint32_t pmc2_camera(void);
float pmc2_stat(uint32_t i);
void pmc2_stat_set(uint32_t i, float v);
void pmc2_noise_colour(uint32_t c);
void pmc2_snd_play(uint32_t emitter, uint32_t sound, uint32_t pos);
void pmc2_snd_follow(uint32_t emitter, uint32_t sound, uint32_t pos);
void pmc2_snd_stop(uint32_t emitter, uint32_t sound);
void pmc2_snd_volume(uint32_t emitter, uint32_t sound, float v);
uint32_t pmc2_inv_pending(uint32_t inv);
int pmc2_inv_has_ammo(uint32_t inv, uint32_t item);
int pmc2_state_is(uint32_t C, const char *name);
void pmc2_object_detach(uint32_t obj);
void pmc2_weapon_visible(uint32_t W, int on);
void pmc2_interp_copy(uint32_t dst, uint32_t src);
uint32_t pmc2_query(uint32_t handle);   /* msgbus sho_msg_query, data 0 in, the answer word out */
void pmc2_post(uint32_t handle);        /* msgbus sho_msg_send(handle, 0) */
#endif
