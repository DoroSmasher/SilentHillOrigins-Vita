/* Owned helper job timing. Caller updates aggregates only after done.
 * No diagnostic locks, forced yields or per-job logging. */
typedef struct {uint64_t published,post_return,started,finished;unsigned active;} sho_cpu185_job;
typedef struct {
 uint64_t calls,items,dispatch,compute,join,blocked_reap,already_done;
 uint64_t dispatch_max,compute_max,join_max,blocked_reap_max;
 uint64_t signal,ready_dispatch,signal_max,ready_dispatch_max;
} sho_cpu185_stats;
static sho_cpu185_stats cpu185;
static void sho_cpu185_collect(const sho_cpu185_job *j,unsigned items,uint64_t wait,uint64_t reaped){
 if(!j->active||j->started<j->published||j->finished<j->started||reaped<j->finished)abort();
 uint64_t dispatch=j->started-j->published,compute=j->finished-j->started,join=reaped-wait;
 cpu185.calls++;cpu185.items+=items;cpu185.dispatch+=dispatch;cpu185.compute+=compute;cpu185.join+=join;
 if(dispatch>cpu185.dispatch_max)cpu185.dispatch_max=dispatch;
 if(compute>cpu185.compute_max)cpu185.compute_max=compute;
 if(join>cpu185.join_max)cpu185.join_max=join;
 uint64_t signal=j->post_return-j->published,ready=j->started>j->post_return?j->started-j->post_return:0;
 cpu185.signal+=signal;cpu185.ready_dispatch+=ready;
 if(signal>cpu185.signal_max)cpu185.signal_max=signal;
 if(ready>cpu185.ready_dispatch_max)cpu185.ready_dispatch_max=ready;
 if(wait<j->finished){uint64_t ns=reaped-j->finished;cpu185.blocked_reap+=ns;
  if(ns>cpu185.blocked_reap_max)cpu185.blocked_reap_max=ns;
 }else cpu185.already_done++;
}
