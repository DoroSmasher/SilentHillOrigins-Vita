/* Claude D3 (ARCHITECTURE_DECISIONS.md): targets that are one PSP memory.
 *
 * SA_2_Mezzanine_D: 04170400 = 04170000 + 1024 B, same stride 512, 8888. On
 * the PSP it is the right half of the same framebuffer rows; the game draws
 * the room into 04170000 and the light accumulation into 04170400. With a
 * storage each, every switch exported one through RAM and imported it into
 * the other (base 4b0ba46: about 47 ms of worker time per frame).
 *
 * A target whose address lies inside the first row of a live target of the
 * same format and stride (offset X guest pixels, 0 < X < stride) now renders
 * into the parent's storage: base + X*scale texels, the parent's pitch, width
 * stride - X (the rest of the PSP row; a draw beyond it would wrap into the
 * next PSP row, which a 2x storage cannot express: such writes are clipped
 * and counted). Rows are the same rows. Both keep their own tables (dirty
 * rectangle, row proofs, fences); what one writes the other sees:
 * - a dirty mark is mirrored into the partner (shifted by the offset);
 * - resolve skips a partner when the rows to be read are current (no RAM
 *   change since they were imported), else it exports as before;
 * - an export refreshes the partner's row generations for rows it had
 *   current: the exported bytes are its own storage bytes.
 * Parent retirement turns its children back into targets with their own
 * storage (exported first); a new parent adopts existing children.
 *
 * Claude 283: a child may also start whole PSP rows below the parent's first
 * row (storage_row). Hospital/Otherworld mirror room: 04000000 (8888, stride
 * 512, grown to 512 rows) holds the main frame 0404C000 at row 152; with a
 * storage each, every mirror frame exported 0404C000 through RAM and
 * imported it into 04000000 (c282d: ~100 ms of worker time and ~4 full
 * drains per frame). Row shifts work like the column shift; consumers that
 * cannot express one (GPU view transfer) treat such a partner as foreign.
 * Separate boot gate result: shared_rows_ok. */
#ifndef VIEW_PARKED_BIT
#define VIEW_PARKED_BIT 0x80000000u   /* renderer.c park_view */
#endif
static int shared_storage_ok;   /* boot gate (shared_storage_gate.inc) */
static unsigned char storage_parent[MAX_TARGET];   /* parent index + 1; 0: own storage */
static unsigned storage_offset[MAX_TARGET];        /* guest columns from the parent's row start */
static unsigned storage_row[MAX_TARGET];           /* Claude 283: guest rows below the parent's first row */
static int shared_rows_ok;                         /* Claude 283: boot gate of row-offset views */
static void *storage_base[MAX_TARGET];             /* Claude 283: colour block holding storage_rows_cap rows */
static unsigned storage_rows_cap[MAX_TARGET];
static uint64_t shared_attached,shared_released,shared_adopted,shared_resolve_skips,shared_resolve_exports,
 shared_gen_refresh,shared_self_reads,shared_mirrors,shared_clipped,shared_transfer_moves,shared_reads_apart;
