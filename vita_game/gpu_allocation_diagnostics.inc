/* tour1b: role of each live GPU block (blocks[i] <-> block_role[i]); MEMLEDGER
 * sums them by role every 30 s and on demand, with the free memory. */
static const char *block_role[1024];static void *block_ra[1024];
static void mem_ledger_report(unsigned long long frame,const char *why){
 SceKernelFreeMemorySizeInfo m={.size=sizeof m};sceKernelGetFreeMemorySize(&m);
 const char *role[64];unsigned long long sum[64];unsigned cnt[64],nr=0,other=0;unsigned long long other_b=0,total=0;
 for(unsigned i=0;i<nb;i++){const char *r=block_role[i]?block_role[i]:"unnamed";unsigned k=0;
  for(;k<nr;k++)if(role[k]==r||!strcmp(role[k],r))break;
  if(k==nr){if(nr<64){role[nr]=r;sum[nr]=0;cnt[nr]=0;nr++;}else{other++;other_b+=blocks[i].bytes;total+=blocks[i].bytes;continue;}}
  sum[k]+=blocks[i].bytes;cnt[k]++;total+=blocks[i].bytes;}
 fprintf(stderr,"MEMLEDGER frame=%llu why=%s base_fn=%p free_user=%d free_cdram=%d free_phycont=%d blocks=%u gpu_bytes=%llu\n",frame,why,(void *)mem_ledger_report,
  (int)m.size_user,(int)m.size_cdram,(int)m.size_phycont,nb,total);   /* mem1: signed; size_user goes below 0 */
 for(unsigned a=0;a<nr;a++){unsigned best=a;for(unsigned b=a+1;b<nr;b++)if(sum[b]>sum[best])best=b;
  const char *tr=role[a];role[a]=role[best];role[best]=tr;unsigned long long ts=sum[a];sum[a]=sum[best];sum[best]=ts;unsigned tc=cnt[a];cnt[a]=cnt[best];cnt[best]=tc;
  fprintf(stderr,"MEMLEDGER role=%s blocks=%u bytes=%llu\n",role[a],cnt[a],sum[a]);}
 if(other)fprintf(stderr,"MEMLEDGER role=(other) blocks=%u bytes=%llu\n",other,other_b);
 for(unsigned i=0;i<nb;i++)if(!block_role[i]||!strcmp(block_role[i],"unspecified"))
  fprintf(stderr,"MEMLEDGER block i=%u bytes=%u caller=%p kind=%d\n",i,blocks[i].bytes,block_ra[i],blocks[i].kind);
}
/* Only failure performs an SDK query or logging. Allocation ownership is
 * unchanged; the context is local to the thread making the allocation. */
static void report_gpu_allocation_failure(unsigned requested,unsigned rounded,int cdram,int usse,int error){
 SceKernelFreeMemorySizeInfo m={.size=sizeof m};int rc=sceKernelGetFreeMemorySize(&m);
 fprintf(stderr,"GPU ALLOCATION FAILURE role=%s requested=%u rounded=%u type=%08X usse=%d error=%08X FBP=%08X ZBP=%08X free_query=%08X free_user=%u free_cdram=%u retained_blocks=%u retained_gpu_bytes=%u\n",
  gpu_allocation_role,requested,rounded,(unsigned)(cdram?SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW:SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE),usse,(unsigned)error,
  gpu_allocation_fbp,gpu_allocation_zbp,(unsigned)rc,(unsigned)m.size_user,(unsigned)m.size_cdram,nb,gpu_bytes);
 fflush(stderr);
}
static void *alloc_gpu_named(unsigned bytes,int cdram,int usse,unsigned *offset,const char *role,unsigned fbp,unsigned zbp){
 const char *saved_role=gpu_allocation_role;unsigned saved_fbp=gpu_allocation_fbp,saved_zbp=gpu_allocation_zbp;
 gpu_allocation_role=role;gpu_allocation_fbp=fbp;gpu_allocation_zbp=zbp;
 void *p=alloc_gpu(bytes,cdram,usse,offset);
 gpu_allocation_role=saved_role;gpu_allocation_fbp=saved_fbp;gpu_allocation_zbp=saved_zbp;
 return p;
}
/* Claude 259: the same allocation as alloc_gpu, but a refused memory block
 * returns NULL (logged once per call) so a caller with a fallback can use it. */
static uint64_t gpu_alloc_try_failures;
static void *alloc_gpu_try(unsigned bytes,const char *role,unsigned fbp,unsigned zbp){
 if(nb>=1024)return NULL;
 unsigned requested=bytes;bytes=(bytes+4095u)&~4095u;
 SceUID uid=sceKernelAllocMemBlock("sho_gxm",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,bytes,NULL);
 if(uid<0){
  const char *saved=gpu_allocation_role;gpu_allocation_role=role;gpu_allocation_fbp=fbp;gpu_allocation_zbp=zbp;
  report_gpu_allocation_failure(requested,bytes,0,0,uid);gpu_allocation_role=saved;gpu_alloc_try_failures++;return NULL;
 }
 void *p=NULL;CHECK(sceKernelGetMemBlockBase(uid,&p));CHECK(sceGxmMapMemory(p,bytes,SCE_GXM_MEMORY_ATTRIB_RW));
 block_role[nb]=role;block_ra[nb]=__builtin_return_address(0);blocks[nb++]=(block){uid,p,bytes,0};gpu_bytes+=bytes;memset(p,0,bytes);return p;
}
