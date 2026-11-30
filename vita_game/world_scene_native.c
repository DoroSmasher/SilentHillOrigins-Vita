/* Fable s3 (2026-11-02): the world scene as a Vita subsystem.
 *
 * The game's world render was a RenderWare walk over guest structures every
 * frame: each moved object (~50 a frame) freed and re-allocated its sector
 * ties (08963DD8 -> 08963D88 + 08964C24), and every scene pass walked the
 * camera's sectors, each sector's guest tie list, tested each object against
 * the frustum and pushed it onto eight guest group lists (089655D0 ->
 * 08964A6C -> 0896554C -> 08965438), which 08965B9C then walked again.
 *
 * Here the scene lives in host memory:
 *   - per world, the split tree imported once (plain nodes: axis, the two
 *     overlap values, children) and its leaves (sectors) with host lists of
 *     the objects that touch them;
 *   - per object (atomic), its world and the leaves it touches;
 *   - per pass, eight host group arrays.
 * An object that moves asks the host tree for its leaves; only when that set
 * changes are the game's tie records rewritten (the lighting code 0896E3E0
 * reads them: they stay the output contract, not the working state). A scene
 * pass reads the camera's visible-sector array and frustum planes once, then
 * runs over host lists only; the group pass runs over the host arrays.
 *
 * Boundary (replaced guest entries, the rest of their subtrees no longer run):
 *   089655D0 scene pass (camera, flags)        08965B9C group draw (mask, mode, cb)
 *   08962B78 plain world render (camera)       08963DD8 object sync callback
 *   08964C24 link object into leaves           08963D88 unlink all ties of an object
 *   08963D08 unlink one tie                    08962BB8 world destroy (mirror drop)
 * No longer entered (counted): 08964A6C 0896554C 08965438 08962324 08962270.
 * Guest calls that stay, each a boundary into another subsystem: the object
 * render callbacks (atomic+0x48, 0895A32C, the pass callback), the sector
 * geometry renderer 089621B8 (only for sectors that have polygons), the
 * RenderWare free list for tie records, the original object sync callback and
 * the GU state call 08982928 of flag 1.
 *
 * Runtime switch: ux0:data/sho_native/world_scene.txt containing 0 runs the
 * previous code (generated walk + P75 linking) for an A/B in one build; it is
 * read once, at the first call, before any tie exists. */
#include "a2_host.h"
#include "split/sp_time.h"   /* vrw188n */
#include <stdio.h>
#include <stdlib.h>
#include "claude_pool.h"
#include "split/scene_packet.h"   /* core split P3/P4 (2026-11-20) */
#include "split/scene_world.h"
#include "split/scene_objects.h"
#ifndef SHO_NRW_OFF
#include "nrw.h"   /* NRW: the walk's frame seam and PERF NRW_OLD world_scene */
#endif

/* fix mask (street, 2026-11-05). 08880008 redraws the world into the fog mask
 * (089655D0(cam,0x83), 08965B9C(0xd,3,0)) only for ngx to swallow every record
 * (ngx_vfog_record); ~200 of ~430 records a frame. Both calls are found by
 * return address, and only when the native mask runs (fog_mask_native).
 * 1: the pass is not walked. 0: it runs, and ngu.c records nothing of it
 * (SHO_FIX_MASK_DRAW_SKIP); set 0 to fall back to that step.
 * What the pass leaves, from REA 08880008 and the code below:
 *  - CLEAR: 0897ECBC before the pass; it stays and opens ngx's pass.
 *  - 089655D0 flag 1 ends on sceGuTexFunc(0,1) (08982928; "GU status" below):
 *    kept. The range cursor of flag 0x80 and FLAGS end as they began.
 *  - THE TRANSPARENT LIST: 088E0E88 empties 089F5444 right before the pass,
 *    and objects whose render callback is 088E0400 add themselves in the group
 *    walk; 088E1034 (08880230) draws that list. So the walk stays for every
 *    object not on the default pipe 0895A32C.
 *  - last mesh's material, matrix, texture: left by any mesh, none is relied
 *    on; mesh end sets lighting off and texturing from 08D8B3FC either way, and
 *    the RW state caches stay in step with the GU as neither one moves. */
#define SHO_FIX_MASK_PASS_SKIP 1
#define WS_MASK_PASS_SITE 0x08880130u    /* return address of 089655D0(cam,0x83) in 08880008 */
#define WS_MASK_GROUP_SITE 0x08880140u   /* return address of 08965B9C(0xd,3,0) */
void ngu_mask_redraw(int on);            /* ngu.c: draws of this scope are not recorded */
extern uint64_t ngu_mask_draws_skipped;
int sho_flash293_fog_mask_native(void);

#define WS_ENGINE 0x08CF8634u     /* engine: +0 camera, +4 world, +8 u16 camera frame, vtable */
#define WS_CAMERA_EXT 0x08CF8278u  /* camera plugin offset: sectors, capacity, count, world */
#define WS_OBJECT_EXT 0x08CF827Cu  /* object plugin offset: world, original sync */
#define WS_TIE_LIST 0x08D7B09Cu    /* offset of the tie free list in the engine */
#define WS_FLAGS 0x08CF8298u       /* scene pass flags, read by the object renderers */
#define WS_FRUSTUM_STATS 0x08CF8608u
#define WS_SECTOR_RENDER 0x089621B8u
#define WS_GU_STATUS 0x08982928u
#define WS_OBJECT_PIPE 0x0895A32Cu