static int shared_in_table(const target *t){return t>=targets&&t<targets+MAX_TARGET;}
static target *shared_parent(const target *t){
 if(!shared_in_table(t))return NULL;const unsigned p=storage_parent[t-targets];return p?&targets[p-1]:NULL;
}
/* Texels between rows of t's storage. */
static unsigned target_pitch(const target *t){const target *p=shared_parent(t);return ((p?p->w:t->w)+7)&~7u;}
static const target *shared_root(const target *t){const target *p=shared_parent(t);return p?p:t;}
static int shared_pair(const target *a,const target *b){
 return a!=b&&shared_in_table(a)&&shared_in_table(b)&&shared_root(a)==shared_root(b);
}
/* Guest column of b's storage relative to a's (x in b = x in a - shift). */
static int shared_shift(const target *a,const target *b){
 const int oa=shared_parent(a)?(int)storage_offset[a-targets]:0,ob=shared_parent(b)?(int)storage_offset[b-targets]:0;
 return ob-oa;
}
/* Claude 283: guest row of b's storage relative to a's (y in b = y in a - shift). */
static int shared_shift_rows(const target *a,const target *b){
 const int ra=shared_parent(a)?(int)storage_row[a-targets]:0,rb=shared_parent(b)?(int)storage_row[b-targets]:0;
 return rb-ra;
}
static void mark_target_dirty_body(target *t,sho_rect r);
static int shared_mirroring;
static void shared_mirror_dirty(target *t,sho_rect r){
 if(shared_mirroring||!shared_in_table(t))return;
 shared_mirroring=1;
 for(unsigned k=0;k<nt;k++){target *o=&targets[k];
  /* a parked partner is not drawn and keeps its tables: its storage already
     has these pixels, and resolve orders them when it is unparked */
  if(!shared_pair(t,o)||(o->addr&VIEW_PARKED_BIT))continue;
  const int s=shared_shift(t,o),sr=shared_shift_rows(t,o);
  /* Claude 283b: a child rows down leaves its parent clean. The parent's one
     dirty rectangle then spanned its own top rows and the child's frame
     (c283d truck: 04000000 rows 0..424, 04020000 imports exported 64..128,
     ~50 ms each). RAM readers and imports find the child's own dirty rows
     by address; on the GPU the parent's storage already holds them. */
  if(sr<0&&shared_parent(t)==o)continue;
  sho_rect m={r.x0-s,r.y0-sr,r.x1-s,r.y1-sr};
  if(m.x0<0)m.x0=0;if(m.y0<0)m.y0=0;if(m.x1>(int)o->gw)m.x1=(int)o->gw;if(m.y1>(int)o->gh)m.y1=(int)o->gh;
  if(m.x0<m.x1&&m.y0<m.y1){mark_target_dirty_body(o,m);shared_mirrors++;}
 }
 shared_mirroring=0;
}
/* Rows [y0,y1) of t hold their imported RAM generation (an import would not
   rewrite them). */
static int shared_rows_current(const target *t,unsigned y0,unsigned y1){
 const unsigned index=(unsigned)(t-targets);const target_info *i=&live_info[index];const unsigned bpp=i->fmt==3?4:2;
 if(y1>t->gh)y1=t->gh;
 for(unsigned y=y0;y<y1;y++)
  if(!row_valid[index][y]||row_generation[index][y]!=psp_mem_range_generation(t->addr+y*i->stride*bpp,t->gw*bpp))return 0;
 return 1;
}
/* Partners of t whose generations an export of t refreshes (at most 4). */
static unsigned shared_partners(const target *t,unsigned out[4]){
 unsigned n=0;if(!shared_in_table(t))return 0;
 for(unsigned k=0;k<nt&&n<4;k++)if(shared_pair(t,&targets[k]))out[n++]=k;
 return n;
}
static void shared_report(uint64_t frame){
 fprintf(stderr,"PERF SHARED_STORAGE frame=%llu attached=%llu released=%llu adopted=%llu resolve_skips=%llu resolve_exports=%llu gen_refresh=%llu self_reads=%llu mirrors=%llu clipped=%llu transfer_moves=%llu reads_apart=%llu\n",
  (unsigned long long)frame,(unsigned long long)shared_attached,(unsigned long long)shared_released,(unsigned long long)shared_adopted,
  (unsigned long long)shared_resolve_skips,(unsigned long long)shared_resolve_exports,(unsigned long long)shared_gen_refresh,
  (unsigned long long)shared_self_reads,(unsigned long long)shared_mirrors,(unsigned long long)shared_clipped,(unsigned long long)shared_transfer_moves,
  (unsigned long long)shared_reads_apart);
 shared_resolve_skips=shared_resolve_exports=shared_gen_refresh=shared_self_reads=shared_mirrors=shared_clipped=shared_transfer_moves=shared_reads_apart=0;
}
