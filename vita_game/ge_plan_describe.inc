/* Read only fields needed by the planners from the immutable PRIM bank.
 * Loading the entire GE twice per PRIM copied counters/census/lights and
 * invalidated execution caches just to inspect a few registers. No live RAM
 * or aliased struct pointer is used here; memcpy scalar loads are alignment-
 * safe, and offsetof follows this translation unit's actual frozen ABI. */
#include <stddef.h>
#define PLAN161_TL(member) ({ __typeof__(g_tl.member) value_; \
 memcpy(&value_,v->record->state+offsetof(__typeof__(g_tl),member),sizeof value_); value_; })
#define PLAN161_GE(member) ({ __typeof__(g_ge.member) value_; \
 memcpy(&value_,v->record->state+sizeof g_tl+offsetof(__typeof__(g_ge),member),sizeof value_); value_; })
#define PLAN161_COPY(out,member,bytes) \
 memcpy((out),v->record->state+offsetof(__typeof__(g_tl),member),(bytes))

int sho_ge_region197_describe(const sho_prim161_view *v,sho_region197_desc *d){
 if(!v||!v->record||v->record->primitive>6||v->record->state_bytes!=psp_ge_state_size())return 0;
 const uint32_t vt=PLAN161_GE(vtype),va=PLAN161_GE(vaddr);
 *d=(sho_region197_desc){ge_fb_address(PLAN161_GE(fbp)),PLAN161_GE(fbw),PLAN161_GE(fbfmt),
     PLAN161_GE(sc_x0),PLAN161_GE(sc_y0),PLAN161_GE(sc_x1),PLAN161_GE(sc_y1)};
 unsigned n=v->record->count;
 if(VT_THROUGH(vt)&&!VT_INDEX(vt)&&!VT_WEIGHT(vt)&&VT_MORPH(vt)==1&&
    ((v->record->primitive==0&&n==1)||(v->record->primitive==6&&n==2))){
  int co,po,to,no,stride=vertex_layout(vt,&co,&po,&to,&no);
  if(stride>0&&po>=0&&(VT_POS(vt)==2||VT_POS(vt)==3)){
   float lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};int known=1;
   for(unsigned i=0;i<n;i++){
    uint64_t address=(uint64_t)va+(uint64_t)i*stride+po;
    unsigned sz=VT_POS(vt)==2?4:8;
    const void *raw=address<=UINT32_MAX?sho_prim161_read(v->bank,v->record,(uint32_t)address,sz):NULL;
    if(!raw){known=0;break;}
    float xy[2];if(sz==4){int16_t q[2];memcpy(q,raw,4);xy[0]=q[0];xy[1]=q[1];}else memcpy(xy,raw,8);
    for(unsigned k=0;k<2;k++){
     if(!isfinite(xy[k])||xy[k]<-2048||xy[k]>2047){known=0;break;}
     if(xy[k]<lo[k])lo[k]=xy[k];if(xy[k]>hi[k])hi[k]=xy[k];
    }
   }
   if(known){
    int x0=(int)floorf(lo[0]),y0=(int)floorf(lo[1]);
    int x1=(int)ceilf(hi[0]+1),y1=(int)ceilf(hi[1]+1);
    sho_region197_desc full=*d;
    if(x0>d->x0)d->x0=x0;if(y0>d->y0)d->y0=y0;
    if(x1<d->x1)d->x1=x1;if(y1<d->y1)d->y1=y1;
    if(d->x1<d->x0||d->y1<d->y0)*d=full;
   }
  }
 }
 return 1;
}
int sho_ge_fog191_describe(const sho_prim161_view *v,sho_fog191_desc *d){
 memset(d,0,sizeof *d);
 if(!v||!v->record||v->record->primitive>6||v->record->state_bytes!=psp_ge_state_size())return 0;
 const uint32_t vt=PLAN161_GE(vtype);
 d->target=ge_fb_address(PLAN161_GE(fbp));d->depth=ge_fb_address(PLAN161_GE(zbp));
 d->stride=PLAN161_GE(fbw);d->fmt=PLAN161_GE(fbfmt);
 d->primitive=v->record->primitive;d->count=v->record->count;
 d->va=PLAN161_GE(vaddr);d->ia=VT_INDEX(vt)?PLAN161_GE(iaddr):0;d->vtype=vt;
 d->texture=PLAN161_GE(tex_enable)?PLAN161_GE(tex_addr):0;
 const sho_prim161_span *a=sho_prim161_find(v->bank,v->record,d->va,1);
 const sho_prim161_span *b=VT_INDEX(vt)?sho_prim161_find(v->bank,v->record,d->ia,1):NULL;
 if(!a||(VT_INDEX(vt)&&!b))return 0;
 d->va_version=a->generation;d->ia_version=b?b->generation:0;
 PLAN161_COPY(d->position,world,48);PLAN161_COPY(d->position+12,view,48);PLAN161_COPY(d->position+24,proj,64);
 if(VT_WEIGHT(vt))PLAN161_COPY(d->position+40,bone,VT_WCOUNT(vt)*12*sizeof(float));
 if(VT_MORPH(vt)>1)PLAN161_COPY(d->position+136,morph_w,VT_MORPH(vt)*sizeof(float));
 d->viewport[0]=PLAN161_TL(vp_xs);d->viewport[1]=PLAN161_TL(vp_ys);
 d->viewport[2]=PLAN161_TL(vp_xc)-PLAN161_TL(off_x);d->viewport[3]=PLAN161_TL(vp_yc)-PLAN161_TL(off_y);
 d->viewport[4]=PLAN161_TL(vp_zs);d->viewport[5]=PLAN161_TL(vp_zc);
 d->scissor[0]=PLAN161_GE(sc_x0);d->scissor[1]=PLAN161_GE(sc_y0);d->scissor[2]=PLAN161_GE(sc_x1);d->scissor[3]=PLAN161_GE(sc_y1);
 d->clear=PLAN161_TL(clear_mode);d->clear_z=PLAN161_TL(clear_z);d->ztest=PLAN161_TL(ztest_enable);d->zwrite=!PLAN161_TL(zwrite_off);
 d->zfunc=PLAN161_TL(ztest_func);d->cull=PLAN161_TL(cull_enable)|(PLAN161_TL(cull_ccw)<<1);d->clamp=PLAN161_TL(depth_clamp);
 d->stencil=PLAN161_TL(blend.stencil_test);d->mask=PLAN161_TL(blend.pixel_mask);d->alpha_ref=PLAN161_TL(blend.alpha_ref);
 return 1;
}
#undef PLAN161_TL
#undef PLAN161_GE
#undef PLAN161_COPY
