#include "vision.h"
#include "gripper_link.h"
#include <stdlib.h>

/* pixel at (pos along measured axis, t across it) */
static inline int px(const uint8_t *im, int w, int axis, int pos, int t)
{
    return axis ? im[pos * w + t] : im[t * w + pos];
}

void vision_measure(const uint8_t *img, const uint8_t *bg, int w, int h,
                    const vision_cfg_t *cfg, vision_result_t *out)
{
    const int axis = cfg->axis ? 1 : 0;
    const int span = axis ? h : w;          /* positions along the width axis */
    const int cross = axis ? w : h;         /* the other axis */
    const int t0 = cross / 3, t1 = (2 * cross) / 3;   /* middle third band */
    const int band = t1 - t0;

    out->status = ST_NO_OBJECT;
    out->width_px = 0;
    out->center_px = 0;
    out->span_px = (uint16_t)span;
    if (span < 8 || band < 1) return;

    /* Exposure drift: compare the outer 10% at both ends, which should still be background. */
    int edge = span / 10; if (edge < 1) edge = 1;
    long s_img = 0, s_bg = 0, n = 0;
    for (int pos = 0; pos < span; pos++) {
        if (pos >= edge && pos < span - edge) continue;
        for (int t = t0; t < t1; t += 2) { s_img += px(img, w, axis, pos, t); s_bg += px(bg, w, axis, pos, t); n++; }
    }
    int offset = n ? (int)((s_img - s_bg) / n) : 0;
    if (offset > 40) offset = 40;
    if (offset < -40) offset = -40;

    const int need = (band * cfg->min_frac + 99) / 100;
    int best_start = -1, best_len = 0;
    int run_start = -1, last_fg = -1;

    for (int pos = 0; pos <= span; pos++) {
        int fg = 0;
        if (pos < span) {
            int cnt = 0;
            for (int t = t0; t < t1; t++) {
                int d = px(img, w, axis, pos, t) - px(bg, w, axis, pos, t) - offset;
                if (abs(d) > cfg->threshold) cnt++;
            }
            fg = cnt >= need;
        }
        if (fg) {
            if (run_start < 0 || pos - last_fg - 1 > cfg->max_gap) run_start = pos;
            last_fg = pos;
        }
        /* close the run when the gap is too long or at the end */
        if (run_start >= 0 && (pos == span || pos - last_fg > cfg->max_gap)) {
            int len = last_fg - run_start + 1;
            if (len > best_len) { best_len = len; best_start = run_start; }
            run_start = -1;
        }
    }

    if (best_start >= 0 && best_len >= cfg->min_width) {
        out->status = ST_OK;
        out->width_px = (uint16_t)best_len;
        out->center_px = (uint16_t)(best_start + best_len / 2);
    }
}

void vision_thumb(const uint8_t *img, int w, int h, uint8_t *out, int ow, int oh)
{
    for (int y = 0; y < oh; y++) {
        int y0 = y * h / oh, y1 = (y + 1) * h / oh;
        for (int x = 0; x < ow; x++) {
            int x0 = x * w / ow, x1 = (x + 1) * w / ow;
            long s = 0; int c = 0;
            for (int yy = y0; yy < y1; yy += 2)
                for (int xx = x0; xx < x1; xx += 2) { s += img[yy * w + xx]; c++; }
            out[y * ow + x] = c ? (uint8_t)(s / c) : 0;
        }
    }
}
