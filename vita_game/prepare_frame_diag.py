"""Only the framediag build: lexical entry instrumentation, no body rewrite.

Native replacements and selected recovered frame/RW roots are both covered.
Every generated scope is removed by strip_scopes() for a byte equality audit.
Coverage receipts list included functions and deliberately omitted tiny helpers.
"""
import ast, json, re
from pathlib import Path
HERE=Path(__file__).resolve().parent
NATIVE={'renderer','ngu','prim_front161','claude_leaf','claude_pool','defer208',
        'matrix105','matrix106','matrix107','rw184','rw189','rw115','mesh117',
        'gu118','movie','native_movie','sound309','audio','memory_fast','inflate_fast',
        'asset93','guest134','early101','local86','copy147','expand72','flash293',
        'animation_a2','particles_draw_a2'}
EXPAND={'ngx.inc','render_worker155.inc','render_prim161.inc','shared_storage.inc',
        'shared_storage_life.inc','shared_storage_gate.inc'}
ALIASES={
 '08881794':'game_frame_dispatch', '08880834':'render_scene_dispatch',
 '08880008':'render_outdoor_scene', '0887FC84':'render_indoor_scene',
 '088EC20C':'composite_fog', '088647AC':'render_scene_particles',
 '0886432C':'build_particle_vertices', '08863AF0':'build_particle_layer',
 '08974270':'camera_begin_update', '089817CC':'frame_submission_thread',
 '088DD25C':'main_game_thread', '0898B390':'select_render_target',
}
tree=ast.parse((HERE/'prepare_fn82.py').read_text(encoding='utf-8'))
GUEST=set(ALIASES)
for node in ast.walk(tree):
 if isinstance(node,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='FUNCTIONS' for t in node.targets):
  GUEST.update(ast.literal_eval(node.value))
# These are persistent thread loops, observed by the existing guest sampler.
# Timing their C lifetime would keep every descendant scope open forever.
GUEST-= {'088DD25C','089817CC','088DC25C'}

# Frame/subsystem boundaries, not each arithmetic operation or memory read.
# Omissions are explicit in coverage receipts; this is no longer advertised
# as a measurement of every nested scalar helper.
MEASURED={
 'renderer':set('game_present game_present_body render155_wait_before_present render155_join_at render155_publish render161_consume render161_publish ngx_present ngx_present_owned ngx_finish_frame_inputs ngx_show_last ngx_save_output ngx_draw ngx_texture ngx_payload ngx_fragment ngx_vformat ngx_fvariant_get ngx_vertex_uniforms ngx_fragment_uniforms ngx_particle_variant ngx_sprites3d ngx_raster_state ngx_begin ngx_end_scene ngx_clear ngx_copy ngx_image_transfer ngx_grain transfer_copy'.split()),
 'ngu':set('ngu_draw_array ngu_capture_texture ngu_decode_texture_image ngu_image_reserve ngu_expand ngu_frame_publish_root ngu_native_matrix43 ngu_upload_rgba_image'.split()),
 'claude_leaf':set('field120_run field_native field90_lanes f120_lane s121_lane s121_flush s208_settle s208_close sprites_native s122_lane s122_flush sprites2_native'.split()),
 'animation_a2':{'sho_build_bone_palette_entry','sho_apply_delta_morph_entry'},
 'particles_draw_a2':{'sho_prepare_particle_sprites_entry'},
 'claude_pool':set('pool_run join_or_die sema_join'.split()),
 'defer208':set('compute cpu0_wait materialize sho_defer208_lookup sho_defer208_unpin sho_defer208_wait sho_defer208_commit sho_defer208_materialize_all'.split()),
 'prim_front161':set('sho_prim161_front_present sho_prim161_front_light sho_prim161_front_control_finish sho_prim161_front_drain_at'.split()),
 'sound309':set('syn_mix sho_sound309_pull sho_sound309_pump track_pull pcm_read'.split()),
 'matrix107':set('m123_lane palette_lane palette_chunk palette_native_chunk sho_matrix107_loop'.split()),
 'copy147':{'sho_copy147_process'},'expand72':{'sho_expand2_rows72'},
 'native_movie':set('convert video_decode'.split()),
}

def mask(text):
 pattern=r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
 return re.sub(pattern,lambda m:re.sub(r'[^\n]',' ',m[0]),text,flags=re.S)

def mask_attributes(text):
 chars=list(text)
 for match in re.finditer(r'\b__attribute__\s*\(',text):
  start=match.start();at=match.end();depth=1
  while at<len(text) and depth:
   depth+=(text[at]=='(')-(text[at]==')');at+=1
  assert not depth,'Unclosed GCC attribute'
  for i in range(start,at):
   if chars[i]!='\n':chars[i]=' '
 return ''.join(chars)

