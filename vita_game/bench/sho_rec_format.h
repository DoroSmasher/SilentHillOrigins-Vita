/* Bench stand, F1 data recorder: the recording file (run/rec/<name>.shrec).
 * The layout is documented in bench/SHO_REC_FORMAT.md; bench/shrec.py reads
 * it. Every field is a little-endian 32-bit word (u32, i32 or float) or a
 * byte array; every struct is a multiple of 4 bytes. Version 2 (f1rec): the version-1 rows plus the additive chunks at the end. */
#ifndef SHO_REC_FORMAT_H
#define SHO_REC_FORMAT_H
#include <stdint.h>

#define SHREC_MAGIC   0x43524853u   /* "SHRC" */
#define SHREC_VERSION 2u   /* f1rec: version-2 chunks below; a reader of 1 sees unknown kinds */
typedef struct {
    uint32_t magic, version, header_bytes, endian;   /* endian = 0x01020304 */
    char name[48];                                   /* the file stem */
} shrec_header;

/* chunk: {kind, bytes, tag} + payload of `bytes` (a multiple of 4) */
typedef struct { uint32_t kind, bytes, tag; } shrec_chunk;
enum {
    SHREC_SESSION = 1,   /* shrec_session */
    SHREC_VIEW = 2,      /* shrec_view: one look direction / record step */
    SHREC_FRAME = 3,     /* shrec_frame: one recorded game frame (tag) */
    SHREC_PASS = 4,      /* shrec_pass[]: the frame's scene events in order */
    SHREC_ATOMIC = 5,    /* shrec_atomic[]: every atomic drawn, in draw order */
    SHREC_MESH = 6,      /* shrec_mesh[] */
    SHREC_BONES = 7,     /* float[16][]: skin hierarchy matrices */
    SHREC_LIGHT = 8,     /* shrec_light[] */
    SHREC_SECTOR = 9,    /* shrec_sector[] */
    SHREC_TEXTURE = 10,  /* shrec_texture[]: textures first met in this file */
    SHREC_MATFX = 11,    /* shrec_matfx[]: raw MatFX material data */
    SHREC_OUTPUT = 32,   /* shrec_output + the N2 v2 bytes of the renderer's frame */
    SHREC_MISSING = 33,  /* shrec_missing: a recorded frame without output */
    SHREC_END = 15       /* shrec_end + inventory text */
};

typedef struct {
    uint32_t session, flags, ngu_serial, reserved;
    char build[32];
} shrec_session;
typedef struct {
    uint32_t view, frames;                   /* index in the file, frames wanted */
    char label[48];
    float player[5];                         /* x, y, z, facing x, facing z */
    uint32_t player_valid, torch_on, reserved;
} shrec_view;
enum { SHREC_TRUNC_PASS = 1, SHREC_TRUNC_ATOMIC = 2, SHREC_TRUNC_MESH = 4, SHREC_TRUNC_BONES = 8,
       SHREC_TRUNC_LIGHT = 16, SHREC_TRUNC_SECTOR = 32, SHREC_TRUNC_TEXTURE = 64 };
typedef struct {
    uint32_t tag, view, index, ngu_serial;   /* index: frame in the view */
    uint32_t passes, atomics, meshes, bones, lights, sectors, textures, matfx;
    uint32_t truncated;                      /* SHREC_TRUNC_* */
    uint32_t engine_camera, engine_world;    /* engine +0 / +4 at the frame's end */
    uint32_t torch_on, player_valid;
    float player[5];
    uint32_t reserved[3];
} shrec_frame;

enum { SHREC_EV_CAMERA = 0, SHREC_EV_SCENE = 1, SHREC_EV_GROUPS = 2, SHREC_EV_PLAIN = 3 };
#define SHREC_CAMERA_RAW 0x124u
typedef struct {
    uint32_t index, event;                   /* SHREC_EV_*: 0 = an atomic under a camera no scene event named */
    uint32_t a, b, c, ra;                    /* event arguments (see the format doc), caller's return address */
    uint32_t camera, driver_camera;          /* engine +0, 08D8D480 */
    uint32_t fb_raster, z_raster;            /* camera +0x60, +0x64 */
    uint32_t fb_w, fb_h, fb_offset;          /* raster +12, +16, int16 +28 | int16 +30 << 16 */
    uint32_t fb_tbp, fb_format;              /* raster plugin level 0 address, raster byte +35 */
    uint32_t sector_first, sector_count;     /* shrec_sector rows of this pass (the camera's sector array) */
    uint32_t atomic_first, atomic_count;     /* shrec_atomic rows drawn under this event */
    uint32_t fog_on, fog_colour;             /* 08D8B430, 08D8B434 */
    float fog_plane, far_plane;              /* camera +0x88, +0x84 */
    float camera_ltm[16];                    /* camera frame +0x50 */
    uint8_t camera_raw[SHREC_CAMERA_RAW];    /* RwCamera bytes */
} shrec_pass;

