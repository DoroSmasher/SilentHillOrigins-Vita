"""Fuse three uninterrupted palette multiply blocks; retain loops/calls/interior entries."""
import re

def palette_blocks(source):
 a=source.index('static void psp_body_08951530(')
 b=source.index('\n/* ---------------------------------------------------------------',a)
 body=source[a:b]
 # Each match must be exactly 8 quad loads, two identity rows, a multiply,
 # then 4 stores. No calls, memory writes, branches or labels may intervene.
 comment=r'\s*/\*[^*]*\*/\s*'
 load=lambda reg,expr:comment+rf'psp_lv_q\({reg}, {expr}\);'
 p=load(4,r'(?P<left>r_\w+) \+ 0')
 for reg,off in ((5,16),(6,32),(7,48)):p+=load(reg,rf'(?P=left) \+ {off}')
 p+=load(8,r'(?P<right>r_\w+) \+ 0')
 for reg,off in ((9,16),(10,32),(11,48)):p+=load(reg,rf'(?P=right) \+ {off}')
 p+=comment+r'psp_vidt\(39, 4\);'+comment+r'psp_vidt\(43, 4\);'
 p+=comment+r'psp_vmmul\(32, 4, 40, 4\);'
 p+=comment+r'psp_sv_q\(0, (?P<dst>r_\w+) \+ 0\);'
 for reg,off in ((1,16),(2,32),(3,48)):p+=comment+rf'psp_sv_q\({reg}, (?P=dst) \+ {off}\);'
 matches=list(re.finditer(p,body));assert len(matches)==3,len(matches)
 return a,b,matches

def prepare(source):
 if 'static void psp_body_08951530(' in source:
  a,b,matches=palette_blocks(source);body=source[a:b]
  for m in reversed(matches):
   replacement='\n    if(!sho_matrix105_product(%s,%s,%s,0)){%s\n    }' % (m['dst'],m['left'],m['right'],m.group())
   body=body[:m.start()]+replacement+body[m.end():]
  source=source[:a]+body+source[b:]
  source=source.replace('static void psp_body_08951530(', 'int sho_matrix105_product(uint32_t,uint32_t,uint32_t,int);\nstatic void psp_body_08951530(',1)
 if 'void psp_func_08991D30(void)' in source:
  source=source.replace('void psp_func_08991D30(void)', 'void sho_matrix105_reference(void)',1)
 return source
