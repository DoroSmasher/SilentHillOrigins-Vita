/* One append-only upload for the already constructed queue. Packet order,
   source indices, GPU bank ownership and the original per-draw fallback stay.
   Called after scene/depth preparation, immediately before issuing packets. */
#ifdef SHO_INDEX_BATCH16
static uint64_t index16_queues,index16_packets,index16_bulk_copies,index16_bulk_bytes;
static void index16_preupload(const live_packet *queue,unsigned count){
 if(!count)return;
 const unsigned limit=render157_index_limit();unsigned end=0,indexed=0;
 if(limit>RESIDENT_INDEX_CAPACITY95){game_fatal("index16 published capacity",limit);return;}
 for(unsigned k=0;k<count;k++){
  const live_packet *p=queue+k;
  if(!p->resident_indexed95||!p->d.n)continue;
  const unsigned first=p->resident_index_first95,n=p->d.n;
  /* Check before adding: no wrapped endpoint can pass a frozen bank bound. */
  if(first>limit||n>limit-first){game_fatal("index16 packet range",first);return;}
  unsigned next=first+n;if(next>end)end=next;indexed++;
 }
 if(!indexed)return;
 index16_queues++;index16_packets+=indexed;
 const uint64_t calls=index16_upload_calls,bytes=index16_upload_bytes;
 resident_index_upload95(end);
 index16_bulk_copies+=index16_upload_calls-calls;
 index16_bulk_bytes+=index16_upload_bytes-bytes;
}
static void index16_report(unsigned long long frame){
 fprintf(stderr,"PERF INDEX16 frame=%llu queues=%llu indexed_packets=%llu copies=%llu bulk_copies=%llu late_copies=%llu bytes=%llu bulk_bytes=%llu copy_ns=%llu frozen_bound=1 original_draw_fallback=1 new_buffers=0 new_GPU_commands=0 CPU_wall=1\n",
  frame,(unsigned long long)index16_queues,(unsigned long long)index16_packets,
  (unsigned long long)index16_upload_calls,(unsigned long long)index16_bulk_copies,
  (unsigned long long)(index16_upload_calls-index16_bulk_copies),(unsigned long long)index16_upload_bytes,
  (unsigned long long)index16_bulk_bytes,(unsigned long long)index16_upload_ns);
 index16_queues=index16_packets=index16_bulk_copies=index16_bulk_bytes=0;
 index16_upload_calls=index16_upload_ns=index16_upload_bytes=0;
}
#else
#define index16_preupload(queue,count) ((void)0)
#define index16_report(frame) ((void)0)
#endif
