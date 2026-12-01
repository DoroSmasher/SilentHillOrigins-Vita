"""Replace only the two scan loops; preserve calls and interior entries."""
def prepare(source):
 if 'static void psp_body_088DE724(' not in source:return source
 source=source.replace('static void psp_body_088DE724(', '#include "guest_lookup133.h"\nstatic void psp_body_088DE724(',1)
 for pc in ('088DE7D4','088DE7FC'):
  anchor=f'    /* {pc} '
  assert source.count(anchor)==1,pc
  source=source.replace(anchor,f'L_{pc}: ;\n'+anchor,1)
 for label,fn,hit,miss in [('088DE764','forward','088DE788','088DE790'),('088DE7A8','reverse','088DE7D4','088DE7FC')]:
  old=f'L_{label}: ;'
  assert source.count(old)==1,label
  source=source.replace(old,old+f' {{ int scan133=sho_lookup133_{fn}(); if(scan133==1)goto L_{hit}; if(scan133==2)goto L_{miss}; }}',1)
 return source