/* the previous implementations, kept for the runtime A/B (prepare_world_scene.py) */
void sho_ws_prev_089655D0(void);void sho_ws_prev_08965B9C(void);void sho_ws_prev_08962B78(void);
void sho_ws_prev_08963DD8(void);void sho_ws_prev_08964C24(void);void sho_ws_prev_08963D88(void);
void sho_ws_prev_08963D08(void);void sho_ws_prev_08962BB8(void);
uint32_t sho_world_link_world_sphere(uint32_t object);   /* world_link_native.c (0895AB4C) */

unsigned sho_ws_old_calls[5];   /* 08964A6C 0896554C 08965438 08962324 08962270 */

/* ---- guest boundary calls --------------------------------------------- */
static uint32_t ws_call(uint32_t fn,uint32_t a0,uint32_t a1,uint32_t a2){
 const uint32_t ra=r_ra;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;const uint32_t owner=sho_prof_fn;
#endif
 r_a0=a0;r_a1=a1;r_a2=a2;r_ra=0;psp_dispatch(fn);r_ra=ra;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return r_v0;
}
static inline uint16_t ws_half(uint32_t a){return *(uint16_t*)a2_span(a,2);}
static inline uint8_t ws_byte(uint32_t a){return *(uint8_t*)a2_span(a,1);}

/* ---- small host containers -------------------------------------------- */
typedef struct {uint32_t *key,*value;unsigned cap,count;} ws_map;   /* open addressing, key 0 = free */
static unsigned ws_hash(uint32_t k,unsigned cap){k^=k>>15;k*=0x2c1b3c6du;k^=k>>12;return k&(cap-1u);}
static void ws_map_put(ws_map *m,uint32_t k,uint32_t v);
static void ws_map_grow(ws_map *m){
 const unsigned old=m->cap;uint32_t *ok=m->key,*ov=m->value;
 m->cap=old?old*2u:1024u;m->key=calloc(m->cap,4);m->value=calloc(m->cap,4);m->count=0;
 if(!m->key||!m->value)psp_unimplemented(0x089655d0u,"world scene: out of host memory");
 for(unsigned i=0;i<old;i++)if(ok[i])ws_map_put(m,ok[i],ov[i]);
 free(ok);free(ov);
}
static void ws_map_put(ws_map *m,uint32_t k,uint32_t v){
 if((m->count+1u)*4u>m->cap*3u)ws_map_grow(m);
 unsigned i=ws_hash(k,m->cap);
 while(m->key[i]&&m->key[i]!=k)i=(i+1u)&(m->cap-1u);
 if(!m->key[i]){m->key[i]=k;m->count++;}
 m->value[i]=v;
}
static int ws_map_get(const ws_map *m,uint32_t k,uint32_t *v){
 if(!m->cap)return 0;
 unsigned i=ws_hash(k,m->cap);
 while(m->key[i]){if(m->key[i]==k){*v=m->value[i];return 1;}i=(i+1u)&(m->cap-1u);}
 return 0;
}
static void ws_map_del(ws_map *m,uint32_t k){
 if(!m->cap)return;
 unsigned i=ws_hash(k,m->cap);
 while(m->key[i]&&m->key[i]!=k)i=(i+1u)&(m->cap-1u);
 if(!m->key[i])return;
 m->key[i]=0;m->count--;
 for(unsigned j=(i+1u)&(m->cap-1u);m->key[j];j=(j+1u)&(m->cap-1u)){   /* backward shift */
  const uint32_t k2=m->key[j],v2=m->value[j];m->key[j]=0;m->count--;ws_map_put(m,k2,v2);
 }
}
#define WS_VEC(T,name) typedef struct {T *v;unsigned n,cap;} name
WS_VEC(uint32_t,ws_u32);
static void ws_push(ws_u32 *a,uint32_t x){
 if(a->n==a->cap){a->cap=a->cap?a->cap*2u:8u;a->v=realloc(a->v,a->cap*4u);if(!a->v)psp_unimplemented(0x089655d0u,"world scene: out of host memory");}
 a->v[a->n++]=x;
}
static int ws_erase(ws_u32 *a,uint32_t x){   /* keeps order: lists are draw order */
 for(unsigned i=a->n;i-->0;)if(a->v[i]==x){memmove(a->v+i,a->v+i+1,(a->n-i-1u)*4u);a->n--;return 1;}
 return 0;
}

/* ---- host scene --------------------------------------------------------- */
typedef struct {int32_t axis;float lo,hi;uint32_t left,right;} ws_node;   /* axis<0: leaf, left = sector index */
typedef struct {uint32_t address;uint16_t vertices,polygons;ws_u32 objects;} ws_sector;   /* objects: slot ids, head = last */
#define WS_WORLDS 4
typedef struct {
 uint32_t address,root;
 ws_node *node;unsigned nodes;
 ws_sector *sector;unsigned sectors,with_geometry;
} ws_world;
typedef struct {uint32_t object;int world;ws_u32 sector,tie;uint16_t stamp;uint8_t used;} ws_object;

static ws_world ws_worlds[WS_WORLDS];
static ws_map ws_sector_of;   /* sector address -> world<<16 | sector index */
static ws_map ws_slot_of;     /* object address -> slot */
static ws_object *ws_objects;static unsigned ws_object_count,ws_object_cap;
static ws_u32 ws_free_slots;
static ws_u32 ws_group[8];
static int ws_on=-1;

