/* F1 native scene renderer: assets (stage E1).
 *
 * Models, world sectors and textures read straight from the game's archive
 * (SH.ARC, RenderWare 3.7 PSP streams) into the form the GPU reads: vertex
 * streams with an attribute table, 16-bit index lists, materials, 8-bit
 * palette textures with an RGBA8888 palette, unswizzled. Nothing here knows
 * guest memory or the GE; it is plain C for the Vita and the PC test stand.
 *
 * Memory: every byte of a loaded entry comes from the caller's allocator
 * (f1_alloc): on the Vita vertex/index/texel/palette blocks are GPU-mapped,
 * on the PC plain heap. One f1_pack per archive entry; unloading the entry
 * frees the pack.
 *
 * Format facts this relies on (checked over the whole USA SH.ARC by the host
 * test, f1/host/f1_replay.c `arcscan`): native geometry positions, uvs and
 * normals are float or s8, colours 8888, weights u8, indices u16, primitives
 * strips or triangle lists; textures 4/8-bit CLUT (RGBA8888 palette) or
 * 16-bit, one level, swizzled. Anything else is refused with a reason. */
#ifndef F1_ASSET_H
#define F1_ASSET_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- allocation (the platform layer supplies it) ------------------------- */
enum { F1_MEM_CPU = 0, F1_MEM_GPU = 1 };
typedef struct {
    void *(*alloc)(void *user, size_t bytes, size_t align, int kind);
    void (*free)(void *user, void *p, int kind);
    void *user;
} f1_alloc;

/* ---- vertex streams ----------------------------------------------------- */
/* Attribute types as the GPU reads them. Values are not normalised by the GPU:
 * `scale` is the factor the shader applies (GE semantics: s8 1/128, u8
 * weights 1/128, s16 1/32768), so the backend declares U8/S8/S16 as plain
 * integers and the meaning stays exact. F32 has scale 1. U8N4 = RGBA8888
 * colour (GPU-normalised 0..1, scale 1). */
enum { F1_AT_NONE, F1_AT_U8, F1_AT_S8, F1_AT_U16, F1_AT_S16, F1_AT_F32, F1_AT_U8N4 };
enum { F1_VA_WEIGHT, F1_VA_UV, F1_VA_COLOUR, F1_VA_NORMAL, F1_VA_POS, F1_VA_COUNT };
typedef struct { uint8_t type, comps, offset, pad; float scale; } f1_vattr;

enum { F1_PRIM_TRIANGLES = 1, F1_PRIM_STRIP = 2 };
/* skin: GPU = per-vertex weights in the stream, bone palette per mesh (runs);
 * SOURCE = the geometry carries no weights in the stream: positions, normals
 * and weights live in a per-geometry source table (f1_skin_vertex) that the
 * game skins on the CPU; F1 skins it on the GPU from that table. */
enum { F1_SKIN_NONE = 0, F1_SKIN_GPU = 1, F1_SKIN_SOURCE = 2 };

/* 24 bytes as on disk. Seen: words 1-3 are the rest position, then weights (sum 255/256)
 * and bone ids; word 0 looks like a packed normal (unverified, E4 decides). */
typedef struct { float pos[4]; uint8_t weight[4], bone[4]; } f1_skin_vertex;

typedef struct {
    uint8_t prim, skin, stride, weights;      /* F1_PRIM_*, F1_SKIN_*, bytes per vertex, weights per vertex */
    f1_vattr attr[F1_VA_COUNT];
    uint32_t vertex_count;                     /* vertices in the stream */
    uint32_t index_count;                      /* 0 = sequential (draw_count vertices from 0) */
    uint32_t draw_count;                       /* vertices the draw consumes (indices, or vertices when sequential) */
    const void *vertices;                      /* GPU: vertex_count * stride bytes */
    const uint16_t *indices;                   /* GPU: index_count u16, or NULL */
    uint32_t vertex_bytes;
    uint16_t material;                         /* index in the owner's material table */
    uint16_t bone_run_first, bone_runs;        /* GPU skin: runs (first bone, count) in the model's run table */
    uint8_t has_box, alpha_min, pad[2];        /* alpha_min: lowest vertex colour alpha (255 without colours; E4 opaque rule) */
    float box[6];                              /* min xyz, max xyz (frustum-classified meshes) */
    uint32_t vtype;                            /* the source GE vertex type, kept for the host checks only */
    uint64_t vhash, ihash;                     /* content hashes of the stream and the index list */
} f1_mesh;

