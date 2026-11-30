/* F1 E5 (2026-11-11): the GXM programs of the native scene renderer F1,
 * compiled, registered and patched at boot. Included by ngx.inc after
 * ngx_warm.
 *
 * The program set is the one the PC stand derived from every recorded frame
 * (f1/f1_gxm.c f1_gxm_vkeys / f1_gxm_fprogs; f1_replay e5): 17 vertex keys,
 * 13 fragment keys, 23 patched fragment programs (fragment key x blend info).
 * Each source comes from f1_gxm_vertex_source / f1_gxm_fragment_source and
 * goes through ngx_compile (shipped bundle, console cache, else the console's
 * compiler once). Vertex programs are patched with a canonical float layout
 * (the real layouts come with the draws); fragment programs with their blend
 * info. Nothing is drawn: this build only proves the programs on the device
 * (no offline psp2cgc on the home PC).
 *
 * Log: one "F1 SHADER <name> failed at compile|register|patch" line per
 * failure, then
 *   F1 GXM BOOT vertex=<ok>/<n> fragment=<ok>/<n> patched_v=<ok>/<n>
 *     patched_f=<ok>/<n> failed=<k> instructions_v=<max> instructions_f=<max> ms=<t>
 * ux0:data/sho_native/f1.txt "0": skip (the default is on). */
#define F1G_SOURCES_ONLY 1
#include "f1/f1_gxm.c"

_Static_assert((int)F1G_FUNC_ADD == (int)SCE_GXM_BLEND_FUNC_ADD && (int)F1G_FUNC_REVERSE_SUBTRACT == (int)SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT, "f1 blend func");
_Static_assert((int)F1G_FACTOR_SRC_ALPHA == (int)SCE_GXM_BLEND_FACTOR_SRC_ALPHA && (int)F1G_FACTOR_ONE_MINUS_SRC_ALPHA == (int)SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA && (int)F1G_FACTOR_ONE == (int)SCE_GXM_BLEND_FACTOR_ONE, "f1 blend factor");
_Static_assert((int)F1G_DEPTH_GREATER_EQUAL == (int)SCE_GXM_DEPTH_FUNC_GREATER_EQUAL && (int)F1G_CULL_CW == (int)SCE_GXM_CULL_CW && (int)F1G_ADDR_CLAMP == (int)SCE_GXM_TEXTURE_ADDR_CLAMP, "f1 state");
_Static_assert(F1G_ATTR_U8N == (int)SCE_GXM_ATTRIBUTE_FORMAT_U8N && F1G_ATTR_F32 == (int)SCE_GXM_ATTRIBUTE_FORMAT_F32 && F1G_ATTR_S16 == (int)SCE_GXM_ATTRIBUTE_FORMAT_S16, "f1 attribute");

static struct {
    SceGxmProgram *vgxp[32], *fgxp[64];
    SceGxmShaderPatcherId vid[32], fid[64];
    SceGxmVertexProgram *vprog[32];
    SceGxmFragmentProgram *fprog[64];
    uint16_t fkey[64]; unsigned nf;
    unsigned v_ok, f_ok, pv_ok, pf_ok, failed, vinstr, finstr;
} F1G;

static int ngx_f1_enabled(void){
    FILE *f = fopen("ux0:data/sho_native/f1.txt", "r");
    if (!f) return 1;
    const int c = fgetc(f); fclose(f);
    return c != '0';
}
static void ngx_f1_fail(const char *name, const char *at, int rc){ F1G.failed++; fprintf(stderr, "F1 SHADER %s failed at %s rc=%08X\n", name, at, (unsigned)rc); }

