/* vrw105: our own models in place of the game's (the first: Travis from the PS2 version).
 * PS2 pack (2026-11-30): many models from one file, ps2pack.bin (builder/make_ps2_pack.py makes it from the player's PS2
 * image; the format: builder/ps2_pack/pack.py). The boundary reads the file's index once (vrw_own_pack_index) and a
 * model's bytes when the driver asks for it (vrw_own_next_load, vrw_own_model_load: on the game thread, one model a
 * frame at most). The older travis.bin (Travis only, version 4) still works (vrw_own_model).
 *
 * Which model: a PSP texture file's name names the models whose meshes use it (vrw_own_kind_of_name, at the texture's
 * load); a skinned mesh with such a texture is drawn as the model whose PSP skeleton has as many bones as the mesh's
 * palette (Travis 43, Travis with Alessa 62), chosen when the mesh is drawn (cam6; a texture's load chooses nothing):
 * a decisive name (no other PSP clump with that palette size draws it; the pack marks them) is its model's; a mesh
 * with a name several models share (a costume's Travis_Torch, nurse_08) follows the model drawn at its place (the same
 * instance this pass, else the nearest within OWN_NEAR the pass before), else stays the game's. A rigid mesh
 * (no bones: the AK47, the shotgun, the rifle) is drawn as a rigid model; a rigid PSP part of a skinned model (a
 * costume's torch) draws nothing while that model is ours. A model is loaded at its first such draw (the game's mesh
 * is drawn until it is ready, the next frame) and let go when the loaded ones take more than OWN_BUDGET and it was
 * not drawn for OWN_IDLE_FRAMES.
 *
 * Drawing (as vrw105-vrw109, per model): textures (paletted P8 / P4 now, kept as the PS2 has them), pieces of at most
 * 8 bones, skinned vertices, per PSP bone a correction from the PSP skeleton's bind pose to the model's. The first
 * mesh of a model's instance in a pass draws the whole model, moved by the mesh's whole bone palette (vrw_mesh.palette,
 * or the indexed skin's palette: the bosses' CPU skin, vrw32); the instance's other meshes in that pass draw nothing.
 * An instance: its bone 0's world (palette x world: the same for all its atomics, different for two nurses).
 * vrw106-108: the bones the PSP skeleton has not ("extra": Travis's fingers, Travis with Alessa's 2): their keys per
 * PSP animation (known by frames and duration: vrw_mesh.anim_*), else their rest pose; the upper body layer and
 * cross-fades as before. vrw109: the face's morph targets driven by the game's face weights (vrw_mesh.morph).
 * Diagnostic A/B (vrw_own_mode 2): in odd 300-frame phases the game's models (VRW OWN frame ms).
 * No game memory, no game code: plain values from the boundary. */
#include <string.h>
#include <stdio.h>
#include "vrw_internal.h"

#define OWN_TEX_BASE 0xF0E10000u      /* our textures' ids: + model x 0x40 + texture (no game raster is there) */
#define OWN_LEGACY_TEX 0xF0E00100u    /* travis.bin's (vrw105) */
#define OWN_MODELS 128u
#define OWN_NAMES 1024u
#define OWN_CLAIMS 4096u
#define OWN_NAME_BYTES 32u
#define OWN_SLOTS 12u                 /* models loaded at once */
#define OWN_TEXTURES 64u
#define OWN_PIECES 128u
#define OWN_BONES 64u
#define OWN_EXTRA 48u                 /* ps2igc: the cutscene characters (Lisa +25, Dahlia +22, Alessa +21); arms: + their arm overrides */
#define OWN_ANIMS 256u
#define OWN_AB_FRAMES 300u
#define OWN_MORPHS 16u
#define OWN_WEIGHTS 8u
#define OWN_RING 4u
#define OWN_INSTANCES 16u             /* instances of one model drawn in one pass */
#define OWN_BUDGET (8u << 20)         /* the loaded models' bytes before an unused one is let go (Travis ~1.5 MB, a nurse ~0.35) */
#define OWN_IDLE_FRAMES 600u
#define OWN_RETIRE 64u
#define OWN_RETIRE_FRAMES 8u          /* GPU memory freed this many shown frames after its last use */
#define OWN_REPLACED 128u
#define OWN_BLOOM_BITS 8192u
enum { MF_RIGID = 1u, MF_PLAYER = 2u };   /* model flags (pack.py): rigid; the player's (casts no flashlight shadow, vrw128) */

typedef struct { uint32_t tex, first_vertex, nverts, first_index, nidx, nb; uint16_t bone[8]; uint8_t ws; } own_piece;   /* vrw193: ws the weight slots its vertices use (1..8) */
typedef struct { uint32_t frames; float game_dur, dur; int32_t ps2; uint32_t layer; uint32_t nkeys[OWN_EXTRA]; const float *keys[OWN_EXTRA];
                 uint32_t nw, wn[OWN_MORPHS]; const float *wk[OWN_MORPHS]; } own_anim;   /* key: t, q w x y z, p x y z; layer 0 body, 1 upper body,
                 2 cutscene. ps2igc (version 7): nw face weight tracks, track k drives the model's morph target k; key: t, w */

/* the pack's index (the game thread writes it once, before any texture names it; read only after) */
static struct {
    int state;                            /* 0 none, 1 ready, -1 refused */
    uint32_t nmodels, nnames;
    char name[OWN_NAMES][OWN_NAME_BYTES];
    uint16_t ref_first[OWN_NAMES], ref_count[OWN_NAMES], ref[OWN_CLAIMS];
    uint8_t decisive[OWN_CLAIMS];         /* the name is this model's alone among the models of its palette size */
    uint8_t part[OWN_CLAIMS];             /* the name is on a rigid PSP part of this skinned model (a costume's torch) */
    struct { uint32_t flags, bones, off, bytes, gpu; } m[OWN_MODELS];
    int legacy;                           /* travis.bin: one model, its bytes given at once */
} IX;
/* per model: loads of its own textures (a serial), a draw asked for it, its slot */
static struct { uint8_t want[OWN_MODELS], refused[OWN_MODELS]; int8_t slot[OWN_MODELS]; } MS;   /* cam6: no load order: models are chosen when drawn */

typedef struct {
    int state;                            /* 0 free, 1 ready */
    uint32_t model, flags, part_root, version;
    uint32_t nbones, ntex, npieces, nverts, nidx, nextra, nanims;
    uint32_t nover; int cut;              /* arms (v8): the first nover extra entries pose main bones (the arms), applied while cut (a cutscene animation plays) */
    float corr[OWN_BONES][12], bind[OWN_BONES][12];
    uint32_t fslot[OWN_EXTRA], fparent[OWN_EXTRA]; float finv[OWN_EXTRA][12], fq[OWN_EXTRA][4], fp[OWN_EXTRA][3];   /* the extra bones' pose, kept */
    uint8_t cutout[OWN_TEXTURES];
    vrw_id tex_id[OWN_TEXTURES];
    own_piece piece[OWN_PIECES];
    own_anim *anim;                       /* in host_mem */
    vrwb_mem mem, host_mem, ring_mem, face_mem;
    const vrw_msvtx *v; const vrw_mvtx *rv; const uint16_t *idx;   /* cam5: a rigid model's vertices are the driver's rigid layout (vrw_mvtx) */
    /* vrw109: the face's morph targets; entry: u32 vertex, f32 dpos[3], dnormal[3] */
    uint32_t m0, mn, nmorph; int32_t mslot[OWN_MORPHS]; uint32_t mcount[OWN_MORPHS]; const uint8_t *ment[OWN_MORPHS];
    float weight[OWN_WEIGHTS]; uint32_t nweight;
    float aw[OWN_MORPHS]; uint32_t naw; uint64_t aw_frame;   /* ps2igc: this frame's face weights from the animation (own_frame() + 1; 0 none) */
    vrw_msvtx *ring[OWN_RING]; unsigned ring_cur; uint64_t ring_frame;
    vrw_msvtx *fbase, *fwork;             /* vrw216: the face's base and work copies in cached memory */
    uint64_t inst_frame; uint32_t inst_pass, ninst; float inst_key[OWN_INSTANCES][12];
    uint32_t nprev; float prev_key[OWN_INSTANCES][12];   /* cam6: the instances of the pass before (a shared name's mesh follows them) */
    uint64_t n_drawn, n_skipped, n_shared, n_material;  /* cam6 (diagnostic, VRW OWN SLOT) */
    uint64_t last_used;                   /* vrw_frames_shown() at its last draw */
    uint32_t bytes;                       /* what it holds (GPU and host) */
} own_slot;
static own_slot S[OWN_SLOTS];
static int own_lock;                      /* the slots' publication (game thread) against the draws (recorder / builder) */
static struct { vrwb_mem mem; uint64_t at; } RET[OWN_RETIRE]; static unsigned nret;
static struct { vrw_id key; uint64_t frame; } REP[OWN_REPLACED]; static unsigned rep_cur;   /* meshes drawn as ours: their later material passes draw nothing */
static uint8_t bloom[OWN_BLOOM_BITS / 8u];   /* rasters a model names (a rigid mesh's quick test, no lock) */
static int own_mode;   /* 0 our models, 1 the game's, 2 A/B */
static int own_other_mode;   /* cam11 (debug OTHER MODELS): 1 = the game's own model for every pack model but Travis and his weapons */
static struct { uint64_t index, loaded, refused, evicted, retired, meshes, drawn, skipped, game_phase, wrong_skeleton, pieces, piece_full, no_texture, shared_names,
                unknown_model, shared_hidden, shared_drawn, shared_unknown, waiting, no_slot, part_hidden, part_shown, rigid, rigid_mesh_matrix, material_pass, ambiguous,
                anim_known, anim_no_fingers, anim_unknown, anim_none, anim_cutscene, upper, blends, weights_in, morphed, face_moving, face_anim; uint32_t unk_frames; float unk_dur; } C;
