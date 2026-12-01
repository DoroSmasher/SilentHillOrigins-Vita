/* Claude 293 (D13): native flashlight, game side. REA: light list head
 * 089EE8F4 (next +0xE8, active byte +0xEE), lamp matrix *(+0x10C), cone
 * +0x114, variant 089EE905 (0 building), GE origin 08D8B580..88 (floor of
 * the camera, subtracted from every world matrix by 0898A3F4), GE list
 * write pointer 08D8BA7C. The PSP light calls in 0887FC84 are skipped. */
#include "flash293.h"
#include <psprecomp/mem.h>
#include <string.h>
uint32_t sho_flash293_on=1;
static sho_flash293_light ring293[256];
static unsigned next293;
uint64_t sho_flash293_marks[5],sho_flash293_no_list;
#ifdef SHO_VRW
/* F2: under the Vita RenderWare driver the game's own light passes of 0887FC84 run: the driver
 * draws its light map (vrw_game_room.inc), nothing native replaces them */
int sho_vrw_maskwalk_skip(void);   /* vrw167: vrw_game_fog.inc */
void sho_vrw_maskwalk_done(void);
void sho_flash293_done(uint32_t site){ if(site==0x08880128u)sho_vrw_maskwalk_done(); }
int sho_flash293_skip(uint32_t site){
 if(site==0x08880128u)return sho_vrw_maskwalk_skip();   /* vrw167 B: the street's fog-mask sectors pass */
 /* spot step (vrw_game_spot.inc): the room has no light map any more. Its picture is drawn lit, the
  * lamps are the driver's spot lights: every listed call of the light map is skipped (its size, its
  * buffer and clear, the room drawn again into it, the lamps' volumes, the smoothing, the multiply)
  * but the lamps' light 08847100 (0887FE34) */
 return site!=0x0887FE34u;
}
#else
int sho_flash293_skip(uint32_t site){if(site==0x08880128u)return 0;return sho_flash293_on!=0;}
void sho_flash293_done(uint32_t site){(void)site;}
#endif
static int ram293(uint32_t a,uint32_t n){return a>=PSP_RAM_BASE&&(uint64_t)a+n<=(uint64_t)PSP_RAM_BASE+PSP_RAM_SIZE;}
static sho_flash293_light *new293(unsigned kind){
 const unsigned slot=next293++&255u;sho_flash293_light *l=&ring293[slot];
 memset(l,0,sizeof *l);l->kind=kind;l->slot=slot;l->variant=psp_read8(0x089EE905u);
 for(unsigned i=0;i<3;i++)l->origin[i]=psp_read_f32(0x08D8B580u+4*i);
 uint32_t o=psp_read32(0x089EE8F4u);
 for(unsigned n=0;o&&n<16&&ram293(o,0x120);n++,o=psp_read32(o+0xE8u)){
  if(!psp_read8(o+0xEEu))continue;
  const uint32_t m=psp_read32(o+0x10Cu);if(!ram293(m,64))continue;
  for(unsigned i=0;i<16;i++)l->lamp[i]=psp_read_f32(m+4*i);
  l->cone=psp_read_f32(o+0x114u);l->active=l->cone>0.f&&l->cone<1.5f;
  l->colour=psp_read8(0x089EE8E8u)?1.0f:32.0f/255.0f;   /* Fable L1 */
  break;
 }
 return l;
}
void sho_flash293_mark(unsigned kind){
 if(!sho_flash293_on||kind<1||kind>4)return;
 sho_flash293_light *l=new293(kind);const unsigned slot=l->slot;
 /* The game writes its list through the uncached mirror (0x48xxxxxx,
  * lockstep probe 293b); the pointer keeps its mirror bit. */
 const uint32_t p=psp_read32(0x08D8BA7Cu);
 if(!ram293(p&0x3FFFFFFFu,4)){sho_flash293_no_list++;return;}
 psp_write32(p&0x3FFFFFFFu,(SHO_FLASH293_TAG<<16)|(kind<<8)|slot);psp_write32(0x08D8BA7Cu,p+4);
 {extern void ngu_light_mark(unsigned,unsigned);ngu_light_mark(kind,slot);}   /* the native GU frame sees it too */
 sho_flash293_marks[kind]++;
}
int sho_flash293_slot(unsigned slot,unsigned kind,sho_flash293_light *out){
 const sho_flash293_light *l=&ring293[slot&255u];
 if(l->kind!=kind||l->slot!=(slot&255u))return 0;
 *out=*l;return 1;
}
/* P5 (Claude, 2026-10-29): the fog field's cloud sprites (0886432C into the
 * mask 04170000, ~2000 a frame at the truck, ~9-10 ms of the game's thread:
 * SPRITE_KERNEL site 0 entry_us) are drawn into a mask the native pass
 * replaces record for record (ngx_vfog_record, mask_records_replaced): they
 * never reach the screen. 0886432C is render-only (REA: vertices into GE
 * memory, sceGuDrawArray; no game state). Skipped when this frame's scene
 * marked a cloud field (exactly when the executor replaces the mask), the
 * game draws into the mask, and the last native pass succeeded; a failed
 * pass brings the game's sprites back from the next frame. */