enum { SHREC_PIPE_OTHER = 0, SHREC_PIPE_DEFAULT = 1, SHREC_PIPE_SKIN = 2, SHREC_PIPE_SKIN_MATFX = 3, SHREC_PIPE_ALLINONE = 4 };
enum { SHREC_A_PRELIT = 0x100u, SHREC_A_LIT = 0x200u, SHREC_A_MATFX = 0x400u, SHREC_A_UVANIM = 0x800u,
       SHREC_A_GAME_CALLBACK = 0x1000u, SHREC_A_FAILED = 0x2000u, SHREC_A_NO_ENTRY = 0x4000u };
#define SHREC_ATOMIC_RAW 112u
typedef struct {
    uint32_t index, pass;
    uint32_t object, geometry, frame, clump, pipeline, node_callback, t0, t8;
    uint32_t kind;                           /* SHREC_PIPE_* | SHREC_A_* */
    uint32_t render_callback, object_flags, groups, geometry_flags, matfx_on;
    uint32_t res_entry, header;
    uint32_t mesh_first, mesh_count, bone_first, bone_count, hierarchy_flags, skin_bones;
    float ltm[16];                           /* frame +0x50 */
    float sphere[4];                         /* atomic +0x2C (world bounding sphere) */
    uint8_t raw[SHREC_ATOMIC_RAW];           /* atomic bytes */
} shrec_atomic;

typedef struct {
    uint32_t atomic, index;                  /* atomic row, mesh in the resource entry */
    uint32_t material, prim, vtype, count, indices, vertices;   /* resource entry mesh (+4 +12 +16 +20 +24 +28) */
    uint32_t rgba;                           /* material +4 */
    float ambient, specular, diffuse;        /* material +12 +16 +20 */
    uint32_t texture, raster;                /* material +0, texture +0 */
    uint32_t matfx_data, matfx_effects;      /* material + *08CF7FF8, data +0x60; matfx row or ~0 */
    uint32_t matfx_row;
} shrec_mesh;

#define SHREC_LIGHT_RAW 64u
typedef struct {
    uint32_t address, source, sector, subtype, flags, frame;   /* source 1 world list, 2 sector list */
    float radius, colour[4], cone;
    float pos[3], at[3];                     /* light frame +0x80, +0x70 */
    float exponent, att[3];                  /* light + *08D856B0 */
    uint8_t raw[SHREC_LIGHT_RAW];
} shrec_light;

typedef struct { uint32_t pass, sector, geometry_drawn, lights; } shrec_sector;

typedef struct {
    uint32_t texture, raster, dictionary, filter_addressing;   /* texture +0 +4 +80 */
    char name[32], mask[32];                 /* texture +16, +48 */
    uint32_t width, height, depth, stride, type_bytes, palette;   /* raster +12 +16 +20 +24, bytes +32..+35, +8 */
    uint32_t levels, size[6], tbp[6], clut_addr, clut_blocks, format, swizzle;   /* n1_raster_fields */
    uint32_t first_tag;
} shrec_texture;

#define SHREC_MATFX_RAW 0x64u
typedef struct { uint32_t mesh, data; uint8_t raw[SHREC_MATFX_RAW]; } shrec_matfx;

typedef struct { uint32_t tag, ngx_frame, seq, n2_bytes, records, draws, overflow, blobs_new, blob_bytes, missed; } shrec_output;
typedef struct { uint32_t tag, reason; } shrec_missing;   /* reason 1 timeout */
typedef struct { uint32_t views, frames, outputs, missing, text_bytes; } shrec_end;

/* ---- version 2 (f1rec, 2026-11-12): the fields F1 E2..E5 missed. All new
 * chunks are additive; the version-1 rows above are unchanged. Guest proof of
 * every field is in bench/SHO_REC_FORMAT.md, section "Version 2". ---------- */
