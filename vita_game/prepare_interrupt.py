"""Vita-only interrupt delivery fast path (00.27).

psp_interrupt_run_pending runs twice after every HLE call and walked all
67x32 subscriptions (68 KB, larger than the Cortex-A9 L1) even when nothing
was pending: ~10% of a heavy frame in the 00.26c device profile.

A flag records that some subscription may hold a pending count. Only
psp_interrupt_raise increases pending, so a scan is needed only after a raise
or while an earlier scan left something undelivered (budget, generation
change, CPU interrupts disabled mid-delivery). A stale set flag costs one
scan; a clear flag is exact because every path that can make pending
non-zero sets it. Delivery order, budget and GE callbacks are unchanged.
"""


def prepare(source):
    def replace(before, after):
        nonlocal source
        assert source.count(before) == 1, before
        source = source.replace(before, after)

    replace('static int cpu_enabled = 1, in_handler, servicing;',
            'static int cpu_enabled = 1, in_handler, servicing;\n'
            'static int sho_maybe_pending = 1; /* 00.27: some slot may hold pending > 0 */')
    replace('''        if (UINT64_MAX - slot->pending < count) slot->pending = UINT64_MAX;
        else slot->pending += count;''',
            '''        if (UINT64_MAX - slot->pending < count) slot->pending = UINT64_MAX;
        else slot->pending += count;
        sho_maybe_pending = 1;''')
    replace('''    servicing = 1;
    unsigned budget = DELIVERY_BUDGET;''',
            '''    if (!sho_maybe_pending) {
        servicing = 1;
        psp_ge_run_pending_callbacks();
        servicing = 0;
        return;
    }
    servicing = 1;
    unsigned budget = DELIVERY_BUDGET;''')
    replace('''    psp_ge_run_pending_callbacks();
    servicing = 0;
}''',
            '''    {
        int left = 0;
        for (unsigned irq = 0; irq < IRQ_COUNT && !left; irq++)
            for (unsigned sub = 0; sub < SUB_COUNT; sub++)
                if (subscriptions[irq][sub].pending) { left = 1; break; }
        sho_maybe_pending = left;
    }
    psp_ge_run_pending_callbacks();
    servicing = 0;
}''')
    return source
