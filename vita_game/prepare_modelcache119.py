"""PRIM-local model decode memo: dense index slots.

No cross-draw lifetime or new GPU admission. Keep address/full-byte equality;
only choose less collision-prone slots for the existing 256-entry cache.
"""


def once(s, old, new):
    assert s.count(old) == 1, (old[:100], s.count(old))
    return s.replace(old, new)


def prepare(s, skin_cache=False):
    if skin_cache:
        s = once(s, '    const int blended = g_mv_src || g_vl.w_fmt || g_vl.morph_n > 1;', '''    sho_skin_begin119(!g_mv_src && g_vl.w_fmt && g_vl.morph_n==1 && count>512 && count<=1024);
    const int blended = g_mv_src || g_vl.w_fmt || g_vl.morph_n > 1;''')
    s = once(s, '        ge_mvert skin_cache[256];', '''        ge_mvert skin_cache[256];
        sho_modelcache119[0]++;''')
    s = once(s, '            uint32_t vspan_addr = 0;', '''            uint32_t vspan_addr = 0;
            int dense_indices119 = 0;''')
    s = once(s, '''                    uint32_t hi = 0;
                    for (uint32_t k = 0; k < n; k++) {''', '''                    uint32_t hi = 0, lo119 = UINT32_MAX;
                    for (uint32_t k = 0; k < n; k++) {''')
    s = once(s, '''                        if (ix > hi) hi = ix;
                    }
                    vspan_addr = g_ge.vaddr;''', '''                        if (ix > hi) hi = ix;
                        if (ix < lo119) lo119 = ix;
                    }
                    dense_indices119 = sho_modelcache119_enabled && n && hi - lo119 < 256u;
                    if(dense_indices119)sho_modelcache119[1]++;
                    vspan_addr = g_ge.vaddr;''')
    s = once(s, '                        slot=((key>>2)^(key>>10))&255u;', '''                        slot=((key>>2)^(key>>10))&255u;
                        if(cache_indexed && dense_indices119 && ispan && vspan){
                            const uint32_t ix119=isz==1?ispan[decoded]:(uint32_t)ispan[2*decoded]|((uint32_t)ispan[2*decoded+1]<<8);
                            slot=ix119&255u;
                        }''')
    s = once(s, '                            skin=skin_cache[slot];cached=1;g_vertex_cache_hits++;',
             '                            skin=skin_cache[slot];cached=1;g_vertex_cache_hits++;sho_modelcache119[2]++;')
    s = once(s, '                    if(!cached) {',
             '                    if(!cached) {sho_modelcache119[3]++;')
    return '''/* Source memo remains PRIM-local; switch is for the differential fixture. */
static int sho_modelcache119_enabled=1;
static uint64_t sho_modelcache119[4];
void sho_ge_modelcache119_report(uint64_t out[4]){
 memcpy(out,sho_modelcache119,sizeof sho_modelcache119);
 memset(sho_modelcache119,0,sizeof sho_modelcache119);
}
''' + s
