#ifndef SHO_EXPERIMENT17_H
#define SHO_EXPERIMENT17_H
enum {SHO17_BUFFERS=1,SHO17_LIGHT=2,SHO17_PROFILE=4};
/* A full factorial plus a final control detects drift without old sweeps. */
static const unsigned sho17_modes[]={0,1,2,3,4,5,6,7,0};
enum {SHO17_SAMPLES=12,SHO17_WARMUP=2,SHO17_SERIES=27};
static const char *sho17_names[]={"CONTROL","BUFFERS","R16 LIGHT","BUFFERS LIGHT","PROFILE","BUFFERS PROFILE","LIGHT PROFILE","ALL THREE"};
#define SHO_S_R16_SHADOW (1u<<25)
#endif
