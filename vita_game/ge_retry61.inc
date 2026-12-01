/* Exact memo of CPU-retry attributes within one immutable model PRIM.
 * Owns values only, not guest pointers. Full input bits are compared after
 * hashing: equal positions with different materials must never alias. */
static struct {
 uint32_t epoch,key[9];psp_vertex vertex;float clip[4];
} sho_retry_cache61[512];
static uint32_t sho_retry_epoch61;
static int sho_retry_enabled61=1;
static uint64_t sho_retry_lookups61,sho_retry_hits61;
static void sho_retry_begin61(void){
 if(!++sho_retry_epoch61){memset(sho_retry_cache61,0,sizeof sho_retry_cache61);sho_retry_epoch61=1;}
}
static unsigned sho_retry_key61(const ge_mvert *v,uint32_t key[9]){
 memcpy(key,v->pos,12);memcpy(key+3,v->nrm,12);
 key[6]=v->rgba;memcpy(key+7,&v->u,4);memcpy(key+8,&v->v,4);
 uint32_t h=2166136261u;for(unsigned i=0;i<9;i++)h=(h^key[i])*16777619u;
 return (h^(h>>16))&511;
}
static void sho_retry_bounds61(const psp_vertex *v,const float clip[4]){
 if(!(clip[3]>1e-6f))return;
 const float sx=v->precise_x,sy=v->precise_y;
 if(!g_tl.bb_seen){g_tl.bb_x0=g_tl.bb_x1=sx;g_tl.bb_y0=g_tl.bb_y1=sy;g_tl.bb_seen=1;}
 if(sx<g_tl.bb_x0)g_tl.bb_x0=sx;if(sx>g_tl.bb_x1)g_tl.bb_x1=sx;
 if(sy<g_tl.bb_y0)g_tl.bb_y0=sy;if(sy>g_tl.bb_y1)g_tl.bb_y1=sy;
}
void sho_ge_retry61_report(unsigned long long out[2]){
 out[0]=sho_retry_lookups61;out[1]=sho_retry_hits61;
 sho_retry_lookups61=sho_retry_hits61=0;
}
