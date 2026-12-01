"""Fuse flag4000 palette arithmetic; count all branches at actual labels."""
def fragments(source):
 a=source.index('static void psp_body_08951530(');b=source.index('\n/* ---------------------------------------------------------------',a)
 body=source[a:b]
 def cut(start,end):
  x=body.index('    /* '+start+' ');y=body.index('    /* '+end+' ',x)
  return body[x:y]
 return a,b,{'constant':cut('08951740','08951750'),
             'right':cut('08951770','08951780'),
             'pair':cut('08951788','089517B8')}

def prepare(source):
 a,b,fs=fragments(source);body=source[a:b]
 assert fs['pair'].count('psp_vmmul(')==2
 assert fs['pair'].count('psp_lv_q(')==4 and fs['pair'].count('psp_sv_q(')==4
 body=body.replace(fs['constant'],'    if(!sho_matrix106_load(3,r_a0)){\n'+fs['constant']+'    }\n',1)
 body=body.replace(fs['right'],'    if(!sho_matrix106_load(2,r_a1)){\n'+fs['right']+'    }\n',1)
 body=body.replace(fs['pair'],'    if(!sho_matrix106_pair(r_s3,r_a3)){\n'+fs['pair']+'    }\n',1)
 for kind,pc in enumerate(('08951530','089515E0','0895167C','0895172C','08951770','0895180C')):
  label='L_'+pc+': ;';assert body.count(label)==1
  body=body.replace(label,label+f' sho_matrix106_branch({kind});',1)
 declarations='void sho_matrix106_branch(unsigned);\nint sho_matrix106_load(unsigned,uint32_t);\nint sho_matrix106_pair(uint32_t,uint32_t);\n'
 return source[:a]+declarations+body+source[b:]
