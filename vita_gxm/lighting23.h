#ifndef SHO_LIGHTING23_H
#define SHO_LIGHTING23_H
#define SHO_S_PCF_UNITS (1u<<27)
#define SHO_S_LIGHT_SCALED (1u<<28)
#define SHO_S_R16_CHECK (1u<<30)
/* Probes preserve all four PCF taps, cone, attenuation, fog and materials.
 * Changed arithmetic rounding is validated on device before adoption. */
static unsigned sho23_light_state(unsigned original,unsigned probe){
 if(probe==1||probe==3||probe==5||probe==7)original|=SHO_S_PCF_UNITS;
 if(probe==2||probe==3||probe==5||probe==7)original|=SHO_S_LIGHT_SCALED;
 return original;
}
#endif
