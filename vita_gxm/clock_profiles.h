#ifndef SHO_CLOCK_PROFILES_H
#define SHO_CLOCK_PROFILES_H
typedef struct {int arm,gpu,bus,xbar;} clocks;
enum {SHO_CLOCK_ARM,SHO_CLOCK_GPU,SHO_CLOCK_BUS,SHO_CLOCK_XBAR};
typedef struct {int (*set)(void *,int,int);clocks (*get)(void *);void *context;} sho_clock_api;
typedef struct {clocks requested,actual;int rc[4],cpu500_rc,fallback,ok;} sho_clock_result;
static int clocks_equal(clocks a,clocks b){return a.arm==b.arm&&a.gpu==b.gpu&&a.bus==b.bus&&a.xbar==b.xbar;}
static sho_clock_result sho_request_clocks(sho_clock_api api,clocks c,int fallback){
 sho_clock_result r={0};r.cpu500_rc=0;
 r.rc[SHO_CLOCK_ARM]=api.set(api.context,SHO_CLOCK_ARM,c.arm);
 if(fallback&&c.arm==500&&(r.rc[SHO_CLOCK_ARM]<0||api.get(api.context).arm!=500)){
  r.fallback=1;r.cpu500_rc=r.rc[SHO_CLOCK_ARM];c.arm=444;
  r.rc[SHO_CLOCK_ARM]=api.set(api.context,SHO_CLOCK_ARM,c.arm);
 }
 r.rc[SHO_CLOCK_BUS]=api.set(api.context,SHO_CLOCK_BUS,c.bus);
 r.rc[SHO_CLOCK_XBAR]=api.set(api.context,SHO_CLOCK_XBAR,c.xbar);
 r.rc[SHO_CLOCK_GPU]=api.set(api.context,SHO_CLOCK_GPU,c.gpu);
 r.requested=c;r.actual=api.get(api.context);r.ok=clocks_equal(c,r.actual);
 for(int i=0;i<4;i++)if(r.rc[i]<0)r.ok=0;
 return r;
}
#endif
