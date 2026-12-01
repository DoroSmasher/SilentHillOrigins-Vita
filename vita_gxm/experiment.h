/* Controlled draw substitutions. Diagnostic outputs are not visual fixes. */
#ifndef SHO_GXM_EXPERIMENT_H
#define SHO_GXM_EXPERIMENT_H
#include "light_variant.h"
enum { SHO_PROBE_NORMAL, SHO_PROBE_NO_SAMPLE, SHO_PROBE_MATERIAL,
       SHO_PROBE_FLAT, SHO_PROBE_SKIP, SHO_PROBE_COUNT };
enum { SHO_GROUP_PRIMARY, SHO_GROUP_NOISE };
enum { SHO_NORMAL_SHADER_COUNT=112, SHO_EXPERIMENT_SHADER_COUNT=448 };
static unsigned sho_program_base(unsigned key){return key%SHO_BASE_SHADER_COUNT;}
static int sho_program_vertex_light(unsigned key){return key%SHO_NORMAL_SHADER_COUNT>=SHO_BASE_SHADER_COUNT;}
static unsigned sho_program_probe(unsigned key){return key/SHO_NORMAL_SHADER_COUNT;}
static unsigned sho_probe_key(unsigned normal,unsigned probe){return normal+probe*SHO_NORMAL_SHADER_COUNT;}
static int sho_noise_draw(const sg_draw *d){
 return d->target==0x0404C000&&d->tex_enable&&d->tex_func==0&&d->blend&&
        d->src==10&&d->dst==10&&d->fixa==0x202020&&d->fixb==0xFFFFFF&&!d->light;
}
static int sho_experiment_selected(unsigned scene,unsigned group,unsigned index,const sg_draw *d){
 if(group==SHO_GROUP_NOISE)return sho_noise_draw(d);
 if(scene==0)return index==79&&d->target==0x04170000&&d->n==10848&&d->blend&&!d->light;
 if(scene==1)return sho_noise_draw(d);
 return d->light&&d->target!=SG_SHADOW;
}
#endif
