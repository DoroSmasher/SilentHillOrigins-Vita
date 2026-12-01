"""Add bounded scopes only to Codex guest units and a private timeline copy."""
import hashlib
import re

HEADER='#include "guest_cost_profile.h"\n'

def prepare_batch(source):
    original=source;edits=[]
    old='psp_dispatch(_target); sho_prof_fn = 0x0890D978u;'
    if old in source:
        assert source.count(old)==1
        new='GUEST_COST_DISPATCH(_target,psp_read32(r_s0),psp_dispatch(_target)); sho_prof_fn = 0x0890D978u;'
        source=source.replace(old,new);edits.append((old,new))
    restored=source
    for old,new in reversed(edits): restored=restored.replace(new,old,1)
    assert restored==original
    if edits: source=HEADER+source
    return source,dict(message_dispatch_sites=len(edits),reverse_exact=True)

def prepare_native(unit,source):
    original=source;edits=[];coverage=[]
    if unit=='native-wall44':
        # FN82 remains OFF. Reuse only the existing per-owner phase clock and
        # its token publication; do not enable any function-tree clocks.
        source=source.replace('SHO_CALLBACK_PROFILE','SHO_GUEST_COST_PROFILE').replace('callback_profile_token_uid','guest_cost_token_uid')
        assert source.replace('SHO_GUEST_COST_PROFILE','SHO_CALLBACK_PROFILE').replace('guest_cost_token_uid','callback_profile_token_uid')==original
        return source,dict(owner_clock_only=True,reverse_exact=True)
    if unit=='native-game_native_control':
        old='void sho_game_native_iteration_begin(void){';assert source.count(old)==1
        edits.append((old,old+'\n guest_cost_iteration_begin();'));coverage.append('iteration_boundary')
    names={
      'native-frame_hierarchy_native':(
       ('sho_update_frame_matrix_and_notify_attachments','GUEST_COST_HIERARCHY','08979C3C'),
       ('sho_sync_frame_world_matrices','GUEST_COST_HIERARCHY','08979EB8'),
       ('compose_frame_world_ordered','GUEST_COST_MATRIX','08991D30')),
      'native-model_geometry_native':(
       ('sho_render_model_geometry_native','GUEST_COST_MODEL','08952790'),
       ('sho_render_skinned_model_native','GUEST_COST_MODEL','089534A8')),
      'native-static_model_native':(('sho_render_static_model_native','GUEST_COST_MODEL','0896B728'),),
    }
    for name,kind,address in names.get(unit,()):
        pattern=r'\b(?:void|uint32_t) '+name+r'\([^;{}]*\)\s*\{'
        matches=list(re.finditer(pattern,source));assert len(matches)==1,(unit,name)
        old=matches[0][0];edits.append((old,old+f'\n GUEST_COST_SCOPE({kind},0x{address}u);'))
        coverage.append(name)
    for old,new in edits: source=source.replace(old,new,1)
    restored=source
    for old,new in reversed(edits):restored=restored.replace(new,old,1)
    assert restored==original
    if edits:source=HEADER+source
    return source,dict(entries=coverage,reverse_exact=True,source_sha256=hashlib.sha256(original.encode()).hexdigest())
