#ifndef SHO_BACKEND_DIAG15_H
#define SHO_BACKEND_DIAG15_H
#include <stdint.h>
#include <string.h>
enum {B15_TEXTURE,B15_END,B15_SUBMIT,B15_UPLOAD,B15_IMPORT,B15_STENCIL_COLOUR,
 B15_MODEL,B15_ISSUE,B15_DEPENDENCY,B15_STENCIL_PREP,B15_MATERIAL,B15_STATE,
 B15_UNIFORMS,B15_BIND,B15_DRAW,B15_STENCIL_NOTE,B15_STAGES};
#define B15_GROUPS 16
typedef struct {uint32_t target,model;uint64_t packets,vertices;} sho_backend15_group;
typedef struct {
 uint64_t ns[B15_STAGES],calls[B15_STAGES],upload_bytes,overflow,errors;
 unsigned used;sho_backend15_group groups[B15_GROUPS];
} sho_backend15_sample;
static inline void sho_backend15_group_add(sho_backend15_sample *s,uint32_t target,unsigned model,uint64_t packets,uint64_t vertices){
 unsigned i;for(i=0;i<s->used;i++)if(s->groups[i].target==target&&s->groups[i].model==model)break;
 if(i==s->used){if(i==B15_GROUPS){s->overflow+=packets;return;}s->used++;s->groups[i].target=target;s->groups[i].model=model;}
 s->groups[i].packets+=packets;s->groups[i].vertices+=vertices;
}
static inline void sho_backend15_add(sho_backend15_sample *dst,const sho_backend15_sample *src){
 for(unsigned k=0;k<B15_STAGES;k++){dst->ns[k]+=src->ns[k];dst->calls[k]+=src->calls[k];}
 dst->upload_bytes+=src->upload_bytes;dst->overflow+=src->overflow;dst->errors+=src->errors;
 for(unsigned i=0;i<src->used;i++)sho_backend15_group_add(dst,src->groups[i].target,src->groups[i].model,src->groups[i].packets,src->groups[i].vertices);
}
#ifdef SHO_BACKEND_DIAG15
void sho_backend15_begin(void);
void sho_backend15_end(sho_backend15_sample *out);
#endif
#endif
