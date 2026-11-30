/* A2: semantic bone-palette and delta-morph controllers. Object addresses are
 * ABI inputs, not an emulated register file. RenderWare resource callbacks
 * remain engine-owned; no meshes, materials or object selection are rebuilt. */
#include "a2_host.h"
#ifdef SHO_A2_VECTOR_TEST
#include "tests/particle_vector_test.h"
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif
typedef union {float f[16];uint32_t word[16];} a2_matrix;

static void palette_product(a2_matrix *out,const a2_matrix *left,const a2_matrix *right){
 a2_matrix l=*left,r=*right,d;
 l.f[3]=l.f[7]=l.f[11]=r.f[3]=r.f[7]=r.f[11]=0;
 l.f[15]=r.f[15]=1;
#if defined(__ARM_NEON) || defined(SHO_A2_VECTOR_TEST)
 const float32x4_t r0=vld1q_f32(r.f),r1=vld1q_f32(r.f+4),r2=vld1q_f32(r.f+8),r3=vld1q_f32(r.f+12);
 for(unsigned row=0;row<4;row++){
  float32x4_t x=vaddq_f32(vmulq_f32(vdupq_n_f32(l.f[row*4]),r0),vmulq_f32(vdupq_n_f32(l.f[row*4+1]),r1));
  x=vaddq_f32(x,vmulq_f32(vdupq_n_f32(l.f[row*4+2]),r2));
  x=vaddq_f32(x,vmulq_f32(vdupq_n_f32(l.f[row*4+3]),r3));vst1q_f32(d.f+row*4,x);
 }
#else
 for(unsigned row=0;row<4;row++)for(unsigned col=0;col<4;col++)
  d.f[row*4+col]=((l.f[row*4]*r.f[col]+l.f[row*4+1]*r.f[4+col])+
   l.f[row*4+2]*r.f[8+col])+l.f[row*4+3]*r.f[12+col];
#endif
 *out=d;
}
static void frame_product(a2_matrix *out,const a2_matrix *left,const a2_matrix *right){
 a2_matrix d;
 for(unsigned row=0;row<4;row++)for(unsigned col=0;col<3;col++){
  float x=(left->f[row*4]*right->f[col]+left->f[row*4+1]*right->f[4+col])+left->f[row*4+2]*right->f[8+col];
  d.f[row*4+col]=row==3?x+right->f[12+col]:x;
 }
 d.word[3]=left->word[3]&right->word[3];d.f[7]=d.f[11]=0;d.f[15]=1;*out=d;
}
static void sync_frame_children(uint32_t frame,unsigned inherited){
 for(;frame;frame=a2_word(frame+0x9c)){
  uint8_t *tag=a2_span(frame+3,1);unsigned flags=inherited|*tag;
  if(flags&4){
   frame_product(a2_span(frame+0x50,64),a2_span(frame+0x10,64),a2_span(a2_word(frame+4)+0x50,64));
   a2_mark(frame+0x50,64);*tag&=0xfb;a2_mark(frame+3,1);
  }
  sync_frame_children(a2_word(frame+0x98),flags);
 }
}
static a2_matrix *frame_world(uint32_t frame){
 uint32_t root=a2_word(frame+0xa0);uint8_t *tag=a2_span(root+3,1);
 if(*tag&1){
  const unsigned flags=*tag;
  if(flags&4){memcpy(a2_span(root+0x50,64),a2_span(root+0x10,64),64);a2_mark(root+0x50,64);}
  sync_frame_children(a2_word(root+0x98),flags);*tag=flags&0xfa;a2_mark(root+3,1);
 }
 return a2_span(frame+0x50,64);
}
static void frame_inverse(a2_matrix *out,const a2_matrix *src){
 const a2_matrix s=*src;const float *m=s.f;float *d=out->f;
 if(a2_word(a2_word(0x08cf8634u)+a2_word(0x08d8ab60u)+4)&0x20000u&s.word[3]){*out=s;return;}
 if((s.word[3]&3)==3){
  for(unsigned r=0;r<3;r++)for(unsigned c=0;c<3;c++)d[r*4+c]=m[c*4+r];
  for(unsigned c=0;c<3;c++)d[12+c]=-((m[12]*m[c*4]+m[13]*m[c*4+1])+m[14]*m[c*4+2]);
  out->word[3]=3;
 }else{
  float c0=m[5]*m[10]-m[6]*m[9],c1=m[2]*m[9]-m[1]*m[10],c2=m[1]*m[6]-m[2]*m[5];
  float det=(c0*m[0]+c1*m[4])+c2*m[8],scale=det==0?1.0f:1.0f/det;
  d[0]=c0*scale;d[1]=c1*scale;d[2]=c2*scale;
  d[4]=(m[6]*m[8]-m[4]*m[10])*scale;d[5]=(m[0]*m[10]-m[2]*m[8])*scale;d[6]=(m[2]*m[4]-m[0]*m[6])*scale;
  d[8]=(m[4]*m[9]-m[5]*m[8])*scale;d[9]=(m[1]*m[8]-m[0]*m[9])*scale;d[10]=(m[0]*m[5]-m[1]*m[4])*scale;
  d[12]=-((m[12]*d[0]+m[13]*d[4])+m[14]*d[8]);
  d[13]=-(((m[12]*c1)*scale+m[13]*d[5])+m[14]*d[9]);
  d[14]=-(((m[12]*c2)*scale+m[13]*d[6])+m[14]*d[10]);out->word[3]=0;
 }
}
void sho_build_bone_palette_entry(void){
 const uint32_t atomic=r_a0,context=r_a1;a2_begin(0x08951530u);
 uint32_t skin=a2_word(a2_word(atomic+0x18)+a2_word(0x08cf8088u));
 uint32_t hierarchy=a2_word(atomic+a2_word(0x08cf8084u));
 uint32_t bind=a2_word(skin+0xc),output=a2_word(0x08cf808cu);
 if(!hierarchy){
  int32_t count=(int32_t)a2_word(skin);
  for(int32_t i=0;i<count;i++){
   a2_matrix *m=a2_span(output+i*64u,64);
   for(unsigned r=0;r<4;r++)for(unsigned c=0;c<3;c++)m->f[r*4+c]=r==c?1:0;
   m->word[3]|=0x20003u;a2_mark(output+i*64u,64);
  }
 }else{
  unsigned flags=a2_word(hierarchy);uint32_t inv_addr=a2_word(0x08cf80dcu),temp_addr=a2_word(0x08cf80e0u);
  a2_matrix local;
  if(!(flags&2)&&(flags&0x4000)){
   unsigned slot=*(uint16_t*)a2_span(context+0x1e,2);
   local=*(a2_matrix*)a2_span(a2_word(context+0x68+slot*0x20),64);
  }else{frame_inverse(a2_span(inv_addr,64),frame_world(a2_word(atomic+4)));a2_mark(inv_addr,64);}
  for(int32_t i=0;i<(int32_t)a2_word(hierarchy+4);i++,bind+=64,output+=64){
   a2_matrix *inverse_bind=a2_span(bind,64),*tmp=a2_span(temp_addr,64),*dst=a2_span(output,64);
   if(!(flags&2)&&(flags&0x4000)){
    a2_matrix first;palette_product(&first,&local,inverse_bind);
    palette_product(dst,&first,a2_span(a2_word(hierarchy+8)+i*64u,64));
   }else{
    a2_matrix *bone=(flags&2)?frame_world(a2_word(a2_word(hierarchy+0x10)+i*16u+0xc)):
     a2_span(a2_word(hierarchy+8)+i*64u,64);
    palette_product(tmp,inverse_bind,bone);a2_mark(temp_addr,64);
    palette_product(dst,tmp,a2_span(inv_addr,64));
   }
   a2_mark(output,64);
  }
 }
 r_v0=1;
}

