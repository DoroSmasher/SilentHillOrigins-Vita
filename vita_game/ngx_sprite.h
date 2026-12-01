/* Projected endpoint pairs -> native triangle input. No scene selection. */
#ifndef SHO_NGX_SPRITE_H
#define SHO_NGX_SPRITE_H
#include <math.h>
#include <string.h>
static inline void sho_ngx_sprite_quad(float *quad,const float a[6],const float b[6]){
    const int transpose=(floorf(b[3]*16.0f+0.5f)<floorf(a[3]*16.0f+0.5f))!=
                        (floorf(b[4]*16.0f+0.5f)<floorf(a[4]*16.0f+0.5f));
    for(unsigned j=0;j<4;j++){
        float *v=quad+j*6;
        v[0]=(transpose?(j&2):(j&1))?b[0]:a[0];
        v[1]=(transpose?(j&1):(j&2))?b[1]:a[1];
        memcpy(v+2,b+2,sizeof(float));
        v[3]=(j&1)?b[3]:a[3];v[4]=(j&2)?b[4]:a[4];v[5]=a[5];
    }
}
#endif
