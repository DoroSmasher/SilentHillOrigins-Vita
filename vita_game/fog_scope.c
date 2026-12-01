#include "fog_scope.h"
void ngu_light_mark(unsigned kind,unsigned slot);
void sho_fog_mask_end(void){ngu_light_mark(SHO_FOG_MASK_END,0);}
