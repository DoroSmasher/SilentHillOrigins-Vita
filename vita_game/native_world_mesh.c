#include "native_world_gxm.h"
#include <math.h>
#include <stdint.h>
static uint64_t key(const native_world_mesh *m){
 uint64_t k=UINT64_C(0xcbf29ce484222325);
 const uint64_t values[7]={(uintptr_t)m->vertices,m->vertex_bytes,(uintptr_t)m->indices,m->index_bytes,m->vertex_count,m->index_count,m->skinned};
 for(unsigned j=0;j<7;j++){k^=values[j];k*=UINT64_C(0x100000001b3);}
 return k?k:1;
}
int native_world_mesh_prepare(native_world_mesh *m){
 if(!m)return NATIVE_FOG_BAD_INPUT;m->preparation_key=0;m->required_bones=0;
 if(!m->vertices||!m->indices||!m->vertex_count||m->vertex_count>65536||!m->index_count||m->index_count%3||
    m->vertex_count>m->vertex_bytes/sizeof *m->vertices||m->index_count>m->index_bytes/sizeof *m->indices)return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<m->index_count;i++)if(m->indices[i]>=m->vertex_count)return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<m->vertex_count;i++){
  const native_world_vertex *v=m->vertices+i;
  for(unsigned j=0;j<3;j++)if(!isfinite(v->position[j]))return NATIVE_FOG_BAD_INPUT;
  for(unsigned j=0;j<3;j++)if(!isfinite(v->normal[j]))return NATIVE_FOG_BAD_INPUT;
  for(unsigned j=0;j<2;j++)if(!isfinite(v->uv[j]))return NATIVE_FOG_BAD_INPUT;
  float sum=0;
  for(unsigned j=0;j<4;j++){
   if(!isfinite(v->colour[j])||v->colour[j]<0||v->colour[j]>1)return NATIVE_FOG_BAD_INPUT;
  }
  for(unsigned j=0;j<8;j++){
    if(!isfinite(v->weights[j])||v->weights[j]<0||v->weights[j]>1||!isfinite(v->bones[j])||v->bones[j]<0||v->bones[j]>=NATIVE_SCENE_BONES||floorf(v->bones[j])!=v->bones[j])return NATIVE_FOG_BAD_INPUT;
    if(!m->skinned){if(v->weights[j]!=0||v->bones[j]!=0)return NATIVE_FOG_BAD_INPUT;}
    else{unsigned n=(unsigned)v->bones[j]+1;if(n>m->required_bones)m->required_bones=n;sum+=v->weights[j];}
  }
  if(m->skinned&&fabsf(sum-1)>.001f)return NATIVE_FOG_BAD_INPUT;
 }
 /* Run once on CPU-owned immutable asset bytes, before GPU upload/publication.
    The registry lease prevents replacement; draw never rereads CDRAM vertices. */
 m->preparation_key=key(m);return 0;
}
int native_world_mesh_prepared(const native_world_mesh *m,unsigned bones){
 return m&&m->preparation_key&&m->preparation_key==key(m)&&(!m->skinned||(bones>=m->required_bones&&bones<=NATIVE_SCENE_BONES));
}
