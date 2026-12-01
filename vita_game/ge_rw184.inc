/* First native RW mesh record. Ordered state and RAM come from the existing
 * frozen PRIM bank. Bypass generic per-vertex/clip preparation on CPU1, not
 * guest CALL/material/target order. No second GXM owner or live RAM borrow. */
static uint64_t rw184_attempts,rw184_accepted,rw184_vertices,rw184_fallback,rw184_ns;
static void sho_rw184_charge(uint64_t at){
 uint64_t ns=psp_os_mono_ns()-at;rw184_ns+=ns;game_ge_prim_profile(ns);
}
static int sho_rw184_direct(unsigned primitive,unsigned count){
 if(!sho_ge_try_resident93||g_ge.vtype!=0x1ffu||!g_ge.vaddr||g_tl.clear_mode||g_mv_src||
    (primitive!=3&&primitive!=4)||count<3||count>65532||(primitive==3&&count%3))return 0;
 if(fabsf(g_tl.proj[3])<1e-6f&&fabsf(g_tl.proj[7])<1e-6f&&fabsf(g_tl.proj[11])<1e-6f&&fabsf(g_tl.proj[15])>1e-6f)return 0;
 int co,po,to,no;if(vertex_layout(g_ge.vtype,&co,&po,&to,&no)!=36)return 0;
 uint64_t at=psp_os_mono_ns();rw184_attempts++;
 const psp_render_backend *be=psp_render_current();int route=0;
 if(be->semantic_prim){psp_xform_state xs;fill_xform_state(&xs);
  route=be->semantic_prim(ge_fb_address(g_ge.fbp),g_ge.fbw,g_ge.fbfmt,g_ge.vtype,g_ge.vaddr,count,
   g_ge.tex_enable?g_ge.tex_addr:0,g_ge.tex_format,g_tl.clear_mode,&xs);
 }
 if(route==1){g_ge.drawn_vtype=g_ge.vtype;g_ge.drawn_prims++;rw184_accepted++;sho_rw184_charge(at);return 1;}
 push_texture_state(route==2?0:g_ge.tex_enable&&g_ge.tex_addr);push_pixel_state();
 if(g_tl.lighting){lights_to_eye();sho_light184_setup();}
 psp_xform_state xs;fill_xform_state(&xs);
 float uv[4]={g_ge.tex_scale_u*g_ge.tex_w,g_ge.tex_scale_v*g_ge.tex_h,
  g_ge.tex_offset_u*g_ge.tex_w,g_ge.tex_offset_v*g_ge.tex_h};
 int accepted=sho_ge_try_resident93(primitive,count,g_ge.vaddr,&xs,uv);
 if(accepted){g_ge.drawn_vtype=g_ge.vtype;g_ge.drawn_prims++;rw184_accepted++;rw184_vertices+=count;}
 else rw184_fallback++;
 sho_rw184_charge(at);return accepted;
}
static void sho_rw184_consumer_report(unsigned long long frame){
 fprintf(stderr,"PERF RW184_CONSUMER frame=%llu attempts=%llu accepted=%llu vertices=%llu fallback=%llu wall_ms=%.3f native_mesh_record=1 ordered_GE_state_bridge=1\n",frame,
 (unsigned long long)rw184_attempts,(unsigned long long)rw184_accepted,(unsigned long long)rw184_vertices,(unsigned long long)rw184_fallback,rw184_ns/1e6);
 rw184_attempts=rw184_accepted=rw184_vertices=rw184_fallback=rw184_ns=0;
}
