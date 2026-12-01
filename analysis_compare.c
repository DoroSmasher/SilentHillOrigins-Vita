/* Same bytes, extent and seed addresses for both discovery implementations. */
#include "analyze.h"
#include "container.h"
#include "emit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned rd32(const unsigned char *p) { unsigned n; memcpy(&n,p,4); return n; }
int main(int argc,char **argv) {
    if(argc!=5) return 2;
    psp_blob b; elf_info e; a_analysis an; memset(&an,0,sizeof an);
    if(psp_blob_read(argv[1],&b) || elf_parse(b.data,b.size,&e)) return 3;
    FILE *f=fopen(argv[2],"rb"); if(!f)return 4;
    fseek(f,0,SEEK_END); long n=ftell(f)/4; rewind(f);
    uint32_t *seeds=malloc(n*4); if(fread(seeds,4,n,f)!=(size_t)n)return 5; fclose(f);
    unsigned limit=0;
    for(unsigned i=0;i<e.shnum;++i) {
        const unsigned char *s=b.data+e.shoff+i*e.shentsize;
        unsigned flags=rd32(s+8),addr=rd32(s+12),size=rd32(s+20);
        if((flags&4) && addr>=e.seg[0].addr && addr-e.seg[0].addr+size>limit)
            limit=addr-e.seg[0].addr+size;
    }
    an.code=b.data+e.seg[0].offset; an.base=e.seg[0].addr; an.size=limit;
    an.scan_base=an.base; an.scan_size=limit; an.scan_calls=1;
    an.stub_addr=e.stub_addr; an.stub_size=e.stub_size;
    an.image=an.code; an.image_base=an.base; an.image_size=e.seg[0].filesz;
    an.text_size=limit;
#ifdef OLD_ANALYSIS
    int rc=a_discover(&an,seeds,(int)n);
#else
    int rc=a_discover(&an,seeds,(int)n,3);
#endif
    free(seeds); if(rc)return 6;
    char path[1024]; snprintf(path,sizeof path,"%s/owners.bin",argv[3]);
    f=fopen(path,"wb"); if(!f)return 7; fwrite(an.owner,4,an.nwords,f); fclose(f);
    snprintf(path,sizeof path,"%s/functions.csv",argv[3]);
    f=fopen(path,"w"); if(!f)return 8;
    fprintf(f,"address,start,end,instructions,return,indirect,vfpu\n");
    for(int i=0;i<an.nfuncs;++i) {
        a_func *fn=an.funcs+i;
        fprintf(f,"%08X,%08X,%08X,%u,%u,%u,%u\n",fn->addr,fn->start,fn->end,fn->insns,fn->has_return,fn->has_indirect,fn->has_vfpu);
    }
    fclose(f);
    printf("functions=%d seeds=%ld extent=%u reached=%u imports=%d instructions=%llu invalid=%llu\n",
        an.nfuncs,n,an.size,an.bytes_reached,an.nimports,(unsigned long long)an.insns,(unsigned long long)an.invalid);
#ifndef OLD_ANALYSIS
    printf("merged=%d suppressed=%d suppressed_soft=%d\n",an.nmerged,an.nsuppressed,an.nsuppressed_soft);
#endif
    if(!strcmp(argv[4],"emit")) {
        psp_module_info mi; emit_opts opts; memset(&opts,0,sizeof opts);
        opts.outdir=argv[3]; opts.prefix="sho"; opts.module="Origins common-input comparison";
        if(e.modinfo_size && !psp_modinfo_parse(b.data,b.size,e.modinfo_offset,&mi)) {
            unsigned bias=e.seg[0].offset-e.seg[0].addr;
            int count=psp_collect_imports(b.data,b.size,&mi,bias,NULL,0);
            psp_import_entry *imports=calloc(count,sizeof *imports);
            opts.nimports=psp_collect_imports(b.data,b.size,&mi,bias,imports,count); opts.imports=imports;
            rc=a_emit(&an,&opts); free(imports);
        } else rc=a_emit(&an,&opts);
    }
    a_analysis_free(&an); psp_blob_free(&b); return rc;
}