/* ---- statistics (PERF WORLD_SCENE) -------------------------------------- */
static struct {
 uint64_t passes,group_draws,plain,objects_drawn,sectors,sector_geometry,objects_tested,objects_culled,
  syncs,relinks,kept,ties_new,ties_freed,unlink_all,unlink_one,imports,stray,us,mask_passes,mask_objects;
} ws_st;
static uint64_t ws_last_report;
static void ws_report(void){
 const uint64_t now=sho_pool_us();
 if(!ws_last_report){ws_last_report=now;return;}
 if(now-ws_last_report<10000000u)return;
 unsigned objects=0;for(unsigned i=0;i<ws_object_count;i++)objects+=ws_objects[i].used;
 unsigned sectors=0,geometry=0;for(unsigned w=0;w<WS_WORLDS;w++){sectors+=ws_worlds[w].sectors;geometry+=ws_worlds[w].with_geometry;}
 fprintf(stderr,"PERF WORLD_SCENE on=%d s=%.1f passes=%llu group_draws=%llu plain=%llu drawn=%llu sectors=%llu sector_geometry_calls=%llu tested=%llu culled=%llu syncs=%llu relinks=%llu kept=%llu ties_new=%llu ties_freed=%llu unlink_all=%llu unlink_one=%llu imports=%llu stray=%llu native_ms=%.2f objects=%u world_sectors=%u with_geometry=%u old_entries=%u/%u/%u/%u/%u mask_passes=%llu mask_objects=%llu mask_draws=%llu\n",
  ws_on,(double)(now-ws_last_report)/1e6,(unsigned long long)ws_st.passes,(unsigned long long)ws_st.group_draws,(unsigned long long)ws_st.plain,
  (unsigned long long)ws_st.objects_drawn,(unsigned long long)ws_st.sectors,(unsigned long long)ws_st.sector_geometry,
  (unsigned long long)ws_st.objects_tested,(unsigned long long)ws_st.objects_culled,(unsigned long long)ws_st.syncs,
  (unsigned long long)ws_st.relinks,(unsigned long long)ws_st.kept,(unsigned long long)ws_st.ties_new,(unsigned long long)ws_st.ties_freed,
  (unsigned long long)ws_st.unlink_all,(unsigned long long)ws_st.unlink_one,(unsigned long long)ws_st.imports,(unsigned long long)ws_st.stray,
  (double)ws_st.us/1000.0,objects,sectors,geometry,
  sho_ws_old_calls[0],sho_ws_old_calls[1],sho_ws_old_calls[2],sho_ws_old_calls[3],sho_ws_old_calls[4],
  (unsigned long long)ws_st.mask_passes,(unsigned long long)ws_st.mask_objects,(unsigned long long)ngu_mask_draws_skipped);
 ngu_mask_draws_skipped=0;
 memset(&ws_st,0,sizeof ws_st);memset(sho_ws_old_calls,0,sizeof sho_ws_old_calls);ws_last_report=now;
}

static int ws_enabled(void){
 if(ws_on<0){
  ws_on=1;
#ifdef __vita__
  FILE *f=fopen("ux0:data/sho_native/world_scene.txt","r");
  if(f){int v;if(fscanf(f,"%d",&v)==1)ws_on=v!=0;fclose(f);}
#endif
  fprintf(stderr,"PERF WORLD_SCENE_INIT on=%d\n",ws_on);
 }
 return ws_on;
}

/* ---- world import (once per world) -------------------------------------- */
static void ws_world_drop(int w){
 ws_world *W=&ws_worlds[w];
 /* objects keep their tie records (freed through the game later); their leaf
  * indices no longer name sectors */
 for(unsigned i=0;i<ws_object_count;i++)if(ws_objects[i].used&&ws_objects[i].world==w)ws_objects[i].world=-1;
 for(unsigned i=0;i<W->sectors;i++){ws_map_del(&ws_sector_of,W->sector[i].address);free(W->sector[i].objects.v);}
 free(W->node);free(W->sector);memset(W,0,sizeof *W);
}
static int ws_world_index(uint32_t world){
 const uint32_t root=a2_word(world+0x1c);
 int free_slot=-1;
 for(int w=0;w<WS_WORLDS;w++){
  if(ws_worlds[w].address==world){if(ws_worlds[w].root==root)return w;ws_world_drop(w);free_slot=w;break;}
  if(!ws_worlds[w].address&&free_slot<0)free_slot=w;
 }
 if(free_slot<0)psp_unimplemented(world,"world scene: more than 4 live worlds");
 ws_world *W=&ws_worlds[free_slot];
 W->address=world;W->root=root;ws_st.imports++;
 unsigned node_cap=256,sector_cap=64;
 W->node=malloc(node_cap*sizeof *W->node);W->sector=malloc(sector_cap*sizeof *W->sector);
 /* breadth of the tree: explicit stack of (guest node, host slot) */
 struct {uint32_t guest;uint32_t slot;} stack[128];int depth=0;
 W->nodes=1;stack[depth++]=(typeof(stack[0])){root,0};
 while(depth){
  const uint32_t g=stack[--depth].guest,slot=stack[depth].slot;
  const int32_t type=(int32_t)a2_word(g);
  ws_node *n=&W->node[slot];
  if(type<0){
   if(W->sectors==sector_cap){sector_cap*=2;W->sector=realloc(W->sector,sector_cap*sizeof *W->sector);}
   ws_sector *s=&W->sector[W->sectors];memset(s,0,sizeof *s);
   s->address=g;s->vertices=ws_half(g+0x82);s->polygons=ws_half(g+0x84);
   if(s->polygons)W->with_geometry++;
   ws_map_put(&ws_sector_of,g,(uint32_t)free_slot<<16|W->sectors);
   *n=(ws_node){-1,0,0,W->sectors,0};W->sectors++;
  }else{
   if(W->nodes+2>node_cap){node_cap*=2;W->node=realloc(W->node,node_cap*sizeof *W->node);n=&W->node[slot];}
   const uint32_t l=W->nodes++,r=W->nodes++;
   *n=(ws_node){(int32_t)((unsigned)type>>2&3u),a2_float(g+16),a2_float(g+20),l,r};
   if(depth+2>128)psp_unimplemented(g,"world scene: split tree deeper than 128");
   stack[depth++]=(typeof(stack[0])){a2_word(g+12),r};
   stack[depth++]=(typeof(stack[0])){a2_word(g+8),l};
  }
 }
 return free_slot;
}

