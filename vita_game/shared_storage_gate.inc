/* Claude D3: boot gate of storage-sharing surfaces. A copy pass draws into a
 * view 48 guest columns into a parent (48*4 bytes is 64-byte aligned at 1x
 * and 2x, as GXM surface bases need): exactly those texels of the parent
 * change; then the view, sampled as a texture, reads back what was drawn. */
/* Claude 283: the same with a view R guest rows down (column 0): a parent of
 * R+8 rows, the view on its last 8. Returns the mismatches. */
static unsigned shared_storage_gate_case(unsigned G,unsigned R){
 const unsigned saved_blocks=nb,S=(unsigned)scale,ppitch=(64*S+7)&~7u,kpitch=(16*S+7)&~7u,PR=R+8;
 target p,k,c,out;target_init(&p,0,64*S,PR*S,64,PR);target_init(&k,0,16*S,8*S,16,8);target_init(&out,0,16*S,8*S,16,8);
 shared_view_surface(&c,&p,G,R,(R*64+G)*4,64,8);
 unsigned seed=213,errors=0,checked=0;
 for(unsigned i=0;i<ppitch*PR*S;i++)((uint32_t*)p.pixels)[i]=0x13579BDFu^i;
 for(unsigned i=0;i<kpitch*8*S;i++){seed=seed*1664525u+1013904223u;((uint32_t*)k.pixels)[i]=seed;((uint32_t*)out.pixels)[i]=~seed;}
 float u[4]={1.f/16,1.f/8,0,0};
 derived_pass(&c,&k,derived_copy_fp,derived_copy_u,u,4,-1,0,0,16,8);complete();
 for(unsigned y=0;y<PR*S;y++)for(unsigned x=0;x<64*S;x++){
  const uint32_t got=((uint32_t*)p.pixels)[y*ppitch+x];
  const int inside=x>=G*S&&x<(G+16)*S&&y>=R*S;
  const uint32_t want=inside?((uint32_t*)k.pixels)[(y-R*S)*kpitch+x-G*S]:0x13579BDFu^(y*ppitch+x);
  checked++;if(got!=want){if(errors<6)fprintf(stderr,"SHARED_STORAGE GATE DRAW row=%u x=%u y=%u got=%08X want=%08X\n",R,x,y,got,want);errors++;}
 }
 const float uc[4]={1.f/c.gw,1.f/c.gh,0,0};   /* the view is 64-G guest columns wide */
 derived_pass(&out,&c,derived_copy_fp,derived_copy_u,uc,4,-1,0,0,16,8);complete();
 for(unsigned y=0;y<8*S;y++)for(unsigned x=0;x<16*S;x++){
  const uint32_t got=((uint32_t*)out.pixels)[y*kpitch+x],want=((uint32_t*)k.pixels)[y*kpitch+x];
  checked++;if(got!=want){if(errors<12)fprintf(stderr,"SHARED_STORAGE GATE SAMPLE row=%u x=%u y=%u got=%08X want=%08X\n",R,x,y,got,want);errors++;}
 }
 CHECK(sceGxmDestroyRenderTarget(p.rt));CHECK(sceGxmDestroyRenderTarget(k.rt));CHECK(sceGxmDestroyRenderTarget(c.rt));CHECK(sceGxmDestroyRenderTarget(out.rt));
 while(nb>saved_blocks){block bl=blocks[--nb];CHECK(sceGxmUnmapMemory(bl.base));CHECK(sceKernelFreeMemBlock(bl.uid));gpu_bytes-=bl.bytes;}
 stream_reset();
 fprintf(stderr,"SHARED_STORAGE GATE row=%u columns=%u checked=%u errors=%u\n",R,G,checked,errors);
 return errors;
}
static void shared_storage_gate(void){
 if(!derived_copy_fp){fprintf(stderr,"SHARED_STORAGE GATE copy=0 enabled=0\n");return;}
 if(!sho_selftests_on()){shared_storage_ok=shared_rows_ok=1;   /* boot1 known answer (console): both cases errors=0 */
  fprintf(stderr,"SHARED_STORAGE GATE enabled=1 rows=1 known_answer=1\n");return;}
 shared_storage_ok=!shared_storage_gate_case(48,0);
 shared_rows_ok=shared_storage_ok&&!shared_storage_gate_case(0,8);
 fprintf(stderr,"SHARED_STORAGE GATE enabled=%d rows=%d\n",shared_storage_ok,shared_rows_ok);
}