#define SHREC_VERSION2 2u
enum {
    SHREC_ATOMIC2 = 12,  /* shrec_atomic2[]: one per ATOMIC row, same order */
    SHREC_TIE = 13,      /* shrec_tie[]: atomic -> world sector ties (atomic +100) */
    SHREC_ALIGHT = 14,   /* shrec_alight[]: per atomic, the lights 0896E3E0 can pick from */
    SHREC_ANIM = 16,     /* shrec_anim[]: material/uv animation targets after 088DFA74 */
    SHREC_LIST = 17,     /* shrec_list[]: the transparent list at the entry of 088E1034 */
    SHREC_GLOBALS = 18,  /* shrec_globals[]: one per PASS row, same order */
    SHREC_SECTOR2 = 19,  /* shrec_sector2[]: one per SECTOR row, same order */
    SHREC_SMESH = 20,    /* shrec_smesh[]: the resource-entry meshes of a sector (sector +0x34) */
    SHREC_MATFX2 = 21,   /* shrec_matfx2[]: one per MATFX row: layer textures, uv matrices */
    SHREC_LAMP = 22,     /* shrec_lamp[]: the game's lamp objects (list 089EE8F4) */
    SHREC_TORCH = 23,    /* shrec_torch[]: torch section: sector draws of a lamp walk */
    SHREC_FRAME2 = 24,   /* shrec_frame2: row counts of the arrays above */
    SHREC_WLIST = 25,    /* shrec_wlist[]: the world's light list when a pass opens */
    SHREC_SPVS = 26      /* shrec_spvs[]: one per SECTOR row: 089621B8's result and the PVS state at its call (2026-11-12b) */
};
enum { SHREC_T2_TIE = 1, SHREC_T2_ALIGHT = 2, SHREC_T2_ANIM = 4, SHREC_T2_LIST = 8, SHREC_T2_SMESH = 16,
       SHREC_T2_TORCH = 32, SHREC_T2_WLIST = 64, SHREC_T2_LAMP = 128 };
typedef struct {
    uint32_t tag, atomics2, ties, alights, anims, lists, globals, sectors2, smeshes, matfx2, lamps, torch, wlist;
    uint32_t truncated2;                     /* SHREC_T2_* */
    uint32_t list_calls;                     /* 088E1034 calls in the frame */
    uint32_t spvs;                           /* SPVS rows (0 in files of the first f1rec build) */
    uint32_t reserved[2];
} shrec_frame2;
#define SHREC_LIST_BLOCK 0x30u               /* the game's atomic plugin 0xA06 (088E13A4: 0x30 bytes) */
#define SHREC_MORPH_MAX 16u
enum { SHREC_A2_TIES_CUT = 1, SHREC_A2_LIGHTS_CUT = 2, SHREC_A2_ANIMS_CUT = 4, SHREC_A2_MORPH_CUT = 8, SHREC_A2_LIT = 16 };
typedef struct {
    uint32_t atomic;                         /* ATOMIC row */
    uint32_t list_offset;                    /* *089F5440 */
    uint8_t list[SHREC_LIST_BLOCK];          /* atomic + *089F5440: +0 const alpha, +8 kind, +0xC cull, +0x10 mode, +0x14 anim block, +0x18 object, +0x1C drawn, +0x20 next */
    uint32_t geom_offset, geom_word;         /* *089F54A8, geometry + it (088E3C14: the transparency test runs when != 0) */
    uint32_t light_mask;                     /* atomic +0x62 low byte (0896E3E0, 08969EE8) */
    uint32_t tie_first, tie_count;           /* TIE rows */
    uint32_t alight_first, alight_count;     /* ALIGHT rows */
    uint32_t anim_block, anim_first, anim_count;   /* list +0x14 (088E03AC), ANIM rows */
    uint32_t morph_data, morph_targets;      /* geometry + *08CF7FD8, its +0 (089487AC) */
    uint32_t morph_weights, morph_callback;  /* atomic + *08CF7FE0: +0 weights *, +8 the next render callback */
    float morph[SHREC_MORPH_MAX];            /* *morph_weights[0..15] */
    uint32_t flags;                          /* SHREC_A2_* */
} shrec_atomic2;
typedef struct { uint32_t atomic, sector; } shrec_tie;
typedef struct { uint32_t atomic, light, source, sector; } shrec_alight;   /* source 1 world list, 2 tie of `sector` */
#define SHREC_ANIM_RAW 64u
typedef struct {
    uint32_t atomic, list, index;            /* list 0 material animations, 1 single first, 2 single second */
    uint32_t anim, apply, kind, target, reserved;   /* anim +0x3C apply(target, anim +0x4C), +0x2C kind */
    uint8_t target_raw[SHREC_ANIM_RAW];      /* the target's bytes after the animation ran */
} shrec_anim;
typedef struct {
    uint32_t call, order, pass, sort_arg, sort_on, atomic, callback, reserved;   /* call: 088E1034 call of the frame; order: list position at entry */
    uint8_t block[SHREC_LIST_BLOCK];         /* atomic + *089F5440 */
} shrec_list;
typedef struct {
    uint32_t pass;
    uint32_t b904;                           /* bytes 089EE904..907: +1 = 089EE905 (lamp program), +2 906, +3 907 (scissor) */
    int32_t lamp_size;                       /* 089EE908 (08846984: 0/64/128/192/256) */
    uint32_t b90c;                           /* bytes 089EE90C..90F (0887FC84) */
    uint32_t mirror;                         /* 089EE914 (08849058: != 0 -> stencil 0xF1) */
    uint32_t lamp_list;                      /* 089EE8F4 */
    uint32_t lamp_tex;                       /* 089EE900 */
    uint32_t torch_bright;                   /* 089EE8E8 byte */
    uint32_t scene_holder, holder_b21;       /* *089EF088, its +0x21 byte */
    uint32_t scene, scene_b0, scene_b4;      /* holder +0xC, scene +0xB0 (2: lamp passes), +0xB4 */
    uint32_t sort_on;                        /* 089F5420 byte */
    uint32_t list_offset, geom_offset;       /* *089F5440, *089F54A8 */
    float small_cull;                        /* 08CF8608 (08974364) */
    uint32_t light_slots, ws_flags;          /* 08D856B4, 08CF8298 */
    float origin[3];                         /* 08D8B580 (08846B74) */
    uint32_t camera_frame;
    float camera_modelling[16];              /* camera frame +0x10 (088E0F1C reads +0x30 = at) */
} shrec_globals;
typedef struct { uint32_t res_entry, mesh_first, mesh_count, num_vertices; } shrec_sector2;   /* sector +0x34, SMESH rows, u16 +0x84 */
typedef struct { uint32_t sector, index, material, prim, vtype, count, indices, vertices, texture, raster, rgba; } shrec_smesh;
/* SPVS (one per SECTOR row; world_scene_native.c reports the sector renderer's result): RpPVS
 * state when 089621B8 ran for this row (0894EAF0 -> 0894EF40; view sector from 0894EEC8) */
