/* Experimental full model-space path: CPU decode/skin retained; per-vertex
 * projection proof and PSP clipping/retry bypassed only after the device gate.
 * Use the SAME A/B phase as resident93; this measures their combined effect. */
static int homogeneous96_enabled;
static uint64_t homogeneous96_calls,homogeneous96_vertices,homogeneous96_merges,homogeneous96_rejected;
static uint64_t indexed99_pack_us,indexed99_vertices,indexed99_expanded,indexed99_index_bytes;
static int homogeneous96_equal(const live_packet *a,const live_packet *b){
 if(a->model!=3||b->model!=3||!a->resident_indexed95||!b->resident_indexed95||
    b->d.n>65532||a->d.n>65532-b->d.n||a->decoded_end99!=b->first||
    a->resident_index_first95+a->d.n!=b->resident_index_first95)return 0;
 live_packet x=*a,y=*b;x.first=y.first=0;x.d.n=y.d.n=0;
 x.decoded_end99=y.decoded_end99=0;x.resident_index_first95=y.resident_index_first95=0;
 return !memcmp(&x,&y,sizeof x);
}
static int live_draw_homogeneous96(int prim,const psp_model_vertex *v,int count,const psp_xform_state *xs){
 if(!homogeneous96_enabled||!resident_mode93)return 0;
 if(!sho_homogeneous96_valid(prim,v,(unsigned)count,xs)||
    sho_model_state_reason(xs,blend_state.shade_flat,semantic_clear,light_plan.mode)!=SHO_MODEL_ACCEPT){homogeneous96_rejected++;return 0;}
 unsigned n=sho_model_triangle_count(prim,(unsigned)count)*3;
 flush_batch();mixed_flush();
 /* Absolute U16 indices address stream base zero. Finish before recycling
    either vertex or shared resident/decoded index storage. */
 if(stream_used+(unsigned)count>65536||stream_used+(unsigned)count>STREAM_VERTICES||
    n>RESIDENT_INDEX_CAPACITY95-resident_index_used95){complete();stream_reset();}
 target *t=light_plan.mode==1?get_target(SG_SHADOW):live_target(fb_addr,fb_stride,fb_fmt);
 if(!t)game_fatal("homogeneous96 missing target",0);
 sample_y0=sample_y1=0;SceGxmTexture texture=texture_for(t);
 draw_y0=sc[1]>0?(unsigned)sc[1]:0;draw_y1=sc[3]>=0?(unsigned)sc[3]+1:0;
 if(draw_y0>t->gh)draw_y0=t->gh;if(draw_y1>t->gh)draw_y1=t->gh;
 begin_live(t);if(packet_count==sizeof packets/sizeof *packets)submit_packets();
 live_packet p={.d=current_state(t),.texture=texture,.first=stream_used,.tw=prepared_texture_w,.th=prepared_texture_h,.model=3,
  .cull=xs->cull_enable?((!!xs->cull_ccw^resident_cull_flip93)?SCE_GXM_CULL_CCW:SCE_GXM_CULL_CW):SCE_GXM_CULL_NONE,
  .resident_indexed95=1,.resident_index_first95=resident_index_used95,.decoded_end99=stream_used+(unsigned)count};
 p.d.n=n;p.d.texscale[0]=p.d.texscale[1]=1;p.d.texture_addr=canonical(tex_state.addr);
 p.selection=model_selection(&p.d);sho_model_prepare(xs,t->gw,t->gh,&p.model_uniforms);
 p.resident_uniforms[0]=p.resident_uniforms[1]=1;p.resident_uniforms[4]=(float)xs->depth_clamp;
 if(t->addr!=SG_SHADOW)sho_ge_model_light_state(p.model_light.u);
 else{p.model_uniforms.u[7][2]=0;p.model_uniforms.u[11][0]=0;}
 uint64_t pack_at99=sceKernelGetProcessTimeWide();
 unsigned packed=sho_indexed99_pack(v,(unsigned)count,stream+stream_used*13,STREAM_VERTICES-stream_used);
 unsigned written99=sho_resident95_indices(prim,stream_used,(unsigned)count,resident_index_cpu95+resident_index_used95,RESIDENT_INDEX_CAPACITY95-resident_index_used95);
 if(packed!=(unsigned)count||written99!=n)game_fatal("indexed99 packing",packed);
 stream_used+=packed;resident_index_used95+=written99;
 indexed99_pack_us+=sceKernelGetProcessTimeWide()-pack_at99;indexed99_vertices+=packed;indexed99_expanded+=n;indexed99_index_bytes+=written99*2;
 if(packet_count&&homogeneous96_equal(packets+packet_count-1,&p)){packets[packet_count-1].d.n+=n;packets[packet_count-1].decoded_end99=p.decoded_end99;homogeneous96_merges++;}
 else{packets[packet_count++]=p;opt_packets++;}
 if(t->addr!=SG_SHADOW&&(p.d.write_colour||p.d.write_alpha||p.d.stencil)){
  int x0=sc[0]>0?sc[0]:0,x1=sc[2]+1;if(x1>(int)t->gw)x1=t->gw;
  mark_target_dirty(t,(sho_rect){x0,(int)draw_y0,x1,(int)draw_y1});
 }
 homogeneous96_calls++;homogeneous96_vertices+=count;return 1;
}
