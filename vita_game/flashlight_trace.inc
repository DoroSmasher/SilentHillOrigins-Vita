/* PC observation inside the frozen GE interpreter. No GXM/shader changes. */
static FILE *flashlight_output;
static unsigned flashlight_draw_index;
static uint32_t flashlight_command_address,flashlight_list_address;
static unsigned flashlight_frame;
static unsigned flashlight_stage;
static int flashlight_live;
static unsigned *flashlight_writer_pc,*flashlight_writer_function,*flashlight_writer_return;
static unsigned flashlight_observer_active;
static struct {uint32_t address,bytes;} flashlight_ram_images[8];
static unsigned flashlight_ram_image_count;
static _Thread_local unsigned flashlight_walk_depth;
void flashlight_trace_observer(int active){flashlight_observer_active=(unsigned)active;}
void flashlight_trace_enter(void){flashlight_walk_depth++;}
void flashlight_trace_leave(unsigned *scope){(void)scope;flashlight_walk_depth--;}
void flashlight_trace_write(uint32_t address,uint32_t bytes){
 uint32_t a=address&PSP_ADDR_MASK;
 if(!flashlight_writer_pc||!flashlight_stage||flashlight_walk_depth||!bytes||a<PSP_RAM_BASE||
    (uint64_t)a+bytes>(uint64_t)PSP_RAM_BASE+PSP_RAM_SIZE)return;
 unsigned first=(a-PSP_RAM_BASE)/4,last=(a-PSP_RAM_BASE+bytes-1)/4;
 uint32_t fn=psp_trace_last(),pc=psp_cpu.pc,ra=psp_cpu.r[PSP_REG_RA];
 for(unsigned i=first;i<=last;i++){flashlight_writer_pc[i]=pc;flashlight_writer_function[i]=fn;flashlight_writer_return[i]=ra;}
}
void flashlight_trace_access(uint32_t address,uint32_t bytes,int kind){
 if(!flashlight_output||!flashlight_live||!flashlight_stage||flashlight_walk_depth||flashlight_observer_active||!bytes)return;
 uint32_t a=address&PSP_ADDR_MASK;
 unsigned matches=0;
 for(unsigned i=0;i<flashlight_ram_image_count;i++)
  if(a<(uint64_t)flashlight_ram_images[i].address+flashlight_ram_images[i].bytes&&
     (uint64_t)a+bytes>flashlight_ram_images[i].address)matches=1;
 if(a>=0x04000000u&&a<0x04800000u)a=0x04000000u+((a-0x04000000u)&0x1fffffu);
 if(a<0x041C0000u&&(uint64_t)a+bytes>0x04170000u)matches=1;
 if(!matches)return;
 fprintf(flashlight_output,"{\"kind\":\"cpu_access\",\"frame\":%u,\"stage\":%u,\"pc\":\"%08X\",\"function\":\"%08X\",\"address\":\"%08X\",\"bytes\":%u,\"access\":%d}\n",
  flashlight_frame,flashlight_stage,psp_cpu.pc,psp_trace_last(),a,bytes,kind);
}
static void flashlight_array(const float *v,unsigned n){
 fputc('[',flashlight_output);
 for(unsigned i=0;i<n;i++){
  if(i)fputc(',',flashlight_output);
  if(isfinite(v[i]))fprintf(flashlight_output,"%.9g",(double)v[i]);
  else fprintf(flashlight_output,"\"nonfinite\"");
 }
 fputc(']',flashlight_output);
}
static void flashlight_draw(uint32_t type,uint32_t count){
 if(!flashlight_output||(flashlight_live&&!flashlight_stage))return;
 const psp_blend_state *b=&g_tl.blend;
 fprintf(flashlight_output,"{\"kind\":\"draw\",\"index\":%u,\"frame\":%u,\"list\":\"%08X\",\"command\":\"%08X\",\"submit_pc\":\"%08X\",\"primitive\":%u,\"count\":%u,\"vtype\":\"%06X\",\"vaddr\":\"%08X\",\"iaddr\":\"%08X\",",
  flashlight_draw_index++,flashlight_frame,flashlight_list_address,flashlight_command_address,psp_cpu.pc,type,count,g_ge.vtype,g_ge.vaddr,g_ge.iaddr);
 uint32_t command=flashlight_command_address&PSP_ADDR_MASK;
 if(flashlight_writer_pc&&command>=PSP_RAM_BASE&&command<PSP_RAM_BASE+PSP_RAM_SIZE){
  unsigned i=(command-PSP_RAM_BASE)/4;
  fprintf(flashlight_output,"\"producer_pc\":\"%08X\",\"producer_function\":\"%08X\",\"producer_return\":\"%08X\",",flashlight_writer_pc[i],flashlight_writer_function[i],flashlight_writer_return[i]);
 }else fprintf(flashlight_output,"\"producer_pc\":null,\"producer_function\":null,\"producer_return\":null,");
 fprintf(flashlight_output,"\"target\":{\"address\":\"%08X\",\"raw_fbp\":\"%08X\",\"stride\":%u,\"format\":%u},\"depth\":{\"address\":\"%08X\",\"raw_zbp\":\"%08X\",\"stride\":%u,\"test\":%d,\"func\":%d,\"write\":%d,\"clamp\":%d},",
  ge_fb_address(g_ge.fbp),g_ge.fbp,g_ge.fbw,g_ge.fbfmt,PSP_VRAM_BASE|(g_ge.zbp&0x001ffffeu),g_ge.zbp,g_ge.zbw,g_tl.ztest_enable,g_tl.ztest_func,!g_tl.zwrite_off,g_tl.depth_clamp);
 fprintf(flashlight_output,"\"viewport\":[%.9g,%.9g,%.9g,%.9g,%.9g,%.9g],\"offset\":[%.9g,%.9g],\"scissor\":[%d,%d,%d,%d],",
  (double)g_tl.vp_xs,(double)g_tl.vp_ys,(double)g_tl.vp_zs,(double)g_tl.vp_xc,(double)g_tl.vp_yc,(double)g_tl.vp_zc,(double)g_tl.off_x,(double)g_tl.off_y,g_ge.sc_x0,g_ge.sc_y0,g_ge.sc_x1,g_ge.sc_y1);
 fprintf(flashlight_output,"\"stencil\":{\"test\":%d,\"func\":%d,\"ref\":%d,\"mask\":%d,\"sfail\":%d,\"zfail\":%d,\"zpass\":%d},\"alpha_test\":{\"test\":%d,\"func\":%d,\"ref\":%d,\"mask\":%d},\"blend\":{\"enable\":%d,\"src\":%d,\"dst\":%d,\"equation\":%d,\"fixa\":\"%06X\",\"fixb\":\"%06X\"},\"pixel_mask\":\"%08X\",\"write_colour\":%d,\"write_alpha\":%d,\"clear\":[%d,%d,%d,%d],",
  b->stencil_test,b->stencil_func,b->stencil_ref,b->stencil_mask,b->op_sfail,b->op_zfail,b->op_zpass,b->alpha_test,b->alpha_func,b->alpha_ref,b->alpha_mask,b->enable,b->src,b->dst,b->eq,b->fixa,b->fixb,b->pixel_mask,g_tl.clear_mode?g_tl.clear_colour:1,g_tl.clear_mode?g_tl.clear_stencil:0,g_tl.clear_mode,g_tl.clear_colour,g_tl.clear_stencil,g_tl.clear_z);
 fprintf(flashlight_output,"\"effective\":{\"depth_test\":%d,\"depth_func\":%d,\"depth_write\":%d,\"stencil\":%d,\"blend\":%d,\"alpha_test\":%d,\"texture\":%d},",
  g_tl.clear_mode?1:g_tl.ztest_enable,g_tl.clear_mode?1:g_tl.ztest_func,g_tl.clear_mode?g_tl.clear_z:!g_tl.zwrite_off,
  !g_tl.clear_mode&&b->stencil_test,!g_tl.clear_mode&&b->enable,!g_tl.clear_mode&&b->alpha_test,!g_tl.clear_mode&&g_ge.tex_enable);
 fprintf(flashlight_output,"\"colour_test\":{\"enable\":%d,\"func\":%d,\"ref\":\"%06X\",\"mask\":\"%06X\"},\"logic_op\":[%d,%d],\"shade_flat\":%d,\"dither\":%d,",
  b->colour_test,b->colour_func,b->colour_ref,b->colour_mask,b->logic_enable,b->logic_op,b->shade_flat,b->dither);
 fprintf(flashlight_output,"\"texture\":{\"enable\":%u,\"address\":\"%08X\",\"stride\":%u,\"width\":%u,\"height\":%u,\"format\":%u,\"swizzled\":%u,\"function\":%u,\"rgba\":%u,\"double\":%u,\"environment\":\"%06X\",\"filter\":%u,\"wrap\":%u,\"map_mode\":%d,\"projection_mode\":%d,\"scale_offset\":[%.9g,%.9g,%.9g,%.9g],\"clut_address\":\"%08X\",\"clut_raw\":\"%06X\",\"matrix\":",
  g_ge.tex_enable,g_ge.tex_addr,g_ge.tex_stride,g_ge.tex_w,g_ge.tex_h,g_ge.tex_format,g_ge.tex_swizzled,g_ge.tex_func,g_ge.tex_tcc,g_ge.tex_double,g_ge.tex_env,g_ge.tex_filter,g_ge.tex_wrap,g_tl.tex_map_mode,g_tl.tex_proj_mode,(double)g_ge.tex_scale_u,(double)g_ge.tex_scale_v,(double)g_ge.tex_offset_u,(double)g_ge.tex_offset_v,g_ge.clut_addr,g_ge.clut_raw);
 flashlight_array(g_tl.tgen,12);fprintf(flashlight_output,",\"max_level\":%d,\"lod_mode\":%d,\"lod_bias16\":%d,\"lod_slope\":%.9g},\"lighting\":{\"enable\":%d,\"mode\":%d,\"material_update\":%d,\"material_alpha\":%d,\"specular_coefficient\":%.9g,\"global_ambient\":",g_ge.tex_max_level,g_ge.tex_lod_mode,g_ge.tex_lod_bias16,(double)g_ge.tex_lod_slope,g_tl.lighting,g_tl.light_mode,g_tl.mat_update,g_tl.mat_alpha,(double)g_tl.mat_spec_coef);
 flashlight_array(g_tl.global_amb,3);fprintf(flashlight_output,",\"emissive\":");flashlight_array(g_tl.mat_emissive,3);
 fprintf(flashlight_output,",\"ambient\":");flashlight_array(g_tl.mat_ambient,3);fprintf(flashlight_output,",\"diffuse\":");flashlight_array(g_tl.mat_diffuse,3);
 fprintf(flashlight_output,",\"specular\":");flashlight_array(g_tl.mat_specular,3);fprintf(flashlight_output,",\"lights\":[");
 for(unsigned i=0;i<4;i++){
  if(i)fputc(',',flashlight_output);
  fprintf(flashlight_output,"{\"enable\":%d,\"type\":%d,\"kind\":%d,\"exponent\":%.9g,\"cutoff\":%.9g,\"position\":",g_tl.light[i].enable,g_tl.light[i].type,g_tl.light[i].kind,(double)g_tl.light[i].exponent,(double)g_tl.light[i].cutoff);
  flashlight_array(g_tl.light[i].pos,3);fprintf(flashlight_output,",\"direction\":");flashlight_array(g_tl.light[i].dir,3);
  fprintf(flashlight_output,",\"attenuation\":");flashlight_array(g_tl.light[i].atten,3);fprintf(flashlight_output,",\"ambient\":");flashlight_array(g_tl.light[i].amb,3);
  fprintf(flashlight_output,",\"diffuse\":");flashlight_array(g_tl.light[i].dif,3);fprintf(flashlight_output,",\"specular\":");flashlight_array(g_tl.light[i].spec,3);fputc('}',flashlight_output);
 }
 fprintf(flashlight_output,"]},\"world\":");flashlight_array(g_tl.world,12);fprintf(flashlight_output,",\"view\":");flashlight_array(g_tl.view,12);
 fprintf(flashlight_output,",\"projection\":");flashlight_array(g_tl.proj,16);fprintf(flashlight_output,",\"bones\":");flashlight_array(g_tl.bone,96);
 fprintf(flashlight_output,",\"morph\":");flashlight_array(g_tl.morph_w,8);
 fprintf(flashlight_output,",\"cull\":[%d,%d],\"fog\":[%d,%.9g,%.9g,%u],\"stage\":%u}\n",g_tl.cull_enable,g_tl.cull_ccw,g_tl.fog_enable,(double)g_tl.fog_end,(double)g_tl.fog_range,g_tl.fog_colour_raw,flashlight_stage);
}
static void flashlight_transfer(void){
 if(!flashlight_output||(flashlight_live&&!flashlight_stage))return;
 uint32_t source=xfer_addr(g_ge.xfer_src,g_ge.xfer_srcw),destination=xfer_addr(g_ge.xfer_dst,g_ge.xfer_dstw);
 if(source>=0x04170000u&&source<0x041C0000u&&destination>=PSP_RAM_BASE&&destination<PSP_RAM_BASE+PSP_RAM_SIZE){
  unsigned i=0;for(;i<flashlight_ram_image_count;i++)if(flashlight_ram_images[i].address==destination)break;
  if(i<8){
   if(i==flashlight_ram_image_count)flashlight_ram_image_count++;
   unsigned width=(g_ge.xfer_size&1023u)+1u,height=((g_ge.xfer_size>>10)&1023u)+1u,bpp=(g_ge.xfer_start&1u)?4:2;
   flashlight_ram_images[i].address=destination;
   flashlight_ram_images[i].bytes=((height-1)*xfer_stride(g_ge.xfer_dstw)+width)*bpp;
  }
 }
 fprintf(flashlight_output,"{\"kind\":\"transfer\",\"after_draws\":%u,\"frame\":%u,\"command\":\"%08X\",\"src\":\"%08X\",\"dst\":\"%08X\",\"src_stride\":%u,\"dst_stride\":%u,\"src_xy\":[%u,%u],\"dst_xy\":[%u,%u],\"size\":[%u,%u],\"bpp\":%u}\n",
  flashlight_draw_index,flashlight_frame,flashlight_command_address,xfer_addr(g_ge.xfer_src,g_ge.xfer_srcw),xfer_addr(g_ge.xfer_dst,g_ge.xfer_dstw),xfer_stride(g_ge.xfer_srcw),xfer_stride(g_ge.xfer_dstw),g_ge.xfer_srcpos&1023u,(g_ge.xfer_srcpos>>10)&1023u,g_ge.xfer_dstpos&1023u,(g_ge.xfer_dstpos>>10)&1023u,(g_ge.xfer_size&1023u)+1u,((g_ge.xfer_size>>10)&1023u)+1u,(g_ge.xfer_start&1u)?4:2);
}
void flashlight_trace_start(FILE *f){flashlight_output=f;flashlight_draw_index=0;}
void flashlight_trace_frame(unsigned frame){
 flashlight_frame=frame;
 /* Optional PC snapshot for the P235 image comparison. No capture otherwise. */
 if(frame==1398){const char *path=getenv("SHO_FLASHLIGHT_CAPTURE");
  if(path&&*path)fprintf(stderr,"FLASHLIGHT capture_next=%d frame=%u\n",psp_ge_capture_next(path),frame);}
}
void flashlight_trace_stage(unsigned stage){flashlight_stage=stage;}
static void flashlight_close(void){if(flashlight_output){fclose(flashlight_output);flashlight_output=NULL;}}
void flashlight_trace_initialize(const char *directory){
 char path[1024];snprintf(path,sizeof path,"%s/flashlight.jsonl",directory);
 flashlight_output=fopen(path,"wb");if(!flashlight_output)abort();flashlight_live=1;atexit(flashlight_close);
 flashlight_writer_pc=calloc(PSP_RAM_SIZE/4,sizeof(unsigned));
 flashlight_writer_function=calloc(PSP_RAM_SIZE/4,sizeof(unsigned));
 flashlight_writer_return=calloc(PSP_RAM_SIZE/4,sizeof(unsigned));
 if(!flashlight_writer_pc||!flashlight_writer_function||!flashlight_writer_return)abort();
}
