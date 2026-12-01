/* Claude 79: producer and hardware gate of the GPU sprite path; the GXM
 * part and the design notes are in sprite79_gxm.inc. */
/* Producer: called by the GE sprite path with repacked slots. Returns 0
   without any side effect when the current state is outside the gate. */
int sho_sprite79_accept(void){
 if(!sprite79_ready||!sho_sprite79_enabled){sprite79_declined[0]++;return 0;}
 if(mixed.active||light_plan.mode==1||semantic_clear||suppress_texture){sprite79_declined[1]++;return 0;}
 target *t=live_target(fb_addr,fb_stride,fb_fmt);
 if(!t){sprite79_declined[2]++;return 0;}
 /* Texture sampling the destination keeps the CPU path (self130 rules). */
 if(tex_state.addr&&canonical(tex_state.addr)==t->addr){sprite79_declined[3]++;return 0;}
 return 1;
}
int sho_sprite79_draw(const sho_sprite79_state *s,const float *slots,unsigned sprites,float alpha_lo,float alpha_hi){
 if(!sprites||sprites>SHO_SPRITE79_MAX){sprite79_declined[4]++;return 0;}
 const uint64_t at=sceKernelGetProcessTimeWide();
 flush_batch();mixed_flush();
 if(!sho_primitive_room(stream_used,0,STREAM_VERTICES,sprites)){complete();stream_reset();}
 target *t=live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("sprite79 target missing",fb_addr);
 copy148_draw_dependency(t,C148_DRAW);   /* as live_draw_body */
 sg_draw state=current_state(t);
 /* Conservative bounds: all scissor rows imported, whole texture sampled. */
 int y0=sc[1]>0?sc[1]:0,y1=sc[3]+1;if(y1>(int)t->gh)y1=t->gh;if(y0>y1)y0=y1;
 draw_y0=(unsigned)y0;draw_y1=(unsigned)y1;
 sample_y0=sample_y1=0;sample_hull.known=0;self130.ok=self130.used=0;
 SceGxmTexture texture=texture_for(t);const unsigned tw=prepared_texture_w,th=prepared_texture_h;
 const float tex_lo=prepared_alpha_lo,tex_hi=prepared_alpha_hi;
 begin_live(t);
 if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 const unsigned first=stream_used;
 memcpy(stream+(size_t)first*13,slots,(size_t)sprites*52);stream_used+=sprites;
 live_packet *p=&packets[packet_count++];
 *p=(live_packet){.d=state,.texture=texture,.first=first,.tw=tw,.th=th,.sprite79=sprites};
 p->d.texscale[0]=p->d.texscale[1]=1;p->d.texture_addr=canonical(tex_state.addr);
 /* Selection from three synthetic live vertices: outside the scissor, the
    actual colour alpha bounds, unit q, fog 0.5 (never "neutral"). */
 float syn[3*13]={0};
 for(unsigned k=0;k<3;k++){float *v=syn+k*13;v[0]=v[1]=-1e9f;v[3]=v[4]=v[5]=.5f;v[6]=k?alpha_hi:alpha_lo;v[9]=.5f;v[10]=v[11]=1;}
 p->d.n=3;p->selection=sho_live_select(&p->d,syn,tex_lo,tex_hi,shadow_on);p->d.n=sprites*6;
 sho_sprite79_rows(s,p->model_uniforms.u);
 if(t->addr!=SG_SHADOW&&(p->d.write_colour||p->d.write_alpha||p->d.stencil)){
  int x0=sc[0]>0?sc[0]:0,x1=sc[2]+1;if(x1>(int)t->gw)x1=t->gw;if(x0>x1)x0=x1;
  mark_target_dirty(t,(sho_rect){x0,y0,x1,y1});
 }
 sprite79_packets++;sprite79_sprites+=sprites;
 sprite79_us+=sceKernelGetProcessTimeWide()-at;
 return 1;
}
/* Hardware gate: the same sprites drawn through the CPU quad path (the
   reference, built by sho_sprite79_reference + sho_sprite79_corner, i.e.
   sprite175 + sho_quad_stream139) and through the instanced GPU path into a
   64x32 probe; untextured, textured, fog, forward light. Every sprite
   orientation (UV swap on one reversed axis) and an endpoint behind the eye.
   Enabled only if at most 1 pixel in 200 of the covered area differs by more
   than 2 per channel (edge pixels may round differently in float). */