static uint32_t fog293_serial=~0u;
/* s1c: the outdoor scene's marker is in this frame and the game draws into
 * the mask target now: the cloud subsystem feeds the native mask (its records
 * open ngx's fog pass, so this cannot wait for the pass to have run). */
int sho_flash293_fog_frame(void){
 extern uint32_t ngu_publication_serial(void);extern uint32_t ngu_draw_target(void);
 return sho_flash293_on&&fog293_serial==ngu_publication_serial()&&ngu_draw_target()==0x04170000u;
}
void sho_flash293_fog_diag(uint32_t *serial,uint32_t *pub,uint32_t *target){
 extern uint32_t ngu_publication_serial(void);extern uint32_t ngu_draw_target(void);
 *serial=fog293_serial;*pub=ngu_publication_serial();*target=ngu_draw_target();
}
int sho_flash293_fog_mask_native(void){
 extern volatile int sho_ngx_vfog_live;extern uint32_t ngu_publication_serial(void);extern uint32_t ngu_draw_target(void);
 return sho_ngx_vfog_live&&fog293_serial==ngu_publication_serial()&&ngu_draw_target()==0x04170000u;
}
/* fog1: the outdoor scene 08880008(zone, ..., composite) starts. Only the
 * native frame sees it: the legacy GE stream gets no tag. */
void sho_flash293_fog(uint32_t zone,uint32_t composite){
 if(!sho_flash293_on||!ram293(zone,0x100))return;
 sho_flash293_light *l=new293(SHO_FLASH293_FOG);
 for(unsigned i=0;i<3;i++)l->fog_rgb[i]=(float)psp_read8(zone+0xE0u+i)/255.f;
 l->white=psp_read8(0x089EE90Du)!=0;l->composite=composite&255u;
 const uint32_t f=psp_read32(0x089EEC48u);
 extern uint32_t sho_cloud_mask_count(uint32_t f);   /* fab47e: native clouds keep layer A on the host */
 const uint32_t host_na=ram293(f,0xB4)?sho_cloud_mask_count(f):0u;
 if(ram293(f,0xB4)&&(psp_read32(f+0x4Cu)||host_na)){
  l->field=1;l->particles=host_na?host_na:psp_read32(f+0x50u);
  {extern uint32_t ngu_publication_serial(void);fog293_serial=ngu_publication_serial();}
  l->wind[0]=psp_read_f32(f+0x84u);l->wind[1]=psp_read_f32(f+0x88u);
  l->height=psp_read_f32(f+0x58u);l->brightness=psp_read_f32(f+0x5Cu);
  const uint32_t o=psp_read32(f+0x38u);
  l->floor_y=ram293(o,0x48)?psp_read_f32(o+0x44u):0.f;
 }
 {extern void ngu_light_mark(unsigned,unsigned);ngu_light_mark(SHO_FLASH293_FOG,l->slot);}
 sho_flash293_marks[0]++;
}
/* fab42: the fog field's cloud sprites, natively. On the PSP there are
 * clouds right around Travis that the native mask (fog2..fog7: a fitted
 * formula, faded in from 3 units) never had, and the house's smoke field
 * (200 particles) turned into the same formula. 0886432C's own loop (REA
 * seeded/functions/0x886432c.c), for the renderer: a particle at depth d
 * along the camera's at-axis beyond near (camera +0x80) gives one sprite,
 * faded over near..near+0.5 and over the bottom and top bands (+0x60) of the
 * layer (+0x58); grey = brightness (+0x5C) times the fade; corners centre -/+
 * (up - right) x half size (+0x64), relative to the GE origin. The ring holds
 * eight frames' fields; a buffer the renderer reads too late is skipped. */
uint32_t sho_flash293_fog_sprites_on;
static sho_fogspr spr293[8][SHO_FOGSPR_MAX];
static uint32_t spr293_gen[8],spr293_n[8],spr293_next,spr293_serial;
uint64_t sho_flash293_spr_stats[3];   /* fields, sprites, particles */
int sho_flash293_sprites(unsigned buf,unsigned gen,const sho_fogspr **out){
 if(buf>=8u||spr293_gen[buf]!=gen)return -1;
 *out=spr293[buf];return (int)spr293_n[buf];
}
/* Chain step E (ngx_vfog_pass.inc): the buffer and generation of the snapshot
 * taken last. Set the macro to the same value in cloud_native.c and
 * ngx_vfog_pass.inc; a mismatch is a link error. A header would rebuild every
 * native object, and a shared .inc would not rebuild this one. */
