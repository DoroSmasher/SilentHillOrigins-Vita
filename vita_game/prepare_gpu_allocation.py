"""Add failure-only allocation provenance to the game GXM core."""
def prepare(core):
    if 'GPU_ALLOCATION_FAILURE_RECORD' in core:
        return cdram_fallback(core)
    anchor='static void *alloc_gpu(unsigned bytes,int cdram,int usse,unsigned *offset){'
    assert core.count(anchor)==1
    core=core.replace(anchor,anchor+'\n unsigned requested=bytes; /* GPU_ALLOCATION_FAILURE_RECORD */',1)
    anchor='if(uid<0)fatal("sceKernelAllocMemBlock",uid);'
    assert core.count(anchor)==1
    core=core.replace(anchor,'if(uid<0){report_gpu_allocation_failure(requested,bytes,cdram,usse,uid);fatal("sceKernelAllocMemBlock",uid);}',1)
    start=core.index('static void target_init(')
    end=core.index('static target *get_target(',start)
    target=core[start:end]
    for old,new in (
        ('alloc_gpu(stride*h*4,1,0,NULL)','alloc_gpu_named(stride*h*4,1,0,NULL,"target-colour",addr,gpu_allocation_zbp)'),
        ('alloc_gpu(dw*dh*4,0,0,NULL)','alloc_gpu_named(dw*dh*4,0,0,NULL,"private-depth",addr,gpu_allocation_zbp)'),
        ('alloc_gpu(dw*dh,0,0,NULL)','alloc_gpu_named(dw*dh,0,0,NULL,"private-stencil",addr,gpu_allocation_zbp)'),
        ('alloc_gpu(stride*h*2,1,0,NULL)','alloc_gpu_named(stride*h*2,1,0,NULL,"shadow-colour",addr,gpu_allocation_zbp)')):
        assert old in target,old
        target=target.replace(old,new)
    return cdram_fallback(core[:start]+target+core[end:])


def mem_ledger(core):
    """tour1b: the core allocator records its block's role (MEMLEDGER)."""
    if 'block_ra[nb]=__builtin_return_address(0)' not in core:
        anchor='blocks[nb++]=(block){uid,p,bytes,usse};'
        assert core.count(anchor)==1,core.count(anchor)
        core=core.replace(anchor,'block_role[nb]=gpu_allocation_role;block_ra[nb]=__builtin_return_address(0);'+anchor,1)
    if 'static void *block_ra[1024];' not in core:
        head='static void *alloc_gpu(unsigned bytes,int cdram,int usse,unsigned *offset){'
        assert core.count(head)==1
        core=core.replace(head,'static const char *block_role[1024];static void *block_ra[1024];   /* tentative; gpu_allocation_diagnostics.inc */\n'+head,1)
    return core


def cdram_fallback(core):
    """Claude 281: a refused CDRAM block (fragmented: BUGS #6, 4 MiB target
    04000000 at 2x with 10 MiB CDRAM free in pieces) retries in uncached
    main RAM, which GXM maps and renders to the same way, only slower."""
    if 'CDRAM_FALLBACK281' in core:
        return mem_ledger(core)
    anchor='if(uid<0){report_gpu_allocation_failure(requested,bytes,cdram,usse,uid);fatal("sceKernelAllocMemBlock",uid);}'
    assert core.count(anchor)==1
    return mem_ledger(core).replace(anchor,'if(uid<0&&cdram&&!usse){report_gpu_allocation_failure(requested,bytes,cdram,usse,uid);'
        'uid=sceKernelAllocMemBlock("sho_gxm",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,bytes,NULL);'
        'fprintf(stderr,"GPU ALLOCATION CDRAM_FALLBACK281 role=%s bytes=%u user_rc=%08X\\n",gpu_allocation_role,bytes,(unsigned)uid);fflush(stderr);}\n'
        ' '+anchor,1)
