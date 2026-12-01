/* Claude 303: native flashlight volume, 0884723C BuildClippedOctagonalVolumeAndScreenBounds.
 *
 * The game builds an eight-sided light cone as a convex polyhedron in pools on
 * its own 11968-byte stack frame (088F5694..088F6814), clips it against up to
 * 13 planes (088F6370) and exports it as indexed triangles into the GE list
 * (088F6688), plus the screen rectangle of its points. This is the same
 * algorithm on native structures: identical list order, allocation order
 * (including 088F5998 testing the point free list before taking an edge),
 * float operation order and the original's quirks (a closed cap face that is
 * freed keeps being extended), from the MIPS of c299, not the decompiler.
 *
 * Guest-visible results, all committed at the end: the two GE list blocks and
 * the list cursor 08D8BA7C, light fields +0x148/+0x16C..+0x190, the pool
 * high-water words 089F59AC..B8 and the clip counter 089F59BC. The dead stack
 * pools are not reproduced. Anything outside the pools' capacity, an
 * unexpected transform callback or a trig value not yet seen returns 0 and
 * the caller runs the generated body instead.
 *
 * Trig: cos/sin/tan (088F932C/088F9568/088F967C) take only the constant
 * angles k*pi/4+pi/8 and the lamp cone; results are memoized by input bits
 * from the guest functions themselves. */
#include <setjmp.h>
/* Every float operation rounds on its own, as on the PSP FPU: no fused multiply-add. */
#pragma STDC FP_CONTRACT OFF
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("fp-contract=off")
#endif
#include <string.h>
typedef struct v3pt v3pt;typedef struct v3ed v3ed;typedef struct v3fa v3fa;
struct v3pt{v3pt*next;float x,y,z;int flag;float dist;int idx;};
struct v3ed{v3ed*next;v3pt*p1,*p2;int cls,cnt;v3ed*nw;};
struct v3fa{v3fa*next;int n;v3ed*e[16];};
static struct{
 v3pt*pfree;v3pt pts[64];int parena;
 v3ed*efree;v3ed eds[192];int earena;
 v3fa*ffree;v3fa fas[32];int farena;
 v3fa*fact;v3ed*eact;v3pt*pact;
}V3;
static jmp_buf v3_bail;static int v3_why;
static int32_t v3_g59b8;static uint32_t v3_g59bc;
#define V3BAIL(n) do{v3_why=(n);longjmp(v3_bail,1);}while(0)
uint64_t sho_vol303_stats[8];   /* native, bailed, memo_miss, shadow_ok, shadow_bad, shadow_skip */

static uint32_t v3_bits(float f){uint32_t b;memcpy(&b,&f,4);return b;}
static float v3_f(uint32_t b){float f;memcpy(&f,&b,4);return f;}

/* ---- trig memo ---- */
static struct{uint32_t fn,in,out;}v3_memo[64];static unsigned v3_memo_n;
void sho_vol303_memo_put(uint32_t fn,uint32_t in,uint32_t out){
 for(unsigned i=0;i<v3_memo_n;i++)if(v3_memo[i].fn==fn&&v3_memo[i].in==in)return;
 if(v3_memo_n<64){v3_memo[v3_memo_n].fn=fn;v3_memo[v3_memo_n].in=in;v3_memo[v3_memo_n].out=out;v3_memo_n++;}
}
static int v3_guest_trig;   /* device: may call the guest function on a miss */
static float v3_trig(uint32_t fn,float x){
 const uint32_t in=v3_bits(x);
 for(unsigned i=0;i<v3_memo_n;i++)if(v3_memo[i].fn==fn&&v3_memo[i].in==in)return v3_f(v3_memo[i].out);
 sho_vol303_stats[2]++;
 if(!v3_guest_trig)V3BAIL(1);
 psp_cpu.f[12]=x;
 if(fn==0x088F932Cu)psp_func_088F932C();else if(fn==0x088F9568u)psp_func_088F9568();else psp_func_088F967C();
 const float y=psp_cpu.f[0];sho_vol303_memo_put(fn,in,v3_bits(y));return y;
}

