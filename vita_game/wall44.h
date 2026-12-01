#ifndef SHO_WALL44_H
#define SHO_WALL44_H
#include <stdint.h>
#include <stdio.h>
enum {W44_NO_TOKEN,W44_HANDOFF,W44_GUEST,W44_HLE_PRE,W44_HLE_HANDLER,
 W44_HLE_POST,W44_SCHED,W44_GE,W44_BACKEND,W44_PRESENT,W44_FINISH,
 W44_MOVIE_READ,W44_MOVIE_DECODE,W44_MOVIE_WRITE,W44_IMPORT,W44_EXPORT,
 W44_TEXTURE,W44_OUTPUT,W44_REPORT,W44_SUBMIT,W44_COUNT};
typedef struct {unsigned slot,kind;uint32_t nid;int valid;} wall44_scope;
typedef struct {uint32_t nid;uint64_t us,entries;} wall44_hle;
typedef struct {uint64_t start,end,phase[W44_COUNT],transitions,errors;
 wall44_hle hle[256];unsigned hle_count;uint64_t hle_overflow_us;} wall44_result;
void wall44_start(int enabled);
void wall44_token(int slot,uint32_t uid);
void wall44_resume(int slot);
wall44_scope wall44_enter(unsigned kind,uint32_t nid);
/* A single HLE scope changes phase in place. It owns its saved slot across
 * blocking calls and nested callbacks, so phase changes need no TLS lookup.
 * The returned timestamp can also measure host_work; zero means disabled. */
wall44_scope wall44_hle_enter(uint32_t nid);
uint64_t wall44_hle_phase(wall44_scope *scope,unsigned kind,uint32_t nid);
void wall44_leave(wall44_scope *scope);
void wall44_snapshot(wall44_result *out);
void wall44_report(FILE *out,uint64_t frame,int movie_active,uint64_t movie_frames,int movie_asset,unsigned movie_local_frame);
/* Guest-token owner only. No render drain; seq counts presentation calls,
 * including duplicate SetFrameBuf calls, rather than displayed GPU frames. */
void wall44_present199(FILE *out,int async,int movie_active);
int game_wall_slot(void); /* Read-only scheduler TLS; never takes its lock. */
#define WALL44_SCOPE(kind,nid) wall44_scope wall44_auto __attribute__((cleanup(wall44_leave)))=wall44_enter(kind,nid)
#endif
