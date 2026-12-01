"""N7 semantic entry routing; original bodies/continuation labels retained."""
import re
from prepare_frame308 import NATIVE

def prepare(source,comparison=False,matrix_walk=False):
 header='#include "game_native_control.h"\n'
 old=NATIVE['08979C3C']
 if old in source:
  assert source.count(old)==1
  reference=old.replace('void psp_func_08979C3C(void)', 'void sho_n7_reference_frame_sync(void)',1)
  body='void sho_update_frame_matrix_and_notify_attachments(void);\nvoid psp_func_08979C3C(void){sho_game_frame_calls++;'
  if comparison:body+='if(sho_game_native_variant==0){sho_n7_reference_frame_sync();return;}'
  body+='sho_update_frame_matrix_and_notify_attachments();}\n'
  source=header+source.replace(old,reference+body)
 if matrix_walk:
  old=NATIVE['08979E28']
  if old in source:
   assert source.count(old)==1
   # Keep the route-exact body and global counters for archived diagnostics.
   reference=old.replace('void psp_func_08979E28(void)', 'void sho_reference_frame_subtree_matrices(void)',1).replace('psp_func_08979E28();','sho_reference_frame_subtree_matrices();')
   body='void sho_update_frame_subtree_matrices(void);\nvoid psp_func_08979E28(void){sho_update_frame_subtree_matrices();}\n'
   source=header+source.replace(old,reference+body)
  old='void psp_func_08979EB8(void) { psp_body_08979EB8(0x08979EB8u); }'
  if old in source:
   assert source.count(old)==1
   body='void sho_sync_frame_world_matrices(void);\nvoid psp_func_08979EB8(void){sho_sync_frame_world_matrices();}\n'
   source=header+source.replace(old,body)
 old='void psp_func_0895A32C(void) { psp_body_0895A32C(0x0895A32Cu); }'
 if old in source:
  assert source.count(old)==1
  body='void sho_attach_object_to_selected_pipeline(void);\nvoid psp_func_0895A32C(void){sho_game_pipeline_calls++;'
  if comparison:body+='if(sho_game_native_variant==0){psp_body_0895A32C(0x0895A32Cu);return;}'
  body+='sho_attach_object_to_selected_pipeline();}\n'
  source=header+source.replace(old,body)
 pattern=r'\bvoid psp_func_088DBFCC\(void\)\s*\{'
 matches=list(re.finditer(pattern,source));assert len(matches)<=1
 if matches:
  at=matches[0].end();source=header+source[:at]+' sho_game_native_iteration_begin();'+source[at:]
 return source
