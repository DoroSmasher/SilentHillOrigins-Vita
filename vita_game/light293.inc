/* Claude 293 (D13): the native flashlight, renderer side. The game marks its
 * own light (flash293.c -> tagged NOP -> LIGHT record, in command order):
 *  SHADOW_BEGIN/END around its light-view depth pass 08846984: the pass's
 *    first draw gives the light matrix and size, its draws into that target
 *    become the R16 shadow map, the PSP R8 packing draws are dropped;
 *  BEGIN/END around the main scene (08965B9C at 0887FD68): every opaque 3D
 *    draw into the 512-stride 8888 target gets the forward light (albedo x
 *    vertex colour + albedo x beam); the beam's matrix comes from the shadow
 *    pass, or (no shadow pass: outdoor) from the lamp matrix, cone and the
 *    GE origin; a switched-off lamp leaves w = -1 everywhere, so every
 *    triangle takes the zero-beam material.
 * The game no longer draws the aux scene, cookie, volume, receivers,
 * smoothing or multiply (prepare_flash293.py). Frames without markers keep
 * the old planner. */
#include "flash293.h"
static struct {
 int frame,scene,in_shadow,shadow_first,shadow_ok,shadow_frame,active,shadows,vp_ok;
 uint32_t shadow_target;
 uint64_t records,frames,shadow_draws,shadow_drops,beam_draws,zero_draws,lamp_frames,bad;
} n293;
static void light293_record(const void *state,unsigned bytes){
 sho_flash293_light l;
 if(bytes!=sizeof l){n293.bad++;return;}
 memcpy(&l,state,sizeof l);n293.records++;
 switch(l.kind){
 case SHO_FLASH293_SHADOW_BEGIN:n293.frame=1;n293.in_shadow=1;n293.shadow_first=1;n293.shadow_ok=0;break;
 case SHO_FLASH293_SHADOW_END:n293.in_shadow=0;n293.shadow_frame=n293.shadow_ok;break;
 case SHO_FLASH293_BEGIN:
  n293.frame=1;n293.scene=1;n293.frames++;n293.active=l.active!=0;
  n293.shadows=n293.active&&n293.shadow_frame;n293.vp_ok=n293.shadows;
  if(n293.active&&!n293.shadows){n293.vp_ok=sho_light_from_lamp(&light_plan,l.lamp,l.origin,l.cone);n293.lamp_frames+=n293.vp_ok;}
  if(!n293.active){memset(light_plan.light_vp,0,sizeof light_plan.light_vp);light_plan.light_vp[15]=1;n293.vp_ok=1;}
  break;
 case SHO_FLASH293_END:n293.scene=0;n293.shadow_frame=0;break;
 default:n293.bad++;
 }
}
static void light293_present(void){n293.frame=n293.scene=n293.in_shadow=n293.shadow_frame=0;}
static int light293_step(uint32_t a,uint32_t s,int f,uint32_t vt,int clear,const psp_xform_state *xs,int *action){
 *action=0;light_plan.mode=0;light_plan.forward_mode=0;light_plan.cookie_mode=0;
 if(n293.in_shadow){
  if(n293.shadow_first){
   n293.shadow_first=0;n293.shadow_target=a;
   n293.shadow_ok=f==0&&s==1024&&xs->proj[11]<-0.9f&&sho_light_view_from(&light_plan,xs);
   if(n293.shadow_ok)*action=SHO_LIGHT_CLEAR;
  }
  if(n293.shadow_ok&&a==n293.shadow_target){light_plan.mode=1;n293.shadow_draws++;return 2;}
  n293.shadow_drops++;return 1;
 }
 if(n293.scene&&n293.vp_ok&&f==3&&s==512&&!clear&&!(vt&0x800000)&&sho_light_project(&light_plan,xs)){
  light_plan.mode=2;light_plan.forward_mode=1;light_plan.cookie_mode=!n293.shadows;
  if(!n293.active){memset(light_plan.screen_to_light,0,sizeof light_plan.screen_to_light);light_plan.screen_to_light[15]=-1;n293.zero_draws++;}
  else n293.beam_draws++;
 }
 return 0;
}
extern uint64_t sho_flash293_marks[5],sho_flash293_no_list,sho_flash293_front_records;
static void light293_report(uint64_t frame){
 fprintf(stderr,"PERF FLASH293 frame=%llu marks=%llu/%llu/%llu/%llu no_list=%llu front_records=%llu\n",(unsigned long long)frame,
  (unsigned long long)sho_flash293_marks[1],(unsigned long long)sho_flash293_marks[2],(unsigned long long)sho_flash293_marks[3],(unsigned long long)sho_flash293_marks[4],
  (unsigned long long)sho_flash293_no_list,(unsigned long long)sho_flash293_front_records);
 fprintf(stderr,"PERF LIGHT293 frame=%llu records=%llu frames=%llu lamp_frames=%llu shadow_draws=%llu shadow_drops=%llu beam_draws=%llu zero_draws=%llu bad=%llu\n",
  (unsigned long long)frame,(unsigned long long)n293.records,(unsigned long long)n293.frames,(unsigned long long)n293.lamp_frames,
  (unsigned long long)n293.shadow_draws,(unsigned long long)n293.shadow_drops,(unsigned long long)n293.beam_draws,(unsigned long long)n293.zero_draws,(unsigned long long)n293.bad);
 n293.records=n293.frames=n293.lamp_frames=n293.shadow_draws=n293.shadow_drops=n293.beam_draws=n293.zero_draws=n293.bad=0;
}