/* ---- textures ----------------------------------------------------------- */
enum { F1_TF_P8 = 1, F1_TF_565, F1_TF_5551, F1_TF_4444, F1_TF_8888 };
typedef struct {
    char name[32], mask[32];
    uint16_t w, h, stride;                     /* stride in texels (multiple of 16 bytes) */
    uint8_t fmt, src_depth;                    /* F1_TF_*, 4/8/16/32 as on disk */
    uint8_t filter, wrap_u, wrap_v, levels;
    uint16_t palette_entries;                  /* 16 or 256 used (P8: the table always has 256) */
    const uint32_t *palette;                   /* GPU: 256 RGBA8888 (byte order R,G,B,A), P8 only */
    const void *texels;                        /* GPU: h * stride texels, linear */
    uint32_t texel_bytes;
    uint8_t alpha_min, alpha_max, pad2[2];     /* alpha over the texels present (P8: the palette entries they use), 0..255 */
    uint64_t hash;                             /* palette + texels, the content identity */
} f1_texture;

/* ---- materials ---------------------------------------------------------- */
enum { F1_MAT_TEXTURED = 1, F1_MAT_MATFX = 2 };
typedef struct {
    uint32_t rgba;                             /* RwRGBA as stored: R in the low byte */
    float ambient, specular, diffuse;
    uint16_t flags;                            /* F1_MAT_* */
    int16_t texture;                           /* index in the pack's texture names, -1 none */
    char texture_name[32], mask_name[32];
    uint8_t filter, wrap_u, wrap_v;
    uint8_t matfx_bytes;
    uint32_t matfx_type;                       /* MatFX effect word 0 (2 env, 5 uv transform, 6 dual...) */
    const uint8_t *matfx;                      /* raw MatFX data (CPU) */
    /* the MatFX second layer (E5), decoded from the stream: effect slots {type,
     * data}: 2 env {coef, fb alpha, has texture, texture}, 4 dual {src, dst,
     * has texture, texture}, 5 uv transform {} */
    uint8_t fx_kind;                           /* F1_FX_* */
    uint8_t fx_uvxform;                        /* a uv-transform effect is present */
    uint8_t fx_src, fx_dst;                    /* dual: RenderWare blend functions (5 src alpha, 2 one ...) */
    uint8_t fx_filter, fx_wrap_u, fx_wrap_v, fx_pad;
    float fx_coef;                             /* env coefficient */
    char fx_texture_name[32];                  /* the layer's texture ("" none) */
} f1_material;
enum { F1_FX_NONE = 0, F1_FX_ENV = 1, F1_FX_DUAL = 2 };

/* ---- skin and frames ---------------------------------------------------- */
typedef struct {
    uint8_t bones, used, max_weights, mode;    /* mode: F1_SKIN_GPU / F1_SKIN_SOURCE */
    const float (*inv_bind)[16];               /* bones matrices (CPU) */
    const uint8_t (*runs)[2];                  /* GPU skin: (first bone, count) */
    uint32_t run_count;
    const f1_skin_vertex *source;              /* SOURCE: vertex_count records (GPU) */
    uint32_t source_count;
} f1_skin;

typedef struct {
    float m[12];                               /* right, up, at, pos */
    int32_t parent;                            /* -1 root */
    int32_t bone;                              /* HAnim node id, -1 none */
} f1_frame_node;

/* ---- delta morph (plugin 0x122 of the non-native faces, 089487AC) -------- */
/* stream: u32 targets; per target {u32 name bytes, name, u32 flags, u32 (6), u32 run
 * bytes, u32 elements, runs[run bytes], then per flag elements x: positions float3 (2),
 * normals float3 (0x10), prelit RGBA (8), uv float2 (4); then 16 bytes, unused here}.
 * Runs: byte b, bit 7 set = the next b & 0x7F vertices carry deltas (in order), clear =
 * skip b & 0x7F vertices; the runs cover every vertex (all 15 distinct USA plugins). The
 * array order is proven by e4.morph (the game's stream, positions and normals, to 2e-5). */
enum { F1_MORPH_POS = 2, F1_MORPH_UV = 4, F1_MORPH_COLOUR = 8, F1_MORPH_NORMAL = 0x10 };
typedef struct {
    char name[32];
    uint32_t flags;                            /* F1_MORPH_* */
    const uint8_t *runs; uint32_t run_bytes;
    uint32_t elements;                         /* vertices with deltas */
    const float *pos, *normal, *uv;            /* elements x 3 / 3 / 2 (CPU, unaligned-safe copies) */
    const uint8_t *colour;                     /* elements x 4 */
} f1_morph_target;

