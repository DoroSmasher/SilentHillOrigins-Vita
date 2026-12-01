/* Calibrate the upstream ordinal model against completed hardware work.
 * No guessed zero seed, foreign PID, frame transition or wrap is admitted. */
#ifndef SHO_PROFILE22_IDENTITY_H
#define SHO_PROFILE22_IDENTITY_H
#include <stdint.h>
typedef struct {uint32_t pid,frame,scene;int valid;} sho22_work;
typedef struct {uint32_t pid,frame,next_scene;int valid;} sho22_seed;
static inline sho22_seed sho22_calibrate(sho22_work a,sho22_work b,uint32_t passes,uint32_t pid){
 sho22_seed out={0};
 if(!a.valid||!b.valid||!pid||a.pid!=pid||b.pid!=pid||!passes||
    a.frame!=b.frame||b.frame>0xffffffu||a.scene>=0xfffffffeu||
    passes>0xfffffffeu-a.scene||a.scene+passes!=b.scene||b.scene>=0xfffffffeu)return out;
 return (sho22_seed){pid,b.frame,b.scene+1,1};
}
static inline int sho22_end_matches(sho22_seed seed,sho22_work end,uint32_t passes){
 return seed.valid&&end.valid&&passes&&end.pid==seed.pid&&end.frame==seed.frame&&
        passes<=0xffffffffu-seed.next_scene&&end.scene==seed.next_scene+passes-1;
}
#endif
