#include "lighting_plan.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
static void light_mul(float *o,const float *a,const float *b) {
 float r[16];for(int c=0;c<4;c++)for(int y=0;y<4;y++){
  float v=0;for(int k=0;k<4;k++)v+=a[k*4+y]*b[c*4+k];r[c*4+y]=v;
 }memcpy(o,r,sizeof r);
}
static void light_affine(float *o,const float *a) {
 memset(o,0,64);for(int c=0;c<4;c++)for(int y=0;y<3;y++)o[c*4+y]=a[c*3+y];o[15]=1;
}
static int light_inverse(float *o,const float *a) {
 double m[4][8];for(int y=0;y<4;y++)for(int x=0;x<8;x++)m[y][x]=x<4?a[x*4+y]:(x-4==y);
 for(int c=0;c<4;c++){
  int k=c;for(int y=c+1;y<4;y++)if(fabs(m[y][c])>fabs(m[k][c]))k=y;
  if(fabs(m[k][c])<1e-10)return 0;
  for(int x=0;x<8;x++){double v=m[k][x];m[k][x]=m[c][x];m[c][x]=v;}
  double q=m[c][c];for(int x=0;x<8;x++)m[c][x]/=q;
  for(int y=0;y<4;y++)if(y!=c){q=m[y][c];for(int x=0;x<8;x++)m[y][x]-=q*m[c][x];}
 }for(int y=0;y<4;y++)for(int x=0;x<4;x++)o[x*4+y]=(float)m[y][x+4];return 1;
}
static int light_plan_projection(sho_light_plan *p,const psp_xform_state *xs) {
  float view[16],cvp[16],inv[16],screen[16]={0},tmp[16],map[16];
  if(fabsf(xs->vp_xs)<1e-5||fabsf(xs->vp_ys)<1e-5||fabsf(xs->vp_zs)<1e-5)return 0;
  light_affine(view,xs->view);float world[16],vw[16];light_affine(world,xs->world);light_mul(vw,view,world);light_mul(cvp,xs->proj,vw);if(!light_inverse(inv,cvp))return 0;
  screen[0]=1/xs->vp_xs;screen[5]=1/xs->vp_ys;screen[10]=65535/xs->vp_zs;screen[15]=1;
  screen[12]=(xs->off_x-xs->vp_xc)/xs->vp_xs;screen[13]=(xs->off_y-xs->vp_yc)/xs->vp_ys;screen[14]=-xs->vp_zc/xs->vp_zs;
  light_mul(tmp,inv,screen);light_mul(map,p->light_vp,tmp);memcpy(p->screen_to_light,map,sizeof map);
  float p_inv[16];if(!light_inverse(p_inv,xs->proj))return 0;
  light_mul(p->screen_to_eye,p_inv,screen);
  p->fog_end=xs->fog_end;p->fog_range=xs->fog_range;
  return 1;
}

static int light_cookie_projection(sho_light_plan *p,const psp_xform_state *xs) {
 float tg[16],world[16],inv[16],m[16]={0},mt[16];
 light_affine(tg,xs->tgen);light_affine(world,xs->world);if(!light_inverse(inv,world))return 0;
 /* column-major: m[c*4+r]; rows of tg are s,t,q */
 for(int c=0;c<4;c++){float s=tg[c*4],t=tg[c*4+1],q=tg[c*4+2];m[c*4]=2*s-q;m[c*4+1]=2*t-q;m[c*4+2]=0;m[c*4+3]=q;}
 light_mul(mt,m,inv);memcpy(p->light_vp,mt,sizeof mt);
 p->light_zs=-32768;p->light_zc=32767;return 1;
}

