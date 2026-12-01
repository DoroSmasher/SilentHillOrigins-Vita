/* Claude D3: creation and retirement of storage-sharing targets
 * (shared_storage.inc). Needs target_init, export_target and retire_target. */
/* Claude 283: a parent's storage may hold more rows than the parent itself
 * (shared_reserve_rows): 0404C000 has 512 rows (a 512x512 texture read of the
 * frame) at row 152 of the 512-row 04000000, so the storage needs 664. The
 * extra rows belong to children only. Valid while the block is t's colour
 * (retire_target clears it). */
static unsigned shared_storage_rows(const target *p){
 const unsigned k=(unsigned)(p-targets);
 return storage_base[k]&&storage_base[k]==p->pixels&&storage_rows_cap[k]>p->gh?storage_rows_cap[k]:p->gh;
}
/* The live target whose first row holds address at a column offset (Claude
   283: or whose rows hold it at a row and column offset), same format and
   stride, own storage, holding all `rows` rows. */
static target *shared_parent_for(uint32_t address,uint32_t stride,int fmt,unsigned rows,unsigned *columns,unsigned *row){
 const unsigned bpp=fmt==3?4:2;
 for(unsigned k=0;k<nt;k++){target *p=&targets[k];const target_info *i=&live_info[k];
  if(p->addr==SG_SHADOW||(p->addr&VIEW_PARKED_BIT)||storage_parent[k]||i->fmt!=fmt||i->stride!=stride||address<=p->addr)continue;
  const uint32_t off=address-p->addr;
  if(off%bpp||(off>=stride*bpp&&!shared_rows_ok))continue;
  const unsigned y=off/(stride*bpp),x=off%(stride*bpp)/bpp;
  /* GXM surface and texture bases: keep 64-byte alignment */
  if(((y*(unsigned)scale*target_pitch(p)+x*(unsigned)scale)*4u)%64u||y>=p->gh||y+rows>shared_storage_rows(p))continue;
  *columns=x;*row=y;return p;
 }
 return NULL;
}
/* t becomes a surface over parent's storage, `row` guest rows down and
   `columns` guest pixels in. */