/* ---- pools (088F5694 .. 088F5BFC) ---- */
static v3pt*v3_point_new(const float q[3]){            /* 088F5884 + 088F5848 */
 v3pt*p=V3.pfree;
 if(!p){if(V3.parena>=64)V3BAIL(2);p=&V3.pts[V3.parena++];}else V3.pfree=p->next;
 p->x=q[0];p->y=q[1];p->z=q[2];p->next=V3.pact;V3.pact=p;return p;
}
static v3pt*v3_point_find(const float q[3]){           /* 088F58DC */
 for(v3pt*p=V3.pact;p;p=p->next){
  const float dx=p->x-q[0],dy=p->y-q[1],dz=p->z-q[2];
  const float d=dx*dx+dy*dy;
  if(d+dz*dz<v3_f(0x38D1B717u))return p;
 }
 return v3_point_new(q);
}
static v3ed*v3_edge(v3pt*a,v3pt*b){                    /* 088F5998 + 088F597C */
 for(v3ed*e=V3.eact;e;e=e->next){
  if(e->p1==a&&e->p2==b)return e;
  if(e->p1==b&&e->p2==a){v3pt*t=e->p1;e->p1=e->p2;e->p2=t;return e;}
 }
 v3ed*e;
 if(!V3.pfree){if(V3.earena>=192)V3BAIL(3);e=&V3.eds[V3.earena++];}   /* sic: the point free list */
 else{e=V3.efree;if(!e)V3BAIL(4);V3.efree=e->next;}
 e->p1=a;e->p2=b;e->next=V3.eact;V3.eact=e;return e;
}
static v3fa*v3_face_new(void){                         /* 088F5760 + 088F5740 */
 v3fa*f=V3.ffree;
 if(!f){if(V3.farena>=32)V3BAIL(5);f=&V3.fas[V3.farena++];}else V3.ffree=f->next;
 f->next=V3.fact;V3.fact=f;f->n=0;return f;
}
static v3ed*v3_face_add(v3fa*f,v3pt*a,v3pt*b){         /* 088F5A7C */
 if(a==b)return NULL;
 v3ed*e=v3_edge(a,b);const int n=f->n;
 if(v3_g59b8<n)v3_g59b8=n;
 if(n<0||n>=16)V3BAIL(6);
 f->e[n]=e;int k=0;while(f->e[k]!=e)k++;
 if(k==n)f->n=n+1;
 return e;
}
static void v3_face_free(v3fa*f){                      /* 088F5F18 */
 if(V3.fact==f)V3.fact=f->next;
 else{v3fa*p=V3.fact;if(!p)V3BAIL(7);while(p->next!=f){p=p->next;if(!p)V3BAIL(7);}p->next=f->next;}
 f->next=V3.ffree;V3.ffree=f;
}
static void v3_edge_free(v3ed*e){                      /* 088F5B68 */
 if(V3.eact==e)V3.eact=e->next;
 else{v3ed*p=V3.eact;if(!p)V3BAIL(8);while(p->next!=e){p=p->next;if(!p)V3BAIL(8);}p->next=e->next;}
 e->next=V3.efree;V3.efree=e;
}
static void v3_point_free(v3pt*q){                     /* 088F5BFC */
 if(V3.pact==q)V3.pact=q->next;
 else{v3pt*p=V3.pact;if(!p)V3BAIL(9);while(p->next!=q){p=p->next;if(!p)V3BAIL(9);}p->next=q->next;}
 q->next=V3.pfree;V3.pfree=q;
}
static void v3_cleanup(void){                          /* 088F5C50 */
 for(v3ed*e=V3.eact,*nx;e;e=nx){
  nx=e->next;int refs=0;                               /* 088F5B14 */
  for(v3fa*f=V3.fact;f;f=f->next)for(int i=0;i<f->n;i++)if(f->e[i]==e)refs++;
  if(!refs)v3_edge_free(e);
 }
 for(v3pt*p=V3.pact,*nx;p;p=nx){
  nx=p->next;int refs=0;                               /* 088F5BBC */
  for(v3ed*e=V3.eact;e;e=e->next){if(e->p1==p)refs++;if(e->p2==p)refs++;}
  if(!refs)v3_point_free(p);
 }
}