void sho_light_config(sho_light_plan *p) {
 memset(p,0,sizeof *p);
 const char *v=getenv("SHO_LIGHTING_EXPERIMENT");p->enabled=v&&atoi(v)>0;
 p->inspect=getenv("SHO_LIGHTING_INSPECT")!=NULL;
 const char *sh=getenv("SHO_LIGHTING_SHADOWS");p->use_shadows=!sh||atoi(sh)>0;
 const char *st=getenv("SHO_LIGHTING_STRENGTH");p->strength=st?(float)atof(st):1;
 const char *fw=getenv("SHO_FORWARD");p->forward=fw&&atoi(fw)>0;
}
int sho_light_step(sho_light_plan *p,uint32_t a,uint32_t s,int f,uint32_t vt,uint32_t t,int tf,int clear,const psp_xform_state *xs,int *action) {
 *action=0;if(!p->enabled)return 0;
 if(f==0&&s==1024&&!clear&&tf==3&&t&&fabsf(xs->vp_xs-240)<1){
  p->mode=0;p->active=0;p->phase=0;
  p->cookie_live=p->cookie_on&&p->cookie_seen;p->cookie_seen=0;if(p->cookie_live)p->cookie_frames++;
 }
 p->cookie_mode=0;
 /* The light view is a centred square viewport in the 1024-stride 565 target:
  * scale 128 (256x256 map) in the hallway, 64 (128x128) and 32 (64x64) in rooms.
  * A light clear after the composite (phase>=3) starts the next frame. */
 float vs=fabsf(xs->vp_xs);
 int light_view=f==0&&s==1024&&clear&&xs->proj[11]<-0.9f&&(fabsf(vs-128)<1||fabsf(vs-64)<1||fabsf(vs-32)<1);
 if(light_view&&(fabsf(fabsf(xs->vp_ys)-vs)>=1||fabsf(xs->vp_xc-xs->off_x-vs)>=1||fabsf(xs->vp_yc-xs->off_y-vs)>=1)){p->viewport_rejects++;light_view=0;}
 if(light_view&&(!p->active||(a==p->main_target&&(p->phase==1||p->phase>=3)))){
  if(p->active&&p->phase>=3)p->restarts++;
  p->mode=0;p->forward_mode=0;p->active=1;p->phase=1;p->main_target=a;p->aux_target=0;p->frames++;p->shadow_size=(unsigned)(2*vs+0.5f);
  float view[16],world[16],vw[16];light_affine(view,xs->view);light_affine(world,xs->world);light_mul(vw,view,world);light_mul(p->light_vp,xs->proj,vw);
  p->light_zs=xs->vp_zs;p->light_zc=xs->vp_zc;
  /* 258: act only when the previous frame completed the whole technique
   * (reached the receiver pass at aux+1024). A cutscene reuses the light view
   * and 04170000 for its own scene and never gets there: then only observe. */
  p->confirmed=p->seen5;p->seen5=0;
  if(!p->confirmed){p->unconfirmed_frames++;p->mode=0;return 0;}
  *action=SHO_LIGHT_CLEAR;
  if(p->gpu_clear){p->mode=1;return 2;}
  p->skipped++;return 1;
 }
 p->forward_mode=0;
 if(!p->active&&p->forward&&p->cookie_on&&f==3&&s==512&&!clear&&!(vt&0x800000)){
  /* The first cookie draw of a frame defines the light for the next frame:
   * world->light = M * T * W^-1, M maps (s,t,q) to clip (2s-q, 2t-q, 0, q). */
  if(t&&tf==5&&xs->tex_map_mode==1){
   if(!p->cookie_seen&&light_cookie_projection(p,xs))p->cookie_seen=1;
   p->mode=0;if(p->cookie_live){p->cookie_skips++;return 1;}
   return 0;
  }
  if(p->cookie_live&&!p->cookie_seen&&light_plan_projection(p,xs)){p->mode=2;p->forward_mode=1;p->cookie_mode=1;p->cookie_beam_draws++;return 0;}
 }
 if(!p->active){p->mode=0;return 0;}
 if(p->phase==1&&a==p->main_target&&f==0&&s==1024){if(!p->confirmed)return 0;p->mode=1;return 2;}
 p->mode=0;
 if(f==0&&s==1024&&tf==7&&a!=p->main_target){p->aux_target=a;p->last_aux=a;p->phase=2;if(!p->confirmed)return 0;p->skipped++;return 1;}
 if(a==p->main_target&&f==3&&s==512){
  if(p->phase<=2)p->phase=3;else if(p->phase>=5)p->phase=6;
  if(p->forward&&p->confirmed&&p->phase==3&&!clear&&!(vt&0x800000)&&light_plan_projection(p,xs)){p->mode=2;p->forward_mode=1;p->beam_draws++;return 0;}
  if(p->forward&&p->confirmed&&p->phase==6&&t==p->aux_target){p->skipped++;return 1;}
  return 0;
 }
 if(a==p->aux_target&&f==3&&s==512&&p->phase==3)p->phase=4;
 if(a==p->aux_target&&f==3&&s==512&&p->phase==4){
  if(p->forward){if(!p->confirmed)return 0;p->skipped++;return 1;}
  if(clear||tf!=5)return 0;
  if(light_plan_projection(p,xs))p->mode=2;return 0;
 }
 if(a==p->aux_target+1024&&f==3&&s==512&&p->phase==4){p->phase=5;p->seen5=1;}
 if(p->confirmed&&p->phase==5&&(a==p->aux_target||a==p->aux_target+1024)){p->skipped++;return 1;}
 return 0;
}
/* Claude 293 (D13): the native flashlight's matrices from what the game
 * itself publishes (vita_game/flash293.h), no pass recognition. */
