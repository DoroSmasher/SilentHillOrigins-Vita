/* Called from the original guest frame watch 088DBFCC, with the run token.
 * All thresholds are guest frame counts, never wall time. */
void origins_debug_frame(void){
 extern int origins_movie_asset_index(void);
 static unsigned phase,steady;static int transitioning;
 uint32_t manager=psp_read32(0x089EF088),flow=psp_read32(0x089EFEB0);
 if(!object(manager,200)||!object(flow,340)||origins_movie_active()||psp_read32(flow+156)!=0x1B||psp_read32(manager+24))return;
 if(!phase){
  /* Skipping SCENE01 need not set finished_index: the bridge only stamps
   * that field at natural EOF. The loaded asset identity remains available. */
  if(origins_movie_asset_index()!=7)return;
  phase=1;steady=0;lockstep_stage(1);return;
 }
 if(phase==1){
  if(++steady<8)return;
  /* fab27: SHO_LOCKSTEP_ZONE picks another debug zone (default 82, the route) */
  const char *zenv=getenv("SHO_LOCKSTEP_ZONE");const unsigned zi=zenv?(unsigned)atoi(zenv):82u;
  const debug_zone *z=&debug_zones[zi<DEBUG_ZONE_COUNT?zi:82u];uint32_t cursor=arena+0x1000;
  uint32_t zone=put_string(&cursor,z->zone),filter=put_string(&cursor,z->filter),pointers=arena+0x100;
  for(unsigned i=0;i<z->count;i++){
   const debug_flag *flag=&debug_flags[z->first+i];uint32_t name=put_string(&cursor,flag->name),record=arena+0x500+i*8;
   psp_write32(record,name);psp_write32(record+4,flag->value);psp_write32(pointers+i*4,record);
  }
  for(unsigned i=0;i<24;i+=4)psp_write32(arena+i,0);
  psp_write32(arena+4,zone);psp_write32(arena+8,filter);psp_write32(arena+16,pointers);psp_write32(arena+20,z->count);
  fprintf(stderr,"LOCKSTEP PRESET zone=%u name=%s filter=%s\n",zi,z->zone,z->filter);
  phase=2;transitioning=1;steady=0;uint32_t args[]={arena};psp_call_guest(0x088F7014,args,1);return;
 }
 if(transitioning){transitioning=0;steady=0;lockstep_stage(2);return;}
 { const char *pe=getenv("SHO_LOCKSTEP_PLAY"); if(++steady>=(pe?(unsigned)atoi(pe):8u)){phase=3;lockstep_stage(3);} }   /* fab27 */
}