/* the leaves a box reaches, in the game's traversal order */
static unsigned ws_leaves(const ws_world *W,const float box[6],uint32_t *out,unsigned cap){
 uint32_t stack[128];int depth=0;unsigned n=0;uint32_t i=0;
 for(;;){
  const ws_node *p=&W->node[i];
  if(p->axis<0){
   if(n<cap)out[n]=p->left;n++;
   if(!depth)return n;i=stack[--depth];continue;
  }
  const int left=box[p->axis]<p->lo,right=p->hi<box[3+p->axis];
  if(left){if(right&&depth<128)stack[depth++]=p->right;i=p->left;}
  else if(right)i=p->right;
  else{if(!depth)return n;i=stack[--depth];}
 }
}

/* ---- objects ------------------------------------------------------------ */
static ws_object *ws_slot(uint32_t object,int create){
 uint32_t s;
 if(ws_map_get(&ws_slot_of,object,&s))return &ws_objects[s];
 if(!create)return NULL;
 if(ws_free_slots.n)s=ws_free_slots.v[--ws_free_slots.n];
 else{
  if(ws_object_count==ws_object_cap){ws_object_cap=ws_object_cap?ws_object_cap*2u:512u;ws_objects=realloc(ws_objects,ws_object_cap*sizeof *ws_objects);}
  s=ws_object_count++;memset(&ws_objects[s],0,sizeof ws_objects[s]);
 }
 ws_object *o=&ws_objects[s];
 o->object=object;o->world=-1;o->sector.n=o->tie.n=0;o->used=1;o->stamp=0;
 ws_map_put(&ws_slot_of,object,s);
 return o;
}
static void ws_slot_release(ws_object *o){
 ws_map_del(&ws_slot_of,o->object);o->used=0;o->world=-1;o->sector.n=o->tie.n=0;
 ws_push(&ws_free_slots,(uint32_t)(o-ws_objects));
}

/* the game's tie record: +0/+4 sector list, +8 object, +12/+16 object list, +20 sector */
static void ws_tie_free(uint32_t tie){
 const uint32_t next=a2_word(tie+12),prev=a2_word(tie+16);
 a2_store_word(prev,next);a2_store_word(next+4,prev);
 const uint32_t snext=a2_word(tie),sprev=a2_word(tie+4);
 a2_store_word(sprev,snext);a2_store_word(snext+4,sprev);
 const uint32_t engine=a2_word(WS_ENGINE);
 ws_call(a2_word(engine+0x11c),a2_word(engine+a2_word(WS_TIE_LIST)),tie,0);
 ws_st.ties_freed++;
}
static void ws_unlink_slot(ws_object *o){
 const uint32_t slot=(uint32_t)(o-ws_objects);
 for(unsigned i=0;i<o->tie.n;i++){
  ws_tie_free(o->tie.v[i]);
  if(o->world>=0)ws_erase(&ws_worlds[o->world].sector[o->sector.v[i]].objects,slot);
 }
 o->tie.n=o->sector.n=0;o->world=-1;
}
/* ties the host does not know (none expected): the game's own unlink */
static void ws_unlink_stray(uint32_t object){
 const uint32_t sentinel=object+100;
 uint32_t link=a2_word(sentinel);
 while(link!=sentinel){
  const uint32_t tie=link-12;link=a2_word(link);
  if(a2_word(tie+8)&&a2_word(tie+20)){ws_tie_free(tie);ws_st.stray++;}
 }
}
static void ws_link_slot(ws_object *o,int w,const uint32_t *leaves,unsigned n){
 ws_world *W=&ws_worlds[w];const uint32_t slot=(uint32_t)(o-ws_objects),object=o->object;
 const uint32_t engine=a2_word(WS_ENGINE),alloc=a2_word(engine+0x118),list=a2_word(engine+a2_word(WS_TIE_LIST));
 o->world=w;
 for(unsigned i=0;i<n;i++){
  ws_sector *s=&W->sector[leaves[i]];
  const uint32_t tie=ws_call(alloc,list,0x30507u,0);
  if(!tie)break;   /* the game's walk also stops tying when the free list fails */
  const uint32_t leaf=s->address+56,head=a2_word(leaf);
  a2_store_word(tie+20,s->address);a2_store_word(tie+8,object);
  a2_store_word(tie,head);a2_store_word(tie+4,leaf);
  a2_store_word(head+4,tie);a2_store_word(leaf,tie);
  const uint32_t own=object+100,first=a2_word(own);
  a2_store_word(tie+16,own);a2_store_word(tie+12,first);
  a2_store_word(first+4,tie+12);a2_store_word(own,tie+12);
  ws_push(&o->tie,tie);ws_push(&o->sector,leaves[i]);ws_push(&s->objects,slot);
  ws_st.ties_new++;
 }
}

