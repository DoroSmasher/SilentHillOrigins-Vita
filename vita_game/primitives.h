/* Live GE topology conversion. No Vita API: tested on the desktop as well.
 * Sprite rules match sw_sprite() and the working desktop push_sprite():
 * colour/fog from endpoint 1, depth from endpoint 0, affine UVs, and
 * transposed UV axes when exactly one screen axis is reversed. */
#ifndef SHO_LIVE_PRIMITIVES_H
#define SHO_LIVE_PRIMITIVES_H
#include <psprecomp/render.h>
#include <math.h>

typedef void (*sho_emit_triangle)(const psp_vertex v[3], void *opaque);

/* Direct live stream layout for axis-aligned sprites/points. Both emitted
 * triangles have the same XY bounds and magnitude, so their trivial reject
 * is identical, including the conservative non-finite fallback. */
static inline void sho_quad_stream139(float q[4][13],const psp_vertex *a,
                                      const psp_vertex *b,int point){
 float x0,x1,y0,y1;
 const psp_vertex *attr=point?a:b;
 if(point){
  int x=(int)floorf(a->x/(float)PSP_SUBPX)*PSP_SUBPX;
  int y=(int)floorf(a->y/(float)PSP_SUBPX)*PSP_SUBPX;
  x0=x/16.f;x1=(x+PSP_SUBPX)/16.f;
  y0=y/16.f;y1=(y+PSP_SUBPX)/16.f;
 }else{
  int precise=a->precise&&b->precise;
  x0=precise?a->precise_x:a->x/16.f;x1=precise?b->precise_x:b->x/16.f;
  y0=precise?a->precise_y:a->y/16.f;y1=precise?b->precise_y:b->y/16.f;
 }
 q[0][0]=x0;q[0][1]=y0;q[0][2]=a->z/65535.f;
 for(unsigned i=0;i<4;i++)q[0][3+i]=((attr->rgba>>(8*i))&255)/255.f;
 q[0][7]=a->u;q[0][8]=a->v;q[0][9]=attr->fog/255.f;
 q[0][10]=point?a->inv_w:1.f;q[0][11]=point?a->tex_q:1.f;q[0][12]=0;
 for(unsigned k=1;k<4;k++)for(unsigned i=0;i<13;i++)q[k][i]=q[0][i];
 q[1][0]=q[2][0]=x1;q[2][1]=q[3][1]=y1;
 if(!point){
  q[2][7]=b->u;q[2][8]=b->v;
  if((b->x<a->x)!=(b->y<a->y)){
   q[1][8]=b->v;q[3][7]=b->u;
  }else{q[1][7]=b->u;q[3][8]=b->v;}
 }
}

static inline int sho_primitive_room(unsigned used,unsigned count,
                                     unsigned capacity,unsigned required){
 return used<=capacity && required<=capacity-used &&
        count<=65532 && required<=65532-count;
}

static inline void sho_emit_quad(const psp_vertex q[4],sho_emit_triangle emit,void *opaque){
 psp_vertex tri[3]={q[0],q[1],q[2]};emit(tri,opaque);
 tri[1]=q[2];tri[2]=q[3];emit(tri,opaque);
}

static inline void sho_expand_sprite(const psp_vertex *a,const psp_vertex *b,
                                     sho_emit_triangle emit,void *opaque){
 psp_vertex q[4]={*b,*b,*b,*b};
 q[0].x=q[3].x=a->x;q[0].y=q[1].y=a->y;
 q[0].precise_x=q[3].precise_x=a->precise_x;
 q[0].precise_y=q[1].precise_y=a->precise_y;
 for(unsigned i=0;i<4;i++){
  q[i].precise=a->precise&&b->precise;q[i].z=a->z;
  q[i].inv_w=q[i].tex_q=1.f;
 }
 q[0].u=a->u;q[0].v=a->v;
 if((b->x<a->x)!=(b->y<a->y)){
  q[1].u=a->u;q[1].v=b->v;q[3].u=b->u;q[3].v=a->v;
 }else{
  q[1].u=b->u;q[1].v=a->v;q[3].u=a->u;q[3].v=b->v;
 }
 sho_emit_quad(q,emit,opaque);
}

static inline void sho_expand_point(const psp_vertex *v,sho_emit_triangle emit,void *opaque){
 psp_vertex q[4]={*v,*v,*v,*v};
 int x=(int)floorf(v->x/(float)PSP_SUBPX)*PSP_SUBPX;
 int y=(int)floorf(v->y/(float)PSP_SUBPX)*PSP_SUBPX;
 q[0].x=q[3].x=x;q[1].x=q[2].x=x+PSP_SUBPX;
 q[0].y=q[1].y=y;q[2].y=q[3].y=y+PSP_SUBPX;
 for(unsigned i=0;i<4;i++)q[i].precise=0;
 sho_emit_quad(q,emit,opaque);
}

/* Lists may contain many primitives. Incomplete trailing vertices contribute
 * no primitive, matching the GE/software contract. Lines use its shared walker
 * in renderer.c so their pixel coverage is not delegated to GXM line rules. */
static inline int sho_expand_primitives(int primitive,const psp_vertex *v,int count,
                                        sho_emit_triangle emit,void *opaque){
 switch(primitive){
 case PSP_PRIM_POINTS:
  for(int i=0;i<count;i++)sho_expand_point(v+i,emit,opaque);return 1;
 case PSP_PRIM_SPRITES:
  for(int i=0;i+1<count;i+=2)sho_expand_sprite(v+i,v+i+1,emit,opaque);return 1;
 case PSP_PRIM_TRIANGLES:
  for(int i=0;i+2<count;i+=3)emit(v+i,opaque);return 1;
 case PSP_PRIM_TRIANGLE_STRIP:
  for(int i=0;i+2<count;i++){
   psp_vertex tri[3]={v[i+(i&1)],v[i+!(i&1)],v[i+2]};emit(tri,opaque);
  }return 1;
 case PSP_PRIM_TRIANGLE_FAN:
  for(int i=1;i+1<count;i++){
   psp_vertex tri[3]={v[0],v[i],v[i+1]};emit(tri,opaque);
  }return 1;
 default:return 0;
 }
}
#endif
