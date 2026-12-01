/* Claude 282 (diagnostic, SHO_ALIAS282): why the mirror room exports.
 *
 * c281d mirror room: ALIAS169_RESOLVE pays ~38 ms/frame exporting 04020000
 * (565, stride 1024, dirty 960..1024 x 0..64) for imports of 04000000 (8888,
 * stride 512, dirty 0..482 x 0..152); FINISH168 ~4 full drains/frame. By
 * the logged rectangles alias171_plan rejects on t_dirty: t's dirty x1=482
 * meets the pass at 480. Model dirty rects pad the vertex bounds by one
 * pixel (renderer.c mixed_flush), so 482 may be padding, not pixels.
 * Prints: rejects with both rectangles, and every dirty mark on 04000000
 * reaching past column 480 with its source line and, for models, the raw
 * bounds and scissor. Reports also run on the async publisher. */
#ifdef SHO_ALIAS282
typedef struct { int line; int x1; float raw_x1; int scissor_x2; unsigned calls; } a282_mark;
static a282_mark a282_marks[16];static unsigned a282_mark_overflow;
static float a282_raw_x1=-1;static int a282_scissor_x2=-1;
typedef struct { uint32_t t,k; unsigned reason; int tx0,tx1,ty0,ty1,dx0,dx1,dy0,dy1; } a282_reject;
static a282_reject a282_rejects[6];static unsigned a282_nrejects;
static void a282_note_mark(uint32_t addr,sho_rect r,int line){
 if(addr!=0x04000000u||r.x1<=480)return;
 for(unsigned i=0;i<16;i++){a282_mark *e=&a282_marks[i];
  if(e->calls&&e->line==line&&e->x1==r.x1){e->calls++;return;}
  if(!e->calls){*e=(a282_mark){line,r.x1,a282_raw_x1,a282_scissor_x2,1};return;}}
 a282_mark_overflow++;
}
static void a282_note_reject(const target *t,const target *k,unsigned reason,int tx0,int tx1,int ty0,int ty1,const target_info *ti){
 if(a282_nrejects<6)a282_rejects[a282_nrejects++]=(a282_reject){t->addr,k->addr,reason,tx0,tx1,ty0,ty1,ti->x0,ti->x1,ti->y0,ti->y1};
}
static void a282_report(uint64_t frame){
 for(unsigned i=0;i<16&&a282_marks[i].calls;i++){const a282_mark *e=&a282_marks[i];
  fprintf(stderr,"PERF ALIAS282_MARK frame=%llu t=04000000 line=%d x1=%d calls=%u raw_x1=%.4f scissor_x2=%d\n",(unsigned long long)frame,e->line,e->x1,e->calls,e->raw_x1,e->scissor_x2);}
 for(unsigned i=0;i<a282_nrejects;i++){const a282_reject *e=&a282_rejects[i];
  fprintf(stderr,"PERF ALIAS282_REJECT frame=%llu t=%08X k=%08X reason=%u pass=%d..%d x %d..%d t_dirty=%d..%d x %d..%d\n",(unsigned long long)frame,e->t,e->k,e->reason,e->tx0,e->tx1,e->ty0,e->ty1,e->dx0,e->dx1,e->dy0,e->dy1);}
 if(a282_mark_overflow)fprintf(stderr,"PERF ALIAS282_OVERFLOW frame=%llu marks=%u\n",(unsigned long long)frame,a282_mark_overflow);
 memset(a282_marks,0,sizeof a282_marks);a282_nrejects=a282_mark_overflow=0;
}
#else
#define a282_note_mark(addr,r,line) ((void)0)
#define a282_note_reject(t,k,reason,tx0,tx1,ty0,ty1,ti) ((void)0)
#define a282_report(frame) ((void)0)
#endif
