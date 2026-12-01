#ifndef SHO_GE_PACKETS_H
#define SHO_GE_PACKETS_H
#include <psprecomp/render.h>
#include <string.h>

/* Guest execution is serialized. This collector lives only inside the
 * emission part of a decoded batch; drain before the next guest-memory read.
 * Clipping, culling, strip winding and flat-colour decisions stay in GE. */
typedef void (*sho_ge_draw_fn)(int,const psp_vertex *,int);
typedef struct {
 psp_vertex vertices[768];
 unsigned count;
 sho_ge_draw_fn draw;
 int active;
} sho_ge_packets;
static inline void sho_ge_packets_flush(sho_ge_packets *p){
 if(p->count){p->draw(PSP_PRIM_TRIANGLES,p->vertices,(int)p->count);p->count=0;}
}
static inline void sho_ge_packets_begin(sho_ge_packets *p,sho_ge_draw_fn draw){
 p->draw=draw;p->count=0;p->active=1;
}
static inline void sho_ge_packets_triangle(sho_ge_packets *p,sho_ge_draw_fn draw,
                                          const psp_vertex v[3]){
 if(!p->active){draw(PSP_PRIM_TRIANGLES,v,3);return;}
 if(p->count+3>sizeof p->vertices/sizeof *p->vertices)sho_ge_packets_flush(p);
 memcpy(p->vertices+p->count,v,3*sizeof *v);p->count+=3;
}
static inline void sho_ge_packets_end(sho_ge_packets *p){
 sho_ge_packets_flush(p);p->active=0;p->draw=NULL;
}
#endif
