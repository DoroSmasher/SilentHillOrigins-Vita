/* Claude 286 (SHO_GRAIN286): native-resolution film grain.
 * Origins overlays its noise texture 08D49240 (CLUT4 128x128, TBW 32) over
 * the whole frame with a FIX blend. At 2x each noise texel covered 2x2
 * pixels and the 16-shade grid read as a coarse screen, not film. The game's pass stays as it is (order against HUD and subtitles,
 * blend, the game's own noise option); only its texture is replaced by a
 * 2w x 2h one whose texels are random picks of the game's decoded texels,
 * so shades and their shares are the game's, one grain per GPU pixel. Four
 * such textures rotate per presented frame; a new game image rebuilds one
 * per change (four on the first). Textures live in uncached main RAM. */
#ifdef SHO_GRAIN286
#define GRAIN286_SLOTS 4u
static SceGxmTexture grain286_tex[GRAIN286_SLOTS];
static uint32_t *grain286_pixels[GRAIN286_SLOTS],*grain286_source;
static unsigned grain286_w,grain286_h,grain286_next,grain286_built;
static uint64_t grain286_gen=UINT64_MAX,grain286_cgen=UINT64_MAX,grain286_rebuilds,grain286_uses;
static uint32_t grain286_seed=0x2860A11Du;
static uint32_t grain286_rand(void){uint32_t x=grain286_seed;x^=x<<13;x^=x>>17;x^=x<<5;return grain286_seed=x;}
static void grain286_fill(unsigned slot){
 const unsigned n=grain286_w*grain286_h,W=grain286_w*2,H=grain286_h*2;uint32_t *o=grain286_pixels[slot];
 for(unsigned i=0;i<W*H;i++)o[i]=grain286_source[grain286_rand()%n];
}
/* After access_texture for address a: the replacement, or 0 for the normal path. */
static int grain286_texture(uint32_t a,SceGxmTexture *out){
 if(a!=0x08D49240u||tex_state.fmt!=4||tex_state.w!=128||tex_state.h!=128||tex_state.max_level)return 0;
 uint32_t tb=tex_state.stride*tex_state.h*4,cb=4096;
 if(tex173_enabled)sho_tex_ranges173(&tex_state,&clut_state,&tb,&cb);
 const uint64_t gen=psp_mem_range_generation(a,tb),cg=clut_state.addr?psp_mem_range_generation(clut_state.addr,cb):0;
 if(gen!=grain286_gen||cg!=grain286_cgen){
  static uint32_t decoded[256*256];int w=0,h=0;size_t padded=0;
  const size_t count=psp_render_decode_level_padded(&tex_state,0,&clut_state,decoded,256*256,&w,&h,&padded);
  if(!count||w<=0||h<=0||w>128||h>128)return 0;
  if(!grain286_source){
   grain286_source=malloc(128*128*4);
   for(unsigned s=0;s<GRAIN286_SLOTS;s++){grain286_pixels[s]=alloc_gpu(256*256*4,0,0,NULL);}
  }
  if(!grain286_source)return 0;
  if(grain286_w!=(unsigned)w||grain286_h!=(unsigned)h)grain286_built=0;
  grain286_w=(unsigned)w;grain286_h=(unsigned)h;memcpy(grain286_source,decoded,(size_t)w*h*4);
  for(unsigned s=0;s<GRAIN286_SLOTS;s++)if(!grain286_built||s==grain286_next){
   grain286_fill(s);
   CHECK(sceGxmTextureInitLinearStrided(&grain286_tex[s],grain286_pixels[s],SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,w*2,h*2,w*2*4));
  }
  grain286_built=1;grain286_gen=gen;grain286_cgen=cg;grain286_rebuilds++;
 }
 grain286_next=(unsigned)(frame_count%GRAIN286_SLOTS);grain286_uses++;
 *out=grain286_tex[grain286_next];
 prepared_texture_w=grain286_w;prepared_texture_h=grain286_h;prepared_alpha_lo=0;prepared_alpha_hi=1;
 return 1;
}
static void grain286_report(uint64_t frame){
 fprintf(stderr,"PERF GRAIN286 frame=%llu uses=%llu rebuilds=%llu size=%ux%u\n",(unsigned long long)frame,(unsigned long long)grain286_uses,(unsigned long long)grain286_rebuilds,grain286_w*2,grain286_h*2);
 grain286_uses=grain286_rebuilds=0;
}
#else
#define grain286_texture(a,out) 0
#define grain286_report(f) ((void)0)
#endif
