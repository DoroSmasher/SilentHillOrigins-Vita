/* Value-owned CPU skin memo. No guest pointers, GE output or GPU state.
   Palette selects one bank, all sample inputs are compared byte-for-byte.
   Approximate float59 policy is unchanged; never store disabled/nonfinite
   results. Cache only the pure position/normal part, not colour/UV/lighting. */
typedef struct {
 uint32_t valid,hash;float key[15],pos[3],nrm[3];
} sho_skin_entry119;
typedef struct {
 unsigned valid,bones,generation;uint64_t age;float palette[96];
 sho_skin_entry119 e[1024];
} sho_skin_bank119;
static sho_skin_bank119 sho_skin_banks119[4];
static int sho_skin_active119=-1;
static uint64_t sho_skin_age119,sho_skin_counts119[5];
static void sho_skin_begin119(int eligible){
 sho_skin_active119=-1;
 if(!eligible||!sho_modelcache119_enabled||sho_skin_disabled59)return;
 for(unsigned i=0;i<96;i++)if(!isfinite(g_tl.bone[i]))return;
 unsigned victim=0;
 for(unsigned i=0;i<4;i++){
  sho_skin_bank119 *b=sho_skin_banks119+i;
  if(b->valid&&b->bones==(unsigned)g_vl.w_n&&!memcmp(b->palette,g_tl.bone,sizeof b->palette)){
   sho_skin_active119=(int)i;b->age=++sho_skin_age119;return;
  }
  if(!b->valid||sho_skin_banks119[victim].age>b->age)victim=i;
 }
 sho_skin_bank119 *b=sho_skin_banks119+victim;
 if(!++b->generation){memset(b->e,0,sizeof b->e);b->generation=1;}
 b->valid=1;b->bones=(unsigned)g_vl.w_n;
 b->age=++sho_skin_age119;memcpy(b->palette,g_tl.bone,sizeof b->palette);
 sho_skin_active119=(int)victim;sho_skin_counts119[3]++;
}
static sho_skin_entry119 *sho_skin_find119(const ge_mvert *o,const float *w,int normal,int *hit){
 *hit=0;
 if(!sho_modelcache119_enabled||sho_skin_active119<0||sho_skin_disabled59)return NULL;
 float key[15];memcpy(key,o->pos,12);memcpy(key+3,o->nrm,12);memcpy(key+6,w,32);key[14]=(float)!!normal;
 uint32_t hash=2166136261u;
 for(unsigned i=0;i<15;i++){
  if(!isfinite(key[i]))return NULL;
  uint32_t bits;memcpy(&bits,key+i,4);hash=(hash^bits)*16777619u;
 }
 sho_skin_entry119 *e=sho_skin_banks119[sho_skin_active119].e+((hash^(hash>>16))&1023u);
 sho_skin_counts119[0]++;
 if(e->valid==sho_skin_banks119[sho_skin_active119].generation&&e->hash==hash&&!memcmp(e->key,key,sizeof key)){*hit=1;sho_skin_counts119[1]++;return e;}
 e->valid=0;e->hash=hash;memcpy(e->key,key,sizeof key);return e;
}
static void sho_skin_store119(sho_skin_entry119 *e,const ge_mvert *o,int normal){
 if(!e||sho_skin_disabled59)return;
 for(unsigned i=0;i<3;i++)if(!isfinite(o->pos[i])||(normal&&!isfinite(o->nrm[i])))return;
 memcpy(e->pos,o->pos,12);memcpy(e->nrm,o->nrm,12);
 e->valid=sho_skin_banks119[sho_skin_active119].generation;sho_skin_counts119[2]++;
}
void sho_ge_skin119_report(uint64_t out[5]){
 memcpy(out,sho_skin_counts119,sizeof sho_skin_counts119);memset(sho_skin_counts119,0,sizeof sho_skin_counts119);
}
