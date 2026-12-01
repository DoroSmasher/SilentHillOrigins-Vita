"""Route A2 public roots to semantic controllers, retaining interior entries.
Old root wrappers are comparison symbols; registrations and direct calls keep
their public names. The build's root/continuation audit checks both routes.
"""
import re

def leaf(source,full=False):
 for address in ('08863AF0','0886432C') if full else ('08863AF0',):
  pattern=rf'\bvoid psp_func_{address}\(void\)\s*\{{'
  assert len(re.findall(pattern,source))==1,address
  source=re.sub(pattern,f'void sho_a2_reference_{address}(void) {{',source,count=1)
 return source

def batch(source):
 for address in ('08951530','089487AC'):
  before=f'void psp_func_{address}(void) {{'
  if before in source:
   assert source.count(before)==1,address
   source=source.replace(before,f'void sho_a2_reference_{address}(void) {{',1)
 return source
