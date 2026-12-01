#ifndef SHO_GEOMETRY_EXACT_H
#define SHO_GEOMETRY_EXACT_H
/* Origins 08971324: fixed-register ten-plane classification. The ordinary
 * VFPU arithmetic and every observable register result are retained. */
void sho_geometry_reference(void);
void sho_geometry_exact(void);
void sho_geometry_fast(void);
void sho_geometry_classify(void);
void sho_geometry_rows62_counts(unsigned long long out[2]);
#endif
