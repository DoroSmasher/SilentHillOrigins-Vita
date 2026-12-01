"""Enter native loop at the original loop label; retain every fallback instruction."""
def prepare(source):
 old='L_08951770: ; sho_matrix106_branch(4);'
 assert source.count(old)==1
 source=source.replace(old,'L_08951770: ; if(sho_matrix107_loop())goto L_089518A8; sho_matrix106_branch(4);',1)
 return source.replace('static void psp_body_08951530(', 'int sho_matrix107_loop(void);\nstatic void psp_body_08951530(',1)
