/* Private scalar implementation for bounded validation of the NEON decoder.
 * Both use stb's default malloc/free. It is not another asset/video pipeline. */
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_SIMD
#include "third_party/stb_image.h"
#include "game.h"
unsigned char *game_jpeg_reference(const unsigned char *data,unsigned bytes){
 int w,h,c;unsigned char *p=stbi_load_from_memory(data,bytes,&w,&h,&c,4);
 if(p&&(w!=480||h!=272)){stbi_image_free(p);return NULL;}
 return p;
}