#define WS_MAX_LEAVES 1024
static uint32_t ws_leaf_buffer[WS_MAX_LEAVES];
/* place an object: host leaves first; the game's ties change only with them */
static void ws_place(uint32_t world,uint32_t object){
 const int w=ws_world_index(world);
 const float *s=a2_span(sho_world_link_world_sphere(object),16);
 const float box[6]={s[0]-s[3],s[1]-s[3],s[2]-s[3],s[0]+s[3],s[1]+s[3],s[2]+s[3]};
 unsigned n=ws_leaves(&ws_worlds[w],box,ws_leaf_buffer,WS_MAX_LEAVES);
 if(n>WS_MAX_LEAVES)n=WS_MAX_LEAVES;
 ws_object *o=ws_slot(object,1);
 if(o->world==w&&o->sector.n==n&&!memcmp(o->sector.v,ws_leaf_buffer,n*4u)&&a2_word(object+100)!=object+100){ws_st.kept++;return;}
 ws_unlink_slot(o);
 if(a2_word(object+100)!=object+100)ws_unlink_stray(object);
 ws_link_slot(o,w,ws_leaf_buffer,n);ws_st.relinks++;
}

/* ---- boundary: object lifetime ----------------------------------------- */
/* 08963DD8: a0 = object; v0 = object, or 0 when the original sync fails. */
void sho_ws_08963DD8(void){
 if(!ws_enabled()){sho_ws_prev_08963DD8();return;}
 const uint32_t object=r_a0;a2_begin(0x08963dd8u);ws_st.syncs++;
 const uint32_t ext=object+a2_word(WS_OBJECT_EXT);
 if(!ws_call(a2_word(ext+4),object,r_a1,0)){r_v0=0;return;}
 const uint32_t world=a2_word(ext);
 if(world)ws_place(world,object);
 r_v0=object;
}
/* 08964C24: a0 = world, a1 = object (only 08963DD8 calls it in the game). */
void sho_ws_08964C24(void){
 if(!ws_enabled()){sho_ws_prev_08964C24();return;}
 const uint32_t world=r_a0,object=r_a1;
 ws_object *o=ws_slot(object,1);ws_unlink_slot(o);
 const int w=ws_world_index(world);
 const float *s=a2_span(sho_world_link_world_sphere(object),16);
 const float box[6]={s[0]-s[3],s[1]-s[3],s[2]-s[3],s[0]+s[3],s[1]+s[3],s[2]+s[3]};
 unsigned n=ws_leaves(&ws_worlds[w],box,ws_leaf_buffer,WS_MAX_LEAVES);if(n>WS_MAX_LEAVES)n=WS_MAX_LEAVES;
 ws_link_slot(o,w,ws_leaf_buffer,n);ws_st.relinks++;
}
/* 08963D88: a0 = object; every tie goes (object removed from its world, destroyed). */
void sho_ws_08963D88(void){
 if(!ws_enabled()){sho_ws_prev_08963D88();return;}
 const uint32_t object=r_a0;ws_st.unlink_all++;
 ws_object *o=ws_slot(object,0);
 if(o){ws_unlink_slot(o);ws_slot_release(o);}
 if(a2_word(object+100)!=object+100)ws_unlink_stray(object);
}
/* vrw191b: 08963D88 for native callers (fx_end_mc.c: the atomic's world block destructor
 * 08963EA0 and the world removal 08964838 both call 08963D88). Native code that freed the
 * ties itself left this host slot alive: its tie list named freed (then re-used) ties and
 * the next placement of an atomic at the same address freed them a second time, a cycle in
 * a sector's tie list (hang in the world teardown 0896235C). 0 = host scene off: the caller
 * unlinks the game's way itself. */
int sho_ws_object_unlink(uint32_t object){
 if(!ws_enabled())return 0;
 ws_st.unlink_all++;
 ws_object *o=ws_slot(object,0);
 if(o){ws_unlink_slot(o);ws_slot_release(o);}
 if(a2_word(object+100)!=object+100)ws_unlink_stray(object);
 return 1;
}
/* 08963D08: a0 = one tie (the world's teardown walks the sectors' lists). */
void sho_ws_08963D08(void){
 if(!ws_enabled()){sho_ws_prev_08963D08();return;}
 const uint32_t tie=r_a0;ws_st.unlink_one++;
 const uint32_t object=a2_word(tie+8);
 if(object&&a2_word(tie+20)){
  ws_object *o=ws_slot(object,0);
  if(o)for(unsigned i=0;i<o->tie.n;i++)if(o->tie.v[i]==tie){
   if(o->world>=0)ws_erase(&ws_worlds[o->world].sector[o->sector.v[i]].objects,(uint32_t)(o-ws_objects));
   memmove(o->tie.v+i,o->tie.v+i+1,(o->tie.n-i-1u)*4u);o->tie.n--;
   memmove(o->sector.v+i,o->sector.v+i+1,(o->sector.n-i-1u)*4u);o->sector.n--;
   if(!o->tie.n)o->world=-1;
   break;
  }
  ws_tie_free(tie);
 }
 r_v0=1;
}
/* 08962BB8: a0 = world; the game tears it down (its ties come back through
 * 08963D08), then the host copy of its tree goes. */
void sho_ws_08962BB8(void){
 if(!ws_enabled()){sho_ws_prev_08962BB8();return;}
 const uint32_t world=r_a0;
 sho_ws_prev_08962BB8();sw_zone_drop(world);
 for(int w=0;w<WS_WORLDS;w++)if(ws_worlds[w].address==world)ws_world_drop(w);
 r_v0=1;
}