/* the canonical layout of a vertex key: one stream, floats (colour U8N) */
static int ngx_f1_patch_vertex(unsigned i, uint16_t k){
    SceGxmVertexAttribute at[6]; unsigned n = 0, off = 0;
    const char *names[6] = { "aPos", "aNrm", "aCol", "aUv", "aW0", "aW1" };
    const unsigned on[6] = { 1u, (k & F1G_VK_LAMPS) != 0, (k & F1G_VK_VCOL) != 0, (k & F1G_VK_TEX) != 0, (k & F1G_VK_SKIN) != 0, (k & F1G_VK_SKIN) != 0 };
    const unsigned comps[6] = { 3, 3, 4, 2, 4, 4 };
    for (unsigned a = 0; a < 6; a++) {
        if (!on[a]) continue;
        const SceGxmProgramParameter *p = sceGxmProgramFindParameterByName(F1G.vgxp[i], names[a]);
        if (!p) { fprintf(stderr, "F1 SHADER f1_v%02X.cg: attribute %s not found\n", k, names[a]); return -1; }
        at[n].streamIndex = 0; at[n].offset = (unsigned short)off;
        at[n].format = a == 2 ? SCE_GXM_ATTRIBUTE_FORMAT_U8N : SCE_GXM_ATTRIBUTE_FORMAT_F32;
        at[n].componentCount = (unsigned char)comps[a];
        at[n].regIndex = (unsigned short)sceGxmProgramParameterGetResourceIndex(p);
        off += a == 2 ? 4u : 4u * comps[a]; n++;
    }
    const SceGxmVertexStream st = { (unsigned short)off, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    return sceGxmShaderPatcherCreateVertexProgram(patcher, F1G.vid[i], at, n, &st, 1, &F1G.vprog[i]);
}

static void ngx_f1_boot(void){
    if (!ngx_f1_enabled()) { fprintf(stderr, "F1 GXM BOOT skipped (f1.txt 0)\n"); return; }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    static char src[16384]; char name[32];
    const unsigned nv = f1_gxm_nvkeys < 32u ? f1_gxm_nvkeys : 32u;
    for (unsigned i = 0; i < nv; i++) {
        const uint16_t k = f1_gxm_vkeys[i];
        snprintf(name, sizeof name, "f1_v%02X.cg", k);
        if (!f1_gxm_vertex_source(k, src, sizeof src)) { ngx_f1_fail(name, "source", -1); continue; }
        F1G.vgxp[i] = ngx_compile(name, src, 0);
        if (!F1G.vgxp[i]) { ngx_f1_fail(name, "compile", -1); continue; }
        F1G.v_ok++;
        { uint32_t ins; memcpy(&ins, (const uint8_t *)F1G.vgxp[i] + 0x3C, 4); if (ins > F1G.vinstr) F1G.vinstr = ins; }   /* GXP header +0x3C (as ngx's SH2 line) */
        int rc = sceGxmShaderPatcherRegisterProgram(patcher, F1G.vgxp[i], &F1G.vid[i]);
        if (rc < 0) { ngx_f1_fail(name, "register", rc); F1G.vgxp[i] = NULL; continue; }
        rc = ngx_f1_patch_vertex(i, k);
        if (rc < 0) { ngx_f1_fail(name, "patch", rc); continue; }
        F1G.pv_ok++;
    }
    /* fragment keys: the distinct keys of the program set */
    for (unsigned j = 0; j < f1_gxm_nfprogs; j++) {
        const uint16_t k = (uint16_t)(f1_gxm_fprogs[j] >> 8); unsigned q = 0;
        while (q < F1G.nf && F1G.fkey[q] != k) q++;
        if (q == F1G.nf && F1G.nf < 64u) F1G.fkey[F1G.nf++] = k;
    }
    const SceGxmProgram *any_v = NULL;
    for (unsigned i = 0; i < nv && !any_v; i++) any_v = F1G.vgxp[i];
    for (unsigned q = 0; q < F1G.nf; q++) {
        const uint16_t k = F1G.fkey[q];
        snprintf(name, sizeof name, "f1_f%02X.cg", k);
        if (!f1_gxm_fragment_source(k, src, sizeof src)) { ngx_f1_fail(name, "source", -1); continue; }
        F1G.fgxp[q] = ngx_compile(name, src, 1);
        if (!F1G.fgxp[q]) { ngx_f1_fail(name, "compile", -1); continue; }
        F1G.f_ok++;
        { uint32_t ins; memcpy(&ins, (const uint8_t *)F1G.fgxp[q] + 0x3C, 4); if (ins > F1G.finstr) F1G.finstr = ins; }
        const int rc = sceGxmShaderPatcherRegisterProgram(patcher, F1G.fgxp[q], &F1G.fid[q]);
        if (rc < 0) { ngx_f1_fail(name, "register", rc); F1G.fgxp[q] = NULL; }
    }
    /* patched fragment programs: key x blend info */
    for (unsigned j = 0; j < f1_gxm_nfprogs && j < 64u; j++) {
        const uint16_t k = (uint16_t)(f1_gxm_fprogs[j] >> 8); const unsigned bi = f1_gxm_fprogs[j] & 0xFFu;
        unsigned q = 0; while (q < F1G.nf && F1G.fkey[q] != k) q++;
        snprintf(name, sizeof name, "f1_f%02X.cg/bi%u", k, bi);
        if (q == F1G.nf || !F1G.fgxp[q] || !any_v) { ngx_f1_fail(name, "patch (no program)", -1); continue; }
        SceGxmBlendInfo b; memset(&b, 0, sizeof b);
        b.colorMask = SCE_GXM_COLOR_MASK_ALL; b.colorFunc = b.alphaFunc = SCE_GXM_BLEND_FUNC_NONE;
        b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE; b.colorDst = b.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
        const SceGxmBlendInfo *bp = NULL;
        if (bi == F1G_BI_DEPTH_ONLY) { b.colorMask = SCE_GXM_COLOR_MASK_NONE; bp = &b; }
        else if (bi != F1G_BI_NONE) {
            b.colorFunc = b.alphaFunc = bi == F1G_BI_REVSUB ? SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD;
            b.colorSrc = b.alphaSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
            b.colorDst = b.alphaDst = bi == F1G_BI_ALPHA ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ONE;
            bp = &b;
        }
        const int rc = sceGxmShaderPatcherCreateFragmentProgram(patcher, F1G.fid[q], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, bp, any_v, &F1G.fprog[j]);
        if (rc < 0) { ngx_f1_fail(name, "patch", rc); continue; }
        F1G.pf_ok++;
    }
    fprintf(stderr, "F1 GXM BOOT vertex=%u/%u fragment=%u/%u patched_v=%u/%u patched_f=%u/%u failed=%u instructions_v=%u instructions_f=%u ms=%.1f\n",
            F1G.v_ok, nv, F1G.f_ok, F1G.nf, F1G.pv_ok, nv, F1G.pf_ok, f1_gxm_nfprogs, F1G.failed, F1G.vinstr, F1G.finstr,
            (double)(sceKernelGetProcessTimeWide() - t0) / 1000.0);
}
