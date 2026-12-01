/* Prepared CPU retry: input attributes and exact clip coordinates already
 * belong to this immutable PRIM. Keep the GE fog/light/screen calculations;
 * bypass only format/address/cache dispatch in the generic vertex loop. */
static uint64_t sho_retry90_vertices;
static void sho_retry_vertex90(const ge_mvert *m,sho_pos43 *p,psp_vertex *o,float clip[4],int screen_space,int any_light){
 memcpy(clip,p->clip,16);o->screen_space=screen_space;o->spec=0;o->spec_set=0;
 o->rgba=m->rgba;o->tex_q=1;o->u=m->u;o->v=m->v;o->fog=255;
 if(g_tl.fog_enable){
  float world[3],eye[3];mul_4x3(g_tl.world,m->pos,world);mul_4x3(g_tl.view,world,eye);
  const float f=(g_tl.fog_end+eye[2])*g_tl.fog_range;
  if(!isfinite(f)||f<=0)o->fog=0;
  else if(f<1)o->fog=(int)(f*256.f)>255?255:(int)(f*256.f);
  g_fog_verts++;
 }
 if(g_tl.lighting){
  const float default_normal[3]={0,0,1};
  sho_light_vertex(m->pos,any_light?m->nrm:default_normal,&o->rgba,o);g_lit_verts++;
 }
 note_colour(o->rgba);
 if(clip[3]>1e-6f){
  sho_early_screen43(p,m->pos);o->x=p->x;o->y=p->y;
  o->precise_x=p->sx;o->precise_y=p->sy;o->z=p->sz;o->inv_w=1.f/clip[3];
 }else{o->x=o->y=0;o->precise_x=o->precise_y=o->z=0;o->inv_w=1;}
 o->precise=1;sho_retry_bounds61(o,clip);sho_retry90_vertices++;
}
void sho_ge_retry90_report(unsigned long long q[1]){q[0]=sho_retry90_vertices;sho_retry90_vertices=0;}
