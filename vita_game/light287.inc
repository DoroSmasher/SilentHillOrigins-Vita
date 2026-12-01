/* Claude 287 (diagnostic, SHO_LIGHT287): what the flashlight costs in the
 * truck. c283f ON vs OFF: GPU fragment idle 11.7 -> 0 ms per frame, present
 * slot waits 0 -> 9.5 ms per frame, and the main 0404C000 pass (site 1829)
 * +14 ms fragment / +13 ms vertex. The beam runs inside every lit material
 * program (cone, falloff, four R16 shadow taps). Each phase lasts three
 * report windows; PERF LIGHT287 names the phase of the window that ended:
 *  0 as shipped (reference)
 *  1 beam off in every material (ZERO_BEAM programs): the beam's whole price
 *  2 beam on, shadow taps off: the shadows' price
 * The picture is wrong in phases 1 and 2; nothing else changes. */
#ifdef SHO_LIGHT287
static unsigned light287_phase,light287_windows;
static uint64_t light287_changed;
static void light287_material(sho_material_state *m){
 if(!light287_phase||!(m->state&SHO_S_LIGHT))return;
 if(light287_phase==1){*m=sho_live_zero_material(*m);light287_changed++;}
 else if(m->state&SHO_S_SHADOWS){m->state&=~SHO_S_SHADOWS;light287_changed++;}
}
static void light287_report(uint64_t frame){
 fprintf(stderr,"PERF LIGHT287 frame=%llu phase=%u changed=%llu\n",(unsigned long long)frame,light287_phase,(unsigned long long)light287_changed);
 light287_changed=0;light287_windows++;light287_phase=(light287_windows/3u)%3u;
}
#else
#define light287_material(m) ((void)0)
#define light287_report(f) ((void)0)
#endif