static void morph_float_run(uint32_t dst,uint32_t src,unsigned elements,float weight){
 float *d=a2_span(dst,elements*4),*s=a2_span(src,elements*4);unsigned k=0;
 /* Vectorise only independent source/destination spans. Overlapping buffers
  * retain the ordered native scalar updates; no recompiled fallback. */
#if defined(__ARM_NEON) || defined(SHO_A2_VECTOR_TEST)
 uint32_t da=dst&PSP_ADDR_MASK,sa=src&PSP_ADDR_MASK;
 if((uint64_t)da+elements*4<=sa||(uint64_t)sa+elements*4<=da){
  float32x4_t w=vdupq_n_f32(weight);
  for(;k+4<=elements;k+=4)vst1q_f32(d+k,vaddq_f32(vld1q_f32(d+k),vmulq_f32(w,vld1q_f32(s+k))));
 }
#endif
 for(;k<elements;k++)d[k]=d[k]+weight*s[k];
 a2_mark(dst,elements*4);
}
static void morph_channel(uint32_t desc,uint32_t dst,uint32_t src,unsigned width,float weight){
 unsigned output=0,packed=0;
 for(unsigned run=0;run<a2_word(desc+0x14);run++){
  unsigned code=*(uint8_t*)a2_span(a2_word(desc+0x10)+run,1),count=code&0x7f;
  if(!(code&0x80)){output+=count;continue;}
  if(!count)continue;
  morph_float_run(dst+output*width*4,src+packed*width*4,count*width,weight);
  output+=count;packed+=count;
 }
}
/* core split P4: the weights applied to the geometry, returning the next callback (interp+8) */
uint32_t sho_delta_morph_apply(uint32_t atomic){
 uint32_t geometry=a2_word(atomic+0x18),morph=a2_word(geometry+a2_word(0x08cf7fd8u));
 uint32_t interp=atomic+a2_word(0x08cf7fe0u);
 if(morph&&a2_word(interp)){
  uint32_t target=a2_word(geometry+0x5c),pos=a2_word(target+0x14),normal=a2_word(target+0x18);
  uint32_t colour=a2_word(geometry+0x30),uv=a2_word(geometry+0x34);
  for(unsigned i=0;i<a2_word(morph);i++){
   uint32_t cached=a2_word(morph+8)+i*4;float now=a2_float(a2_word(interp)+i*4),old=a2_float(cached);
   if(now!=old){
    float delta=now-old;uint32_t desc=a2_word(morph+4)+i*64;
    uint32_t sources[4]={a2_word(desc+0x20),a2_word(desc+0x24),a2_word(desc+0x28),a2_word(desc+0x2c)};
    uint32_t lock[]={geometry,a2_word(desc+0xc)};a2_engine(0x0895c54cu,lock,2);
    if(a2_word(desc+8)&2)morph_channel(desc,pos,sources[0],3,delta);
    if(a2_word(desc+8)&16)morph_channel(desc,normal,sources[1],3,delta);
    if(a2_word(desc+8)&8){
     /* Colour weights are read after geometry lock, just like the engine. */
     unsigned output=0,packed=0;
     for(unsigned run=0;run<a2_word(desc+0x14);run++){
      unsigned code=*(uint8_t*)a2_span(a2_word(desc+0x10)+run,1),n=code&127;
      if(!(code&128)){output+=n;continue;}
      for(unsigned v=0;v<n;v++){
       uint8_t *d=a2_span(colour+(output+v)*4,4),*s=a2_span(sources[2]+(packed+v)*4,4);
       float before=a2_float(a2_word(morph+8)+i*4),after=a2_float(a2_word(interp)+i*4);
       for(int c=3;c>=0;c--)d[c]-=(uint8_t)a2_colour_integer(before*s[c]);
       for(int c=3;c>=0;c--)d[c]+=(uint8_t)a2_colour_integer(after*s[c]);
      }
      a2_mark(colour+output*4,n*4);output+=n;packed+=n;
     }
    }
    if(a2_word(desc+8)&4)morph_channel(desc,uv,sources[3],2,delta);
    a2_engine(0x0895c9a0u,&geometry,1);
    now=a2_float(a2_word(interp)+i*4);cached=a2_word(morph+8)+i*4;
   }
   a2_store_float(cached,now);
  }
 }
 return a2_word(interp+8);
}
void sho_apply_delta_morph_entry(void){
 uint32_t atomic=r_a0;a2_begin(0x089487acu);
 const uint32_t next=sho_delta_morph_apply(atomic);
 a2_engine(next,&atomic,1);r_v0=atomic;
}
void psp_func_08951530(void){sho_build_bone_palette_entry();}
void psp_func_089487AC(void){sho_apply_delta_morph_entry();}
