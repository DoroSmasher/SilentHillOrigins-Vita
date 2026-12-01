#ifndef SHO_CALLBACK_PROFILE_H
#define SHO_CALLBACK_PROFILE_H
#include <stdint.h>
/* These sites execute under the serialized guest run token, never on renderer
 * workers. The token UID is published by WALL44 on existing handoffs. */
#define CALLBACK_PROFILE_CLOCK_LIMIT 128u
#define CALLBACK_PROFILE_MAX_SITES 256u
typedef struct {uint64_t begin,segment,self;unsigned slot,child,valid;int clock_slot;uint32_t uid;} callback_profile_scope;
extern volatile uint32_t callback_profile_token_uid;
extern uint32_t callback_profile_owner_uid,callback_profile_child_slot;
extern unsigned callback_profile_enabled,callback_profile_selected;
extern uint32_t callback_profile_seen[CALLBACK_PROFILE_MAX_SITES];
extern uint32_t callback_profile_target_ordinal;
callback_profile_scope *callback_profile_enter(unsigned slot);
callback_profile_scope *callback_profile_child(void);
void callback_profile_leave(callback_profile_scope *scope);
void callback_profile_iteration_begin(void);
static inline __attribute__((always_inline)) int callback_profile_owner(void){
 return callback_profile_enabled && callback_profile_token_uid==callback_profile_owner_uid;
}
static inline __attribute__((always_inline)) callback_profile_scope *callback_profile_try(unsigned slot){
 if(!callback_profile_owner())return 0;
 const uint32_t ordinal=callback_profile_seen[slot]++;
 if(callback_profile_selected!=slot+1 || ordinal!=callback_profile_target_ordinal)return 0;
 return callback_profile_enter(slot);
}
static inline __attribute__((always_inline)) callback_profile_scope *callback_profile_try_child(unsigned slot){
 if(callback_profile_child_slot!=slot+1)return 0;
 if(callback_profile_token_uid!=callback_profile_owner_uid)return 0;
 return callback_profile_child();
}
static inline __attribute__((always_inline)) void callback_profile_cleanup(callback_profile_scope **scope){
 if(*scope)callback_profile_leave(*scope);
}
#define CALLBACK_PROFILE_SCOPE(slot) callback_profile_scope *callback_auto __attribute__((cleanup(callback_profile_cleanup)))=callback_profile_try(slot)
#define CALLBACK_PROFILE_CHILD(slot,call) ({callback_profile_scope *child_auto __attribute__((cleanup(callback_profile_cleanup)))=callback_profile_try_child(slot); (call);})
#define CALLBACK_PROFILE_STATEMENT(slot,call) do {callback_profile_scope *child_auto __attribute__((cleanup(callback_profile_cleanup)))=callback_profile_try_child(slot); call;} while(0)
#endif
