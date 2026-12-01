"""Replace RW control regions only for ordinary function entries.

Interior continuation entries retain the original code. Keep the matrix/VFPU
prefix and saved-register epilogue rather than inventing a new guest ABI.
"""
import re

REGIONS=(('0896B728','0896B8C0','0896BC84','callback'),
         ('0896BCC8','0896BD74','0896C0B4','materials'))

def prepare(source):
    count=0
    for entry,start,end,name in REGIONS:
        pattern=rf'(static void psp_body_{entry}\(uint32_t _entry\) \{{.*?)(\n\}})'
        def patch(m):
            nonlocal count
            body=m[1]
            match=re.search(rf'^    /\* {start}  .*?\*/$',body,re.M)
            assert match,entry
            anchor=match[0]
            assert body.count(anchor)==1,entry
            body=body.replace(anchor,f'if(_entry==0x{entry}u && sho_mem_write_ok){{sho_rw189_{name}();goto L_{end};}}\n'+anchor,1)
            count+=1
            return body+m[2]
        source=re.sub(pattern,patch,source,flags=re.S)
    if count:
        source='extern int sho_mem_write_ok;\nextern void sho_rw189_callback(void),sho_rw189_materials(void);\n'+source
    return source
