"""N8 final-entry scopes and explicit child-call exclusions; source-only output.

Memory accessors, scalar/VFPU intrinsics and inline arithmetic stay in the body.
Guest calls (including unprofiled targets), NGU calls and named native kernels
are excluded at the call site, so self is not inclusive-minus-a-partial-list.
Protected renderer/NGU sources are never rewritten or expanded.
"""
from pathlib import Path
import ast,hashlib,json,re
from prepare_frame_diag import mask,mask_attributes,DEFINITION
HERE=Path(__file__).resolve().parent
tree=ast.parse((HERE/'prepare_fn82.py').read_text(encoding='utf-8'))
ADDRESSES=set()
for node in ast.walk(tree):
 if isinstance(node,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='FUNCTIONS' for t in node.targets):
  ADDRESSES.update(ast.literal_eval(node.value))
ADDRESSES-={'088DD25C','088DC25C','089817CC'}
NATIVE_UNITS={'rw189','frame_hierarchy_native','pipeline_native'}

def definitions(text):
 clean=mask_attributes(mask(text));result=[]
 for m in DEFINITION.finditer(clean):
  at=m.end();depth=1
  while depth and at<len(clean):
   depth+=(clean[at]=='{')-(clean[at]=='}');at+=1
  assert depth==0,m['name']
  result.append((m['name'],m.end(),at-1))
 return clean,result

def native_sites():
 result=[]
 for unit in sorted(NATIVE_UNITS):
  text=(HERE/(unit+'.c')).read_text(encoding='utf-8')
  for name,start,end in definitions(text)[1]:
   if end-start>=120 and not name.endswith(('_report','_tick')):
    result.append(unit+'.'+name)
 return result

SITES=['guest_'+a for a in sorted(ADDRESSES)]+native_sites()
IDS={name:i for i,name in enumerate(SITES)}
NATIVE_NAMES={s.split('.',1)[1] for s in SITES if not s.startswith('guest_')}
ALIASES={
 '0895A32C':'AttachObjectToSelectedPipeline','0896B728':'AtomicRenderCallback',
 '0896BCC8':'RenderMeshMaterialLoop','089534A8':'RenderSkinnedMeshMaterialLoop',
 '0896E108':'AtomicAllInOnePipelineNode','089487AC':'ApplyDeltaMorph',
 '08951530':'BuildBonePalette','08979C3C':'UpdateFrameMatrixAndNotifyAttachments',
 '08979AB8':'UpdateChildFrameMatrixAndAttachments','08979B98':'NotifyChildFrameAttachments',
 '089740D4':'SynchronizeCameraFrames','0896AC54':'TestMeshVisibility',
 '089675A4':'ApplyMeshMaterial','089675C0':'SelectMaterialSampler',
 '08967684':'BindMaterialTexture','08982E6C':'SubmitDrawArray',
 '0898C3C0':'ExecuteSelectedPipeline','0898FE00':'FlushPipelineResources',
 '08880008':'RenderOutdoorScene','08881794':'DispatchGameFrame',
 '08880834':'DispatchSceneRender','088647AC':'RenderSceneParticles',
 '08863AF0':'UpdateParticleField','0886490C':'EmitLitParticleSprites'}

def write_header(directory):
 names=[ALIASES.get(s[6:],'UnresolvedGuest')+'_'+s[6:] if s.startswith('guest_') else s for s in SITES]
 text='#define CALLBACK_PROFILE_SITES '+str(len(SITES))+'\nstatic const char *const callback_profile_names[]={\n'+''.join(json.dumps(s)+',\n' for s in names)+'};\n'
 path=Path(directory)/'callback_profile_sites.h'
 if not path.exists() or path.read_text()!=text:path.write_text(text)

def prepare(unit,text):
 native=unit.removeprefix('native-')
 if not unit.startswith('batch-') and native not in NATIVE_UNITS:return text,{}
 clean,defs=definitions(text);edits=[];entries=[];children=[]
 for name,start,end in defs:
  address=name.removeprefix('psp_func_').removeprefix('psp_body_')
  root=name.startswith('psp_func_') and address in ADDRESSES
  body=name.startswith('psp_body_') and address in ADDRESSES
  label=native+'.'+name
  native_root=native in NATIVE_UNITS and label in IDS
  if name=='psp_func_088DBFCC':
   edits.append((start,start,' callback_profile_iteration_begin();'))
  if root or native_root:
   slot=IDS['guest_'+address] if root else IDS[label]
   edits.append((start,start,'\n /* CALLBACK_PROFILE_ENTRY */ CALLBACK_PROFILE_SCOPE('+str(slot)+');\n'))
   entries.append(SITES[slot])
  if not (root or body or native_root):continue
  function_slot=IDS['guest_'+address] if root or body else IDS[label]
  # Top-level eligible call expressions; leave nested arguments inside the same
  # excluded interval. Never wrap the psp_body belonging to its public root.
  pattern=r'\b([A-Za-z_]\w*)\s*\('
  at=start
  while at<end:
   m=re.search(pattern,clean[at:end])
   if not m:break
   begin=at+m.start();call=m[1];paren=at+m.end();at=paren
   eligible=(call.startswith(('psp_func_','ngu_')) or call in NATIVE_NAMES or
             call in {'psp_dispatch','psp_call_guest','CALL'})
   if not eligible:continue
   depth=1;stop=paren
   while depth and stop<end:
    depth+=(clean[stop]=='(')-(clean[stop]==')');stop+=1
   assert not depth,(unit,name,call)
   macro=('CALLBACK_PROFILE_STATEMENT(' if call=='CALL' else 'CALLBACK_PROFILE_CHILD(')+str(function_slot)+','
   edits.append((begin,begin,macro));edits.append((stop,stop,')'))
   children.append((name,call));at=stop
 if not edits:return text,{}
 original=text
 for a,b,s in sorted(edits,reverse=True):text=text[:a]+s+text[b:]
 # An exact byte reversal proves that instrumentation introduced no body edits.
 restored=text
 offset=0
 for a,b,s in sorted(edits):
  pos=a+offset
  assert restored[pos:pos+len(s)]==s
  restored=restored[:pos]+restored[pos+len(s):]
 assert restored==original
 text='#include "callback_profile.h"\n'+text
 return text,dict(entries=entries,child_boundaries=children,entry_count=len(entries),
  child_count=len(children),original_sha256=hashlib.sha256(original.encode()).hexdigest(),
  instrumented_sha256=hashlib.sha256(text.encode()).hexdigest(),byte_reversal_verified=True,
  terminal_helpers_in_body='memory accessors, scalar/VFPU intrinsics, inline arithmetic')
