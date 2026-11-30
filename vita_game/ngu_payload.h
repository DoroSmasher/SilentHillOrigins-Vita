/* CPU lifetime of all submitted draw inputs. Retained in the list arena,
 * then relocated with that list into the published immutable frame. */
#ifndef SHO_NGU_PAYLOAD_H
#define SHO_NGU_PAYLOAD_H
static unsigned ngu_payload_stride(uint32_t vt){
    static const unsigned size[4]={0,1,2,4},color[8]={0,0,0,0,2,2,2,4};
    const unsigned kind[5]={vt>>9&3,vt&3,vt>>2&7,vt>>5&3,vt>>7&3};
    const unsigned count[5]={(vt>>14&7)+1,2,1,3,3};
    unsigned offset=0,alignment=1;
    for(unsigned i=0;i<5;i++){
        unsigned s=i==2?color[kind[i]]:size[kind[i]];
        if(!s)continue;
        offset=(offset+s-1)&~(s-1);offset+=s*count[i];
        if(s>alignment)alignment=s;
    }
    return ((offset+alignment-1)&~(alignment-1))*((vt>>18&7)+1);
}
/* The largest index of count 8-bit (idx 1) or 16-bit little-endian indices.
 * Little-endian host (Vita, x86). Fable N4: four 16-bit indices per two word loads and two running maxima
 * (F0000022 0.53 ms a slow frame; a mesh of thousands of indices took a byte
 * load pair, merge and compare per index). */
static unsigned ngu_payload_max_index(const void *indices,unsigned count,unsigned idx){
    const uint8_t *p=indices;unsigned i=0,a=0,b=0;
    if(idx==1){
        for(;i+4u<=count;i+=4u){
            uint32_t w;memcpy(&w,p+i,4);
            const unsigned x0=w&0xFFu,x1=w>>8&0xFFu,x2=w>>16&0xFFu,x3=w>>24;
            a=x0>a?x0:a;b=x1>b?x1:b;a=x2>a?x2:a;b=x3>b?x3:b;
        }
        for(;i<count;i++)if(p[i]>a)a=p[i];
        return a>b?a:b;
    }
    for(;i+4u<=count;i+=4u){
        uint32_t w0,w1;memcpy(&w0,p+2u*i,4);memcpy(&w1,p+2u*i+4u,4);
        const unsigned x0=w0&0xFFFFu,x1=w0>>16,x2=w1&0xFFFFu,x3=w1>>16;
        a=x0>a?x0:a;b=x1>b?x1:b;a=x2>a?x2:a;b=x3>b?x3:b;
    }
    for(;i<count;i++){const unsigned n=(unsigned)p[i*2]|(unsigned)p[i*2+1]<<8;if(n>a)a=n;}
    return a>b?a:b;
}
static uint32_t ngu_payload_vertex_size(const ngu_record *r,const void *indices){
    const unsigned idx=r->vtype>>11&3;
    if(idx==3)return 0;
    const unsigned ib=idx?r->count*(idx==1?1u:2u):0;
    unsigned nv=r->count;
    if(ib){
        if(!indices)return 0;
        nv=ngu_payload_max_index(indices,r->count,idx)+1;
    }
    const unsigned stride=ngu_payload_stride(r->vtype);
    const uint64_t vb=(uint64_t)nv*stride;
    return vb<=UINT32_MAX?(uint32_t)vb:0;
}
/* vb: ngu_payload_vertex_size(r,indices), which the caller already has. */
static int ngu_payload_copy_sized(ngu_record *r,uint8_t *arena,uint32_t cap,uint32_t *used,
        const void *vertices,const void *indices,uint32_t vb){
    if(!r->count||!r->vaddr)return 1; /* Caller decides which inputs are temporary. */
    const unsigned idx=r->vtype>>11&3;
    const unsigned ib=idx?r->count*(idx==1?1u:2u):0;
    const uint64_t need=(((uint64_t)vb+15)&~15ull)+((ib+15u)&~15u);
    if(!arena||!vertices||!vb||*used>cap||need>cap-*used)return 0;
    r->vertex_bytes=(uint32_t)vb;r->index_bytes=ib;
    r->vertex_data=arena+*used;memcpy((void *)r->vertex_data,vertices,(size_t)vb);
    *used+=(uint32_t)((vb+15)&~15ull);
    if(ib){r->index_data=arena+*used;memcpy((void *)r->index_data,indices,ib);*used+=(ib+15u)&~15u;}
    return 1;
}
static const void *ngu_payload_relocate(const void *p,const uint8_t *from,unsigned bytes,uint8_t *to){
    uintptr_t q=(uintptr_t)p,b=(uintptr_t)from;
    return p&&q>=b&&q-b<bytes?to+(q-b):p;
}
#endif