static void shared_view_surface(target *t,const target *parent,unsigned columns,unsigned row,uint32_t address,uint32_t stride,unsigned rows){
 memset(t,0,sizeof *t);
 t->addr=address;t->gw=stride-columns;t->gh=rows;t->w=t->gw*(unsigned)scale;t->h=rows*(unsigned)scale;
 SceGxmRenderTargetParams rp={0};rp.width=t->w;rp.height=t->h;rp.scenesPerFrame=1;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
 if(address==0x0404C000u)rp.scenesPerFrame=8;   /* Claude 283: as target_init (LIVE_SCENE_CAPACITY126) */
 CHECK(sceGxmCreateRenderTarget(&rp,&t->rt));
 const unsigned pitch=target_pitch(parent);
 t->pixels=(uint32_t*)parent->pixels+row*(unsigned)scale*pitch+columns*(unsigned)scale;
 CHECK(sceGxmColorSurfaceInit(&t->cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,t->w,t->h,pitch,t->pixels));
 const unsigned dw=(t->w+31)&~31u,dh=(t->h+31)&~31u;
 t->depth=alloc_gpu_named(dw*dh*4,0,0,NULL,"view-private-depth",address,gpu_allocation_zbp);t->stencil=alloc_gpu_named(dw*dh,0,0,NULL,"view-private-stencil",address,gpu_allocation_zbp);t->ds_bytes=dw*dh;
 CHECK(sceGxmDepthStencilSurfaceInit(&t->ds,SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,dw,t->depth,t->stencil));
 sceGxmDepthStencilSurfaceSetBackgroundDepth(&t->ds,0);sceGxmDepthStencilSurfaceSetBackgroundStencil(&t->ds,0);
 sceGxmDepthStencilSurfaceSetForceStoreMode(&t->ds,SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
 CHECK(sceGxmTextureInitLinearStrided(&t->texture,t->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,t->w,t->h,pitch*4));
 CHECK(sho_gxm_sampler_configure(&t->texture,SCE_GXM_TEXTURE_FILTER_POINT));
}
/* targets[index] (free) becomes a view of parent's storage. */
static void shared_init_view(unsigned index,target *parent,unsigned columns,unsigned row,uint32_t address,uint32_t stride,unsigned rows){
 target *t=&targets[index];shared_view_surface(t,parent,columns,row,address,stride,rows);
 storage_parent[index]=(unsigned char)(target_index(parent)+1);storage_offset[index]=columns;storage_row[index]=row;
 fprintf(stderr,"SHARED_STORAGE view address=%08X parent=%08X columns=%u row=%u guest=%ux%u GPU=%ux%u pitch=%u\n",
  address,parent->addr,columns,row,t->gw,t->gh,t->w,t->h,target_pitch(parent));
}
/* live_target_rows: a new target becomes a view when a parent holds it. */
static int shared_attach(unsigned index,uint32_t address,uint32_t stride,int fmt,unsigned rows){
 unsigned columns=0,row=0;target *p=shared_storage_ok?shared_parent_for(address,stride,fmt,rows,&columns,&row):NULL;
 if(!p)return 0;
 shared_init_view(index,p,columns,row,address,stride,rows);shared_attached++;return 1;
}
/* Claude 283: targets[index], just made by target_init (nothing drawn yet),
   gets colour storage tall enough for the live targets whole rows into it
   that end below its last row, so shared_adopt_children can take them. */
static void shared_reserve_rows(unsigned index,uint32_t stride,int fmt){
 target *t=&targets[index];storage_base[index]=NULL;
 if(!shared_rows_ok||t->addr==SG_SHADOW)return;
 const unsigned bpp=fmt==3?4:2,row_bytes=stride*bpp,pitch=(t->w+7)&~7u;unsigned need=t->gh;
 for(unsigned k=0;k<nt;k++){const target *c=&targets[k];const target_info *ci=&live_info[k];
  if(k==index||storage_parent[k]||c->addr==SG_SHADOW||(c->addr&VIEW_PARKED_BIT)||ci->fmt!=fmt||ci->stride!=stride||c->addr<=t->addr)continue;
  const uint32_t off=c->addr-t->addr;if(off%row_bytes)continue;
  const unsigned y=off/row_bytes;
  if(y<t->gh&&!((y*(unsigned)scale*pitch*4u)%64u)&&y+c->gh>need)need=y+c->gh;
 }
 if(need==t->gh||need>1024u)return;
 for(unsigned j=persistent_blocks;j<nb;j++)if(blocks[j].base==t->pixels){
  CHECK(sceGxmUnmapMemory(blocks[j].base));CHECK(sceKernelFreeMemBlock(blocks[j].uid));gpu_bytes-=blocks[j].bytes;
  memmove(blocks+j,blocks+j+1,(nb-j-1)*sizeof *blocks);nb--;break;
 }
 const unsigned bytes=pitch*need*(unsigned)scale*4u;
 t->pixels=alloc_gpu_named(bytes,1,0,NULL,"shared-colour-rows",t->addr,gpu_allocation_zbp);
 CHECK(sceGxmColorSurfaceInit(&t->cs,SCE_GXM_COLOR_FORMAT_A8B8G8R8,SCE_GXM_COLOR_SURFACE_LINEAR,SCE_GXM_COLOR_SURFACE_SCALE_NONE,SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,t->w,t->h,pitch,t->pixels));
 CHECK(sceGxmTextureInitLinearStrided(&t->texture,t->pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,t->w,t->h,pitch*4));
 CHECK(sho_gxm_sampler_configure(&t->texture,SCE_GXM_TEXTURE_FILTER_POINT));
 storage_base[index]=t->pixels;storage_rows_cap[index]=need;
 fprintf(stderr,"SHARED_STORAGE reserve address=%08X rows=%u storage_rows=%u bytes=%u\n",t->addr,t->gh,need,bytes);
}
static void shared_reset_tables(unsigned index,uint32_t stride,int fmt){
 live_info[index]=(target_info){.stride=stride,.fmt=fmt};memset(row_valid[index],0,sizeof row_valid[index]);
 row_proofs[index]=(sho_row_proof){0};gpu_coherence_serial++;resident_layout181++;
}
/* retire_target(parent): children get their own storage, after their pixels
   (in the parent's storage) reached RAM. */
static void shared_release_children(target *parent){
 if(!shared_in_table(parent))return;
 const unsigned pi=target_index(parent)+1;
 for(unsigned k=0;k<nt;k++)if(storage_parent[k]==pi){
  target *c=&targets[k];const uint32_t addr=c->addr,stride=live_info[k].stride;const int fmt=live_info[k].fmt;const unsigned rows=c->gh;
  export_target(c);
  storage_parent[k]=0;retire_target(c);
  target_init(c,addr,stride*(unsigned)scale,rows*(unsigned)scale,stride,rows);
  shared_reset_tables(k,stride,fmt);shared_released++;
  fprintf(stderr,"SHARED_STORAGE release address=%08X parent=%08X\n",addr,parent->addr);
 }
}
/* A new or regrown target adopts the targets its first row (Claude 283: its
   rows) holds. */
static void shared_adopt_children(target *parent){
 if(!shared_storage_ok)return;
 const unsigned pi=target_index(parent);const target_info *pinfo=&live_info[pi];
 if(parent->addr==SG_SHADOW||(parent->addr&VIEW_PARKED_BIT)||storage_parent[pi])return;
 const unsigned bpp=pinfo->fmt==3?4:2;
 for(unsigned k=0;k<nt;k++){target *c=&targets[k];const target_info *ci=&live_info[k];
  if(c==parent||storage_parent[k]||c->addr==SG_SHADOW||(c->addr&VIEW_PARKED_BIT)||ci->fmt!=pinfo->fmt||ci->stride!=pinfo->stride)continue;
  if(c->addr<=parent->addr||c->addr-parent->addr>=pinfo->stride*bpp*(shared_rows_ok?parent->gh:1u))continue;
  unsigned columns=0,row=0;if(shared_parent_for(c->addr,ci->stride,ci->fmt,c->gh,&columns,&row)!=parent)continue;
  /* a child owning other storages' children stays as it is */
  int has_children=0;for(unsigned j=0;j<nt;j++)if(storage_parent[j]==k+1)has_children=1;
  if(has_children)continue;
  const uint32_t addr=c->addr,stride=ci->stride;const int fmt=ci->fmt;const unsigned rows=c->gh;
  export_target(c);export_target(parent);
  retire_target(c);
  shared_init_view(k,parent,columns,row,addr,stride,rows);
  shared_reset_tables(k,stride,fmt);shared_adopted++;
 }
}