/* ---- bench F1 recorder (sho_bench_rec.c, SHO_BENCH_REC builds) ----------
 * Set only while it records: the pass structure as the game asks for it.
 * event 1 scene pass (camera, flags, mask pass skipped natively), 2 group
 * draw (mask, mode, callback), 3 plain world render (arg), 4 sector geometry
 * (sector, camera) just before 089621B8. Reads only. */
#ifdef SHO_BENCH_REC
/* F1 E5d (sho_f1_shadow.c): a main scene pass's sector F1 has ready is drawn by F1 (one
 * marker at this place) and the game's sector renderer does not run; -1 = the old path.
 * The lamp's scene pass and the torch section are noted for the decision. */
int sho_f1_sector(uint32_t sector,uint32_t ra);
void sho_f1_scene_event(uint32_t ra);
#define WS_F1_SECTOR(sector,ra) sho_f1_sector((sector),(ra))
#define WS_F1_EVENT(ra) sho_f1_scene_event(ra)
extern void (*sho_rec_scene_hook)(uint32_t event,uint32_t a,uint32_t b,uint32_t c,uint32_t ra);
#define WS_REC(e,a,b,c) do{if(__builtin_expect(sho_rec_scene_hook!=0,0))sho_rec_scene_hook((e),(a),(b),(c),r_ra);}while(0)
#else
#define WS_REC(e,a,b,c) ((void)0)
#define WS_F1_SECTOR(sector,ra) (-1)
#define WS_F1_EVENT(ra) ((void)0)
#endif

/* ---- boundary: scene passes --------------------------------------------- */
typedef struct {float plane[6][4];float threshold;uint32_t camera;uint16_t frame;} ws_view;
static void ws_view_load(ws_view *v,uint32_t camera,uint16_t frame){
 const uint8_t *p=a2_span(camera+0x94,120);
 for(unsigned i=0;i<6;i++)memcpy(v->plane[i],p+i*20u,16);
 v->threshold=a2_float(WS_FRUSTUM_STATS);v->camera=camera;v->frame=frame;
}
/* the camera's sphere test (08974364 semantics): 0 out or too small, 1 crossing, 2 inside */
static unsigned ws_sphere(const ws_view *v,const float *s,uint32_t counts[3]){
 unsigned result=2;float d1=0;
 for(unsigned i=0;i<6;i++){
  const float d=s[0]*v->plane[i][0]+s[1]*v->plane[i][1]+s[2]*v->plane[i][2]-v->plane[i][3];
  if(!(d<=s[3])){counts[1]++;return 0;}
  if(!(d<=-s[3]))result=1;
  if(i==1)d1=d;
 }
 if(d1< -1.0f&&s[3]/-d1<v->threshold){counts[2]++;return 0;}
 counts[0]++;return result;
}
static void ws_counts_store(const uint32_t counts[3]){
 if(!(counts[0]|counts[1]|counts[2]))return;
 uint32_t *c=a2_span(WS_FRUSTUM_STATS+4,12);c[0]+=counts[0];c[1]+=counts[1];c[2]+=counts[2];a2_mark(WS_FRUSTUM_STATS+4,12);
}
/* An object of a visible sector, once per camera frame: render flag, sphere,
 * frustum. Returns 1 when it is to be drawn. */
static int ws_visible(const ws_view *v,ws_object *o,uint32_t counts[3]){
 const uint32_t object=o->object;
 if(!(ws_byte(object+2)&4u))return 0;
 uint16_t *stamp=a2_span(object+0x60,2);
 if(*stamp==v->frame)return 0;
 ws_st.objects_tested++;
 const int in=ws_sphere(v,a2_span(sho_world_link_world_sphere(object),16),counts)!=0;
 *stamp=v->frame;a2_mark(object+0x60,2);
 if(!in)ws_st.objects_culled++;
 return in;
}

/* 089655D0: a0 = camera, a1 = flags (8 collect groups, 0x10 no sector geometry,
 * 1 GU status 3 around the pass, 0x20/0x40/0x80 static batch cursors). */
