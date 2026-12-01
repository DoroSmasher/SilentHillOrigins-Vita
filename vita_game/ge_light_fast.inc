/* 00.31 fast lighting (Vita build), bit-exact by construction.
 *
 * In light_vertex every continuous quantity reaches the colour only through
 * monotonic steps ending in a byte: lit_byte(x) = floor(x * 256) (clamped),
 * of N.L (optionally through ge_pow), of N.H through ge_pow, of the spot
 * cosine through ge_pow, and of the attenuation 1/a. Everything after the
 * bytes is integer arithmetic. Here each such quantity is computed in float
 * from the same 16-bit-cut inputs (ge_sp .v) together with an error bound;
 * when both ends of the interval give the same byte (and the same branch for
 * the spot cut-off and the specular sign test), the byte is certain and the
 * unchanged integer path reproduces the colour bit for bit. Otherwise the
 * exact light_vertex runs. ge_pow itself is called unchanged.
 *
 * Bounds: absolute for unit dot products, relative for the attenuation, each
 * a base plus a term proportional to r = sum|terms| / |L| (cancellation when
 * a point light is near a vertex far from the origin). The constants are
 * several times the largest deviation measured against the exact pipeline
 * (vita_game/tests/light_fast_test.c). Every 4096th call is also checked
 * against light_vertex on the device; a mismatch disables the fast path. */
#ifndef SHO_DOT_A
#define SHO_DOT_A 4.0e-4f     /* measured 1.07e-4 */
#endif
#ifndef SHO_DOT_B
#define SHO_DOT_B 4.0e-4f     /* measured 1.07e-4 per unit r */
#endif
#ifndef SHO_NH_A
#define SHO_NH_A 1.0e-3f     /* measured 1.87e-4 x |L+E| */
#endif
#ifndef SHO_NH_B
#define SHO_NH_B 1.0e-3f     /* measured 2.31e-4 x |L+E| per unit r */
#endif
#ifndef SHO_ATT_A
#define SHO_ATT_A 1.0e-3f     /* measured 2.74e-4 relative */
#endif
#ifndef SHO_ATT_B
#define SHO_ATT_B 1.0e-3f     /* measured 2.61e-4 per unit r */
#endif
static int sho_light_fast_on = 1;
static uint64_t sho_light_calls, sho_light_hits, sho_light_falls, sho_light_mismatch, sho_light_resolved;
static uint64_t sho_light_kinds[4];
#define SHO_LF_REASONS 15
static uint64_t sho_light_reason[SHO_LF_REASONS];
#define SHO_LF_FAIL(n) do { sho_light_reason[n]++; return 0; } while (0)   /* lit vertices with: directional, point, spot, specular */

static inline int sho_vd(float x, int kind) {          /* dfac byte from ndl */
    float dfac = x > 0.0f ? x : 0.0f;
    if (kind == 2 && dfac > 0.0f) dfac = ge_pow(dfac, g_ls.spec_k);
    return lit_byte(dfac);
}
static inline int sho_vpow(float x, float k) { return lit_byte(x > 0.0f ? ge_pow(x, k) : 0.0f); }
static inline int sho_vsp(float x, float k) {
    const float s = x > 0.0f ? ge_pow(x, k) : 0.0f;
    return s >= 1.0f ? 255 : lit_byte(s);
}
static inline int sho_va(float att) { return att >= 1.0f ? 255 : lit_byte(att); }

