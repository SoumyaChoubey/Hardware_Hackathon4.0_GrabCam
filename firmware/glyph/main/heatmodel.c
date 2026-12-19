#include "heatmodel.h"
#include <string.h>

#define T_REF      40.0f
#define LAMBDA     0.995f        /* forgetting: about 200 learning steps (17 min) of memory */
#define ALPHA      0.35f         /* temperature smoothing */
#define MIN_COOL   (-1.0f / 900) /* never trust a model that cools slower than this */
#define MAX_COOL   (-1.0f / 20)

static const float prior[HM_N] = { 5.0f / 300, -1.0f / 300, 6.0f / 300, 3.0f / 300, 4.0f / 300 };
/* how far the starting guess may move: worth about 10 learning steps, so real data takes over quickly */
static const float prior_var[HM_N] = { 0.1f, 0.002f, 0.2f, 0.2f, 0.2f };

void hm_init(heat_model_t *m)
{
    memset(m, 0, sizeof *m);
    memcpy(m->theta, prior, sizeof prior);
    for (int i = 0; i < HM_N; i++) m->P[i][i] = prior_var[i];
}

static void features(float x[HM_N], float t, const float load[HM_LOADS])
{
    x[0] = 1.0f; x[1] = t - T_REF;
    for (int k = 0; k < HM_LOADS; k++) x[2 + k] = load[k];
}

/* rate model with a sanity clamp on the cooling weight */
static float rate_of(const heat_model_t *m, float t, const float load[HM_LOADS])
{
    float x[HM_N]; features(x, t, load);
    float c1 = m->theta[1];
    if (c1 > MIN_COOL) c1 = MIN_COOL;
    if (c1 < MAX_COOL) c1 = MAX_COOL;
    float r = m->theta[0] + c1 * x[1];
    for (int k = 0; k < HM_LOADS; k++) r += (m->theta[2 + k] > 0 ? m->theta[2 + k] : 0) * x[2 + k];
    return r;
}

static void rls_update(heat_model_t *m, const float x[HM_N], float y)
{
    float Px[HM_N], denom = LAMBDA;
    for (int i = 0; i < HM_N; i++) { Px[i] = 0; for (int j = 0; j < HM_N; j++) Px[i] += m->P[i][j] * x[j]; denom += x[i] * Px[i]; }
    float pred = 0; for (int i = 0; i < HM_N; i++) pred += m->theta[i] * x[i];
    float e = y - pred;
    for (int i = 0; i < HM_N; i++) m->theta[i] += Px[i] / denom * e;
    for (int i = 0; i < HM_N; i++)
        for (int j = 0; j < HM_N; j++) m->P[i][j] = (m->P[i][j] - Px[i] * Px[j] / denom) / LAMBDA;
    /* keep P bounded so a long quiet spell cannot blow it up */
    for (int i = 0; i < HM_N; i++) if (m->P[i][i] > 10 * prior_var[i]) for (int j = 0; j < HM_N; j++) { m->P[i][j] *= 0.5f; m->P[j][i] *= 0.5f; }
    float ae = e < 0 ? -e : e;
    m->err = m->updates ? 0.95f * m->err + 0.05f * ae : ae;
    m->updates++;
}

void hm_sample(heat_model_t *m, float temp_c, const float load[HM_LOADS])
{
    m->t_smooth = m->n ? m->t_smooth + ALPHA * (temp_c - m->t_smooth) : temp_c;
    m->n++;
    m->blk_t += temp_c;
    for (int k = 0; k < HM_LOADS; k++) m->blk_l[k] += load[k];
    if (++m->blk_n < HM_STEP_S) return;
    float t = m->blk_t / HM_STEP_S, l[HM_LOADS];
    for (int k = 0; k < HM_LOADS; k++) l[k] = m->blk_l[k] / HM_STEP_S;
    if (m->have_prev) {
        /* heating rate between the two block centres; the load in between is half of each block */
        float y = (t - m->prev_t) / HM_STEP_S, lm[HM_LOADS], x[HM_N];
        for (int k = 0; k < HM_LOADS; k++) lm[k] = 0.5f * (l[k] + m->prev_l[k]);
        m->rate = y;
        features(x, 0.5f * (t + m->prev_t), lm);
        rls_update(m, x, y);
    }
    m->prev_t = t; memcpy(m->prev_l, l, sizeof l); m->have_prev = 1;
    m->blk_t = 0; memset(m->blk_l, 0, sizeof m->blk_l); m->blk_n = 0;
}

float hm_predict(const heat_model_t *m, const float load[HM_LOADS], int seconds)
{
    float t = m->t_smooth;
    for (int s = 0; s < seconds; s++) t += rate_of(m, t, load);
    return t;
}

float hm_settle(const heat_model_t *m, const float load[HM_LOADS])
{
    return hm_predict(m, load, 3600);
}

bool hm_ready(const heat_model_t *m) { return m->updates >= 20; }

float hm_load_heat_per_min(const heat_model_t *m, int load)
{
    float w = m->theta[2 + load];
    return (w > 0 ? w : 0) * 60.0f;
}

void hm_get_weights(const heat_model_t *m, float w[HM_N]) { memcpy(w, m->theta, sizeof m->theta); }
void hm_set_weights(heat_model_t *m, const float w[HM_N])
{
    for (int i = 0; i < HM_N; i++) if (w[i] != w[i] || w[i] > 1 || w[i] < -1) return;  /* NaN / junk: keep defaults */
    memcpy(m->theta, w, sizeof m->theta);
}