/* ---- models ------------------------------------------------------------- */
enum { F1_MODEL_GEOMETRY = 1, F1_MODEL_SECTOR = 2 };
typedef struct {
    uint8_t kind, native;                      /* F1_MODEL_*; native = PSP native data present (else built from the generic RW arrays) */
    uint8_t world_pvs, pad;                    /* sectors: the world carries RpPVS data (world extension 0x12A word 0 != 0) */
    uint32_t geometry_flags, vertices, triangles;
    float sphere[4];
    f1_mesh *mesh; uint16_t mesh_count;
    f1_material *material; uint16_t material_count;   /* sectors share the world's table */
    f1_skin skin;                              /* bones 0 = none */
    const float *unpack;                       /* native: 4x4 unpack matrix of mesh 0 (record[14]), CPU; NULL none */
    uint16_t clump, index;                     /* clump in the pack, geometry index in it / sector index */
    float sector_box[6];                       /* sectors: bbox */
    uint64_t key;                              /* hash of (mesh prim, vtype, count, texture name)... */
    uint64_t content;                          /* hash of every mesh's vhash, ihash */
    const char *refuse;                        /* NULL, or why the model has no F1 meshes */
    const uint8_t *delta_morph;                /* non-native geometry: raw 0x122 plugin (CPU) */
    uint32_t delta_morph_bytes;
    const f1_morph_target *morph; uint32_t morph_count;   /* the plugin decoded (0 when it did not parse) */
    /* sectors with PVS data (extension 0x12A {u32 id, u32 map bytes, 4 bytes, map}): the
     * sector's bit index and its visibility map (bit i = sector of id i is visible from here) */
    int32_t pvs_id;                            /* -1: none */
    const uint8_t *pvs_map; uint32_t pvs_bytes;
} f1_model;

typedef struct {
    f1_frame_node *frame; uint32_t frame_count;
    uint32_t atomic_count;
    struct { int32_t frame, geometry; uint32_t flags; } *atomic;
    uint32_t first_model, model_count;         /* models of this clump in the pack */
} f1_clump;

typedef struct f1_pack {
    f1_alloc a;
    char entry[64];
    f1_model *model; uint32_t model_count, model_cap;
    f1_clump *clump; uint32_t clump_count, clump_cap;
    f1_texture *texture; uint32_t texture_count, texture_cap;
    f1_material *world_material; uint32_t world_material_count;
    uint32_t worlds;
    /* every allocation, for f1_pack_free */
    struct { void *p; int kind; } *blocks; uint32_t block_count, block_cap;
    /* what was refused while loading (counted, first reason kept) */
    uint32_t refused; const char *first_refusal;
    uint32_t segments_seen, segments_unparsed;
} f1_pack;

/* Load one decompressed archive entry. Returns 0, or a negative code when the
 * entry is not a RenderWare resource container (still a valid empty pack). */
int f1_pack_load(f1_pack *pk, const f1_alloc *a, const char *entry, const uint8_t *d, size_t n);
void f1_pack_free(f1_pack *pk);
/* E5b: free the GPU-side blocks (texels, palettes; keep_streams == 0: also the vertex and
 * index streams and CPU-skin source tables), keeping every field the core reads; bytes freed */
uint64_t f1_pack_trim(f1_pack *pk, int keep_streams);

/* RpPVS, as the game uses it (0894EEC8 / 0894EE04 set the view sector from the camera
 * frame's position, 0894EAF0 / 0894EF40 skip a sector whose bit is clear in the view
 * sector's map; the sector's objects are skipped with it, world_scene_native.c):
 * sector[0..n) are one world's sectors in stream order. The view sector is the last one
 * whose box holds pos (bounds inclusive), else the first one. -1 when n is 0. */
int f1_pvs_view_sector(const f1_model *const *sector, uint32_t n, const float pos[3]);
/* 1 when sector s is drawn from view sector v: the world has no PVS, either one has no
 * PVS row, or s's bit is set in v's map */
int f1_pvs_sees(const f1_model *v, const f1_model *s);

/* 089487AC's result for mesh m of model md at weights w[0..nw) (atomic + *08CF7FE0): the
 * game adds (w - w_previous) x delta to the RW arrays (previous weights start at 0) and
 * rebuilds the stream (0895C9A0), so the stream is base + sum w_i x delta_i (colours: the
 * byte sum of each truncated term, as the game's byte arithmetic). Normals are not
 * renormalised (the game does not). dst: m->vertex_count * stride bytes, filled from
 * m->vertices first. Targets past nw use weight 0. Returns the targets applied, -1 when
 * the model has no decoded morph or the mesh is not its generic stream. */
int f1_morph_stream(const f1_model *md, const f1_mesh *m, const float *w, uint32_t nw, void *dst);

/* content hash used for every identity above (64-bit FNV-1a variant) */
uint64_t f1_hash(const void *p, size_t n, uint64_t seed);
/* key of a geometry by its mesh list: prim, GE vtype, draw count, texture name */
uint64_t f1_mesh_key_add(uint64_t key, uint32_t prim_ge, uint32_t vtype, uint32_t count, const char *texture);

#ifdef __cplusplus
}
#endif
#endif
