#ifndef SHO_MODEL_COST_PROFILE_H
#define SHO_MODEL_COST_PROFILE_H
#include <stdint.h>
enum { MODEL_COST_RECORD, MODEL_COST_INDEX_SCAN, MODEL_COST_VERTEX_ACCESS,
 MODEL_COST_VERTEX_CACHE, MODEL_COST_LIST_COMPARE, MODEL_COST_PAYLOAD_COPY,
 MODEL_COST_TEXTURE_CAPTURE, MODEL_COST_DRAW_TAIL, MODEL_COST_PHASES };
enum { MODEL_COST_VERTEX_GENERATION,MODEL_COST_VERTEX_VERIFY,MODEL_COST_VERTEX_PROMOTE,
 MODEL_COST_LIST_VERIFY,MODEL_COST_TEXTURE_GENERATION,MODEL_COST_PALETTE_GENERATION,
 MODEL_COST_TEXTURE_DECODE,MODEL_COST_DETAILS };
typedef struct model_draw_cost {
 unsigned active,bucket,phase,reads;
 uint32_t vtype,address,count;
 uint64_t first,last,phase_us[MODEL_COST_PHASES],detail_us[MODEL_COST_DETAILS];
 uint64_t vertex_bytes,index_bytes;
} model_draw_cost;
typedef struct {model_draw_cost *owner;unsigned id;uint64_t start;} model_cost_span;
void model_cost_iteration_begin(void);
void model_cost_draw_begin(model_draw_cost*,uint32_t,uint32_t,uint32_t);
void model_cost_draw_stage(model_draw_cost*,unsigned);
void model_cost_draw_end(model_draw_cost*);
model_cost_span model_cost_detail_begin(unsigned);
void model_cost_detail_end(model_cost_span*);
void model_cost_payload_size(uint32_t,uint32_t);
#define MODEL_COST_VALUE(id,expression) ({ \
 model_cost_span model_span_=model_cost_detail_begin(id); \
 __auto_type model_value_=(expression); \
 model_cost_detail_end(&model_span_); model_value_; })
#ifdef SHO_MODEL_COST_TEST
uint64_t model_cost_test_clock(void);
typedef struct {unsigned reads,errors,samples,calls;uint64_t total,parts,details;} model_cost_test_state;
model_cost_test_state model_cost_test_snapshot(void);
#endif
#endif
