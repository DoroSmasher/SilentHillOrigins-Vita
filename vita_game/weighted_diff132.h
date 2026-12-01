#ifndef SHO_WEIGHTED_DIFF132_H
#define SHO_WEIGHTED_DIFF132_H
/* Bounded diagnostic only. Never decides cache validity or changes GPU data. */
enum {W132_WEIGHT,W132_POSITION,W132_NORMAL,W132_UV,W132_COLOUR,W132_IGNORED,W132_UNREFERENCED,W132_FIELDS};
typedef struct {
 unsigned bytes[W132_FIELDS],records,first,old_byte,new_byte;
} sho_weighted_diff132;
static int sho_weighted_mark132(unsigned char mask[128],int off,unsigned bytes,unsigned field,unsigned stride){
 if(off<0||!bytes)return 1;
 if((unsigned)off>stride||bytes>stride-(unsigned)off)return 0;
 for(unsigned i=0;i<bytes;i++)mask[off+i]=(unsigned char)field;return 1;
}
static int sho_weighted_compare132(const sho_weighted_key109 *k,const unsigned char *old,
 const unsigned char *now,const unsigned char *idx,sho_weighted_diff132 *out){
 memset(out,0,sizeof *out);out->first=UINT_MAX;
 if(!k->stride||k->stride>128||!k->source_bytes||k->source_bytes>65536||k->source_bytes%k->stride)return 0;
 unsigned char mask[128],used[8192]={0};memset(mask,W132_IGNORED,sizeof mask);
 unsigned wf=(k->vtype>>9)&3,tf=k->vtype&3,nf=(k->vtype>>5)&3,pf=(k->vtype>>7)&3,cf=(k->vtype>>2)&7;
 const unsigned size[]={0,1,2,4};
 if(!sho_weighted_mark132(mask,0,size[wf]*k->bones,W132_WEIGHT,k->stride)||
    !sho_weighted_mark132(mask,k->pos_off,3*size[pf],W132_POSITION,k->stride)||
    !sho_weighted_mark132(mask,k->norm_off,k->want_normal?3*size[nf]:0,W132_NORMAL,k->stride)||
    !sho_weighted_mark132(mask,k->tex_off,2*size[tf],W132_UV,k->stride)||
    !sho_weighted_mark132(mask,k->col_off,cf>=4?(cf==7?4:2):0,W132_COLOUR,k->stride))return 0;
 unsigned records=k->source_bytes/k->stride,isz=(k->vtype>>11)&3;
 if(isz>2||k->index_bytes!=isz*k->count||(isz&&!idx))return 0;
 for(unsigned i=0;i<k->count;i++){
  unsigned x=isz==1?idx[i]:isz==2?(unsigned)idx[2*i]|((unsigned)idx[2*i+1]<<8):i;
  if(x>=records)return 0;used[x>>3]|=(unsigned char)(1u<<(x&7));
 }
 for(unsigned r=0;r<records;r++){
  unsigned changed=0;
  for(unsigned b=0;b<k->stride;b++){
   unsigned off=r*k->stride+b;if(old[off]==now[off])continue;
   unsigned field=(used[r>>3]&(1u<<(r&7)))?mask[b]:W132_UNREFERENCED;
   out->bytes[field]++;changed=1;
   if(out->first==UINT_MAX){out->first=off;out->old_byte=old[off];out->new_byte=now[off];}
  }out->records+=changed;
 }
 return 1;
}
typedef struct {
 sho_weighted_key109 key;sho_weighted_diff132 diff;
 unsigned samples,pending,source,reference,index_changed;uint64_t reference_age;
} sho_weighted_track132;
#define SHO_W132_TRACKS 16u
static void sho_weighted_capture132(const sho_weighted_cache109 *cache,const sho_weighted_key109 *input,
 const unsigned char *src,const unsigned char *idx,sho_weighted_track132 tracks[SHO_W132_TRACKS]){
 sho_weighted_key109 shape=sho_weighted_key131(input);shape.address=shape.index_address=0;
 unsigned track=SHO_W132_TRACKS;
 for(unsigned i=0;i<SHO_W132_TRACKS;i++){
  if(tracks[i].samples&&!memcmp(&tracks[i].key,&shape,sizeof shape)){track=i;break;}
  if(!tracks[i].samples&&track==SHO_W132_TRACKS)track=i;
 }
 if(track==SHO_W132_TRACKS||tracks[track].samples>=4||tracks[track].pending)return;
 const sho_weighted_entry109 *best=NULL;
 for(unsigned i=0;i<SHO_W109_SLOTS;i++){
  const sho_weighted_entry109 *e=cache->e+i;if(!e->valid||!e->raw)continue;
  sho_weighted_key109 other=e->key;other.address=other.index_address=0;
  if(!memcmp(&other,&shape,sizeof shape)&&(!best||e->age>best->age))best=e;
 }
 if(!best)return;
 sho_weighted_diff132 diff;if(!sho_weighted_compare132(input,best->raw,src,idx,&diff))return;
 sho_weighted_track132 *t=tracks+track;t->key=shape;t->diff=diff;t->samples++;t->pending=1;
 t->source=input->address;t->reference=best->key.address;t->reference_age=best->age;t->index_changed=0;
 for(unsigned i=0;i<input->index_bytes;i++)t->index_changed+=best->raw[input->source_bytes+i]!=idx[i];
}
#endif