void sho_ws_089655D0(void){
 if(!ws_enabled()){sho_ws_prev_089655D0();return;}
 const uint32_t camera=r_a0,param=r_a1;uint32_t entries=0;
 const int mask_pass=param==0x83u&&r_ra==WS_MASK_PASS_SITE&&sho_flash293_fog_mask_native();
 WS_REC(1,camera,param,(uint32_t)mask_pass);
 const uint32_t site_ra=r_ra;WS_F1_EVENT(site_ra);
 const uint64_t t0=sho_pool_us();
#ifndef SHO_NRW_OFF
 if(__builtin_expect(nrw_mode()>0,0)){nrw_old_hits[NRW_OLD_WORLD_SCENE]++;nrw_walk_frame();}
#endif
 a2_begin(0x089655d0u);ws_st.passes++;
#if SHO_FIX_MASK_PASS_SKIP
 /* flags 0x83 collect nothing: the pass is the sector geometry, between the
  * two status calls; what it leaves is the second call (top of this file) */
 if(mask_pass){ws_st.mask_passes++;ws_call(WS_GU_STATUS,0,1,0);r_v0=camera;ws_report();return;}
#else
 if(mask_pass){ws_st.mask_passes++;ngu_mask_redraw(1);}
#endif
 uint32_t flags=param|0x40000000u;
 a2_store_word(WS_FLAGS,flags);
 if(flags&8u)for(unsigned g=0;g<8;g++)ws_group[g].n=0;
 if(flags&1u){ws_call(WS_GU_STATUS,3,1,0);flags=a2_word(WS_FLAGS);}
 if(flags&0x20u){
  a2_store_word(0x08CF829Cu,0);a2_store_word(0x08CF82A4u,0);a2_store_word(0x08CF82C4u,0);
  a2_store_word(0x08CF82BCu,0x08D7B110u);a2_store_word(0x08CF82C0u,0x08D81E70u);a2_store_word(0x08CF82B8u,0);
  if(flags&0x40u){a2_store_word(0x08CF82ACu,0);a2_store_word(0x08CF82C8u,0x08D83DB0u);}
 }
 if(flags&0x80u)a2_store_word(0x08CF82C8u,0x08D83DB0u);
 /* the walk: the camera's visible sectors, in its order */
 const uint32_t engine=a2_word(WS_ENGINE),current=a2_word(engine);
 const uint32_t ext=current+a2_word(WS_CAMERA_EXT);
 const uint32_t count=a2_word(ext+8),base=a2_word(ext),world=a2_word(ext+0xc);
 if(count&&world){
  const int w=ws_world_index(world);
  const uint64_t spt_w0=spt_now();   /* vrw188n */
  sp_frame *sp_f=sp_on()?sp_current():NULL;sp_pass *sp_p=sp_f?sp_pass_open(sp_f):NULL;   /* P3: the pass's mark before its first sector */
  const int sw_on=sp_f&&sp_p&&sw_snapshot_pass(sp_f,sp_p,world,site_ra,0);
  ws_view v;ws_view_load(&v,current,ws_half(engine+8));
  uint32_t counts[3]={0,0,0};
  const uint32_t *list=a2_span(base,count*4u);
  for(uint32_t i=0;i<count;i++){
   const uint32_t sector=list[i];uint32_t id;ws_st.sectors++;
   const uint32_t pass=a2_word(WS_FLAGS);
   if(!ws_map_get(&ws_sector_of,sector,&id)||(int)(id>>16)!=w){ws_st.stray++;continue;}
   ws_sector *s=&ws_worlds[w].sector[id&0xffffu];
   int keep=1;
   if(!(pass&0x10u)&&s->polygons){WS_REC(4,sector,camera,0);const int sw=sw_on?sw_snapshot_sector(sp_f,sp_p,sector):-1;const int f1=sw<0?WS_F1_SECTOR(sector,site_ra):-1;keep=sw>=0?sw:f1>=0?f1:ws_call(WS_SECTOR_RENDER,sector,camera,0)!=0;WS_REC(5,sector,(uint32_t)keep,0);ws_st.sector_geometry++;s=&ws_worlds[w].sector[id&0xffffu];}
   if(!keep||!(a2_word(WS_FLAGS)&8u))continue;
   /* the sphere update may sync a frame: re-read the host list each step */
   for(unsigned k=s->objects.n;k-->0;){
    s=&ws_worlds[w].sector[id&0xffffu];
    if(k>=s->objects.n)continue;
    ws_object *o=&ws_objects[s->objects.v[k]];
    if(!ws_visible(&v,o,counts))continue;
    const unsigned bits=ws_byte(o->object+0x63);
    for(unsigned g=0;g<8;g++)if(bits>>g&1u){ws_push(&ws_group[g],o->object);entries++;}
   }
  }
  if(sw_on)sw_snapshot_pass_end(sp_f,sp_p);
  if(sp_f)sp_pass_ready(sp_f);   /* vrw187: CPU1 may draw this pass now */
  SPT_ADD(SPT_WORLD,spt_w0);
  ws_counts_store(counts);
 }
 flags=a2_word(WS_FLAGS);
 if(flags&1u){ws_call(WS_GU_STATUS,0,1,0);flags=a2_word(WS_FLAGS);}
 if(flags&0x20u){
  const uint32_t cursor=a2_word(0x08CF82BCu);
  a2_store_word(cursor+28,0);
  const uint32_t batches=(a2_word(0x08CF82BCu)-0x08D7B110u)/0x1cu,owners=(a2_word(0x08CF82C0u)-0x08D81E70u)/0x50u;
  a2_store_word(0x08CF829Cu,batches);a2_store_word(0x08CF82A4u,owners);
  if(a2_word(0x08CF82A0u)<batches)a2_store_word(0x08CF82A0u,batches);
  if(a2_word(0x08CF82A8u)<owners)a2_store_word(0x08CF82A8u,owners);
  if(flags&0x40u){
   const uint32_t ranges=(a2_word(0x08CF82C8u)-0x08D83DB0u)>>3;
   a2_store_word(0x08CF82ACu,ranges);a2_store_word(0x08CF82C8u,0x08D83DB0u);
   if(a2_word(0x08CF82B0u)<ranges)a2_store_word(0x08CF82B0u,ranges);
  }
  a2_store_word(0x08CF82BCu,0);a2_store_word(0x08CF82C0u,0);a2_store_word(0x08CF82C8u,0);a2_store_word(0x08CF82C4u,0);
 }
 if(flags&0x80u)a2_store_word(0x08CF82C8u,0);
 if((flags&8u)&&a2_word(0x08CF82B4u)<entries)a2_store_word(0x08CF82B4u,entries);   /* the game's group high-water mark */
 a2_store_word(WS_FLAGS,0);
 if(mask_pass)ngu_mask_redraw(0);
 r_v0=camera;
 ws_st.us+=sho_pool_us()-t0;
 ws_report();
}