#ifndef SHO_FIX_CHAINE
#define SHO_FIX_CHAINE 1
#endif
#if SHO_FIX_CHAINE
uint32_t sho_flash293_last_sprites(unsigned *buf){*buf=(spr293_next-1u)&7u;return spr293_serial;}
#endif
void sho_flash293_fog_sprites_from(uint32_t f,const float *xyzw,uint32_t count);
void sho_flash293_fog_sprites(uint32_t f){
 if(!ram293(f,0x68))return;
 const uint32_t arr=psp_read32(f+0x4Cu);const int n=(int)psp_read32(f+0x50u);
 if(!arr||n<=0)return;
 const uint32_t k=n>(int)SHO_FOGSPR_MAX?SHO_FOGSPR_MAX:(uint32_t)n;
 if(!ram293(arr,16u*k))return;
 sho_flash293_fog_sprites_from(f,(const float*)psp_mem_ptr(arr,16u*k),k);
}
/* s1b: the field's layer A from wherever it lives: the guest array (the
 * game's own simulation, A/B off) or the cloud subsystem's host array
 * (cloud_native.c); xyzw: x, y, z, unused per particle. */
void sho_flash293_fog_sprites_from(uint32_t f,const float *xyzw,uint32_t count){
 if(!ram293(f,0x68)||!xyzw)return;
 const uint32_t eng=psp_read32(0x08CF8634u);
 int n=(int)count;
 if(n<=0)return;
 if(n>(int)SHO_FOGSPR_MAX)n=(int)SHO_FOGSPR_MAX;
 if(!ram293(eng,4))return;
 const uint32_t cam=psp_read32(eng);if(!ram293(cam,0x84))return;
 const uint32_t m=psp_read32(cam+4u);if(!ram293(m,0x50))return;
 float right[3],up[3],at[3],pos[3],org[3],off[3];
 for(unsigned i=0;i<3;i++){right[i]=psp_read_f32(m+0x10u+4*i);up[i]=psp_read_f32(m+0x20u+4*i);at[i]=psp_read_f32(m+0x30u+4*i);
  pos[i]=psp_read_f32(m+0x40u+4*i);org[i]=psp_read_f32(0x08D8B580u+4*i);}
 const float near_=psp_read_f32(cam+0x80u),half=psp_read_f32(f+0x64u),bright=psp_read_f32(f+0x5Cu);
 const float layer=psp_read_f32(f+0x58u),band=psp_read_f32(f+0x60u),top=layer-band;
 const uint32_t o=psp_read32(f+0x38u);
 const float floor_=ram293(o,0x48)?psp_read_f32(o+0x44u):0.f;
 const float d0=-(pos[0]*at[0]+pos[1]*at[1]+pos[2]*at[2]);
 const uint32_t full=bright>0.f?(uint32_t)bright:0u;
 for(unsigned i=0;i<3;i++)off[i]=(up[i]-right[i])*half;
 const unsigned buf=spr293_next++&7u;sho_fogspr *s=spr293[buf];unsigned k=0;
 spr293_gen[buf]=0;   /* not readable while it is rewritten */
 for(int i=0;i<n;i++){
  const float *p=xyzw+4u*(uint32_t)i;
  const float x=p[0],y0=p[1],z=p[2],y=floor_+y0;
  const float d=at[0]*x+at[1]*y+at[2]*z+d0;
  if(!(near_<d))continue;
  float a=1.f;
  if(d<near_+0.5f)a=(d-near_)*2.f;
  if(y0<band)a*=y0/band;else if(top<y0)a*=(layer-y0)/band;
  const float g=a*bright;
  s[k].grey=a!=1.f?(g>0.f?(g<255.f?(uint32_t)g:255u):0u):(full<255u?full:255u);
  const float c[3]={x-org[0],y-org[1],z-org[2]};
  for(unsigned j=0;j<3;j++){s[k].a[j]=c[j]-off[j];s[k].b[j]=c[j]+off[j];}
  k++;
 }
 spr293_n[buf]=k;spr293_gen[buf]=++spr293_serial;
 sho_flash293_light *l=new293(SHO_FLASH293_SPRITES);
 l->spr_buf=buf;l->spr_n=k;l->spr_gen=spr293_serial;l->particles=(uint32_t)n;
 {extern void ngu_light_mark(unsigned,unsigned);ngu_light_mark(SHO_FLASH293_SPRITES,l->slot);}
 sho_flash293_spr_stats[0]++;sho_flash293_spr_stats[1]+=k;sho_flash293_spr_stats[2]+=(uint32_t)n;
}