static int sho_light_fast(const float model[3], const float nm[3], uint32_t *rgba, psp_vertex *lit) {
    if (!any_light_enabled()) SHO_LF_FAIL(0);                /* exact path is already cheap */
    if (!isfinite(nm[0]) || !isfinite(nm[1]) || !isfinite(nm[2]) ||
        !isfinite(model[0]) || !isfinite(model[1]) || !isfinite(model[2])) SHO_LF_FAIL(1);
    if (!(g_ls.spec_k >= 0.0f)) SHO_LF_FAIL(2);
    const ge_sp *W = g_ls.W;
    float n[3];
    for (int i = 0; i < 3; i++)
        n[i] = (float)W[i].v * nm[0] + (float)W[3 + i].v * nm[1] + (float)W[6 + i].v * nm[2];
    const float nn = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    if (!(nn > 1e-12f) || !(nn < 1e30f)) SHO_LF_FAIL(3);
    const float rs = 1.0f / sqrtf(nn);
    const float un[3] = { n[0] * rs, n[1] * rs, n[2] * rs };

    ge_sp M[3], one;
    int have_M = 0;
    /* Exact per-vertex normal terms, formed only when one light's byte is
     * ambiguous: light_vertex's own N, Ns, N.N and 1/sqrt. */
    ge_sp Ns_e[3];
    int n_ok_e = 0, have_n_e = 0;
    double n_rs_e = 0.0;
    int vd_of[4] = { 0, 0, 0, 0 }, vs_of[4] = { 0, 0, 0, 0 };
    int va_of[4] = { 255, 255, 255, 255 }, vsp_of[4] = { 255, 255, 255, 255 }, on[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; i++) {
        if (!g_tl.light[i].enable) continue;
        const int type = g_tl.light[i].type, kind = g_tl.light[i].kind;
        if (type < 0 || type > 2 || kind < 0 || kind > 2) SHO_LF_FAIL(4);
        float L[3], r = 0.0f;
        double LvD[3] = { 0.0, 0.0, 0.0 };
        if (type == 0) {
            for (int k = 0; k < 3; k++) L[k] = (float)g_ls.light[i].L[k].v;
        } else {
            /* t - p by the GE's own arithmetic, exactly as light_vertex forms
             * it: a world position minus a nearby light position cancels, and
             * a float difference would differ from the GE's by the 16-bit
             * cut of the large terms. With the exact difference the rest has
             * only its base error (r = 0). */
            if (!have_M) {
                for (int k = 0; k < 3; k++) M[k] = ge_sp_of(model[k]);
                one = ge_sp_of(1.0);
                have_M = 1;
            }
            float Lv[3];
            for (int k = 0; k < 3; k++) {
                const ge_term t[4] = { ge_mul_sp(&W[k], &M[0]), ge_mul_sp(&W[3 + k], &M[1]),
                                       ge_mul_sp(&W[6 + k], &M[2]), ge_mul_sp(&g_ls.light[i].tp[k], &one) };
                LvD[k] = -ge_sum(t, 4);
                Lv[k] = (float)LvD[k];
            }
            const float ll = Lv[0] * Lv[0] + Lv[1] * Lv[1] + Lv[2] * Lv[2];
            if (!(ll > 1e-20f) || !(ll < 1e30f)) SHO_LF_FAIL(5);
            const float d = sqrtf(ll);
            for (int k = 0; k < 3; k++) L[k] = Lv[k] / d;
            const float *at = g_tl.light[i].atten;
            if (at[0] == 0.0f && at[1] == 0.0f && at[2] == 0.0f) {
                va_of[i] = 255;                       /* exact: a == 0 gives att = 1 */
                goto sho_after_att;
            }
            {
            const float a = at[0] + at[1] * d + at[2] * ll;
            const float as = fabsf(at[0]) + fabsf(at[1] * d) + fabsf(at[2] * ll);
            const float da = SHO_ATT_A + SHO_ATT_B * r;
            int b0 = -1, b1 = -2;
            if (isfinite(a) && fabsf(a) > as * da * 2.0f) {      /* sign certain, a != 0 */
                const float att = 1.0f / a;
                const float lo = att > 0.0f ? att * (1.0f - da) : att * (1.0f + da);
                const float hi = att > 0.0f ? att * (1.0f + da) : att * (1.0f - da);
                b0 = sho_va(lo); b1 = sho_va(hi);
            }
            if (b0 == b1) va_of[i] = b0;
            else {
                /* Ambiguous: this light's attenuation exactly as light_vertex. */
                const double ll_e = gl_dot3(LvD, LvD);
                const double d_e = gl_mul(ll_e, ge_rsqrt16(ll_e));
                const ge_term at_e[3] = { ge_mul(g_tl.light[i].atten[0], 1.0), ge_mul(g_tl.light[i].atten[1], d_e),
                                          ge_mul(g_tl.light[i].atten[2], ll_e) };
                const double a_e = ge_sum(at_e, 3);
                const float att_e = a_e != 0.0 ? (float)ge_rcp16(a_e) : 1.0f;
                va_of[i] = att_e >= 1.0f ? 255 : lit_byte(att_e);
                sho_light_resolved++;
            }
            }
            sho_after_att:;
        }
        const float dd = SHO_DOT_A + SHO_DOT_B * r;
        if (type == 2) {
            const float *D = g_tl.light[i].dir;
            const float Dm = sqrtf(D[0] * D[0] + D[1] * D[1] + D[2] * D[2]);
            if (!g_ls.light[i].d_ok || !(Dm > 1e-20f)) SHO_LF_FAIL(8);
            const float sdot = (D[0] * L[0] + D[1] * L[1] + D[2] * L[2]) / Dm;
            const float cutoff = g_tl.light[i].cutoff;
            if (sdot - dd >= cutoff) {
                const int b0 = sho_vsp(sdot - dd, g_ls.light[i].spot_k), b1 = sho_vsp(sdot + dd, g_ls.light[i].spot_k);
                if (b0 != b1) SHO_LF_FAIL(9);
                vsp_of[i] = b0;
            } else if (sdot + dd < cutoff) {
                continue;                                     /* outside the cone: no contribution */
            } else SHO_LF_FAIL(10);
        }
        const float ndl = un[0] * L[0] + un[1] * L[1] + un[2] * L[2];
        {
            const int b0 = sho_vd(ndl - dd, kind), b1 = sho_vd(ndl + dd, kind);
            if (b0 == b1) vd_of[i] = b0;
            else {
                /* Ambiguous: this light's N.L exactly as light_vertex. */
                if (!have_n_e) {
                    const ge_sp N[3] = { ge_sp_of(nm[0]), ge_sp_of(nm[1]), ge_sp_of(nm[2]) };
                    double ne[3];
                    for (int q = 0; q < 3; q++) {
                        const ge_term t[3] = { ge_mul_sp(&W[q], &N[0]), ge_mul_sp(&W[3 + q], &N[1]), ge_mul_sp(&W[6 + q], &N[2]) };
                        ne[q] = ge_sum(t, 3);
                    }
                    for (int q = 0; q < 3; q++) Ns_e[q] = ge_sp_of(ne[q]);
                    const double nn_e = gl_dot3_sp(Ns_e, Ns_e);
                    n_ok_e = nn_e > 0.0;
                    n_rs_e = n_ok_e ? ge_rsqrt16(nn_e) : 0.0;
                    have_n_e = 1;
                }
                ge_sp Ls_e[3];
                const ge_sp *Lp = g_ls.light[i].L;
                if (type != 0) {
                    double Le[3];
                    gl_unit(LvD, Le);
                    for (int q = 0; q < 3; q++) Ls_e[q] = ge_sp_of(Le[q]);
                    Lp = Ls_e;
                }
                const double ndl_e = gl_dot_pre(n_ok_e, n_rs_e, Ns_e, Lp);
                float dfac = ndl_e > 0.0 ? (float)ndl_e : 0.0f;
                if (kind == 2 && dfac > 0.0f) dfac = gl_pow_k(dfac, g_ls.spec_k);
                vd_of[i] = lit_byte(dfac);
                sho_light_resolved++;
            }
        }
        if (kind == 1) {
            if (ndl + dd < 0.0f) vs_of[i] = 0;               /* specular skipped: sfac 0 */
            else if (ndl - dd >= 0.0f) {
                float H[3], dh = dd;            /* directional: H is light_setup's, exact */
                if (type == 0) for (int k = 0; k < 3; k++) H[k] = (float)g_ls.light[i].H[k].v;
                else {
                    float Hv[3];
                    for (int k = 0; k < 3; k++) Hv[k] = L[k] + (float)g_ls.E[k];
                    const float hh = Hv[0] * Hv[0] + Hv[1] * Hv[1] + Hv[2] * Hv[2];
                    if (!(hh > 1e-2f)) SHO_LF_FAIL(12);     /* L nearly opposite E: H unstable */
                    const float hr = 1.0f / sqrtf(hh);
                    for (int k = 0; k < 3; k++) H[k] = Hv[k] * hr;
                    /* H = unit(L + E): its error grows as 1 / |L + E|. */
                    dh = (SHO_NH_A + SHO_NH_B * r) * hr;
                }
                const float nh = un[0] * H[0] + un[1] * H[1] + un[2] * H[2];
                const int b0 = sho_vpow(nh - dh, g_ls.spec_k), b1 = sho_vpow(nh + dh, g_ls.spec_k);
                if (b0 != b1) SHO_LF_FAIL(13);
                vs_of[i] = b0;
            } else SHO_LF_FAIL(14);
        }
        on[i] = 1;
    }

    /* From here on: light_vertex's integer arithmetic, unchanged. */
    const int vc[3] = { (int)(*rgba & 0xFFu), (int)((*rgba >> 8) & 0xFFu), (int)((*rgba >> 16) & 0xFFu) };
    int m_amb[3], m_dif[3], m_spc[3];
    for (int k = 0; k < 3; k++) {
        m_amb[k] = (g_tl.mat_update & 1) ? vc[k] : g_ls.mat_amb[k];
        m_dif[k] = (g_tl.mat_update & 2) ? vc[k] : g_ls.mat_dif[k];
        m_spc[k] = (g_tl.mat_update & 4) ? vc[k] : g_ls.mat_spc[k];
    }
    int out[3], sec[3] = { 0, 0, 0 };
    for (int k = 0; k < 3; k++)
        out[k] = g_ls.emissive[k] + lit_mul(g_ls.global_amb[k], m_amb[k]);
    for (int i = 0; i < 4; i++) {
        if (!on[i]) continue;
        const int vd = vd_of[i], vs = vs_of[i], va = va_of[i], vsp = vsp_of[i];
        for (int k = 0; k < 3; k++) {
            const int t = lit_mul(g_ls.light[i].amb[k], m_amb[k])
                        + lit_mul(vd, lit_mul(g_ls.light[i].dif[k], m_dif[k]));
            const int ts = lit_mul(vs, lit_mul(g_ls.light[i].spec[k], m_spc[k]));
            out[k] += lit_mul(vsp, lit_mul(va, t));
            sec[k] += lit_mul(vsp, lit_mul(va, ts));
        }
    }
    uint32_t c = (g_tl.mat_update & 1) ? (*rgba & 0xFF000000u)
                                       : ((uint32_t)(g_tl.mat_alpha & 0xFF) << 24);
    uint32_t s = 0;
    for (int k = 0; k < 3; k++) {
        if (!g_tl.light_mode) { out[k] += sec[k]; sec[k] = 0; }
        c |= (uint32_t)(out[k] > 255 ? 255 : out[k]) << (8 * k);
        s |= (uint32_t)(sec[k] > 255 ? 255 : sec[k]) << (8 * k);
    }
    *rgba = c;
    lit->spec = s;
    lit->spec_set = s != 0;
    return 1;
}