/* 08965B9C: a0 = group mask, a1 = mode (the pass flags of the object
 * renderers), a2 = optional callback: 1 draw, 2 through 0895A32C, else skip. */
/* Fable s3b: the main scene's group draws (0887FC08, 0887FC84, 08880008),
 * by their return addresses; world_draw_native.c draws their static atomics. */
int sho_world_draw_pass;
static int ws_main_scene_site(uint32_t ra){return ra==0x0887FC4Cu||ra==0x0887FD70u||ra==0x08880084u;}
void sho_ws_08965B9C(void){
 if(!ws_enabled()){sho_ws_prev_08965B9C();return;}
 uint32_t mask=r_a0;const uint32_t mode=r_a1,callback=r_a2,mask0=r_a0;
 const int mask_pass=mask==0xdu&&mode==3u&&!callback&&r_ra==WS_MASK_GROUP_SITE&&sho_flash293_fog_mask_native();
 WS_REC(2,mask,mode,callback);WS_F1_EVENT(r_ra);
 const int outer_pass=sho_world_draw_pass;sho_world_draw_pass=!callback&&ws_main_scene_site(r_ra);
 a2_begin(0x08965b9cu);ws_st.group_draws++;
 a2_store_word(WS_FLAGS,mode|0x40000000u);
 const uint64_t spt_o0=spt_now();   /* vrw188n */
 sp_frame *spf=sp_on()?sp_current():NULL;sp_pass *spp=spf?sp_pass_open(spf):NULL;   /* P4: the walk's atomics into the packet */
 if(spp&&!so_walk_begin(spf,spp,mask0,mode,callback))spp=NULL;
 if(mask_pass)ngu_mask_redraw(1);
 for(unsigned g=0;mask&&g<8;g++,mask>>=1){
  if(!(mask&1u))continue;
  const ws_u32 *list=&ws_group[g];
  for(unsigned k=list->n;k-->0;){   /* the game's lists were LIFO */
   if(k>=list->n)continue;   /* a nested scene pass refilled the groups */
   const uint32_t object=list->v[k];
#if SHO_FIX_MASK_PASS_SKIP
   /* the default pipe only draws; any other callback runs (088E0400: the transparent list) */
   if(mask_pass&&a2_word(object+0x48)==WS_OBJECT_PIPE){ws_st.mask_objects++;continue;}
#endif
   if(!callback){if(spp){const uint64_t t1=SPT_FNOW();const int took=so_snapshot_atomic(spf,spp,object);SPT_FADD(SPT_SNAP,t1);if(took){ws_st.objects_drawn++;continue;}}{const uint64_t t2=SPT_FNOW();ws_call(a2_word(object+0x48),object,0,0);SPT_FADD(SPT_CPU0DRAW,t2);}ws_st.objects_drawn++;continue;}
   const int32_t r=(int32_t)ws_call(callback,object,0,0);
   if(r==1){ws_call(a2_word(object+0x48),object,0,0);ws_st.objects_drawn++;}
   else if(r==2){ws_call(WS_OBJECT_PIPE,object,0,0);ws_st.objects_drawn++;}
  }
 }
 if(spp)so_walk_end(spf,spp);
 if(spf)sp_pass_ready(spf);   /* vrw187 */
 SPT_ADD(SPT_OBJWALK,spt_o0);
 if(mask_pass)ngu_mask_redraw(0);
 a2_store_word(WS_FLAGS,0);
 sho_world_draw_pass=outer_pass;
}

/* 08962B78: a0 = passed through; the plain world render: per visible sector
 * its geometry, then its objects drawn at once (08962324/08962270). */
void sho_ws_08962B78(void){
 if(!ws_enabled()){sho_ws_prev_08962B78();return;}
 const uint32_t arg=r_a0;WS_REC(3,arg,0,0);a2_begin(0x08962b78u);ws_st.plain++;
 const uint32_t engine=a2_word(WS_ENGINE),current=a2_word(engine);
 const uint32_t ext=current+a2_word(WS_CAMERA_EXT),count=a2_word(ext+8),base=a2_word(ext),world=a2_word(ext+0xc);
 if(count&&world){
  const int w=ws_world_index(world);
  ws_view v;ws_view_load(&v,current,ws_half(engine+8));
  uint32_t counts[3]={0,0,0};
  for(uint32_t i=0;i<count;i++){
   const uint32_t sector=a2_word(base+i*4u);uint32_t id;ws_st.sectors++;
   if(!ws_map_get(&ws_sector_of,sector,&id)||(int)(id>>16)!=w){ws_st.stray++;continue;}
   if(ws_worlds[w].sector[id&0xffffu].polygons){ws_st.sector_geometry++;WS_REC(4,sector,current,0);const int drew=ws_call(WS_SECTOR_RENDER,sector,arg,0)!=0;WS_REC(5,sector,(uint32_t)drew,0);if(!drew)continue;}
   /* objects drawn here may move (render callbacks): copy the list first */
   static ws_u32 local;local.n=0;
   const ws_u32 *src=&ws_worlds[w].sector[id&0xffffu].objects;
   for(unsigned k=src->n;k-->0;)ws_push(&local,ws_objects[src->v[k]].object);
   for(unsigned k=0;k<local.n;k++){
    const uint32_t object=local.v[k];
    ws_object *o=ws_slot(object,0);
    if(!o||!ws_visible(&v,o,counts))continue;
    ws_call(a2_word(object+0x48),object,0,0);ws_st.objects_drawn++;
   }
  }
  ws_counts_store(counts);
 }
 r_v0=arg;
}