/* ---- clipping (088F565C, 088F5D1C, 088F5F6C, 088F57B8, 088F6098, 088F6104, 088F61E8, 088F6370) ---- */
static float v3_dist(const float pl[4],const v3pt*p){  /* 088F565C */
 const float a=p->x*pl[0],b=p->y*pl[1],c=p->z*pl[2];
 const float s=a+b;const float t=s+c;return t+pl[3];
}
static int v3_classify(const float pl[4]){            /* 088F5D1C */
 int neg=0,pos=0,n=0,npos=0,nneg=0;const float eps=v3_f(0x3BA3D70Au);
 for(v3pt*p=V3.pact;p;p=p->next){
  const float d=v3_dist(pl,p);p->dist=d;
  if(d==0.0f)p->flag=0;
  else if(d<=0.0f){p->flag=-1;neg++;}
  else{p->flag=1;pos++;}
  if(!(d+eps<=0.0f))npos++;
  if(d-eps<0.0f)nneg++;
  n++;
 }
 for(v3ed*e=V3.eact;e;e=e->next){
  const int a=e->p1->flag,b=e->p2->flag;
  e->cls=!a?b:!b?a:(a==b?a:2);
 }
 if(npos==n)return 1;
 if(nneg==n)return -1;
 if(!neg)return 1;
 if(pos)return 0;
 return -1;
}
static void v3_split(v3ed*e,const float pl[4]){        /* 088F5F6C */
 const int c=e->cls;
 if(c==0){e->nw=e;e->cls=0;return;}
 if(c==1){e->nw=e;return;}
 if(c==-1){e->nw=NULL;return;}
 const float d1=v3_dist(pl,e->p1),d2=v3_dist(pl,e->p2);
 const float t=(-d1)/(d2-d1);
 const v3pt*a=e->p1,*b=e->p2;
 float q[3];q[0]=(b->x-a->x)*t+a->x;q[1]=(b->y-a->y)*t+a->y;q[2]=(b->z-a->z)*t+a->z;
 v3pt*np=v3_point_new(q);np->flag=0;np->dist=0.0f;
 v3ed*ne=d1<0.0f?v3_edge(np,e->p2):v3_edge(e->p1,np);
 e->nw=ne;ne->cls=1;
}
static void v3_orient(v3fa*f){                         /* 088F57B8 */
 int n=f->n;if(n<=1)return;
 for(int i=0;i<n;){
  v3ed*e=f->e[i];i++;v3ed*x=f->e[i%n];v3pt*b=e->p2;
  if(b!=x->p1&&b!=x->p2){e->p2=e->p1;e->p1=b;n=f->n;}
 }
}
static v3ed*v3_resolve(v3ed*e){                        /* 088F6098 */
 v3ed*ne=e->nw;
 if(!ne)return NULL;
 if(ne==e)return e;
 v3pt*t=ne->p1;
 if(e->p1!=t&&e->p2!=ne->p2){ne->p1=ne->p2;ne->p2=t;return e->nw;}
 return ne;
}
static void v3_fill(v3fa*f){                           /* 088F6104 */
 int n=f->n;
 for(int i=0;i<n;){
  const int nx=i+1,r=nx%n;int j=r;
  if(f->e[i]->p2!=f->e[r]->p1){
   if(n>=16)V3BAIL(10);   /* the original would write past the face */
   for(int k=n-1;i<k;k--)f->e[k+1]=f->e[k];
   if(i<j)j++;
   n++;f->n=n;
   v3ed*ne=v3_edge(f->e[i]->p2,f->e[j]->p1);
   f->e[i+1]=ne;ne->cls=0;n=f->n;
  }
  i=nx;
 }
}
static int v3_face_clip(v3fa*f){                       /* 088F61E8 */
 const int n=f->n;int two=0,neg=0,pos=0;
 for(int i=0;i<n;i++){const int c=f->e[i]->cls;if(c==2)two++;if(c==-1)neg++;if(c==1)pos++;}
 if(n<3){v3_face_free(f);return -1;}
 if(!two&&!pos){v3_face_free(f);return -1;}
 if((!pos||!neg)&&!two)return 0;
 v3_orient(f);
 int m=f->n;
 for(int i=0;i<m;i++){f->e[i]=v3_resolve(f->e[i]);m=f->n;}
 int k=0;
 for(int i=0;i<m;i++){v3ed*e=f->e[i];f->e[k]=e;if(e)k++;}
 f->n=k;
 if(k<2){v3_face_free(f);return -1;}
 v3_fill(f);return 0;
}
static int v3_clip(const float pl[4]){                 /* 088F6370 */
 if(!V3.pact)return -1;
 v3_g59bc++;
 const int r=v3_classify(pl);
 if(r==1)return 0;
 if(r==-1){while(V3.fact)v3_face_free(V3.fact);v3_cleanup();return -2;}
 for(v3ed*e=V3.eact;e;e=e->next)v3_split(e,pl);
 for(v3fa*f=V3.fact,*nx;f;f=nx){nx=f->next;if(v3_face_clip(f)<-99)return -100;}
 v3_cleanup();
 for(v3ed*e=V3.eact;e;e=e->next)e->cnt=0;
 for(v3fa*f=V3.fact;f;f=f->next)for(int i=0;i<f->n;i++)f->e[i]->cnt++;
 int open=0;for(v3ed*e=V3.eact;e;e=e->next)if(e->cnt==1)open++;
 if(!open)return 0;
 v3ed*loose[16];int m=0;
 for(v3ed*e=V3.eact;e;e=e->next)if(e->cnt==1){
  if(m>=16)V3BAIL(11);
  loose[m++]=e;v3pt*t=e->p1;e->p1=e->p2;e->p2=t;
 }
 v3fa*face=NULL;v3pt*start=NULL,*end=NULL;int again;
 do{
  again=0;
  for(int i=0;i<m;i++){
   v3ed*e=loose[i];if(!e)continue;
   if(!face){
    face=v3_face_new();v3_face_add(face,e->p1,e->p2);
    start=e->p1;loose[i]=NULL;end=e->p2;again=1;continue;
   }
   if(e->p1==end){v3_face_add(face,e->p1,e->p2);end=e->p2;loose[i]=NULL;again=1;}
   else if(e->p2==end){v3_face_add(face,e->p1,e->p2);end=e->p1;loose[i]=NULL;again=1;}
   if(end==start){
    if(face->n<3)v3_face_free(face);   /* sic: face stays the current face */
    else face=NULL;
    again=1;
   }
  }
 }while(again);
 if(face)v3_face_free(face);
 return 0;
}

