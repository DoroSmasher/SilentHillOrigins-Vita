/* The game's ease curve (REA 0886BE24), ported as Vita C: no PSP memory, no guest code, no GE.
 *
 * ease(t, in, out) maps t in [0, 1] to [0, 1]: it accelerates over the first `in` of the way,
 * moves at a constant speed in the middle and slows down over the last `out`. The pieces are a
 * parabola, a line and a parabola that meet with the same value and slope. If in + out > 1
 * both are scaled down so they add to 1. If in + out == 0 the curve is t itself.
 * The game calls it with in = out = 0.25 (08813B64, a parameter moving towards 1).
 *
 * native_ease_selftest checks the shape on the device at boot: ends, symmetry, slope at the
 * joins, monotonic. It does not compare against the game's MIPS code. */
#include "ease.h"
#include <math.h>
#include <stdio.h>

float native_ease(float t, float in, float out){
    const float sum = in + out;
    if (sum == 0.0f) return t;
    if (sum > 1.0f) { in /= sum; out /= sum; }
    const float speed = 1.0f / (2.0f - in - out);   /* the constant speed of the middle part */
    if (t < in) return speed / in * t * t;
    if (t < 1.0f - out) return speed * (2.0f * t - in);
    const float rest = 1.0f - t;
    return 1.0f - speed / out * rest * rest;
}

unsigned long long native_ease_calls;

int native_ease_selftest(void){
    int bad = 0;
    const float cases[][2] = { { 0.25f, 0.25f }, { 0.1f, 0.4f }, { 0.6f, 0.7f }, { 0.0f, 0.3f }, { 0.5f, 0.5f } };
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        float in = cases[c][0], out = cases[c][1];
        if (in == 0.0f || out == 0.0f) {   /* one-sided: only the ends and monotonic are checked */
            if (fabsf(native_ease(1.0f, in, out) - 1.0f) > 1e-5f) bad++;
        }
        if (fabsf(native_ease(0.0f, in, out)) > 1e-6f) bad++;
        float prev = -1.0f;
        for (int i = 0; i <= 1000; i++) {
            const float t = i / 1000.0f, v = native_ease(t, in, out);
            if (v < prev - 1e-6f || v < -1e-6f || v > 1.0f + 1e-5f) { bad++; break; }
            prev = v;
            if (in > 0.0f && out > 0.0f && in == out && fabsf(native_ease(1.0f - t, in, out) - (1.0f - v)) > 1e-5f) { bad++; break; }
        }
        if (in > 0.0f && out > 0.0f) {
            float s = in + out > 1.0f ? in / (in + out) : in, e = in + out > 1.0f ? out / (in + out) : out;
            const float h = 1e-3f;   /* the slope is the same on both sides of each join */
            const float a = (native_ease(s, in, out) - native_ease(s - h, in, out)) / h, b = (native_ease(s + h, in, out) - native_ease(s, in, out)) / h;
            const float j = 1.0f - e;
            const float d = (native_ease(j, in, out) - native_ease(j - h, in, out)) / h, f = (native_ease(j + h, in, out) - native_ease(j, in, out)) / h;
            if (fabsf(a - b) > 0.01f || fabsf(d - f) > 0.01f) bad++;
        }
    }
    if (native_ease(0.3f, 0.0f, 0.0f) != 0.3f) bad++;
    fprintf(stderr, "NATIVE EASE selftest %s bad=%d ease(0.5,0.25,0.25)=%.6f\n", bad ? "FAIL" : "ok", bad, (double)native_ease(0.5f, 0.25f, 0.25f));
    return bad == 0;
}