enum { SHREC_SPVS_NOT_CALLED = 0, SHREC_SPVS_DREW = 1, SHREC_SPVS_SKIPPED = 2 };
typedef struct {
    uint32_t result;                         /* SHREC_SPVS_*: 2 = 089621B8 returned 0 (PVS bit clear, or the pipeline refused) */
    uint32_t pvs_on;                         /* *(*08D8D400 + *08D8D404 + 0x14): 0894EAF0 tests the map */
    int32_t pvs_index;                       /* *(sector + *08D8D408): the sector's bit; -1 no PVS data */
    int32_t view_index;                      /* **08D8D430: the view sector's own index; -1 none */
    uint32_t seen;                           /* bit pvs_index of *(*08D8D430 + 0xC) (0894EF40) */
    float view_pos[3];                       /* 08D8D424..08D8D42C: the position 0894EEC8 got (camera frame +0x40) */
} shrec_spvs;
typedef struct {
    uint32_t type[2];                        /* effect slot +0x20 (0894C910) */
    uint32_t texture[2], raster[2];          /* env +4 (0894C678), dual +0 (0894C7EC) */
    uint32_t uv_base, uv_dual;               /* type 5 slot +0 / +4 (0894C8AC) */
    float base[16], dual[16];                /* those RwMatrix */
} shrec_matfx2;
#define SHREC_LAMP_RAW 0x1A0u
typedef struct {
    uint32_t address, index, active, m108, m10c;
    uint8_t raw[SHREC_LAMP_RAW];             /* lamp object: +0xE8 next, +0xEE active, +0xF4, +0xFC camera, +0x108/+0x10C matrices, +0x114 fov, +0x13C mask, +0x140, +0x158 texture, +0x184..+0x190 scissor */
    float matrix108[16], matrix10c[16];
} shrec_lamp;
typedef struct { uint32_t pass, entry, state, w1, word2, vtype, count, indices, vertices; } shrec_torch;   /* 08D7B110 entry (7 words), visible: word2 bit 30 clear */
typedef struct { uint32_t pass, light, subtype, flags; } shrec_wlist;

_Static_assert(sizeof(shrec_atomic2) % 4 == 0 && sizeof(shrec_globals) % 4 == 0 && sizeof(shrec_lamp) % 4 == 0 && sizeof(shrec_matfx2) % 4 == 0, "v2 rows");
_Static_assert(sizeof(shrec_spvs) == 32 && sizeof(shrec_frame2) == 72, "spvs");
_Static_assert(sizeof(shrec_header) == 64, "header");
_Static_assert(sizeof(shrec_pass) % 4 == 0 && sizeof(shrec_atomic) % 4 == 0 && sizeof(shrec_mesh) % 4 == 0, "rows");
_Static_assert(sizeof(shrec_light) % 4 == 0 && sizeof(shrec_texture) % 4 == 0 && sizeof(shrec_matfx) % 4 == 0, "rows");
#endif
