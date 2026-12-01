/* Diagnostic-only scalar metadata. Never read uploaded GPU vertices: these
 * are uncached allocations, not suitable for a CPU hash/readback per draw. */
#if SHO_FRAME_DIAG
static void ngx_diagnostic_draw(const ngu_record *rec,const ngu_raster *r,
 const ngu_view *view,const ngx_vfmt *format,const uint8_t *vertices,
 unsigned vertex_count,unsigned index_count,unsigned primitive,const SceGxmFragmentProgram *program){
 FRAME_DIAG_SCOPE();uint64_t at=ngx_now();frame_diag_gpu_meta *m=&tl205_native_meta;
 m->draws++;m->indices+=index_count;m->split_draws+=ngx_blend_force!=0;
 frame_diag_gpu_group key={.shader=ngx_vkey,.mask=r->pixel_mask,.enable=r->enable,
  .depth_func=r->depth_func,.depth_write=r->depth_write,.blend_op=r->blend_op,
  .blend_src=r->blend_src,.blend_dst=r->blend_dst,.blend_force=ngx_blend_force,.primitive=primitive,
  .pass_type=program?(unsigned)sceGxmFragmentProgramGetPassType(program):UINT32_MAX};
 unsigned i=0;for(;i<m->groups;i++)if(!memcmp(&m->group[i],&key,offsetof(frame_diag_gpu_group,pass_type)+sizeof key.pass_type))break;
 if(i==m->groups){if(i<24)m->group[m->groups++]=key;else m->group_overflow++;}
 if(i<24){
  frame_diag_gpu_group *g=&m->group[i];g->calls++;g->indices+=index_count;
  int w=view->scissor[2]-view->scissor[0]+1,h=view->scissor[3]-view->scissor[1]+1;
  if(w>0&&h>0)g->scissor_area_upper+=(uint64_t)w*h*(unsigned)scale*(unsigned)scale;
 }
 /* Keep the call ABI while eliminating all reads of payload/matrices. Zero
  * is explicitly tagged hash_available=0 by the reporter, never equality. */
 (void)rec;(void)format;(void)vertices;(void)vertex_count;
 m->metadata_us+=ngx_now()-at;
}
#else
#define ngx_diagnostic_draw(...) ((void)0)
#endif
