/* Conservative beam classification in homogeneous light space.
 * This never culls geometry: it chooses a shader whose beam contribution is zero. */
#ifndef SHO_GXM_LIGHT_REGIONS_H
#define SHO_GXM_LIGHT_REGIONS_H
#include <math.h>
#include <stdlib.h>
#include "capture.h"
enum { SHO_S_ZERO_BEAM=1u<<19 };
typedef struct {unsigned first,count,zero_beam;} sho_light_span;
typedef struct {sho_light_span *spans;unsigned count,outside_triangles,total_triangles;} sho_light_regions;

static int sho_triangle_zero_beam(const sg_draw *d,const float *vertices){
 if(!d->light||d->target==SG_SHADOW)return 0;
 double h[3][4],margin=0.00001;
 for(unsigned i=0;i<3;i++)for(unsigned c=0;c<4;c++){
  const float *v=vertices+i*13;double value=d->light_matrix[12+c],magnitude=fabs(value);
  for(unsigned k=0;k<3;k++){
   double product=(double)d->light_matrix[k*4+c]*v[k];value+=product;magnitude+=fabs(product);
  }
  if(!isfinite(value)||!isfinite(magnitude)||magnitude>1e10)return 0;
  h[i][c]=value;
  /* Covers cancellation in the original float32 dot and interpolation error.
   * Near any boundary retain the full shader instead of assuming rejection. */
  margin=fmax(margin,magnitude*0.0002+0.00001);
 }
 double maximum_w=-INFINITY,maximum_near=-INFINITY,maximum_far=-INFINITY;
 for(unsigned i=0;i<3;i++){
  maximum_w=fmax(maximum_w,h[i][3]);
  maximum_near=fmax(maximum_near,h[i][2]+h[i][3]);
  maximum_far=fmax(maximum_far,h[i][3]-h[i][2]);
 }
 if(maximum_w<-margin||maximum_near<-2*margin||maximum_far<-2*margin)return 1;
 /* A unit circular cone is inside all these tangent halfspaces. A triangle
  * entirely beyond any plane cannot intersect the beam, even if its interior
  * is much closer to the axis than its vertices. Never use vertex radii alone. */
 static const double normal[16][2]={
  {1,0},{.9238795325112867,.3826834323650898},{.7071067811865476,.7071067811865476},{.3826834323650898,.9238795325112867},
  {0,1},{-.3826834323650898,.9238795325112867},{-.7071067811865476,.7071067811865476},{-.9238795325112867,.3826834323650898},
  {-1,0},{-.9238795325112867,-.3826834323650898},{-.7071067811865476,-.7071067811865476},{-.3826834323650898,-.9238795325112867},
  {0,-1},{.3826834323650898,-.9238795325112867},{.7071067811865476,-.7071067811865476},{.9238795325112867,-.3826834323650898}
 };
 for(unsigned p=0;p<16;p++){
  double minimum=INFINITY;
  for(unsigned i=0;i<3;i++)minimum=fmin(minimum,normal[p][0]*h[i][0]+normal[p][1]*h[i][1]-h[i][3]);
  if(minimum>4*margin)return 1;
 }
 return 0;
}
static int sho_light_regions_build(sho_light_regions *plan,const sg_draw *d,const float *v){
 *plan=(sho_light_regions){0};
 if(!d->light||d->target==SG_SHADOW)return 1;
 if(!v||!d->n||d->n%3)return 0;
 plan->spans=malloc((d->n/3)*sizeof *plan->spans);if(!plan->spans)return 0;
 plan->total_triangles=d->n/3;
 for(unsigned first=0;first<d->n;first+=3){
  unsigned zero=(unsigned)sho_triangle_zero_beam(d,v+first*13);plan->outside_triangles+=zero;
  if(plan->count&&plan->spans[plan->count-1].zero_beam==zero)plan->spans[plan->count-1].count+=3;
  else plan->spans[plan->count++]=(sho_light_span){first,3,zero};
 }
 return 1;
}
static void sho_light_regions_free(sho_light_regions *plan){free(plan->spans);*plan=(sho_light_regions){0};}
#endif