int sho_light_project(sho_light_plan *p,const psp_xform_state *xs){return light_plan_projection(p,xs);}
/* The light-view depth pass (game 08846984, marked): its first draw's
 * projection*view*world and viewport, as the recognised pass gave them. */
int sho_light_view_from(sho_light_plan *p,const psp_xform_state *xs){
 const float vs=fabsf(xs->vp_xs);
 if(vs<1||fabsf(fabsf(xs->vp_ys)-vs)>=1)return 0;
 float view[16],world[16],vw[16];light_affine(view,xs->view);light_affine(world,xs->world);light_mul(vw,view,world);light_mul(p->light_vp,xs->proj,vw);
 p->light_zs=xs->vp_zs;p->light_zc=xs->vp_zc;p->shadow_size=(unsigned)(2*vs+0.5f);return 1;
}
/* No light-view pass (outdoor): REA 08847800 projects the cookie with
 * s=(q-x/tan)/2, t=(q-y/tan)/2, q=z in the lamp frame; the beam's clip is
 * (2s-q,2t-q,0,q) = (-x/tan,-y/tan,0,z). GE world = game world - origin
 * (0898A3F4), so the lamp is moved by -origin. lamp: PSP column-major. */
int sho_light_from_lamp(sho_light_plan *p,const float lamp[16],const float origin[3],float cone){
 if(!(cone>0.01f&&cone<1.5f))return 0;
 float l[16],inv[16],c[16]={0};memcpy(l,lamp,sizeof l);
 for(int i=0;i<3;i++)l[12+i]-=origin[i];
 if(!light_inverse(inv,l))return 0;
 const float k=1/tanf(cone);c[0]=-k;c[5]=-k;c[11]=1;
 light_mul(p->light_vp,c,inv);p->light_zs=-32768;p->light_zc=32767;return 1;
}
int sho_light_transfer(sho_light_plan *p,uint32_t s,uint32_t w,uint32_t h,uint32_t b) {
 /* The packed shadow bytes leave for RAM as shadow_size^2 R8 texels, moved in
  * 4-byte units: 64x256 for the 256 map, 32x128 for the 128 map. */
 if(p->enabled&&p->active&&p->confirmed&&p->phase==2&&s==p->aux_target&&b==4&&w*4==p->shadow_size&&h==p->shadow_size){p->transfers++;return 1;}return 0;
}
int sho_light_model_ok(unsigned caps,const sho_light_plan *p,const psp_blend_state *b,int fmt){
 if(!(caps&SHO_CAP_MODEL))return 0;
 if(p->enabled){if(!p->forward)return 0;if(p->mode==1)return (caps&SHO_CAP_SHADOW)!=0;if(p->mode==2&&!(caps&SHO_CAP_SHADE))return 0;}
 unsigned a=b->fixa&0xFFFFFF,c=b->fixb&0xFFFFFF;
 int manual=(b->src>=6&&b->src<=9)||(b->dst>=6&&b->dst<=9)||b->eq==5||(b->src==10&&b->dst==10&&a&&a!=0xFFFFFF&&c&&c!=0xFFFFFF&&a!=c);
 if((caps&SHO_CAP_MANUAL)&&b->enable&&manual)return 0;
 int dstalpha=b->enable&&((b->src>=4&&b->src<=5)||(b->src>=8&&b->src<=9)||(b->dst>=4&&b->dst<=5)||(b->dst>=8&&b->dst<=9));
 return !(b->stencil_test&&fmt==3&&(b->op_sfail||b->op_zfail||b->op_zpass)&&dstalpha);
}
