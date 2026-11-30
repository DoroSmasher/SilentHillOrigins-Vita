/* Fable PX G6: shared declarations of the narrow phase (g6_narrow.c). */
#ifndef G6_NARROW_H
#define G6_NARROW_H
/* box: two corners, c0 = (x,y,z) at 0, c1 at 12 (see g6_narrow.c) */
typedef struct { float mn[3], mx[3]; } g6_box;
/* 089D4058 TestTriangleAgainstAxisAlignedBox: 1 when the triangle may touch the box */
int g6_triangle_box(const g6_box *bx, const float v0[3], const float v1[3], const float v2[3]);
#endif
