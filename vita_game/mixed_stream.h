#ifndef SHO_MIXED_STREAM_H
#define SHO_MIXED_STREAM_H
#include "model_math.h"
#include <string.h>
/* Same 13-float layout for both paths, selected BEFORE interpolation.
 * tag +1: model xyz, normal xyz; tag -1: screen xyz, fog/1W/q.
 * Attributes crossing triangles remain unchanged; never mix paths within
 * one triangle. CPU clipping retains exact colour, fog and projective UV. */
static void sho_mixed_model(float out[13],const psp_model_vertex *v){
 memcpy(out,v->pos,12);for(int k=0;k<4;k++)out[3+k]=((v->rgba>>(8*k))&255)/255.f;
 out[7]=v->u;out[8]=v->v;memcpy(out+9,v->nrm,12);out[12]=1;
}
static void sho_mixed_screen(float out[13],const psp_vertex *v){
 out[0]=v->precise?v->precise_x:v->x/16.f;out[1]=v->precise?v->precise_y:v->y/16.f;out[2]=v->z/65535.f;
 for(int k=0;k<4;k++)out[3+k]=((v->rgba>>(8*k))&255)/255.f;
 out[7]=v->u;out[8]=v->v;out[9]=v->fog/255.f;out[10]=v->inv_w;out[11]=v->tex_q;out[12]=-1;
}
typedef struct {float x0,y0,x1,y1;} sho_mixed_bounds;
static sho_mixed_bounds sho_mixed_empty(void){return (sho_mixed_bounds){INFINITY,INFINITY,-INFINITY,-INFINITY};}
static void sho_mixed_bound(sho_mixed_bounds *b,float x,float y){
 if(x<b->x0)b->x0=x;if(x>b->x1)b->x1=x;if(y<b->y0)b->y0=y;if(y>b->y1)b->y1=y;
}
#endif
