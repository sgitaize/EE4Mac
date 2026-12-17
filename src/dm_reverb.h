/* dm_reverb.h - included by src/dmusic.c and tools/dmrender.c */
#include <math.h>
#include <stdlib.h>

/* The software synth's Waves reverb (KsProperty effects 1), as a Freeverb-style
 * network (8 combs, 4 allpasses a channel; the right one's delays 23 samples
 * longer). DMUS_WAVES_REVERB_PARAMS start at their defaults (in gain 0 dB, mix
 * -10 dB, 1000 ms, high-frequency ratio 0.001); Empire Earth's conductor sets its
 * own through SetReverbStyle (dm_reverb_params: 0 dB, -9 dB, 2100 ms, 0.25).
 * EE_NOREVERB=1: dry. */
#define RV_COMBS 8
#define RV_APS 4
static const int k_comb[RV_COMBS] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 }, k_ap[RV_APS] = { 556, 441, 341, 225 };
static float g_rv_comb[2][RV_COMBS][1700], g_rv_ap[2][RV_APS][600], g_rv_lp[2][RV_COMBS], g_rv_fb[RV_COMBS];
/* DMUS_WAVES_REVERB_PARAMS: in gain (dB), reverb mix (dB), reverb time (ms), high-frequency RT ratio */
static float g_rv_in = 0.0f, g_rv_mix = -10.0f, g_rv_ms = 1000.0f, g_rv_hf = 0.001f;
static int g_rv_rate;
static void dm_reverb_params(float in_db, float mix_db, float ms, float hf) {
    g_rv_in = in_db, g_rv_mix = mix_db, g_rv_ms = ms < 1 ? 1 : ms, g_rv_hf = hf < 0.001f ? 0.001f : hf > 0.999f ? 0.999f : hf;
    g_rv_rate = 0;                                           /* the feedback again */
}
static int g_rv_ci[2][RV_COMBS], g_rv_ai[2][RV_APS];
static void dm_reverb(float *f, int frames, int rate) {
    static int on = -1;
    if (on < 0) on = !getenv("EE_NOREVERB");
    if (!on) return;
    if (g_rv_rate != rate) {                                 /* 60 dB down in the reverb time */
        g_rv_rate = rate;
        for (int c = 0; c < RV_COMBS; c++) g_rv_fb[c] = powf(10.0f, -3.0f * (float)k_comb[c] / ((float)rate * g_rv_ms / 1000.0f));
    }
    /* the level measured: 0.037 gives the reverb alone ~11 dB under the dry signal at a -10 dB mix;
     * the highs damped in the loop the more, the smaller their RT ratio (0.001: 0.45, 1: none) */
    const float wet = 0.316f, kin = 0.037f * powf(10.0f, (g_rv_mix + 10.0f + g_rv_in) / 20.0f);
    float damp = 0.15f * -log10f(g_rv_hf);
    if (damp > 0.45f) damp = 0.45f;
    for (int i = 0; i < frames; i++)
        for (int ch = 0; ch < 2; ch++) {
            float in = (f[2 * i] + f[2 * i + 1]) * 0.5f * kin, acc = 0;
            for (int c = 0; c < RV_COMBS; c++) {
                int n = k_comb[c] + 23 * ch, *ix = &g_rv_ci[ch][c];
                float y = g_rv_comb[ch][c][*ix];
                g_rv_lp[ch][c] = y * (1 - damp) + g_rv_lp[ch][c] * damp;
                g_rv_comb[ch][c][*ix] = in + g_rv_lp[ch][c] * g_rv_fb[c];
                if (++*ix >= n) *ix = 0;
                acc += y;
            }
            for (int a = 0; a < RV_APS; a++) {
                int n = k_ap[a] + 23 * ch, *ix = &g_rv_ai[ch][a];
                float b = g_rv_ap[ch][a][*ix];
                g_rv_ap[ch][a][*ix] = acc + b * 0.5f;
                acc = b - acc;
                if (++*ix >= n) *ix = 0;
            }
            f[2 * i + ch] += acc * wet;
        }
}
