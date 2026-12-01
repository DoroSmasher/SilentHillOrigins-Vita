/* Only constants consumed by the existing GPU light uniform builder.
 * Preserve GE rounding; omit CPU vertex W splits and directional H, which
 * the shader does not read. CPU fallbacks still call full light_setup(). */
static void sho_light184_setup(void){
 for(int k=0;k<3;k++){
  g_ls.emissive[k]=lit_colour_byte(g_tl.mat_emissive[k]);
  g_ls.global_amb[k]=lit_colour_byte(g_tl.global_amb[k]);
  g_ls.mat_amb[k]=lit_colour_byte(g_tl.mat_ambient[k]);
  g_ls.mat_dif[k]=lit_colour_byte(g_tl.mat_diffuse[k]);
  g_ls.mat_spc[k]=lit_colour_byte(g_tl.mat_specular[k]);
 }
 if(!any_light_enabled())return;
 const double Ev[3]={g_tl.view[2],g_tl.view[5],g_tl.view[8]};gl_unit(Ev,g_ls.E);
 g_ls.spec_k=(float)ge_cut(g_tl.mat_spec_coef,5,0);
 const float *W=g_tl.world;
 for(int i=0;i<4;i++){
  if(!g_tl.light[i].enable)continue;
  for(int k=0;k<3;k++){
   g_ls.light[i].amb[k]=lit_colour_byte(g_tl.light[i].amb[k]);
   g_ls.light[i].dif[k]=lit_colour_byte(g_tl.light[i].dif[k]);
   g_ls.light[i].spec[k]=lit_colour_byte(g_tl.light[i].spec[k]);
  }
  if(g_tl.light[i].type==0){
   const double Lv[3]={g_tl.light[i].pos[0],g_tl.light[i].pos[1],g_tl.light[i].pos[2]};double L[3];gl_unit(Lv,L);
   for(int k=0;k<3;k++)g_ls.light[i].L[k]=ge_sp_of(L[k]);
  }else for(int k=0;k<3;k++){
   const ge_term tp[2]={ge_mul(W[9+k],1.0),ge_mul(g_tl.light[i].pos[k],-1.0)};
   g_ls.light[i].tp[k]=ge_sp_of(ge_sum(tp,2));
  }
  if(g_tl.light[i].type==2){
   const double D[3]={g_tl.light[i].dir[0],g_tl.light[i].dir[1],g_tl.light[i].dir[2]};
   for(int k=0;k<3;k++)g_ls.light[i].D[k]=ge_sp_of(D[k]);
   double dd=gl_dot3(D,D);g_ls.light[i].d_ok=dd>0;
   g_ls.light[i].d_rs=g_ls.light[i].d_ok?ge_rsqrt16(dd):0;
   g_ls.light[i].spot_k=(float)ge_cut(g_tl.light[i].exponent,5,0);
  }
 }
}
