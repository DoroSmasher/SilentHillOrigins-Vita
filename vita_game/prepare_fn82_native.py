"""FN82 scopes at active native roots; no renderer/include expansion or body edits."""
import re,os
from prepare_fn82 import FUNCTIONS,EXTRA_FUNCTIONS
from prepare_frame_diag import mask,mask_attributes,DEFINITION
PERSISTENT={'088DD25C','088DC25C'}
NATIVE={'ngu_draw_array':64,'ngu_capture_texture':65,'ngu_expand':66,'ngu_frame_publish_root':67,'ngu_vcache_get':86}
def prepare(unit,text):
 if os.environ.get('SHO_FN82_SET')=='n5' and unit=='native-ngu':return text,[]
 if (not unit.startswith('native-') and unit!='imports') or unit in ('native-fn82','native-host','native-renderer'):return text,[]
 clean=mask_attributes(mask(text));edits=[];found=[]
 for m in DEFINITION.finditer(clean):
  name=m['name'];address=name.removeprefix('psp_func_').removeprefix('psp_import_')
  if name in NATIVE:slot=NATIVE[name];addr=0
  elif name.startswith(('psp_func_','psp_import_')) and address in FUNCTIONS+EXTRA_FUNCTIONS and address not in PERSISTENT:
   slot=FUNCTIONS.index(address) if address in FUNCTIONS else 69+EXTRA_FUNCTIONS.index(address);addr=int(address,16)
  else:continue
  # matrix105 already has a dedicated FN82 wrapper in slot 63.
  if name=='psp_func_08991D30':continue
  edits.append((m.end(),f'\n /* FN82_NATIVE_ENTRY */ SHO82_SCOPE({slot},0x{addr:08X}u);\n'));found.append(name)
 for at,s in reversed(edits):text=text[:at]+s+text[at:]
 if found:text='#include "fn82.h"\n'+text
 return text,found
