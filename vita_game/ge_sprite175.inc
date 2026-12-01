/* Claude 175: native fast path for transformed SPRITES.
 *
 * At the truck the game draws about 2600 3D sprites a frame (vtype 0x19E:
 * float position, 8888 colour, 16-bit UV, unlit), and the general vertex
 * loop spent 4.8 us on each vertex: a cache hash and compare, sampled stage
 * timers, and the exact GE fixed-point clip, depth and texel arithmetic
 * (ge_clip_sp, clip_to_screen, uv_to_texels). Here the same vertex fields
 * come from the same decoders, colour and fog exactly as the loop computes
 * them (fog already used float eye space), and clip position, depth and
 * texels in float from the same matrices -- the precision the GPU model path
 * already draws with. The backend receives the same psp_vertex sprites.
 * Lit, texgen, skinned, morphed, retry or profiled PRIMs keep the loop.
 * sprite175_test compares both against each other. Flag: sho_sprite175_enabled. */
static int sho_sprite175_enabled=1;
static uint64_t sho_sprite175_prims,sho_sprite175_vertices;
static int sho_sprite175(const psp_render_backend *be,uint32_t count,int col_off,int pos_off,int tex_off,int stride,int screen_space){
 const uint32_t vtype=g_ge.vtype;
 if(!sho_sprite175_enabled||g_mv_src||g_vl.w_fmt||g_vl.morph_n!=1||g_tl.lighting||g_tl.tex_map_mode!=0||
    sho_model_cpu_retry||g_prof_on>0||!VT_POS(vtype)||VT_INDEX(vtype)>2||stride<=0||count<2)return 0;
 double wvp[4][4];ge_wvp(wvp);float m[4][4];
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){m[i][j]=(float)wvp[i][j];if(!isfinite(m[i][j]))return 0;}
 const uint32_t base=current_colour();
 const int vertex_colour=col_off>=0&&VT_COLOR(vtype)>=4,has_uv=tex_off>=0&&VT_TEX(vtype);
 const float su=g_ge.tex_scale_u,ou=g_ge.tex_offset_u,sv=g_ge.tex_scale_v,ov=g_ge.tex_offset_v;
 const float tw=(float)g_ge.tex_w,th=(float)g_ge.tex_h;
 psp_vertex v[GE_VERTEX_BATCH];uint32_t done=0;
 while(done<count){
  const uint32_t n=primitive_batch_count(PSP_PRIM_SPRITES,count-done);
  if(!n)break;
  const uint64_t at=psp_os_mono_ns();uint32_t decoded=0;
  for(;decoded<n;decoded++){
   const uint32_t a=vertex_addr(done+decoded,stride);
   const uint8_t *vp=(const uint8_t*)psp_mem_read_ptr(a,(uint32_t)stride);
   float model[3];if(!read_pos_model_at(vp,a,vtype,pos_off,model))break;
   psp_vertex *o=&v[decoded];
   o->screen_space=screen_space;o->spec=0;o->spec_set=0;o->tex_q=1.0f;
   o->rgba=vertex_colour?read_colour_at(vp,a,vtype,col_off):base;
   o->fog=255;
   if(g_tl.fog_enable){
    float world[3],eye[3];mul_4x3(g_tl.world,model,world);mul_4x3(g_tl.view,world,eye);
    const float f=(g_tl.fog_end+eye[2])*g_tl.fog_range;
    if(!isfinite(f)||f<=0.0f)o->fog=0;
    else if(f<1.0f)o->fog=(int)(f*256.0f)>255?255:(int)(f*256.0f);
    g_fog_verts++;
   }
   note_colour(o->rgba);
   o->u=o->v=0.0f;
   if(has_uv){float u,w;if(read_uv_raw_at(vp,a,vtype,tex_off,&u,&w)){o->u=(u*su+ou)*tw;o->v=(w*sv+ov)*th;note_uv(o->u,o->v);}}
   const float cx=m[0][0]*model[0]+m[0][1]*model[1]+m[0][2]*model[2]+m[0][3];
   const float cy=m[1][0]*model[0]+m[1][1]*model[1]+m[1][2]*model[2]+m[1][3];
   const float cz=m[2][0]*model[0]+m[2][1]*model[1]+m[2][2]*model[2]+m[2][3];
   const float cw=m[3][0]*model[0]+m[3][1]*model[1]+m[3][2]*model[2]+m[3][3];
   float sx=0,sy=0,sz=0;
   if(cw>1e-6f){
    const float inv=1.0f/cw;float unused;ndc_to_screen(cx*inv,cy*inv,cz*inv,&sx,&sy,&unused);
    sz=g_tl.vp_zs==0.0f?((cz/cw)*0.5f+0.5f)*65535.0f:floorf(cz*inv*g_tl.vp_zs+g_tl.vp_zc);
    o->x=(int)floorf(sx*16.0f+0.5f);o->y=(int)floorf(sy*16.0f+0.5f);o->inv_w=inv;
    if(!g_tl.bb_seen){g_tl.bb_x0=g_tl.bb_x1=sx;g_tl.bb_y0=g_tl.bb_y1=sy;g_tl.bb_seen=1;}
    if(sx<g_tl.bb_x0)g_tl.bb_x0=sx;if(sx>g_tl.bb_x1)g_tl.bb_x1=sx;
    if(sy<g_tl.bb_y0)g_tl.bb_y0=sy;if(sy>g_tl.bb_y1)g_tl.bb_y1=sy;
   }else{o->x=o->y=0;o->inv_w=1.0f;}
   o->precise_x=sx;o->precise_y=sy;o->precise=1;o->z=sz;
  }
  game_ge_vertex_profile(psp_os_mono_ns()-at,decoded);
  if(!decoded)break;
  g_xformed+=decoded;
  be->draw(PSP_PRIM_SPRITES,v,(int)decoded);
  if(decoded<n)break;
  done+=decoded;
 }
 sho_sprite175_prims++;sho_sprite175_vertices+=count;return 1;
}