DEFINITION=re.compile(r'(?m)^[ \t]*(?:(?:static|inline|const|unsigned|long|volatile|struct|enum)\s+)*[A-Za-z_]\w*[\s*]+(?P<name>[A-Za-z_]\w*)\s*\([^;{}]*\)\s*\{')
MARKER=re.compile(r'\n /\* FRAME_DIAG_ENTRY \*/ FRAME_DIAG_NAMED\("[^"\n]+"\);(?: frame_diag_job\([^;\n]+\);)?\n')

def strip_scopes(text):
 return MARKER.sub('',text)

def instrument(text,native,namespace=''):
 cleaned=mask_attributes(mask(text));edits=[];covered=[];omitted=[]
 matches=[m for m in DEFINITION.finditer(cleaned) if m['name'] not in {'if','while','for','switch','sizeof','return'} and not m[0].lstrip().startswith(('return ','else '))]
 for index,match in enumerate(matches):
  name=match['name']
  if name in {'if','while','for','switch','sizeof','return'}:continue
  begin=match.end()
  # Conditional C branches can contain alternative closing braces; their
  # preprocessing must be left to the compiler. Only the entry is edited.
  end=matches[index+1].start() if index+1<len(matches) else len(cleaned)
  address=name.removeprefix('psp_func_')
  guest=name.startswith('psp_func_') and address in GUEST
  # Native ABI entry scopes remain visible; other modules use coarse roots.
  chosen=(name in MEASURED.get(namespace,set()) or name.startswith(('sho_','psp_func_','game_')))
  if namespace in MEASURED:chosen=name in MEASURED[namespace] or name.startswith('psp_func_')
  # Never time continuation entries or arithmetic/clock/stdio helper glue.
  omit=(name.startswith(('psp_at_','psp_body_')) or
        any(x in name for x in ('_report','_tick','_probe','_selftest')) or
        name in {'ngx_now','ngx_comp','ngx_align','ngx_uset','ngx_rgb','ngx_rows43','ngx_col',
                 'render155_entry','worker_loop','worker_entry','worker','pcm_main','sho_pool_us',
                 's8','curve','step_env','rev_apf','rev_side','decode_block','eng_len','len_of','free_slot'} or
        (not guest and end-begin<160 and name not in {'sho_defer208_unpin','shared_pin','shared_unpin'}))
  if name.startswith('psp_func_') and address in {'088DD25C','089817CC','088DC25C','088F9454','088DE630'}:omitted.append(name);continue
  if not guest and (not native or omit or not chosen or re.search(r'\b(?:static\s+)?inline\b',match[0])):omitted.append(name);continue
  label=(ALIASES.get(address,name)+'_'+address) if guest and address in ALIASES else (namespace+'.'+name if namespace else name)
  extra=' frame_diag_job(render161_batch.ticket,frame_count);' if name=='render161_consume' else ''
  if name=='render161_publish':extra=' frame_diag_job(batch.ticket,frame_count);'
  if name=='game_present':extra=' frame_diag_job(0,frame_count);'
  edits.append((begin,'\n /* FRAME_DIAG_ENTRY */ FRAME_DIAG_NAMED('+json.dumps(label)+');'+extra+'\n'))
  covered.append(label)
 for at,s in reversed(edits):text=text[:at]+s+text[at:]
 return text,covered,omitted

def prepare(name,text,*,include_overrides=None):
 native=name.startswith('native-') and name[7:] in NATIVE
 if not native and not name.startswith('batch-'):return text,{}
 expanded=[]
 if name=='native-renderer':
  # Preserve the preprocessor context; expand only the instrumented includes.
  for inc in EXPAND:
   anchor='#include "'+inc+'"'
   if anchor in text:
    source=(include_overrides or {}).get(inc)
    if source is None:source=(HERE/inc).read_text(encoding='utf-8')
    text=text.replace(anchor,source);expanded.append(inc)
 before=text
 result,covered,omitted=instrument(text,native,name[7:] if native else '')
 assert strip_scopes(result)==before,'Instrumentation changed a function body'
 if covered:result='#include "frame_diag.h"\n'+('#include "frame_diag_waits.h"\n' if native else '')+result
 return result,dict(unit=name,functions=covered,omitted=omitted,expanded=expanded,
                    scopes_only=True,all_calls_counted=True,coverage='frame_and_subsystem_roots_no_scalar_helpers',clock='wall_us_not_CPU_cycles')
