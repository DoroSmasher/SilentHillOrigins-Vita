#include "native_asset_loader.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
 native_fog_texture view;SceGxmTexture texture;native_gpu_allocation pixels;
 native_gpu_allocator allocator;
} loaded_texture;
typedef struct {
 native_world_mesh view;native_gpu_allocation vertices,indices;native_gpu_allocator allocator;
} loaded_mesh;
typedef struct {native_world_material view;native_asset_store *assets;uint64_t texture_id,texture_revision;} loaded_material;
static int allocator_valid(const native_gpu_allocator *a){return a&&a->allocate&&a->release;}
static int allocate(const native_gpu_allocator *a,size_t bytes,size_t alignment,native_gpu_allocation *allocation){
 memset(allocation,0,sizeof *allocation);
 int rc=a->allocate(a->context,bytes,alignment,allocation);if(rc<0)return rc;
 if(!allocation->pixels||allocation->bytes<bytes||(uintptr_t)allocation->pixels%alignment){
  if(allocation->pixels)a->release(a->context,*allocation);memset(allocation,0,sizeof *allocation);return NATIVE_FOG_BAD_INPUT;
 }
 return 0;
}
static void dispose_texture(void *ctx,const void *data,size_t bytes){
 (void)ctx;(void)bytes;loaded_texture *t=(loaded_texture*)data;
 t->allocator.release(t->allocator.context,t->pixels);free(t);
}
static void dispose_mesh(void *ctx,const void *data,size_t bytes){
 (void)ctx;(void)bytes;loaded_mesh *m=(loaded_mesh*)data;
 m->allocator.release(m->allocator.context,m->indices);m->allocator.release(m->allocator.context,m->vertices);free(m);
}
static void dispose_material(void *ctx,const void *data,size_t bytes){
 (void)ctx;(void)bytes;loaded_material *m=(loaded_material*)data;
 native_assets_release(m->assets,NATIVE_ASSET_TEXTURE,m->texture_id,m->texture_revision);free(m);
}
int native_load_texture(native_asset_store *assets,const native_gpu_allocator *allocator,uint64_t id,uint64_t revision,
 const native_image_source *image,unsigned linear,unsigned repeat){
 if(!assets||!allocator_valid(allocator)||!id||!revision||!image||!image->width||!image->height||image->width>4096||image->height>4096||linear>1||repeat>1)return NATIVE_FOG_BAD_INPUT;
 /* Repeat resources use the ordinary linear descriptor with power-of-two
    dimensions. Arbitrary-stride descriptors are kept for clamped images. */
 if(repeat&&((image->width&(image->width-1))||(image->height&(image->height-1))))return NATIVE_FOG_BAD_INPUT;
 size_t count=(size_t)image->width*image->height;uint32_t *rgba=malloc(count*sizeof *rgba);if(!rgba)return NATIVE_FOG_CAPACITY;
 if(native_image_decode(image,rgba,count)<0){free(rgba);return NATIVE_FOG_BAD_INPUT;}
 loaded_texture *t=calloc(1,sizeof *t);if(!t){free(rgba);return NATIVE_FOG_CAPACITY;}t->allocator=*allocator;
 unsigned pitch=(image->width+7u)&~7u;size_t size=(size_t)pitch*image->height*4;
 int rc=allocate(allocator,size,16,&t->pixels);if(rc<0){free(rgba);free(t);return rc;}
 memset(t->pixels.pixels,0,size);
 for(unsigned y=0;y<image->height;y++)memcpy((uint32_t*)t->pixels.pixels+(size_t)y*pitch,rgba+(size_t)y*image->width,image->width*4);
 free(rgba);
 if(repeat)rc=sceGxmTextureInitLinear(&t->texture,t->pixels.pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,image->width,image->height,0);
 else rc=sceGxmTextureInitLinearStrided(&t->texture,t->pixels.pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,image->width,image->height,pitch*4);
 if(rc<0){dispose_texture(NULL,t,sizeof t->view);return rc;}
 /* LINEAR_STRIDED stores its stride in the generic min-filter bit positions.
    Its mag filter controls both scales; SetMinFilter is unsupported even for
    POINT. Configure the shared filter directly, preserving every other error. */
 if(repeat){rc=sceGxmTextureSetMinFilter(&t->texture,linear?SCE_GXM_TEXTURE_FILTER_LINEAR:SCE_GXM_TEXTURE_FILTER_POINT);if(rc<0){dispose_texture(NULL,t,sizeof t->view);return rc;}}
 rc=sceGxmTextureSetMagFilter(&t->texture,linear?SCE_GXM_TEXTURE_FILTER_LINEAR:SCE_GXM_TEXTURE_FILTER_POINT);
 if(rc>=0)rc=sceGxmTextureSetUAddrMode(&t->texture,repeat?SCE_GXM_TEXTURE_ADDR_REPEAT:SCE_GXM_TEXTURE_ADDR_CLAMP);
 if(rc>=0)rc=sceGxmTextureSetVAddrMode(&t->texture,repeat?SCE_GXM_TEXTURE_ADDR_REPEAT:SCE_GXM_TEXTURE_ADDR_CLAMP);
 if(rc<0){dispose_texture(NULL,t,sizeof t->view);return rc;}
 t->view=(native_fog_texture){id,revision,&t->texture,t->pixels.pixels,size};
 rc=native_assets_publish(assets,NATIVE_ASSET_TEXTURE,id,revision,&t->view,sizeof t->view,dispose_texture,NULL);
 if(rc<0)dispose_texture(NULL,t,sizeof t->view);return rc;
}
static unsigned triangle_index(const native_model_source *s,unsigned i){return s->indices?s->indices[i]:i;}
static int upload_mesh(native_asset_store *assets,const native_gpu_allocator *allocator,uint64_t id,uint64_t revision,native_world_mesh check){
 int rc=native_world_mesh_prepare(&check);if(rc<0)return rc;
 loaded_mesh *m=calloc(1,sizeof *m);if(!m)return NATIVE_FOG_CAPACITY;m->allocator=*allocator;
 rc=allocate(allocator,check.vertex_bytes,16,&m->vertices);if(rc<0){free(m);return rc;}
 rc=allocate(allocator,check.index_bytes,16,&m->indices);
 if(rc<0){allocator->release(allocator->context,m->vertices);free(m);return rc;}
 memcpy(m->vertices.pixels,check.vertices,check.vertex_bytes);memcpy(m->indices.pixels,check.indices,check.index_bytes);
 m->view=check;m->view.vertices=m->vertices.pixels;m->view.indices=m->indices.pixels;
 rc=native_world_mesh_prepare(&m->view);if(rc<0){dispose_mesh(NULL,m,sizeof m->view);return rc;}
 rc=native_assets_publish(assets,NATIVE_ASSET_MESH,id,revision,&m->view,sizeof m->view,dispose_mesh,NULL);
 if(rc<0)dispose_mesh(NULL,m,sizeof m->view);return rc;
}
int native_load_mesh(native_asset_store *assets,const native_gpu_allocator *allocator,uint64_t id,uint64_t revision,const native_model_source *s){
 if(!assets||!allocator_valid(allocator)||!id||!revision||!s||!s->positions||!s->vertex_count||s->vertex_count>65536||
    s->vertex_count>s->position_floats/3||s->weights_per_vertex>8||s->triangle_strip>1||
    (s->normals&&s->vertex_count>s->normal_floats/3)||(s->uvs&&s->vertex_count>s->uv_floats/2)||(s->colours&&s->vertex_count>s->colour_floats/4)||
    (s->weights_per_vertex&&(!s->weights||!s->bones||s->vertex_count>s->weight_floats/s->weights_per_vertex||s->vertex_count>s->bone_bytes/s->weights_per_vertex)))return NATIVE_FOG_BAD_INPUT;
 size_t count=s->indices?s->index_count:s->vertex_count;
 if(count<3||count>196608||(!s->triangle_strip&&count%3))return NATIVE_FOG_BAD_INPUT;
 for(size_t i=0;i<count;i++)if(triangle_index(s,(unsigned)i)>=s->vertex_count)return NATIVE_FOG_BAD_INPUT;
 size_t capacity=s->triangle_strip?(count-2)*3:count;
 native_world_vertex *v=calloc(s->vertex_count,sizeof *v);uint16_t *ix=malloc(capacity*sizeof *ix);
 if(!v||!ix){free(v);free(ix);return NATIVE_FOG_CAPACITY;}
 for(unsigned i=0;i<s->vertex_count;i++){
  memcpy(v[i].position,s->positions+i*3,sizeof v[i].position);
  if(s->normals)memcpy(v[i].normal,s->normals+i*3,sizeof v[i].normal);
  if(s->uvs)memcpy(v[i].uv,s->uvs+i*2,sizeof v[i].uv);
  if(s->colours)memcpy(v[i].colour,s->colours+i*4,sizeof v[i].colour);else for(unsigned j=0;j<4;j++)v[i].colour[j]=1;
  for(unsigned j=0;j<s->weights_per_vertex;j++){v[i].weights[j]=s->weights[i*s->weights_per_vertex+j];v[i].bones[j]=(float)s->bones[i*s->weights_per_vertex+j];}
 }
 unsigned n=0;
 if(s->triangle_strip)for(unsigned i=2;i<count;i++){
  unsigned a=triangle_index(s,i-2),b=triangle_index(s,i-1),c=triangle_index(s,i);
  if(a==b||a==c||b==c)continue;
  ix[n++]=(uint16_t)(i&1?b:a);ix[n++]=(uint16_t)(i&1?a:b);ix[n++]=(uint16_t)c;
 }else{for(unsigned i=0;i<count;i++)ix[n++]=(uint16_t)triangle_index(s,i);}
 if(!n){free(v);free(ix);return NATIVE_FOG_BAD_INPUT;}
 native_world_mesh check={.vertices=v,.vertex_bytes=(size_t)s->vertex_count*sizeof *v,.indices=ix,.index_bytes=(size_t)n*sizeof *ix,.vertex_count=s->vertex_count,.index_count=n,.skinned=s->weights_per_vertex!=0};
 int rc=upload_mesh(assets,allocator,id,revision,check);free(v);free(ix);return rc;
}
int native_load_material(native_asset_store *assets,uint64_t id,uint64_t revision,const native_material_source *s){
 if(!assets||!s||!id||!revision||(s->cull!=SCE_GXM_CULL_NONE&&s->cull!=SCE_GXM_CULL_CW&&s->cull!=SCE_GXM_CULL_CCW))return NATIVE_FOG_BAD_INPUT;
 for(unsigned j=0;j<4;j++)if(!isfinite(s->colour[j])||s->colour[j]<0||s->colour[j]>1)return NATIVE_FOG_BAD_INPUT;
 if(!isfinite(s->alpha_cutoff)||s->alpha_cutoff<0||s->alpha_cutoff>1)return NATIVE_FOG_BAD_INPUT;
 int rc=native_assets_retain(assets,NATIVE_ASSET_TEXTURE,s->texture_id,s->texture_revision);if(rc<0)return rc;
 size_t bytes=0;const native_fog_texture *texture=native_assets_get(assets,NATIVE_ASSET_TEXTURE,s->texture_id,s->texture_revision,&bytes);
 if(!texture||bytes!=sizeof *texture||texture->asset_id!=s->texture_id||texture->revision!=s->texture_revision){native_assets_release(assets,NATIVE_ASSET_TEXTURE,s->texture_id,s->texture_revision);return NATIVE_FOG_ASSET_MISMATCH;}
 loaded_material *m=calloc(1,sizeof *m);if(!m){native_assets_release(assets,NATIVE_ASSET_TEXTURE,s->texture_id,s->texture_revision);return NATIVE_FOG_CAPACITY;}
 m->assets=assets;m->texture_id=s->texture_id;m->texture_revision=s->texture_revision;
 m->view.texture=texture->texture;m->view.texture_pixels=texture->pixels;m->view.texture_bytes=texture->bytes;m->view.cull=s->cull;m->view.alpha_cutoff=s->alpha_cutoff;memcpy(m->view.colour,s->colour,sizeof s->colour);
 rc=native_assets_publish(assets,NATIVE_ASSET_MATERIAL,id,revision,&m->view,sizeof m->view,dispose_material,NULL);
 if(rc<0)dispose_material(NULL,m,sizeof m->view);return rc;
}
static uint32_t raster_word(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
int native_load_mesh_file(native_asset_store *assets,const native_gpu_allocator *allocator,uint64_t id,uint64_t revision,
 const void *data,size_t bytes,native_mesh_binding *binding){
 _Static_assert(sizeof(native_world_vertex)==112,"SHONMSH1 vertex ABI");
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error SHONMSH1 requires explicit float conversion on big-endian hosts
#endif
 if(!assets||!allocator_valid(allocator)||!id||!revision||!data||bytes<64||!binding)return NATIVE_FOG_BAD_INPUT;
 const unsigned char *p=data;if(memcmp(p,"SHONMSH1",8))return NATIVE_FOG_BAD_INPUT;
 unsigned vertices=raster_word(p+8),indices=raster_word(p+12),weights=raster_word(p+16);
 native_mesh_binding result={.resource_id=raster_word(p+24),.split_order=raster_word(p+28),.material_slot=raster_word(p+20),.palette_count=raster_word(p+48)};
 if(!vertices||vertices>65536||!indices||indices>196608||indices%3||(weights!=0&&weights!=8)||!result.resource_id||
    result.palette_count>8||(weights&&!result.palette_count)||(!weights&&result.palette_count)||raster_word(p+52)||raster_word(p+56)||raster_word(p+60))return NATIVE_FOG_BAD_INPUT;
 for(unsigned i=0;i<8;i++){
  result.palette[i]=(uint16_t)(p[32+i*2]|(unsigned)p[33+i*2]<<8);
  if(i>=result.palette_count&&result.palette[i])return NATIVE_FOG_BAD_INPUT;
  for(unsigned j=0;j<i&&i<result.palette_count;j++)if(result.palette[i]==result.palette[j])return NATIVE_FOG_BAD_INPUT;
 }
 size_t vb=(size_t)vertices*sizeof(native_world_vertex),ib=(size_t)indices*2;
 if(bytes!=64+vb+ib)return NATIVE_FOG_BAD_INPUT;
 native_world_vertex *v=malloc(vb);uint16_t *ix=malloc(ib);
 if(!v||!ix){free(v);free(ix);return NATIVE_FOG_CAPACITY;}
 memcpy(v,p+64,vb);memcpy(ix,p+64+vb,ib);
 int rc=0;
 if(weights)for(unsigned i=0;i<vertices;i++)for(unsigned j=0;j<8;j++){
  if(!isfinite(v[i].bones[j])||v[i].bones[j]<0||v[i].bones[j]>=result.palette_count){rc=NATIVE_FOG_BAD_INPUT;goto done;}
 }
 native_world_mesh mesh={.vertices=v,.vertex_bytes=vb,.indices=ix,.index_bytes=ib,.vertex_count=vertices,.index_count=indices,.skinned=weights!=0};
 rc=upload_mesh(assets,allocator,id,revision,mesh);
 if(rc>=0)*binding=result;
done:
 free(v);free(ix);return rc;
}
static int raster_read(const native_raster_reader *r,uint32_t address,void *out,size_t bytes){
 return r&&r->read&&address>=r->address_min&&address<r->address_limit&&bytes<=r->address_limit-address&&r->read(r->context,address,out,bytes)==0;
}
int native_load_raster(native_asset_store *assets,const native_gpu_allocator *allocator,uint64_t id,uint64_t revision,
 const native_raster_reader *r,uint32_t raster,unsigned linear,unsigned repeat){
 if(!assets||!allocator_valid(allocator)||!id||!revision||!r||linear>1||repeat>1||r->palette_format>NATIVE_IMAGE_RGBA4444)return NATIVE_FOG_BAD_INPUT;
 unsigned char header[36],plugin[88];
 if(!raster_read(r,raster,header,sizeof header)||r->plugin_offset>UINT32_MAX-raster||
    !raster_read(r,raster+r->plugin_offset,plugin,sizeof plugin))return NATIVE_FOG_BAD_INPUT;
 uint32_t packed=raster_word(plugin),address=raster_word(plugin+4),format=raster_word(plugin+80),tiled=raster_word(plugin+84);
 static const unsigned formats[6]={NATIVE_IMAGE_RGB565,NATIVE_IMAGE_RGBA5551,NATIVE_IMAGE_RGBA4444,NATIVE_IMAGE_RGBA8,NATIVE_IMAGE_INDEX4,NATIVE_IMAGE_INDEX8};
 if(format>=6||tiled>1)return NATIVE_FOG_BAD_INPUT;
 unsigned width=packed&1023,height=(packed>>10)&1023,stride=(packed>>20)&1023;
 if(!width||!height||stride<width)return NATIVE_FOG_BAD_INPUT;
 unsigned bits=format==3?32:format<3?16:format==4?4:8;
 unsigned row_bytes=(stride*bits+7)/8,rows=tiled?(height+7)&~7u:height;
 if(tiled&&row_bytes%16)return NATIVE_FOG_BAD_INPUT;
 size_t bytes=(size_t)rows*row_bytes;
 /* Refuse unmapped/wrapping spans before allocating a source snapshot. */
 if(!address||address<r->address_min||address>=r->address_limit||bytes>r->address_limit-address)return NATIVE_FOG_BAD_INPUT;
 uint32_t palette[256];unsigned palette_count=format==4?16:format==5?256:0;
 if(palette_count){
  unsigned entry_bytes=r->palette_format==NATIVE_IMAGE_RGBA8?4:2;unsigned char raw[1024];
  unsigned flags=(raster_word(header+32)>>24)&0x60;
  if(flags!=(format==4?0x40u:0x20u)||!raster_read(r,raster_word(header+8),raw,(size_t)palette_count*entry_bytes))return NATIVE_FOG_BAD_INPUT;
  native_image_source p={raw,(size_t)palette_count*entry_bytes,palette_count,1,palette_count*entry_bytes,r->palette_format,0,NULL,0};
  if(native_image_decode(&p,palette,palette_count)<0)return NATIVE_FOG_BAD_INPUT;
 }
 void *pixels=malloc(bytes);if(!pixels)return NATIVE_FOG_CAPACITY;
 if(!raster_read(r,address,pixels,bytes)){free(pixels);return NATIVE_FOG_BAD_INPUT;}
 native_image_source image={pixels,bytes,width,height,row_bytes,formats[format],tiled,palette,palette_count};
 int rc=native_load_texture(assets,allocator,id,revision,&image,linear,repeat);free(pixels);return rc;
}
