/* Native render transforms. No guest register state or command encoding. */
#ifndef SHO_RENDER_MATRIX_H
#define SHO_RENDER_MATRIX_H
#include <string.h>

/* The game stores four float4 rows. Rendering consumes xyz from each row.
 * Snapshot before writing so in-place conversion cannot overwrite its input. */
static inline void sho_render_matrix_affine(float out[12], const float source[16],
                                            const float *origin) {
    float result[12];
    for (unsigned row=0;row<4;row++)
        memcpy(result+row*3,source+row*4,3*sizeof(float));
    if (origin)
        for (unsigned axis=0;axis<3;axis++) result[9+axis]-=origin[axis];
    memcpy(out,result,sizeof result);
}
#endif