static void sho_light_vertex(const float model[3], const float nm[3], uint32_t *rgba, psp_vertex *lit) {
    if (!any_light_enabled()) { light_vertex(model, nm, rgba, lit); return; }   /* already cheap; not counted */
    for (int i = 0; i < 4; i++) if (g_tl.light[i].enable) {
        sho_light_kinds[g_tl.light[i].type == 0 ? 0 : g_tl.light[i].type == 1 ? 1 : 2]++;
        if (g_tl.light[i].kind == 1) sho_light_kinds[3]++;
    }
    if (sho_light_fast_on) {
        if ((++sho_light_calls & 4095u) == 0) {
            uint32_t ce = *rgba, cf = *rgba;
            psp_vertex le = *lit, lf = *lit;
            light_vertex(model, nm, &ce, &le);
            if (sho_light_fast(model, nm, &cf, &lf) &&
                (cf != ce || lf.spec != le.spec || lf.spec_set != le.spec_set)) {
                sho_light_fast_on = 0;
                sho_light_mismatch++;
                fprintf(stderr, "GE LIGHT FAST MISMATCH n=%.9g,%.9g,%.9g m=%.9g,%.9g,%.9g exact=%08X/%08X fast=%08X/%08X -> exact lighting from now on\n",
                        (double)nm[0], (double)nm[1], (double)nm[2], (double)model[0], (double)model[1], (double)model[2],
                        ce, le.spec, cf, lf.spec);
            }
            /* rgba can be &lit->rgba. Copying le after ce would restore the
               unlit input colour every 4096th call and make output depend
               on which invisible vertices happened to run the sampler. */
            *lit = le; *rgba = ce;
            return;
        }
        if (sho_light_fast(model, nm, rgba, lit)) { sho_light_hits++; return; }
        sho_light_falls++;
    }
    light_vertex(model, nm, rgba, lit);
}

