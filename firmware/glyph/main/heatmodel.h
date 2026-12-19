/* Learning heat model for the Glyph chip.
 *
 * It learns, while the gripper is used, how fast the chip warms up and cools down:
 *   dT/dt = c0 + c1*(T - 40) + c2*servo + c3*ring + c4*camera      (C per second)
 * c1 is the cooling (negative), c2..c4 are the extra heat from each kind of work.
 * The weights are fitted online with recursive least squares (forgetting factor), so the
 * model keeps adapting to the room, the case and the wiring.
 * With it the firmware predicts the temperature a minute ahead and slows down early.
 *
 * Plain C, no ESP-IDF: the same file is tested on the PC (tests/heat_test.c).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define HM_N        5      /* weights */
#define HM_STEP_S   5      /* learn every 5 s, from the change between back-to-back 5 s averages */

enum { HM_SERVO = 0, HM_RING = 1, HM_CAM = 2, HM_LOADS = 3 };

typedef struct {
    float theta[HM_N];          /* learned weights */
    float P[HM_N][HM_N];        /* RLS covariance */
    float t_smooth;             /* smoothed temperature (start point for predictions) */
    float blk_t, blk_l[HM_LOADS];           /* running sums of the current 5 s block */
    float prev_t, prev_l[HM_LOADS];         /* averages of the previous block */
    int   blk_n, have_prev;
    int   n;                    /* samples seen */
    int   updates;              /* learning steps done */
    float rate;                 /* last measured heating rate, C/s */
    float err;                  /* running prediction error of the rate, C/s */
} heat_model_t;

/* Fresh model with sensible starting weights. */
void  hm_init(heat_model_t *m);
/* Feed one sample, once per second: raw chip temperature and the loads during that second (0..1 each).
   Learns every HM_STEP_S seconds. */
void  hm_sample(heat_model_t *m, float temp_c, const float load[HM_LOADS]);
/* Predicted temperature after 'seconds' if the given loads continue. */
float hm_predict(const heat_model_t *m, const float load[HM_LOADS], int seconds);
/* Temperature the chip would settle at with these loads (C). */
float hm_settle(const heat_model_t *m, const float load[HM_LOADS]);
/* True once the model has learned enough to be trusted (about 2 minutes of use). */
bool  hm_ready(const heat_model_t *m);
/* Extra C per minute that one load adds (learned). */
float hm_load_heat_per_min(const heat_model_t *m, int load);
/* Copy weights in/out for saving (HM_N floats). */
void  hm_get_weights(const heat_model_t *m, float w[HM_N]);
void  hm_set_weights(heat_model_t *m, const float w[HM_N]);
