/* CPU1 owns decode/notes/backend; CPU2 receives decoded immutable inputs.
 * Joined before either scratch buffer or the shared helper is reused.
 * Scalar 175 remains the fallback and test reference. Private executor only. */
typedef struct {
 float m[4][4],world[12],view[12],fog_end,fog_range;
 float vp_xs,vp_xc,vp_ys,vp_yc,vp_zs,vp_zc,off_x,off_y;
 float su,ou,sv,ov,tw,th;int vp_set,fog_enable;
} sprite180_state;
typedef struct {float model[3],u,v;uint32_t colour;int uv;} sprite180_input;
static sprite180_state sprite180_owned;
static sprite180_input sprite180_inputs[GE_VERTEX_BATCH] __attribute__((aligned(64)));
static psp_vertex sprite180_outputs[GE_VERTEX_BATCH] __attribute__((aligned(64)));
static unsigned char sprite180_projected[GE_VERTEX_BATCH];
static int sho_sprite180_enabled=1;
static struct {uint64_t batches,vertices,decode_ns,caller_ns,join_ns,helper_ns,notes_ns,total_ns;
 unsigned cores;} sprite180_stats;
extern int sho_ge_cpu2_ready161(void);
extern void sho_ge_cpu2_begin161(void (*)(unsigned,unsigned),unsigned,unsigned);
extern void sho_ge_cpu2_end161(uint64_t*,unsigned*);
static void sprite180_screen(const sprite180_state *s,float nx,float ny,float nz,float *sx,float *sy,float *sz){
 if(s->vp_set){*sx=nx*s->vp_xs+s->vp_xc-s->off_x;*sy=ny*s->vp_ys+s->vp_yc-s->off_y;}
 else{*sx=nx*240.0f+240.0f;*sy=ny*-136.0f+136.0f;}
 *sz=s->vp_zs!=0.0f?nz*s->vp_zs+s->vp_zc:(nz*0.5f+0.5f)*65535.0f;
}
static void sprite180_kernel(unsigned first,unsigned end){
 const sprite180_state *s=&sprite180_owned;const float (*m)[4]=s->m;
 const float su=s->su,ou=s->ou,sv=s->sv,ov=s->ov,tw=s->tw,th=s->th;
 for(unsigned i=first;i<end;i++){
  const sprite180_input *in=&sprite180_inputs[i];const float *model=in->model;
  psp_vertex *o=&sprite180_outputs[i];
   o->fog=255;
   if(s->fog_enable){
    float world[3],eye[3];mul_4x3(s->world,model,world);mul_4x3(s->view,world,eye);
    const float f=(s->fog_end+eye[2])*s->fog_range;
    if(!isfinite(f)||f<=0.0f)o->fog=0;
    else if(f<1.0f)o->fog=(int)(f*256.0f)>255?255:(int)(f*256.0f);
   }
   if(in->uv){o->u=(in->u*su+ou)*tw;o->v=(in->v*sv+ov)*th;}
   const float cx=m[0][0]*model[0]+m[0][1]*model[1]+m[0][2]*model[2]+m[0][3];
   const float cy=m[1][0]*model[0]+m[1][1]*model[1]+m[1][2]*model[2]+m[1][3];
   const float cz=m[2][0]*model[0]+m[2][1]*model[1]+m[2][2]*model[2]+m[2][3];
   const float cw=m[3][0]*model[0]+m[3][1]*model[1]+m[3][2]*model[2]+m[3][3];
   float sx=0,sy=0,sz=0;
   sprite180_projected[i]=cw>1e-6f;
   if(sprite180_projected[i]){
    const float inv=1.0f/cw;float unused;sprite180_screen(s,cx*inv,cy*inv,cz*inv,&sx,&sy,&unused);
    sz=s->vp_zs==0.0f?((cz/cw)*0.5f+0.5f)*65535.0f:floorf(cz*inv*s->vp_zs+s->vp_zc);
    o->x=(int)floorf(sx*16.0f+0.5f);o->y=(int)floorf(sy*16.0f+0.5f);o->inv_w=inv;

   }else{o->x=o->y=0;o->inv_w=1.0f;}
   o->precise_x=sx;o->precise_y=sy;o->precise=1;o->z=sz;
 }
}
static int sho_sprite180(const psp_render_backend *be,uint32_t count,int col_off,int pos_off,int tex_off,int stride,int screen_space){
 const uint32_t vtype=g_ge.vtype;
 if(!sho_sprite180_enabled||count<96||!sho_sprite175_enabled||g_mv_src||g_vl.w_fmt||g_vl.morph_n!=1||g_tl.lighting||g_tl.tex_map_mode!=0||
    sho_model_cpu_retry||g_prof_on>0||!VT_POS(vtype)||VT_INDEX(vtype)>2||stride<=0)
  return sho_sprite175(be,count,col_off,pos_off,tex_off,stride,screen_space);
 double wvp[4][4];ge_wvp(wvp);
 sprite180_state *s=&sprite180_owned;
 for(int i=0;i<4;i++)for(int j=0;j<4;j++){s->m[i][j]=(float)wvp[i][j];if(!isfinite(s->m[i][j]))return 0;}
 if(!sho_ge_cpu2_ready161())return sho_sprite175(be,count,col_off,pos_off,tex_off,stride,screen_space);
 memcpy(s->world,g_tl.world,sizeof s->world);memcpy(s->view,g_tl.view,sizeof s->view);
s->fog_end=g_tl.fog_end; s->fog_range=g_tl.fog_range; s->vp_xs=g_tl.vp_xs; s->vp_xc=g_tl.vp_xc; s->vp_ys=g_tl.vp_ys; s->vp_yc=g_tl.vp_yc; s->vp_zs=g_tl.vp_zs; s->vp_zc=g_tl.vp_zc; s->off_x=g_tl.off_x; s->off_y=g_tl.off_y; s->vp_set=g_tl.vp_set; s->fog_enable=g_tl.fog_enable;
 s->su=g_ge.tex_scale_u;s->sv=g_ge.tex_scale_v;s->ou=g_ge.tex_offset_u;s->ov=g_ge.tex_offset_v;
 s->tw=(float)g_ge.tex_w;s->th=(float)g_ge.tex_h;
 const uint32_t base=current_colour();
 const int vertex_colour=col_off>=0&&VT_COLOR(vtype)>=4,has_uv=tex_off>=0&&VT_TEX(vtype);
 uint32_t done=0;
 while(done<count){
  const unsigned n=primitive_batch_count(PSP_PRIM_SPRITES,count-done);if(!n)break;
  const uint64_t at=psp_os_mono_ns();unsigned decoded=0;
  /* Borrow one owned span for ordinary contiguous batches, not one TLS/span
     search per vertex. Indexed/fragmented spans retain the original lookup. */
  const uint64_t va=(uint64_t)(g_ge.vaddr&PSP_ADDR_MASK)+(uint64_t)done*(unsigned)stride;
  const uint8_t *span=NULL;
  if(!VT_INDEX(vtype)&&va<=UINT32_MAX&&(uint64_t)n*(unsigned)stride<=UINT32_MAX-va)
   span=psp_mem_read_ptr((uint32_t)va,n*(unsigned)stride);
  for(;decoded<n;decoded++){
   const uint32_t a=vertex_addr(done+decoded,stride);
   const uint8_t *vp=span?span+decoded*(unsigned)stride:psp_mem_read_ptr(a,(uint32_t)stride);
   sprite180_input *in=&sprite180_inputs[decoded];
   if(!read_pos_model_at(vp,a,vtype,pos_off,in->model))break;
   in->colour=vertex_colour?read_colour_at(vp,a,vtype,col_off):base;
   in->uv=has_uv&&read_uv_raw_at(vp,a,vtype,tex_off,&in->u,&in->v);
   sprite180_outputs[decoded]=(psp_vertex){.screen_space=screen_space,.rgba=in->colour,.tex_q=1.0f};
  }
  const uint64_t decoded_at=psp_os_mono_ns();
  if(!decoded){game_ge_vertex_profile(decoded_at-at,0);break;}
  const unsigned split=decoded/2;uint64_t helper=0;unsigned cores=0;
  sho_ge_cpu2_begin161(sprite180_kernel,split,decoded);
  const uint64_t caller_at=psp_os_mono_ns();sprite180_kernel(0,split);
  const uint64_t wait=psp_os_mono_ns();sho_ge_cpu2_end161(&helper,&cores);
  const uint64_t notes=psp_os_mono_ns();
  /* Global notes/bbox have exactly the original ordered traversal. */
  for(unsigned i=0;i<decoded;i++){
   const sprite180_input *in=&sprite180_inputs[i];const psp_vertex *o=&sprite180_outputs[i];
   note_colour(o->rgba);if(in->uv)note_uv(o->u,o->v);if(s->fog_enable)g_fog_verts++;
   if(sprite180_projected[i]){const float sx=o->precise_x,sy=o->precise_y;
    if(!g_tl.bb_seen){g_tl.bb_x0=g_tl.bb_x1=sx;g_tl.bb_y0=g_tl.bb_y1=sy;g_tl.bb_seen=1;}
    if(sx<g_tl.bb_x0)g_tl.bb_x0=sx;if(sx>g_tl.bb_x1)g_tl.bb_x1=sx;
    if(sy<g_tl.bb_y0)g_tl.bb_y0=sy;if(sy>g_tl.bb_y1)g_tl.bb_y1=sy;
   }
  }
  const uint64_t end=psp_os_mono_ns();game_ge_vertex_profile(end-at,decoded);
  sprite180_stats.batches++;sprite180_stats.vertices+=decoded;
  sprite180_stats.decode_ns+=decoded_at-at;sprite180_stats.caller_ns+=wait-caller_at;
  sprite180_stats.join_ns+=notes-wait;sprite180_stats.helper_ns+=helper;
  sprite180_stats.notes_ns+=end-notes;sprite180_stats.total_ns+=end-at;sprite180_stats.cores|=cores;
  g_xformed+=decoded;be->draw(PSP_PRIM_SPRITES,sprite180_outputs,(int)decoded);
  if(decoded<n)break;done+=decoded;
 }
 sho_sprite175_prims++;sho_sprite175_vertices+=count;return 1;
}
static void sprite180_report(unsigned long long frame){
 fprintf(stderr,"PERF SPRITE180 frame=%llu batches=%llu vertices=%llu decode_ms=%.3f caller_ms=%.3f join_ms=%.3f helper_ms=%.3f notes_ms=%.3f total_ms=%.3f helper_core_mask=%x owned_decoded_inputs=1 ordered_notes=1 nested_wall=1\n",
 frame,(unsigned long long)sprite180_stats.batches,(unsigned long long)sprite180_stats.vertices,
 sprite180_stats.decode_ns/1e6,sprite180_stats.caller_ns/1e6,sprite180_stats.join_ns/1e6,
 sprite180_stats.helper_ns/1e6,sprite180_stats.notes_ns/1e6,sprite180_stats.total_ns/1e6,sprite180_stats.cores);
 memset(&sprite180_stats,0,sizeof sprite180_stats);
}