void sho_ge_light_reasons(FILE *out, uint64_t frame) {
    fprintf(out, "PERF GELIGHT_REASONS frame=%llu", (unsigned long long)frame);
    for (int i = 0; i < SHO_LF_REASONS; i++) {
        if (sho_light_reason[i]) fprintf(out, " r%d=%llu", i, (unsigned long long)sho_light_reason[i]);
        sho_light_reason[i] = 0;
    }
    fprintf(out, " resolved_exact_terms=%llu spec_k=%g\n", (unsigned long long)sho_light_resolved, (double)g_ls.spec_k);
    sho_light_resolved = 0;
    static int samples;
    if (samples < 6 && frame >= 600 && any_light_enabled() && g_tl.light[0].type + g_tl.light[1].type + g_tl.light[2].type + g_tl.light[3].type > 0) {
        samples++;
        for (int i = 0; i < 4; i++) if (g_tl.light[i].enable)
            fprintf(out, "GELIGHT_CONFIG light=%d type=%d kind=%d atten=%g,%g,%g pos=%g,%g,%g cutoff=%g exp=%g\n", i,
                    g_tl.light[i].type, g_tl.light[i].kind, (double)g_tl.light[i].atten[0], (double)g_tl.light[i].atten[1],
                    (double)g_tl.light[i].atten[2], (double)g_tl.light[i].pos[0], (double)g_tl.light[i].pos[1],
                    (double)g_tl.light[i].pos[2], (double)g_tl.light[i].cutoff, (double)g_tl.light[i].exponent);
    }
}
void sho_ge_light_report(uint64_t *hits, uint64_t *falls, uint64_t *mismatch, int *on, uint64_t kinds[4]) {
    *hits = sho_light_hits; *falls = sho_light_falls; *mismatch = sho_light_mismatch; *on = sho_light_fast_on;
    for (int i = 0; i < 4; i++) { kinds[i] = sho_light_kinds[i]; sho_light_kinds[i] = 0; }
    sho_light_hits = sho_light_falls = 0;
}
