/* PC test for the learning heat model: a simulated chip with its own (unknown to the model)
 * heating, random gripper use and a noisy sensor. Checks the model learns and predicts well.
 *   gcc -O2 -I../glyph/main heat_test.c ../glyph/main/heatmodel.c -lm -o heat_test */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "heatmodel.h"

typedef struct { float amb, tau, servo, ring, cam; } chip_t;   /* settle rise in C per full load */

static float chip_step(const chip_t *c, float T, const float L[3])
{
    float target = c->amb + c->servo * L[0] + c->ring * L[1] + c->cam * L[2];
    return T + (target - T) / c->tau;
}

static float noise(void) { return ((rand() % 1001) / 1000.0f - 0.5f) * 1.0f; }   /* +-0.5 C */

static int run(const chip_t *c, unsigned seed, int verbose)
{
    srand(seed);
    heat_model_t m, prior; hm_init(&m); hm_init(&prior);
    float T = c->amb + 3, L[3] = {0, 0, 0};
    int phase_left = 0;
    double err_m = 0, err_p = 0; int ne = 0;
    float futT[60 * 60 + 61]; float predm[60 * 60 + 61], predp[60 * 60 + 61], predo[60 * 60 + 61]; double err_o = 0;
    const int total = 60 * 60;   /* one hour of use */
    for (int s = 0; s < total; s++) {
        if (--phase_left <= 0) {          /* new usage phase: idle, holding a grip, teaching... */
            int kind = rand() % 4;
            L[0] = kind == 1 || kind == 3; L[1] = kind >= 2 ? 0.5f : 0; L[2] = kind >= 2;
            phase_left = 20 + rand() % 200;
        }
        T = chip_step(c, T, L);
        float meas = roundf((T + noise()) * 10) / 10;
        hm_sample(&m, meas, L);
        hm_sample(&prior, meas, L);
        hm_init(&prior); /* prior model never learns: reset weights each step but keep smoothing */
        prior.t_smooth = m.t_smooth;
        futT[s] = T;
        predm[s] = hm_predict(&m, L, 60);
        predp[s] = hm_predict(&prior, L, 60);
        { float t = T; for (int k = 0; k < 60; k++) t = chip_step(c, t, L); predo[s] = t; }   /* perfect knowledge, same load held */
    }
    /* score 60 s predictions during the last 30 minutes, only where the load did not change in between
       is too strict; real use changes load, so score all of them */
    for (int s = total / 2; s < total - 60; s++) { err_m += fabs(predm[s] - futT[s + 60]); err_p += fabs(predp[s] - futT[s + 60]); err_o += fabs(predo[s] - futT[s + 60]); ne++; }
    err_m /= ne; err_p /= ne; err_o /= ne;
    double e_early = 0, o_early = 0; int n_early = 0;
    for (int s = 120; s < 600; s++) { e_early += fabs(predm[s] - futT[s + 60]); o_early += fabs(predo[s] - futT[s + 60]); n_early++; }
    if (verbose) printf("  minutes 2-10 after power-on: learned %.2f C, best possible %.2f C\n", e_early / n_early, o_early / n_early);
    float idle[3] = {0, 0, 0}, grip[3] = {1, 0, 0};
    float true_idle = c->amb, true_grip = c->amb + c->servo;
    if (verbose) {
        printf("chip: room %.0f C, cools in %.0f s, servo +%.0f C, ring +%.0f C, camera +%.0f C\n", c->amb, c->tau, c->servo, c->ring, c->cam);
        printf("  60 s prediction error: learned %.2f C, starting guess %.2f C, best possible %.2f C\n", err_m, err_p, err_o);
        printf("  settles idle: learned %.1f C (true %.1f)   holding a grip: learned %.1f C (true %.1f)\n",
               hm_settle(&m, idle), true_idle, hm_settle(&m, grip), true_grip);
        printf("  learned heat per minute: servo %.2f, ring %.2f, camera %.2f C/min (updates %d)\n",
               hm_load_heat_per_min(&m, HM_SERVO), hm_load_heat_per_min(&m, HM_RING), hm_load_heat_per_min(&m, HM_CAM), m.updates);
        printf("  weights %.4f %.5f %.4f %.4f %.4f | true %.4f %.5f %.4f %.4f %.4f | rate err %.4f\n", m.theta[0], m.theta[1], m.theta[2], m.theta[3], m.theta[4],
               (c->amb - 40) / c->tau, -1 / c->tau, c->servo / c->tau, c->ring / c->tau, c->cam / c->tau, m.err);
    }
    int ok = err_m < err_o + 0.7f && err_m < err_p && fabsf(hm_settle(&m, grip) - true_grip) < 5 && fabsf(hm_settle(&m, idle) - true_idle) < 4;
    return ok;
}

int main(void)
{
    chip_t chips[] = {
        { 38, 150, 20, 6, 10 },    /* hot servo */
        { 30, 90,  8, 12, 15 },    /* camera and ring heavy */
        { 45, 240, 25, 4, 5 },     /* warm room, slow to cool */
        { 35, 60,  5, 3, 3 },      /* gentle */
    };
    int pass = 0, n = 0;
    for (unsigned i = 0; i < sizeof chips / sizeof *chips; i++)
        for (unsigned seed = 1; seed <= 3; seed++) { int ok = run(&chips[i], seed * 7 + i, seed == 1); pass += ok; n++; if (!ok) printf("  FAIL chip %u seed %u\n", i, seed); }
    printf("%d of %d runs passed\n", pass, n);
    return pass == n ? 0 : 1;
}