static struct { uint64_t frame, t; unsigned phase; uint64_t frames[2], us[2]; } FT;

static uint32_t le32(const uint8_t *p){ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t le16(const uint8_t *p){ return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static float lef(const uint8_t *p){ const uint32_t u = le32(p); float f; memcpy(&f, &u, 4); return f; }

/* ---------------- the index ---------------- */
static void lower_name(char *low, const char *name, uint32_t n){
    uint32_t i = 0;
    for (; i < n && i < OWN_NAME_BYTES - 1u && name[i]; i++) { const char c = name[i]; low[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
    low[i] = 0;
}
static void index_refs(void){ for (uint32_t m = 0; m < IX.nmodels; m++) MS.slot[m] = -1; }
/* the pack's index (its first index_bytes bytes; the header says how many): 1 = taken */
int vrw_own_pack_index(const uint8_t *f, uint32_t bytes){ VQ_SYNC();
    if (IX.state) return IX.state > 0;
    IX.state = -1;
    if (!f || bytes < 48u || memcmp(f, "SHP1", 4) != 0 || le32(f + 4) != 1u) { fprintf(stderr, "VRW OWN pack: not a pack (version 1)\n"); return 0; }
    const uint32_t nm = le32(f + 8), nn = le32(f + 12), nc = le32(f + 16), dir = le32(f + 20), names = le32(f + 24), claims = le32(f + 28);
    const uint32_t ib = le32(f + 40), total = le32(f + 44);
    if (!nm || nm > OWN_MODELS || !nn || nn > OWN_NAMES || nc > OWN_CLAIMS || ib > bytes || dir + 32u * nm > ib || names + OWN_NAME_BYTES * nn > ib || claims + 2u * nc > ib) {
        fprintf(stderr, "VRW OWN pack: bad index (models %u names %u claims %u)\n", (unsigned)nm, (unsigned)nn, (unsigned)nc); return 0;
    }
    /* claims per model -> per name (counted first) */
    uint32_t cnt[OWN_NAMES]; memset(cnt, 0, sizeof cnt);
    for (uint32_t m = 0; m < nm; m++) {
        const uint8_t *d = f + dir + 32u * m;
        const uint32_t off = le32(d + 12), by = le32(d + 16), cf = le32(d + 24), cn = le32(d + 28);
        if (off < ib || off > total || by > total - off || cf + cn > nc) { fprintf(stderr, "VRW OWN pack: bad model %u\n", (unsigned)m); return 0; }
        IX.m[m].flags = le32(d + 4); IX.m[m].bones = le32(d + 8); IX.m[m].off = off; IX.m[m].bytes = by; IX.m[m].gpu = le32(d + 20);
        if (IX.m[m].bones > OWN_BONES) return 0;
        for (uint32_t c = 0; c < cn; c++) { const uint32_t n = le16(f + claims + 2u * (cf + c)) & 0x3FFFu; if (n >= nn) return 0; cnt[n]++; }
    }
    uint32_t at = 0;
    for (uint32_t n = 0; n < nn; n++) { IX.ref_first[n] = (uint16_t)at; IX.ref_count[n] = 0; at += cnt[n]; memcpy(IX.name[n], f + names + OWN_NAME_BYTES * n, OWN_NAME_BYTES); IX.name[n][OWN_NAME_BYTES - 1u] = 0; }
    for (uint32_t m = 0; m < nm; m++) {
        const uint8_t *d = f + dir + 32u * m;
        const uint32_t cf = le32(d + 24), cn = le32(d + 28);
        for (uint32_t c = 0; c < cn; c++) {
            const uint32_t v = le16(f + claims + 2u * (cf + c)), n = v & 0x3FFFu, at_ = IX.ref_first[n] + IX.ref_count[n];
            IX.part[at_] = (uint8_t)(v >> 15); IX.decisive[at_] = (uint8_t)(v >> 14 & 1u);   /* cam6: the pack says which names are decisive */
            IX.ref[at_] = (uint16_t)m; IX.ref_count[n]++;
        }
    }
    IX.nmodels = nm; IX.nnames = nn;
    index_refs();
    __atomic_store_n(&IX.state, 1, __ATOMIC_RELEASE); C.index++;
    fprintf(stderr, "VRW OWN pack: models=%u names=%u claims=%u\n", (unsigned)nm, (unsigned)nn, (unsigned)nc);
    return 1;
}

/* a texture file's name -> 1 + its name's number (0 = no model names it). cam6: a load chooses nothing (cam5: a
 * decisive name's load made its model "the latest"; Dr Grady's DrGrady_glasses put the Collector costume on Travis).
 * Called under the textures' lock (vrw_texture.c). */
unsigned vrw_own_kind_of_name(const char *name, uint32_t n){ VQ_SYNC();
    if (__atomic_load_n(&IX.state, __ATOMIC_ACQUIRE) != 1) return 0u;
    char low[OWN_NAME_BYTES]; lower_name(low, name, n);
    for (uint32_t k = 0; k < IX.nnames; k++) if (strcmp(low, IX.name[k]) == 0) {
        return k + 1u;
    }
    return 0u;
}
/* a raster with a model's name (vrw_texture.c, after the kind is known): remembered for the rigid meshes' quick test */
void vrw_own_note_raster(vrw_id r, unsigned kind){ VQ_SYNC();
    if (!kind) return;
    const uint32_t b = ((uint32_t)r >> 4 ^ (uint32_t)r >> 17) & (OWN_BLOOM_BITS - 1u);
    __atomic_or_fetch(&bloom[b >> 3], (uint8_t)(1u << (b & 7u)), __ATOMIC_RELAXED);
}
/* 1 = a raster may have a model's name (no lock; a false 1 costs one texture lookup) */
int vrw_own_rigid_maybe(vrw_id r){
    if (__atomic_load_n(&IX.state, __ATOMIC_ACQUIRE) != 1) return 0;
    const uint32_t b = ((uint32_t)r >> 4 ^ (uint32_t)r >> 17) & (OWN_BLOOM_BITS - 1u);
    return (__atomic_load_n(&bloom[b >> 3], __ATOMIC_RELAXED) >> (b & 7u)) & 1u;
}

void vrw_own_mode(int mode){ VQ_SYNC(); own_mode = mode; }
void vrw_own_other_mode(int mode){ VQ_SYNC(); own_other_mode = mode; }
/* cam11: a pack model that is not Travis's group: not the player's, not rigid, more than 9 bones (the weapons are rigid
 * or have 6-9 bones; monsters, bosses and cutscene characters 27 or more) */
static int own_is_other(int mi){ return mi >= 0 && !(IX.m[mi].flags & (MF_PLAYER | MF_RIGID)) && IX.m[mi].bones > 9u; }

/* ---------------- matrices ---------------- */
/* affine matrices as 4 rows of 3 (right, up, at, pos), row vectors: out = a x b */
static void mul43(float *o, const float *a, const float *b){
    float r[12];
    for (unsigned i = 0; i < 4u; i++) for (unsigned c = 0; c < 3u; c++)
        r[3u * i + c] = a[3u * i] * b[c] + a[3u * i + 1u] * b[3u + c] + a[3u * i + 2u] * b[6u + c] + (i == 3u ? b[9u + c] : 0.0f);
    memcpy(o, r, sizeof r);
}
static void m16_to_43(float *o, const float *m){ for (unsigned i = 0; i < 4u; i++) for (unsigned c = 0; c < 3u; c++) o[3u * i + c] = m[4u * i + c]; }
static void m43_to_16(float *o, const float *m){
    for (unsigned i = 0; i < 4u; i++) { for (unsigned c = 0; c < 3u; c++) o[4u * i + c] = m[3u * i + c]; o[4u * i + 3u] = i == 3u ? 1.0f : 0.0f; }
}
/* a key's local matrix: quaternion (w, x, y, z) and position, as RenderWare's row vectors */
static void key_local(float *o, const float *q, const float *p){
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    o[0] = 1 - 2 * (y * y + z * z); o[1] = 2 * (x * y + w * z);     o[2] = 2 * (x * z - w * y);
    o[3] = 2 * (x * y - w * z);     o[4] = 1 - 2 * (x * x + z * z); o[5] = 2 * (y * z + w * x);
    o[6] = 2 * (x * z + w * y);     o[7] = 2 * (y * z - w * x);     o[8] = 1 - 2 * (x * x + y * y);
    o[9] = p[0]; o[10] = p[1]; o[11] = p[2];
}
/* two poses blended (b's weight u): quaternions on the same side, made unit length */
static void qp_mix(float *q, float *p, const float *qa, const float *pa, const float *qb, const float *pb, float u){
    const float d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3], s = d < 0.0f ? -1.0f : 1.0f;
    float r[4], l = 0.0f;
    for (unsigned j = 0; j < 4u; j++) { r[j] = qa[j] * (1.0f - u) + s * qb[j] * u; l += r[j] * r[j]; }
    l = l > 0.0f ? 1.0f / __builtin_sqrtf(l) : 1.0f;
    for (unsigned j = 0; j < 4u; j++) q[j] = r[j] * l;
    for (unsigned j = 0; j < 3u; j++) p[j] = pa[j] * (1.0f - u) + pb[j] * u;
}
/* a track at time t: the two keys around it blended. ps2igc: the key found by halving (a cutscene track has up to
 * ~2900 keys; the linear walk was per bone per frame) */
static uint32_t key_before(const float *k, uint32_t stride, uint32_t n, float t){   /* the last i with i == 0 or k[i] < t */
    uint32_t lo = 0, hi = n;
    while (hi - lo > 1u) { const uint32_t mid = (lo + hi) / 2u; if (k[stride * mid] < t) lo = mid; else hi = mid; }
    return lo;
}
static void track_qp(float *q, float *p, const float *k, uint32_t n, float t){
    const float *a = k;
    if (!(n == 1u || t <= k[0])) {
        const uint32_t i = key_before(k, 8u, n, t);
        a = k + 8u * i;
        if (i + 1u < n) { const float *b = a + 8; qp_mix(q, p, a + 1, a + 5, b + 1, b + 5, b[0] > a[0] ? (t - a[0]) / (b[0] - a[0]) : 0.0f); return; }
    }
    memcpy(q, a + 1, 16u); memcpy(p, a + 5, 12u);
}
/* ps2igc: a face weight track at time t (keys t, w; linear, held at the ends) */
static float track_w(const float *k, uint32_t n, float t){
    if (n == 1u || t <= k[0]) return k[1];
    const uint32_t i = key_before(k, 2u, n, t);
    if (i + 1u >= n) return k[2u * i + 1u];
    const float *a = k + 2u * i, *b = a + 2;
    return b[0] > a[0] ? a[1] + (b[1] - a[1]) * ((t - a[0]) / (b[0] - a[0])) : a[1];
}

/* ---------------- loading, letting go ---------------- */
static void retire_mem(vrwb_mem *m){
    if (!m->base) return;
    if (nret < OWN_RETIRE) { RET[nret].mem = *m; RET[nret].at = vrw_frames_shown() + OWN_RETIRE_FRAMES; nret++; }
    else { fprintf(stderr, "VRW OWN retire list full: freed now\n"); vrwb_mem_free(m); }   /* not expected (64 blocks, 4 a model) */
    memset(m, 0, sizeof *m);
}
static void retire_sweep(void){
    const uint64_t now = vrw_frames_shown();
    for (unsigned i = 0; i < nret;) {
        if (RET[i].at <= now) { vrwb_mem_free(&RET[i].mem); RET[i] = RET[--nret]; C.retired++; } else i++;
    }
}
/* a slot's model let go: no draw picks it from now (under the lock), its textures and memory go after the frames that
 * may still use them (vrw_raster_destroy waits for the split's frames; the memory: OWN_RETIRE_FRAMES) */
static void slot_free(own_slot *s){
    const int tl_ = vrw_lock_take(&own_lock);
    if (s->state == 1 && s->model < OWN_MODELS) MS.slot[s->model] = -1;
    s->state = 0;
    vrw_lock_give(&own_lock, tl_);
    for (uint32_t t = 0; t < s->ntex; t++) if (s->tex_id[t]) vrw_raster_destroy(s->tex_id[t]);
    retire_mem(&s->mem); retire_mem(&s->host_mem); retire_mem(&s->ring_mem); retire_mem(&s->face_mem);
    memset(s, 0, sizeof *s);
}

/* a model file's bytes (version 6: the pack's; 5: the first pack's, no rigid model; 4: travis.bin) into slot s; 1 = ready.
 * cam5: a rigid model's vertices are vrw_mvtx (36 bytes): an unskinned draw reads that stride (vrw_gxm_render.c), the
 * 68-byte skinned layout drawn without bones was read as garbage (cam4: the AK47 / shotgun / rifle torn into long triangles) */
static int model_parse(own_slot *s, unsigned model, const uint8_t *f, uint32_t bytes){
    uint32_t nb, nt, np, nv, ni, nf, na, flags = 0, part = 12u, o, ver, nover = 0u;
    if (bytes >= 48u && memcmp(f, "SHM5", 4) == 0 && (le32(f + 4) == 5u || le32(f + 4) == 6u || le32(f + 4) == 7u || le32(f + 4) == 8u)) {   /* ps2igc: 7 = 6 + face weight tracks; arms: 8 = 7 + arm overrides */
        ver = le32(f + 4); nb = le32(f + 8); nt = le32(f + 12); np = le32(f + 16); nv = le32(f + 20); ni = le32(f + 24); nf = le32(f + 28); na = le32(f + 32);
        flags = le32(f + 36); part = le32(f + 40); o = 48u;
        if (ver >= 8u) nover = le32(f + 44);
    } else if (bytes >= 44u && memcmp(f, "SHT2", 4) == 0 && le32(f + 4) == 4u) {
        ver = 4u; nb = le32(f + 8); nt = le32(f + 12); np = le32(f + 16); nv = le32(f + 20); ni = le32(f + 24); nf = le32(f + 28); na = le32(f + 32); o = 44u;
    } else { fprintf(stderr, "VRW OWN model %u: not a model file (version 4, 5 or 6)\n", model); return 0; }
    if (ver == 5u && (flags & MF_RIGID)) { fprintf(stderr, "VRW OWN model %u: a version 5 rigid model (wrong vertex layout)\n", model); return 0; }
    if (nover > nf || nb + nf - nover > OWN_BONES || nf > OWN_EXTRA || !nt || nt > OWN_TEXTURES || !np || np > OWN_PIECES || !nv || nv > 262144u || !ni || ni > 524288u || na > OWN_ANIMS
        || ((flags & MF_RIGID) && (nb || nf || na)) || (!(flags & MF_RIGID) && !nb)) {
        fprintf(stderr, "VRW OWN model %u: bad counts\n", model); return 0;
    }
    const uint32_t xb = ver >= 5u ? 84u : 56u;   /* an extra bone: slot, parent, inverse bind (+ rest q, p) */
    if (o + nb * 96u + nf * xb > bytes) return 0;
    memcpy(s->corr, f + o, nb * 48u); o += nb * 48u;
    memcpy(s->bind, f + o, nb * 48u); o += nb * 48u;
    for (uint32_t k = 0; k < nf; k++, o += xb) {
        s->fslot[k] = le32(f + o); s->fparent[k] = le32(f + o + 4); memcpy(s->finv[k], f + o + 8, 48u);
        if (k < nover ? s->fslot[k] >= nb : s->fslot[k] != nb + k - nover) return 0;   /* arms: overrides (main bones) first, then the extra bones in order */
        if (s->fparent[k] >= s->fslot[k] && k >= nover) return 0;   /* a parent before its child */
        if (k < nover && s->fparent[k] >= nb) return 0;
        if (ver >= 5u) { memcpy(s->fq[k], f + o + 56, 16u); memcpy(s->fp[k], f + o + 72, 12u); }
        else { s->fq[k][0] = 1.0f; s->fq[k][1] = s->fq[k][2] = s->fq[k][3] = 0.0f; s->fp[k][0] = s->fp[k][1] = s->fp[k][2] = 0.0f; }
    }
    s->ntex = nt;
    for (uint32_t t = 0; t < nt; t++) {
        const vrw_id id = (vrw_id)(IX.legacy ? OWN_LEGACY_TEX + t : OWN_TEX_BASE + 0x40u * model + t);
        int ok;
        if (ver == 4u) {
            if (o + 12u > bytes) return 0;
            const uint32_t w = le32(f + o), h = le32(f + o + 4), fl = le32(f + o + 8); o += 12u;
            if (!w || !h || w > 512u || h > 512u || o + w * h * 4u > bytes) return 0;
            ok = vrw_texture_own(id, w, h, f + o); s->cutout[t] = (uint8_t)(fl & 1u); o += w * h * 4u;
        } else {
            if (o + 8u > bytes) return 0;
            const uint32_t w = le16(f + o), h = le16(f + o + 2), dep = f[o + 4], fl = f[o + 5]; o += 8u;
            const uint32_t pal = dep == 4u ? 64u : dep == 8u ? 1024u : 0u, tb = dep == 4u ? (w + 1u) / 2u * h : dep == 8u ? w * h : w * h * 4u;
            if (!w || !h || w > 1024u || h > 1024u || (dep != 4u && dep != 8u && dep != 32u) || o + pal + tb > bytes) return 0;
            ok = dep == 32u ? vrw_texture_own(id, w, h, f + o) : vrw_texture_own_pal(id, w, h, dep, f + o, f + o + pal);
            s->cutout[t] = (uint8_t)(fl & 1u); o += pal + tb; o = (o + 3u) & ~3u;
        }
        if (!ok) { fprintf(stderr, "VRW OWN model %u: texture %u refused\n", model, (unsigned)t); return 0; }
        s->tex_id[t] = id;
    }
    if (o + np * 40u > bytes) return 0;
    for (uint32_t p = 0; p < np; p++, o += 40u) {
        own_piece *q = &s->piece[p];
        q->tex = le32(f + o); q->first_vertex = le32(f + o + 4); q->nverts = le32(f + o + 8); q->first_index = le32(f + o + 12); q->nidx = le32(f + o + 16); q->nb = le32(f + o + 20);
        for (unsigned k = 0; k < 8u; k++) q->bone[k] = (uint16_t)le16(f + o + 24 + 2 * k);
        if (q->tex >= nt || q->nb > 8u || q->first_vertex > nv || q->nverts > nv - q->first_vertex || q->nverts > 65536u || q->first_index > ni || q->nidx > ni - q->first_index || q->nidx % 3u) return 0;
        for (unsigned k = 0; k < q->nb; k++) if (q->bone[k] >= nb + nf) return 0;
    }
    const uint32_t vb = nv * (uint32_t)((flags & MF_RIGID) ? sizeof(vrw_mvtx) : sizeof(vrw_msvtx)), ib = ni * 2u;
    if (o + vb + ib > bytes) return 0;
    const uint32_t vo = o; o += vb + ib; o = (o + 3u) & ~3u;
    if (o > bytes) return 0;
    const uint32_t ao = o, ab = bytes - ao;   /* the animations and morphs: kept with the model */
    for (uint32_t p = 0; p < np; p++) {   /* every index inside its piece */
        const own_piece *q = &s->piece[p];
        for (uint32_t i = 0; i < q->nidx; i++) if (le16(f + vo + vb + 2u * (q->first_index + i)) >= q->nverts) return 0;
    }
    if (!vrwb_mem_alloc(&s->mem, "vrw_own", vb + ib, VRWB_MEM_GPU_READ) || !s->mem.base) { fprintf(stderr, "VRW OWN model %u: no memory\n", model); return 0; }
    memcpy(s->mem.base, f + vo, vb); memcpy(s->mem.base + vb, f + vo + vb, ib);
    const uint32_t hb = ab + na * (uint32_t)sizeof(own_anim) + 16u;
    if (!vrwb_mem_alloc(&s->host_mem, "vrw_own_host", hb, VRWB_MEM_GPU_RW) || !s->host_mem.base) { fprintf(stderr, "VRW OWN model %u: no memory for the animations\n", model); return 0; }   /* vrw216 */
    uint8_t *am = s->host_mem.base;
    memcpy(am, f + ao, ab);
    s->anim = (own_anim *)(void *)(am + ((ab + 7u) & ~7u));
    s->v = (const vrw_msvtx *)(const void *)s->mem.base; s->rv = (const vrw_mvtx *)(const void *)s->mem.base; s->idx = (const uint16_t *)(const void *)(s->mem.base + vb);
    for (uint32_t p = 0; p < np && !(flags & MF_RIGID); p++) {   /* vrw193: the weight slots each piece's indexed vertices use (the face's morphs keep the weights) */
        own_piece *q = &s->piece[p]; unsigned ws = 1;
        for (uint32_t i = 0; i < q->nidx && ws < 8u; i++) {
            const uint32_t v = q->first_vertex + s->idx[q->first_index + i];
            for (unsigned j = ws; j < 8u; j++) if (!(s->v[v].w[j] == 0.0f)) ws = j + 1u;
        }
        q->ws = (uint8_t)ws;
    }
    uint32_t q = 0; int first = -1;
    for (uint32_t a = 0; a < na; a++) {
        own_anim *A = &s->anim[a];
        if (q + 20u + 4u * nf > ab) return 0;
        A->frames = le32(am + q); A->game_dur = lef(am + q + 4); A->dur = lef(am + q + 8); A->ps2 = (int32_t)le32(am + q + 12) - 1; A->layer = le32(am + q + 16); q += 20u;
        if (A->layer > 2u) return 0;
        for (uint32_t k = 0; k < nf; k++) A->nkeys[k] = le32(am + q + 4u * k);
        q += 4u * nf;
        for (uint32_t k = 0; k < nf; k++) {
            if (A->nkeys[k] > (ab - q) / 32u) return 0;
            A->keys[k] = (const float *)(const void *)(am + q); q += A->nkeys[k] * 32u;
        }
        A->nw = 0u;
        if (ver >= 7u) {   /* ps2igc: u32 tracks, their key counts, keys (t, w) */
            if (q + 4u > ab) return 0;
            A->nw = le32(am + q); q += 4u;
            if (A->nw > OWN_MORPHS || q + 4u * A->nw > ab) return 0;
            for (uint32_t k = 0; k < A->nw; k++) A->wn[k] = le32(am + q + 4u * k);
            q += 4u * A->nw;
            for (uint32_t k = 0; k < A->nw; k++) {
                if (!A->wn[k] || A->wn[k] > (ab - q) / 8u) return 0;
                A->wk[k] = (const float *)(const void *)(am + q); q += A->wn[k] * 8u;
            }
        }
        if (first < 0 && A->ps2 >= 0) first = (int)a;
    }
    /* vrw109: the face's morph targets */
    if (q + 12u > ab) return 0;
    const uint32_t m0 = le32(am + q), mn = le32(am + q + 4), nm = le32(am + q + 8); q += 12u;
    if (nm > OWN_MORPHS || (nm && (!mn || m0 > nv || mn > nv - m0 || (flags & MF_RIGID)))) return 0;
    for (uint32_t a = 0; a < na; a++) if (s->anim[a].nw > nm) return 0;   /* ps2igc: a weight track per target at most */
    for (uint32_t t = 0; t < nm; t++) {
        if (q + 8u > ab) return 0;
        s->mslot[t] = (int32_t)le32(am + q); s->mcount[t] = le32(am + q + 4); q += 8u;
        if (s->mslot[t] >= (int32_t)OWN_WEIGHTS || s->mcount[t] > (ab - q) / 28u) return 0;
        s->ment[t] = am + q;
        for (uint32_t e = 0; e < s->mcount[t]; e++) { const uint32_t v = le32(am + q + 28u * e); if (v < m0 || v >= m0 + mn) return 0; }
        q += s->mcount[t] * 28u;
    }
    uint32_t held = vb + ib + hb;
    if (nm) {
        const uint32_t one = mn * (uint32_t)sizeof(vrw_msvtx);
        if (!vrwb_mem_alloc(&s->ring_mem, "vrw_own_face", one * OWN_RING, VRWB_MEM_GPU_READ) || !s->ring_mem.base) { fprintf(stderr, "VRW OWN model %u: no memory for the face\n", model); return 0; }
        for (unsigned r = 0; r < OWN_RING; r++) s->ring[r] = (vrw_msvtx *)(void *)(s->ring_mem.base + one * r);
        if (!vrwb_mem_alloc(&s->face_mem, "vrw_own_face_host", one * 2u, VRWB_MEM_GPU_RW) || !s->face_mem.base) { fprintf(stderr, "VRW OWN model %u: no memory for the face\n", model); return 0; }   /* vrw216 */
        s->fbase = (vrw_msvtx *)(void *)s->face_mem.base; s->fwork = (vrw_msvtx *)(void *)(s->face_mem.base + one);
        memcpy(s->fbase, f + vo + m0 * (uint32_t)sizeof(vrw_msvtx), one);   /* the file's copy, not the GPU one */
        held += one * (OWN_RING + 2u);
    }
    s->m0 = m0; s->mn = mn; s->nmorph = nm;
    /* the extra bones' pose before any animation is known: the first known animation's start, else the rest pose */
    for (uint32_t k = 0; k < nf; k++)
        if (first >= 0 && s->anim[first].nkeys[k]) track_qp(s->fq[k], s->fp[k], s->anim[first].keys[k], s->anim[first].nkeys[k], 0.0f);
    s->model = model; s->flags = flags; s->part_root = part; s->version = ver;
    s->nbones = nb; s->npieces = np; s->nverts = nv; s->nidx = ni; s->nextra = nf; s->nanims = na; s->bytes = held; s->nover = nover; s->cut = 0;
    s->last_used = vrw_frames_shown();
    fprintf(stderr, "VRW OWN model %u: bones=%u extra=%u textures=%u pieces=%u verts=%u indices=%u anims=%u morphs=%u bytes=%u\n", model, (unsigned)nb, (unsigned)nf,
            (unsigned)nt, (unsigned)np, (unsigned)nv, (unsigned)ni, (unsigned)na, (unsigned)nm, (unsigned)held);
    return 1;
}

static uint32_t loaded_bytes(void){ uint32_t b = 0; for (unsigned i = 0; i < OWN_SLOTS; i++) if (S[i].state == 1) b += S[i].bytes; return b; }
/* a free slot, letting go of the least recently drawn model not drawn for OWN_IDLE_FRAMES when none is free or the
 * budget is passed; NULL = none can go */
static own_slot *slot_get(uint32_t need){
    const uint64_t now = vrw_frames_shown();
    for (;;) {
        own_slot *fr = NULL;
        for (unsigned i = 0; i < OWN_SLOTS && !fr; i++) if (!S[i].state) fr = &S[i];
        if (fr && loaded_bytes() + need <= OWN_BUDGET) return fr;
        own_slot *old = NULL;
        for (unsigned i = 0; i < OWN_SLOTS; i++)
            if (S[i].state == 1 && S[i].last_used + OWN_IDLE_FRAMES <= now && (!old || S[i].last_used < old->last_used)) old = &S[i];
        if (!old) return fr;   /* over the budget but everything in use: a free slot still loads */
        fprintf(stderr, "VRW OWN let go of model %u (%u bytes, unused %llu frames)\n", (unsigned)old->model, (unsigned)old->bytes,
                (unsigned long long)(now - old->last_used));
        slot_free(old); C.evicted++;
    }
}

/* the boundary's turn (game thread, once a frame): the next model a draw asked for: its place in the pack file; -1 none.
 * Also lets go of old memory. */
int vrw_own_next_load(uint32_t *off, uint32_t *bytes){ VQ_SYNC();
    retire_sweep();
    if (__atomic_load_n(&IX.state, __ATOMIC_ACQUIRE) != 1 || IX.legacy) return -1;
    for (uint32_t m = 0; m < IX.nmodels; m++)
        if (__atomic_load_n(&MS.want[m], __ATOMIC_RELAXED) && MS.slot[m] < 0 && !MS.refused[m]) {
            if (!slot_get(IX.m[m].gpu)) { C.no_slot++; return -1; }   /* every slot in use: asked again next frame */
            *off = IX.m[m].off; *bytes = IX.m[m].bytes; return (int)m;
        }
    return -1;
}
/* model `model`'s bytes (NULL: could not be read: not asked again); 1 = ready */
int vrw_own_model_load(unsigned model, const uint8_t *f, uint32_t bytes){ VQ_SYNC();
    if (model >= IX.nmodels || MS.slot[model] >= 0) return 0;
    if (!f) { MS.want[model] = 0; MS.refused[model] = 1; C.refused++; fprintf(stderr, "VRW OWN model %u: not read\n", model); return 0; }
    own_slot *s = slot_get(IX.m[model].gpu);
    if (!s) { C.no_slot++; return 0; }   /* still wanted: tried again */
    MS.want[model] = 0;
    memset(s, 0, sizeof *s);
    if (!model_parse(s, model, f, bytes) || ((s->flags & MF_RIGID) != (IX.m[model].flags & MF_RIGID)) || (!(s->flags & MF_RIGID) && s->nbones != IX.m[model].bones)) {
        s->state = 1; s->model = OWN_MODELS; slot_free(s);   /* what it made goes */
        MS.refused[model] = 1; C.refused++; fprintf(stderr, "VRW OWN model %u refused\n", model); return 0;
    }
    const int tl_ = vrw_lock_take(&own_lock);
    s->state = 1; MS.slot[model] = (int8_t)(s - S);
    vrw_lock_give(&own_lock, tl_);
    C.loaded++;
    return 1;
}
/* vrw105: travis.bin (version 4, Travis only): one model named by the PSP Travis's textures; 1 = ready */
static const char *const legacy_names[] = { "travis_arm", "travis_eye_color", "travis_face", "travis_hat", "travis_legs", "travis_shoe",
                                            "travis_torch", "travis_torso_back", "travis_torso_front" };
int vrw_own_model(unsigned which, const uint8_t *f, uint32_t bytes){ VQ_SYNC();
    if (which != 0u || IX.state) return 0;
    IX.legacy = 1; IX.nmodels = 1; IX.m[0].flags = MF_PLAYER; IX.m[0].bones = 43u; IX.nnames = sizeof legacy_names / sizeof legacy_names[0];
    for (uint32_t n = 0; n < IX.nnames; n++) { strcpy(IX.name[n], legacy_names[n]); IX.ref_first[n] = (uint16_t)n; IX.ref_count[n] = 1; IX.ref[n] = 0; IX.decisive[n] = 1; }
    index_refs();
    own_slot *s = &S[0];
    if (!f || !model_parse(s, 0u, f, bytes) || s->nbones != 43u) { s->state = 1; s->model = OWN_MODELS; slot_free(s); IX.state = -1; C.refused++; return 0; }
    s->flags |= MF_PLAYER; s->state = 1; MS.slot[0] = 0;
    __atomic_store_n(&IX.state, 1, __ATOMIC_RELEASE); C.loaded++;
    return 1;
}

/* ---------------- drawing ---------------- */
static void frame_time(unsigned phase){
    const uint64_t f = vrw_frames_shown(), t = vrwb_time_us();
    if (f == FT.frame) return;
    if (FT.frame && f == FT.frame + 1u) { FT.frames[FT.phase]++; FT.us[FT.phase] += t - FT.t; }
    FT.frame = f; FT.t = t; FT.phase = phase;
}

/* one animation's extra-bone pose into q, p (left as they are when the model does not know it): 1 = known */
static int anim_pose(const own_slot *s, float (*q)[4], float (*p)[3], const vrw_anim_at *r, unsigned layer){
    if (!r->frames) { C.anim_none++; return 0; }
    const own_anim *A = NULL;
    for (uint32_t k = 0; k < s->nanims && !A; k++) {
        const own_anim *B = &s->anim[k];
        const float d = B->game_dur - r->duration;
        if (B->frames == r->frames && d < 1e-3f && d > -1e-3f && (layer ? B->layer == 1u : B->layer != 1u)) A = B;
    }
    if (!A) { C.anim_unknown++; C.unk_frames = r->frames; C.unk_dur = r->duration; return 0; }
    if (A->ps2 < 0) { C.anim_no_fingers++; return 0; }
    C.anim_known++; if (A->layer == 2u) C.anim_cutscene++;
    const int known = A->layer == 2u ? 2 : 1;   /* arms: 2 = a cutscene animation */
    float t = A->game_dur > 0.0f ? r->time * (A->dur / A->game_dur) : r->time;   /* vrw107: the PS2 animation may be slower or faster */
    if (t < 0.0f) t = 0.0f;
    if (t > A->dur) t = A->dur;
    for (uint32_t k = 0; k < s->nextra; k++) if (A->nkeys[k]) track_qp(q[k], p[k], A->keys[k], A->nkeys[k], t);
    return known;
}
/* the extra bones' pose: the upper body's animation while it is on, else the whole body's; a cross-fade blends its
 * two animations (an unknown one: the pose kept) */
static void extra_pose(own_slot *s, const vrw_mesh *m){
    s->cut = 0;
    if (!s->nanims) return;
    const unsigned L = m->anim_upper ? 1u : 0u;
    if (L) C.upper++;
    const float u = m->anim_blend[L];
    if (u > 0.0f) {
        float qa[OWN_EXTRA][4], pa[OWN_EXTRA][3], qb[OWN_EXTRA][4], pb[OWN_EXTRA][3];
        memcpy(qa, s->fq, sizeof qa); memcpy(pa, s->fp, sizeof pa); memcpy(qb, s->fq, sizeof qb); memcpy(pb, s->fp, sizeof pb);
        const int ka = anim_pose(s, qa, pa, &m->anim[L][1], L), kb = anim_pose(s, qb, pb, &m->anim[L][2], L);
        if (!ka && !kb) return;
        C.blends++;
        s->cut = ka == 2 || kb == 2;
        const float w = u > 1.0f ? 1.0f : u;
        for (uint32_t k = 0; k < s->nextra; k++) qp_mix(s->fq[k], s->fp[k], qa[k], pa[k], qb[k], pb[k], w);
        return;
    }
    s->cut = anim_pose(s, s->fq, s->fp, &m->anim[L][0], L) == 2;
}
static uint64_t own_frame(void);
/* ps2igc: the face's weights from the playing whole-body animation when it has weight tracks (a cutscene's PS2 face
 * animation, on the body's time line): every PS2 target moves, not only the ones the PSP face has */
static void face_anim(own_slot *s, const vrw_mesh *m){
    const vrw_anim_at *r = &m->anim[0][0];
    if (!r->frames || !s->nmorph) return;
    for (uint32_t k = 0; k < s->nanims; k++) {
        const own_anim *A = &s->anim[k];
        const float d = A->game_dur - r->duration;
        if (!A->nw || A->frames != r->frames || d >= 1e-3f || d <= -1e-3f || A->layer == 1u) continue;
        float t = A->game_dur > 0.0f ? r->time * (A->dur / A->game_dur) : r->time;
        if (t < 0.0f) t = 0.0f;
        if (t > A->dur) t = A->dur;
        for (uint32_t j = 0; j < A->nw; j++) s->aw[j] = track_w(A->wk[j], A->wn[j], t);
        s->naw = A->nw; s->aw_frame = own_frame() + 1u; C.face_anim++;
        return;
    }
}

/* vrw188i: the frame this draw is recorded into (the game thread's serial of the driver's buffer set), not the frame
 * shown: with the core split the builder (CPU1) records frame N+1 before N is shown */
static uint64_t own_frame(void){
    unsigned k; uint32_t seq;
    return vrw_draw_split_where(&k, &seq) ? (uint64_t)seq : (uint64_t)vrw_draw_split_rec_seq();
}
/* vrw109: this frame's face: the base vertices plus each target's deltas x its weight, into the next ring copy */
static const vrw_msvtx *face_vertices(own_slot *s){
    if (!s->nmorph) return NULL;
    const uint64_t f = own_frame();
    if (s->ring_frame == f + 1u) return s->ring[s->ring_cur];
    s->ring_frame = f + 1u; s->ring_cur = (s->ring_cur + 1u) % OWN_RING;
    vrw_msvtx *v = s->fwork;   /* vrw216: made in cached memory, then one write into the ring */
    memcpy(v, s->fbase, s->mn * sizeof *v);
    int moving = 0;
    const int own_w = s->aw_frame == f + 1u;   /* ps2igc: the animation's weights this frame */
    for (uint32_t t = 0; t < s->nmorph; t++) {
        const int32_t sl = s->mslot[t];
        const float w = own_w ? (t < s->naw ? s->aw[t] : 0.0f) : sl >= 0 && (uint32_t)sl < s->nweight ? s->weight[sl] : 0.0f;
        if (w == 0.0f) continue;
        moving = 1;
        for (uint32_t e = 0; e < s->mcount[t]; e++) {
            const uint8_t *p = s->ment[t] + 28u * e;
            vrw_msvtx *x = &v[le32(p) - s->m0];
            x->x += w * lef(p + 4); x->y += w * lef(p + 8); x->z += w * lef(p + 12);
            x->n[0] += w * lef(p + 16); x->n[1] += w * lef(p + 20); x->n[2] += w * lef(p + 24);
        }
    }
    C.morphed++; if (moving) C.face_moving++;
    memcpy(s->ring[s->ring_cur], v, s->mn * sizeof *v);
    return s->ring[s->ring_cur];
}

/* cam6: which model a mesh with name n is, chosen only when it is drawn. A decisive name (no other PSP clump with the
 * palette's size draws it: make_ps2_pack.decisive_names) -> its model (a skinned mesh: by the palette's size; a rigid
 * mesh: a rigid model). A name only shared ones have (a costume's Travis_Torch, nurse_08) -> -2: the mesh follows the
 * model drawn at its place (shared_draw). None: -1; a rigid mesh with a skinned model's rigid-part name: *part = 1. */
static int pick(uint32_t n, int rigid_mesh, uint32_t pal_n, int *part){
    int dec = -1, shared = 0, parts = 0;
    *part = 0;
    for (uint32_t j = 0; j < IX.ref_count[n]; j++) {
        const uint32_t m = IX.ref[IX.ref_first[n] + j];
        const int rigid = (IX.m[m].flags & MF_RIGID) != 0;
        if (!rigid && IX.part[IX.ref_first[n] + j]) parts++;
        if (rigid_mesh ? !rigid : (rigid || IX.m[m].bones != pal_n)) continue;
        if (IX.decisive[IX.ref_first[n] + j]) { if (dec < 0) dec = (int)m; }
        else shared++;
    }
    if (dec >= 0) return dec;
    if (shared) { C.shared_names++; return -2; }
    if (rigid_mesh && parts) *part = 1;
    return -1;
}
/* a mesh drawn as ours this frame (its later material passes, vrw_own_replaced) */
static void replaced_note(vrw_id key, uint64_t f){ REP[rep_cur].key = key; REP[rep_cur].frame = f + 1u; rep_cur = (rep_cur + 1u) % OWN_REPLACED; }
int vrw_own_replaced(vrw_id key){ VQ_SYNC();
    if (!key || __atomic_load_n(&IX.state, __ATOMIC_ACQUIRE) != 1) return 0;
    const uint64_t f = own_frame() + 1u;
    const int tl_ = vrw_lock_take(&own_lock);
    int r = 0;
    for (unsigned i = 0; i < OWN_REPLACED && !r; i++) r = REP[i].key == key && REP[i].frame == f;
    vrw_lock_give(&own_lock, tl_);
    if (r) C.material_pass++;
    return r;
}
static int same_key(const float *a, const float *b){
    for (unsigned i = 0; i < 12u; i++) { const float d = a[i] - b[i]; if (d > 1e-3f || d < -1e-3f) return 0; }
    return 1;
}
#define OWN_NEAR 0.5f   /* cam6: a shared name's mesh follows a model drawn within this distance (its bone 0) the pass before */
static float key_dist2(const float *a, const float *b){ const float x = a[9] - b[9], y = a[10] - b[10], z = a[11] - b[11]; return x * x + y * y + z * z; }
/* the instance of a mesh: its bone 0's world (palette x world, the same for all the atomics of one character), a
 * rigid one's world */
static void inst_key_of(float *key, const float *world, const float *pal_in, int rigid){
    static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    float w43[12]; m16_to_43(w43, world ? world : id);
    if (rigid) memcpy(key, w43, sizeof w43);
    else { float p0[12]; m16_to_43(p0, pal_in); mul43(key, p0, w43); }
}

static int own_draw(own_slot *s, const vrw_mesh *m, const float *world, const float *pal_in, uint32_t pal_n, int rigid);
/* cam6: a mesh whose name only shared models have (n): nothing when one of them already drew this instance in this
 * pass; else the one drawn nearest to it the pass before (within OWN_NEAR) draws now; none: the game's mesh (-1).
 * Under own_lock. */
static int shared_draw(uint32_t n, const vrw_mesh *m, const float *world, const float *pal, uint32_t pal_n, int rigid_mesh){
    float key[12]; inst_key_of(key, world, pal, rigid_mesh);
    uint32_t np = 0; (void)vrw_draw_passes(&np);
    const uint64_t f = own_frame();
    own_slot *best = NULL; float bd = OWN_NEAR * OWN_NEAR;
    for (uint32_t j = 0; j < IX.ref_count[n]; j++) {
        const uint32_t mm = IX.ref[IX.ref_first[n] + j];
        const int rigid = (IX.m[mm].flags & MF_RIGID) != 0;
        if (rigid_mesh ? !rigid : (rigid || IX.m[mm].bones != pal_n)) continue;
        const int si = MS.slot[mm];
        if (si < 0 || S[si].state != 1) continue;
        own_slot *s = &S[si];
        const int now = s->inst_frame == f && s->inst_pass == np;
        for (uint32_t i = 0; i < s->ninst; i++) {
            if (now && same_key(key, s->inst_key[i])) { C.shared_hidden++; s->n_shared++; replaced_note(m->key, f); return 1; }
            const float d = key_dist2(key, s->inst_key[i]); if (d < bd) { bd = d; best = s; }
        }
        for (uint32_t i = 0; i < s->nprev; i++) { const float d = key_dist2(key, s->prev_key[i]); if (d < bd) { bd = d; best = s; } }
    }
    if (!best) { C.shared_unknown++; return -1; }
    C.shared_drawn++; best->n_shared++;
    return own_draw(best, m, world, pal, pal_n, rigid_mesh);
}
int vrw_own_mesh(const vrw_mesh *m, const float *world, unsigned kind){ VQ_SYNC();
    if (__atomic_load_n(&IX.state, __ATOMIC_ACQUIRE) != 1 || !kind || kind > IX.nnames) return -1;
    C.meshes++;
    const float *pal = m->palette; uint32_t pal_n = m->palette_n;
    if (!pal && m->skin && m->skin->palette) { pal = m->skin->palette; pal_n = m->skin->palette_n; }   /* the indexed skin (vrw32) */
    const int rigid_mesh = !m->nbones && !m->skin;
    if (!rigid_mesh && !pal) return -1;
    int part = 0;
    const int mi = pick(kind - 1u, rigid_mesh, rigid_mesh ? 0u : pal_n, &part);
    if (mi == -1 && !part) { C.unknown_model++; return -1; }
    unsigned phase = own_mode == 1 ? 1u : own_mode == 2 ? (unsigned)(vrw_frames_shown() / OWN_AB_FRAMES & 1u) : 0u;
    if (!phase && own_other_mode && own_is_other(mi)) phase = 1u;   /* cam11: OTHER MODELS: PSP */
    frame_time(phase);
    if (phase) { C.game_phase++; return -1; }
    const int tl_ = vrw_lock_take(&own_lock);
    int r = -1;
    if (part) {   /* a skinned model's rigid part: nothing while a model with that name was drawn as ours (this frame or the last) */
        const uint64_t now = vrw_frames_shown();
        for (uint32_t j = 0; j < IX.ref_count[kind - 1u] && r < 0; j++) {
            if (!IX.part[IX.ref_first[kind - 1u] + j]) continue;
            const int si = MS.slot[IX.ref[IX.ref_first[kind - 1u] + j]];
            if (si >= 0 && S[si].state == 1 && !(S[si].flags & MF_RIGID) && S[si].last_used + 2u >= now) r = 1;
        }
        if (r > 0) C.part_hidden++; else C.part_shown++;
    } else if (mi == -2) r = shared_draw(kind - 1u, m, world, pal, pal_n, rigid_mesh);
    else {
        const int si = MS.slot[mi];
        if (si < 0 || S[si].state != 1) {
            if (!MS.refused[mi]) { __atomic_store_n(&MS.want[mi], 1, __ATOMIC_RELAXED); C.waiting++; }
        } else r = own_draw(&S[si], m, world, pal, pal_n, rigid_mesh);
    }
    vrw_lock_give(&own_lock, tl_);
    return r;
}

static int own_draw(own_slot *s, const vrw_mesh *m, const float *world, const float *pal_in, uint32_t pal_n, int rigid){
    if (m->morph && m->morph_n && m->morph_n <= OWN_WEIGHTS) {   /* vrw109: the game's face weights (the face's own mesh) */
        memcpy(s->weight, m->morph, m->morph_n * sizeof *s->weight); s->nweight = m->morph_n; C.weights_in++;
    }
    if (!rigid && pal_n != s->nbones) { C.wrong_skeleton++; return -1; }
    static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    const float *w = world ? world : id;
    float key[12]; inst_key_of(key, world, pal_in, rigid);   /* the instance: its bone 0's world */
    uint32_t np = 0; (void)vrw_draw_passes(&np);
    const uint64_t f = own_frame();
    if (f != s->inst_frame || np != s->inst_pass) {   /* cam6: the pass before kept (shared_draw) */
        if (s->ninst) { memcpy(s->prev_key, s->inst_key, s->ninst * sizeof s->inst_key[0]); s->nprev = s->ninst; }
        s->inst_frame = f; s->inst_pass = np; s->ninst = 0;
    }
    for (uint32_t i = 0; i < s->ninst; i++) if (same_key(key, s->inst_key[i])) { C.skipped++; s->n_skipped++; replaced_note(m->key, f); return 1; }   /* drawn in this pass */
    if (s->ninst < OWN_INSTANCES) memcpy(s->inst_key[s->ninst++], key, sizeof key);
    const float *vp = vrw_view_projection();
    if (!vp) return 0;
    s->last_used = vrw_frames_shown();
    replaced_note(m->key, f);
    if (rigid && m->mesh_matrix) C.rigid_mesh_matrix++;   /* GUESS: our vertices are in the frame's space; the PSP mesh's matrix is not applied (counted) */
    /* the bones: correction x the game's palette; the extra bones: local x the parent's world, x the inverse bind */
    static float pal[OWN_BONES][16];
    const float *bones[8];
    if (!rigid) {
        float wf[OWN_BONES][12];
        for (uint32_t b = 0; b < s->nbones; b++) {
            float p43[12], d43[12];
            m16_to_43(p43, pal_in + 16u * b);
            mul43(d43, s->corr[b], p43); m43_to_16(pal[b], d43);
            if (s->nextra) mul43(wf[b], s->bind[b], p43);   /* the bone's world: bind x palette */
        }
        extra_pose(s, m);
        face_anim(s, m);   /* ps2igc: before face_vertices below */
        for (uint32_t k = 0; k < s->nextra; k++) {
            if (k < s->nover && !s->cut) continue;   /* arms: outside a cutscene the game's palette */
            const uint32_t sl = s->fslot[k];
            float d43[12], l43[12];
            key_local(l43, s->fq[k], s->fp[k]);
            mul43(wf[sl], l43, wf[s->fparent[k]]);
            mul43(d43, s->finv[k], wf[sl]); m43_to_16(pal[sl], d43);
        }
    } else C.rigid++;
    float mvp[16];
    for (unsigned r = 0; r < 4u; r++) for (unsigned c = 0; c < 4u; c++)
        mvp[4u * r + c] = w[4u * r] * vp[c] + w[4u * r + 1u] * vp[4u + c] + w[4u * r + 2u] * vp[8u + c] + (r == 3u ? 1.0f : 0.0f) * vp[12u + c];
    const int lighted = m->lit && vrw_lights_for(m->light_owner);
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const uint8_t *colour = lighted && !m->modulate ? white : m->colour;
    const vrw_draw_lit lit = { w, m->ka, m->kd, 0.0f, (uint8_t)(lighted != 0), m->receiver, NULL, 0u, NULL, 0u };
    uint32_t old[2]; static const uint32_t st[2] = { 29u, 30u };   /* ALPHATESTFUNCTION, ALPHATESTFUNCTIONREF */
    for (unsigned k = 0; k < 2u; k++) if (!vrw_state_get(st[k], &old[k])) old[k] = 0u;
    const vrw_msvtx *face = face_vertices(s);
    const uint32_t from = vrw_draw_ncmds();
    for (uint32_t p = 0; p < s->npieces; p++) {
        const own_piece *q = &s->piece[p];
        const void *vs = rigid ? (const void *)(s->rv + q->first_vertex)
                       : face && q->first_vertex >= s->m0 && q->first_vertex + q->nverts <= s->m0 + s->mn ? (const void *)(face + (q->first_vertex - s->m0)) : (const void *)(s->v + q->first_vertex);
        for (unsigned k = 0; k < 8u; k++) bones[k] = !rigid && k < q->nb ? pal[q->bone[k]] : NULL;
        if (s->cutout[q->tex]) { vrw_state_set(29u, 5u); vrw_state_set(30u, 127u); }   /* the hair and fur: alpha greater than 127 */
        const uint32_t wfrom = vrw_draw_ncmds();   /* vrw193 */
        const int r = vrw_draw_3d(vs, s->idx + q->first_index, q->nidx, VRW_PRIM_TRIANGLES, mvp, colour, s->tex_id[q->tex],
                                  m->filter_addressing, 0, rigid ? NULL : bones, rigid ? 0u : q->nb, &lit);
        if (r > 0 && !rigid) vrw_draw_mark_wslots(wfrom, q->ws);
        if (s->cutout[q->tex]) for (unsigned k = 0; k < 2u; k++) vrw_state_set(st[k], old[k]);
        if (r < 0) C.no_texture++; else if (!r) C.piece_full++; else C.pieces++;
    }
    if ((s->flags & MF_PLAYER) || m->nocaster) vrw_draw_mark_nocast(from);   /* vrw128 / vrw257: the player and his weapon cast no flashlight shadow */
    C.drawn++; s->n_drawn++;
    return 1;
}

void vrw_own_report(void){ VQ_SYNC();
    unsigned loaded = 0; for (unsigned i = 0; i < OWN_SLOTS; i++) loaded += S[i].state == 1;
    fprintf(stderr, "VRW OWN index=%d models=%u loaded_now=%u bytes=%u loads=%llu refused=%llu let_go=%llu retired=%llu meshes=%llu drawn=%llu skipped=%llu game_phase=%llu wrong_skeleton=%llu"
            " unknown=%llu shared_hidden=%llu shared_drawn=%llu shared_unknown=%llu waiting=%llu no_slot=%llu shared_names=%llu part_hidden=%llu part_shown=%llu rigid=%llu rigid_mesh_matrix=%llu material_pass=%llu pieces=%llu piece_full=%llu no_texture=%llu\n",
            IX.state, (unsigned)IX.nmodels, loaded, (unsigned)loaded_bytes(), (unsigned long long)C.loaded, (unsigned long long)C.refused, (unsigned long long)C.evicted,
            (unsigned long long)C.retired, (unsigned long long)C.meshes, (unsigned long long)C.drawn, (unsigned long long)C.skipped, (unsigned long long)C.game_phase,
            (unsigned long long)C.wrong_skeleton, (unsigned long long)C.unknown_model, (unsigned long long)C.shared_hidden, (unsigned long long)C.shared_drawn, (unsigned long long)C.shared_unknown, (unsigned long long)C.waiting, (unsigned long long)C.no_slot, (unsigned long long)C.shared_names,
            (unsigned long long)C.part_hidden, (unsigned long long)C.part_shown, (unsigned long long)C.rigid, (unsigned long long)C.rigid_mesh_matrix,
            (unsigned long long)C.material_pass, (unsigned long long)C.pieces, (unsigned long long)C.piece_full, (unsigned long long)C.no_texture);
    fprintf(stderr, "VRW OWN anim known=%llu no_fingers=%llu unknown=%llu none=%llu cutscene=%llu upper=%llu blends=%llu face weights_in=%llu morphed=%llu moving=%llu face_anim=%llu"
            " last_unknown=%u/%.4f | frame ms: own %.2f (%llu frames) game %.2f (%llu frames)\n",
            (unsigned long long)C.anim_known, (unsigned long long)C.anim_no_fingers, (unsigned long long)C.anim_unknown, (unsigned long long)C.anim_none,
            (unsigned long long)C.anim_cutscene, (unsigned long long)C.upper, (unsigned long long)C.blends,
            (unsigned long long)C.weights_in, (unsigned long long)C.morphed, (unsigned long long)C.face_moving, (unsigned long long)C.face_anim,
            (unsigned)C.unk_frames, (double)C.unk_dur,
            FT.frames[0] ? FT.us[0] / 1000.0 / (double)FT.frames[0] : 0.0, (unsigned long long)FT.frames[0],
            FT.frames[1] ? FT.us[1] / 1000.0 / (double)FT.frames[1] : 0.0, (unsigned long long)FT.frames[1]);
    for (unsigned p = 0; p < 2u; p++) { FT.frames[p] = 0; FT.us[p] = 0; }
    /* cam6 (diagnostic): per loaded model its draws and its textures as the driver holds them now */
    for (unsigned i = 0; i < OWN_SLOTS; i++) {
        const own_slot *s = &S[i];
        if (s->state != 1) continue;
        char tx[160]; unsigned at = 0; tx[0] = 0;
        for (uint32_t t = 0; t < s->ntex && at + 40u < sizeof tx; t++) {
            vrw_texture_desc d; const int k = vrw_texture_query(s->tex_id[t], &d);
            at += (unsigned)snprintf(tx + at, sizeof tx - at, " %ux%u:%s f%u r%u p%u c%u t%u", (unsigned)d.w, (unsigned)d.h, k ? "ok" : "GONE",
                                     (unsigned)d.format, (unsigned)d.ready, (unsigned)d.palette_held, (unsigned)d.draw_copy, (unsigned)d.transparent);
        }
        fprintf(stderr, "VRW OWN SLOT %u model=%u drawn=%llu skipped=%llu shared=%llu last_used=%llu textures:%s\n", i, (unsigned)s->model,
                (unsigned long long)s->n_drawn, (unsigned long long)s->n_skipped, (unsigned long long)s->n_shared, (unsigned long long)s->last_used, tx);
    }
}

/* 0.2.1 (diagnostic, auto-run tour): one row per tour point in run/points-ps2.csv (vrw_frame.c vrw_point_*);
 * begin = 0 snapshots the counters, begin = 1 writes the point's differences and what is loaded now */
static struct { uint64_t loaded, refused, evicted, drawn, skipped, wrong_skeleton, no_texture, no_slot, waiting, ff0, fu0, ff1, fu1; } OP;
void vrw_own_point(FILE *f, int end, const char *row){ VQ_SYNC();
    if (!end) {
        OP.loaded = C.loaded; OP.refused = C.refused; OP.evicted = C.evicted; OP.drawn = C.drawn; OP.skipped = C.skipped;
        OP.wrong_skeleton = C.wrong_skeleton; OP.no_texture = C.no_texture; OP.no_slot = C.no_slot; OP.waiting = C.waiting;
        OP.ff0 = FT.frames[0]; OP.fu0 = FT.us[0]; OP.ff1 = FT.frames[1]; OP.fu1 = FT.us[1];
        return;
    }
    if (!f) return;
    unsigned loaded = 0; char models[160]; size_t ml = 0; models[0] = 0;
    for (unsigned i = 0; i < OWN_SLOTS; i++) if (S[i].state == 1) {
        loaded++; ml += (size_t)snprintf(models + ml, ml < sizeof models ? sizeof models - ml : 0u, "%s%u:%.2f", ml ? " " : "", (unsigned)S[i].model, S[i].bytes / 1048576.0);
        if (ml >= sizeof models) ml = sizeof models - 1u;
    }
    const uint64_t f0 = FT.frames[0] - OP.ff0, f1 = FT.frames[1] - OP.ff1;
    fprintf(f, "%s,%d,%d,%u,%.2f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.3f,%llu,%.3f,%llu,%s\n", row, own_mode, own_other_mode, loaded, loaded_bytes() / 1048576.0,
            (unsigned long long)(C.loaded - OP.loaded), (unsigned long long)(C.refused - OP.refused), (unsigned long long)(C.evicted - OP.evicted),
            (unsigned long long)(C.drawn - OP.drawn), (unsigned long long)(C.skipped - OP.skipped), (unsigned long long)(C.wrong_skeleton - OP.wrong_skeleton),
            (unsigned long long)(C.no_texture - OP.no_texture), (unsigned long long)(C.no_slot - OP.no_slot), (unsigned long long)(C.waiting - OP.waiting),
            f0 ? (FT.us[0] - OP.fu0) / 1000.0 / (double)f0 : 0.0, (unsigned long long)f0, f1 ? (FT.us[1] - OP.fu1) / 1000.0 / (double)f1 : 0.0, (unsigned long long)f1, models);
}
const char *vrw_own_point_header(void){
    return "travis_mode,other_mode,models_loaded,models_mb,loads,refused,let_go,drawn,skipped,wrong_skeleton,no_texture,no_slot,waiting,"
           "own_frame_ms,own_frames,game_frame_ms,game_frames,loaded_models(model:mb)";
}
