#ifndef SHO_TEXTURE_VERSIONS110_H
#define SHO_TEXTURE_VERSIONS110_H
#include <stdint.h>
#include <limits.h>
#include <string.h>
/* Claude 244: scene is the first end125 scene value that ends after the
 * retirement (0: unknown, epoch proof only). Fragment work of one context
 * completes in submission order, so a completed scene >= scene proves every
 * packet that could bind the retired pixels has finished sampling them. */
typedef struct {unsigned page,pages;uint64_t epoch;unsigned scene;} sho_texture_retired110;
static unsigned sho_texture_find110(const unsigned char *pages,unsigned count,unsigned needed){
 if(!needed||needed>count)return UINT_MAX;
 unsigned run=0;for(unsigned i=0;i<count;i++){run=pages[i]?0:run+1;if(run==needed)return i+1-needed;}return UINT_MAX;
}
static int sho_texture_retire_slot110(const sho_texture_retired110 *items,unsigned count){
 for(unsigned i=0;i<count;i++)if(!items[i].pages)return (int)i;return -1;
}
/* done_scene: highest end125 scene value whose fragment stage completed (0: none). */
static unsigned sho_texture_reclaim244(unsigned char *pages,sho_texture_retired110 *items,unsigned count,uint64_t epoch,unsigned done_scene,uint64_t *by_scene){
 unsigned freed=0;for(unsigned i=0;i<count;i++)if(items[i].pages){
  const int old_epoch=items[i].epoch<epoch,scene_done=items[i].scene&&items[i].scene<=done_scene;
  if(!old_epoch&&!scene_done)continue;
  if(!old_epoch&&by_scene)*by_scene+=items[i].pages;
  memset(pages+items[i].page,0,items[i].pages);freed+=items[i].pages;memset(&items[i],0,sizeof items[i]);
 }
 return freed;
}
static unsigned sho_texture_reclaim110(unsigned char *pages,sho_texture_retired110 *items,unsigned count,uint64_t epoch){
 return sho_texture_reclaim244(pages,items,count,epoch,0,NULL);
}
#endif
