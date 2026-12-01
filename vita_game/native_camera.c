#include "native_camera.h"
#include <math.h>
#include <string.h>
static float dot(const float *a,const float *b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
int native_camera_build(const native_camera_pose *p,native_fog_camera *out){
 if(!p||!out||!p->revision||!isfinite(p->near_plane)||!isfinite(p->far_plane)||p->near_plane<=0||p->far_plane<=p->near_plane)return NATIVE_FOG_BAD_INPUT;
 for(unsigned j=0;j<3;j++)if(!isfinite(p->right[j])||!isfinite(p->up[j])||!isfinite(p->forward[j])||!isfinite(p->position[j])||!isfinite(p->origin[j]))return NATIVE_FOG_BAD_INPUT;
 if(fabsf(dot(p->right,p->right)-1)>.001f||fabsf(dot(p->up,p->up)-1)>.001f||fabsf(dot(p->forward,p->forward)-1)>.001f||
    fabsf(dot(p->right,p->up))>.001f||fabsf(dot(p->right,p->forward))>.001f||fabsf(dot(p->up,p->forward))>.001f)return NATIVE_FOG_BAD_INPUT;
 for(unsigned j=0;j<2;j++)if(!isfinite(p->view_window[j])||p->view_window[j]<=0||!isfinite(p->view_offset[j]))return NATIVE_FOG_BAD_INPUT;
 float view[16]={0},projection[16]={0},position[3];
 for(unsigned j=0;j<3;j++){position[j]=p->position[j]-p->origin[j];if(!isfinite(position[j]))return NATIVE_FOG_BAD_INPUT;}
 /* Camera forward means +distance into the scene; eye z is negative. */
 for(unsigned j=0;j<3;j++){view[j*4]=p->right[j];view[j*4+1]=p->up[j];view[j*4+2]=-p->forward[j];}
 view[12]=-dot(position,p->right);view[13]=-dot(position,p->up);view[14]=dot(position,p->forward);view[15]=1;
 projection[0]=1/p->view_window[0];projection[5]=1/p->view_window[1];
 float range=p->far_plane-p->near_plane;
 if(p->orthographic){
  projection[12]=p->view_offset[0];projection[13]=p->view_offset[1];projection[15]=1;
  projection[10]=p->reverse_depth?1/range:-1/range;
  projection[14]=p->reverse_depth?p->far_plane/range:-p->near_plane/range;
 }else{
  projection[8]=-p->view_offset[0];projection[9]=-p->view_offset[1];projection[11]=-1;
  projection[10]=p->reverse_depth?p->near_plane/range:-p->far_plane/range;
  projection[14]=(p->reverse_depth?1:-1)*(p->far_plane*(p->near_plane/range));
 }
 native_fog_camera result={.revision=p->revision};memcpy(result.right,p->right,sizeof result.right);memcpy(result.up,p->up,sizeof result.up);
 for(unsigned col=0;col<4;col++)for(unsigned row=0;row<4;row++){
  double v=0;for(unsigned k=0;k<4;k++)v+=(double)projection[k*4+row]*view[col*4+k];
  result.view_projection[col*4+row]=(float)v;
 }
 if(!native_fog_camera_valid(&result))return NATIVE_FOG_BAD_INPUT;
 *out=result;return 0;
}
