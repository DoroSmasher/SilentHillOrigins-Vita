#include "container.h"
#include <stdlib.h>
#include <stdio.h>
int main(int argc,char **argv) {
    if(argc!=3)return 2;
    psp_blob b; elf_info e; psp_module_info mi;
    if(psp_blob_read(argv[1],&b)||elf_parse(b.data,b.size,&e))return 3;
    unsigned bias=e.seg[0].offset-e.seg[0].addr;
    int count=psp_collect_pointer_seeds(b.data,b.size,&e,bias,NULL,0);
    unsigned *seeds=malloc((count+513)*4); int n=0; seeds[n++]=e.entry;
    if(!psp_modinfo_parse(b.data,b.size,e.modinfo_offset,&mi)) n+=psp_collect_exports(b.data,b.size,&mi,bias,seeds+n,512);
    n+=psp_collect_pointer_seeds(b.data,b.size,&e,bias,seeds+n,count);
    FILE *f=fopen(argv[2],"wb"); if(!f)return 4; fwrite(seeds,4,n,f); fclose(f);
    printf("common seeds=%d pointer seeds=%d\n",n,count); free(seeds);psp_blob_free(&b);return 0;
}
