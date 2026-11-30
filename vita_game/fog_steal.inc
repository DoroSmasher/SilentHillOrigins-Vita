/* vrw151: who runs the puffs' step (fog_native.inc, vrw72 worker on CPU2).
 *
 * vrw150 IntroRoad fight (t 30-38 s): the game thread waited for the worker
 * 12-17 ms a frame (VRW FOGN wait_ms 25 -> 3368 ms), 19-23 FPS. The step is
 * ~1 ms of work; the worker had not even started it, something else held CPU2.
 *
 * The step is claimed once: 1 = handed over, 2 = the worker took it, 3 = the
 * game thread took it. When the game needs the result and the worker has not
 * taken it yet, the game thread runs it itself and does not wait. When the
 * worker has it, the game waits as before (the worker is already running).
 * fogw_done is signalled only for a step the worker took, and waited for only
 * then, so the semaphore stays balanced; a kick left over from a step the game
 * took finds nothing (claim 0) or the next step (claim 1, its own kick then
 * merged into this one by the semaphore's limit of 1).
 *
 * The includer defines fogw_kick, fogw_done (semaphores) and fogw_work() (the
 * step: the pending fields' motion). tests/fog_steal_test.c runs this file. */
static int fogw_claim;
static uint64_t fogw_steals, fogw_steal_us;
static void fogw_work(void);
static void fogw_hand_over(void){
    __atomic_store_n(&fogw_claim, 1, __ATOMIC_RELEASE);
    sceKernelSignalSema(fogw_kick, 1);
}
/* the worker, after each kick */
static void fogw_worker_take(void){
    int e = 1;
    if (!__atomic_compare_exchange_n(&fogw_claim, &e, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    fogw_work();
    __atomic_store_n(&fogw_claim, 0, __ATOMIC_RELEASE);
    sceKernelSignalSema(fogw_done, 1);
}
/* the game thread, when it needs the step done: 1 = it ran the step itself, 0 = the worker has it (wait for fogw_done) */
static int fogw_game_take(void){
    int e = 1;
    if (!__atomic_compare_exchange_n(&fogw_claim, &e, 3, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;
    fogw_work();
    __atomic_store_n(&fogw_claim, 0, __ATOMIC_RELEASE);
    return 1;
}