static unsigned sprite79_selftest(void){
 unsigned saved_blocks=nb;target probe;target_init(&probe,0,64,32,32,16);
 uint32_t *pixels=alloc_gpu(16*16*4,1,0,NULL);
 for(unsigned y=0;y<16;y++)for(unsigned x=0;x<16;x++)pixels[y*16+x]=0xFF000000u|x*17u|(y*17u<<8)|(((x^y)*17u)<<16);
 SceGxmTexture texture;CHECK(sceGxmTextureInitLinearStrided(&texture,pixels,SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,16,16,64));
 sho_sprite79_state s;memset(&s,0,sizeof s);
 s.m[0][0]=s.m[1][1]=1;s.m[2][2]=-.5f;s.m[3][2]=-1;
 s.world[0]=s.world[4]=s.world[8]=s.view[0]=s.view[4]=s.view[8]=1;
 s.vp_set=1;s.vp_xs=s.vp_xc=16;s.vp_ys=-8;s.vp_yc=8;s.vp_zs=s.vp_zc=32767.5f;
 s.fog_end=4;s.fog_range=.2f;s.su=s.sv=1;s.tw=s.th=16;
 static const float ends[5][2][3]={
  {{-.71f,-.43f,-1.3f},{.52f,.37f,-1.3f}},   /* plain */
  {{.83f,-.61f,-2.1f},{.12f,.29f,-2.1f}},    /* x reversed: UV axes swap */
  {{-.2f,.55f,-1.7f},{-.9f,-.1f,-1.7f}},     /* both reversed */
  {{.3f,.6f,-2.6f},{.95f,-.35f,-2.6f}},      /* y reversed: swap */
  {{.1f,.1f,.5f},{.6f,.5f,-1.1f}}};          /* A behind the eye */
 static const uint32_t colours[5]={0xFF4060E0u,0xFF30D050u,0xFFE04030u,0xFF90F0F0u,0xFFF0A0C0u};
 static const float uvs[5][4]={{.1f,.05f,.9f,.8f},{.2f,.1f,.85f,.95f},{.05f,.3f,.7f,.9f},{.15f,.2f,.95f,.6f},{0,0,1,1}};
 const unsigned n=5;unsigned errors=0,covered=0,compared=0,max_delta=0,bad_pixels=0;
 uint32_t reference[64*32];
 for(unsigned test=0;test<4;test++){
  s.fog_enable=test>=2;
  for(unsigned path=0;path<2;path++){
   live_packet *p=&packets[0];memset(p,0,sizeof *p);
   p->d=(sg_draw){.w=64,.h=32,.guest_w=32,.guest_h=16,.write_colour=1,.write_alpha=1,.tex_enable=test>=1,.tex_func=0,.tcc=1,.atest=-1,.fog=test>=2};
   p->d.scissor[2]=31;p->d.scissor[3]=15;p->d.fogcolour[0]=.1f;p->d.fogcolour[1]=.2f;p->d.fogcolour[2]=.3f;
   if(test==3){p->d.light=1;p->d.strength=1;p->d.light_matrix[0]=1.f/32;p->d.light_matrix[5]=1.f/16;p->d.light_matrix[10]=.1f;p->d.light_matrix[15]=1;p->d.light_zs=p->d.light_zc=32767.5f;}
   p->d.texscale[0]=p->d.texscale[1]=1;p->texture=test?texture:white_texture;p->tw=p->th=test?16:1;
   if(!path){
    static const unsigned order[6]={0,1,2,0,2,3};
    for(unsigned i=0;i<n;i++){
     sho_sprite79_point a=sho_sprite79_reference(&s,ends[i][0],uvs[i][0],uvs[i][1],1,colours[i]);
     sho_sprite79_point b=sho_sprite79_reference(&s,ends[i][1],uvs[i][2],uvs[i][3],1,colours[i]);
     for(unsigned j=0;j<6;j++)sho_sprite79_corner(&a,&b,order[j],stream+(size_t)(i*6+j)*13);
    }
    p->d.n=n*6;p->selection=sho_live_select(&p->d,stream,1,1,shadow_on);
   }else{
    for(unsigned i=0;i<n;i++){
     float *o=stream+(size_t)i*13;memset(o,0,52);memcpy(o,ends[i][0],12);memcpy(o+3,ends[i][1],12);
     memcpy(o+6,uvs[i],16);memcpy(o+10,&colours[i],4);o[11]=1;
    }
    float syn[3*13]={0};
    for(unsigned k=0;k<3;k++){float *v=syn+k*13;v[0]=v[1]=-1e9f;v[3]=v[4]=v[5]=.5f;v[6]=1;v[9]=.5f;v[10]=v[11]=1;}
    p->d.n=3;p->selection=sho_live_select(&p->d,syn,1,1,shadow_on);p->d.n=n*6;
    p->sprite79=n;sho_sprite79_rows(&s,p->model_uniforms.u);
   }
   memset(probe.pixels,0,64*32*4);active_target=&probe;packet_count=1;complete();
   if(!path){
    memcpy(reference,probe.pixels,sizeof reference);unsigned c=0;
    for(unsigned j=0;j<64*32;j++)c+=reference[j]!=0;if(!c)errors++;covered+=c;
   }else for(unsigned j=0;j<64*32;j++){
    const uint32_t got=((uint32_t*)probe.pixels)[j],expected=reference[j];unsigned bad=0;
    for(int k=0;k<4;k++){int delta=(int)((got>>(8*k))&255)-(int)((expected>>(8*k))&255);if(delta<0)delta=-delta;if((unsigned)delta>max_delta)max_delta=delta;if(delta>2)bad=1;}
    bad_pixels+=bad;compared++;
   }
   stream_reset();
  }
 }
 if(bad_pixels*200>covered)errors+=bad_pixels;
 fprintf(stderr,"SPRITE79 SELFTEST errors=%u bad_pixels=%u covered=%u compared=%u max_channel_delta=%u tolerance=2 tests=untextured,textured,fog,light orientations=4 behind_eye=1 instanced=1\n",
  errors,bad_pixels,covered,compared,max_delta);
 CHECK(sho_gxm_park_bindings(ctx,vp,parking_fp,&white_texture,parking_vertices));CHECK(sceGxmDestroyRenderTarget(probe.rt));
 while(nb>saved_blocks){block b=blocks[--nb];CHECK(sceGxmUnmapMemory(b.base));CHECK(sceKernelFreeMemBlock(b.uid));gpu_bytes-=b.bytes;}
 stream_reset();draw_count=0;submit_us=wait_us=0;opt_packets=opt_ds_disabled=0;
 sprite79_ready=!errors;
 return errors;
}
static void sprite79_report(uint64_t frame){
 if(sprite79_packets||sprite79_declined[0]||sprite79_declined[1]||sprite79_declined[2]||sprite79_declined[3]||sprite79_declined[4])
  fprintf(stderr,"PERF SPRITE79 frame=%llu packets=%llu sprites=%llu producer_ms=%.3f declined_off=%llu declined_state=%llu declined_target=%llu declined_feedback=%llu declined_size=%llu ready=%d enabled=%d\n",
   (unsigned long long)frame,(unsigned long long)sprite79_packets,(unsigned long long)sprite79_sprites,sprite79_us/1000.,
   (unsigned long long)sprite79_declined[0],(unsigned long long)sprite79_declined[1],(unsigned long long)sprite79_declined[2],
   (unsigned long long)sprite79_declined[3],(unsigned long long)sprite79_declined[4],sprite79_ready,sho_sprite79_enabled);
 sprite79_packets=sprite79_sprites=sprite79_us=0;memset(sprite79_declined,0,sizeof sprite79_declined);
}