/* ---- 08995E38 through the 08996314 table ---- */
static void v3_xform(float*out,const float*in,int n,uint32_t m){
 float M[16];for(int i=0;i<15;i++)M[i]=psp_read_f32(m+4u*i);
 for(int i=0;i<n;i++,in+=3,out+=3){
  const float x=in[0],y=in[1],z=in[2];
  float a=x*M[0];const float b=y*M[4];a=a+b;const float c=z*M[8];a=a+c;
  float p=x*M[1];const float q=y*M[5];p=p+q;const float r=z*M[9];
  float u=x*M[2];const float v=y*M[6];
  const float o0=a+M[12];
  p=p+r;u=u+v;const float w=z*M[10];
  const float o1=p+M[13];u=u+w;const float o2=u+M[14];
  out[0]=o0;out[1]=o1;out[2]=o2;
 }
}
static int v3_trunc(float f,int32_t*out){
 if(!(f>-2147483648.0f&&f<2147483648.0f))return 0;
 *out=(int32_t)f;return 1;
}

/* ---- the whole function; returns 1 when committed ---- */
static int vol303_run(uint32_t light,int commit){
 v3_why=0;
 if(setjmp(v3_bail)){sho_vol303_stats[1]++;return 0;}
 const uint32_t table=psp_read32(0x08CF8634u);
 if(psp_read32(table+psp_read32(0x08D8AC0Cu)+12u)!=0x08995E38u)V3BAIL(12);
 v3_g59b8=(int32_t)psp_read32(0x089F59B8u);v3_g59bc=psp_read32(0x089F59BCu);
 V3.pfree=NULL;V3.parena=0;V3.efree=NULL;V3.earena=0;
 V3.ffree=NULL;V3.farena=0;V3.fact=NULL;V3.eact=NULL;V3.pact=NULL;
 /* ring of the cone, local space */
 float a=v3_f(0x3EC90FDAu);a=0.0f+a;
 const float inv=1.0f/v3_trig(0x088F932Cu,a);
 const float tn=v3_trig(0x088F967Cu,psp_read_f32(light+0x114u));
 float r=tn*inv;r=r*20.0f;
 float local[24],ring_pos[24];
 for(int i=0;i<8;i++){
  const float s=v3_trig(0x088F9568u,a),c=v3_trig(0x088F932Cu,a);
  local[i*3]=r*s;local[i*3+1]=r*c;local[i*3+2]=20.0f;
  a=a-v3_f(0x3F490FDAu);
 }
 const uint32_t lamp=psp_read32(light+0x10Cu);
 v3_xform(ring_pos,local,8,lamp);
 float apex_q[3]={psp_read_f32(lamp+0x30u),psp_read_f32(lamp+0x34u),psp_read_f32(lamp+0x38u)};
 v3pt*apex=v3_point_find(apex_q),*ring[8];
 for(int i=0;i<8;i++)ring[i]=v3_point_find(ring_pos+i*3);
 for(int i=1;i<=8;i++){
  v3fa*f=v3_face_new();v3pt*p=ring[i-1],*q=ring[i&7];
  v3_face_add(f,apex,p);v3_face_add(f,p,q);v3_face_add(f,q,apex);
 }
 {v3fa*f=v3_face_new();for(int k=6;k>=-1;k--)v3_face_add(f,ring[k+1],ring[k<0?7:k]);}
 /* 1: the lamp's forward plane through the light origin */
 float pl[4];
 pl[0]=psp_read_f32(lamp+0x20u);pl[1]=psp_read_f32(lamp+0x24u);pl[2]=psp_read_f32(lamp+0x28u);
 {const uint32_t o=psp_read32(light+0x108u);
  const float x=pl[0]*psp_read_f32(o+0x30u),y=pl[1]*psp_read_f32(o+0x34u),z=pl[2]*psp_read_f32(o+0x38u);
  const float s=x+y;pl[3]=-(s+z);}
 v3_clip(pl);
 /* 2: six room planes of the light view */
 {const uint32_t lv=psp_read32(psp_read32(0x089EF088u)+12u);
  if(lv)for(int i=0;i<6;i++){
   pl[0]=psp_read_f32(0x089EE918u+12u*i);pl[1]=psp_read_f32(0x089EE91Cu+12u*i);pl[2]=psp_read_f32(0x089EE920u+12u*i);
   pl[3]=psp_read_f32(lv+0xFCu+4u*i)+v3_f(0x3D4CCCCDu);v3_clip(pl);
  }}
 /* 3: six camera planes, near pair pulled in */
 const uint32_t cam=psp_read32(table);
 for(int i=0;i<6;i++){
  const uint32_t p=cam+0x94u+20u*i;
  pl[0]=-psp_read_f32(p);pl[1]=-psp_read_f32(p+4u);pl[2]=-psp_read_f32(p+8u);pl[3]=psp_read_f32(p+12u);
  if(i<2)pl[3]=pl[3]-v3_f(0x3C23D70Au);
  v3_clip(pl);
 }
 /* export (088F6688): counts first, then vertex block, then index block */
 int np=0,tris=0;for(v3pt*p=V3.pact;p;p=p->next)np++;
 for(v3fa*f=V3.fact;f;f=f->next)tris+=f->n-2;
 const float ox=psp_read_f32(0x08D8B580u),oy=psp_read_f32(0x08D8B584u),oz=psp_read_f32(0x08D8B588u);
 static uint32_t vb[64*4];static uint16_t ib[32*16*3+8];
 {int i=0;for(v3pt*p=V3.pact;p;p=p->next,i++){
  vb[i*4]=0xFF400040u;const float x=p->x-ox,y=p->y-oy,z=p->z-oz;
  vb[i*4+1]=v3_bits(x);vb[i*4+2]=v3_bits(y);vb[i*4+3]=v3_bits(z);p->idx=i;}}
 int ni=0;
 for(v3fa*f=V3.fact;f;f=f->next){
  v3_orient(f);
  for(int i=0;i<f->n-2;i++){
   if(ni+3>(int)(sizeof ib/sizeof*ib))V3BAIL(13);
   ib[ni++]=(uint16_t)f->e[0]->p1->idx;ib[ni++]=(uint16_t)f->e[i+1]->p1->idx;ib[ni++]=(uint16_t)f->e[i+2]->p1->idx;
  }
 }
 /* screen rectangle */
 int32_t rect[4]={0,0,0,0};
 if(tris){
  float pts[64*3],cs[64*3];int i=0;
  for(v3pt*p=V3.pact;p;p=p->next,i++){pts[i*3]=p->x;pts[i*3+1]=p->y;pts[i*3+2]=p->z;}
  v3_xform(cs,pts,np,cam+0x20u);
  const float W=psp_read_f32(0x089EE8ECu),H=psp_read_f32(0x089EE8F0u);
  int32_t lx,ly,hx,hy;
  for(int k=0;k<np;k++){
   const float iz=1.0f/cs[k*3+2];float x=cs[k*3]*iz;x=x*W;float y=cs[k*3+1]*iz;y=y*H;
   int32_t X,Y;if(!v3_trunc(x,&X)||!v3_trunc(y,&Y))V3BAIL(14);
   if(!k){lx=hx=X;ly=hy=Y;continue;}
   if(X<lx)lx=X;if(Y<ly)ly=Y;if(hx<X)hx=X;if(hy<Y)hy=Y;
  }
  rect[0]=lx-1;rect[1]=ly-1;rect[2]=hx+1;rect[3]=hy+1;
  if(rect[0]<0)rect[0]=0;if(rect[1]<0)rect[1]=0;
  int32_t t;
  if(!((float)rect[2]<=W)){if(!v3_trunc(W,&t))V3BAIL(14);rect[2]=t;}
  if(!((float)rect[3]<=H)){if(!v3_trunc(H,&t))V3BAIL(14);rect[3]=t;}
 }
 if(!commit)return 1;
 /* ---- commit: every guest-visible write of the original ---- */
 const uint32_t bytes=(uint32_t)np<<4;
 uint32_t cur=psp_read32(0x08D8BA7Cu);
 uint32_t nxt=cur+((bytes+3u)&~3u)+8u;
 psp_write32(cur,((nxt>>24)&15u)<<16|0x10000000u);psp_write32(cur+4u,(nxt&0xFFFFFFu)|0x08000000u);
 const uint32_t vaddr=cur+8u;if(np)psp_mem_write_block(vaddr&0x3FFFFFFFu,vb,bytes);
 cur=nxt;nxt=cur+((bytes+3u)&~3u)+8u;
 psp_write32(cur,((nxt>>24)&15u)<<16|0x10000000u);psp_write32(cur+4u,(nxt&0xFFFFFFu)|0x08000000u);
 const uint32_t iaddr=cur+8u;if(ni)psp_mem_write_block(iaddr&0x3FFFFFFFu,ib,(uint32_t)ni*2u);
 psp_write32(0x08D8BA7Cu,nxt);
 psp_write32(light+0x170u,3u);psp_write32(light+0x174u,0x1200119Cu);psp_write32(light+0x178u,(uint32_t)(tris*3));
 psp_write32(light+0x17Cu,iaddr);psp_write32(light+0x180u,vaddr);
 if(!tris)psp_write8(light+0x148u,0);
 else{
  psp_write32(light+0x184u,(uint32_t)rect[0]);psp_write32(light+0x188u,(uint32_t)rect[1]);
  psp_write32(light+0x18Cu,(uint32_t)rect[2]);psp_write32(light+0x190u,(uint32_t)rect[3]);
  psp_write8(light+0x16Cu,0);
 }
 psp_write32(0x089F59B8u,(uint32_t)v3_g59b8);psp_write32(0x089F59BCu,v3_g59bc);
 {int32_t g=(int32_t)psp_read32(0x089F59ACu);if(g<V3.parena)psp_write32(0x089F59ACu,(uint32_t)V3.parena);
  g=(int32_t)psp_read32(0x089F59B0u);if(g<V3.earena)psp_write32(0x089F59B0u,(uint32_t)V3.earena);
  g=(int32_t)psp_read32(0x089F59B4u);if(g<V3.farena)psp_write32(0x089F59B4u,(uint32_t)V3.farena);}
 sho_vol303_stats[0]++;
 return 1;
}
