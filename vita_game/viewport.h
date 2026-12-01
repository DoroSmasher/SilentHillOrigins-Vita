#ifndef SHO_NATIVE_VIEWPORT_H
#define SHO_NATIVE_VIEWPORT_H
/* GXM dimensions are unsigned. Negate the floating half-height, never the
 * unsigned height: -height * .5f wraps before conversion to float. */
typedef struct {float x_offset,x_scale,y_offset,y_scale,z_offset,z_scale;} sho_native_viewport;
static inline sho_native_viewport sho_viewport_for(unsigned width,unsigned height){
 float x=(float)width*.5f,y=(float)height*.5f;
 return (sho_native_viewport){x,x,y,-y,.5f,.5f};
}
#endif
