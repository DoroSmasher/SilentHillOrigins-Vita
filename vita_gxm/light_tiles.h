/* Conservative per-span beam bounds, computed without divided light coordinates.
 * W=1 in the replay vertex shader. Keep original triangles and interpolate them
 * on GPU; only choose between full light and zero-beam programs in disjoint tiles. */
#ifndef SHO_GXM_LIGHT_TILES_H
#define SHO_GXM_LIGHT_TILES_H
#include <math.h>
#include <string.h>
#include "light_regions.h"
#include "shader_select.h"
#include "pixel_pipeline.h"
enum {SHO_S_SHORT_ADDITIVE=1u<<21,SHO_S_BEAM_REJECT=1u<<22};
static int sho_short_additive_supported(const sg_draw *d,const float *v,float texture_alpha_min){
 float denominator;
 if(!sho_affine_denominator(d,v,&denominator))return 0;
 if(!v||!d->n||d->target==SG_SHADOW||d->light||d->fog||!d->tex_enable||d->tex_func||d->dbl||!d->tcc||texture_alpha_min!=1.f||d->texture_addr<0x04200000||
    !d->blend||d->src!=10||d->dst!=10||d->fixa!=0xFFFFFF||d->fixb!=0xFFFFFF||d->eq||d->write_alpha||!sho_alpha_pass(d->atest,255,d->aref,d->amask))return 0;
 for(unsigned i=0;i<d->n;i++){
  if(v[i*13+6]!=1.f)return 0;
  for(unsigned k=3;k<6;k++)if(!isfinite(v[i*13+k])||v[i*13+k]<0||v[i*13+k]>1)return 0;
 }
 return 1;
}
typedef struct {unsigned x0,y0,x1,y1;} sho_tile_rect; /* exclusive upper bound */
typedef struct {sho_tile_rect full,beam,outside[4];unsigned outside_count;int split;} sho_beam_tiles;
typedef struct {double x,y,h[4];} sho_beam_vertex;
static double sho_beam_plane(sho_beam_vertex v,unsigned plane,double margin){
 if(plane==0)return v.h[3]+margin;
 if(plane==1)return v.h[3]+v.h[2]+2*margin;
 if(plane==2)return v.h[3]-v.h[2]+2*margin;
 double angle=(plane-3)*(6.2831853071795864769/16);
 return v.h[3]-cos(angle)*v.h[0]-sin(angle)*v.h[1]+4*margin;
}
static int sho_beam_clip(sho_beam_vertex *v,unsigned *count,unsigned plane,double margin){
 sho_beam_vertex out[32];unsigned n=0;
 for(unsigned i=0;i<*count;i++){
  sho_beam_vertex a=v[i],b=v[(i+1)%*count];double da=sho_beam_plane(a,plane,margin),db=sho_beam_plane(b,plane,margin);
  if(!isfinite(da)||!isfinite(db))return 0;
  if(da>=0){if(n==32)return 0;out[n++]=a;}
  if((da<0)!=(db<0)){
   if(n==32)return 0;
   double t=da/(da-db);sho_beam_vertex q;
   q.x=a.x+(b.x-a.x)*t;q.y=a.y+(b.y-a.y)*t;
   for(unsigned k=0;k<4;k++)q.h[k]=a.h[k]+(b.h[k]-a.h[k])*t;
   out[n++]=q;
  }
 }
 memcpy(v,out,n*sizeof *v);*count=n;return 1;
}
static int sho_rect_valid(sho_tile_rect r){return r.x0<r.x1&&r.y0<r.y1;}
static void sho_rect_append(sho_beam_tiles *p,sho_tile_rect r){if(sho_rect_valid(r))p->outside[p->outside_count++]=r;}
static inline sho_beam_tiles sho_beam_tiles_build(const sg_draw *d,const float *vertices,unsigned first,unsigned count,int scale,int tile_clip,const unsigned original[4]){
 sho_beam_tiles p={0};unsigned width=d->w*(unsigned)scale,height=d->h*(unsigned)scale;
 p.full=(sho_tile_rect){0,0,(width+31)&~31u,(height+31)&~31u};
 if(tile_clip)p.full=(sho_tile_rect){original[0],original[1],(original[2]+32)&~31u,(original[3]+32)&~31u};
 p.beam=p.full;
 if(!d->light||d->target==SG_SHADOW||!vertices||!count||count%3||!d->guest_w||!d->guest_h)return p;
 double minx=INFINITY,miny=INFINITY,maxx=-INFINITY,maxy=-INFINITY;
 for(unsigned j=first;j<first+count;j+=3){
  sho_beam_vertex v[32];unsigned n=3;double margin=.00001;
  for(unsigned i=0;i<3;i++){
   const float *a=vertices+(j+i)*13;v[i].x=a[0]*width/d->guest_w;v[i].y=a[1]*height/d->guest_h;
   if(!isfinite(v[i].x)||!isfinite(v[i].y))return p;
   for(unsigned c=0;c<4;c++){
    double value=d->light_matrix[12+c],magnitude=fabs(value);
    for(unsigned k=0;k<3;k++){double q=(double)d->light_matrix[k*4+c]*a[k];value+=q;magnitude+=fabs(q);}
    if(!isfinite(value)||!isfinite(magnitude)||magnitude>1e10)return p;
    v[i].h[c]=value;margin=fmax(margin,magnitude*.0002+.00001);
   }
  }
  for(unsigned plane=0;plane<19&&n;plane++)if(!sho_beam_clip(v,&n,plane,margin))return p;
  for(unsigned i=0;i<n;i++){minx=fmin(minx,v[i].x);miny=fmin(miny,v[i].y);maxx=fmax(maxx,v[i].x);maxy=fmax(maxy,v[i].y);}
 }
 /* Keep two physical pixels around every bound, then expand to whole tiles.
  * Bounds outside the viewport are clamped in double before integer conversion. */
 if(minx==INFINITY)p.beam=(sho_tile_rect){p.full.x0,p.full.y0,p.full.x0,p.full.y0};
 else {
  double x0=fmax(p.full.x0,fmin(p.full.x1,minx-2)),y0=fmax(p.full.y0,fmin(p.full.y1,miny-2));
  double x1=fmax(p.full.x0,fmin(p.full.x1,maxx+2)),y1=fmax(p.full.y0,fmin(p.full.y1,maxy+2));
  p.beam=(sho_tile_rect){((unsigned)floor(x0))&~31u,((unsigned)floor(y0))&~31u,((unsigned)ceil(x1)+31)&~31u,((unsigned)ceil(y1)+31)&~31u};
 }
 sho_tile_rect f=p.full,b=p.beam;
 if(!sho_rect_valid(b)){p.outside[0]=f;p.outside_count=1;p.split=1;return p;}
 sho_rect_append(&p,(sho_tile_rect){f.x0,f.y0,f.x1,b.y0});
 sho_rect_append(&p,(sho_tile_rect){f.x0,b.y1,f.x1,f.y1});
 sho_rect_append(&p,(sho_tile_rect){f.x0,b.y0,b.x0,b.y1});
 sho_rect_append(&p,(sho_tile_rect){b.x1,b.y0,f.x1,b.y1});
 /* Do not multiply submission for a tiny excluded area. This is a cost heuristic,
  * not a geometric proof: every applied split remains conservative. */
 double area=(double)(f.x1-f.x0)*(f.y1-f.y0),lit=(double)(b.x1-b.x0)*(b.y1-b.y0);
 p.split=p.outside_count&&lit<=area*.75;
 return p;
}
#endif
