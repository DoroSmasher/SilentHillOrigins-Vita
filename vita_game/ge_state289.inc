/* Claude 289: a PRIM record carries the GE registers, not the census.
 * psp_ge_state_save copies all of g_tl+g_ge (~2.4 KB) per PRIM on CPU0 and
 * psp_ge_state_load copies it back per record on CPU1. A third of it is each
 * GE instance's own report: the render-target census, the draw/command
 * counters, the seen-format masks, the UV range and the screen box. Nothing
 * that draws reads them (render-target census only counts, bb_* only prints).
 * The bone palette (384 bytes) is read only by skinning, i.e. when the
 * record's own vertex type has weights (41 of the truck's 283 PRIMs); other
 * records neither write nor load it. Same layout and size as
 * psp_ge_state_save; skipped bytes of a record are neither written nor read,
 * and each instance keeps counting its own census. */
#define GE289_OFF(s,m) ((size_t)((const char*)&(s).m-(const char*)&(s)))
static void __attribute__((unused)) psp_ge_state_save_regs(void *buf){
 unsigned char *t=buf,*g=t+sizeof g_tl;
 if(VT_WEIGHT(g_ge.vtype))memcpy(t,&g_tl,GE289_OFF(g_tl,bb_x0));
 else{
  memcpy(t,&g_tl,GE289_OFF(g_tl,bone));
  memcpy(t+GE289_OFF(g_tl,bone_n),&g_tl.bone_n,GE289_OFF(g_tl,bb_x0)-GE289_OFF(g_tl,bone_n));
 }
 memcpy(g,&g_ge,GE289_OFF(g_ge,targets));
 memcpy(g+GE289_OFF(g_ge,sc_x0),&g_ge.sc_x0,GE289_OFF(g_ge,tex_formats_seen)-GE289_OFF(g_ge,sc_x0));
 memcpy(g+GE289_OFF(g_ge,xfer_src),&g_ge.xfer_src,GE289_OFF(g_ge,xfers)-GE289_OFF(g_ge,xfer_src));
}
static void __attribute__((unused)) psp_ge_state_load_regs(const void *buf){
 const unsigned char *t=buf,*g=t+sizeof g_tl;
 memcpy(&g_ge,g,GE289_OFF(g_ge,targets));
 memcpy(&g_ge.sc_x0,g+GE289_OFF(g_ge,sc_x0),GE289_OFF(g_ge,tex_formats_seen)-GE289_OFF(g_ge,sc_x0));
 memcpy(&g_ge.xfer_src,g+GE289_OFF(g_ge,xfer_src),GE289_OFF(g_ge,xfers)-GE289_OFF(g_ge,xfer_src));
 if(VT_WEIGHT(g_ge.vtype)){memcpy(&g_tl,t,GE289_OFF(g_tl,bb_x0));g_bone16_ok=0;}
 else{
  memcpy(&g_tl,t,GE289_OFF(g_tl,bone));
  memcpy(&g_tl.bone_n,t+GE289_OFF(g_tl,bone_n),GE289_OFF(g_tl,bb_x0)-GE289_OFF(g_tl,bone_n));
 }
}
